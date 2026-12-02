#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.damage;
import star.damage_manager;
import star.damage_types;
import star.byte_array;
import star.client_context;
import star.data_stream;
import star.data_stream_devices;
import star.status_types;
import star.entity;
import star.entity_rendering_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.list;
import star.logging;
import star.mixer;
import star.net_packets;
import star.particle;
import star.poly;
import star.rect;
import star.root;
import star.sky;
import star.string;
import star.test_universe;
import star.universe_client;
import star.vector;
import star.world_client;
import star.world_render_data;
import star.world_server;
import star.world_template;

using namespace Star;

namespace {

enum class Phase { Query, Hit, Damage, Notify };
using Event = std::tuple<Phase, EntityId, EntityId>;
using Trace = std::vector<Event>;

class TickEntity : public Entity {
public:
    TickEntity(Root& root, Trace& trace, TeamType team) : Entity(root), trace(trace) {
        setTeam(EntityDamageTeam(team));
        setPersistent(false);
    }

    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return {1024, 1024};
    }
    RectF meta_bound_box() const override {
        return RectF(-1, -1, 1, 1);
    }

    std::expected<List<DamageSource>, StarException> damage_sources() const override {
        return sources;
    }

    std::expected<std::optional<HitType>, StarException>
    query_hit(DamageSource const& source) const override {
        trace.emplace_back(Phase::Query, entityId(), source.source_entity_id);
        return HitType::StrongHit;
    }

    std::expected<void, StarException> hit_other(EntityId target_id,
                                                 DamageRequest const& request) override {
        trace.emplace_back(Phase::Hit, entityId(), target_id);
        EXPECT_EQ(request.hit_type, HitType::StrongHit);
        if (on_hit)
            return on_hit(target_id);
        return {};
    }

    std::expected<List<DamageNotification>, StarException>
    apply_damage(DamageRequest const& request) override {
        trace.emplace_back(Phase::Damage, entityId(), request.source_entity_id);
        return List<DamageNotification>{{request.source_entity_id, entityId(), position(),
                                         request.damage, request.damage, request.hit_type,
                                         request.damage_source_kind, "flesh"}};
    }

    std::expected<void, StarException>
    damaged_other(DamageNotification const& notification) override {
        trace.emplace_back(Phase::Notify, entityId(), notification.target_entity_id);
        return {};
    }

    List<DamageSource> sources;
    std::function<std::expected<void, StarException>(EntityId)> on_hit;
private:
    Trace& trace;
};

std::expected<std::shared_ptr<WorldServer>, StarException> damage_world(Root& root) {
    auto file = File::ephemeral_file(root.random());
    if (!file)
        return std::unexpected(std::move(file.error()));
    auto world = WorldServer::create(root, Vec2U(2048, 2048), *file);
    if (world)
        (*world)->setSpawningEnabled(false);
    return world;
}

DamageSource damage_source(EntityId origin) {
    DamageSource source;
    source.team = EntityDamageTeam(TeamType::Friendly);
    source.damage_area = PolyF(RectF(-1, -1, 1, 1));
    source.track_source_entity = true;
    source.source_entity_id = origin;
    source.damage_type = DamageType::Damage;
    source.damage = 3.5f;
    source.damage_source_kind = "test-hit";
    return source;
}

const GameTestRegistration callback_removal(
    "DamageManagerTest", "DispatchSkipsRemovedTargetEvenWhenIdIsReused", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, server_connection_id);

        auto add = [&](EntityId id, TeamType team) {
            auto entity = std::make_shared<TickEntity>(fixture.root(), trace, team);
            EXPECT_TRUE((*world)->addEntity(entity, id));
            return entity;
        };
        auto origin = add(100, TeamType::Friendly);
        auto causing = add(101, TeamType::Friendly);
        auto first = add(102, TeamType::Enemy);
        auto second = add(103, TeamType::Enemy);
        causing->sources.push_back(damage_source(origin->entityId()));
        causing->on_hit = [&](EntityId target_id) -> std::expected<void, StarException> {
            // EntityMap's candidate order is intentionally unspecified. Remove the
            // other candidate, not the one that happens to have a larger ID.
            auto removed_id =
                target_id == first->entityId() ? second->entityId() : first->entityId();
            auto removed = (*world)->removeEntity(removed_id, false);
            if (!removed)
                return removed;
            return (*world)->addEntity(std::make_shared<TickEntity>(fixture.root(), trace,
                                                                    TeamType::Enemy),
                                       removed_id);
        };
        auto result = manager.update(0);
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_EQ(trace.size(), 5u);
        auto target = std::get<1>(trace[0]);
        auto other = target == 102 ? 103 : 102;
        EXPECT_EQ(trace, (Trace{{Phase::Query, target, 100},
                                {Phase::Query, other, 100},
                                {Phase::Hit, 101, target},
                                {Phase::Damage, target, 100},
                                {Phase::Notify, 100, target}}));
        auto local = manager.pull_pending_notifications();
        auto outbound = manager.pull_remote_damage_notifications();
        ASSERT_EQ(local.size(), 1u);
        ASSERT_EQ(outbound.size(), 1u);
        EXPECT_EQ(outbound.front().source_entity_id, 100);
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy << EntityId(100) << local.front());
        EXPECT_EQ(DataStreamBuffer::serialize(outbound.front()), legacy.data());
        for (auto const& notification :
             {std::cref(local.front()), std::cref(outbound.front().damage_notification)}) {
            EXPECT_EQ(notification.get().target_entity_id, target);
            EXPECT_EQ(notification.get().damage_source_kind, "test-hit");
            EXPECT_EQ(notification.get().hit_type, HitType::StrongHit);
            EXPECT_EQ(notification.get().health_lost, 3.5f);
        }

        // Keep one victim. NoDamage still hits; a failed hit never applies damage
        // or publishes a notification. Advance exactly to the cooldown boundary.
        ASSERT_TRUE((*world)->removeEntity(other, false));
        causing->on_hit = {};
        causing->sources.front().damage_type = NoDamage;
        trace.clear();
        ASSERT_TRUE(manager.update(1));
        EXPECT_EQ(trace, (Trace{{Phase::Query, target, 100}, {Phase::Hit, 101, target}}));
        EXPECT_TRUE(manager.pull_pending_notifications().empty());
        trace.clear();
        causing->sources.front().damage_type = DamageType::Damage;
        causing->on_hit = [](EntityId) -> std::expected<void, StarException> {
            return std::unexpected(StarException("intentional hit failure"));
        };
        auto failed = manager.update(1);
        ASSERT_FALSE(failed);
        EXPECT_NE(std::string_view(failed.error().what()).find("intentional hit failure"),
                  std::string_view::npos);
        EXPECT_EQ(trace, (Trace{{Phase::Query, target, 100}, {Phase::Hit, 101, target}}));
        EXPECT_TRUE(manager.pull_pending_notifications().empty());
        EXPECT_TRUE(manager.pull_remote_damage_notifications().empty());
    });

const GameTestRegistration cooldown_identity(
    "DamageManagerTest", "ExpiredAndRemovedEntityKeysLeaveLiveStringGroups", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, server_connection_id);
        auto target = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        ASSERT_TRUE((*world)->addEntity(target, 102));
        auto causing = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->addEntity(causing, 101));

        auto implicit = damage_source(101);
        implicit.damage_repeat_timeout = 10;
        auto long_group = implicit;
        long_group.damage_repeat_group = "long";
        auto short_group = implicit;
        short_group.damage_repeat_group = "short";
        short_group.damage_repeat_timeout = 1;
        implicit.damage_source_kind = "implicit";
        long_group.damage_source_kind = "long";
        short_group.damage_source_kind = "short";
        causing->sources = {implicit, long_group, short_group, long_group};
        auto delivered = [&] {
            std::vector<String> kinds;
            for (auto& event : manager.pull_pending_notifications())
                kinds.emplace_back(std::move(event.damage_source_kind));
            return kinds;
        };
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(delivered(), (std::vector<String>{"implicit", "long", "short"}));
        ASSERT_TRUE((*world)->removeEntity(101, false));
        // The implicit key disappears with its causing entity; named groups don't.
        ASSERT_TRUE(manager.update(0.5f));
        ASSERT_TRUE((*world)->addEntity(causing, 101));
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(delivered(), (std::vector<String>{"implicit"}));
        ASSERT_TRUE(manager.update(0.5f));
        EXPECT_EQ(delivered(), (std::vector<String>{"short"}));
    });

const GameTestRegistration remote_payloads(
    "DamageManagerTest", "RemoteHitAndDamagePreserveOwnersOrderAndPayload", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, server_connection_id);
        auto attacking = connection_entity_space(min_client_connection_id);
        auto defending = connection_entity_space(min_client_connection_id + 1);
        ASSERT_TRUE(attacking);
        ASSERT_TRUE(defending);
        EntityId const causing_id = attacking->first;
        EntityId const origin_id = 100;
        auto causing = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->addEntity(causing, causing_id));
        for (EntityId id : {defending->first, defending->first + 1})
            ASSERT_TRUE((*world)->addEntity(std::make_shared<TickEntity>(fixture.root(), trace,
                                                                         TeamType::Enemy),
                                            id));
        auto source = damage_source(origin_id);
        source.status_effects = {{"slow", 2.5f}, {"burning", 5.0f}};
        causing->sources.push_back(source);
        auto tick = manager.update(0);
        ASSERT_TRUE(tick) << tick.error().what();
        auto hits = manager.pull_remote_hit_requests();
        auto damage = manager.pull_remote_damage_requests();
        ASSERT_EQ(hits.size(), 2u);
        ASSERT_EQ(damage.size(), 2u);
        ASSERT_EQ(trace.size(), 2u);
        for (std::size_t i = 0; i < hits.size(); ++i) {
            auto target_id = std::get<1>(trace[i]);
            EXPECT_EQ(trace[i], (Event{Phase::Query, target_id, origin_id}));
            EXPECT_EQ(hits[i].destination_connection(), min_client_connection_id);
            EXPECT_EQ(damage[i].destination_connection(), min_client_connection_id + 1);
            DamageRequest expected{HitType::StrongHit,
                                   DamageType::Damage,
                                   source.damage,
                                   {},
                                   origin_id,
                                   source.damage_source_kind,
                                   source.status_effects};
            DataStreamBuffer legacy;
            ASSERT_TRUE(legacy << causing_id << target_id << expected);
            EXPECT_EQ(DataStreamBuffer::serialize(hits[i]), legacy.data());
            EXPECT_EQ(DataStreamBuffer::serialize(damage[i]), legacy.data());
            EXPECT_FALSE(manager.push_remote_hit_request(hits[i]));
            EXPECT_FALSE(manager.push_remote_damage_request(damage[i]));
        }
        EXPECT_TRUE(manager.pull_pending_notifications().empty());
        EXPECT_TRUE(manager.pull_remote_damage_notifications().empty());
    });

template <typename Value>
bool check_feedback_result(std::expected<Value, StarException> const& result,
                           std::string_view operation,
                           std::source_location at = std::source_location::current()) {
    return result ||
           GameTest::check(false, std::format("{}: {}", operation, result.error().what()), at);
}

class FeedbackLog final : public LogSink {
public:
    FeedbackLog() {
        set_level(LogLevel::Warn);
    }

    std::expected<void, StarException> log(std::string_view message, LogLevel) override {
        if (message.contains("WorldClient: Error presenting damage notification") ||
            message.contains("WorldClient: Error expiring damage number")) {
            std::lock_guard lock(m_mutex);
            m_messages.emplace_back(message);
        }
        return {};
    }

    std::vector<std::string> messages() const {
        std::lock_guard lock(m_mutex);
        return m_messages;
    }
private:
    mutable std::mutex m_mutex;
    std::vector<std::string> m_messages;
};

constexpr float feedback_y = 64.f;
constexpr float feedback_sound_range = 17.f;
constexpr EntityId feedback_source = 1000;
constexpr float feedback_tick = 1.f / 60.f;

DamageNotification feedback_event(HitType hit, float const& amount, int marker,
                                  String material = {}, EntityId source = feedback_source,
                                  std::optional<EntityId> target = std::nullopt) {
    return {source,
            target.value_or(2000 + marker),
            {static_cast<float>(marker), feedback_y},
            amount,
            0.25f,
            hit,
            "DamageFeedbackProbe",
            std::move(material)};
}

using FeedbackParticle = std::pair<float, std::string>;

struct FeedbackFixture {
    String directory;
    std::unique_ptr<Root> root;
    std::unique_ptr<TestUniverse> universe;
    std::shared_ptr<WorldClient> world;
    std::shared_ptr<FeedbackLog> log;

    ~FeedbackFixture() {
        world.reset();
        if (universe)
            check_feedback_result(universe->close(), "close feedback test universe");
        universe.reset();
        root.reset();
        if (!directory.empty())
            check_feedback_result(File::remove_all(directory), "remove feedback asset overlay");
    }

    bool initialize(GameTest& fixture) {
        auto temporary = File::temporary_directory(fixture.root().random());
        if (!check_feedback_result(temporary, "create feedback fixture directory"))
            return false;
        directory = std::move(*temporary);
        auto overlay = File::relative_to(directory, "assets");
        if (!check_feedback_result(File::create_directories(File::relative_to(overlay, "damage")),
                                   "create damage asset overlay"))
            return false;
        auto write_asset = [&](String const& path, std::string_view contents) {
            return check_feedback_result(File::write_file(String(contents),
                                                          File::relative_to(overlay, path)),
                                         path.utf8());
        };
        if (!write_asset("client.config.patch", R"({"damageNotificationBatchDuration":0})") ||
            !write_asset("damage/elementaltypes.config.patch", R"([
          {"op":"add","path":"/DamageFeedbackProbe","value":{
            "resistanceStat":"proberesistance",
            "damageNumberParticles":{
              "Hit":"df-probe-normal","Kill":"df-probe-normal",
              "StrongHit":"df-probe-strong","ShieldHit":"df-probe-missing-number"
            }
          }}
        ])") ||
            !write_asset("df-probe-normal.particle", R"({
          "kind":"df-probe-normal","definition":{"type":"text","text":"df:normal:$dmg$","timeToLive":10,"collidesForeground":false}
        })") ||
            !write_asset("df-probe-strong.particle", R"({
          "kind":"df-probe-strong","definition":{"type":"text","text":"df:strong:$dmg$","timeToLive":10,"collidesForeground":false}
        })") ||
            !write_asset("df-probe.damage", R"({
          "kind":"DamageFeedbackProbe","elementalType":"DamageFeedbackProbe","effects":{
            "fallback":{
              "Hit":{
                "sounds":{"resource":"/sfx/interface/voice_on.ogg","audioRangeMultiplier":17},
                "particles":{"type":"text","text":"df:effect:fallback","timeToLive":10,"collidesForeground":false}
              },
              "Kill":{
                "sounds":{"resource":"/sfx/interface/voice_on.ogg","audioRangeMultiplier":17},
                "particles":{"type":"text","text":"df:effect:kill","timeToLive":10,"collidesForeground":false}
              }
            },
            "broken-particles":{"Hit":{
              "sounds":{"resource":"/sfx/interface/voice_on.ogg","audioRangeMultiplier":17},
              "particles":"df-probe-missing-effect"
            }},
            "no-matching-hit":{"Kill":{
              "particles":{"type":"text","text":"df:unexpected:kill","timeToLive":10}
            }},
            "no-exact-number":{"Hit":{
              "particles":{"type":"text","text":"df:unexpected:number-fallback","timeToLive":10}
            }}
          }
        })"))
            return false;

        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.assetsSettings.missing_audio.reset();
        settings.storageDirectory = File::relative_to(directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.mix_random_entropy = false;
        auto isolated = Root::create(std::move(settings));
        if (!check_feedback_result(isolated, "create isolated feedback root"))
            return false;
        root = std::move(*isolated);
        log = std::make_shared<FeedbackLog>();
        root->logger().add_sink(log);

        auto connected = TestUniverse::create(*root, {100, 100});
        if (!check_feedback_result(connected, "connect a real TestUniverse client"))
            return false;
        universe = std::move(*connected);
        world = universe->worldClient();
        return GameTest::check(world && !world->isHeadless(),
                               "use the connected graphical WorldClient") &&
               enter_world(128);
    }

    bool enter_world(unsigned width) const {
        // Drive the connected client synchronously with real world packets, not
        // the background server's packet timing or the ship's ambient effects.
        auto world_template = WorldTemplate::create(*root, Vec2U(width, 128));
        if (!check_feedback_result(world_template, "create empty feedback world"))
            return false;
        auto template_data = (*world_template)->store();
        auto sky = Sky::create(*root, (*world_template)->sky_parameters(), false);
        if (!check_feedback_result(template_data, "encode feedback world") ||
            !check_feedback_result(sky, "create feedback world sky"))
            return false;
        auto sky_update = (*sky)->write_update();
        auto context = universe->client()->client_context();
        if (!check_feedback_result(sky_update, "encode feedback sky") ||
            !GameTest::check(bool(context), "reuse the authenticated client connection"))
            return false;
        auto start = std::make_shared<WorldStartPacket>();
        start->client_id = context->connection_id();
        start->template_data = std::move(*template_data);
        start->sky_data = std::move(sky_update->first);
        start->player_start = start->player_respawn = {64, 64};
        start->respawn_in_world = true;
        start->world_properties = JsonObject{};
        if (!check_feedback_result(world->handleIncomingPackets({start}), "handle WorldStart") ||
            !GameTest::check(world->inWorld(), "publish the new feedback world"))
            return false;
        world->setClientWindow({48, 58, 86, 70});
        world->setFullBright(true);
        world->setAsyncLighting(false);
        return true;
    }

    bool enqueue(std::initializer_list<DamageNotification> events) const {
        List<std::shared_ptr<Packet>> packets;
        for (auto const& event : events)
            packets.push_back(std::make_shared<DamageNotificationPacket>(
                RemoteDamageNotification{null_entity_id, event}));
        return check_feedback_result(world->handleIncomingPackets(packets),
                                     "receive ordered damage notifications");
    }

    bool tick(std::source_location at = std::source_location::current()) const {
        return check_feedback_result(world->update(feedback_tick), "tick the WorldClient", at);
    }

    void expect_particles(std::vector<FeedbackParticle> expected, bool unordered = false,
                          std::source_location at = std::source_location::current()) const {
        WorldRenderData frame;
        if (!check_feedback_result(world->render(frame, 0, std::nullopt, PresentationContext(1.f)),
                                   "render feedback particles", at))
            return;
        std::vector<FeedbackParticle> actual;
        for (auto const& particle : frame.particles) {
            if (particle.type == Particle::Type::Text &&
                particle.string.utf8().starts_with("df:")) {
                GameTest::check(particle.position[1] == feedback_y,
                                "feedback particle is placed at the hit position", at);
                actual.emplace_back(particle.position[0], particle.string.utf8());
            }
        }
        if (unordered) {
            std::ranges::sort(actual);
            std::ranges::sort(expected);
        }
        if (actual != expected) {
            auto describe = [](std::vector<FeedbackParticle> const& samples) {
                std::string result;
                for (auto const& [x, text] : samples)
                    result += std::format(" {}@{}", text, x);
                return result;
            };
            GameTest::check(false,
                            std::format("Rendered feedback: [{}]; expected [{}]", describe(actual),
                                        describe(expected)),
                            at);
        }
    }

    void expect_audio(std::vector<float> const& expected,
                      std::source_location at = std::source_location::current()) const {
        std::vector<float> actual;
        for (auto const& sample : world->pullPendingAudio()) {
            if (sample->range_multiplier() != feedback_sound_range)
                continue;
            auto position = sample->position();
            auto duration = sample->total_time();
            GameTest::check(duration && *duration > 0, "feedback owns a decoded audio sample", at);
            if (GameTest::check(position && (*position)[1] == feedback_y,
                                "feedback audio is placed at the hit position", at))
                actual.push_back((*position)[0]);
        }
        GameTest::check(actual == expected,
                        "feedback audio positions and order match the delivered notifications", at);
    }
};

const GameTestRegistration feedback_delivery(
    "DamageFeedbackTest", "ContinuesAfterEachFailureWithoutReplayingEffects",
    [](GameTest& fixture) {
        FeedbackFixture feedback;
        if (!feedback.initialize(fixture))
            return;
        auto unknown_kind = feedback_event(HitType::Hit, 3.f, 51);
        unknown_kind.damage_source_kind = "df-probe-unknown-kind";
        if (!feedback.enqueue({feedback_event(HitType::Kill, 2.f, 50, "fallback"), unknown_kind,
                               feedback_event(HitType::StrongHit, 4.f, 52, "fallback"),
                               feedback_event(HitType::Hit, 5.f, 53, "broken-particles"),
                               feedback_event(HitType::Hit, 6.f, 54, "unknown-material"),
                               feedback_event(HitType::Hit, 7.f, 55),
                               feedback_event(HitType::StrongHit, 8.f, 56, "no-matching-hit"),
                               feedback_event(HitType::WeakHit, 9.f, 57, "no-exact-number"),
                               feedback_event(HitType::Kill, 10.f, 58, "fallback")}) ||
            !feedback.tick())
            return;

        // The partial failure retained its sound, and an exact Kill effect took
        // precedence over Hit. Only material effects (not numbers) fall back to Hit.
        feedback.expect_audio({50, 52, 53, 58});
        std::vector<FeedbackParticle> published = {{50, "df:normal:2"},
                                                   {50, "df:effect:kill"},
                                                   {52, "df:effect:fallback"},
                                                   {58, "df:normal:10"},
                                                   {58, "df:effect:kill"}};
        feedback.expect_particles(published);
        auto diagnostics = feedback.log->messages();
        if (GameTest::
                check(diagnostics.size() == 4,
                      "exactly four records report errors; empty and unknown materials do not")) {
            GameTest::check(diagnostics[0].contains("df-probe-unknown-kind"),
                            "report the unknown kind at its place in the batch");
            GameTest::check(diagnostics[1].contains("df-probe-missing-effect"),
                            "report the particle error after its sound succeeded");
            GameTest::check(diagnostics[2].contains("no-matching-hit"),
                            "report a known material missing both the exact effect and Hit");
            GameTest::check(diagnostics[3].contains("no-exact-number"),
                            "report a missing exact number mapping before material effects");
        }

        if (!feedback.enqueue({feedback_event(HitType::Kill, 11.f, 59)}) || !feedback.tick())
            return;
        // Numbers are queued before material lookup. Both missing-material
        // notifications and both material failures retain their ordinary numbers.
        published.insert(published.end(), {{52, "df:strong:4"},
                                           {53, "df:normal:5"},
                                           {54, "df:normal:6"},
                                           {55, "df:normal:7"},
                                           {56, "df:strong:8"},
                                           {59, "df:normal:11"}});
        feedback.expect_audio({});
        feedback.expect_particles(published, true);
        if (!feedback.tick())
            return;
        feedback.expect_audio({});
        feedback.expect_particles(published, true);
        GameTest::check(feedback.log->messages() == diagnostics,
                        "neither rejected records nor their partial effects replay");
    });

const GameTestRegistration feedback_numbers(
    "DamageFeedbackTest", "BatchesExactNumberKeysAndClearsThemOnWorldStop", [](GameTest& fixture) {
        FeedbackFixture feedback;
        if (!feedback.initialize(fixture))
            return;
        constexpr float nan = std::numeric_limits<float>::quiet_NaN();
        constexpr float infinity = std::numeric_limits<float>::infinity();
        constexpr float huge = 2147483648.f;
        constexpr float large = 1500000000.f;
        constexpr EntityId unroutable = std::numeric_limits<EntityId>::min();
        if (!feedback.enqueue(
                {feedback_event(HitType::Hit, 3.f, 60, {}, null_entity_id, unroutable),
                 feedback_event(HitType::Hit, -1.f, 61, {}, null_entity_id, unroutable),
                 feedback_event(HitType::StrongHit, 9.f, 62, {}, null_entity_id, unroutable),
                 feedback_event(HitType::Kill, nan, 63, "fallback", null_entity_id, unroutable),
                 feedback_event(HitType::Kill, infinity, 63, {}, null_entity_id, unroutable),
                 feedback_event(HitType::Kill, huge, 63, {}, null_entity_id, unroutable),
                 feedback_event(HitType::Hit, 7.f, 64, {}, feedback_source, unroutable),
                 feedback_event(HitType::Hit, 8.f, 65, {}, null_entity_id, 101),
                 feedback_event(HitType::Kill, 2.f, 66, {}, null_entity_id, unroutable),
                 feedback_event(HitType::Hit, 1.0625f, 67, {}, feedback_source, 102),
                 feedback_event(HitType::Hit, 0.0625f, 74, {}, feedback_source, 102),
                 feedback_event(HitType::Hit, large, 68, {}, feedback_source, 103),
                 feedback_event(HitType::Hit, large, 69, {}, feedback_source, 103),
                 feedback_event(HitType::Hit, large, 70, {}, feedback_source, 104),
                 feedback_event(HitType::Kill, large, 71, {}, feedback_source, 104),
                 feedback_event(HitType::Kill, 3.f, 72, {}, feedback_source, 104),
                 feedback_event(HitType::ShieldHit, 12.f, 73),
                 feedback_event(HitType::Hit, 0.05f, 75),
                 feedback_event(HitType::Kill, -1.f, 75)}) ||
            !feedback.tick())
            return;

        // Numeric validation must not inhibit an otherwise valid material effect.
        // Kill renders now at the kill position and merges only the exact number
        // template/source/target key, despite null and unroutable entity IDs.
        feedback.expect_audio({63});
        std::vector<FeedbackParticle> published = {{63, "df:effect:kill"},
                                                   {66, "df:normal:4"},
                                                   {72, "df:normal:3"}};
        feedback.expect_particles(published);
        if (!feedback.enqueue({feedback_event(HitType::Kill, 5.f, 76)}) || !feedback.tick())
            return;
        // Different source, target and number template get separate ordinary
        // particles. An overflowing contribution keeps the prior value and position.
        published.insert(published.end(), {{62, "df:strong:9"},
                                           {64, "df:normal:7"},
                                           {65, "df:normal:8"},
                                           {68, "df:normal:1500000000"},
                                           {74, "df:normal:2"},
                                           {76, "df:normal:5"}});
        feedback.expect_particles(published, true);
        feedback.expect_audio({});
        auto diagnostics = feedback.log->messages();
        GameTest::check(std::ranges::count_if(diagnostics,
                                              [](std::string const& message) {
                                                  return message.contains(
                                                             "WorldClient: Error expiring damage "
                                                             "number") &&
                                                         message.contains(
                                                             "df-probe-missing-number");
                                              }) == 1,
                        "a failed number expiry is diagnosed once and does not block the tick");

        if (!feedback.enqueue(
                {feedback_event(HitType::Hit, 27.f, 77, {}, null_entity_id, unroutable)}) ||
            !feedback.tick())
            return;
        feedback.expect_particles(published, true);
        GameTest::check(feedback.log->messages() == diagnostics,
                        "a failed expiry does not stay queued for replay");

        // Leave behind a scheduled ordinary number, published particles, and an
        // unread notification; none may survive WorldStop into the second world.
        if (!feedback.enqueue({feedback_event(HitType::Kill, 31.f, 78, "fallback")}) ||
            !check_feedback_result(feedback.world->handleIncomingPackets(
                                       {std::make_shared<WorldStopPacket>(
                                           "feedback world change")}),
                                   "handle WorldStop") ||
            !GameTest::check(!feedback.world->inWorld(), "leave the first world"))
            return;
        feedback.expect_particles({});
        if (!feedback.enter_world(192) ||
            !feedback.enqueue(
                {feedback_event(HitType::Kill, 6.f, 79, {}, null_entity_id, unroutable)}) ||
            !feedback.tick())
            return;
        feedback.expect_particles({{79, "df:normal:6"}});
        feedback.expect_audio({});
    });

}  // namespace
