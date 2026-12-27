#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.asset_path;
import star.buffer;
import star.byte_array;
import star.color;
import star.damage;
import star.directives;
import star.drawable;
import star.entity;
import star.entity_map;
import star.entity_rendering;
import star.entity_rendering_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.image;
import star.json;
import star.light_source;
import star.list;
import star.logging;
import star.matrix3;
import star.mixer;
import star.movement_controller;
import star.net_compatibility;
import star.particle;
import star.particle_database;
import star.projectile;
import star.projectile_database;
import star.random;
import star.root;
import star.string;
import star.string_view;
import star.test_client_world;
import star.vector;
import star.world_client;
import star.world_server;

using namespace Star;

namespace {

const GameTestRegistration PROJECTILE_PRESENTATION(
    "ProjectileLifecycle", "SamplesAnimationPhasesAndReloadsDisplayedFrameGeometry",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!GameTest::check(bool(File::create_directory(overlay)), "create projectile overlay"))
            return;
        Buffer png;
        if (!GameTest::check(Image::filled(Vec2U(8, 8), {255, 255, 255, 255})
                                     .write_png(fixture.root().logger(), png) &&
                                 File::write_file(png.take_data(),
                                                  File::relative_to(overlay,
                                                                    "projectile-render-probe.png")),
                             "write real projectile spritesheet"))
            return;
        auto writeFrames = [&](bool repaired) {
            return File::write_file(repaired ? String(R"({"frameList":{
          "0fx":[0,0,3,2],"1fx":[2,0,6,2],"2fx":[6,0,8,2],"3fx":[0,2,2,4],"4fx":[2,2,4,4],
          "7fx":[4,2,6,4],"2147483647fx":[6,2,8,4]}})")
                                             : String(R"({"frameList":{
          "0fx":[0,0,2,2],"1fx":[2,0,6,2],"2fx":[6,0,8,2],"4fx":[2,2,4,4],
          "7fx":[4,2,6,4],"2147483647fx":[6,2,8,4]}})"),
                                    File::relative_to(overlay, "projectile-render-probe.frames"));
        };
        auto writeType = [&](String const& name, JsonObject data) {
            data["projectileName"] = name;
            data["image"] = "projectile-render-probe.png";
            data["speed"] = 0;
            data["movementSettings"] = JsonObject{{"collisionEnabled", false},
                                                  {"gravityEnabled", false},
                                                  {"frictionEnabled", false}};
            auto encoded = Json(std::move(data)).print_json();
            return encoded &&
                   File::write_file(*encoded, File::relative_to(overlay, name + ".projectile"));
        };
        constexpr auto FRAME_LIMIT = std::int64_t(std::numeric_limits<int>::max()) + 1;
        if (!GameTest::check(writeFrames(false) &&
                                 writeType("display-stages", {{"frameNumber", 2},
                                                              {"animationCycle", 2.0},
                                                              {"windupFrames", 1},
                                                              {"winddownFrames", 2},
                                                              {"intangibleWindup", true},
                                                              {"intangibleWinddown", true},
                                                              {"timeToLive", 1.0}}) &&
                                 writeType("display-single", {{"animationCycle", 0}}) &&
                                 writeType("display-static", {{"frameNumber", 2},
                                                              {"animationCycle", -1},
                                                              {"animationLoops", false},
                                                              {"timeToLive", 0.5}}) &&
                                 writeType("display-loop", {{"frameNumber", 2},
                                                            {"animationCycle", 0.5},
                                                            {"intangibleWinddown", true}}) &&
                                 writeType("display-edge", {{"frameNumber", FRAME_LIMIT},
                                                            {"animationCycle", 1e-12},
                                                            {"animationLoops", false}}) &&
                                 writeType("display-float",
                                           {{"frameNumber", 10}, {"animationLoops", false}}) &&
                                 writeType("display-zero", {{"frameNumber", 0}}) &&
                                 writeType("display-fraction", {{"windupFrames", 1.5}}) &&
                                 writeType("display-negative", {{"winddownFrames", -1}}) &&
                                 writeType("display-out-of-range",
                                           {{"frameNumber", FRAME_LIMIT}, {"winddownFrames", 1}}) &&
                                 writeType("display-overflow",
                                           {{"winddownFrames", 2}, {"animationCycle", 3e38}}) &&
                                 writeType("display-underflow",
                                           {{"frameNumber", 2}, {"animationCycle", 1e-45}}),
                             "write valid and invalid catalog entries"))
            return;
        auto settings = private_root_settings(fixture.root_settings(), *directory, overlay);
        settings.assetsSettings.missingImage.reset();
        auto root = Root::create(std::move(settings));
        if (!GameTest::check(bool(root),
                             root ? "open projectile fixture Root" : root.error().what()))
            return;
        auto database = (*root)->content().get<ProjectileDatabase>();
        if (!GameTest::check(bool(database),
                             database ? "load projectile catalog" : database.error().what()))
            return;
        for (String const& name : std::array<String, 6>{"display-zero", "display-fraction",
                                                        "display-negative", "display-out-of-range",
                                                        "display-overflow", "display-underflow"}) {
            if (!GameTest::check(!(*database)->is_projectile(name),
                                 Star::format("invalid animation entry '{}' is not published",
                                              name)))
                return;
        }
        auto rejectsCycle = [&](double cycle) {
            auto invalid = (*database)->create_projectile("display-stages",
                                                          JsonObject{{"animationCycle", cycle}});
            ASSERT_FALSE(invalid);
            auto error = std::string_view(invalid.error().what());
            EXPECT_TRUE(error.contains("display-stages")) << error;
            EXPECT_TRUE(error.contains("animationCycle")) << error;
        };
        for (double cycle : {1e100, -1e100, 1e-45, 1e-100})
            rejectsCycle(cycle);
        for (auto bits : {0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000001ULL}) {
            volatile std::uint64_t input = bits;
            rejectsCycle(std::bit_cast<double>(static_cast<std::uint64_t>(input)));
        }

        auto backing = File::ephemeral_file((*root)->random());
        if (!GameTest::check(bool(backing), "create projectile world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U(512, 512), std::move(*backing));
        if (!GameTest::check(bool(world),
                             world ? "create projectile test world" : world.error().what()))
            return;
        auto closeWorld = make_scope_exit(
            [&] { GameTest::check(bool((*world)->close()), "close projectile test world"); });
        List<std::shared_ptr<Projectile>> initialized;
        auto uninitProjectiles = make_scope_exit([&] {
            for (auto const& projectile : initialized)
                GameTest::check(bool(projectile->uninit()), "uninitialize test projectile");
        });
        Vec2F position{64.5f, 64.5f};
        auto makeProjectile = [&](String const& name, EntityMode mode, JsonObject parameters = {})
            -> std::expected<std::shared_ptr<Projectile>, StarException> {
            parameters["processing"] = "fx?scalenearest=2;1";
            auto projectile = (*database)->create_projectile(name, std::move(parameters));
            if (!projectile)
                return std::unexpected(std::move(projectile.error()));
            (*projectile)->set_initial_position(position);
            if (auto entered = (*projectile)->init(**world, EntityId(initialized.size() + 1), mode);
                !entered)
                return std::unexpected(std::move(entered.error()));
            initialized.push_back(*projectile);
            return projectile;
        };
        struct Sink final : NullRenderCallback {
            PresentationContext presentation() const override {
                return PresentationContext(alpha);
            }
            std::expected<void, StarException> add_drawable(Drawable next,
                                                            EntityRenderLayer nextLayer) override {
                drawable = std::move(next);
                layer = nextLayer;
                return {};
            }
            std::optional<Drawable> drawable;
            EntityRenderLayer layer = 0;
            float alpha = 1.0f;
        } sink;
        auto draws = [&](Projectile& projectile, float alpha, int frame, Vec2F size) {
            sink.alpha = alpha;
            sink.drawable.reset();
            auto result = projectile.render(sink);
            if (!GameTest::check(result && sink.drawable && sink.drawable->is_image(),
                                 result ? "submit a projectile image" : result.error().what()))
                return false;
            auto const& image = sink.drawable->image_part();
            return GameTest::
                check(AssetPath::join(image.image) ==
                              Star::format("/projectile-render-probe.png:{}fx?scalenearest=2;1",
                                           frame) &&
                          image.transformation * (size / 2.0f) == Vec2F() &&
                          sink.drawable->position == position &&
                          sink.layer == RENDER_LAYER_PROJECTILE,
                      "sample the expected processed frame centered at the projectile");
        };
        auto damageEnabled = [](Projectile const& projectile, bool expected) {
            auto damage = projectile.damage_sources();
            return GameTest::check(damage && damage->empty() != expected,
                                   "damage follows the logical animation phase");
        };

        // The cached damage view follows logical clocks, not interpolated frames.
        {
            EntityMap map({512, 512}, 1, 4096);
            auto phased = makeProjectile("display-stages", EntityMode::Master,
                                         {{"animationCycle", 0.5}, {"onlyHitTerrain", false}});
            ASSERT_TRUE(phased);
            ASSERT_TRUE(map.add_entity(*phased));
            auto check = [&](bool expected) {
                unsigned visits = 0;
                ASSERT_TRUE(map.for_each_active_damage(
                    [&](auto, auto const&) -> std::expected<void, StarException> {
                        ++visits;
                        return {};
                    }));
                EXPECT_EQ(visits, unsigned(expected));
                EXPECT_TRUE(damageEnabled(**phased, expected));
            };
            check(false);
            ASSERT_TRUE((*phased)->update(0.25f, 1));
            check(true);
            ASSERT_TRUE((*phased)->update(0.25f, 2));
            check(true);
            ASSERT_TRUE((*phased)->update(0.125f, 3));
            check(false);
            ASSERT_EQ(map.remove_entity((*phased)->entity_id()), *phased);
            EXPECT_EQ((*phased)->should_destroy(), false);
            ASSERT_TRUE((*phased)->update(0.375f, 4));
            EXPECT_EQ((*phased)->should_destroy(), true);
        }

        auto held = makeProjectile("display-static", EntityMode::Master);
        ASSERT_TRUE(held) << held.error().what();
        ASSERT_TRUE((*held)->update(0.25f, 1));
        ASSERT_TRUE(draws(**held, 1, 0, {4, 2}));
        EXPECT_EQ((*held)->should_destroy(), false);
        ASSERT_TRUE((*held)->update(0.25f, 2));
        EXPECT_EQ((*held)->should_destroy(), true);

        // The wire carries the instance override, not the receiving catalog's frame layout.
        for (auto rules : {NetCompatibilityRules(LEGACY_VERSION),
                           NetCompatibilityRules(OPEN_PROTOCOL_VERSION)}) {
            auto donor =
                makeProjectile("display-stages", EntityMode::Master, {{"animationCycle", 0}});
            ASSERT_TRUE(donor) << donor.error().what();
            auto store = (*donor)->net_store(rules);
            ASSERT_TRUE(store) << store.error().what();
            auto remote = (*database)->net_load_projectile(*store, rules);
            ASSERT_TRUE(remote) << remote.error().what();
            (*remote)->set_initial_position(position);
            ASSERT_TRUE(
                (*remote)->init(**world, EntityId(initialized.size() + 1), EntityMode::Slave));
            initialized.push_back(*remote);
            for (unsigned step = 1; step <= 3; ++step) {
                ASSERT_TRUE((*remote)->update(0.375f, step));
                ASSERT_TRUE(draws(**remote, 0.5f, 0, {4, 2}));
                ASSERT_TRUE(draws(**remote, 1, 0, {4, 2}));
                ASSERT_TRUE(damageEnabled(**remote, step < 3));
            }
        }

        auto single = makeProjectile("display-single", EntityMode::Master);
        auto stages =
            makeProjectile("display-stages", EntityMode::Master, {{"animationCycle", 0.5}});
        auto initialOverride =
            makeProjectile("display-loop", EntityMode::Slave, {{"timeToLive", -0.125}});
        auto negativeTtl =
            makeProjectile("display-loop", EntityMode::Slave, {{"timeToLive", 0.125}});
        auto edge = makeProjectile("display-edge", EntityMode::Slave);
        auto legacyFloat = makeProjectile("display-float", EntityMode::Slave);
        if (!GameTest::
                check(single && stages && initialOverride && negativeTtl && edge && legacyFloat,
                      "initialize static, phased, overridden, looping, and non-looping animations"))
            return;
        if (!GameTest::check(bool((*single)->update(0.375f, 1)),
                             "advance a single-frame projectile") ||
            !draws(**single, 0.5f, 0, {4, 2}) || !draws(**single, 1, 0, {4, 2}) ||
            !draws(**initialOverride, 0.5f, 0, {4, 2}) ||
            !GameTest::check(bool((*initialOverride)->update(0.125f, 1)),
                             "advance past the stored spawn frame") ||
            !draws(**initialOverride, 0, 0, {4, 2}) || !draws(**initialOverride, 1, 1, {8, 2}))
            return;

        // A non-interpolated packet arrives before the replica's tick. Its
        // controller already contains the new rotation when update starts.
        auto sender = makeProjectile("display-loop", EntityMode::Master);
        auto replica = makeProjectile("display-loop", EntityMode::Slave);
        ASSERT_TRUE(sender && replica);
        auto& shot = **replica;
        std::uint64_t version = 0;
        auto receive = [&](float rotation, std::uint64_t step) {
            (*sender)->movement_controller().set_rotation(rotation);
            auto packet = (*sender)->write_net_state(version);
            if (!packet)
                return false;
            version = packet->second;
            return shot.read_net_state(packet->first) && shot.update(0.125f, step);
        };
        ASSERT_TRUE(receive(3.f, 1));
        ASSERT_TRUE(receive(-3.f, 2));
        auto const before = shot.snapshot_net_state();
        ASSERT_TRUE(before);
        auto checkPose = [&](float alpha, int frame, float angle) {
            sink.alpha = alpha;
            sink.drawable.reset();
            ASSERT_TRUE(shot.render(sink));
            ASSERT_TRUE(sink.drawable && sink.drawable->is_image());
            EXPECT_EQ(sink.drawable->position, position);
            auto const& image = sink.drawable->image_part();
            EXPECT_EQ(AssetPath::join(image.image),
                      Star::format("/projectile-render-probe.png:{}fx?scalenearest=2;1", frame));
            auto const& matrix = image.transformation;
            auto center = matrix.transform_point(frame == 0 ? Vec2F(2, 1) : Vec2F(4, 1));
            EXPECT_NEAR(center[0], 0.f, 1e-6f);
            EXPECT_NEAR(center[1], 0.f, 1e-6f);
            auto axis =
                matrix.transform_point(Vec2F(TILE_PIXELS, 0)) - matrix.transform_point(Vec2F{});
            EXPECT_NEAR(axis[0], std::cos(angle), 1e-5f);
            EXPECT_NEAR(axis[1], std::sin(angle), 1e-5f);
        };
        checkPose(0.f, 0, 3.f);
        checkPose(.5f, 0, std::numbers::pi_v<float>);
        checkPose(1.f, 1, -3.f);
        checkPose(.5f, 0, std::numbers::pi_v<float>);
        auto const after = shot.snapshot_net_state();
        ASSERT_TRUE(after);
        EXPECT_EQ(before->first, after->first);
        EXPECT_FLOAT_EQ(shot.movement_controller().rotation(), -3.f);
        shot.movement_controller().reset_presentation();
        checkPose(0.f, 1, -3.f);
        ASSERT_TRUE(receive(1.f, 3));
        ASSERT_TRUE(receive(2.f, 4));
        checkPose(.5f, 1, 1.5f);
        shot.reset_presentation();
        checkPose(0.f, 0, 2.f);

        if (!GameTest::check(bool((*stages)->update(0.125f, 1)), "advance inside windup") ||
            !damageEnabled(**stages, false) || !draws(**stages, 1, 0, {4, 2}) ||
            !GameTest::check(bool((*stages)->update(0.25f, 2)),
                             "enter the loop using the overridden cycle") ||
            !damageEnabled(**stages, true) || !draws(**stages, 1, 2, {4, 2}) ||
            !draws(**stages, 0, 0, {4, 2}) || !draws(**stages, 0.5f, 2, {4, 2}) ||
            !GameTest::check((*stages)->update(0.125f, 3) && (*stages)->update(0.125f, 4),
                             "wrap the cycle and enter winddown") ||
            !damageEnabled(**stages, false) || !draws(**stages, 0, 1, {8, 2}))
            return;
        sink.alpha = 1.0f;
        sink.drawable.reset();
        auto missing = (*stages)->render(sink);
        ASSERT_FALSE(missing);
        EXPECT_FALSE(sink.drawable);
        auto const& summary = *missing.error().diagnostic_summary();
        EXPECT_EQ(summary.referrer, "/display-stages.projectile");
        EXPECT_TRUE(summary.referrerProvider.contains(overlay.utf8()));
        if (!GameTest::check(writeFrames(true) && (*root)->reload(),
                             "reload a repaired frame and replace old frame geometry") ||
            !draws(**stages, 1, 3, {4, 2}) || !draws(**single, 1, 0, {6, 2}) ||
            !GameTest::check(bool((*stages)->update(0.25f, 5)),
                             "advance to the last winddown frame") ||
            !draws(**stages, 1, 4, {4, 2}))
            return;
        if (!GameTest::check(bool((*negativeTtl)->update(0.5f, 1)),
                             "advance the slave past zero TTL") ||
            !draws(**negativeTtl, 1, 1, {8, 2}) || !damageEnabled(**negativeTtl, false) ||
            !GameTest::check(bool((*edge)->update(0.125f, 1)),
                             "age beyond a non-looping animation with the maximum final index") ||
            !draws(**edge, 1, std::numeric_limits<int>::max(), {4, 2}) ||
            !GameTest::check(bool((*legacyFloat)->update(0.7f, 1)),
                             "sample a non-looping float rounding boundary"))
            return;
        draws(**legacyFloat, 1, 7, {4, 2});
    });

const GameTestRegistration PROJECTILE_MEDIA_ISOLATION(
    "ProjectileLifecycle", "FailedMediaLeavesGameplayAndAcknowledgedEventsIntact",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({
            "projectileName":"media-probe", "image":"/items/materials/dirt.png",
            "speed":0, "timeToLive":10,
            "movementSettings":{"collisionEnabled":false,"gravityEnabled":false}
        })"), File::relative_to(overlay, "media-probe.projectile")));
        auto settings = private_root_settings(fixture.root_settings(), *directory, overlay);
        settings.assetsSettings.missingAudio.reset();
        settings.mixRandomEntropy = false;
        auto createdRoot = Root::create(std::move(settings));
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto& world = *scene.world();
        auto catalog = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(catalog);
        auto particles = root.content().get<ParticleDatabase>();
        ASSERT_TRUE(particles);
        ASSERT_FALSE((*particles)->particle("missing-media-probe"));
        struct Warnings final : LogSink {
            std::atomic<unsigned> unknownParticle = 0;
            std::atomic<bool> rejectNext = false;
            std::expected<void, StarException> log(std::string_view text, LogLevel level) override {
                if (level == LogLevel::Warn && text.contains("missing-media-probe")) {
                    ++unknownParticle;
                    if (rejectNext.exchange(false))
                        return std::unexpected(JsonException("Warning sink refused event"));
                }
                return {};
            }
        };
        auto warnings = std::make_shared<Warnings>();
        warnings->set_level(LogLevel::Warn);
        root.logger().add_sink(warnings);
        struct Sink final : NullRenderCallback {
            std::shared_ptr<AudioInstance> refused;
            std::vector<std::shared_ptr<AudioInstance>> sounds;
            StringList text;
            unsigned redLights = 0;
            bool rejectNext = false;
            std::expected<void, StarException> add_light_source(LightSource light) override {
                if (light.color == Vec3F(1, 0, 0))
                    ++redLights;
                return {};
            }
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                text.push_back(std::move(particle.string));
                return {};
            }
            std::expected<void, StarException>
            add_audio(std::shared_ptr<AudioInstance> sound) override {
                if (std::exchange(rejectNext, false)) {
                    refused = std::move(sound);
                    return std::unexpected(JsonException("Audio sink refused event"));
                }
                sounds.push_back(std::move(sound));
                return {};
            }
        } sink;
        auto target = std::ref(static_cast<RenderCallback&>(sink));
        auto parameters = Json::parse(R"({
            "persistentAudio":"/sfx/interface/voice_on.ogg:invalid",
            "periodicActions":[{"action":"actions","time":0,"repeat":true,"list":[
                {"action":"particle","specification":"missing-media-probe"},
                {"action":"light","color":"not-a-color"},
                {"action":"sound","options":[]},
                {"action":"sound","options":["/sfx/interface/voice_on.ogg:invalid",
                                             "/sfx/interface/voice_on.ogg"]},
                {"action":"light","color":[255,0,0]}
            ]}],
            "actionOnReap":[
                {"action":"loop","count":2,"body":[
                    {"action":"particle","specification":{"type":"text","text":"prefix"}},
                    {"action":"sound","options":[false]},
                    {"action":"projectile","type":"media-probe"}
                ]},
                {"action":"sound","options":["/sfx/interface/voice_on.ogg"]},
                {"action":"particle","specification":{"type":"text","text":"tail"}}
            ],
            "actionOnTimeout":[{"action":"particle","specification":{"type":"text","text":"timeout"}}]
        })");
        ASSERT_TRUE(parameters);
        auto shot = (*catalog)->create_projectile("media-probe", *parameters);
        ASSERT_TRUE(shot) << shot.error().what();
        (*shot)->set_initial_position({64, 64});
        auto initialized = (*shot)->init(world, 16318, EntityMode::Master);
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE((*shot)->uninit()); });

        // Draw the same broken clip twice, then its healthy sibling. No rerolls,
        // no loop from the bad persistent path and no repeated particle warning.
        std::uint64_t seed = 0;
        for (; seed < 128; ++seed) {
            RandomSource probe(seed);
            if (probe.uniform_uint(1) == 0 && probe.uniform_uint(1) == 0 &&
                probe.uniform_uint(1) == 1)
                break;
        }
        ASSERT_LT(seed, 128u);
        RandomSource oracle(seed);
        root.random().seed(seed);
        for (unsigned tick = 1; tick <= 3; ++tick) {
            (void)oracle.uniform_uint(1);
            auto updated = (*shot)->update(1.0f / 60, tick);
            ASSERT_TRUE(updated) << updated.error().what();
            ASSERT_TRUE((*shot)->collect_render_events(sink));
            ASSERT_TRUE((*shot)->render_light_sources(sink));
            EXPECT_EQ(sink.redLights, tick);
            EXPECT_EQ(sink.sounds.size(), tick == 3 ? 1u : 0u);
        }
        EXPECT_EQ(warnings->unknownParticle.load(), 1u);
        EXPECT_EQ(root.random().next_u64(), oracle.next_u64());

        auto before = world.entity_ids().size();
        sink.rejectNext = true;
        auto rejected = (*shot)->destroy(target);
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().is<JsonException>());
        EXPECT_EQ(world.entity_ids().size(), before + 2);
        EXPECT_EQ(sink.text, (StringList{"prefix", "prefix"}));
        ASSERT_TRUE((*shot)->destroy(target));
        ASSERT_TRUE((*shot)->destroy(target));
        EXPECT_EQ(world.entity_ids().size(), before + 2);
        EXPECT_EQ(sink.text, (StringList{"prefix", "prefix", "tail", "timeout"}));
        ASSERT_EQ(sink.sounds.size(), 2u);
        EXPECT_EQ(sink.sounds.back(), sink.refused);

        auto malformed = Json::parse(R"({"actionOnReap":[
            {"action":"particle","specification":false},
            {"action":"sound","options":["/sfx/interface/voice_on.ogg"]},
            {"action":"projectile","type":false},
            {"action":"particle","specification":{"type":"text","text":"unreachable"}}
        ]})");
        ASSERT_TRUE(malformed);
        auto strict = (*catalog)->create_projectile("media-probe", *malformed);
        ASSERT_TRUE(strict);
        ASSERT_TRUE((*strict)->init(world, 16319, EntityMode::Master));
        auto closeStrict = make_scope_exit([&] { EXPECT_TRUE((*strict)->uninit()); });
        sink.rejectNext = true;
        auto combined = (*strict)->destroy(target);
        ASSERT_FALSE(combined);
        EXPECT_TRUE(combined.error().has_related_error());
        auto gameplay = (*strict)->destroy(target);
        ASSERT_FALSE(gameplay);
        EXPECT_TRUE(gameplay.error().is<JsonException>());
        EXPECT_FALSE(gameplay.error().has_related_error());
        ASSERT_EQ(sink.sounds.size(), 3u);
        EXPECT_EQ(sink.sounds.back(), sink.refused);
        EXPECT_EQ(sink.text, (StringList{"prefix", "prefix", "tail", "timeout"}));

        // A replica only runs the visual half of spawnMonster. A failed warning
        // must still interrupt the action cursor, without caching the rejection.
        auto remote = Json::parse(R"({"actionOnReap":[
            {"action":"spawnmonster","type":"unused","particle":false},
            {"action":"particle","specification":"missing-media-probe-replica"},
            {"action":"particle","specification":{"type":"text","text":"replica"}}
        ]})");
        ASSERT_TRUE(remote);
        auto replica = (*catalog)->create_projectile("media-probe", *remote);
        ASSERT_TRUE(replica);
        ASSERT_TRUE((*replica)->init(world, 16320, EntityMode::Slave));
        auto closeReplica = make_scope_exit([&] { EXPECT_TRUE((*replica)->uninit()); });
        warnings->rejectNext = true;
        auto failedWarning = (*replica)->destroy(target);
        ASSERT_FALSE(failedWarning);
        EXPECT_TRUE(failedWarning.error().has_related_error());
        EXPECT_EQ(sink.text, (StringList{"prefix", "prefix", "tail", "timeout"}));
        ASSERT_TRUE((*replica)->destroy(target));
        EXPECT_EQ(warnings->unknownParticle.load(), 3u);
        EXPECT_EQ(sink.text, (StringList{"prefix", "prefix", "tail", "timeout", "replica"}));
    });

}  // namespace
