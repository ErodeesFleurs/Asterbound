#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.actor_movement_controller;
import star.collision_block;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.liquid_types;
import star.lua;
import star.lua_actor_movement_component;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.lua_root;
import star.material_database;
import star.material_types;
import star.movement_controller;
import star.platformer_astar;
import star.platformer_astar_types;
import star.poly;
import star.rect;
import star.root;
import star.simulation_batches;
import star.string;
import star.tile_modification;
import star.vector;
import star.world_lua_bindings;
import star.world_server;
import star.world_tiles;

using namespace Star;

namespace {

template <typename Callback>
concept platform_world_callback =
    std::invocable<Callback&, WorldServer&, Vec2F, ActorMovementParameters&> &&
    std::same_as<std::invoke_result_t<Callback&, WorldServer&, Vec2F, ActorMovementParameters&>,
                 void>;

template <platform_world_callback Callback>
void with_platform_world(GameTest& fixture, Callback callback,
                         std::optional<std::reference_wrapper<Root>> owner = {}) {
    auto& root = owner ? owner->get() : fixture.root();
    auto storage = File::ephemeral_file(root.random());
    ASSERT_TRUE(storage) << storage.error().what();
    auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
    ASSERT_TRUE(created) << created.error().what();
    auto world = *created;
    auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
    world->set_spawning_enabled(false);
    world->set_tile_protection_enabled(false);
    Vec2I origin(1024, 1024);
    ASSERT_TRUE(world->generate_region(RectI::with_size(origin - Vec2I(20, 16), Vec2I(40, 40))));
    ASSERT_TRUE(world->set_dungeon_gravity(NO_DUNGEON_ID, 60.0f));
    ASSERT_TRUE(world->set_dungeon_gravity(CONSTRUCTION_DUNGEON_ID, 60.0f));
    auto materials = root.content().get<MaterialDatabase>();
    ASSERT_TRUE(materials) << materials.error().what();
    auto dirt = (*materials)->material_id("dirt");
    ASSERT_TRUE(dirt) << dirt.error().what();
    auto place = [&](Vec2I position) -> std::expected<void, StarException> {
        auto tile = world->modify_server_tile(position, true);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return std::unexpected(StarException("Platform fixture tile is unavailable"));
        (*tile)->get().background = STRUCTURE_MATERIAL_ID;
        auto placed =
            world->force_modify_tile(position,
                                     PlaceMaterial{TileLayer::Foreground, *dirt, MaterialHue(0),
                                                   TileCollisionOverride::Block},
                                     true);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
        if (!*placed)
            return std::unexpected(
                StarException("Platform fixture material placement was rejected"));
        return {};
    };
    for (int x = -12; x <= 12; ++x)
        ASSERT_TRUE(place(origin + Vec2I(x, 0)));
    for (int y = 1; y <= 5; ++y)
        ASSERT_TRUE(place(origin + Vec2I(2, y)));

    auto defaults = ActorMovementParameters::sensible_defaults(root);
    ASSERT_TRUE(defaults) << defaults.error().what();
    auto parameters = std::move(*defaults);
    parameters.standingPoly = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
    parameters.crouchingPoly = parameters.standingPoly;
    parameters.mass = 1.0f;
    parameters.airForce = 128.0f;
    parameters.flySpeed = 8.0f;
    parameters.runSpeed = 8.0f;
    parameters.walkSpeed = 4.0f;
    parameters.gravityMultiplier = 1.0f;
    parameters.airBuoyancy = 0.0f;
    parameters.liquidBuoyancy = 0.0f;
    parameters.pathExploreRate = 1000.0f;
    callback(*world, Vec2F(origin), parameters);
}

std::expected<platformer_a_star::Path, StarException>
search_path(WorldServer& world, Vec2F start, Vec2F target, ActorMovementParameters parameters,
            platformer_a_star::Parameters searchParameters, std::optional<unsigned> budget,
            std::optional<std::reference_wrapper<unsigned>> pending = {}) {
    auto created =
        platformer_a_star::PathFinder::create(world, start, target, std::move(parameters),
                                              std::move(searchParameters));
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto finder = std::move(*created);
    for (unsigned iteration = 0; iteration < 20000; ++iteration) {
        auto explored = finder->explore(budget);
        if (!explored)
            return std::unexpected(std::move(explored.error()));
        if (!*explored) {
            if (pending)
                ++pending->get();
            continue;
        }
        if (!**explored || !finder->result())
            return std::unexpected(
                StarException("Platform fixture search failed to reach its target"));
        auto repeated = finder->explore(budget);
        if (!repeated)
            return std::unexpected(std::move(repeated.error()));
        if (*repeated != std::optional<bool>(true))
            return std::unexpected(StarException("Platform search changed terminal outcome"));
        auto path = finder->extract_result();
        if (finder->result())
            return std::unexpected(StarException("Platform extraction retained its result"));
        repeated = finder->explore(budget);
        if (!repeated)
            return std::unexpected(std::move(repeated.error()));
        if (*repeated != std::optional<bool>(true))
            return std::unexpected(StarException("Platform extraction changed terminal outcome"));
        return std::move(*path);
    }
    return std::unexpected(
        StarException("Platform fixture exceeded its deterministic search budget"));
}

void expect_same_path(platformer_a_star::Path const& actual,
                      platformer_a_star::Path const& expected) {
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < actual.size(); ++i) {
        EXPECT_EQ(actual[i].action, expected[i].action);
        EXPECT_EQ(actual[i].source, expected[i].source);
        EXPECT_EQ(actual[i].target, expected[i].target);
        EXPECT_EQ(actual[i].jumpVelocity, expected[i].jumpVelocity);
        EXPECT_EQ(actual[i].cost, expected[i].cost);
    }
}

void record_path(std::string const& label, platformer_a_star::Path const& path, unsigned pending) {
    // Hex float bits retain every coordinate, velocity and cost in edge order.
    std::string trace = std::to_string(pending);
    auto vector = [&](Vec2F const& vec) {
        for (float component : {vec[0], vec[1]})
            std::format_to(std::back_inserter(trace), ",{:08x}",
                           std::bit_cast<std::uint32_t>(component));
    };
    auto node = [&](platformer_a_star::Node const& value) {
        vector(value.position);
        trace += value.velocity ? ",v" : ",-";
        if (value.velocity)
            vector(*value.velocity);
    };
    for (auto const& edge : path) {
        std::format_to(std::back_inserter(trace), ";{},{:08x}", static_cast<unsigned>(edge.action),
                       std::bit_cast<std::uint32_t>(edge.cost));
        node(edge.source);
        node(edge.target);
        vector(edge.jumpVelocity);
    }
    testing::Test::RecordProperty(label, trace);
}

std::expected<void, StarException> place_ledge(Root& root, WorldServer& world, Vec2F origin,
                                               TileCollisionOverride collision) {
    auto materials = root.content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto dirt = (*materials)->material_id("dirt");
    if (!dirt)
        return std::unexpected(std::move(dirt.error()));
    for (int x = -8; x <= -6; ++x) {
        Vec2I position = Vec2I(origin) + Vec2I(x, 5);
        auto tile = world.modify_server_tile(position, true);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return std::unexpected(StarException("Platform fixture ledge tile is unavailable"));
        (*tile)->get().background = STRUCTURE_MATERIAL_ID;
        auto placed = world.force_modify_tile(position,
                                              PlaceMaterial{TileLayer::Foreground, *dirt,
                                                            MaterialHue(0), collision},
                                              true);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
        if (!*placed)
            return std::unexpected(StarException("Platform fixture ledge placement was rejected"));
    }
    return {};
}

platformer_a_star::Parameters explicit_bounds() {
    platformer_a_star::Parameters parameters;
    parameters.boundBox = RectF(-0.4f, -0.25f, 0.4f, 0.25f);
    parameters.standingBoundBox = RectF(-0.125f, -0.25f, 0.125f, 0.25f);
    parameters.droppingBoundBox = RectF(-0.75f, -0.25f, 0.75f, 0.25f);
    parameters.mustEndOnGround = true;
    parameters.maxDistance = 16.0f;
    parameters.maxNodesToSearch = 1000;
    return parameters;
}

void expect_simulated_landing(WorldServer& world, platformer_a_star::Path const& path, Vec2F start,
                              Vec2F target, RectF const& fullBounds) {
    ASSERT_FALSE(path.empty());
    EXPECT_EQ(path[0].source.position, start);
    EXPECT_EQ(path.back().target.position, target);
    EXPECT_FALSE(path.back().target.velocity);
    bool hasArc = false;
    bool hasLand = false;
    for (std::size_t i = 0; i < path.size(); ++i) {
        auto const& edge = path[i];
        if (i > 0)
            EXPECT_EQ(edge.source, path[i - 1].target);
        auto collided = world.poly_collision(PolyF(fullBounds.translated(edge.target.position)));
        ASSERT_TRUE(collided) << collided.error().what();
        EXPECT_FALSE(*collided);
        if (edge.action == platformer_a_star::Action::Arc) {
            hasArc = true;
            ASSERT_TRUE(edge.target.velocity);
            EXPECT_LT((*edge.target.velocity)[1], 0.0f);
            EXPECT_GT(edge.cost, 0.0f);
            EXPECT_NEAR(edge.cost, (edge.target.position - edge.source.position).magnitude(),
                        0.0001f);
        } else if (edge.action == platformer_a_star::Action::Land) {
            hasLand = true;
            EXPECT_FLOAT_EQ(edge.cost, 0.0f);
            EXPECT_EQ(edge.source.position, edge.target.position);
            ASSERT_TRUE(edge.source.velocity);
            EXPECT_LT((*edge.source.velocity)[1], -5.0f);
            EXPECT_FALSE(edge.target.velocity);
        } else {
            EXPECT_TRUE(edge.action == platformer_a_star::Action::Walk ||
                        edge.action == platformer_a_star::Action::Drop);
        }
    }
    EXPECT_TRUE(hasArc);
    EXPECT_TRUE(hasLand);
}

const GameTestRegistration NAVIGATION_QUEUE(
    "PlatformerAStar", "QueuedFlightCoalescesSleepsWakesAndDrainsInOrder", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            using namespace platformer_a_star;
            parameters.gravityEnabled = false;
            auto start = origin + Vec2F(-10, 7.25f);
            auto make = [&](float distance) {
                return PathFinder::create(world, start, start + Vec2F(distance, 0), parameters);
            };
            NavigationQueue queue(32);
            auto first = make(16);
            auto same = make(16);
            auto second = make(12);
            auto cancelled = make(14);
            ASSERT_TRUE(first && same && second && cancelled);
            auto submit = [&](auto& finder) {
                auto status = queue.poll(*finder, 32);
                ASSERT_TRUE(status);
                EXPECT_FALSE(status->has_value());
            };
            submit(cancelled);
            cancelled->reset();
            submit(first);
            submit(same);
            submit(second);
            EXPECT_EQ(*first, *same);
            EXPECT_NE(*first, *second);
            auto batches = fixture.root().simulation_batches();
            std::array remote{RectF(10, 10, 20, 20)};
            queue.advance(batches, remote);
            EXPECT_FALSE((*first)->result());
            std::array near{RectF::with_center(start, Vec2F(4, 4))};
            queue.advance(batches, near);
            ASSERT_TRUE((*first)->result());
            EXPECT_EQ((*same)->result()->back().target.position, start + Vec2F(16, 0));
            auto route = (*same)->shared_result();
            ASSERT_TRUE(route);
            auto extracted = (*first)->extract_result();
            ASSERT_TRUE(extracted);
            ASSERT_FALSE((*first)->result());
            // A separate consumer can take and edit a result without invalidating
            // the immutable edges already leased by an actor.
            extracted->clear();
            ASSERT_FALSE(route->empty());
            EXPECT_EQ(route->back().target.position, start + Vec2F(16, 0));
            EXPECT_FALSE((*second)->result());
            queue.advance(batches, remote);
            queue.advance(batches, remote);
            ASSERT_TRUE((*second)->result());
            EXPECT_EQ((*second)->result()->back().target.position, start + Vec2F(12, 0));
            EXPECT_FALSE(queue.pending());

            NavigationQueue wave(1024);
            std::vector<std::shared_ptr<PathFinder>> searches;
            for (unsigned i = 0; i < 16; ++i) {
                auto finder = make(8 + i);
                ASSERT_TRUE(finder);
                searches.push_back(std::move(*finder));
                ASSERT_TRUE(wave.poll(searches.back(), 32));
            }
            wave.advance(batches);
            for (unsigned i = 0; i < searches.size(); ++i) {
                ASSERT_TRUE(searches[i]->result());
                EXPECT_EQ(searches[i]->result()->back().target.position, start + Vec2F(8 + i, 0));
            }
        });
    });

const GameTestRegistration NAVIGATION_SEARCH_HISTORY(
    "PlatformerAStar", "QueuedSlicesKeepStartedHistoryAndSurvivingOwners", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            using namespace platformer_a_star;
            parameters.gravityEnabled = false;
            Vec2F start = origin + Vec2F(0, 8.25f);
            auto make = [&] {
                return PathFinder::create(world, start, start + Vec2F(1, 0), parameters);
            };
            auto started = make();
            auto cancelled = make();
            auto survivor = make();
            ASSERT_TRUE(started && cancelled && survivor);
            auto first = (*started)->explore(1);
            ASSERT_TRUE(first);
            ASSERT_FALSE(first->has_value());

            NavigationQueue queue(1);
            ASSERT_TRUE(queue.poll(*started, 1));
            ASSERT_TRUE(queue.poll(*cancelled, 1));
            ASSERT_TRUE(queue.poll(*survivor, 1));
            cancelled->reset();
            auto batches = fixture.root().simulation_batches();
            queue.advance(batches);
            ASSERT_TRUE((*started)->result());
            EXPECT_FALSE((*survivor)->result());  // No inherited expansion from the first owner.
            queue.advance(batches);
            EXPECT_FALSE((*survivor)->result());
            ASSERT_TRUE(queue.poll(*survivor, 1));
            queue.advance(batches);
            ASSERT_TRUE((*survivor)->result());
            EXPECT_EQ((*survivor)->result()->back().target.position, start + Vec2F(1, 0));
            EXPECT_FALSE(queue.pending());
        });
    });

const GameTestRegistration PLATFORM_SIMULATED_LANDINGS(
    "PlatformerAStar", "FallingAndPlatformDropProduceArcLandTransitions", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            ASSERT_TRUE(
                place_ledge(fixture.root(), world, origin, TileCollisionOverride::Platform));
            parameters.gravityEnabled = true;
            parameters.airJumpProfile.jumpSpeed.reset();
            parameters.walkSpeed.reset();
            parameters.runSpeed.reset();
            auto searchParameters = explicit_bounds();
            searchParameters.dropCost = 0.25f;
            // Free fall and platform drop enter arc simulation differently; both
            // must eventually preserve the zero-cost Land transition.
            for (bool drop : {false, true}) {
                SCOPED_TRACE(drop ? "platform drop" : "free fall");
                Vec2F start = origin + (drop ? Vec2F(-7, 6.25f) : Vec2F(-3, 8.25f));
                Vec2F target = origin + (drop ? Vec2F(-7, 1.25f) : Vec2F(-3, 1.25f));
                auto path = search_path(world, start, target, parameters, searchParameters, {});
                ASSERT_TRUE(path) << path.error().what();
                expect_simulated_landing(world, *path, start, target, *searchParameters.boundBox);
                ASSERT_FALSE(path->empty());
                EXPECT_EQ(path->back().action, platformer_a_star::Action::Land);
                EXPECT_EQ((*path)[0].action,
                          drop ? platformer_a_star::Action::Drop : platformer_a_star::Action::Arc);
                if (drop) {
                    EXPECT_FLOAT_EQ((*path)[0].cost, 0.25f);
                    EXPECT_EQ((*path)[0].target.position, start - Vec2F(0, 1));
                    ASSERT_TRUE((*path)[0].target.velocity);
                    EXPECT_LT((*(*path)[0].target.velocity)[1], -5.0f);
                }
                for (auto const& edge : *path) {
                    EXPECT_FLOAT_EQ(edge.target.position[0], start[0]);
                    EXPECT_LE(edge.target.position[1], edge.source.position[1]);
                }
                unsigned pending = 0;
                auto budgeted = search_path(world, start, target, parameters, searchParameters, 2,
                                            std::ref(pending));
                ASSERT_TRUE(budgeted) << budgeted.error().what();
                expect_same_path(*budgeted, *path);
                EXPECT_GT(pending, 0u);
                record_path(drop ? "platform_drop" : "free_fall", *budgeted, pending);
                // The final Arc can cross the radius, but the simultaneous Land starts
                // at its out-of-radius contact, not at the expanded Arc source.
                ASSERT_GE(path->size(), 2u);
                auto const& lastArc = (*path)[path->size() - 2];
                ASSERT_EQ(lastArc.action, platformer_a_star::Action::Arc);
                float arcSourceDistance =
                    world.geometry().diff(start, lastArc.source.position).magnitude();
                float contactDistance =
                    world.geometry().diff(start, lastArc.target.position).magnitude();
                ASSERT_LT(arcSourceDistance, contactDistance);
                searchParameters.maxDistance = std::midpoint(arcSourceDistance, contactDistance);
                auto restricted =
                    platformer_a_star::PathFinder::create(world, start, target, parameters,
                                                          searchParameters);
                ASSERT_TRUE(restricted) << restricted.error().what();
                auto done = (*restricted)->explore({});
                ASSERT_TRUE(done) << done.error().what();
                EXPECT_EQ(*done, std::optional<bool>(false));
                done = (*restricted)->explore(1);
                ASSERT_TRUE(done) << done.error().what();
                EXPECT_EQ(*done, std::optional<bool>(false));
                EXPECT_FALSE((*restricted)->result());
            }
        });
    });

const GameTestRegistration PLATFORM_SLOW_ARCS(
    "PlatformerAStar", "SlowArcsCanProgressStallOrExhaustSimulationWork", [](GameTest& fixture) {
        with_platform_world(fixture, [](WorldServer& world, Vec2F origin,
                                        ActorMovementParameters parameters) {
            parameters.gravityEnabled = true;
            parameters.airJumpProfile.jumpSpeed.reset();
            parameters.walkSpeed.reset();
            parameters.runSpeed.reset();
            auto searchParameters = explicit_bounds();
            searchParameters.mustEndOnGround = false;

            {
                SCOPED_TRACE(
                    "a tiny falling step initially leaves position and rounded position unchanged");
                parameters.gravityMultiplier = 2.0e-6f;
                Vec2F start = origin + Vec2F(-3, 8.25f);
                Vec2F target = start - Vec2F(0, 1);
                auto path = search_path(world, start, target, parameters, searchParameters, 1);
                ASSERT_TRUE(path) << path.error().what();
                ASSERT_EQ(path->size(), 1u);
                auto const& edge = path->front();
                EXPECT_EQ(edge.action, platformer_a_star::Action::Arc);
                EXPECT_EQ(edge.source.position, start);
                EXPECT_FALSE(edge.source.velocity);
                EXPECT_FLOAT_EQ(edge.target.position[0], start[0]);
                EXPECT_LT(edge.target.position[1], start[1] - 0.5f);
                EXPECT_GT(edge.target.position[1], target[1]);
                ASSERT_TRUE(edge.target.velocity);
                EXPECT_GT((*edge.target.velocity)[1], -0.05f);
                EXPECT_LT((*edge.target.velocity)[1], 0.0f);
            }

            {
                SCOPED_TRACE("neither position nor velocity can change in a very small jump");
                parameters.gravityMultiplier = 1.0e-15f;
                parameters.airJumpProfile.jumpSpeed = 1.0e-4f;
                Vec2F start = origin + Vec2F(-3, 1.25f);
                auto localSearch = searchParameters;
                localSearch.jumpCost = 0.5f;
                localSearch.maxFScore = 5.0;
                auto finder =
                    platformer_a_star::PathFinder::create(world, start, start + Vec2F(0, 2),
                                                          parameters, localSearch);
                ASSERT_TRUE(finder) << finder.error().what();
                // This score window keeps the vertical Jump nodes, but prunes Walks.
                auto started = (*finder)->explore(1);
                ASSERT_TRUE(started) << started.error().what();
                ASSERT_FALSE(started->has_value());
                auto result = (*finder)->explore();
                ASSERT_TRUE(result) << result.error().what();
                EXPECT_EQ(*result, std::optional<bool>(false));
                EXPECT_FALSE((*finder)->result());
            }

            {
                SCOPED_TRACE("changing velocity does not make a same-node arc unbounded");
                parameters.gravityMultiplier = 1.0e-12f;
                parameters.airJumpProfile.jumpSpeed.reset();
                Vec2F start = origin + Vec2F(-3, 8.25f);
                auto finder =
                    platformer_a_star::PathFinder::create(world, start, start - Vec2F(0, 1),
                                                          parameters, searchParameters);
                ASSERT_TRUE(finder) << finder.error().what();
                auto exhausted = (*finder)->explore(1);
                ASSERT_FALSE(exhausted);
                EXPECT_TRUE(exhausted.error().is<MovementControllerException>());
                EXPECT_NE(std::string_view(exhausted.error().what())
                              .find("PathFinder arc simulation exceeded"),
                          std::string_view::npos);
                auto repeated = (*finder)->explore();
                ASSERT_FALSE(repeated);
                EXPECT_EQ(repeated.error().what(), exhausted.error().what());
                EXPECT_FALSE((*finder)->result());
            }
        });
    });

const GameTestRegistration PLATFORM_STANDING_BOUNDS(
    "PlatformerAStar", "WalkOffLedgeUsesStandingPolyWithBoundsOverrides", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            ASSERT_TRUE(place_ledge(fixture.root(), world, origin, TileCollisionOverride::Block));
            parameters.gravityEnabled = true;
            parameters.airJumpProfile.jumpSpeed.reset();
            parameters.walkSpeed = 4.0f;
            parameters.runSpeed.reset();
            auto searchParameters = explicit_bounds();
            Vec2F start = origin + Vec2F(-6, 6.25f);
            Vec2F target = origin + Vec2F(-2, 1.25f);
            auto path = search_path(world, start, target, parameters, searchParameters, {});
            ASSERT_TRUE(path) << path.error().what();
            expect_simulated_landing(world, *path, start, target, *searchParameters.boundBox);
            bool walkedOff = false;
            for (auto const& edge : *path) {
                if (edge.action != platformer_a_star::Action::Walk || !edge.target.velocity)
                    continue;
                walkedOff = true;
                EXPECT_EQ(edge.source.position, origin + Vec2F(-5, 6.25f));
                // This quarter-tile offset comes from standingPoly, not any of the
                // three deliberately distinct overridden query-box widths.
                EXPECT_EQ(edge.target.position, edge.source.position + Vec2F(0.25f, 0));
                EXPECT_EQ(*edge.target.velocity, Vec2F(4, 0));
            }
            EXPECT_TRUE(walkedOff);
            auto budgeted = search_path(world, start, target, parameters, searchParameters, 1);
            ASSERT_TRUE(budgeted) << budgeted.error().what();
            expect_same_path(*budgeted, *path);
        });
    });

const GameTestRegistration PLATFORM_MISSING_STANDING_POLY(
    "PlatformerAStar", "BoundsOverridesPreserveMissingStandingPolyErrorTiming",
    [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            ASSERT_TRUE(place_ledge(fixture.root(), world, origin, TileCollisionOverride::Block));
            parameters.gravityEnabled = true;
            parameters.airJumpProfile.jumpSpeed.reset();
            parameters.standingPoly.reset();
            auto searchParameters = explicit_bounds();
            // Stand/Drop overrides alone cannot supply the Full box used to round
            // the endpoints: this error must occur during construction.
            searchParameters.boundBox.reset();
            auto missingFull =
                platformer_a_star::PathFinder::create(world, origin + Vec2F(-10, 1.25f),
                                                      origin + Vec2F(-8, 1.25f), parameters,
                                                      searchParameters);
            ASSERT_FALSE(missingFull);
            EXPECT_NE(std::string_view(missingFull.error().what())
                          .find("requires standingPoly or boundBox"),
                      std::string_view::npos);
            searchParameters = explicit_bounds();
            // A Full override is sufficient on continuous ground, without eagerly
            // requiring the standing polygon needed only by walking off a ledge.
            auto flatPath =
                search_path(world, origin + Vec2F(-10, 1.25f), origin + Vec2F(-8, 1.25f),
                            parameters, searchParameters, {});
            ASSERT_TRUE(flatPath) << flatPath.error().what();
            ASSERT_EQ(flatPath->size(), 2u);
            for (auto const& edge : *flatPath)
                EXPECT_EQ(edge.action, platformer_a_star::Action::Walk);
            auto finder = platformer_a_star::PathFinder::create(world, origin + Vec2F(-5, 6.25f),
                                                                origin + Vec2F(-2, 1.25f),
                                                                parameters, searchParameters);
            ASSERT_TRUE(finder) << finder.error().what();
            auto untouched = (*finder)->explore(0);
            ASSERT_TRUE(untouched) << untouched.error().what();
            EXPECT_FALSE(untouched->has_value());
            auto walkedOff = (*finder)->explore(1);
            ASSERT_FALSE(walkedOff);
            EXPECT_NE(std::string_view(walkedOff.error().what())
                          .find("requires standingPoly for walking"),
                      std::string_view::npos);
        });
    });

const GameTestRegistration PLATFORM_SEARCH_BUDGETS(
    "PlatformerAStar", "BudgetsPreserveTerrainAndFlightPaths", [](GameTest& fixture) {
        with_platform_world(fixture, [](WorldServer& world, Vec2F origin,
                                        ActorMovementParameters parameters) {
            for (bool flying : {false, true}) {
                SCOPED_TRACE(flying ? "flight over real wall" : "walk on real floor");
                parameters.gravityEnabled = !flying;
                Vec2F start = origin + (flying ? Vec2F(-6, 4.25f) : Vec2F(-8, 1.25f));
                Vec2F target = origin + (flying ? Vec2F(6, 4.25f) : Vec2F(-3, 1.25f));
                platformer_a_star::Parameters searchParameters;
                searchParameters.mustEndOnGround = !flying;
                searchParameters.maxDistance = 20.0f;
                searchParameters.maxNodesToSearch = 2000;
                auto oracle = search_path(world, start, target, parameters, searchParameters, {});
                ASSERT_TRUE(oracle) << oracle.error().what();
                ASSERT_FALSE(oracle->empty());
                EXPECT_EQ((*oracle)[0].source.position, start);
                EXPECT_EQ(oracle->back().target.position, target);
                bool detoured = false;
                for (auto const& edge : *oracle) {
                    EXPECT_EQ(edge.action, flying ? platformer_a_star::Action::Fly
                                                  : platformer_a_star::Action::Walk);
                    detoured |= edge.target.position[1] >= origin[1] + 6.25f;
                    auto collisionPoly = *parameters.standingPoly;
                    collisionPoly.translate(edge.target.position);
                    auto collided = world.poly_collision(collisionPoly);
                    ASSERT_TRUE(collided) << collided.error().what();
                    EXPECT_FALSE(*collided);
                }
                if (flying)
                    EXPECT_TRUE(detoured);
                for (unsigned budget : {1u, 2u, 7u}) {
                    SCOPED_TRACE(budget);
                    auto actual =
                        search_path(world, start, target, parameters, searchParameters, budget);
                    ASSERT_TRUE(actual) << actual.error().what();
                    expect_same_path(*actual, *oracle);
                }
            }
        });
    });

const GameTestRegistration NAVIGATION_SLICE_LIQUID(
    "PlatformerAStar", "SwimmingFrontierResamplesWaterAfterSlice", [](GameTest& fixture) {
        with_platform_world(fixture, [](WorldServer& world, Vec2F origin,
                                        ActorMovementParameters parameters) {
            using namespace platformer_a_star;
            parameters.gravityEnabled = false;
            parameters.minimumLiquidPercentage = 0.5f;
            Vec2F start = origin + Vec2F(-10, 8.25f);
            Vec2F goal = start + Vec2F(2, 0);
            auto fill = [&](float level) {
                for (int x = -1; x <= 2; ++x)
                    ASSERT_TRUE(
                        world.set_liquid(Vec2I(start) + Vec2I(x, 0), LiquidId(1), level, 1.0f));
            };
            fill(0.75f);
            Parameters policy;
            policy.swimCost = 1.0f;
            auto finder = PathFinder::create(world, start, goal, parameters, policy);
            ASSERT_TRUE(finder) << finder.error().what();
            auto first = (*finder)->explore(1);
            ASSERT_TRUE(first) << first.error().what();
            ASSERT_FALSE(first->has_value());

            // Swimming already inspected the liquid at the next node before
            // enqueuing it. Its own expansion must see the new level.
            fill(0.1f);
            auto rest = (*finder)->explore();
            ASSERT_TRUE(rest) << rest.error().what();
            ASSERT_EQ(*rest, true);
            auto const& path = (*finder)->result();
            ASSERT_TRUE(path);
            ASSERT_EQ(path->size(), 2u);
            EXPECT_EQ(path->front().action, Action::Swim);
            EXPECT_EQ(path->back().action, Action::Fly);
            EXPECT_EQ(path->back().target.position, goal);
        });
    });

const GameTestRegistration ACTOR_SHARED_NAVIGATION(
    "PathController", "QueuedActorsShareBudgetButNotProgressOrCancellation", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(
            write_test_assets(overlay,
                              {{"_metadata", R"({"name":"actor_navigation"})"},
                               {"worldserver.config.patch",
                                R"([{"op":"add","path":"/navigationNodesPerTick","value":4}])"}}));
        auto owner = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(owner) << owner.error().what();
        auto& root = **owner;
        with_platform_world(
            fixture,
            [&](WorldServer& world, Vec2F origin, ActorMovementParameters parameters) {
                parameters.gravityEnabled = false;
                parameters.pathExploreRate = 4;
                auto first = ActorMovementController::create(root, parameters);
                auto second = ActorMovementController::create(root, parameters);
                ASSERT_TRUE(first && second);
                auto& a = **first;
                auto& b = **second;
                a.init(world);
                b.init(world);
                auto uninit = make_scope_exit([&] {
                    a.uninit();
                    b.uninit();
                });
                auto start = origin + Vec2F(-7, 8.25f);
                auto goal = start + Vec2F(3, 0);
                a.set_position(start);
                b.set_position(start);
                auto request = [&](ActorMovementController& actor) {
                    auto status = actor.control_path_move(goal);
                    ASSERT_TRUE(status) << status.error().what();
                    EXPECT_FALSE(status->has_value());
                };
                request(a);
                request(b);
                ASSERT_TRUE(a.pathfinding() && b.pathfinding());
                auto queue = world.navigation_queue();
                ASSERT_TRUE(queue);
                queue->get().advance(
                    root.simulation_batches());  // Exactly one four-candidate slice.
                request(a);
                request(b);
                ASSERT_FALSE(a.pathfinding());
                ASSERT_FALSE(b.pathfinding());
                ASSERT_TRUE(a.tick_master(0.0625f));
                request(a);
                ASSERT_TRUE(a.tick_master(0.0625f));
                EXPECT_EQ(a.position(), start + Vec2F(0.5f, 0));
                ASSERT_TRUE(b.tick_master(0.0625f));
                EXPECT_EQ(b.position(), start);
                a.clear_controls();
                request(b);
                ASSERT_TRUE(b.tick_master(0.0625f));
                EXPECT_EQ(b.position(), start + Vec2F(0.5f, 0));
                EXPECT_FALSE(queue->get().pending());
            },
            std::ref(root));
    });

const GameTestRegistration ACTOR_EDITED_ROUTE(
    "PathController", "TerrainEditInvalidatesAnAlreadyAcceptedEdge", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            auto created = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(created) << created.error().what();
            auto& actor = **created;
            actor.init(world);
            auto uninit = make_scope_exit([&] { actor.uninit(); });
            auto start = origin + Vec2F(-7, 6.25f);
            actor.set_position(start);
            PathController controller(world);
            ASSERT_TRUE(controller.find_path(actor, start - Vec2F(0, 3)));
            ASSERT_EQ(controller.current_action(), platformer_a_star::Action::Fly);
            ASSERT_TRUE(controller.move(actor, parameters, actor.base_modifiers(), false, 0.0625f));
            ASSERT_TRUE(place_ledge(fixture.root(), world, origin, TileCollisionOverride::Block));
            auto progress =
                controller.move(actor, parameters, actor.base_modifiers(), false, 0.0625f);
            ASSERT_TRUE(progress) << progress.error().what();
            EXPECT_FALSE(progress->has_value());
            EXPECT_FALSE(controller.current_action());
            EXPECT_FALSE(controller.target_position());
            EXPECT_EQ(actor.position(), start);
        });
    });

const GameTestRegistration PLATFORM_REPLAN_TARGET(
    "PathController", "OppositeTargetReplanDoesNotReuseEdgeTimer", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            auto created = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(created) << created.error().what();
            auto actor = *created;
            actor->init(world);
            auto uninit = make_scope_exit([&] { actor->uninit(); });
            Vec2F start = origin + Vec2F(0, 8.25f);
            actor->set_position(start);
            PathController controller(world);
            auto initial = controller.find_path(*actor, start + Vec2F(6, 0));
            ASSERT_TRUE(initial) << initial.error().what();
            EXPECT_FALSE(initial->has_value());
            ASSERT_FALSE(controller.pathfinding());
            EXPECT_EQ(controller.current_action(), platformer_a_star::Action::Fly);
            // move() first evaluates t=0, then accumulates dt. Keep the shared source
            // position while retaining a nonzero timer on the original rightward edge.
            ASSERT_TRUE(
                controller.move(*actor, parameters, actor->base_modifiers(), false, 0.0625f));
            EXPECT_EQ(actor->position(), start);
            auto replanned = controller.find_path(*actor, start - Vec2F(6, 0));
            ASSERT_TRUE(replanned) << replanned.error().what();
            ASSERT_FALSE(controller.pathfinding());
            EXPECT_EQ(controller.target_position(), start - Vec2F(6, 0));
            EXPECT_EQ(controller.current_action(), platformer_a_star::Action::Fly);
            actor->set_velocity(Vec2F(-8, 0));
            ASSERT_TRUE(controller.move(*actor, parameters, actor->base_modifiers(), false, 0.0f));
            // Same Fly action and source, different target: retaining the old timer
            // teleports half a tile left here. A new edge must begin exactly at t=0.
            EXPECT_EQ(actor->position(), start);
            ASSERT_TRUE(
                controller.move(*actor, parameters, actor->base_modifiers(), false, 0.0625f));
            ASSERT_TRUE(controller.move(*actor, parameters, actor->base_modifiers(), false, 0.0f));
            EXPECT_EQ(actor->position(), start - Vec2F(0.5f, 0));
            bool reached = false;
            for (unsigned tick = 0; tick < 100 && !reached; ++tick) {
                auto moved =
                    controller.move(*actor, parameters, actor->base_modifiers(), false, 0.0625f);
                ASSERT_TRUE(moved) << moved.error().what();
                reached = moved->value_or(false);
            }
            EXPECT_TRUE(reached);
            EXPECT_EQ(actor->position(), start - Vec2F(6, 0));
        });
    });

const GameTestRegistration ACTOR_PATH_BUDGET(
    "PathController", "ActorCollectsOneStepAndInvalidatesChangedSearch", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            parameters.pathExploreRate = 1.0f;
            auto created = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(created) << created.error().what();
            auto& actor = **created;
            actor.init(world);
            auto uninit = make_scope_exit([&] { actor.uninit(); });
            Vec2F start = origin + Vec2F(0, 8.25f);
            Vec2F blocked = origin + Vec2F(2, 3.25f);  // Inside the fixture's wall.
            actor.set_position(start);
            auto expectStep = [](auto result, std::optional<bool> expected) {
                ASSERT_TRUE(result) << result.error().what();
                EXPECT_EQ(*result, expected);
            };
            platformer_a_star::Parameters limit;
            limit.maxNodesToSearch = 2;
            expectStep(actor.path_move(blocked, limit), {});
            expectStep(actor.path_move(blocked, limit), {});
            expectStep(actor.path_move(blocked, limit), false);
            expectStep(actor.path_move(blocked, limit), {});
            limit.maxNodesToSearch = 0;
            expectStep(actor.path_move(blocked, limit),
                       false);  // Same target, different in-flight policy.

            limit.maxNodesToSearch = 1;
            expectStep(actor.control_path_move(blocked, false, limit), {});
            ASSERT_TRUE(actor.tick_master(1.0f / 60.0f));
            expectStep(actor.path_move(blocked),
                       false);  // Tick exhausted the search; don't restart it to poll.
            expectStep(actor.control_path_move(blocked, false, limit), {});
            ASSERT_TRUE(actor.tick_master(1.0f / 60.0f));
            limit.maxNodesToSearch = 2;
            expectStep(actor.path_move(blocked, limit),
                       {});  // Old tick result does not match the new policy.

            // Finish a short flight search, then change the policy before taking its first edge.
            Vec2F nearby = start + Vec2F(1, 0);
            expectStep(actor.path_move(nearby), {});
            expectStep(actor.path_move(nearby), {});
            ASSERT_FALSE(actor.pathfinding());
            limit.maxNodesToSearch = 0;
            expectStep(actor.path_move(nearby, limit), false);

            // A background replan can also terminate inside move(), while an old edge is still active.
            PathController controller(world);
            limit.maxNodesToSearch = 2;
            controller.set_parameters(limit);
            expectStep(controller.find_path(actor, nearby), {});
            expectStep(controller.find_path(actor, nearby), {});
            ASSERT_TRUE(controller.current_action());
            expectStep(controller.find_path(actor, blocked), {});
            expectStep(controller.move(actor, parameters, actor.base_modifiers(), false, 0.0f), {});
            expectStep(controller.move(actor, parameters, actor.base_modifiers(), false, 0.0f),
                       false);
        });
    });

const GameTestRegistration ACTOR_NAVIGATION_REPLACEMENT(
    "PathController", "ActorReplacesProbeWithoutInheritingControlOrSearchProgress",
    [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            parameters.pathExploreRate = 1;
            auto created = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(created) << created.error().what();
            auto& actor = **created;
            actor.init(world);
            auto uninit = make_scope_exit([&] { actor.uninit(); });
            Vec2F start = origin + Vec2F(0, 8.25f);
            actor.set_position(start);
            auto step = [](auto status, std::optional<bool> expected) {
                ASSERT_TRUE(status) << status.error().what();
                EXPECT_EQ(*status, expected);
            };
            platformer_a_star::Parameters policy;
            policy.maxNodesToSearch = 1;
            step(actor.control_path_move(start + Vec2F(1, 0), true, policy), {});
            step(actor.path_move(start), true);  // Nearby, but not the previous search's goal.
            EXPECT_FALSE(actor.pathfinding());

            Vec2F blocked = origin + Vec2F(2, 3.25f);
            step(actor.control_path_move(blocked, false, policy), {});
            actor.clear_controls();
            EXPECT_FALSE(actor.pathfinding());
            step(actor.path_move(blocked, policy), {});
            ActorMovementParameters profile;
            profile.standingPoly = PolyF(RectF(-0.4f, -0.25f, 0.4f, 0.25f));
            ASSERT_TRUE(actor.update_base_parameters(profile));
            step(actor.path_move(blocked, policy), {});  // New collision bounds, fresh frontier.
            ActorMovementParameters force;
            force.airForce = 256;
            ASSERT_TRUE(actor.update_base_parameters(force));
            step(actor.path_move(blocked, policy), false);  // Force alone leaves A* intact.

            parameters.pathExploreRate = 1000;
            ASSERT_TRUE(actor.reset_base_parameters(parameters));
            policy.maxNodesToSearch.reset();
            Vec2F right = start + Vec2F(6, 0);
            Vec2F left = start - Vec2F(6, 0);
            step(actor.control_path_move(right, true, policy), {});
            step(actor.path_move(left), {});
            ASSERT_TRUE(actor.tick_master(0.0625f));
            EXPECT_EQ(actor.velocity(), Vec2F());  // A replacement probe doesn't schedule a move.
            // Opposite one-tile goals are within the moving route's two-tile
            // tracking tolerance. An unstarted route must still switch sides.
            step(actor.path_move(start + Vec2F(1, 0)), {});
            step(actor.control_path_move(start - Vec2F(1, 0)), {});
            step(actor.path_move(start - Vec2F(1, 0)), {});  // Matching probe keeps the control.
            ASSERT_TRUE(actor.tick_master(0.0625f));
            EXPECT_TRUE(actor.flying());
            EXPECT_LT(actor.x_velocity(), 0);
        });
    });

const GameTestRegistration ACTOR_NAVIGATION_TRACKING(
    "PathController", "MovingGoalRetainsSlicesButNotAnOldArrival", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            parameters.pathExploreRate = 1;
            auto created = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(created) << created.error().what();
            auto& actor = **created;
            actor.init(world);
            auto uninit = make_scope_exit([&] { actor.uninit(); });
            Vec2F start = origin + Vec2F(0, 8.25f);
            actor.set_position(start);
            Vec2F goal = start + Vec2F(4, 0);
            for (int tick = 0; tick < 5; ++tick) {
                auto status = actor.control_path_move(goal + Vec2F(tick * 0.25f, 0));
                ASSERT_TRUE(status) << status.error().what();
                EXPECT_FALSE(status->has_value());
                ASSERT_TRUE(actor.tick_master(0.0625f));
            }
            EXPECT_GT(actor.x_velocity(), 0);  // The target drifts faster than a full search.
            goal += Vec2F(1, 0);
            bool arrived = false;
            for (int tick = 0; tick < 60; ++tick) {
                auto status = actor.control_path_move(goal);
                ASSERT_TRUE(status) << status.error().what();
                if (*status) {
                    arrived = **status;
                    break;
                }
                ASSERT_TRUE(actor.tick_master(0.0625f));
            }
            ASSERT_TRUE(arrived);
            EXPECT_EQ(actor.position(), goal);
        });
    });

const GameTestRegistration ACTOR_NAVIGATION_LIFETIME(
    "PathController", "ActorControlsStopSearchButPreserveUncollectedResults",
    [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            parameters.pathExploreRate = 1.0f;
            auto created = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(created) << created.error().what();
            auto& actor = **created;
            actor.init(world);
            auto uninit = make_scope_exit([&] { actor.uninit(); });
            Vec2F start = origin + Vec2F(0, 8.25f);
            Vec2F blocked = origin + Vec2F(2, 3.25f);
            actor.set_position(start);
            platformer_a_star::Parameters limit;
            limit.maxNodesToSearch = 1;
            auto begin = [&] {
                auto pending = actor.control_path_move(blocked, false, limit);
                ASSERT_TRUE(pending) << pending.error().what();
                EXPECT_FALSE(pending->has_value());
                EXPECT_TRUE(actor.pathfinding());
            };
            constexpr float DT = 1.0f / 60.0f;
            begin();
            actor.clear_controls();
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_FALSE(actor.pathfinding());
            begin();
            actor.control_move(Direction::Left);
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_FALSE(actor.pathfinding());
            begin();
            ActorMovementModifiers suppressed;
            suppressed.movementSuppressed = true;
            actor.control_modifiers(suppressed);
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_FALSE(actor.pathfinding());

            begin();
            ASSERT_TRUE(actor.tick_master(DT));  // The search exhausts its one-node budget.
            actor.control_crouch();
            ASSERT_TRUE(actor.tick_master(DT));
            auto failed = actor.path_move(blocked);
            ASSERT_TRUE(failed) << failed.error().what();
            EXPECT_EQ(*failed, false);

            begin();
            ASSERT_TRUE(actor.tick_master(DT));
            actor.uninit();
            EXPECT_FALSE(actor.pathfinding());
            EXPECT_FALSE(actor.path_move(blocked));
            actor.init(world);
            begin();  // No receipt retained across the world boundary.
            actor.uninit();
            actor.init(world);
            actor.set_position(start);
            actor.set_velocity(Vec2F());
            // No outstanding control or one-node policy survives either. A normal
            // flight can now execute, with independent facing and travel directions.
            ASSERT_TRUE(actor.tick_master(DT));
            EXPECT_FALSE(actor.pathfinding());
            Vec2F goal = start + Vec2F(3, 0);
            bool flew = false;
            bool arrived = false;
            for (unsigned tick = 0; tick < 60; ++tick) {
                auto result = actor.control_path_move(goal);
                ASSERT_TRUE(result) << result.error().what();
                if (*result) {
                    arrived = **result;
                    break;
                }
                actor.control_face(Direction::Left);
                ASSERT_TRUE(actor.tick_master(0.0625f));
                if (actor.flying() && actor.x_velocity() > 0) {
                    flew = true;
                    EXPECT_EQ(actor.moving_direction(), Direction::Right);
                    EXPECT_EQ(actor.facing_direction(), Direction::Left);
                }
            }
            EXPECT_TRUE(flew);
            EXPECT_TRUE(arrived);
            EXPECT_EQ(actor.position(), goal);
            EXPECT_EQ(actor.velocity(), Vec2F());
        });
    });

const GameTestRegistration LUA_PATH_TIMING(
    "PathController", "LuaObservesImmediateBufferedAndTickResults", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            parameters.pathExploreRate = 1.0f;
            auto created = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(created) << created.error().what();
            auto& actor = **created;
            actor.init(world);
            auto uninit = make_scope_exit([&] { actor.uninit(); });
            Vec2F start = origin + Vec2F(0, 8.25f);
            Vec2F blocked = origin + Vec2F(2, 3.25f);
            actor.set_position(start);
            LuaActorScript script(fixture.root());
            ASSERT_TRUE(script.add_actor_movement_callbacks(actor));
            ASSERT_TRUE(script.init(world));
            auto stop = make_scope_exit([&] { EXPECT_TRUE(script.uninit()); });
            auto defined = script.eval<bool>(R"LUA(
      function update(target, limit)
        local reached = mcontroller.controlPathMove(target, false, {maxNodesToSearch = limit})
        if reached == nil then return -1 end
        return reached and 1 or 0
      end
      return true
    )LUA");
            ASSERT_TRUE(defined) << defined.error().what();
            auto step = [&](Vec2F target, int limit, int expected) {
                auto observed = script.update<int>(target, limit);
                ASSERT_TRUE(observed) << observed.error().what();
                EXPECT_EQ(*observed, std::optional<int>(expected));
                ASSERT_TRUE(actor.tick_master(1.0f / 60.0f));
            };
            step(start, 1, 1);     // Immediate success, not delayed to the next Lua update.
            step(blocked, 1, -1);  // Callback pending, perform_controls exhausts the search.
            step(blocked, 1, 0);   // The buffered false is collected once.
            step(blocked, 1, -1);
            step(blocked, 2,
                 -1);  // Changed options invalidate the buffered result for this same position.
            step(blocked, 2, 0);  // This time tickMaster exhausted it, after both script phases.
        });
    });

const GameTestRegistration
    PLATFORM_LUA_CONTRACT("PlatformerAStar", "LuaNamesAndRepeatableResults", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            parameters.gravityEnabled = false;
            auto luaRoot = LuaRoot::create(fixture.root());
            ASSERT_TRUE(luaRoot) << luaRoot.error().what();
            auto context = (*luaRoot)->lua_engine().create_context();
            ASSERT_TRUE(context) << context.error().what();
            auto callbacks =
                lua_bindings::make_world_callbacks(fixture.root().spatial_logger(), world);
            ASSERT_TRUE(callbacks) << callbacks.error().what();
            ASSERT_TRUE(context->set_callbacks("world", *callbacks));
            ASSERT_TRUE(context->set("movement", parameters));
            ASSERT_TRUE(context->set("start_position", origin + Vec2F(-16, 8.25f)));
            ASSERT_TRUE(context->set("target_position", origin + Vec2F(16, 8.25f)));
            auto decoded = context->eval<platformer_a_star::Parameters>(R"LUA(
        return {maxDistance=21, returnBest=true, mustEndOnGround=true,
          enableWalkSpeedJumps=true, enableVerticalJumpAirControl=true,
          swimCost=11, jumpCost=12, liquidJumpCost=13, dropCost=14,
          boundBox={-1,-2,1,2}, standingBoundBox={-0.5,-2,0.5,2},
          droppingBoundBox={-2,-2,2,2}, smallJumpMultiplier=0.5,
          jumpDropXMultiplier=0.25, maxFScore=123, maxNodesToSearch=456,
          maxLandingVelocity=-9}
      )LUA");
            ASSERT_TRUE(decoded) << decoded.error().what();
            EXPECT_EQ(decoded->maxDistance, 21);
            EXPECT_TRUE(decoded->returnBest);
            EXPECT_TRUE(decoded->mustEndOnGround);
            EXPECT_TRUE(decoded->enableWalkSpeedJumps);
            EXPECT_TRUE(decoded->enableVerticalJumpAirControl);
            EXPECT_EQ(decoded->swimCost, 11);
            EXPECT_EQ(decoded->jumpCost, 12);
            EXPECT_EQ(decoded->liquidJumpCost, 13);
            EXPECT_EQ(decoded->dropCost, 14);
            EXPECT_EQ(decoded->boundBox, RectF(-1, -2, 1, 2));
            EXPECT_EQ(decoded->standingBoundBox, RectF(-0.5f, -2, 0.5f, 2));
            EXPECT_EQ(decoded->droppingBoundBox, RectF(-2, -2, 2, 2));
            EXPECT_EQ(decoded->smallJumpMultiplier, 0.5f);
            EXPECT_EQ(decoded->jumpDropXMultiplier, 0.25f);
            EXPECT_EQ(decoded->maxFScore, 123);
            EXPECT_EQ(decoded->maxNodesToSearch, 456u);
            EXPECT_EQ(decoded->maxLandingVelocity, -9);
            auto defaults = context->eval<platformer_a_star::Parameters>("return nil");
            ASSERT_TRUE(defaults) << defaults.error().what();
            EXPECT_EQ(*defaults, platformer_a_star::Parameters());
            using platformer_a_star::Action;
            std::array const actionValues{Action::Walk, Action::Jump, Action::Arc, Action::Drop,
                                          Action::Swim, Action::Fly,  Action::Land};
            platformer_a_star::Path actions;
            for (auto action : actionValues)
                actions.push_back(
                    {2.5f, action, Vec2F(3, 7), {Vec2F(1, 2), {}}, {Vec2F(1, 2), Vec2F(0, 0)}});
            ASSERT_TRUE(context->set("actions", actions));
            auto invalidActions = actions;
            invalidActions.back().action = static_cast<Action>(-1);
            auto invalidName = platformer_a_star::action_name(invalidActions.back().action);
            auto invalidExport = context->set("actions", invalidActions);
            ASSERT_FALSE(invalidName);
            ASSERT_FALSE(invalidExport);
            auto const& diagnostic = invalidName.error().diagnostic_summary();
            ASSERT_TRUE(diagnostic);
            EXPECT_EQ(diagnostic->category, "MapException");
            EXPECT_EQ(diagnostic->reason, "Key '-1' not found in Map::get()");
            EXPECT_EQ(invalidExport.error().what(), invalidName.error().what());
            auto checked = context->eval<bool>(R"LUA(
        local names = {"Walk", "Jump", "Arc", "Drop", "Swim", "Fly", "Land"}
        assert(#actions == #names)
        for i, name in ipairs(names) do
          local edge = actions[i]
          assert(edge.action == name and edge.cost == 2.5 and edge.jump_velocity == nil)
          assert(edge.jumpVelocity[1] == 3 and edge.jumpVelocity[2] == 7)
          assert(edge.source.position[1] == 1 and edge.target.position[2] == 2)
          assert(edge.source.velocity == nil and edge.target.velocity[1] == 0 and edge.target.velocity[2] == 0)
          assert(edge.source.position ~= edge.target.position)
          assert(edge.source ~= edge.target and edge.jumpVelocity ~= edge.target.velocity)
        end
        local options = {maxDistance=40, maxNodesToSearch=2000}
        local synchronous = world.findPlatformerPath(start_position, target_position, movement, options)
        assert(synchronous and #synchronous > 0)
        local finder = world.platformerPathStart(start_position, target_position, movement, options)
        assert(finder:result() == nil)
        local finished
        for i = 1, 20000 do
          finished = finder:explore(2)
          if finished ~= nil then break end
        end
        assert(finished == true and finder:explore(1) == true)
        local first, second = finder:result(), finder:result()
        assert(first ~= second and #first >= 30 and #first == #second and #first == #synchronous)
        for i, edge in ipairs(first) do
          local other = second[i]
          assert(edge ~= other and edge.action == "Fly" and edge.cost == synchronous[i].cost)
          assert(other.action == edge.action and other.cost == edge.cost and edge.jumpVelocity ~= other.jumpVelocity)
          for _, endpoint in ipairs({"source", "target"}) do
            local node, other_node = edge[endpoint], other[endpoint]
            assert(node ~= other_node and node.position ~= other_node.position)
            assert(node.velocity == nil and other_node.velocity == nil)
            for axis = 1, 2 do
              assert(node.position[axis] == other_node.position[axis])
              assert(node.position[axis] == synchronous[i][endpoint].position[axis])
              assert(edge.jumpVelocity[axis] == 0 and other.jumpVelocity[axis] == 0)
            end
          end
        end
        first[1].action = "changed"
        first[1].jumpVelocity[2] = 100
        first[1].source.position[1] = 200
        first[1].target.velocity = {0, 0}
        first[2] = nil
        local third = finder:result()
        assert(third ~= second and #third == #second and third[2] ~= second[2])
        for _, path in ipairs({second, third}) do
          assert(path[1].action == "Fly" and path[1].jumpVelocity[2] == 0)
          assert(path[1].source.position[1] == start_position[1] and path[1].target.velocity == nil)
        end
        actions[1].target.velocity[1] = 100
        actions[1].source.position[2] = 200
        assert(actions[2].target.velocity[1] == 0 and actions[2].source.position[2] == 2)
        return true
      )LUA");
            ASSERT_TRUE(checked) << checked.error().what();
            EXPECT_TRUE(*checked);
        });
    });

const GameTestRegistration PLATFORM_SEMI_SUBMERGED_JUMP(
    "PlatformerAStar", "SemiSubmergedJumpKeepsLiquidAndSwimCost", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            Vec2F start = origin + Vec2F(-8, 2.25f);
            Vec2F target = start + Vec2F(0, 1);
            for (int x : {-1, 0})
                ASSERT_TRUE(world.set_liquid(Vec2I(start) + Vec2I(x, 0), LiquidId(1), 0.75f, 1.0f));
            parameters.gravityEnabled = true;
            parameters.minimumLiquidPercentage = 0.5f;
            parameters.airJumpProfile.jumpSpeed = 24.0f;
            parameters.walkSpeed.reset();
            parameters.runSpeed.reset();
            auto options = explicit_bounds();
            options.mustEndOnGround = false;
            options.jumpCost = 1.0f;
            options.liquidJumpCost = 7.0f;
            options.swimCost = 2.0f;
            auto path = search_path(world, start, target, parameters, options, {});
            ASSERT_TRUE(path) << path.error().what();
            ASSERT_EQ(path->size(), 2u);
            EXPECT_EQ((*path)[0].action, platformer_a_star::Action::Jump);
            EXPECT_EQ((*path)[0].source.position, start);
            EXPECT_EQ((*path)[0].target.position, start);
            ASSERT_TRUE((*path)[0].target.velocity);
            EXPECT_EQ((*path)[0].jumpVelocity, *(*path)[0].target.velocity);
            EXPECT_FLOAT_EQ((*path)[0].cost, 14.0f);
            EXPECT_EQ(path->back().action, platformer_a_star::Action::Arc);
            EXPECT_EQ(path->back().source, (*path)[0].target);
            // The goal accepts arc samples within one node of the requested point.
            EXPECT_EQ(path->back().target.position, start + Vec2F(0, 0.5f));
            EXPECT_FLOAT_EQ(path->back().cost, 0.5f);
            unsigned pending = 0;
            auto incremental =
                search_path(world, start, target, parameters, options, 1, std::ref(pending));
            ASSERT_TRUE(incremental) << incremental.error().what();
            expect_same_path(*incremental, *path);
            EXPECT_GT(pending, 0u);
            record_path("semi_submerged_jump", *incremental, pending);
        });
    });

const GameTestRegistration PLATFORM_COMPOUND_SLOPES(
    "PlatformerAStar", "CompoundPlatformSlopesPreserveWalkingTransitions", [](GameTest& fixture) {
        with_platform_world(fixture, [&](WorldServer& world, Vec2F origin,
                                         ActorMovementParameters parameters) {
            auto materials = fixture.root().content().get<MaterialDatabase>();
            ASSERT_TRUE(materials) << materials.error().what();
            auto dirt = (*materials)->material_id("dirt");
            ASSERT_TRUE(dirt) << dirt.error().what();
            // Two connected ramps with opposing directions share the high platform.
            for (auto offset :
                 {Vec2I(-11, 4), Vec2I(-10, 4), Vec2I(-9, 4), Vec2I(-9, 5), Vec2I(-8, 5),
                  Vec2I(-8, 6), Vec2I(-7, 6), Vec2I(-6, 5), Vec2I(-5, 4), Vec2I(-4, 4)}) {
                SCOPED_TRACE(std::format("{}, {}", offset[0], offset[1]));
                auto tile = world.modify_server_tile(Vec2I(origin) + offset, true);
                ASSERT_TRUE(tile) << tile.error().what();
                ASSERT_TRUE(*tile);
                (*tile)->get().background = STRUCTURE_MATERIAL_ID;
                auto placed =
                    world.force_modify_tile(Vec2I(origin) + offset,
                                            PlaceMaterial{TileLayer::Foreground, *dirt,
                                                          MaterialHue(0),
                                                          TileCollisionOverride::Platform},
                                            true);
                ASSERT_TRUE(placed) << placed.error().what();
                ASSERT_TRUE(*placed);
            }
            parameters.gravityEnabled = true;
            parameters.airJumpProfile.jumpSpeed.reset();
            parameters.runSpeed.reset();
            auto options = explicit_bounds();
            // Place the feet just right of the node so the platform already passed
            // cannot also support the forward probe while descending the right ramp.
            options.boundBox = RectF(0.1f, -0.25f, 0.4f, 0.25f);
            Vec2F start = origin + Vec2F(-9, 5.25f);
            Vec2F target = origin + Vec2F(-6, 6.25f);
            auto path = search_path(world, start, target, parameters, options, {});
            ASSERT_TRUE(path) << path.error().what();
            std::array const orderedSteps{Vec2F(1, 1), Vec2F(1, 1), Vec2F(1, -1)};
            ASSERT_EQ(path->size(), orderedSteps.size());
            platformer_a_star::Node previous{start, {}};
            for (std::size_t i = 0; i < orderedSteps.size(); ++i) {
                auto const& edge = (*path)[i];
                EXPECT_EQ(edge.action, platformer_a_star::Action::Walk);
                EXPECT_EQ(edge.source, previous);
                EXPECT_FALSE(edge.target.velocity);
                EXPECT_EQ(world.geometry().diff(edge.target.position, edge.source.position),
                          orderedSteps[i]);
                EXPECT_FLOAT_EQ(edge.cost, orderedSteps[i].magnitude());
                previous = edge.target;
            }
            EXPECT_EQ(previous.position, target);
            unsigned pending = 0;
            auto incremental =
                search_path(world, start, target, parameters, options, 1, std::ref(pending));
            ASSERT_TRUE(incremental) << incremental.error().what();
            expect_same_path(*incremental, *path);
            EXPECT_GT(pending, 0u);
            record_path("compound_slopes", *incremental, pending);
        });
    });

}  // namespace
