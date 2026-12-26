#include <benchmark/benchmark.h>

import std;
import star.performance_benchmarks;
import star.algorithm;
import star.damage_manager;
import star.entity;
import star.entity_map;
import star.file;
import star.game_types;
import star.line;
import star.world_server;
import star.movement_controller;
import star.collision_block;
import star.collision_generator;
import star.simulation_batches;
import star.root;
import star.physics_entity;
import star.poly;
import star.rect;
import star.vector;
import star.list;
import star.format;
import star.blocks_along_line;
import star.world_geometry;
import star.world_impl;
import star.world_tiles;

namespace Star {

// Measure the complete live-box pass, including staging and ordered collection.
// Candidate discovery and the independent EntityMap oracle are outside timing.
struct DamageLineBenchmarkAccess {
    class Target final : public Entity {
    public:
        Target(Root& root, Vec2F position) : Entity(root), position_(position) {}
        EntityType entity_type() const override {
            return EntityType::Stagehand;
        }
        Vec2F position() const override {
            return position_;
        }
        RectF meta_bound_box() const override {
            return {-0.25f, -0.25f, 0.25f, 0.25f};
        }
    private:
        Vec2F position_;
    };

    static void run(benchmark::State& state, PerformanceBenchmarkSession& session, bool scheduled) {
        auto storage = File::ephemeral_file(session.root.random());
        if (!storage)
            return session.fail(state, storage.error());
        auto world = WorldServer::create(session.root, Vec2U(2048, 2048), std::move(*storage));
        if (!world)
            return session.fail(state, world.error());
        auto close = make_scope_exit([&] {
            if (auto result = (*world)->close(); !result)
                session.fail(state, result.error());
        });
        auto count = static_cast<EntityId>(state.range(0));
        EntityMap entities({2048, 2048}, 1, count);
        auto cleanup = make_scope_exit([&] {
            for (auto id : entities.entity_ids())
                if (auto result = entities.remove_entity(id)->uninit(); !result)
                    session.fail(state, result.error());
        });
        // A diagonal with a mixture of misses, crossings and seam contacts.
        Line2F line({1900, 900}, {2048, 1048});
        for (EntityId id = 1; id <= count; ++id) {
            float x = 1908.0f + float(id * 17 % 133);
            Vec2F position =
                id % 128 ? Vec2F(x, x - 1000.0f + float(id % 7) - 3.0f) : Vec2F(0, 1048);
            auto target = std::make_shared<Target>(session.root, position);
            if (auto init = target->init(**world, id, EntityMode::Master); !init)
                return session.fail(state, init.error());
            if (auto added = entities.add_entity(target); !added)
                return session.fail(state, added.error());
        }
        auto lines = entities.split_query_line(line.min(), line.max());
        if (!lines)
            return session.fail(state, lines.error());
        DamageManager manager(**world, entities, SERVER_CONNECTION_ID);
        auto& buffer = manager.queryBuffer_;
        auto& candidates = buffer.lines.candidates;
        auto collected =
            entities.for_each_live_in(RectF::bound_box_of(line.min(), line.max()),
                                      [&](auto handle, auto const& entity)
                                          -> std::expected<void, StarException> {
                                          candidates.emplace_back(std::ref(*entity), handle);
                                          return {};
                                      });
        if (!collected)
            return session.fail(state, collected.error());
        std::vector<EntityId> expected;
        auto reference = entities.for_each_entity_line(line.min(), line.max(),
                                                       [&](auto const& entity)
                                                           -> std::expected<void, StarException> {
                                                           expected.push_back(entity->entity_id());
                                                           return {};
                                                       });
        if (!reference)
            return session.fail(state, reference.error());
        if (candidates.size() != static_cast<std::size_t>(count) || expected.empty() ||
            expected.size() == candidates.size())
            return session.fail(state, "Expected both line crossings and misses");

        auto batches = scheduled ? session.root.simulation_batches() : SimulationBatches{};
        auto grain = scheduled ? static_cast<std::size_t>(state.range(1)) : 1u;
        auto select = [&] { return manager.select_line_(*lines, buffer, batches, grain); };
        if (auto warm = select(); !warm)
            return session.fail(state, warm.error());
        for (auto _ : state) {
            if (auto selected = select(); !selected)
                return session.fail(state, selected.error());
            benchmark::DoNotOptimize(buffer.intersections);
        }
        if (!std::ranges::equal(buffer.intersections, expected, std::ranges::equal_to{},
                                [&](auto index) { return candidates[index].handle.id; }))
            return session.fail(state, "Damage line hit order differs from EntityMap");
        state.SetItemsProcessed(state.iterations() * count);
        state.counters["hits"] = double(expected.size());
        state.counters["slots"] = scheduled ? SimulationBatches::partition_count(count, grain) : 1;
    }
};

// This access seam only constructs operands and calls the production solver. It
// deliberately does not implement SAT, contact ordering, or movement correction.
struct MovementCollisionBenchmarkAccess {
    using Candidate = MovementController::CollisionPoly;
    using Result = MovementController::CollisionResult;

    struct Fixture {
        std::string name;
        List<Candidate> candidates;
        PolyF body;
        Vec2F movement;
        bool ignorePlatforms = false;
        bool slopeCorrection = true;
        float maximumCorrection = 8.0f;
        float maximumPlatformCorrection = 2.0f;
        float dt = 1.0f / 60.0f;
        bool serial = false;
    };

    static Candidate candidate(PolyF poly, CollisionKind kind = CollisionKind::Block,
                               std::optional<MovingCollisionId> id = {}) {
        auto bounds = poly.bounding_box();
        auto center = poly.center();
        return {std::move(poly), bounds, center, id, kind, 0.0f};
    }

    static std::expected<Result, StarException>
    move(Fixture const& fixture, List<Candidate>& candidates, SimulationBatches const& batches,
         MovementController::CollisionWorkspace& workspace) {
        return MovementController::collision_move_(candidates, fixture.body, fixture.movement,
                                                   fixture.ignorePlatforms, fixture.slopeCorrection,
                                                   fixture.maximumCorrection,
                                                   fixture.maximumPlatformCorrection,
                                                   fixture.body.center(), fixture.dt, batches,
                                                   workspace);
    }

    static std::string signature(Result const& result) {
        // Record exact consumer-visible float payloads rather than rounded decimal
        // output. These labels are the cross-process, before/after regression oracle.
        auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
        return std::format("m={:08x},{:08x};c={:08x},{:08x};s={:08x},{:08x};stuck={};ground={};"
                           "kind={};platform={}:{}",
                           bits(result.movement[0]), bits(result.movement[1]),
                           bits(result.correction[0]), bits(result.correction[1]),
                           bits(result.groundSlope[0]), bits(result.groundSlope[1]), result.isStuck,
                           result.onGround, static_cast<unsigned>(result.collisionKind),
                           result.surfaceMovingCollisionId
                               ? result.surfaceMovingCollisionId->physicsEntityId
                               : 0,
                           result.surfaceMovingCollisionId
                               ? result.surfaceMovingCollisionId->collisionIndex
                               : 0);
    }
    static std::uint64_t permutation(List<Candidate> const& candidates) {
        std::uint64_t hash = 14695981039346656037ull;
        auto append = [&hash](std::uint64_t value) {
            for (unsigned i = 0; i < 8; ++i) {
                hash = (hash ^ (value & 0xff)) * 1099511628211ull;
                value >>= 8;
            }
        };
        for (auto const& candidate : candidates) {
            append(static_cast<unsigned>(candidate.collisionKind));
            append(candidate.movingCollisionId ? candidate.movingCollisionId->physicsEntityId : 0);
            append(candidate.movingCollisionId ? candidate.movingCollisionId->collisionIndex : 0);
            for (auto const& vertex : candidate.poly) {
                append(std::bit_cast<std::uint32_t>(vertex[0]));
                append(std::bit_cast<std::uint32_t>(vertex[1]));
            }
        }
        return hash;
    }

    static bool same(Result const& a, Result const& b) {
        auto sameVector = [](Vec2F const& x, Vec2F const& y) {
            return std::bit_cast<std::uint32_t>(x[0]) == std::bit_cast<std::uint32_t>(y[0]) &&
                   std::bit_cast<std::uint32_t>(x[1]) == std::bit_cast<std::uint32_t>(y[1]);
        };
        bool sameId =
            a.surfaceMovingCollisionId.has_value() == b.surfaceMovingCollisionId.has_value();
        if (sameId && a.surfaceMovingCollisionId)
            sameId = a.surfaceMovingCollisionId->physicsEntityId ==
                         b.surfaceMovingCollisionId->physicsEntityId &&
                     a.surfaceMovingCollisionId->collisionIndex ==
                         b.surfaceMovingCollisionId->collisionIndex;
        return sameVector(a.movement, b.movement) && sameVector(a.correction, b.correction) &&
               sameVector(a.groundSlope, b.groundSlope) && sameId && a.isStuck == b.isStuck &&
               a.onGround == b.onGround && a.collisionKind == b.collisionKind;
    }

    static std::vector<Fixture> fixtures() {
        std::vector<Fixture> fixtures;
        Fixture slope;
        slope.name = "Slope";
        slope.body = PolyF(RectF(-0.25f, 0.5f, 0.25f, 1.25f));
        slope.movement = Vec2F(0.5f, -0.25f);
        slope.candidates.push_back(candidate(PolyF{{-2, -1}, {2, -1}, {2, 1}}));
        fixtures.push_back(std::move(slope));

        Fixture corner;
        corner.name = "Corner";
        corner.body = PolyF(RectF(-0.25f, 0.25f, 0.25f, 0.75f));
        corner.movement = Vec2F(0.5f, -0.5f);
        corner.candidates.push_back(candidate(PolyF(RectF(-4, -1, 4, 0))));
        corner.candidates.push_back(candidate(PolyF(RectF(0.5f, 0, 1.5f, 4))));
        fixtures.push_back(std::move(corner));

        // Concentric moving rectangles have genuinely identical sort positions.
        // More than sixteen candidates forces the legacy unstable-sort tie behavior
        // beyond the small-range case; distinct geometry and IDs make order visible.
        for (unsigned count : {17u, 32u, 65u}) {
            Fixture ties;
            ties.name = std::format("EqualDistance{}", count);
            ties.body = PolyF(RectF(-0.125f, 0.25f, 0.125f, 0.5f));
            ties.movement = Vec2F(0.125f, -0.125f);
            for (unsigned i = 0; i < count; ++i) {
                float halfWidth = 1.0f + 0.125f * (i % 3);
                float halfHeight = 1.0f + 0.125f * (i % 5);
                ties.candidates.push_back(
                    candidate(PolyF(RectF(-halfWidth, -halfHeight, halfWidth, halfHeight)),
                              CollisionKind::Platform, MovingCollisionId(400 + i, i)));
            }
            fixtures.push_back(std::move(ties));

            Fixture multiPassTies;
            multiPassTies.name = std::format("EqualDistanceMultiPass{}", count);
            multiPassTies.body = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
            multiPassTies.slopeCorrection = false;
            for (unsigned i = 0; i < count; ++i) {
                float center = i % 2 ? 1.0f : -1.0f;
                // Binary fractions keep both centers and their squared distances exact.
                float halfWidth = 0.875f + 0.03125f * (i % 3);
                multiPassTies.candidates.push_back(
                    candidate(PolyF(RectF(center - halfWidth, -2, center + halfWidth, 2)),
                              CollisionKind::Block, MovingCollisionId(800 + i, i)));
            }
            fixtures.push_back(std::move(multiPassTies));
        }

        Fixture corridor;
        corridor.name = "CorridorMultiPassFallback";
        corridor.body = PolyF(RectF(-3.25f, -0.25f, -2.75f, 0.25f));
        corridor.movement = Vec2F(3, 0);
        corridor.slopeCorrection = false;
        corridor.candidates.push_back(candidate(PolyF(RectF(-2, -2, -0.1f, 2))));
        corridor.candidates.push_back(candidate(PolyF(RectF(0.1f, -2, 2, 2))));
        fixtures.push_back(std::move(corridor));

        Fixture correctionLimit;
        correctionLimit.name = "CorrectionLimitStuckFallback";
        correctionLimit.body = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        correctionLimit.movement = Vec2F(1, 0);
        correctionLimit.slopeCorrection = false;
        // The normal correction is 0.75, and restoring the original body requires
        // correction 1. Both must exceed the limit, including the fallback attempt.
        correctionLimit.maximumCorrection = 0.5f;
        correctionLimit.candidates.push_back(candidate(PolyF(RectF(0.5f, -10, 10, 10))));
        fixtures.push_back(std::move(correctionLimit));

        Fixture highVelocity;
        highVelocity.name = "HighVelocityDense";
        highVelocity.body = PolyF(RectF(-0.25f, 2, 0.25f, 2.5f));
        highVelocity.movement = Vec2F(4, -4);
        for (int x = -8; x <= 8; ++x) {
            for (int y = -4; y <= 0; ++y)
                highVelocity.candidates.push_back(candidate(PolyF(RectF(x, y, x + 1, y + 1))));
        }
        fixtures.push_back(std::move(highVelocity));

        Fixture unique;
        unique.name = "UniqueDistanceDenseFallback";
        unique.body = PolyF(RectF(-3.25f, -0.25f, -2.75f, 0.25f));
        unique.movement = Vec2F(3, 0);
        unique.slopeCorrection = false;
        unique.candidates.push_back(candidate(PolyF(RectF(-2, -2, -0.1f, 2))));
        unique.candidates.push_back(candidate(PolyF(RectF(0.1f, -2, 2, 2))));
        for (int i = 0; i < 127; ++i) {
            float x = 16.0f + i * 1.25f;
            unique.candidates.push_back(candidate(PolyF(RectF(x, 4, x + 1, 5))));
        }
        fixtures.push_back(std::move(unique));

        Fixture platform;
        platform.name = "MovingPlatformIdentity";
        platform.body = PolyF(RectF(-0.25f, 0.25f, 0.25f, 0.75f));
        // Keep the corrected movement shallower than the 60-degree slope-cheat
        // limit, so the upward contact (and its moving identity) is accepted.
        platform.movement = Vec2F(0.5f, -0.5f);
        platform.candidates.push_back(candidate(PolyF(RectF(-2, -0.25f, 2, 0)),
                                                CollisionKind::Platform, MovingCollisionId(42, 3)));
        fixtures.push_back(platform);
        platform.name = "IgnoredPlatform";
        platform.ignorePlatforms = true;
        fixtures.push_back(std::move(platform));

        // Both decks penetrate. The larger case puts them in separate
        // partitions; landing on the higher one invalidates the second hit.
        for (unsigned count : {512u, 2048u}) {
            Fixture dense;
            dense.name = count == 512 ? "DenseContactsAdaptive" : "DenseContactsAdaptiveLarge";
            dense.body = PolyF(RectF(-0.25f, 0.25f, 0.25f, 0.75f));
            dense.movement = Vec2F(0.5f, -0.5f);
            for (unsigned i = 0; i < count; ++i) {
                float right = i < count * 300 / 512 ? 2.0f : 7.0f;
                dense.candidates.push_back(
                    candidate(PolyF{{0.5f, 2}, {right, -0.125f}, {right, 2}}));
            }
            dense.candidates.push_back(candidate(PolyF(RectF(-1, -0.25f, 7, 0)),
                                                 CollisionKind::Platform,
                                                 MovingCollisionId(42, 3)));
            dense.candidates.push_back(candidate(PolyF(RectF(-1, -0.25f, 13, -0.0625f)),
                                                 CollisionKind::Platform,
                                                 MovingCollisionId(43, 3)));
            fixtures.push_back(dense);
            dense.name = count == 512 ? "DenseContactsSerial" : "DenseContactsSerialLarge";
            dense.serial = true;
            fixtures.push_back(std::move(dense));
        }

        Fixture stuck;
        stuck.name = "ZeroMovementStuck";
        stuck.body = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        stuck.slopeCorrection = false;
        stuck.candidates.push_back(candidate(PolyF(RectF(-2, -2, -0.1f, 2))));
        stuck.candidates.push_back(candidate(PolyF(RectF(0.1f, -2, 2, 2))));
        fixtures.push_back(std::move(stuck));

        Fixture overflow;
        overflow.name = "OverflowDistance";
        overflow.body = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        overflow.movement = Vec2F(1, 0);
        for (unsigned i = 1; i <= 32; ++i) {
            float x = 1.0e30f * i;
            overflow.candidates.push_back(candidate(PolyF(RectF(x, 4, x + 1.0e25f, 5))));
        }
        fixtures.push_back(std::move(overflow));

        Fixture empty;
        empty.name = "EmptyCandidates";
        empty.body = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        empty.movement = Vec2F(1, -1);
        fixtures.push_back(empty);
        empty.name = "NullBody";
        empty.body = {};
        fixtures.push_back(std::move(empty));
        return fixtures;
    }

    static void run(benchmark::State& state, PerformanceBenchmarkSession& session,
                    Fixture const& fixture) {
        constexpr std::size_t BATCH_SIZE = 64;
        std::array<List<Candidate>, BATCH_SIZE> candidates;
        std::array<Result, BATCH_SIZE> results;
        for (auto& working : candidates)
            working = fixture.candidates;
        auto referenceCandidates = fixture.candidates;
        MovementController::CollisionWorkspace workspace;
        auto scalar = move(fixture, referenceCandidates, {}, workspace);
        if (!scalar)
            return session.fail(state, scalar.error());
        auto const& reference = *scalar;
        auto batches =
            fixture.serial ? SimulationBatches{} : session.root.simulation_batches().shared_world();
        auto expected = signature(reference);
        auto expectedPermutation = permutation(referenceCandidates);
        state.SetLabel(std::format("{};permutation={:016x}", expected, expectedPermutation));

        // Simple boundary invariants supplement the recorded complex-fixture oracle.
        if ((fixture.name == "MovingPlatformIdentity" ||
             fixture.name.starts_with("DenseContacts")) &&
            (!reference.surfaceMovingCollisionId ||
             reference.surfaceMovingCollisionId->physicsEntityId != 42 ||
             reference.surfaceMovingCollisionId->collisionIndex != 3 || !reference.onGround ||
             reference.isStuck)) {
            session.fail(state,
                         std::format("Moving platform contact identity/ground invariant failed: {}",
                                     expected));
            return;
        }
        if ((fixture.name == "IgnoredPlatform" || fixture.name == "EmptyCandidates" ||
             fixture.name == "NullBody") &&
            (reference.movement != fixture.movement || reference.correction != Vec2F() ||
             reference.isStuck)) {
            session.fail(state, "Unobstructed movement invariant failed");
            return;
        }
        if ((fixture.name == "CorridorMultiPassFallback" ||
             fixture.name == "UniqueDistanceDenseFallback") &&
            (reference.movement != Vec2F() || reference.isStuck)) {
            session.fail(state,
                         std::format("Fallback must recover the original unobstructed body: {}",
                                     expected));
            return;
        }
        if (fixture.name == "CorrectionLimitStuckFallback" &&
            (!reference.isStuck || reference.movement != Vec2F() ||
             reference.correction != -fixture.movement)) {
            session.fail(state, std::format("Correction limit must reject normal and fallback "
                                            "displacement: {}",
                                            expected));
            return;
        }
        if (fixture.name == "ZeroMovementStuck" && !reference.isStuck) {
            session.fail(state, "Unsolvable zero-movement corridor must remain stuck");
            return;
        }

        for (auto _ : state) {
            (void)_;
            state.PauseTiming();
            for (auto& working : candidates)
                working = fixture.candidates;
            state.ResumeTiming();
            for (std::size_t i = 0; i < BATCH_SIZE; ++i) {
                auto moved = move(fixture, candidates[i], batches, workspace);
                if (!moved)
                    return session.fail(state, moved.error());
                results[i] = *moved;
                benchmark::DoNotOptimize(results[i]);
            }
            state.PauseTiming();
            bool valid = true;
            for (auto const& result : results) {
                if (!same(result, reference)) {
                    session.fail(state, "Collision consumer result changed after resetting "
                                        "identical operands");
                    valid = false;
                    break;
                }
            }
            state.ResumeTiming();
            if (!valid)
                break;
        }
        auto moves = state.iterations() * static_cast<std::int64_t>(BATCH_SIZE);
        state.SetItemsProcessed(moves);
        state.counters["candidates/move"] = static_cast<double>(fixture.candidates.size());
    }
};

std::expected<void, StarException>
register_collision_performance_benchmarks(PerformanceBenchmarkSession& session) {
    for (bool scheduled : {false, true}) {
        auto bench =
            benchmark::RegisterBenchmark(scheduled ? "DamageLine/Scheduled" : "DamageLine/Serial",
                                         [&session, scheduled](benchmark::State& state) {
                                             DamageLineBenchmarkAccess::run(state, session,
                                                                            scheduled);
                                         });
        for (int count : {512, 1024, 2048, 4096, 8192, 16384}) {
            if (!scheduled) {
                bench->Arg(count);
                continue;
            }
            for (int grain : {512, 1024, 2048})
                if (SimulationBatches::partition_count(count, grain) > 1)
                    bench->Args({count, grain});
        }
        bench->UseRealTime();
    }
    for (bool parallel : {false, true}) {
        benchmark::RegisterBenchmark(parallel ? "CollisionBatch/Adaptive" : "CollisionBatch/Serial",
                                     [&session, parallel](benchmark::State& state) {
                                         CollisionGenerator generator;
                                         generator.init(
                                             [](int x, int y)
                                                 -> std::expected<CollisionKind, StarException> {
                                                 auto value = (x * 13 + y * 7) & 15;
                                                 return value < 6   ? CollisionKind::Block
                                                        : value < 8 ? CollisionKind::Platform
                                                                    : CollisionKind::None;
                                             },
                                             parallel ? session.root.simulation_batches()
                                                      : SimulationBatches{});
                                         int side = static_cast<int>(state.range(0));
                                         RectI region(0, 0, side, side);
                                         for (auto _ : state) {
                                             auto blocks = generator.get_blocks(region);
                                             if (!blocks) {
                                                 session.fail(state, blocks.error());
                                                 break;
                                             }
                                             benchmark::DoNotOptimize(*blocks);
                                         }
                                     })
            ->Arg(16)
            ->Arg(32)
            ->Arg(64)
            ->UseRealTime();
    }
    for (bool stop : {false, true}) {
        benchmark::RegisterBenchmark(stop ? "GridRay/FirstCellStop" : "GridRay/EmptyVisitorLong",
                                     [stop, &session](benchmark::State& state) {
                                         Vec2F origin{0.25f, 0.75f};
                                         Vec2F delta{511, 173};
                                         for (auto _ : state) {
                                             benchmark::DoNotOptimize(delta);
                                             auto result =
                                                 for_each_block_along_line(origin, delta,
                                                                           [stop](int, int)
                                                                               -> std::expected<
                                                                                   bool,
                                                                                   StarException> {
                                                                               return !stop;
                                                                           });
                                             if (!result || *result == stop) {
                                                 session
                                                     .fail(state,
                                                           "Unexpected grid traversal completion");
                                                 break;
                                             }
                                         }
                                     });
    }
    auto sight = [&session]<bool Reuse>(benchmark::State& state) {
        WorldGeometry geometry(512, 32);
        ClientTile empty;
        empty.collision = CollisionKind::None;
        ClientTileSectorArray tiles(geometry.size(), empty);
        int last = 3 + int(state.range(0)) - 1;
        for (int x = 3; x <= last; ++x) {
            auto sector = tiles.sector_for({x, 4});
            if (!tiles.is_sector_loaded(sector))
                tiles.load_default_sector(sector);
        }
        tiles.modify_tile({last, 4})->get().collision = CollisionKind::Block;
        struct Direct {
            ClientTileSectorArray const& source;
            ClientTile const& tile(Vec2I const& pos) const {
                return source.tile(pos);
            }
        };
        auto measure = [&](auto const& source) {
            CollisionSet const kinds{CollisionKind::Block};
            Vec2F begin(3.25f, 4.5f), end(last + .75f, 4.5f);
            for (auto _ : state) {
                benchmark::DoNotOptimize(end);
                auto hit = world_impl::line_tile_collision(geometry, source, begin, end, kinds);
                if (!hit || !*hit)
                    return session.fail(state, "Sight ray missed the final blocker");
            }
        };
        if constexpr (Reuse)
            measure(tiles);
        else
            measure(Direct{tiles});
    };
    benchmark::RegisterBenchmark("GridRay/Sight/Direct",
                                 [sight](benchmark::State& state) {
                                     sight.template operator()<false>(state);
                                 })
        ->Arg(1)
        ->Arg(8)
        ->Arg(32)
        ->Arg(221);
    benchmark::RegisterBenchmark("GridRay/Sight/Sector",
                                 [sight](benchmark::State& state) {
                                     sight.template operator()<true>(state);
                                 })
        ->Arg(1)
        ->Arg(8)
        ->Arg(32)
        ->Arg(221);
    for (bool filter : {false, true}) {
        benchmark::
            RegisterBenchmark(filter ? "GridRay/MultiGlance" : "GridRay/LoadedTileQuery",
                              [filter, &session](benchmark::State& state) {
                                  WorldGeometry geometry(512, 32);
                                  ClientTile tile;
                                  tile.collision = CollisionKind::Block;
                                  auto tiles =
                                      std::make_shared<ClientTileSectorArray>(geometry.size(),
                                                                              tile);
                                  Vec2F begin{3.25f, 4}, end{223.75f, 4};
                                  for (int x = 3; x <= 223; ++x) {
                                      auto sector = tiles->sector_for({x, 4});
                                      if (!tiles->is_sector_loaded(sector))
                                          tiles->load_default_sector(sector);
                                      if (!filter && x != 223)
                                          tiles->modify_tile({x, 4})->get().collision =
                                              CollisionKind::None;
                                  }
                                  CollisionSet kinds{CollisionKind::Block};
                                  for (auto _ : state) {
                                      benchmark::DoNotOptimize(end);
                                      if (filter) {
                                          auto result =
                                              world_impl::colliding_tiles_along_line(geometry,
                                                                                     *tiles, begin,
                                                                                     end, kinds,
                                                                                     221, false);
                                          if (!result || result->size() > 2) {
                                              session
                                                  .fail(state,
                                                        "Expected glancing tiles to be filtered");
                                              break;
                                          }
                                          benchmark::DoNotOptimize(*result);
                                      } else {
                                          auto result =
                                              world_impl::line_tile_collision(geometry, *tiles,
                                                                              begin, end, kinds);
                                          if (!result || !*result) {
                                              session.fail(state, "Expected last loaded tile to "
                                                                  "block the ray");
                                              break;
                                          }
                                      }
                                  }
                              });
    }
    for (auto& fixture : MovementCollisionBenchmarkAccess::fixtures()) {
        auto name = std::format("Collision/{}", fixture.name);
        auto bench =
            benchmark::RegisterBenchmark(name.c_str(), [&session, fixture = std::move(fixture)](
                                                           benchmark::State& state) {
                MovementCollisionBenchmarkAccess::run(state, session, fixture);
            });
        if (name.starts_with("Collision/DenseContacts"))
            bench->UseRealTime();
    }
    return {};
}

}  // namespace Star
