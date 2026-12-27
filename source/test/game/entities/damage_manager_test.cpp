#include "gtest/gtest.h"

import std;
import star.actor_movement_controller;
import star.algorithm;
import star.anchorable_entity;
import star.damage;
import star.damage_manager;
import star.damage_types;
import star.byte_array;
import star.client_context;
import star.content_runtime;
import star.data_stream;
import star.data_stream_devices;
import star.status_types;
import star.entity;
import star.entity_map;
import star.entity_registry;
import star.entity_rendering_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.line;
import star.list;
import star.logging;
import star.lua;
import star.object;
import star.object_database;
import star.message_types;
import star.mixer;
import star.monster;
import star.monster_database;
import star.movement_controller;
import star.status_controller;
import star.net_packets;
import star.npc;
import star.npc_database;
import star.particle;
import star.physics_entity;
import star.poly;
import star.projectile;
import star.projectile_database;
import star.rect;
import star.root;
import star.simulation_batches;
import star.sky;
import star.string;
import star.test_universe;
import star.universe_client;
import star.vector;
import star.world_client;
import star.world_geometry;
import star.world_render_data;
import star.world_server;
import star.world_template;

using namespace Star;

namespace {

TEST(DamageSourceTest, PreparedKnockbackUsesTranslatedCenterAndLiveWrappedPositions) {
    DamageSource source;
    source.damageArea = PolyF(RectF(-1, -1, 1, 1));
    source.translate({99, 10});
    source.knockback = 4.f;
    auto plan = source.prepare_knockback();
    auto const& radial = std::get<DamageSource::RadialKnockback>(plan);
    WorldGeometry geometry(100, 50);
    auto right = radial.momentum(geometry, {1, 10});
    auto left = radial.momentum(geometry, {97, 10});
    EXPECT_FLOAT_EQ(right[0], 4.f);
    EXPECT_FLOAT_EQ(left[0], -4.f);
    EXPECT_EQ(right[1], 0.f);
    EXPECT_EQ(left[1], 0.f);

    source.damageArea = Line2F(Vec2F(3, 2), Vec2F(3, 6));
    auto line = std::get<Vec2F>(source.prepare_knockback());
    EXPECT_EQ(line[0], 0.f);
    EXPECT_FLOAT_EQ(line[1], 4.f);
    source.knockback = Vec2F(-3, 2);
    EXPECT_EQ(std::get<Vec2F>(source.prepare_knockback()), Vec2F(-3, 2));
    source.knockback = 0.f;
    EXPECT_EQ(std::get<Vec2F>(source.prepare_knockback()), Vec2F());
}

enum class Phase { Query, Hit, Damage, Notify };
using Event = std::tuple<Phase, EntityId, EntityId>;
using Trace = std::vector<Event>;

class TickEntity : public Entity {
public:
    TickEntity(Root& root, Trace& trace, TeamType team) : Entity(root), trace_(trace) {
        set_team(EntityDamageTeam(team));
        set_persistent(false);
    }

    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return center;
    }
    RectF meta_bound_box() const override {
        return bounds;
    }
    using Entity::set_team;
    using Entity::set_unique_id;
    Vec2F center{1024, 1024};
    RectF bounds{-1, -1, 1, 1};

    bool dying = false;
    std::expected<bool, StarException> should_destroy() const override {
        return dying;
    }

    std::expected<List<DamageSource>, StarException> damage_sources() const override {
        return sources;
    }

    std::expected<std::optional<HitType>, StarException>
    query_hit(DamageSource const& source) const override {
        trace_.emplace_back(Phase::Query, entity_id(), source.sourceEntityId);
        if (onQuery) {
            if (auto result = onQuery(entity_id()); !result)
                return std::unexpected(std::move(result.error()));
        }
        return HitType::StrongHit;
    }

    std::expected<void, StarException> hit_other(EntityId targetId,
                                                 DamageRequest const& request) override {
        trace_.emplace_back(Phase::Hit, entity_id(), targetId);
        EXPECT_EQ(request.hitType, HitType::StrongHit);
        if (onHit)
            return onHit(targetId);
        return {};
    }

    std::expected<List<DamageNotification>, StarException>
    apply_damage(DamageRequest const& request) override {
        trace_.emplace_back(Phase::Damage, entity_id(), request.sourceEntityId);
        return List<DamageNotification>{{request.sourceEntityId, entity_id(), position(),
                                         request.damage, request.damage, request.hitType,
                                         request.damageSourceKind, "flesh"}};
    }

    std::expected<void, StarException>
    damaged_other(DamageNotification const& notification) override {
        trace_.emplace_back(Phase::Notify, entity_id(), notification.targetEntityId);
        return {};
    }

    List<DamageSource> sources;
    std::function<std::expected<void, StarException>(EntityId)> onQuery;
    std::function<std::expected<void, StarException>(EntityId)> onHit;
private:
    Trace& trace_;
};

std::expected<std::shared_ptr<WorldServer>, StarException> damage_world(Root& root) {
    auto file = File::ephemeral_file(root.random());
    if (!file)
        return std::unexpected(std::move(file.error()));
    auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*file));
    if (world)
        (*world)->set_spawning_enabled(false);
    return world;
}

DamageSource damage_source(EntityId origin) {
    DamageSource source;
    source.team = EntityDamageTeam(TeamType::Friendly);
    source.damageArea = PolyF(RectF(-1, -1, 1, 1));
    source.trackSourceEntity = true;
    source.sourceEntityId = origin;
    source.damageType = DamageType::Damage;
    source.damage = 3.5f;
    source.damageSourceKind = "test-hit";
    return source;
}

const GameTestRegistration SERVER_ENTITY_FAILURES(
    "EntityDiagnostic", "ServerPreservesAssignedIdAcrossRollbackAndUninit", [](GameTest& fixture) {
        enum class Fault { Init, Update, ShouldDestroy, None };
        struct FailingEntity final : TickEntity {
            FailingEntity(Root& root, Trace& trace, EntityType type)
                : TickEntity(root, trace, TeamType::Friendly),
                  type_(type) {}
            EntityType entity_type() const override {
                return type_;
            }
            std::expected<void, StarException> init(World& world, EntityId id,
                                                    EntityMode mode) override {
                if (fault == Fault::Init)
                    return std::unexpected(EntityException("rejected before binding", false));
                return Entity::init(world, id, mode);
            }
            std::expected<void, StarException> update(float, std::uint64_t) override {
                if (fault == Fault::Update)
                    return std::unexpected(EntityException("tick failed", false));
                return {};
            }
            std::expected<bool, StarException> should_destroy() const override {
                if (fault == Fault::ShouldDestroy)
                    return std::unexpected(EntityException("death check failed", false));
                return TickEntity::should_destroy();
            }
            MessageResponseResult receive_message(ConnectionId, String const&,
                                                  JsonArray const&) override {
                return std::unexpected(EntityException("message failed", false));
            }
            std::expected<void, StarException> uninit() override {
                auto result = Entity::uninit();
                if (!result)
                    return result;
                return std::unexpected(EntityException("failed after detach", false));
            }
            Fault fault = Fault::Init;
        private:
            EntityType const type_;
        };
        Trace trace;
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*world)->set_world_id("CelestialWorld:10:20:30:1");
        for (auto const& [type, name] : ENTITY_TYPE_NAMES) {
            SCOPED_TRACE(name);
            auto entity = std::make_shared<FailingEntity>(fixture.root(), trace, type);
            entity->set_unique_id(String("diagnostic-target"));
            auto check = [&](StarException const& error, std::string_view stage,
                             std::string_view reason) {
                auto const& summary = *error.diagnostic_summary();
                if (stage == "register") {
                    EXPECT_TRUE(error.is<EntityMapException>());
                    EXPECT_TRUE(summary.reason.contains(reason));
                } else {
                    EXPECT_TRUE(error.is<EntityException>());
                    EXPECT_EQ(summary.reason, reason);
                }
                ASSERT_TRUE(summary.entity);
                auto const& detail = *summary.entity;
                EXPECT_EQ(detail.type, name);
                EXPECT_EQ(detail.id, 101);
                EXPECT_EQ(detail.mode, "Master");
                EXPECT_EQ(detail.world, "CelestialWorld:10:20:30:1");
                EXPECT_EQ(detail.stage, stage);
                EXPECT_EQ(detail.uniqueId, type == EntityType::Player ? "" : "diagnostic-target");
                EXPECT_EQ(detail.position.has_value(), stage != "init" && stage != "uninit");
            };
            auto rejected = (*world)->add_entity(entity, 101);
            ASSERT_FALSE(rejected);
            check(rejected.error(), "init", "rejected before binding");
            EXPECT_TRUE(rejected.error().what().contains("failed after detach"));
            EXPECT_FALSE((*world)->entity(101));
            EXPECT_FALSE(entity->in_world());

            // Fail after binding but before publication. Cleanup must not replace
            // the map error or make its snapshot follow the retried entity.
            entity->fault = Fault::Update;
            auto validBounds =
                std::exchange(entity->bounds,
                              RectF(0, 0, EntityMap::MAXIMUM_ENTITY_BOUND_BOX + 1.0f, 1));
            auto invalid = (*world)->add_entity(entity, 101);
            ASSERT_FALSE(invalid);
            EXPECT_FALSE((*world)->entity(101));
            EXPECT_FALSE(entity->in_world());
            entity->bounds = validBounds;
            entity->center = {1010, 1010};
            ASSERT_TRUE((*world)->add_entity(entity, 101));
            check(invalid.error(), "register", "bound box");
            EXPECT_TRUE(invalid.error().what().contains("failed after detach"));
            auto const& original = invalid.error().diagnostic_summary()->entity;
            ASSERT_TRUE(original && original->position);
            EXPECT_EQ((*original->position)[0], 1024);

            auto message = (*world)->send_entity_message(EntityId{101}, "probe", {});
            ASSERT_FALSE(message);
            check(message.error(), "receiveMessage", "message failed");
            auto const& triggers = message.error().diagnostic_summary()->triggers;
            ASSERT_TRUE(triggers && !triggers->frames.empty());
            auto const& receiver = triggers->frames.back();
            EXPECT_EQ(receiver.type, name);
            EXPECT_EQ(receiver.id, 101);
            EXPECT_EQ(receiver.operation, "message");
            EXPECT_EQ(receiver.detail, "probe");

            auto tick = (*world)->update(1.0f / 60);
            ASSERT_FALSE(tick);
            check(tick.error(), "update", "tick failed");
            entity->fault = Fault::ShouldDestroy;
            auto death = (*world)->update(1.0f / 60);
            ASSERT_FALSE(death);
            check(death.error(), "shouldDestroy", "death check failed");
            entity->fault = Fault::None;
            ASSERT_TRUE((*world)->update(1.0f / 60));
            EXPECT_EQ((*world)->entity(101), entity);

            auto removed = (*world)->remove_entity(101, false);
            ASSERT_FALSE(removed);
            check(removed.error(), "uninit", "failed after detach");
            EXPECT_FALSE((*world)->entity(101));
            EXPECT_FALSE(entity->in_world());
        }
    });

const GameTestRegistration ENTITY_ERROR_SNAPSHOT(
    "EntityDiagnostic", "RetainsOriginAfterDetachAndNestedPropagation", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        auto original = EntityException("invalid target", false);
        auto summary = *original.diagnostic_summary();
        summary.operation = "damage";
        summary.locations.push_back({"/scripts/hit.lua", 23, "test-provider"});
        summary.json = std::make_shared<ExceptionSummary::JsonDetail const>();
        auto failure = original.with_summary(summary);
        {
            TickEntity origin(fixture.root(), trace, TeamType::Friendly);
            origin.set_unique_id(String("boss\nmarker"));
            ASSERT_TRUE(origin.init(**world, 7, EntityMode::Master));
            origin.center = {12.5f, -42};
            failure =
                with_entity_context(std::move(failure), origin, "update", "CelestialWorld:1:2:3:4");
            origin.center = {0, 0};
            ASSERT_TRUE(origin.uninit());
        }
        TickEntity caller(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE(caller.init(**world, -9, EntityMode::Slave));
        auto nested = with_entity_context(failure.with_context("outer"), caller, "render");
        EXPECT_TRUE(nested.is<EntityException>());
        EXPECT_FALSE(original.diagnostic_summary()->entity);
        ASSERT_TRUE(nested.diagnostic_summary()->entity);
        EXPECT_EQ(nested.diagnostic_summary()->entity, failure.diagnostic_summary()->entity);
        EXPECT_EQ(nested.diagnostic_summary()->json, summary.json);
        auto brief = exception_summary(nested);
        EXPECT_NE(brief.find("Operation: damage"), std::string::npos);
        EXPECT_NE(brief.find("/scripts/hit.lua:23"), std::string::npos);
        EXPECT_NE(brief.find("test-provider"), std::string::npos);
        for (auto const& text : {brief, nested.what(), print_exception(nested, true)}) {
            EXPECT_NE(text.find("invalid target"), std::string::npos);
            auto pos = text.find("Entity: stagehand #7 (Master)");
            ASSERT_NE(pos, std::string::npos);
            EXPECT_EQ(text.find("Entity:", pos + 1), std::string::npos);
            EXPECT_NE(text.find("Stage: update"), std::string::npos);
            EXPECT_NE(text.find("boss\\nmarker"), std::string::npos);
            EXPECT_NE(text.find("Position: (12.5, -42)"), std::string::npos);
            EXPECT_NE(text.find("CelestialWorld:1:2:3:4"), std::string::npos);
            EXPECT_NE(text.find("JSON path: $"), std::string::npos);
        }
        auto slave = with_entity_context(original, caller, "render");
        EXPECT_NE(exception_summary(slave).find("stagehand #-9 (Slave)"), std::string::npos);
        ASSERT_TRUE(caller.uninit());
    });

const GameTestRegistration ENTITY_ERROR_PRIVACY(
    "EntityDiagnostic", "DetachedEntityOmitsBindingAndPrivateIdentifiers", [](GameTest& fixture) {
        Trace trace;
        TickEntity entity(fixture.root(), trace, TeamType::Friendly);
        entity.set_unique_id(String("0123456789abcdef0123456789abcdef"));
        auto error = with_entity_context(EntityException("init failed", false), entity, "init",
                                         "ClientShipWorld:0123456789abcdef0123456789abcdef");
        auto const& snapshot = error.diagnostic_summary()->entity;
        ASSERT_TRUE(snapshot);
        EXPECT_FALSE(snapshot->id);
        EXPECT_FALSE(snapshot->position);
        EXPECT_TRUE(snapshot->mode.empty());
        EXPECT_TRUE(snapshot->uniqueId.empty());
        EXPECT_EQ(snapshot->world, "ClientShipWorld");
        EXPECT_EQ(exception_report(error).find("0123456789abcdef"), std::string::npos);
    });

const GameTestRegistration ENTITY_REGISTRATION_LIFETIME(
    "EntityMap", "RegistrationDoesNotSurviveReuseOrCrossWorld", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 7, 7);
        EntityMap other({2048, 2048}, 7, 7);
        auto entity = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE(entity->init(**world, 7, EntityMode::Master));
        auto cleanup = make_scope_exit([&] {
            map.remove_entity(7);
            other.remove_entity(7);
            EXPECT_TRUE(entity->uninit());
        });
        EXPECT_FALSE(map.contains({}));
        ASSERT_TRUE(map.add_entity(entity));
        auto first = map.handle(7);
        EXPECT_EQ(map.resolve(first), entity);
        EXPECT_FALSE(map.add_entity(entity));
        EXPECT_TRUE(map.matches(first, *entity));
        EXPECT_EQ(map.remove_entity(first), entity);
        EXPECT_FALSE(map.resolve(first));
        ASSERT_TRUE(other.add_entity(entity));
        EXPECT_FALSE(other.remove_entity(first));
        EXPECT_EQ(other.remove_entity(7), entity);
        ASSERT_TRUE(map.add_entity(entity));
        auto second = map.handle(7);
        EXPECT_EQ(first.slot, second.slot);
        EXPECT_NE(first.generation, second.generation);
        EXPECT_FALSE(map.remove_entity(first));
        EXPECT_EQ(map.resolve(second), entity);
    });

const GameTestRegistration COMPONENT_BATCH(
    "EntityRegistry", "DenseBorrowSwapRemovalAndOrderedPlayback", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 4);
        auto& registry = map.registry();
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto create = [&](std::shared_ptr<Entity> const& entity) { return map.add_entity(entity); };
        auto remove = [&](EntityId id) { return map.remove_entity(id)->uninit(); };
        std::vector<std::shared_ptr<Entity>> entities;
        for (auto id : {1, 2, 3}) {
            auto entity = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
            ASSERT_TRUE(entity->init(**world, id, EntityMode::Master));
            entities.push_back(std::move(entity));
        }
        ASSERT_TRUE(EntityCommands::create_batch(entities, create));
        auto a = map.handle(1);
        auto b = map.handle(2);
        auto c = map.handle(3);
        struct History {
            EntityId previous = NULL_ENTITY_ID;
        };
        ASSERT_TRUE(registry.each_registered<History>(
            [](Entity& entity, History& history) { history.previous = entity.entity_id(); }));
        for (auto handle : {a, b, c})
            ASSERT_TRUE(registry.ensure<int>(handle, handle.id * 10));
        ASSERT_TRUE(registry.erase<int>(b));
        ASSERT_TRUE(registry.get<int>(c));
        EXPECT_EQ(registry.get<int>(c)->get(), 30);
        ASSERT_TRUE(registry.ensure<int>(b, 20));
        auto replacement = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE(replacement->init(**world, 2, EntityMode::Master));
        EntityCommands pending(registry);
        pending.attach(c, 3L);
        pending.attach(a, 1L);
        ASSERT_TRUE(pending.flush());
        std::vector<EntityId> joined;
        auto filtered = registry.query<int, long>(EntityRegistry::Optional<float>{},
                                                  EntityRegistry::Without<unsigned>{});
        filtered([&](EntityHandle h, int&, long const&, auto extra) {
            EXPECT_FALSE(extra);
            joined.push_back(h.id);
        });
        EXPECT_EQ(joined, (std::vector<EntityId>{1, 3}));
        joined.clear();
        pending.attach(a, 2u);
        pending.attach(c, 4.f);
        ASSERT_TRUE(pending.flush());
        filtered([&](EntityHandle h, int&, long const&, auto extra) {
            ASSERT_TRUE(extra);
            EXPECT_EQ(extra->get(), 4.f);
            joined.push_back(h.id);
        });
        EXPECT_EQ(joined, (std::vector<EntityId>{3}));
        joined.clear();
        registry.query<int, long>()([&](EntityHandle handle, int& value, long const& input) {
            EXPECT_EQ(value, input * 10);
            joined.push_back(handle.id);
            pending.erase<long>(handle);
            EXPECT_FALSE(pending.flush());
        });
        EXPECT_EQ(joined, (std::vector<EntityId>{1, 3}));
        ASSERT_TRUE(pending.flush());
        EXPECT_FALSE(registry.get<long>(c));
        std::vector<EntityId> visited;
        registry.each<int>([&](EntityHandle handle, int& value) {
            visited.push_back(handle.id);
            if (handle != a)
                return;
            pending.destroy(b, remove);
            pending.create(replacement, create);
            pending.attach(b, 77);
            pending.destroy(b, remove);
            pending.erase<int>(a);
            pending.attach(a, std::make_unique<int>(42));
            EXPECT_FALSE(pending.flush());
            EXPECT_FALSE(registry.erase<int>(c));
            EXPECT_FALSE(registry.ensure<double>(a, 2.0));
            EXPECT_TRUE(remove(3));
            EXPECT_FALSE(registry.get<int>(c));
            EXPECT_EQ(value, 10);
        });
        EXPECT_EQ(visited, (std::vector<EntityId>{1, 2}));
        ASSERT_TRUE(pending.flush());
        EXPECT_EQ(map.entity(2), replacement);
        std::vector<EntityId> surviving;
        ASSERT_TRUE(registry.each_registered<History>([&](Entity& entity, History& history) {
            surviving.push_back(entity.entity_id());
            EXPECT_EQ(history.previous, entity.entity_id() == 1 ? 1 : NULL_ENTITY_ID);
        }));
        std::ranges::sort(surviving);
        EXPECT_EQ(surviving, (std::vector<EntityId>{1, 2}));
        EXPECT_FALSE(registry.ensure<int>(b, 11));
        EXPECT_FALSE(registry.get<int>(map.handle(2)));
        EXPECT_FALSE(registry.get<int>(a));
        auto current = std::as_const(registry).get<std::unique_ptr<int>>(a);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current->get(), 42);
        auto failed = registry.each<std::unique_ptr<int>>(
            [&](EntityHandle handle, auto&) -> std::expected<void, StarException> {
                pending.destroy(handle, [&](EntityId id) {
                    pending.attach(map.handle(2), 51);
                    EXPECT_FALSE(pending.flush());
                    return remove(id);
                });
                pending.create(replacement, create);  // duplicate registration
                pending.destroy(map.handle(2), remove);
                return std::unexpected(StarException("end visit"));
            });
        EXPECT_FALSE(failed);
        EXPECT_FALSE(pending.flush());
        EXPECT_FALSE(map.contains(a));
        EXPECT_EQ(map.entity(2), replacement);
        EXPECT_FALSE(registry.get<int>(map.handle(2)));
        ASSERT_TRUE(pending.flush());
        ASSERT_TRUE(registry.get<int>(map.handle(2)));
        EXPECT_EQ(registry.get<int>(map.handle(2))->get(), 51);
        auto deaths = std::array{b, map.handle(2), map.handle(2)};
        ASSERT_TRUE(EntityCommands::destroy_batch(registry, deaths, remove));
        EXPECT_EQ(map.size(), 0u);
        registry.each<int>([](EntityHandle, int&) { ADD_FAILURE() << "retired component"; });
    });

const GameTestRegistration REGISTRY_TEARDOWN(
    "EntityRegistry", "ReentrantTeardownSkipsRetiredRowsAndPopulatesReplacement",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        struct Observer {
            std::function<void()> onRelease;
            ~Observer() {
                onRelease();
            }
        };
        for (bool deferred : {false, true}) {
            SCOPED_TRACE(deferred);
            EntityMap map({2048, 2048}, 1, 1);
            auto& registry = map.registry();
            auto make = [&] {
                return std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
            };
            auto original = make();
            auto replacement = make();
            ASSERT_TRUE(original->init(**world, 1, EntityMode::Master));
            ASSERT_TRUE(replacement->init(**world, 1, EntityMode::Master));
            auto cleanup = make_scope_exit([&] {
                map.remove_entity(1);
                EXPECT_TRUE(original->uninit());
                EXPECT_TRUE(replacement->uninit());
            });
            ASSERT_TRUE(map.add_entity(original));
            auto old = map.handle(1);
            ASSERT_TRUE(registry.ensure<int>(old, 12));
            std::vector<EntityHandle> scanned;
            auto observer = std::make_unique<Observer>();
            observer->onRelease = [&] {
                ASSERT_TRUE(map.add_entity(replacement));
                // The old int is still in its pool. Its presence must neither
                // count as the replacement's row nor expose the retired owner.
                registry.each<int>([&](EntityHandle handle, int&) { scanned.push_back(handle); });
                EXPECT_TRUE(scanned.empty());
                ASSERT_TRUE(registry.each_registered<int>(
                    [&](EntityHandle handle, Entity& owner, int& value) {
                        scanned.push_back(handle);
                        EXPECT_EQ(std::addressof(owner), replacement.get());
                        EXPECT_EQ(value, 0);
                        value = 34;
                    }));
            };
            ASSERT_TRUE(registry.ensure<std::unique_ptr<Observer>>(old, std::move(observer)));
            if (deferred) {
                auto failed = map.for_each_live(
                    [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                        EXPECT_EQ(map.remove_entity(handle), original);
                        EXPECT_FALSE(map.entity(1));
                        return std::unexpected(StarException("stop after retirement"));
                    });
                EXPECT_FALSE(failed);
            } else {
                EXPECT_EQ(map.remove_entity(old), original);
            }
            auto current = map.handle(1);
            EXPECT_EQ(scanned, (std::vector<EntityHandle>{current}));
            EXPECT_FALSE(registry.get<int>(old));
            auto value = registry.get<int>(current);
            ASSERT_TRUE(value);
            EXPECT_EQ(value->get(), 34);
        }
    });

const GameTestRegistration ENTITY_NESTED_BORROW(
    "EntityMap", "NestedRemovalDefersReleaseAndSkipsReplacementOnFailure", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 2);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto insert = [&](EntityId id) -> std::expected<void, StarException> {
            auto entity = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
            if (auto init = entity->init(**world, id, EntityMode::Master); !init)
                return init;
            return map.add_entity(std::move(entity));
        };
        ASSERT_TRUE(insert(1));
        ASSERT_TRUE(insert(2));
        std::weak_ptr<Entity> first = map.entity(1);
        auto second = map.handle(2);
        int outer = 0;
        int inner = 0;
        auto updated = map.update_all_entities(
            [&](EntityHandle handle, auto const& current) -> std::expected<void, StarException> {
                ++outer;
                EXPECT_EQ(handle.id, 1);
                auto visited =
                    map.for_each_entity(RectF(1020, 1020, 1028, 1028),
                                        [&](auto const& borrowed)
                                            -> std::expected<void, StarException> {
                                            ++inner;
                                            for (auto removed : {handle, second}) {
                                                auto owner = map.remove_entity(removed);
                                                if (!owner)
                                                    return std::unexpected(
                                                        StarException("missing registration"));
                                                if (auto result = owner->uninit(); !result)
                                                    return result;
                                            }
                                            EXPECT_FALSE(first.expired());
                                            EXPECT_EQ(borrowed->entity_id(), NULL_ENTITY_ID);
                                            return insert(2);
                                        });
                if (!visited)
                    return visited;
                EXPECT_FALSE(first.expired());
                EXPECT_EQ(current->entity_id(), NULL_ENTITY_ID);
                EXPECT_FALSE(map.contains(second));
                EXPECT_TRUE(map.contains(map.handle(2)));
                return {};
            },
            [](auto const& a, auto const& b) { return a->entity_id() < b->entity_id(); });
        ASSERT_TRUE(updated) << updated.error().what();
        EXPECT_EQ(inner, 1);
        EXPECT_EQ(outer, 1);
        EXPECT_TRUE(first.expired());
        std::weak_ptr<Entity> replacement = map.entity(2);
        auto failed = map.for_each_live(
            [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                auto owner = map.remove_entity(handle);
                if (auto result = owner->uninit(); !result)
                    return result;
                return std::unexpected(StarException("abort traversal"));
            });
        EXPECT_FALSE(failed);
        EXPECT_TRUE(replacement.expired());
        EXPECT_EQ(map.size(), 0u);
        ASSERT_TRUE(insert(1));
        EXPECT_TRUE(map.update_all_entities());
    });

const GameTestRegistration ACTIVITY_VIEWS(
    "EntityMap", "ActivityKeepsMapOrderAndIndependentViewsAcrossNestedReuse",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        struct Participant final : TickEntity {
            Participant(Root& root, Trace& trace, TickActivity activity)
                : TickEntity(root, trace, TeamType::Friendly),
                  activity(activity) {}
            TickActivity tick_activity() const noexcept override {
                return activity;
            }
            TickActivity activity;
        };
        EntityMap map({2048, 2048}, 1, 64);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto insert = [&](EntityId id,
                          Entity::TickActivity activity) -> std::expected<void, StarException> {
            auto owner = std::make_shared<Participant>(fixture.root(), trace, activity);
            if (auto init = owner->init(**world, id, EntityMode::Master); !init)
                return init;
            return map.add_entity(owner);
        };
        for (EntityId id = 1; id <= 32; ++id)
            ASSERT_TRUE(insert(id, {id % 2 == 0, id % 3 == 0}));
        using C = EntityMap::Capability;
        auto expected = [&](C capability) {
            std::vector<EntityHandle> handles;
            for (auto id : map.entity_ids()) {
                auto active = map.entity(id)->tick_activity();
                if (capability == C::Damage ? active.damage : active.renderEvents)
                    handles.push_back(map.handle(id));
            }
            return handles;
        };
        auto check = [&](C capability) {
            std::vector<EntityHandle> observed;
            EXPECT_TRUE(map.for_each_live(
                [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                    observed.push_back(handle);
                    return {};
                },
                {}, capability));
            EXPECT_EQ(observed, expected(capability));
        };
        check(C::Damage);
        check(C::RenderEvents);
        auto before = expected(C::Damage);
        ASSERT_GE(before.size(), 3u);
        auto retired = before.back();
        auto events = map.entity(retired.id)->tick_activity().renderEvents;
        std::vector<EntityHandle> outer;
        auto result = map.for_each_live(
            [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                outer.push_back(handle);
                if (outer.size() == 1) {
                    auto removed = map.remove_entity(retired);
                    if (auto uninit = removed->uninit(); !uninit)
                        return uninit;
                    if (auto added = insert(retired.id, {true, !events}); !added)
                        return added;
                    check(C::Damage);
                    check(C::RenderEvents);
                }
                return {};
            },
            {}, C::Damage);
        ASSERT_TRUE(result);
        before.pop_back();
        EXPECT_EQ(outer, before);
        EXPECT_NE(map.handle(retired.id), retired);
        check(C::RenderEvents);
        check(C::Damage);
        auto ordered = expected(C::Damage);
        outer.clear();
        auto failed = map.for_each_live(
            [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                outer.push_back(handle);
                if (outer.size() == 2)
                    return std::unexpected(StarException("stop"));
                return {};
            },
            {}, C::Damage);
        EXPECT_FALSE(failed);
        EXPECT_TRUE(std::ranges::equal(outer, ordered | std::views::take(2)));
        check(C::Damage);
    });

const GameTestRegistration COMPONENT_READERS(
    "EntityRegistry", "LateAcknowledgementCannotHideChangesFromIndependentReaders",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 1);
        auto owner = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE(owner->init(**world, 1, EntityMode::Master));
        ASSERT_TRUE(map.add_entity(owner));
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(map.remove_entity(1)->uninit()); });
        struct State {
            EntityChanges changes;
            EntityChanges::Cursor physics, display;
        };
        auto& registry = map.registry();
        auto handle = map.handle(1);
        auto state = registry.ensure<State>(handle);
        ASSERT_TRUE(state);
        auto& row = state->get();
        auto prior = row.changes.version();
        ASSERT_TRUE(row.changes.acknowledge(row.physics, prior));
        EXPECT_FALSE(row.changes.pending(row.physics));
        EXPECT_TRUE(row.changes.pending(row.display));
        row.changes.mark();
        EXPECT_FALSE(row.changes.acknowledge(row.display, prior));
        EXPECT_TRUE(row.changes.pending(row.display));
        ASSERT_TRUE(row.changes.acknowledge(row.display, row.changes.version()));
        EXPECT_TRUE(row.changes.pending(row.physics));
        EXPECT_FALSE(row.changes.pending(row.display));
        ASSERT_EQ(map.remove_entity(handle), owner);
        ASSERT_TRUE(map.add_entity(owner));
        EXPECT_FALSE(registry.get<State>(handle));
        auto next = registry.ensure<State>(map.handle(1));
        ASSERT_TRUE(next);
        EXPECT_TRUE(next->get().changes.pending(next->get().display));
    });

const GameTestRegistration LIVE_SCAN_ORDER(
    "EntityMap", "LiveScansKeepMapOrderAcrossNestedReplacementAndCustomSort",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 3);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto insert = [&](EntityId id) -> std::expected<void, StarException> {
            auto entity = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
            if (auto init = entity->init(**world, id, EntityMode::Master); !init)
                return init;
            return map.add_entity(std::move(entity));
        };
        for (auto id : {1, 2, 3})
            ASSERT_TRUE(insert(id));
        auto order = [&] {
            std::vector<EntityHandle> result;
            for (auto id : map.entity_ids())
                result.push_back(map.handle(id));
            return result;
        };
        auto record = [](auto& out) {
            return [&out](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                out.push_back(h);
                return {};
            };
        };
        auto initial = order();
        std::vector<EntityHandle> observed, nested;
        ASSERT_TRUE(map.for_each_live(record(observed)));
        ASSERT_EQ(observed, initial);
        auto retired = initial.back();
        observed.clear();
        ASSERT_TRUE(map.for_each_live(
            [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                observed.push_back(h);
                if (observed.size() != 1)
                    return {};
                auto removed = map.remove_entity(retired);
                if (!removed)
                    return std::unexpected(StarException("Lost pending registration"));
                if (auto closed = removed->uninit(); !closed)
                    return closed;
                if (auto added = insert(retired.id); !added)
                    return added;
                return map.for_each_live(record(nested));
            }));
        initial.pop_back();
        EXPECT_EQ(observed, initial);
        auto current = order();
        EXPECT_EQ(nested, current);
        EXPECT_NE(map.handle(retired.id), retired);
        observed.clear();
        ASSERT_TRUE(map.for_each_live(record(observed)));
        EXPECT_EQ(observed, current);

        // Sort in the opposite of the map's actual iteration order.
        observed.clear();
        ASSERT_TRUE(map.for_each_live(record(observed), [&](auto const& a, auto const& b) {
            return std::ranges::find(current, a->entity_id(), &EntityHandle::id) >
                   std::ranges::find(current, b->entity_id(), &EntityHandle::id);
        }));
        EXPECT_TRUE(std::ranges::equal(observed, current | std::views::reverse));
        observed.clear();
        ASSERT_TRUE(map.for_each_live(record(observed)));
        EXPECT_EQ(observed, current);
    });

const GameTestRegistration ORDERED_BOUNDS_REFRESH(
    "EntityMap", "TypeRefreshUpdatesClosedSeamAndKeepsBoundsOnFailure", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 1);
        auto mover = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        mover->center = {15, 1024};
        ASSERT_TRUE(mover->init(**world, 1, EntityMode::Master));
        auto cleanup = make_scope_exit([&] {
            map.remove_entity(1);
            EXPECT_TRUE(mover->uninit());
        });
        ASSERT_TRUE(map.add_entity(mover));
        auto probe = [&](float x, bool expected) {
            auto hits = map.entity_query(RectF(x, 1024, x, 1024));
            ASSERT_TRUE(hits) << hits.error().what();
            EXPECT_EQ(hits->size(), expected ? 1u : 0u);
        };
        ASSERT_TRUE(map.update_by_type({}));
        probe(16, true);
        mover->set_unique_id(String("stationary"));
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_EQ(map.unique_entity_id("stationary"), 1);
        mover->center = {0, 1024};
        ASSERT_TRUE(map.update_by_type({}));
        probe(16, false);
        probe(2047, true);
        probe(1, true);
        mover->center[1] = 0x1p40f;  // Outside the sector coordinate range.
        EXPECT_FALSE(map.update_by_type({}));
        probe(2047, true);
        EXPECT_FALSE(map.update_by_type({}));  // Failed input cannot become the cached box.
        mover->center = {15, 1024};
        ASSERT_TRUE(map.update_by_type({}));
        probe(2047, false);
        probe(16, true);
    });

const GameTestRegistration ACTOR_PUBLICATION(
    "EntityMap", "ActorCommitTracksLiveAnchorAndDoesNotOverwriteReplacement",
    [](GameTest& fixture) {
        struct Seat final : AnchorableEntity {
            explicit Seat(Root& root) : Entity(root) {
                point->position = {64, 1024};
                point->direction = Direction::Right;
                point->angle = 0;
            }
            EntityType entity_type() const override {
                return EntityType::Stagehand;
            }
            Vec2F position() const override {
                return point->position;
            }
            RectF meta_bound_box() const override {
                return {-1, -1, 1, 1};
            }
            std::size_t anchor_count() const override {
                return 1;
            }
            std::expected<std::shared_ptr<EntityAnchor const>, StarException>
            anchor(std::size_t) const override {
                return point;
            }
            std::shared_ptr<EntityAnchor> point = std::make_shared<EntityAnchor>();
        };
        struct Host final : TickEntity {
            using TickEntity::TickEntity;
            EntityType entity_type() const override {
                return EntityType::Player;
            }
        };
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto seat = std::make_shared<Seat>(fixture.root());
        ASSERT_TRUE((*world)->add_entity(seat, 101));
        auto npcs = fixture.root().content().get<NpcDatabase>();
        ASSERT_TRUE(npcs);
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(variant);
        variant->scripts.clear();
        auto npc = (*npcs)->create_npc(std::move(*variant));
        ASSERT_TRUE(npc);
        ASSERT_TRUE((*npc)->init(**world, 1, EntityMode::Master));
        auto release = make_scope_exit([&] { EXPECT_TRUE((*npc)->uninit()); });
        auto& controller = (*npc)->movement_controller();
        ASSERT_TRUE(controller.set_anchor_state({seat->entity_id(), 0}));
        Trace trace;
        EntityMap map({2048, 2048}, 1, 2);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                if (auto owner = map.remove_entity(id); owner != *npc)
                    EXPECT_TRUE(owner->uninit());
        });
        ASSERT_TRUE(map.add_entity(*npc));
        auto observer = std::make_shared<Host>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE(observer->init(**world, 2, EntityMode::Master));
        ASSERT_TRUE(map.add_entity(observer));
        auto probe = [&](float x, bool hit) {
            auto hits = map.entity_query(RectF(x, 1024, x, 1024));
            ASSERT_TRUE(hits);
            EXPECT_EQ(hits->size(), hit ? 1u : 0u);
            if (!hits->empty())
                EXPECT_EQ(hits->front(), map.entity(1));
        };
        probe(2047, false);
        probe(64, true);
        std::pmr::vector<EntityHandle> removals;
        EntityMap::MotionUpdate motion{1.f / 60,
                                       fixture.root().simulation_batches(),
                                       (*world)->geometry(),
                                       {},
                                       std::ref(removals)};
        auto first = map.handle(1);
        bool observed = false;
        auto update = map.update_by_type(
            [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                if (h == first) {
                    // Moving the live anchor writes no position columns.
                    seat->point->position = {0, 1024};
                    probe(2047, false);
                    probe(64, true);
                } else {
                    observed = true;
                    probe(2047, true);
                    probe(64, false);
                }
                return {};
            },
            motion);
        ASSERT_TRUE(update) << update.error().what();
        EXPECT_TRUE(observed);
        ASSERT_TRUE(controller.reset_anchor_state());
        ASSERT_TRUE(map.update_all_entities());
        probe(2047, false);
        probe(64, true);

        auto replacement = std::make_shared<Host>(fixture.root(), trace, TeamType::Friendly);
        replacement->center = {128, 1024};
        ASSERT_TRUE(replacement->init(**world, 1, EntityMode::Master));
        ASSERT_TRUE(map.update_by_type(
            [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                if (h != first)
                    return {};
                EXPECT_EQ(map.remove_entity(h), *npc);
                (*npc)->set_position({0, 1024});
                return map.add_entity(replacement);
            },
            motion));
        EXPECT_NE(map.handle(1), first);
        probe(2047, false);
        probe(128, true);
        probe(132, false);
        replacement->bounds = {-4, -4, 4, 4};
        ASSERT_TRUE(map.update_by_type({}, motion));
        probe(132, true);
    });

const GameTestRegistration RETIRED_PUBLICATION(
    "EntityMap", "PositionReadCanRetireAndReplaceItsOwnRegistration", [](GameTest& fixture) {
        struct Moving final : TickEntity {
            using TickEntity::TickEntity;
            mutable std::function<void()> onRead;
            Vec2F position() const override {
                if (auto retire = std::exchange(onRead, {}))
                    retire();
                return center;
            }
            RectF meta_bound_box() const override {
                EXPECT_TRUE(in_world());
                return bounds;
            }
        };
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 2);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto moving = std::make_shared<Moving>(fixture.root(), trace, TeamType::Friendly);
        auto replacement = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        replacement->center = {64, 1024};
        ASSERT_TRUE(moving->init(**world, 1, EntityMode::Master));
        ASSERT_TRUE(map.add_entity(moving));
        auto original = map.handle(1);
        moving->onRead = [&] {
            ASSERT_EQ(map.remove_entity(original), moving);
            ASSERT_TRUE(moving->uninit());
            ASSERT_TRUE(replacement->init(**world, 1, EntityMode::Master));
            ASSERT_TRUE(map.add_entity(replacement));
        };
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_FALSE(map.contains(original));
        EXPECT_EQ(map.entity(1), replacement);
        ASSERT_TRUE(map.update_by_type({}));
        auto hits = map.entity_query(RectF(63, 1023, 65, 1025));
        ASSERT_TRUE(hits);
        ASSERT_EQ(hits->size(), 1u);
        EXPECT_EQ(hits->front(), replacement);
    });

const GameTestRegistration TRACKED_PUBLICATION(
    "EntityMap", "TrackedBoundsAndIdentityRetryTogetherAfterConflict", [](GameTest& fixture) {
        struct Tracked final : TickEntity {
            using TickEntity::TickEntity;
            std::uint64_t revision = 1;
            std::uint64_t spatial_version() const noexcept override {
                return revision;
            }
        };
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 2);
        auto a = std::make_shared<Tracked>(fixture.root(), trace, TeamType::Friendly);
        auto b = std::make_shared<Tracked>(fixture.root(), trace, TeamType::Friendly);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        a->set_unique_id(String("old"));
        b->set_unique_id(String("taken"));
        ASSERT_TRUE(a->init(**world, 1, EntityMode::Master));
        ASSERT_TRUE(b->init(**world, 2, EntityMode::Master));
        ASSERT_TRUE(map.add_entity(a));
        ASSERT_TRUE(map.add_entity(b));
        a->center = {0, 1024};
        ++a->revision;
        a->set_unique_id(String("taken"));
        auto seam = RectF(2047, 1024, 2047, 1024);
        EXPECT_FALSE(map.update_by_type({}));
        EXPECT_FALSE(map.update_by_type({}));
        EXPECT_TRUE(map.entity_query(seam)->empty());
        EXPECT_EQ(map.unique_entity_id("old"), 1);
        EXPECT_EQ(map.unique_entity_id("taken"), 2);
        ASSERT_TRUE(map.remove_entity(2)->uninit());
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_EQ(map.entity_query(seam)->size(), 1u);
        EXPECT_EQ(map.unique_entity_id("taken"), 1);
        EXPECT_EQ(map.unique_entity_id("old"), NULL_ENTITY_ID);
        a->set_unique_id({});
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_EQ(map.unique_entity_id("taken"), NULL_ENTITY_ID);
    });

class MotionSource final : public PhysicsEntity {
public:
    MotionSource(Root& root, float x, bool source)
        : Entity(root),
          center(x, 1024),
          source_(source) {}

    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return center;
    }
    RectF meta_bound_box() const override {
        return {-1, -1, 1, 1};
    }
    bool can_affect_motion() const override {
        return source_;
    }

    Vec2F center;
private:
    bool source_;
};

const GameTestRegistration PHYSICS_REFRESH(
    "EntityMap", "PhysicsSourcesPublishClosedSeamBeforeNextTurnAndKeepLastValidBounds",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        EntityMap map({2048, 2048}, 1, 3);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto mover = std::make_shared<MotionSource>(fixture.root(), 15, true);
        auto edge = std::make_shared<MotionSource>(fixture.root(), 2047, true);
        auto inert = std::make_shared<MotionSource>(fixture.root(), 0, false);
        EntityId id = 1;
        for (auto const& actor : {mover, edge, inert}) {
            ASSERT_TRUE(actor->init(**world, id++, EntityMode::Master));
            ASSERT_TRUE(map.add_entity(actor));
        }
        auto probe = [&](float x, std::vector<EntityId> expected) {
            std::vector<EntityId> hits;
            auto result = map.for_each_entity(
                RectF(x, 1024, x, 1024),
                [&](auto const& actor) -> std::expected<void, StarException> {
                    hits.push_back(actor->entity_id());
                    return {};
                },
                EntityMap::Capability::Physics);
            ASSERT_TRUE(result) << result.error().what();
            std::ranges::sort(hits);
            EXPECT_EQ(hits, expected);
        };
        probe(16, {1});
        probe(0, {2});
        auto moved = map.update_all_entities(
            [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                if (handle.id == 1)
                    mover->center[0] = 0;
                if (handle.id == 2) {
                    probe(0, {1, 2});  // Warm neighborhood updated before this callback.
                    probe(16, {});
                    probe(2047, {1, 2});
                }
                return {};
            },
            [](auto const& a, auto const& b) { return a->entity_id() < b->entity_id(); });
        ASSERT_TRUE(moved) << moved.error().what();
        mover->center[1] = 0x1p40f;
        auto failed = map.update_by_type({});
        ASSERT_FALSE(failed);
        EXPECT_TRUE(std::string_view(failed.error().what()).contains("sector coordinate range"));
        probe(1, {1});
        auto invalid = map.for_each_entity(
            RectF(1, 0x1p40f, 2, 0x1p40f),
            [](auto const&) -> std::expected<void, StarException> {
                return std::unexpected(StarException("unexpected callback"));
            },
            EntityMap::Capability::Physics);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(std::string_view(invalid.error().what()).contains("sector coordinate range"));
        mover->center = {15, 1024};
        ASSERT_TRUE(map.update_by_type({}));
        probe(1, {});
        probe(16, {1});
        ASSERT_TRUE(map.remove_entity(1)->uninit());
        ASSERT_TRUE(map.remove_entity(2)->uninit());
        probe(0, {});
    });

const GameTestRegistration PHYSICS_REENTRANCY(
    "EntityMap", "PhysicsSourcesKeepPrimaryOrderAndErrorPrefixAcrossNestedIdReuse",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        EntityMap map({2048, 2048}, 1, 82);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto insert = [&](EntityId id) -> std::expected<void, StarException> {
            auto actor = std::make_shared<MotionSource>(fixture.root(), 0, id % 2 == 0);
            if (auto init = actor->init(**world, id, EntityMode::Master); !init)
                return init;
            return map.add_entity(actor);
        };
        for (EntityId id = 1; id <= 80; ++id)
            ASSERT_TRUE(insert(id));
        // Reuse a primary node that never belonged to the physics index.
        ASSERT_TRUE(map.remove_entity(1)->uninit());
        ASSERT_TRUE(insert(82));
        RectF window(-1, 1023, 1, 1025);
        auto reference = [&] {
            std::vector<EntityHandle> result;
            EXPECT_TRUE(map.for_each_live_in(window,
                                             [&](EntityHandle h, auto const&)
                                                 -> std::expected<void, StarException> {
                                                 if (h.id % 2 == 0)
                                                     result.push_back(h);
                                                 return {};
                                             }));
            return result;
        };
        auto expected = reference();
        ASSERT_EQ(expected.size(), 41u);
        auto retired = expected.back();
        expected.pop_back();
        std::vector<EntityHandle> outer, nested;
        auto visit = [&](EntityCallback const& callback) {
            return map.for_each_entity(window, callback, EntityMap::Capability::Physics);
        };
        auto result = visit([&](auto const& actor) -> std::expected<void, StarException> {
            outer.push_back(map.handle(actor->entity_id()));
            if (outer.size() != 1)
                return {};
            auto removed = map.remove_entity(retired);
            if (!removed)
                return std::unexpected(StarException("Missing pending source"));
            if (auto done = removed->uninit(); !done)
                return done;
            if (auto added = insert(retired.id); !added)
                return added;
            return visit([&](auto const& current) -> std::expected<void, StarException> {
                nested.push_back(map.handle(current->entity_id()));
                return {};
            });
        });
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(outer, expected);
        EXPECT_NE(map.handle(retired.id), retired);
        auto current = reference();
        ASSERT_EQ(current.size(), 41u);
        EXPECT_EQ(nested, current);
        std::vector<EntityHandle> prefix;
        auto failed = visit([&](auto const& actor) -> std::expected<void, StarException> {
            prefix.push_back(map.handle(actor->entity_id()));
            if (prefix.size() == 2)
                return std::unexpected(StarException("force evaluation failed"));
            return {};
        });
        ASSERT_FALSE(failed);
        EXPECT_TRUE(std::string_view(failed.error().what()).contains("force evaluation failed"));
        EXPECT_EQ(prefix, (std::vector<EntityHandle>{current[0], current[1]}));
    });

const GameTestRegistration REGIONAL_VISIBILITY(
    "EntityMap", "RegionVersionsCoverClosedEdgesOldBoundsAndReplacement", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 1);
        auto cleanup = make_scope_exit([&] {
            if (auto entity = map.remove_entity(1))
                EXPECT_TRUE(entity->uninit());
        });
        auto actor = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        actor->bounds = {0, 0, 0, 0};
        actor->center = {210, 210};
        ASSERT_TRUE(actor->init(**world, 1, EntityMode::Master));
        RectF near(120, 120, 300, 300), edge(211, 200, 216, 220);
        RectF west(0, 201, 3, 211), east(2040, 201, 2048, 211);
        auto revision = [&](RectF region) { return map.region_revision(region).value(); };
        auto empty = revision(near);
        auto seam = revision(east);
        ASSERT_TRUE(map.add_entity(actor));
        auto filled = revision(near);
        EXPECT_NE(filled, empty);
        auto outside = revision(edge);
        actor->center = {211, 210};
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_NE(revision(edge), outside);
        EXPECT_EQ(revision(near), filled);
        EXPECT_EQ(revision(east), seam);
        actor->center = {0, 210};
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_NE(revision(near), filled);
        EXPECT_NE(revision(east), seam);
        EXPECT_EQ(map.entity_query(east)->size(), 1u);
        auto wrapped = revision(west);
        actor->center = {2046, 210};
        actor->bounds = {0, 0, 4, 0};
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_NE(revision(west), wrapped);
        EXPECT_EQ(map.entity_query(west)->size(), 1u);
        wrapped = revision(west);
        auto old = map.handle(1);
        ASSERT_TRUE(map.remove_entity(old));
        EXPECT_NE(revision(west), wrapped);
        EXPECT_TRUE(map.entity_query(west)->empty());
        auto vacant = revision(west);
        ASSERT_TRUE(map.add_entity(actor));
        EXPECT_FALSE(map.contains(old));
        EXPECT_NE(revision(west), vacant);
        EXPECT_EQ(map.entity_query(west)->size(), 1u);
        auto below = revision({2045, -30, 2050, -10});
        actor->center[1] = -20;
        ASSERT_TRUE(map.update_by_type({}));
        EXPECT_NE(revision({2045, -30, 2050, -10}), below);
        EXPECT_TRUE(map.entity_query(west)->empty());
        // Supply runtime infinity and NaN bits, as in SpatialHash2DTest:
        // fast-math may discard a constant nonfinite float at the call site.
        for (auto bits : {0x7f800000u, 0x7fc00001u}) {
            volatile std::uint32_t input = bits;
            RectF invalid(0, 0, 10, 10);
            invalid.max()[1] = std::bit_cast<float>(static_cast<std::uint32_t>(input));
            ASSERT_EQ(std::bit_cast<std::uint32_t>(invalid.max()[1]), bits);
            EXPECT_FALSE(map.region_revision(invalid));
            EXPECT_FALSE(map.entity_query(invalid));
        }
    });

const GameTestRegistration MOVING_PERCEPTION(
    "EntityMap", "PerceptionWindowsKeepClosedSeamOrderAndLiveSelectors", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 8);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        std::vector<std::shared_ptr<TickEntity>> actors;
        for (float x : {2045.f, 2047.f, 0.f, 1.f, 3.f, 5.f, 9.f, 40.f}) {
            auto actor = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
            actor->center = {x, 1024};
            actor->bounds = x == 0 ? RectF(-1, -1, 1, 1) : RectF(0, 0, 0, 0);
            ASSERT_TRUE(actor->init(**world, EntityId(actors.size() + 1), EntityMode::Master));
            ASSERT_TRUE(map.add_entity(actor));
            actors.push_back(std::move(actor));
        }
        // Use the native spatial order, which is not necessarily registration order.
        auto all = map.entity_query(RectF(0, 1000, 2048, 1050));
        ASSERT_TRUE(all);
        ASSERT_EQ(all->size(), actors.size());
        auto check = [&](RectF bounds, std::initializer_list<EntityId> ids) {
            std::vector<EntityId> expected, visited;
            for (auto const& actor : *all)
                if (std::ranges::find(ids, actor->entity_id()) != ids.end())
                    expected.push_back(actor->entity_id());
            auto hits =
                map.entity_query(bounds,
                                 [&](auto const& actor) -> std::expected<bool, StarException> {
                                     visited.push_back(actor->entity_id());
                                     return false;
                                 });
            ASSERT_TRUE(hits) << hits.error().what();
            EXPECT_TRUE(hits->empty());
            EXPECT_EQ(visited, expected);
        };
        check({2045, 1023, 2048, 1025}, {1, 2, 3});
        check({2047, 1024, 2051, 1026}, {2, 3, 4, 5});
        check({-1, 1024, 3, 1026}, {2, 3, 4, 5});
        check({0, 1024, 5, 1024}, {3, 4, 5, 6});
        RectF window(1, 1023, 5, 1025);
        check(window, {3, 4, 5, 6});
        actors[3]->center[0] = 15;
        actors[6]->center[0] = 2;
        actors[7]->center[0] = 45;              // Unrelated movement.
        actors[0]->bounds = RectF(0, 0, 4, 0);  // Enter at x=1 from the opposite side.
        ASSERT_TRUE(map.update_by_type({}));
        check(window, {1, 3, 5, 6, 7});
        auto nearest = map.closest_entity({3, 1024}, 2);
        ASSERT_TRUE(nearest);
        EXPECT_EQ(*nearest, actors[4]);
        actors[4]->center[1] += 3;  // Live narrow phase changes before the next index refresh.
        nearest = map.closest_entity({3, 1024}, 2);
        ASSERT_TRUE(nearest);
        EXPECT_EQ(*nearest, actors[6]);
        check(window, {1, 3, 5, 6, 7});
        auto line = map.entity_line_query({1, 1024}, {5, 1024});
        ASSERT_TRUE(line);
        EXPECT_EQ(std::ranges::find(*line, actors[4]), line->end());
        actors[4]->center[1] -= 3;
        line = map.entity_line_query({1, 1024}, {5, 1024});
        ASSERT_TRUE(line);
        EXPECT_NE(std::ranges::find(*line, actors[4]), line->end());
    });

const GameTestRegistration PREPARED_WINDOWS(
    "EntityMap", "JoinedPerceptionAndDamageRespectSeamsReentryAndReplacement",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        struct Participant final : TickEntity {
            using TickEntity::TickEntity;
            EntityType entity_type() const override {
                return entity_id() % 3 ? EntityType::Monster : EntityType::Stagehand;
            }
            TickActivity tick_activity() const noexcept override {
                return {entity_id() % 5 != 0, false, entity_id() % 4 != 0};
            }
        };
        using C = EntityMap::Capability;
        EntityMap map({2048, 2048}, 1, 4096);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto make = [&](EntityId id, float x) {
            auto entity = std::make_shared<Participant>(fixture.root(), trace, TeamType::Friendly);
            entity->center[0] = x;
            EXPECT_TRUE(entity->init(**world, id, EntityMode::Master));
            EXPECT_TRUE(map.add_entity(entity));
            return entity;
        };
        for (EntityId id = 1; id <= 2048; ++id)
            make(id, id % 2 ? 2047 : 3);
        auto const owner = std::this_thread::get_id();
        RectF bounds(0, 1023, 2, 1025);
        auto scan = [&](C required, bool spatial, bool exhaustive) {
            std::vector<EntityHandle> result;
            auto collect = [&](EntityHandle handle,
                               auto const& entity) -> std::expected<void, StarException> {
                auto active = entity->tick_activity();
                if (required == C::Actor ? is_actor_type(entity->entity_type())
                    : spatial            ? active.hitTarget
                                         : active.damage)
                    result.push_back(handle);
                else
                    EXPECT_TRUE(exhaustive);
                return {};
            };
            auto capability = exhaustive ? C::Any : required;
            EXPECT_TRUE(spatial ? map.for_each_live_in(bounds, collect, capability)
                                : map.for_each_live(collect, {}, capability));
            return result;
        };
        auto check = [&] {
            for (bool spatial : {true, false})
                for (auto capability : {C::Actor, spatial ? C::DamageReceiver : C::Damage})
                    EXPECT_EQ(scan(capability, spatial, false), scan(capability, spatial, true));
        };
        check();
        check();
        // Invalidate the two global views and force the motion job into
        // the same wave. The detached shot is the sequential reference.
        auto db = fixture.root().content().get<ProjectileDatabase>();
        ASSERT_TRUE(db);
        Json options = JsonObject{{"scripts", JsonArray{}},
                                  {"periodicActions", JsonArray{}},
                                  {"acceleration", 4.f},
                                  {"movementSettings", JsonObject{{"collisionEnabled", false},
                                                                  {"gravityEnabled", false},
                                                                  {"frictionEnabled", false}}}};
        std::shared_ptr<Projectile> reference;
        auto release = make_scope_exit([&] {
            if (reference)
                EXPECT_TRUE(reference->uninit());
        });
        for (EntityId id = 3072; id <= 4096; ++id) {
            auto shot = (*db)->create_projectile("grenade", options);
            ASSERT_TRUE(shot);
            (*shot)->set_initial_position({2047.99f, 800});
            (*shot)->set_initial_velocity({4, 2});
            ASSERT_TRUE((*shot)->init(**world, id, EntityMode::Master));
            if (id == 3072)
                reference = *shot;
            else
                ASSERT_TRUE(map.add_entity(*shot));
        }
        constexpr float DT = 1.f / 60;
        ASSERT_TRUE(reference->update(DT, 1));
        EntityMap::MotionUpdate motion{DT, fixture.root().simulation_batches(),
                                       (*world)->geometry()};
        bool first = true;
        auto update = map.update_by_type(
            [&](EntityHandle handle, auto const& entity) -> std::expected<void, StarException> {
                EXPECT_EQ(std::this_thread::get_id(), owner);
                if (std::exchange(first, false))
                    check();
                if (handle.id == 4096)
                    return entity->update(DT, 1);
                return {};
            },
            motion);
        ASSERT_TRUE(update) << update.error().what();
        EXPECT_EQ(map.entity(4096)->position(), reference->position());
        auto before = scan(C::Actor, true, false);
        ASSERT_GT(before.size(), 256u);
        auto victim = before.back();
        std::vector<EntityHandle> outer;
        ASSERT_TRUE(map.for_each_live_in(
            bounds,
            [&](EntityHandle handle, auto const&) -> std::expected<void, StarException> {
                outer.push_back(handle);
                if (outer.size() == 1) {
                    EXPECT_TRUE(map.remove_entity(victim)->uninit());
                    make(victim.id, 3);
                    EXPECT_NE(map.handle(victim.id), victim);
                    check();
                    if (auto nested = map.update_by_type({}, motion); !nested)
                        return nested;
                    check();
                }
                return {};
            },
            C::Actor));
        before.pop_back();
        EXPECT_EQ(outer, before);
        // A spatial edit without a membership change must invalidate both
        // prepared windows, then restore the closed seam on the return trip.
        auto moving = make(2051, 2047);
        for (float x : {99.f, 2047.f}) {
            moving->center[0] = x;
            ASSERT_TRUE(map.update_by_type({}, motion));
            check();
            auto receivers = scan(C::DamageReceiver, true, false);
            EXPECT_EQ(std::ranges::contains(receivers, map.handle(2051)), x == 2047.f);
        }
    });

const GameTestRegistration SHARED_PERCEPTION(
    "EntityMap", "PerceptionWindowsPublishSimultaneousEntryExitAndOverflow", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        EntityMap map({2048, 2048}, 1, 34);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto mover = std::make_shared<MotionSource>(fixture.root(), 40, true);
        for (EntityId id = 1; id <= 34; ++id) {
            float x = id <= 31 ? 2 : id == 32 ? 2047 : 90;
            auto actor =
                id == 33 ? mover : std::make_shared<MotionSource>(fixture.root(), x, id % 2 == 0);
            ASSERT_TRUE(actor->init(**world, id, EntityMode::Master));
            ASSERT_TRUE(map.add_entity(actor));
        }
        // The full scan is too dense to cache. Filter its primary order by known membership.
        auto all = map.entity_query(RectF(0, 1023, 2048, 1025));
        ASSERT_TRUE(all);
        ASSERT_EQ(all->size(), 34u);
        using Capability = EntityMap::Capability;
        auto check = [&](RectF bounds, auto include, Capability required = Capability::Any) {
            std::vector<EntityId> expected, visited;
            for (auto const& actor : *all)
                if (include(actor->entity_id()))
                    expected.push_back(actor->entity_id());
            auto result = map.for_each_entity(
                bounds,
                [&](auto const& actor) -> std::expected<void, StarException> {
                    visited.push_back(actor->entity_id());
                    return {};
                },
                required);
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(visited, expected);
        };
        RectF west(-2, 1023, 3, 1025), east(0, 1023, 3, 1025);
        RectF edge(1, 1024, 1, 1024), remote(39, 1023, 41, 1025);
        auto probe = [&](bool moved) {
            auto seam = [&](EntityId id) { return id <= 32 || (moved && id == 33); };
            check(west, seam);
            check(edge, [&](EntityId id) { return id <= 31 || (moved && id == 33); });
            check(east, seam);
            check(remote, [&](EntityId id) { return !moved && id == 33; });
            check(
                east, [&](EntityId id) { return seam(id) && (id % 2 == 0 || id == 33); },
                Capability::Physics);
        };
        // West overlaps the first window, not the most recent one. Entities on
        // the closed strip boundary occur in both the retained and exposed sets.
        check(RectF(2, 1023, 41, 1025), [](EntityId id) { return id <= 31 || id == 33; });
        check(remote, [](EntityId id) { return id == 33; });
        probe(false);
        mover->center[0] = 0;
        ASSERT_TRUE(map.update_by_type({}));
        probe(true);
        mover->center[1] = 0x1p40f;
        EXPECT_FALSE(map.update_by_type({}));
        probe(true);
        mover->center = {40, 1024};
        ASSERT_TRUE(map.update_by_type({}));
        probe(false);
    });

const GameTestRegistration NESTED_PERCEPTION(
    "EntityMap", "PerceptionEditsKeepOuterSnapshotAndNestedErrorPrefix", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 40);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        auto add = [&](EntityId id) -> std::expected<void, StarException> {
            auto actor = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
            if (auto init = actor->init(**world, id, EntityMode::Master); !init)
                return init;
            return map.add_entity(std::move(actor));
        };
        for (auto id : {1, 2, 3})
            ASSERT_TRUE(add(id));
        RectF region(1020, 1020, 1028, 1028);
        auto initial = map.entity_query(region);
        ASSERT_TRUE(initial);
        ASSERT_EQ(initial->size(), 3u);
        auto retired = map.handle(initial->back()->entity_id());
        std::vector<EntityHandle> outer, nested;
        auto result =
            map.for_each_live_in(region,
                                 [&](EntityHandle handle,
                                     auto const&) -> std::expected<void, StarException> {
                                     outer.push_back(handle);
                                     if (outer.size() != 1)
                                         return {};
                                     auto removed = map.remove_entity(retired);
                                     if (!removed)
                                         return std::unexpected(
                                             StarException("Missing pending target"));
                                     if (auto done = removed->uninit(); !done)
                                         return done;
                                     if (auto added = add(retired.id); !added)
                                         return added;
                                     auto collected =
                                         map.for_each_live_in(region,
                                                              [&](EntityHandle h, auto const&)
                                                                  -> std::expected<void,
                                                                                   StarException> {
                                                                  nested.push_back(h);
                                                                  return {};
                                                              });
                                     if (!collected)
                                         return collected;
                                     // Displace the active window while its snapshot is borrowed.
                                     for (float x = 0; x < 256; x += 16) {
                                         auto empty = map.entity_query(RectF(x, 0, x, 1));
                                         if (!empty)
                                             return std::unexpected(std::move(empty.error()));
                                         EXPECT_TRUE(empty->empty());
                                     }
                                     return {};
                                 });
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_EQ(outer.size(), 2u);
        for (std::size_t i = 0; i < outer.size(); ++i)
            EXPECT_EQ(map.resolve(outer[i]), (*initial)[i]);
        EXPECT_NE(retired, map.handle(retired.id));
        auto fresh = map.entity_query(RectF(0, 0, 100, 100));
        ASSERT_TRUE(fresh && fresh->empty());
        fresh = map.entity_query(region);
        ASSERT_TRUE(fresh);
        ASSERT_EQ(nested.size(), 3u);
        ASSERT_EQ(fresh->size(), nested.size());
        for (std::size_t i = 0; i < nested.size(); ++i)
            EXPECT_EQ(map.resolve(nested[i]), (*fresh)[i]);

        std::vector<EntityId> prefix;
        auto failed =
            map.find_entity(region, [&](auto const& actor) -> std::expected<bool, StarException> {
                prefix.push_back(actor->entity_id());
                if (prefix.size() == 2)
                    return std::unexpected(StarException("selector failed"));
                return false;
            });
        ASSERT_FALSE(failed);
        EXPECT_TRUE(std::string_view(failed.error().what()).contains("selector failed"));
        EXPECT_EQ(prefix, (std::vector<EntityId>{nested[0].id, nested[1].id}));
        for (EntityId id = 4; id <= 40; ++id)
            ASSERT_TRUE(add(id));
        auto dense = map.entity_query(region);
        ASSERT_TRUE(dense);
        ASSERT_EQ(dense->size(), 40u);
        for (auto const& actor : *dense)
            EXPECT_EQ(map.entity(actor->entity_id()), actor);
    });

const GameTestRegistration REPLACEMENT_SURVIVES_TICK(
    "DamageManagerTest", "QueuedDeathCannotRetireReplacementDuringDamage", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto attacker = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        auto victim = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        auto replacement = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        victim->dying = true;
        ASSERT_TRUE((*world)->add_entity(attacker, 101));
        ASSERT_TRUE((*world)->add_entity(victim, 102));
        attacker->sources.push_back(damage_source(101));
        attacker->onHit = [&](EntityId id) -> std::expected<void, StarException> {
            if (auto removed = (*world)->remove_entity(id, false); !removed)
                return removed;
            return (*world)->add_entity(replacement, id);
        };
        auto tick = (*world)->update(1.0f / 60.0f);
        ASSERT_TRUE(tick) << tick.error().what();
        EXPECT_FALSE(victim->maybe_world());
        EXPECT_EQ((*world)->entity(102), replacement);
        EXPECT_TRUE(replacement->maybe_world());
    });

const GameTestRegistration DAMAGE_DIAGNOSTICS(
    "DamageManagerTest", "PreservesShooterAndAttributesLocalAndRemoteFailures",
    [](GameTest& fixture) {
        struct Target final : TickEntity {
            using TickEntity::TickEntity;
            std::expected<List<DamageNotification>, StarException>
            apply_damage(DamageRequest const& request) override {
                if (reject)
                    return std::unexpected(EntityException("damage rejected", false));
                return TickEntity::apply_damage(request);
            }
            bool reject = true;
        };
        struct Receiver final : TickEntity {
            using TickEntity::TickEntity;
            std::string_view trace_name() const noexcept override {
                return "replacement";
            }
            std::expected<void, StarException> damaged_other(DamageNotification const&) override {
                return std::unexpected(EntityException("notification rejected", false));
            }
        };

        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        auto causing = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        auto target = std::make_shared<Target>(fixture.root(), trace, TeamType::Enemy);
        {
            auto shooter = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
            ASSERT_TRUE((*world)->add_entity(shooter, 100));
            EntityTraceScope launch(*shooter, "shooter", "original");
            ASSERT_TRUE((*world)->add_entity(causing, 101));
        }
        ASSERT_TRUE((*world)->remove_entity(100, false));
        auto receiver = std::make_shared<Receiver>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->add_entity(receiver, 100));
        ASSERT_TRUE((*world)->add_entity(target, 102));
        auto source = damage_source(100);
        source.damageType = DamageType::IgnoresDef;
        causing->sources.push_back(source);
        DamageRequest request{HitType::StrongHit,
                              source.damageType,
                              source.damage,
                              {},
                              100,
                              source.damageSourceKind,
                              {}};

        auto check = [](auto const& result, EntityId id, std::string_view stage,
                        std::string_view origin) {
            ASSERT_FALSE(result);
            auto const& summary = *result.error().diagnostic_summary();
            ASSERT_TRUE(summary.entity);
            EXPECT_EQ(summary.entity->id, id);
            EXPECT_EQ(summary.entity->stage, stage);
            ASSERT_TRUE(summary.triggers);
            auto has = [&](EntityId actor, std::string_view operation, std::string_view detail) {
                return std::ranges::any_of(summary.triggers->frames, [&](auto const& frame) {
                    return frame.id == actor && frame.operation == operation &&
                           frame.detail == detail;
                });
            };
            if (origin == "damageSource")
                EXPECT_TRUE(has(100, "shooter", "original"));
            if (!origin.empty()) {
                EXPECT_TRUE(has(101, origin, "IgnoresDef"));
                EXPECT_TRUE(has(100, "attacker", ""));
                EXPECT_FALSE(std::ranges::any_of(summary.triggers->frames, [](auto const& frame) {
                    return frame.operation == "attacker" && frame.name == "replacement";
                }));
                if (stage != "queryHit")
                    EXPECT_TRUE(has(102, "target", "StrongHit"));
            }
            if (stage == "damagedOther")
                EXPECT_TRUE(has(102, "damageNotification", "test-hit"));
            else if (stage != "queryHit")
                EXPECT_TRUE(has(id, stage, "test-hit"));
        };

        target->onQuery = [](EntityId) -> std::expected<void, StarException> {
            return std::unexpected(EntityException("query rejected", false));
        };
        check(manager.update(0), 102, "queryHit", "damageSource");

        // A nested request must capture the outer query while it is active,
        // without attributing the inner failure to queryHit on the way back.
        target->onQuery = [&](EntityId id) {
            return manager.push_remote_damage_request({101, id, request});
        };
        auto nested = manager.update(0);
        check(nested, 102, "applyDamage", "damageSource");
        ASSERT_FALSE(nested);
        auto const& chain = nested.error().diagnostic_summary()->triggers;
        ASSERT_TRUE(chain);
        EXPECT_TRUE(std::ranges::any_of(chain->frames, [](auto const& frame) {
            return frame.operation == "queryHit" && frame.id == 102;
        }));
        target->onQuery = {};
        causing->onHit = [](EntityId) -> std::expected<void, StarException> {
            return std::unexpected(EntityException("hit rejected", false));
        };
        check(manager.update(0), 101, "hitOther", "damageSource");
        check(manager.push_remote_hit_request({101, 102, request}), 101, "hitOther", "remoteHit");
        causing->onHit = {};
        check(manager.update(1), 102, "applyDamage", "damageSource");
        check(manager.push_remote_damage_request({101, 102, request}), 102, "applyDamage",
              "remoteDamage");
        target->reject = false;
        check(manager.update(1), 100, "damagedOther", "damageSource");
        DamageNotification
            notification{100,    102, {}, 3.5f, 3.5f, HitType::StrongHit, source.damageSourceKind,
                         "flesh"};
        check(manager.push_remote_damage_notification({100, notification}), 100, "damagedOther",
              "");
        EXPECT_FALSE(manager.has_pending_notifications());
    });

const GameTestRegistration CALLBACK_REMOVAL(
    "DamageManagerTest", "DispatchSkipsRemovedTargetEvenWhenIdIsReused", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);

        auto add = [&](EntityId id, TeamType team) {
            auto entity = std::make_shared<TickEntity>(fixture.root(), trace, team);
            EXPECT_TRUE((*world)->add_entity(entity, id));
            return entity;
        };
        auto origin = add(100, TeamType::Friendly);
        auto causing = add(101, TeamType::Friendly);
        auto first = add(102, TeamType::Enemy);
        auto second = add(103, TeamType::Enemy);
        causing->sources.push_back(damage_source(origin->entity_id()));
        causing->onHit = [&](EntityId targetId) -> std::expected<void, StarException> {
            // EntityMap's candidate order is intentionally unspecified. Remove the
            // other candidate, not the one that happens to have a larger ID.
            auto removedId =
                targetId == first->entity_id() ? second->entity_id() : first->entity_id();
            auto removed = (*world)->remove_entity(removedId, false);
            if (!removed)
                return removed;
            return (*world)->add_entity(std::make_shared<TickEntity>(fixture.root(), trace,
                                                                     TeamType::Enemy),
                                        removedId);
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
        EXPECT_EQ(outbound.front().sourceEntityId, 100);
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy << EntityId(100) << local.front());
        EXPECT_EQ(DataStreamBuffer::serialize(outbound.front()), legacy.data());
        for (auto const& notification :
             {std::cref(local.front()), std::cref(outbound.front().damageNotification)}) {
            EXPECT_EQ(notification.get().targetEntityId, target);
            EXPECT_EQ(notification.get().damageSourceKind, "test-hit");
            EXPECT_EQ(notification.get().hitType, HitType::StrongHit);
            EXPECT_EQ(notification.get().healthLost, 3.5f);
        }

        // Keep one victim. NoDamage still hits; a failed hit never applies damage
        // or publishes a notification. Advance exactly to the cooldown boundary.
        ASSERT_TRUE((*world)->remove_entity(other, false));
        causing->onHit = {};
        causing->sources.front().damageType = NoDamage;
        trace.clear();
        ASSERT_TRUE(manager.update(1));
        EXPECT_EQ(trace, (Trace{{Phase::Query, target, 100}, {Phase::Hit, 101, target}}));
        EXPECT_TRUE(manager.pull_pending_notifications().empty());
        trace.clear();
        causing->sources.front().damageType = DamageType::Damage;
        causing->onHit = [](EntityId) -> std::expected<void, StarException> {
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

const GameTestRegistration
    DAMAGE_REGION_REUSE("DamageManagerTest", "RepeatedWindowSeesMovesBeforeAndAfterRegionTracking",
                        [](GameTest& fixture) {
                            auto world = damage_world(fixture.root());
                            ASSERT_TRUE(world);
                            auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
                            Trace trace;
                            EntityMap map({2048, 2048}, 1, 4);
                            auto cleanup = make_scope_exit([&] {
                                for (auto id : map.entity_ids())
                                    EXPECT_TRUE(map.remove_entity(id)->uninit());
                            });
                            auto add = [&](EntityId id, TeamType team, float x) {
                                auto entity =
                                    std::make_shared<TickEntity>(fixture.root(), trace, team);
                                entity->center = {x, 1040};
                                EXPECT_TRUE(entity->init(**world, id, EntityMode::Master));
                                EXPECT_TRUE(map.add_entity(entity));
                                return entity;
                            };
                            auto emitter = add(1, TeamType::Friendly, 1040);
                            auto anchor = add(2, TeamType::Enemy, 1040);
                            auto moving = add(3, TeamType::Enemy, 1048);
                            auto distant = add(4, TeamType::Enemy, 200);
                            auto source = damage_source(1);
                            source.damageType = NoDamage;
                            emitter->sources = {source, source, source, source};
                            unsigned turn = 0;
                            anchor->onQuery = [&](EntityId) -> std::expected<void, StarException> {
                                ++turn;
                                if (turn == 1)
                                    moving->center[0] = 1041;
                                else if (turn == 2)
                                    distant->center[0] = 201;
                                else if (turn == 3)
                                    moving->center[0] = 1048;
                                return map.update_by_type({});
                            };
                            DamageManager manager(**world, map, SERVER_CONNECTION_ID);
                            ASSERT_TRUE(manager.update(0));
                            EXPECT_EQ(turn, 4u);
                            EXPECT_EQ(std::ranges::count(trace, Event{Phase::Query, 3, 1}), 2);
                            EXPECT_EQ(std::ranges::count(trace, Event{Phase::Hit, 1, 3}), 1);
                            EXPECT_EQ(std::ranges::count(trace, Event{Phase::Query, 4, 1}), 0);
                        });

const GameTestRegistration NESTED_DAMAGE_QUERY(
    "DamageManagerTest", "NestedQuerySeesLiveTeamsAndNextSourceSeesReplacement",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        auto causing = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        auto a = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        auto b = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        auto distant = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        auto replacement = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        distant->center = {1034, 1024};
        ASSERT_TRUE((*world)->add_entity(causing, 101));
        ASSERT_TRUE((*world)->add_entity(a, 102));
        ASSERT_TRUE((*world)->add_entity(b, 103));
        ASSERT_TRUE((*world)->add_entity(distant, 104));
        auto source = damage_source(101);
        source.damageType = NoDamage;
        causing->sources = {source, source};

        EntityId first = NULL_ENTITY_ID;
        a->onQuery = b->onQuery = [&](EntityId id) -> std::expected<void, StarException> {
            if (first != NULL_ENTITY_ID)
                return {};
            first = id;
            auto& later = id == 102 ? *b : *a;
            later.set_team(EntityDamageTeam(TeamType::Friendly));
            // Re-enter with a different spatial snapshot while the first
            // outer query still has another candidate to examine.
            auto nested = source;
            nested.damageArea = PolyF(RectF(9, -1, 11, 1));
            causing->sources = {nested};
            return manager.update(0);
        };
        causing->onHit = [&](EntityId id) -> std::expected<void, StarException> {
            if (id != first || replacement->in_world())
                return {};
            if (auto result = (*world)->remove_entity(id, false); !result)
                return result;
            return (*world)->add_entity(replacement, id);
        };
        auto result = manager.update(0);
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_TRUE(first == 102 || first == 103);
        EXPECT_EQ((*world)->entity(first), replacement);
        EXPECT_EQ(trace, (Trace{{Phase::Query, first, 101},
                                {Phase::Query, 104, 101},
                                {Phase::Hit, 101, 104},
                                {Phase::Hit, 101, first},
                                {Phase::Query, first, 101},
                                {Phase::Hit, 101, first}}));
    });

const GameTestRegistration DAMAGE_WAKE_ORDER(
    "DamageManagerTest", "ActivityTracksLiveChangesAcrossWordsAndNestedReplacement",
    [](GameTest& fixture) {
        struct Source final : TickEntity {
            Source(Root& root, Trace& trace) : TickEntity(root, trace, TeamType::Friendly) {
                disable_self_damage_notifications();
                set_damage_emitter(false);
            }
            using Entity::set_damage_emitter;
        };
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Trace trace;
        EntityMap map({2048, 2048}, 1, 66);
        auto cleanup = make_scope_exit([&] {
            for (auto id : map.entity_ids())
                EXPECT_TRUE(map.remove_entity(id)->uninit());
        });
        std::array<std::shared_ptr<Source>, 67> owners;
        for (EntityId id = 1; id <= 66; ++id) {
            auto& owner = owners[id];
            owner = std::make_shared<Source>(fixture.root(), trace);
            ASSERT_TRUE(owner->init(**world, id, EntityMode::Master));
            ASSERT_TRUE(map.add_entity(owner));
        }
        auto ids = map.entity_ids();
        auto toggle = [&](unsigned lane, bool active) {
            owners[ids[lane]]->set_damage_emitter(active);
        };
        std::vector<EntityId> outer, nested;
        auto record = [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
            nested.push_back(h.id);
            return {};
        };
        ASSERT_TRUE(map.for_each_active_damage(record));
        EXPECT_TRUE(nested.empty());
        toggle(1, true);
        toggle(2, true);
        toggle(65, true);
        auto result = map.for_each_active_damage(
            [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                outer.push_back(h.id);
                if (h.id != ids[1])
                    return {};
                toggle(0, true);  // Already passed.
                toggle(2, false);
                toggle(63, true);
                toggle(64, true);
                auto removed = map.remove_entity(ids[65]);
                if (auto detached = removed->uninit(); !detached)
                    return detached;
                auto replacement = std::make_shared<Source>(fixture.root(), trace);
                if (auto init = replacement->init(**world, ids[65], EntityMode::Master); !init)
                    return init;
                replacement->set_damage_emitter(true);
                if (auto added = map.add_entity(replacement); !added)
                    return added;
                return map.for_each_active_damage(record);
            });
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(outer, (std::vector<EntityId>{ids[1], ids[63], ids[64]}));
        std::vector<EntityId> expected;
        for (auto id : map.entity_ids())
            if (map.entity(id)->damage_state().active())
                expected.push_back(id);
        EXPECT_EQ(nested, expected);
        nested.clear();
        ASSERT_TRUE(map.for_each_active_damage(record));
        EXPECT_EQ(nested, expected);
        owners[ids[65]]->set_damage_emitter(false);
        owners[ids[65]] = std::static_pointer_cast<Source>(map.entity(ids[65]));
        nested.clear();
        ASSERT_TRUE(map.for_each_active_damage(record));
        EXPECT_EQ(nested, expected);

        // Switch the cached first word to dense without changing membership.
        // A nested pass sees the newly active tail before the outer one gets there.
        ids = map.entity_ids();
        for (unsigned lane = 0; lane < ids.size(); ++lane)
            toggle(lane, lane < 32 || lane == 65);
        outer.clear();
        nested.clear();
        auto dense = map.for_each_active_damage(
            [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                outer.push_back(h.id);
                if (h.id != ids[0])
                    return {};
                for (unsigned lane = 1; lane < 32; ++lane)
                    toggle(lane, false);
                toggle(63, true);
                toggle(64, true);
                return map.for_each_active_damage(record);
            });
        ASSERT_TRUE(dense) << dense.error().what();
        EXPECT_EQ(outer, (std::vector<EntityId>{ids[0], ids[63], ids[64], ids[65]}));
        EXPECT_EQ(nested, outer);
        nested.clear();
        ASSERT_TRUE(map.for_each_active_damage(record));
        EXPECT_EQ(nested, outer);
    });

const GameTestRegistration DAMAGE_ROLES(
    "DamageManagerTest", "ReceiversAndSelfNotificationsAreIndependentOfEmission",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        struct Passive final : TickEntity {
            using TickEntity::TickEntity;
            TickActivity tick_activity() const noexcept override {
                return {.damage = false, .hitTarget = false};
            }
        };
        struct Receiver final : TickEntity {
            using TickEntity::TickEntity;
            TickActivity tick_activity() const noexcept override {
                return {.damage = false};
            }
        };
        struct Internal final : TickEntity {
            Internal(Root& root, Trace& trace) : TickEntity(root, trace, TeamType::Friendly) {
                set_damage_emitter(false);
            }
            std::expected<List<DamageSource>, StarException> damage_sources() const override {
                return std::unexpected(EntityException("inactive emitter queried"));
            }
            std::expected<List<DamageNotification>, StarException>
            self_damage_notifications() override {
                return List<DamageNotification>{{entity_id(), entity_id(), position(), 1, 1,
                                                 HitType::Hit, "internal", "flesh"}};
            }
        };
        auto attacker = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        auto passive = std::make_shared<Passive>(fixture.root(), trace, TeamType::Enemy);
        auto receiver = std::make_shared<Receiver>(fixture.root(), trace, TeamType::Enemy);
        ASSERT_TRUE((*world)->add_entity(attacker, 101));
        ASSERT_TRUE((*world)->add_entity(passive, 102));
        ASSERT_TRUE((*world)->add_entity(receiver, 103));
        ASSERT_TRUE((*world)->add_entity(std::make_shared<Internal>(fixture.root(), trace), 104));
        auto const& map = WorldReplayAccess::entities(**world);
        auto const& registry = map.registry();
        EXPECT_TRUE(registry.get<DamageManager::Emitter>(map.handle(101)));
        EXPECT_TRUE(registry.get<DamageManager::Receiver>(map.handle(101)));
        EXPECT_FALSE(registry.get<DamageManager::Emitter>(map.handle(102)));
        EXPECT_FALSE(registry.get<DamageManager::Receiver>(map.handle(102)));
        EXPECT_FALSE(registry.get<DamageManager::Emitter>(map.handle(103)));
        EXPECT_TRUE(registry.get<DamageManager::Receiver>(map.handle(103)));
        auto poly = damage_source(101);
        poly.damageType = NoDamage;
        auto line = poly;
        line.damageArea = Line2F({-1, -1}, {1, 1});
        line.damageRepeatGroup = "line";
        attacker->sources = {poly, line};
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(trace, (Trace{{Phase::Query, 103, 101},
                                {Phase::Hit, 101, 103},
                                {Phase::Query, 103, 101},
                                {Phase::Hit, 101, 103}}));
        auto internal = manager.pull_pending_notifications();
        ASSERT_EQ(internal.size(), 1u);
        EXPECT_EQ(internal.front().targetEntityId, 104);
        EXPECT_EQ(internal.front().damageSourceKind, "internal");

        // The polygon and line have identical bounds. The line still validates
        // the passive entity's live box, before dispatching any of its hits.
        passive->bounds = RectF(1, 0, -1, 1);
        trace.clear();
        auto error = manager.update(1);
        ASSERT_FALSE(error);
        EXPECT_EQ(error.error().diagnostic_summary()->entity->id, 102);
        EXPECT_EQ(trace, (Trace{{Phase::Query, 103, 101}, {Phase::Hit, 101, 103}}));
    });

const GameTestRegistration WRAPPED_DAMAGE_WAVE(
    "DamageManagerTest", "WrappedWaveSamplesLiveKnockbackAndNextSourceImmunity",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto world = damage_world(root);
        ASSERT_TRUE(world);
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        struct Wave final : TickEntity {
            using TickEntity::TickEntity;
            std::vector<std::pair<EntityId, Vec2F>> hits;
            std::expected<void, StarException> hit_other(EntityId id,
                                                         DamageRequest const& request) override {
                EXPECT_EQ(request.hitType, HitType::Hit);
                hits.emplace_back(id, request.knockbackMomentum);
                return onHit(id);
            }
        };
        auto wave = std::make_shared<Wave>(root, trace, TeamType::Friendly);
        wave->center = {0, 1024};
        ASSERT_TRUE((*world)->add_entity(wave, 101));
        auto db = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(db);
        std::array<std::shared_ptr<Monster>, 2> bodies;
        for (EntityId id : {102, 103}) {
            auto variant =
                (*db)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
            ASSERT_TRUE(variant);
            auto monster = (*db)->create_monster(std::move(*variant), 1);
            ASSERT_TRUE(monster);
            bodies[id - 102] = *monster;
            (*monster)->set_position({id == 102 ? 2047.f : 1.f, 1024});
            ASSERT_TRUE((*world)->add_entity(*monster, id));
            ASSERT_TRUE((*monster)->eval_script("monster.setDamageTeam({type='enemy',team=4})"));
        }
        auto source = damage_source(101);
        source.damageType = NoDamage;
        source.damageArea = PolyF(RectF(-4, -4, 4, 4));
        source.knockback = 4.f;
        wave->sources = {source, source};
        wave->sources.back().damageRepeatGroup = "echo";
        wave->onHit = [&](EntityId id) -> std::expected<void, StarException> {
            if (wave->hits.size() != 1)
                return {};
            // The second victim was already selected. It moves to the same
            // side as the first and becomes immune only for the next wave.
            auto& other = *bodies[id == 102 ? 1 : 0];
            other.set_position(bodies[id - 102]->position());
            return other.status_controller()
                .add_persistent_effect("ward", StatModifier{StatValueModifier{"invulnerable", 1}});
        };
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        auto result = manager.update(0);
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_EQ(wave->hits.size(), 3u);
        auto first = wave->hits.front().first;
        EXPECT_NE(wave->hits[1].first, first);
        EXPECT_EQ(wave->hits[2].first, first);
        for (auto const& [id, momentum] : wave->hits)
            EXPECT_EQ(momentum, Vec2F(first == 102 ? -4.f : 4.f, 0)) << id;
        EXPECT_TRUE(manager.pull_pending_notifications().empty());
    });

const GameTestRegistration DENSE_DAMAGE_BODIES(
    "DamageManagerTest", "DenseBodiesRespectSeamRotationQueryFailureAndNestedMutation",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto world = damage_world(root);
        ASSERT_TRUE(world);
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto const& map = WorldReplayAccess::entities(**world);
        DamageManager manager(**world, map, SERVER_CONNECTION_ID);
        struct Wave final : TickEntity {
            using TickEntity::TickEntity;
            std::vector<EntityId> hits;
            std::expected<void, StarException> hit_other(EntityId id,
                                                         DamageRequest const& request) override {
                EXPECT_EQ(request.hitType, id < 200 ? HitType::StrongHit : HitType::Hit);
                hits.push_back(id);
                return {};
            }
        };
        auto wave = std::make_shared<Wave>(root, trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->add_entity(wave, 101));
        RectF window(-0.75f, 1023, 0.75f, 1025);
        auto source = damage_source(101);
        source.trackSourceEntity = false;
        source.damageType = NoDamage;
        source.damageArea = PolyF(window);
        wave->sources = {source};

        auto db = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(db);
        auto variant = (*db)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(variant);
        variant->damageTeamType = TeamType::Enemy;
        variant->metaBoundBox = RectF(-2, -2, 2, 2);
        variant->selfDamagePoly = PolyF(RectF(-0.5f, -0.125f, 0.5f, 0.125f));
        std::vector<std::shared_ptr<Monster>> monsters;
        // Multiple full result words and an incomplete tail. The third pose
        // misses only after rotation; the first two straddle the world seam.
        for (EntityId id = 200; id < 331; ++id) {
            auto monster = (*db)->create_monster(*variant, 1);
            ASSERT_TRUE(monster);
            (*monster)->set_position({id % 4 == 0 ? 0.f : id % 4 == 1 ? 2047.75f : 1.f, 1024});
            ASSERT_TRUE((*world)->add_entity(*monster, id));
            if (id % 4 == 2)
                (*monster)->movement_controller().set_rotation(std::numbers::pi_v<float> / 2);
            monsters.push_back(*monster);
        }
        std::vector<EntityId> order;
        auto collect = [&] {
            order.clear();
            return map.for_each_live_in(
                window,
                [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                    if (h.id < 200 || h.id % 4 != 2)
                        order.push_back(h.id);
                    return {};
                },
                EntityMap::Capability::DamageReceiver);
        };
        ASSERT_TRUE(collect());
        ASSERT_EQ(order.size(), 98u);
        auto result = manager.update(0);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(wave->hits, order);
        wave->hits.clear();

        auto a = std::make_shared<TickEntity>(root, trace, TeamType::Enemy);
        auto b = std::make_shared<TickEntity>(root, trace, TeamType::Enemy);
        a->center = b->center = {0, 1024};
        ASSERT_TRUE((*world)->add_entity(a, 102));
        ASSERT_TRUE((*world)->add_entity(b, 103));
        ASSERT_TRUE(collect());
        auto barrier = std::ranges::find_if(order, [](EntityId id) { return id < 200; });
        ASSERT_NE(barrier, order.end());
        auto first = *barrier;
        a->onQuery = b->onQuery = [](EntityId) -> std::expected<void, StarException> {
            return std::unexpected(EntityException("blocked wave", false));
        };
        auto failure = manager.update(1);
        ASSERT_FALSE(failure);
        ASSERT_TRUE(failure.error().diagnostic_summary()->entity);
        EXPECT_EQ(failure.error().diagnostic_summary()->entity->id, first);
        EXPECT_EQ(trace, (Trace{{Phase::Query, first, 101}}));
        EXPECT_TRUE(wave->hits.empty());

        // The nested wave sees both custom receivers as allies. In the outer
        // wave only the native hits before the callback survive the move.
        trace.clear();
        a->onQuery = b->onQuery = [&](EntityId) -> std::expected<void, StarException> {
            a->set_team(EntityDamageTeam(TeamType::Friendly));
            b->set_team(EntityDamageTeam(TeamType::Friendly));
            wave->sources.front().damageRepeatGroup = "nested";
            if (auto nested = manager.update(0); !nested)
                return nested;
            for (auto const& monster : monsters)
                monster->set_position({8, 1024});
            return {};
        };
        std::vector<EntityId> expected;
        std::ranges::copy_if(order, std::back_inserter(expected),
                             [](EntityId id) { return id >= 200; });
        expected.insert(expected.end(), order.begin(), std::next(barrier));
        result = manager.update(0);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(trace, (Trace{{Phase::Query, first, 101}}));
        EXPECT_EQ(wave->hits, expected);
    });

const GameTestRegistration OBJECT_DAMAGE_ACTIVITY(
    "DamageManagerTest", "ScriptAndReplicaCanReactivateAnIdleObject", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto world = damage_world(root);
        ASSERT_TRUE(world);
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto config = std::make_shared<ObjectConfig>();
        config->name = "damage-activity";
        config->path = "/";
        config->config = JsonObject{};
        config->health = 1;
        auto orientation = std::make_shared<ObjectOrientation>();
        orientation->config = JsonObject{};
        orientation->boundBox = RectI(0, 0, 0, 0);
        orientation->metaBoundBox = RectF(-1, -1, 1, 1);
        config->orientations.push_back(orientation);
        auto object = Object::create(root, config, JsonObject{{"scripts", JsonArray{}}});
        auto replica = Object::create(root, config);
        ASSERT_TRUE(object && replica);
        ASSERT_TRUE((*object)->set_tile_position({1024, 1024}));
        ASSERT_TRUE((*world)->add_entity(*object, 101));
        auto victim = std::make_shared<TickEntity>(root, trace, TeamType::Enemy);
        ASSERT_TRUE((*world)->add_entity(victim, 102));
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        ASSERT_TRUE(manager.update(1));
        EXPECT_TRUE(trace.empty());
        std::uint64_t version = 0;
        String const enable = R"(
            object.setDamageSources({{damage=4, line={{-1,0},{1,0}}, teamType="friendly",
                sourceEntityId=101, damageSourceKind="trap"}})
        )";
        String const disable = "object.setDamageSources()";
        for (bool active : {true, false, true}) {
            ASSERT_TRUE((*object)->eval_script(active ? enable : disable));
            auto packet = (*object)->write_net_state(version);
            ASSERT_TRUE(packet) << packet.error().what();
            version = packet->second;
            auto read = (*replica)->read_net_state(packet->first);
            ASSERT_TRUE(read) << read.error().what();
            EXPECT_EQ((*replica)->damage_state().emitter, active);
            trace.clear();
            ASSERT_TRUE(manager.update(1));
            auto events = manager.pull_pending_notifications();
            if (active) {
                ASSERT_EQ(events.size(), 1u);
                EXPECT_EQ(events.front().targetEntityId, 102);
                EXPECT_EQ(events.front().damageSourceKind, "trap");
            } else {
                EXPECT_TRUE(events.empty());
                EXPECT_TRUE(trace.empty());
            }
        }
        // An empty initial script list does not preclude a live update hook.
        ASSERT_TRUE((*object)->eval_script(
            "script.setUpdateDelta(1); function update() object.setDamageSources() end"));
        ASSERT_TRUE((*world)->update(1.0f / 60));
        EXPECT_FALSE((*object)->damage_state().emitter);
    });

const GameTestRegistration LINE_CANDIDATES(
    "DamageManagerTest", "DenseLinePreservesSeamOrderLiveBoundsAndValidation",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto const& entities = WorldReplayAccess::entities(**world);
        DamageManager manager(**world, entities, SERVER_CONNECTION_ID);
        auto causing = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->add_entity(causing, 101));
        std::shared_ptr<TickEntity> moving;
        constexpr int TARGETS = 8192;
        constexpr EntityId SEAM_ID = 200 + TARGETS;
        for (int i = 0; i < TARGETS; ++i) {
            auto target = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
            target->center = {2046, i % 128 == 0 ? 1022.f : 1023.f};
            target->bounds = RectF(-0.25f, -0.25f, 0.25f, 0.25f);
            ASSERT_TRUE((*world)->add_entity(target, 200 + i));
            if (!i)
                moving = target;
        }
        auto seam = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        seam->center = {0, 1024};
        seam->bounds = RectF(0, 0, 0, 0);
        ASSERT_TRUE((*world)->add_entity(seam, SEAM_ID));

        Line2F line({2044, 1020}, {2048, 1024});
        auto source = damage_source(101);
        source.trackSourceEntity = false;
        source.damageArea = line;
        source.damageType = NoDamage;
        causing->sources.push_back(source);
        source.damageArea = line.reversed();
        source.damageRepeatGroup = "return";
        causing->sources.push_back(source);
        causing->onHit = [&](EntityId id) -> std::expected<void, StarException> {
            if (id == 200)
                moving->center = {2046, 1023};  // Live position changed without reindexing.
            return {};
        };

        Trace expected;
        auto appendScalar = [&]() -> std::expected<void, StarException> {
            auto begin = expected.size();
            auto result =
                entities.for_each_entity_line(line.min(), line.max(),
                                              [&](auto const& e)
                                                  -> std::expected<void, StarException> {
                                                  expected.emplace_back(Phase::Query,
                                                                        e->entity_id(), 101);
                                                  return {};
                                              });
            auto end = expected.size();
            for (auto i = begin; i < end; ++i) {
                auto id = std::get<1>(expected[i]);
                expected.emplace_back(Phase::Hit, 101, id);
            }
            return result;
        };
        ASSERT_TRUE(appendScalar());
        auto result = manager.update(0);
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_TRUE(appendScalar());
        EXPECT_EQ(trace, expected);
        EXPECT_EQ(std::ranges::count(trace, Event{Phase::Hit, 101, 200}), 1);
        EXPECT_EQ(std::ranges::count(trace, Event{Phase::Hit, 101, SEAM_ID}), 2);

        // A bad live box must fail before any queries, including when its
        // indexed box is valid and it would not intersect the diagonal.
        trace.clear();
        moving->bounds = RectF(1, 0, -1, 1);
        auto bad = manager.update(1);
        ASSERT_FALSE(bad);
        EXPECT_TRUE(std::string_view(bad.error().what()).contains("Invalid spatial bounds"));
        auto const& detail = bad.error().diagnostic_summary()->entity;
        ASSERT_TRUE(detail);
        EXPECT_EQ(detail->id, 200);
        EXPECT_EQ(detail->stage, "queryHitBounds");
        EXPECT_TRUE(trace.empty());
        moving->bounds = RectF(-0.25f, -0.25f, 0.25f, 0.25f);
        expected.clear();
        ASSERT_TRUE(appendScalar());
        ASSERT_TRUE(appendScalar());
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(trace, expected);

        // A short subsequent query uses the direct path and must not replay
        // the previous batch's intersections or skip closed seam contacts.
        trace.clear();
        source.damageArea = Line2F({2047.5f, 1023.5f}, {2048, 1024});
        source.damageRepeatGroup = "seam";
        causing->sources = {source};
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(trace, (Trace{{Phase::Query, SEAM_ID, 101}, {Phase::Hit, 101, SEAM_ID}}));
    });

const GameTestRegistration COOLDOWN_COMPACTION(
    "DamageManagerTest", "SharedGroupRetainsSurvivorsAcrossSwapAndTargetReuse",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        auto first = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        auto second = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->add_entity(first, 101));
        ASSERT_TRUE((*world)->add_entity(second, 102));
        for (auto id : {103, 104, 105})
            ASSERT_TRUE((*world)->add_entity(std::make_shared<TickEntity>(fixture.root(), trace,
                                                                          TeamType::Enemy),
                                             id));
        auto pulse = damage_source(101);
        pulse.damageRepeatGroup = "pulse";
        pulse.damageRepeatTimeout = 2;
        first->sources = {pulse};
        ASSERT_TRUE(manager.update(0));
        auto hits = manager.pull_pending_notifications();
        ASSERT_EQ(hits.size(), 3u);
        auto removed = hits.front().targetEntityId;
        ASSERT_TRUE((*world)->remove_entity(removed, false));
        ASSERT_TRUE((*world)->remove_entity(101, false));
        pulse.sourceEntityId = 102;
        second->sources = {pulse};
        ASSERT_TRUE(manager.update(1));
        EXPECT_TRUE(manager.pull_pending_notifications().empty());
        ASSERT_TRUE((*world)->add_entity(std::make_shared<TickEntity>(fixture.root(), trace,
                                                                      TeamType::Enemy),
                                         removed));
        ASSERT_TRUE(manager.update(0));
        auto replacement = manager.pull_pending_notifications();
        ASSERT_EQ(replacement.size(), 1u);
        EXPECT_EQ(replacement.front().targetEntityId, removed);
        ASSERT_TRUE(manager.update(1));
        auto expired = manager.pull_pending_notifications();
        ASSERT_EQ(expired.size(), 2u);
        EXPECT_NE(expired[0].targetEntityId, removed);
        EXPECT_NE(expired[1].targetEntityId, removed);
        EXPECT_NE(expired[0].targetEntityId, expired[1].targetEntityId);
    });

const GameTestRegistration COOLDOWN_IDENTITY(
    "DamageManagerTest", "ExpiredAndRemovedEntityKeysLeaveLiveStringGroups", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        auto target = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        ASSERT_TRUE((*world)->add_entity(target, 102));
        auto causing = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->add_entity(causing, 101));

        auto implicit = damage_source(101);
        implicit.damageRepeatTimeout = 10;
        auto longGroup = implicit;
        longGroup.damageRepeatGroup = "long";
        auto shortGroup = implicit;
        shortGroup.damageRepeatGroup = "short";
        shortGroup.damageRepeatTimeout = 1;
        implicit.damageSourceKind = "implicit";
        longGroup.damageSourceKind = "long";
        shortGroup.damageSourceKind = "short";
        causing->sources = {implicit, longGroup, shortGroup, longGroup};
        auto delivered = [&] {
            std::vector<String> kinds;
            for (auto& event : manager.pull_pending_notifications())
                kinds.emplace_back(std::move(event.damageSourceKind));
            return kinds;
        };
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(delivered(), (std::vector<String>{"implicit", "long", "short"}));
        ASSERT_TRUE((*world)->remove_entity(101, false));
        // The implicit key disappears with its causing entity; named groups don't.
        ASSERT_TRUE(manager.update(0.5f));
        ASSERT_TRUE((*world)->add_entity(causing, 101));
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(delivered(), (std::vector<String>{"implicit"}));
        ASSERT_TRUE(manager.update(0.5f));
        EXPECT_EQ(delivered(), (std::vector<String>{"short"}));

        // There need not be a cleanup tick between removal and re-registration.
        ASSERT_TRUE((*world)->remove_entity(101, false));
        ASSERT_TRUE((*world)->add_entity(causing, 101));
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(delivered(), (std::vector<String>{"implicit"}));
        ASSERT_TRUE((*world)->remove_entity(102, false));
        ASSERT_TRUE((*world)->add_entity(target, 102));
        ASSERT_TRUE(manager.update(0));
        EXPECT_EQ(delivered(), (std::vector<String>{"implicit", "long", "short"}));
    });

const GameTestRegistration SERVER_DAMAGE_DELIVERY(
    "DamageManagerTest", "ServerNotifiesSourceWithoutPresentationOrInboundEcho",
    [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world);
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID,
                              DamageManager::Presentation::None);
        auto attacker = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        auto target = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Enemy);
        ASSERT_TRUE((*world)->add_entity(attacker, 101));
        ASSERT_TRUE((*world)->add_entity(target, 102));
        attacker->sources = {damage_source(101)};
        ASSERT_TRUE(manager.update(0));
        EXPECT_FALSE(manager.has_pending_notifications());
        auto outbound = manager.pull_remote_damage_notifications();
        ASSERT_EQ(outbound.size(), 1u);
        EXPECT_EQ(outbound.front().damageNotification.targetEntityId, 102);
        EXPECT_EQ(outbound.front().damageNotification.damageSourceKind, "test-hit");
        ASSERT_TRUE(manager.push_remote_damage_notification(outbound.front()));
        EXPECT_TRUE(manager.pull_pending_notifications().empty());
        EXPECT_TRUE(manager.pull_remote_damage_notifications().empty());
        EXPECT_EQ(trace, (Trace{{Phase::Query, 102, 101},
                                {Phase::Hit, 101, 102},
                                {Phase::Damage, 102, 101},
                                {Phase::Notify, 101, 102},
                                {Phase::Notify, 101, 102}}));
    });

const GameTestRegistration REMOTE_PAYLOADS(
    "DamageManagerTest", "RemoteHitAndDamagePreserveOwnersOrderAndPayload", [](GameTest& fixture) {
        auto world = damage_world(fixture.root());
        ASSERT_TRUE(world) << world.error().what();
        Trace trace;
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID);
        auto attacking = connection_entity_space(MIN_CLIENT_CONNECTION_ID);
        auto defending = connection_entity_space(MIN_CLIENT_CONNECTION_ID + 1);
        ASSERT_TRUE(attacking);
        ASSERT_TRUE(defending);
        EntityId const causingId = attacking->first;
        EntityId const originId = 100;
        auto causing = std::make_shared<TickEntity>(fixture.root(), trace, TeamType::Friendly);
        ASSERT_TRUE((*world)->add_entity(causing, causingId));
        for (EntityId id : {defending->first, defending->first + 1})
            ASSERT_TRUE((*world)->add_entity(std::make_shared<TickEntity>(fixture.root(), trace,
                                                                          TeamType::Enemy),
                                             id));
        auto source = damage_source(originId);
        source.statusEffects = {{"slow", 2.5f}, {"burning", 5.0f}};
        causing->sources.push_back(source);
        auto tick = manager.update(0);
        ASSERT_TRUE(tick) << tick.error().what();
        auto hits = manager.pull_remote_hit_requests();
        auto damage = manager.pull_remote_damage_requests();
        ASSERT_EQ(hits.size(), 2u);
        ASSERT_EQ(damage.size(), 2u);
        ASSERT_EQ(trace.size(), 2u);
        for (std::size_t i = 0; i < hits.size(); ++i) {
            auto targetId = std::get<1>(trace[i]);
            EXPECT_EQ(trace[i], (Event{Phase::Query, targetId, originId}));
            EXPECT_EQ(hits[i].destination_connection(), MIN_CLIENT_CONNECTION_ID);
            EXPECT_EQ(damage[i].destination_connection(), MIN_CLIENT_CONNECTION_ID + 1);
            DamageRequest expected{HitType::StrongHit,
                                   DamageType::Damage,
                                   source.damage,
                                   {},
                                   originId,
                                   source.damageSourceKind,
                                   source.statusEffects};
            DataStreamBuffer legacy;
            ASSERT_TRUE(legacy << causingId << targetId << expected);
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
            message.contains("Skipping damage particle") ||
            message.contains("WorldClient: Error expiring damage number")) {
            std::lock_guard lock(mutex_);
            messages_.emplace_back(message);
        }
        return {};
    }

    std::vector<std::string> messages() const {
        std::lock_guard lock(mutex_);
        return messages_;
    }
private:
    mutable std::mutex mutex_;
    std::vector<std::string> messages_;
};

constexpr float FEEDBACK_Y = 64.f;
constexpr float FEEDBACK_SOUND_RANGE = 17.f;
constexpr EntityId FEEDBACK_SOURCE = 1000;
constexpr float FEEDBACK_TICK = 1.f / 60.f;

DamageNotification feedback_event(HitType hit, float const& amount, int marker,
                                  String material = {}, EntityId source = FEEDBACK_SOURCE,
                                  std::optional<EntityId> target = std::nullopt) {
    return {source,
            target.value_or(2000 + marker),
            {static_cast<float>(marker), FEEDBACK_Y},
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
        auto writeAsset = [&](String const& path, std::string_view contents) {
            return check_feedback_result(File::write_file(String(contents),
                                                          File::relative_to(overlay, path)),
                                         path.utf8());
        };
        if (!writeAsset("client.config.patch", R"({"damageNotificationBatchDuration":0})") ||
            !writeAsset("damage/elementaltypes.config.patch", R"([
          {"op":"add","path":"/DamageFeedbackProbe","value":{
            "resistanceStat":"proberesistance",
            "damageNumberParticles":{
              "Hit":"df-probe-normal","Kill":"df-probe-normal",
              "StrongHit":"df-probe-strong","ShieldHit":"df-probe-missing-number"
            }
          }}
        ])") ||
            !writeAsset("df-probe-normal.particle", R"({
          "kind":"df-probe-normal","definition":{"type":"text","text":"df:normal:$dmg$","timeToLive":10,"collidesForeground":false}
        })") ||
            !writeAsset("df-probe-strong.particle", R"({
          "kind":"df-probe-strong","definition":{"type":"text","text":"df:strong:$dmg$","timeToLive":10,"collidesForeground":false}
        })") ||
            !writeAsset("df-probe.damage", R"({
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
              "sounds":[[false,{"resource":"/sfx/interface/voice_on.ogg","audioRangeMultiplier":17}]],
              "particles":[["df-probe-missing-effect",
                {"type":"text","text":"df:effect:survivor","timeToLive":10,"collidesForeground":false}]]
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

        auto settings = private_root_settings(fixture.root_settings(), directory, overlay);
        settings.assetsSettings.missingAudio.reset();
        settings.mixRandomEntropy = false;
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
        world = universe->world_client();
        return GameTest::check(world && !world->is_headless(),
                               "use the connected graphical WorldClient") &&
               enter_world(128);
    }

    bool enter_world(unsigned width) const {
        // Drive the connected client synchronously with real world packets, not
        // the background server's packet timing or the ship's ambient effects.
        auto worldTemplate = WorldTemplate::create(*root, Vec2U(width, 128));
        if (!check_feedback_result(worldTemplate, "create empty feedback world"))
            return false;
        auto templateData = (*worldTemplate)->store();
        auto sky = Sky::create(*root, (*worldTemplate)->sky_parameters(), false);
        if (!check_feedback_result(templateData, "encode feedback world") ||
            !check_feedback_result(sky, "create feedback world sky"))
            return false;
        auto skyUpdate = (*sky)->write_update();
        auto context = universe->client()->client_context();
        if (!check_feedback_result(skyUpdate, "encode feedback sky") ||
            !GameTest::check(bool(context), "reuse the authenticated client connection"))
            return false;
        auto start = std::make_shared<WorldStartPacket>();
        start->clientId = context->connection_id();
        start->templateData = std::move(*templateData);
        start->skyData = std::move(skyUpdate->first);
        start->playerStart = start->playerRespawn = {64, 64};
        start->respawnInWorld = true;
        start->worldProperties = JsonObject{};
        if (!check_feedback_result(world->handle_incoming_packets({start}), "handle WorldStart") ||
            !GameTest::check(world->in_world(), "publish the new feedback world"))
            return false;
        world->set_client_window({48, 58, 86, 70});
        world->set_full_bright(true);
        world->set_async_lighting(false);
        return true;
    }

    bool enqueue(std::initializer_list<DamageNotification> events) const {
        List<std::shared_ptr<Packet>> packets;
        for (auto const& event : events)
            packets.push_back(std::make_shared<DamageNotificationPacket>(
                RemoteDamageNotification{NULL_ENTITY_ID, event}));
        return check_feedback_result(world->handle_incoming_packets(packets),
                                     "receive ordered damage notifications");
    }

    bool tick(std::source_location at = std::source_location::current()) const {
        return check_feedback_result(world->update(FEEDBACK_TICK), "tick the WorldClient", at);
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
                GameTest::check(particle.position[1] == FEEDBACK_Y,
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
        for (auto const& sample : world->pull_pending_audio()) {
            if (sample->range_multiplier() != FEEDBACK_SOUND_RANGE)
                continue;
            auto position = sample->position();
            auto duration = sample->total_time();
            GameTest::check(duration && *duration > 0, "feedback owns a decoded audio sample", at);
            if (GameTest::check(position && (*position)[1] == FEEDBACK_Y,
                                "feedback audio is placed at the hit position", at))
                actual.push_back((*position)[0]);
        }
        GameTest::check(actual == expected,
                        "feedback audio positions and order match the delivered notifications", at);
    }
};

const GameTestRegistration FEEDBACK_DELIVERY(
    "DamageFeedbackTest", "ContinuesAfterEachFailureWithoutReplayingEffects",
    [](GameTest& fixture) {
        FeedbackFixture feedback;
        if (!feedback.initialize(fixture))
            return;
        auto unknownKind = feedback_event(HitType::Hit, 3.f, 51);
        unknownKind.damageSourceKind = "df-probe-unknown-kind";
        if (!feedback.enqueue({feedback_event(HitType::Kill, 2.f, 50, "fallback"), unknownKind,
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
                                                   {53, "df:effect:survivor"},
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

const GameTestRegistration FEEDBACK_NUMBERS(
    "DamageFeedbackTest", "BatchesExactNumberKeysAndClearsThemOnWorldStop", [](GameTest& fixture) {
        FeedbackFixture feedback;
        if (!feedback.initialize(fixture))
            return;
        constexpr float NAN = std::numeric_limits<float>::quiet_NaN();
        constexpr float INFINITY = std::numeric_limits<float>::infinity();
        constexpr float HUGE = 2147483648.f;
        constexpr float LARGE = 1500000000.f;
        constexpr EntityId UNROUTABLE = std::numeric_limits<EntityId>::min();
        if (!feedback.enqueue(
                {feedback_event(HitType::Hit, 3.f, 60, {}, NULL_ENTITY_ID, UNROUTABLE),
                 feedback_event(HitType::Hit, -1.f, 61, {}, NULL_ENTITY_ID, UNROUTABLE),
                 feedback_event(HitType::StrongHit, 9.f, 62, {}, NULL_ENTITY_ID, UNROUTABLE),
                 feedback_event(HitType::Kill, NAN, 63, "fallback", NULL_ENTITY_ID, UNROUTABLE),
                 feedback_event(HitType::Kill, INFINITY, 63, {}, NULL_ENTITY_ID, UNROUTABLE),
                 feedback_event(HitType::Kill, HUGE, 63, {}, NULL_ENTITY_ID, UNROUTABLE),
                 feedback_event(HitType::Hit, 7.f, 64, {}, FEEDBACK_SOURCE, UNROUTABLE),
                 feedback_event(HitType::Hit, 8.f, 65, {}, NULL_ENTITY_ID, 101),
                 feedback_event(HitType::Kill, 2.f, 66, {}, NULL_ENTITY_ID, UNROUTABLE),
                 feedback_event(HitType::Hit, 1.0625f, 67, {}, FEEDBACK_SOURCE, 102),
                 feedback_event(HitType::Hit, 0.0625f, 74, {}, FEEDBACK_SOURCE, 102),
                 feedback_event(HitType::Hit, LARGE, 68, {}, FEEDBACK_SOURCE, 103),
                 feedback_event(HitType::Hit, LARGE, 69, {}, FEEDBACK_SOURCE, 103),
                 feedback_event(HitType::Hit, LARGE, 70, {}, FEEDBACK_SOURCE, 104),
                 feedback_event(HitType::Kill, LARGE, 71, {}, FEEDBACK_SOURCE, 104),
                 feedback_event(HitType::Kill, 3.f, 72, {}, FEEDBACK_SOURCE, 104),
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
                {feedback_event(HitType::Hit, 27.f, 77, {}, NULL_ENTITY_ID, UNROUTABLE)}) ||
            !feedback.tick())
            return;
        feedback.expect_particles(published, true);
        GameTest::check(feedback.log->messages() == diagnostics,
                        "a failed expiry does not stay queued for replay");

        // Leave behind a scheduled ordinary number, published particles, and an
        // unread notification; none may survive WorldStop into the second world.
        if (!feedback.enqueue({feedback_event(HitType::Kill, 31.f, 78, "fallback")}) ||
            !check_feedback_result(feedback.world->handle_incoming_packets(
                                       {std::make_shared<WorldStopPacket>(
                                           "feedback world change")}),
                                   "handle WorldStop") ||
            !GameTest::check(!feedback.world->in_world(), "leave the first world"))
            return;
        feedback.expect_particles({});
        if (!feedback.enter_world(192) ||
            !feedback.enqueue(
                {feedback_event(HitType::Kill, 6.f, 79, {}, NULL_ENTITY_ID, UNROUTABLE)}) ||
            !feedback.tick())
            return;
        feedback.expect_particles({{79, "df:normal:6"}});
        feedback.expect_audio({});
    });

}  // namespace
