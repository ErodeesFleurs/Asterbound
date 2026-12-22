import std;
import star.algorithm;
import star.byte_array;
import star.cellular_liquid;
import star.collision_block;
import star.data_stream;
import star.data_stream_devices;
import star.dungeon_generator;
import star.format;
import star.game_types;
import star.hash;
import star.liquid_types;
import star.list;
import star.map;
import star.material_types;
import star.rect;
import star.set;
import star.test_check;
import star.test_liquid_basin;
import star.tile_sector_array;
import star.vector;
import star.world_impl;
import star.world_tiles;

#include "gtest/gtest.h"

using namespace Star;

TEST(NetTileWire, FixedBytesClearOmittedFieldsOnReuseAndRejectEveryTruncatedPrefix) {
    using namespace std::string_view_literals;
    constexpr auto FULL = "\x12\x34\x11\x22\x45\x67\x33"
                          "\x23\x45\x44\x55\x67\x89\x66"
                          "\x04\x17\x28\x39\xab\xa4\x34"sv;
    constexpr auto NO_BACKGROUND = "\0\0\x23\x45\x44\x55\0\0\x04\x17\x28\0\xa4\x34"sv;
    constexpr auto NO_FOREGROUND = "\x12\x34\x11\x22\0\0\0\0\x04\x17\x28\0\xa4\x34"sv;

    NetTile full;
    full.background = 0x1234;
    full.backgroundHueShift = 0x11;
    full.backgroundColorVariant = 0x22;
    full.backgroundMod = 0x4567;
    full.backgroundModHueShift = 0x33;
    full.foreground = 0x2345;
    full.foregroundHueShift = 0x44;
    full.foregroundColorVariant = 0x55;
    full.foregroundMod = 0x6789;
    full.foregroundModHueShift = 0x66;
    full.collision = CollisionKind::Slippery;
    full.blockBiomeIndex = 0x17;
    full.environmentBiomeIndex = 0x28;
    full.liquid = {0x39, 0xab};
    full.dungeonId = 0x1234;

    auto noBackground = full;
    noBackground.background = EMPTY_MATERIAL_ID;
    noBackground.foregroundMod = NO_MOD_ID;
    noBackground.liquid.liquid = EMPTY_LIQUID_ID;
    auto noForeground = full;
    noForeground.foreground = EMPTY_MATERIAL_ID;
    noForeground.backgroundMod = NO_MOD_ID;
    noForeground.liquid.liquid = EMPTY_LIQUID_ID;

    NetTile reused;
    auto check = [&](NetTile const& source, std::string_view bytes) {
        DataStreamBuffer encoded;
        ASSERT_TRUE(encoded.write(source));
        EXPECT_TRUE(std::ranges::equal(encoded.span(), bytes));

        DataStreamExternalBuffer stream{std::span<char const>(bytes)};
        ASSERT_TRUE(stream.read(reused));
        EXPECT_EQ(stream.remaining(), 0u);
        auto checkLayer = [](auto decoded, auto expected) {
            auto& [material, hue, color, mod, modHue] = expected;
            if (material == EMPTY_MATERIAL_ID) {
                hue = {};
                color = DEFAULT_MATERIAL_COLOR_VARIANT;
                mod = NO_MOD_ID;
            }
            if (mod == NO_MOD_ID)
                modHue = {};
            EXPECT_EQ(decoded, expected);
        };
        checkLayer(std::tie(reused.background, reused.backgroundHueShift,
                            reused.backgroundColorVariant, reused.backgroundMod,
                            reused.backgroundModHueShift),
                   std::tuple(source.background, source.backgroundHueShift,
                              source.backgroundColorVariant, source.backgroundMod,
                              source.backgroundModHueShift));
        checkLayer(std::tie(reused.foreground, reused.foregroundHueShift,
                            reused.foregroundColorVariant, reused.foregroundMod,
                            reused.foregroundModHueShift),
                   std::tuple(source.foreground, source.foregroundHueShift,
                              source.foregroundColorVariant, source.foregroundMod,
                              source.foregroundModHueShift));
        EXPECT_EQ(reused.collision, source.collision);
        EXPECT_EQ(reused.blockBiomeIndex, source.blockBiomeIndex);
        EXPECT_EQ(reused.environmentBiomeIndex, source.environmentBiomeIndex);
        EXPECT_EQ(reused.liquid.liquid, source.liquid.liquid);
        EXPECT_EQ(reused.liquid.level,
                  source.liquid.liquid == EMPTY_LIQUID_ID ? 0 : source.liquid.level);
        EXPECT_EQ(reused.dungeonId, source.dungeonId);
    };
    ASSERT_NO_FATAL_FAILURE(check(full, FULL));
    ASSERT_NO_FATAL_FAILURE(check(noBackground, NO_BACKGROUND));
    ASSERT_NO_FATAL_FAILURE(check(full, FULL));
    ASSERT_NO_FATAL_FAILURE(check(noForeground, NO_FOREGROUND));

    for (auto bytes : {FULL, NO_BACKGROUND, NO_FOREGROUND}) {
        std::span<char const> wire{bytes};
        for (std::size_t length = 0; length < wire.size(); ++length) {
            SCOPED_TRACE(length);
            DataStreamExternalBuffer truncated(wire.first(length));
            NetTile destination;
            EXPECT_FALSE(truncated.read(destination));
        }
    }
}

TEST(DungeonLiquidTest, PressureTracksHighestConnectedCellOfSameLiquid) {
    Map<Vec2I, LiquidStore> liquids;
    auto add = [&](int x, int y, LiquidId id) { liquids[{x, y}] = LiquidStore::filled(id, 0.5f); };
    add(0, -2, 1);
    add(1, -2, 1);
    add(1, -1, 1);
    liquids[{1, 0}] = LiquidStore::endless(1, 9.0f);
    add(0, -1, 2);  // Touches water; its pressure must be independent.
    add(2, 1, 1);   // Diagonal contact is not connected.
    ASSERT_TRUE(dungeon::pressurize_liquids(liquids));
    auto cell = [&](int x, int y) -> LiquidStore const& { return liquids[{x, y}]; };
    EXPECT_EQ(cell(0, -2).pressure, 3.0f);
    EXPECT_EQ(cell(1, -2).pressure, 3.0f);
    EXPECT_EQ(cell(1, -1).pressure, 2.0f);
    EXPECT_EQ(cell(1, 0).pressure, 1.0f);
    EXPECT_TRUE(cell(1, 0).source);
    EXPECT_EQ(cell(0, -1).pressure, 1.0f);
    EXPECT_EQ(cell(2, 1).pressure, 1.0f);
    EXPECT_EQ(cell(0, -2).level, 0.5f);
}

TEST(DungeonLiquidLimitsTest, CoordinateLimitsDoNotWrapOrLoseUnitPressure) {
    constexpr int LOW = std::numeric_limits<int>::min();
    constexpr int HIGH = std::numeric_limits<int>::max();
    std::array const cells{std::pair{Vec2I{LOW, 0}, 1.0f},
                           std::pair{Vec2I{HIGH, 0}, 2.0f},
                           std::pair{Vec2I{HIGH, 1}, 1.0f},
                           std::pair{Vec2I{3, LOW}, 2.0f},
                           std::pair{Vec2I{3, LOW + 1}, 1.0f},
                           std::pair{Vec2I{3, HIGH - 1}, 2.0f},
                           std::pair{Vec2I{3, HIGH}, 1.0f}};
    Map<Vec2I, LiquidStore> liquids;
    for (auto const& [position, pressure] : cells)
        liquids[position] = LiquidStore::filled(1, 0.5f);
    auto result = dungeon::pressurize_liquids(liquids);
    if (!test_check(result.has_value(), "pressurize liquid cells at coordinate limits"))
        return;
    for (auto const& [position, pressure] : cells) {
        auto liquid = liquids.find_ref(position);
        test_check(liquid && liquid->get().pressure == pressure,
                      "pressure follows actual neighbors, not wrapped coordinates");
    }
}

TEST(WorldStoragePersistence, TileCopiesPreserveStateAndDiscardSourceCollisionCache) {
    Vec2I const sourceCachePosition{1, 2};
    auto checkCopy = [&]<typename Tile>(Tile& source, auto checkDerived) {
        source.foregroundColorVariant = 3;
        source.biomeTransition = true;
        source.collision = CollisionKind::Block;
        ASSERT_TRUE(
            source.collisionCache.push_back(CollisionBlock::null_block(sourceCachePosition)));
        source.collisionCacheDirty = false;

        auto checkState = [&](Tile const& copy) {
            EXPECT_EQ(copy.foregroundColorVariant, 3);
            EXPECT_TRUE(copy.biomeTransition);
            EXPECT_EQ(copy.collision, CollisionKind::Block);
            EXPECT_TRUE(copy.collisionCacheDirty);
            checkDerived(copy);
        };
        Tile copy(source);
        checkState(copy);
        EXPECT_TRUE(copy.collisionCache.empty());

        Tile assigned;
        ASSERT_TRUE(assigned.collisionCache.push_back(CollisionBlock::null_block({5, 6})));
        assigned.collisionCacheDirty = false;
        assigned = source;
        checkState(assigned);
        for (auto const& block : assigned.collisionCache)
            EXPECT_NE(block.space, sourceCachePosition);

        source.biomeTransition = false;
        assigned = source;
        EXPECT_FALSE(assigned.biomeTransition);
    };

    ServerTile server;
    server.liquid = LiquidStore::endless(7, 3.0f);
    server.rootSource = Vec2I{-2, 10};
    server.objectCollision = CollisionKind::Slippery;
    checkCopy(server, [&](ServerTile const& copy) {
        EXPECT_EQ(copy.liquid.liquid, 7);
        EXPECT_EQ(copy.liquid.level, 1.0f);
        EXPECT_EQ(copy.liquid.pressure, 3.0f);
        EXPECT_TRUE(copy.liquid.source);
        EXPECT_EQ(copy.rootSource, server.rootSource);
        EXPECT_EQ(copy.get_collision(), CollisionKind::Slippery);
    });

    ClientTile client;
    client.backgroundLightTransparent = false;
    client.foregroundLightTransparent = false;
    client.liquid = {8, 0.625f};
    client.gravity = 4.5f;
    checkCopy(client, [](ClientTile const& copy) {
        EXPECT_FALSE(copy.backgroundLightTransparent);
        EXPECT_FALSE(copy.foregroundLightTransparent);
        EXPECT_EQ(copy.liquid.liquid, 8);
        EXPECT_EQ(copy.liquid.level, 0.625f);
        EXPECT_EQ(copy.gravity, 4.5f);
    });
}

TEST(LiquidStoreTest, DefaultsAndFactoriesPreserveEmptyAndSourceState) {
    LiquidLevel level;
    test_check(level.liquid == EMPTY_LIQUID_ID && level.level == 0.0f,
                  "default liquid level is empty");
    LiquidNetUpdate net;
    level = net.liquid_level();
    test_check(net.liquid == EMPTY_LIQUID_ID && net.level == 0 &&
                      level.liquid == EMPTY_LIQUID_ID && level.level == 0.0f,
                  "default network update decodes as empty");

    for (auto const& store : {LiquidStore{}, LiquidStore::filled(EMPTY_LIQUID_ID, 0.5f, 4.0f),
                              LiquidStore::endless(EMPTY_LIQUID_ID, 4.0f)}) {
        test_check(store.liquid == EMPTY_LIQUID_ID && store.level == 0.0f &&
                          store.pressure == 0.0f && !store.source,
                      "default and empty factories produce an ordinary empty store");
    }
    auto store = LiquidStore::filled(7, 0.5f);
    test_check(store.liquid == 7 && store.level == 0.5f && store.pressure == 0.5f &&
                      !store.source,
                  "filled cells default pressure to level");
    store = LiquidStore::endless(7, 4.0f);
    test_check(store.liquid == 7 && store.level == 1.0f && store.pressure == 4.0f &&
                      store.source,
                  "endless cells start full at the requested pressure");
}

TEST(LiquidStoreTest, DrainsDoNotCreateLiquidOrAffectSources) {
    constexpr auto NAN = std::numeric_limits<float>::quiet_NaN();
    constexpr auto INFINITY = std::numeric_limits<float>::infinity();
    auto store = LiquidStore::filled(7, 0.75f, 3.0f);
    LiquidLevel level = store;
    for (auto amount : {0.0f, -0.25f, NAN, INFINITY}) {
        level.drain(amount);
        store.drain(amount);
        test_check(level.liquid == 7 && level.level == 0.75f && store.liquid == 7 &&
                          store.level == 0.75f && store.pressure == 3.0f,
                      "nonpositive and nonfinite drains change nothing");
    }

    level.drain(0.25f);
    store.drain(0.25f);
    test_check(level.level == 0.5f && store.level == 0.5f && store.pressure == 3.0f,
                  "partial drains preserve pressure");
    level.drain(2.0f);
    store.drain(2.0f);
    test_check(level.liquid == EMPTY_LIQUID_ID && level.level == 0.0f &&
                      store.liquid == EMPTY_LIQUID_ID && store.level == 0.0f &&
                      store.pressure == 0.0f,
                  "overdrain clears liquid and pressure without going below zero");
    store.drain(1.0f);
    test_check(store.level == 0.0f, "draining an empty tile leaves it empty");

    auto source = LiquidStore::endless(7, 3.0f);
    source.drain(2.0f);
    test_check(source.liquid == 7 && source.level == 1.0f && source.pressure == 3.0f &&
                      source.source,
                  "draining a source leaves it untouched");
}

TEST(LiquidStoreTest, OnlyWireChangesAreDirtyWhilePhysicsKeepsFullPrecision) {
    auto store = LiquidStore::filled(1, 0.5f);
    test_check(store.net_update().level == 127, "wire levels truncate rather than round");
    test_check(!store.update(1, 0.5f, 2.0f) && store.pressure == 2.0f,
                  "pressure alone does not dirty the wire");
    test_check(!store.update(1, 0.5001f, 1.0f) && store.level == 0.5001f &&
                      store.pressure == 1.0f,
                  "within-byte changes update only physics");
    test_check(store.update(1, 0.502f, 1.0f) && store.net_update().level == 128,
                  "crossing a byte boundary dirties the wire");
    test_check(store.update(2, 0.502f, 1.0f),
                  "a different ID dirties the wire with the same level");
    auto decoded = store.net_update().liquid_level();
    test_check(decoded.liquid == 2 && decoded.level == 128.0f / 255.0f,
                  "decoding retains the ID and restores the byte fraction");

    test_check(store.update(2, 1.1f, 3.0f) && store.net_update().level == 255 &&
                      store.level == 1.1f,
                  "overfull levels saturate the wire but not physics");
    test_check(!store.update(2, 1.3f, 4.0f) && store.level == 1.3f && store.pressure == 4.0f,
                  "a second overfull level leaves the saturated wire unchanged");
}

TEST(LiquidStoreTest, SourcesAreMonotonicAndAnExhaustedFlowClearsItsIdentity) {
    auto source = LiquidStore::endless(7, 3.0f);
    test_check(!source.update(8, 2.0f, 4.0f) && source.liquid == 7 && source.level == 1.0f &&
                      source.pressure == 3.0f,
                  "a different ID cannot overwrite a source");
    test_check(!source.update(7, 0.25f, 2.0f) && source.level == 1.0f &&
                      source.pressure == 3.0f,
                  "a source does not lose level or pressure");
    test_check(!source.update(7, 0.25f, 4.0f) && source.level == 1.0f &&
                      source.pressure == 4.0f,
                  "a source can gain pressure without changing level");
    test_check(!source.update(7, 1.25f, 2.0f) && source.level == 1.25f &&
                   source.pressure == 4.0f && source.source,
               "a source can gain level without losing pressure or dirtying a saturated byte");

    auto flow = LiquidStore::filled(7, 0.001f, 3.0f);
    test_check(flow.net_update().level == 0, "a small positive level can encode to zero");
    test_check(flow.update(7, -0.25f, 4.0f) && flow.liquid == EMPTY_LIQUID_ID &&
                      flow.level == -0.25f && flow.pressure == 0.0f &&
                      flow.net_update().level == 0,
                  "an exhausted flow changes ID and clears pressure without rewriting the "
                  "supplied finite level");
}

TEST(WorldSnapshot, RegionalLiquidUnitCells) {
    ClientTile defaultTile;
    defaultTile.liquid = {7, 0.25f};
    TileSectorArray<ClientTile, 4> tiles({8, 4}, std::move(defaultTile));
    tiles.load_default_sector({0, 0});

    std::array<LiquidLevel, 5> const raw{
        {{1, 1.5f}, {2, -0.0f}, {2, 0.0f}, {2, -0.25f}, {EMPTY_LIQUID_ID, 0.5f}}};
    for (std::size_t i = 0; i < raw.size(); ++i) {
        auto tile = tiles.modify_tile({static_cast<int>(i % 4), static_cast<int>(i / 4)});
        ASSERT_TRUE(tile);
        tile->get().liquid = raw[i];
    }

    auto expect = [&](RectF const& region, LiquidLevel expected) {
        auto sampled = world_impl::liquid_level(tiles, region);
        ASSERT_TRUE(sampled) << sampled.error().what();
        EXPECT_EQ(sampled->liquid, expected.liquid);
        EXPECT_EQ(std::bit_cast<std::uint32_t>(sampled->level),
                  std::bit_cast<std::uint32_t>(expected.level));
    };
    auto unit = [](Vec2F const& origin) { return RectF::with_size(origin, {1, 1}); };
    expect(unit({-0.0f, -0.0f}), {1, 1.0f});
    expect(unit({8, 0}), {1, 1.0f});
    expect(unit({-8, 0}), {1, 1.0f});
    expect(unit({1, 0}), {});
    expect(unit({2, 0}), {});
    expect(unit({3, 0}), {EMPTY_LIQUID_ID, -0.25f});
    expect(unit({0, 1}), {});
    expect(unit({4, 0}), {7, 0.25f});   // Unloaded sector.
    expect(unit({0, -1}), {7, 0.25f});  // Out-of-world row.
    expect(RectF(-0.5f, 0, 0.5f, 1), {1, 0.625f});
    // Its width rounds to one, but the second cell still contributes.
    expect(RectF(-1, 0, 0x1p-25f, 1), {7, 0.25f + 0x1p-25f});
    // The nominal unit cell at this coordinate has zero width in binary32.
    expect(unit({0x1p24f, 0}), {});
}

namespace {
enum class TestLiquidId : std::uint8_t { Water, Lava };
struct CustomLiquidId {
    explicit CustomLiquidId(unsigned value) : value(value) {}
    bool operator==(CustomLiquidId const&) const = default;
    unsigned value;
};
}  // namespace

template <>
struct Star::ValueHash<CustomLiquidId> {
    std::size_t operator()(CustomLiquidId const& id) const noexcept {
        return id.value;
    }
};

namespace {

struct UnhashableLiquidId {
    bool operator==(UnhashableLiquidId const&) const = default;
};

template <typename Id>
concept accepts_liquid_id = requires { typename LiquidCellEngine<Id>; };

static_assert(accepts_liquid_id<LiquidId>);
static_assert(accepts_liquid_id<TestLiquidId>);
static_assert(accepts_liquid_id<CustomLiquidId>);
static_assert(!accepts_liquid_id<UnhashableLiquidId>);

TEST(LiquidEngine, DenseAndDistantActivationsKeepWrappedHalo) {
    struct Basin final : CellularLiquidWorld<TestLiquidId> {
        mutable std::map<std::pair<int, int>, unsigned> reads;
        Vec2I unique_location(Vec2I const& p) const override {
            return {p[0] & 31, p[1]};
        }
        std::expected<CellularLiquidCell<TestLiquidId>, StarException>
        cell(Vec2I const& p) const override {
            ++reads[{p[0], p[1]}];
            if (p[1] == -33 || p[1] == 32)
                return CellularLiquidSourceCell<TestLiquidId>{TestLiquidId::Water, 1.0f};
            return CellularLiquidCollisionCell{};
        }
        std::expected<void, StarException>
        set_flow(Vec2I const&, CellularLiquidFlowCell<TestLiquidId> const&) override {
            return std::unexpected(StarException("Unexpected activation write"));
        }
    };
    for (bool distant : {false, true}) {
        auto basin = std::make_shared<Basin>();
        LiquidCellEngine<TestLiquidId> engine(43, {}, basin);
        engine.visit_region(RectI(-32, -32, 32, 32));
        if (distant)
            engine.visit_location({1000000, -1000000});
        ASSERT_TRUE(engine.update());
        EXPECT_EQ(engine.active_cells(TestLiquidId::Water), 64u);
        EXPECT_EQ(basin->reads.size(), 32u * 66u + (distant ? 5u : 0u));
        for (int y = -33; y <= 32; ++y)
            for (int x = 0; x < 32; ++x)
                ASSERT_EQ((basin->reads[{x, y}]), 1u);
    }
}

TEST(LiquidEngine, WrappedWallKeepsBothCollisionCoordinates) {
    struct WrappedWorld final : CellularLiquidWorld<TestLiquidId> {
        std::set<std::pair<int, int>> collisions;

        Vec2I unique_location(Vec2I const& position) const override {
            return {position[0] & 1, position[1]};
        }
        std::expected<CellularLiquidCell<TestLiquidId>, StarException>
        cell(Vec2I const& position) const override {
            if (position == Vec2I(0, 0))
                return CellularLiquidSourceCell<TestLiquidId>{TestLiquidId::Water, 1.0f};
            return CellularLiquidCollisionCell{};
        }
        std::expected<void, StarException>
        set_flow(Vec2I const&, CellularLiquidFlowCell<TestLiquidId> const&) override {
            return std::unexpected(StarException("Cannot write flow into a source or wall"));
        }
        std::expected<void, StarException> liquid_collision(Vec2I const&, TestLiquidId,
                                                            Vec2I const& wall) override {
            collisions.emplace(wall[0], wall[1]);
            return {};
        }
    };
    auto world = std::make_shared<WrappedWorld>();
    LiquidCellEngine<TestLiquidId> engine(43, {}, world);
    engine.visit_location({0, 0});
    ASSERT_TRUE(engine.update());
    ASSERT_TRUE(engine.update());
    std::set<std::pair<int, int>> const expected{{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    EXPECT_EQ(world->collisions, expected);
}

TEST(LiquidEngine, OverlappingRegionsMatchPointQueueAcrossBlocksAndRepeatedTicks) {
    struct Basin final : CellularLiquidWorld<LiquidId> {
        mutable std::vector<Vec2I> reads;
        Vec2I unique_location(Vec2I const& p) const override {
            return {p[0] & 63, p[1]};
        }
        std::expected<CellularLiquidCell<LiquidId>, StarException>
        cell(Vec2I const& p) const override {
            reads.push_back(p);
            return CellularLiquidCollisionCell{};
        }
        std::expected<void, StarException>
        set_flow(Vec2I const&, CellularLiquidFlowCell<LiquidId> const&) override {
            return std::unexpected(StarException("Unexpected wall write"));
        }
    };
    auto basin = std::make_shared<Basin>();
    LiquidCellEngine<LiquidId> engine(43, {}, basin);
    for (int tick = 0; tick < 2; ++tick) {
        basin->reads.clear();
        HashSet<Vec2I> points;
        for (auto region : {RectI(-3, -2, 64, 63), RectI(0, 0, 32, 32), RectI(23, -5, 67, 67),
                            RectI(-3, -2, 64, 63)}) {
            engine.visit_region(region);
            for (int x = region.x_min(); x < region.x_max(); ++x)
                for (int y = region.y_min(); y < region.y_max(); ++y)
                    points.add({x, y});
        }
        std::vector<Vec2I> expected;
        HashSet<Vec2I> seen;
        for (auto p : points) {
            for (auto offset :
                 {Vec2I{}, Vec2I{-1, 0}, Vec2I{1, 0}, Vec2I{0, -1}, Vec2I{0, 1}}) {
                auto canonical = basin->unique_location(p + offset);
                if (seen.add(canonical))
                    expected.push_back(canonical);
            }
        }
        ASSERT_TRUE(engine.update());
        EXPECT_TRUE(basin->reads == expected);
        if (tick == 1) {
            // Match the simulation clock, but rebuild the capacity from
            // scratch rather than reusing the first activation's result.
            LiquidCellEngine<LiquidId> fresh(43, {}, std::make_shared<Basin>());
            ASSERT_TRUE(fresh.update());
            for (auto p : points)
                fresh.visit_location(p);
            ASSERT_TRUE(fresh.update());
            auto replay = engine.capture_replay_state();
            auto baseline = fresh.capture_replay_state();
            ASSERT_TRUE(replay && baseline);
            EXPECT_TRUE(*replay == *baseline);
        }
    }
}

TEST(LiquidEngine, WrappedActivationRetainsReadPrefixCheckpointAndWriteOrder) {
    struct Basin final : CellularLiquidWorld<LiquidId> {
        // Move only walls outside the input grid. Their canonical identities
        // are still one-to-one, and the active queue must be byte-identical.
        bool shifted = false;
        std::size_t failAt = 0;
        mutable std::vector<Vec2I> reads;
        std::vector<Vec2I> writes;

        static bool wall(Vec2I const& p) {
            return (p[0] & 3) || (p[1] & 3);
        }
        Vec2I unique_location(Vec2I const& p) const override {
            return {(p[0] & 31) + (shifted && wall(p) ? 128 : 0), p[1]};
        }
        std::expected<CellularLiquidCell<LiquidId>, StarException>
        cell(Vec2I const& p) const override {
            reads.emplace_back(p[0] & 31, p[1]);
            if (reads.size() == failAt)
                return std::unexpected(LiquidReadbackFailure("Wrapped halo read"));
            if (wall(p))
                return CellularLiquidCollisionCell{};
            return CellularLiquidFlowCell<LiquidId>{LiquidId{1}, 0.5f, 0.5f};
        }
        std::expected<void, StarException>
        set_flow(Vec2I const& p, CellularLiquidFlowCell<LiquidId> const&) override {
            writes.push_back(p);
            return {};
        }
    };
    for (std::size_t failAt : {0u, 1u, 521u, 2000u}) {
        SCOPED_TRACE(failAt);
        auto dense = std::make_shared<Basin>();
        auto shifted = std::make_shared<Basin>();
        shifted->shifted = true;
        dense->failAt = shifted->failAt = failAt;
        LiquidCellEngine<LiquidId> a(43, {}, dense);
        LiquidCellEngine<LiquidId> b(43, {}, shifted);
        for (auto& engine : {std::ref(a), std::ref(b)}) {
            engine.get().visit_region(RectI(-32, -32, 32, 32));
            auto result = engine.get().update();
            ASSERT_EQ(bool(result), failAt == 0);
            if (!result)
                ASSERT_TRUE(result.error().is<LiquidReadbackFailure>());
        }
        ASSERT_EQ(dense->reads.size(), failAt ? failAt : 32u * 66u);
        EXPECT_TRUE(dense->reads == shifted->reads);
        auto state = a.capture_replay_state();
        auto reference = b.capture_replay_state();
        ASSERT_TRUE(state && reference);
        EXPECT_TRUE(*state == *reference);

        shifted->shifted = false;
        dense->failAt = shifted->failAt = 0;
        auto const active = a.active_cells();
        ASSERT_TRUE(a.update());
        ASSERT_TRUE(b.update());
        EXPECT_EQ(dense->writes.size(), active);
        EXPECT_TRUE(dense->writes == shifted->writes);
    }
}

TEST(LiquidEngine, IdleStepsKeepCadenceAndRetireDryAndFailedCaches) {
    auto basin = std::make_shared<BudgetLiquidBasin>();
    LiquidCellEngine<LiquidId> engine(43, {}, basin);
    LiquidCellEngine<LiquidId> idle(43, {}, basin);
    constexpr LiquidId WATER{1};
    engine.set_liquid_tick_delta(WATER, 3);
    idle.set_liquid_tick_delta(WATER, 3);
    auto compareIdle = [&] {
        auto actual = engine.capture_replay_state();
        auto expected = idle.capture_replay_state();
        ASSERT_TRUE(actual && expected);
        EXPECT_TRUE(*actual == *expected);
    };

    ASSERT_TRUE(engine.update());
    RectI const region(0, 0, 1, 1);
    engine.visit_region(region);
    ASSERT_TRUE(engine.update());  // Dry halo, but nonempty read cache.
    ASSERT_TRUE(engine.update());
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(idle.update());
    compareIdle();

    basin->cells[0] = {WATER, 0.5f, 0.5f};
    engine.visit_region(region);
    ASSERT_TRUE(engine.update());  // Step 3 activates, not simulates.
    ASSERT_TRUE(engine.is_active({0, 0}));
    basin->readsBeforeFailure = 1;
    ASSERT_TRUE(engine.update());
    ASSERT_TRUE(engine.update());
    ASSERT_EQ(basin->readsBeforeFailure, 1u);
    auto due = engine.capture_replay_state();
    ASSERT_TRUE(due);
    // Step 6 retires the last cell, then fails on the first neighbor.
    ASSERT_FALSE(engine.update());
    EXPECT_EQ(engine.active_cells(), 0u);
    EXPECT_FALSE(engine.capture_replay_state());
    ASSERT_TRUE(engine.update());
    for (int i = 3; i < 7; ++i)
        ASSERT_TRUE(idle.update());
    compareIdle();

    // Restoring the due tick must also write back a now-empty replacement.
    ASSERT_TRUE(engine.restore_replay_state(*due));
    basin->cells[0] = {std::nullopt, 0.5f, 1.0f};
    ASSERT_TRUE(engine.update());
    EXPECT_FLOAT_EQ(basin->cells[0].level, 0.0f);
    EXPECT_FLOAT_EQ(basin->cells[0].pressure, 0.0f);
    compareIdle();
}

}  // namespace
