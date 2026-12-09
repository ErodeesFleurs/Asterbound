#include "gtest/gtest.h"

import std;
import star.actor_movement_controller;
import star.algorithm;
import star.asset_path;
import star.assets;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.drawable;
import star.entity;
import star.entity_map;
import star.farmable_object;
import star.file;
import star.force_regions;
import star.format;
import star.game_test;
import star.game_timers;
import star.game_types;
import star.interactive_entity;
import star.json;
import star.line;
import star.list;
import star.material_types;
import star.movement_controller;
import star.collision_block;
import star.physics_entity;
import star.object;
import star.object_database;
import star.physics_object;
import star.platformer_astar_types;
import star.poly;
import star.rect;
import star.root;
import star.tile_entity;
import star.string;
import star.vector;
import star.vehicle;
import star.world_server;
import star.world_tiles;

using namespace Star;

namespace {

static_assert(physics_force_region<DirectionalForceRegion const&> &&
              physics_force_region<RadialForceRegion> &&
              physics_force_region<GradientForceRegion> &&
              !physics_force_region<PhysicsForceRegion>);

TEST(ForceRegions, JsonPrecedenceAndFilters) {
    JsonObject config{{"type", "dIrEcTiOnAlFoRcErEgIoN"},
                      {"rectRegion", JsonArray{1, 2, 5, 6}},
                      {"xTargetVelocity", 0},
                      {"yTargetVelocity", Json()},
                      {"controlForce", -4},
                      {"categoryBlacklist", Json()}};
    auto parsed = json_to_physics_force_region(config);
    ASSERT_TRUE(parsed) << parsed.error().what();
    auto const& directional = std::get<DirectionalForceRegion>(*parsed);
    EXPECT_EQ(directional.bounding_box(), RectF(1, 2, 5, 6));
    EXPECT_EQ(directional.xTargetVelocity, 0);
    EXPECT_FALSE(directional.yTargetVelocity);
    EXPECT_EQ(directional.controlForce, -4);
    EXPECT_TRUE(directional.categoryFilter.check({}));
    EXPECT_TRUE(directional.categoryFilter.check({"actor"}));

    config["type"] = "GradientForceRegion";
    config["gradient"] = JsonArray{JsonArray{0, 0}, JsonArray{0, 1}};
    config["baseTargetVelocity"] = -5;
    config["baseControlForce"] = 6;
    config["polyRegion"] = JsonArray{JsonArray{-4, -3}, JsonArray{0, -3}, JsonArray{-4, 0}};
    config["categoryWhitelist"] = JsonArray{"actor"};
    parsed = json_to_physics_force_region(config);
    ASSERT_TRUE(parsed) << parsed.error().what();
    auto const& gradient = std::get<GradientForceRegion>(*parsed);
    EXPECT_EQ(gradient.bounding_box(), RectF(-4, -3, 0, 0));
    EXPECT_TRUE(gradient.categoryFilter.check({"other", "actor"}));
    EXPECT_FALSE(gradient.categoryFilter.check({}));
    config["categoryBlacklist"] = JsonArray{"actor"};
    auto conflict = json_to_physics_force_region(config);
    ASSERT_FALSE(conflict);
    EXPECT_NE(std::string_view(conflict.error().what()).find("Cannot specify both"),
              std::string_view::npos);
    config["categoryWhitelist"] = Json();
    auto blacklist = json_to_physics_category_filter(config);
    ASSERT_TRUE(blacklist);
    EXPECT_FALSE(blacklist->check({"actor"}));
    EXPECT_TRUE(blacklist->check({"other"}));

    // Explicit null is an invalid polygon, not a request to fall back to the valid rectangle.
    config["polyRegion"] = Json();
    EXPECT_FALSE(json_to_physics_force_region(config));
    config["type"] = "other";
    auto unknown = json_to_physics_force_region(config);
    ASSERT_FALSE(unknown);
    EXPECT_NE(std::string_view(unknown.error().what())
                  .find("No such physics force region type 'other'"),
              std::string_view::npos);
}

TEST(ForceRegions, JsonGeometryDomain) {
    JsonObject radial{{"outerRadius", 4},
                      {"innerRadius", 0},
                      {"targetRadialVelocity", -3},
                      {"controlForce", 2}};
    auto parsed = RadialForceRegion::from_json(radial);
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed->bounding_box(), RectF(-4, -4, 4, 4));
    radial["innerRadius"] = 4;
    EXPECT_TRUE(RadialForceRegion::from_json(radial));
    radial["innerRadius"] = -1;
    EXPECT_FALSE(RadialForceRegion::from_json(radial));
    radial["innerRadius"] = 5;
    EXPECT_FALSE(RadialForceRegion::from_json(radial));
    radial["innerRadius"] = radial["outerRadius"] = 0;
    EXPECT_TRUE(RadialForceRegion::from_json(radial));
    radial["outerRadius"] = 1e100;
    EXPECT_FALSE(RadialForceRegion::from_json(radial));
    radial["outerRadius"] = 2;
    radial["center"] = JsonArray{1e100, 0};
    EXPECT_FALSE(RadialForceRegion::from_json(radial));

    JsonObject gradient{{"rectRegion", JsonArray{0, 0, 2, 3}},
                        {"gradient", JsonArray{JsonArray{1, 2}, JsonArray{1, 2}}},
                        {"baseTargetVelocity", -1},
                        {"baseControlForce", 3}};
    EXPECT_FALSE(GradientForceRegion::from_json(gradient));
    gradient["gradient"] = JsonArray{JsonArray{0, 0}, JsonArray{1e30, 0}};
    EXPECT_FALSE(GradientForceRegion::from_json(gradient));  // squared length overflows float
    gradient["gradient"] = JsonArray{JsonArray{0, 0}, JsonArray{1, 0}};
    gradient["baseControlForce"] = 1e100;
    EXPECT_FALSE(GradientForceRegion::from_json(gradient));
}

TEST(ForceRegions, LegacyWireLayout) {
    PolyF polygon(RectF(-1, -2, 3, 4));
    auto filter = PhysicsCategoryFilter::whitelist({"actor"});
    auto check = [](PhysicsForceRegion const& region, DataStreamBuffer const& legacy) {
        auto bytes = DataStreamBuffer::serialize(region);
        ASSERT_TRUE(bytes);
        EXPECT_EQ(*bytes, legacy.data());
        auto decoded = DataStreamBuffer::deserialize<PhysicsForceRegion>(legacy.span());
        ASSERT_TRUE(decoded) << decoded.error().what();
        EXPECT_EQ(*decoded, region);
    };
    DataStreamBuffer directional;
    ASSERT_TRUE(directional << std::uint8_t{0} << polygon << false << true << -3.f << 2.f
                            << std::uint32_t{0} << StringSet{"actor"});
    check(DirectionalForceRegion{polygon, {}, -3.f, 2.f, filter}, directional);
    DataStreamBuffer radial;
    ASSERT_TRUE(radial << std::uint8_t{1} << Vec2F(2, 4) << 5.f << 5.f << -1.f << 2.f
                       << std::uint32_t{1} << StringSet{});
    check(RadialForceRegion{{2, 4}, 5, 5, -1, 2, {}}, radial);
    DataStreamBuffer gradient;
    ASSERT_TRUE(gradient << std::uint8_t{2} << polygon << Vec2F(1, 2) << Vec2F(-3, 4) << -6.f << 7.f
                         << std::uint32_t{0} << StringSet{"actor"});
    check(GradientForceRegion{polygon, Line2F({1, 2}, {-3, 4}), -6, 7, filter}, gradient);
}

TEST(ForceRegions, InvalidWireDoesNotReplaceValues) {
    RadialForceRegion original{{2, 3}, 4, 1, -6, 5, PhysicsCategoryFilter::whitelist({"actor"})};
    auto radial = original;
    auto checkRadii = [&](std::uint32_t outer, float inner) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire << Vec2F() << outer << inner << 1.f << 2.f << std::uint32_t{1}
                         << StringSet{});
        auto result = DataStreamBuffer::deserialize(radial, wire.span());
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().is<DataStreamException>());
        EXPECT_EQ(radial, original);
    };
    checkRadii(0x7fc00001u,
               0.f);  // NaN payload, independent of compiler floating-point assumptions
    checkRadii(0x7f800000u, 0.f);
    checkRadii(std::bit_cast<std::uint32_t>(2.f), 3.f);
    checkRadii(std::bit_cast<std::uint32_t>(2.f), -1.f);
    DataStreamBuffer badGradient;
    PolyF polygon(RectF(0, 0, 2, 3));
    ASSERT_TRUE(badGradient << polygon << Vec2F(1, 2) << Vec2F(1, 2) << 3.f << 4.f
                            << std::uint32_t{1} << StringSet{});
    GradientForceRegion gradient{polygon, Line2F({3, 0}, {0, 4}), 3, 4, {}};
    auto previous = gradient;
    EXPECT_FALSE(DataStreamBuffer::deserialize(gradient, badGradient.span()));
    EXPECT_EQ(gradient, previous);
    DataStreamBuffer badFilter;
    ASSERT_TRUE(badFilter << std::uint32_t{2} << StringSet{});
    auto filter = original.categoryFilter;
    EXPECT_FALSE(DataStreamBuffer::deserialize(filter, badFilter.span()));
    EXPECT_EQ(filter, original.categoryFilter);
}

std::shared_ptr<ObjectConfig> unanchored_physics_config() {
    auto config = std::make_shared<ObjectConfig>();
    config->name = "physics-bounds-test";
    config->path = "/";
    config->config = JsonObject();
    config->health = 1;
    auto orientation = std::make_shared<ObjectOrientation>();
    orientation->config = JsonObject();
    orientation->boundBox = RectI(0, 0, 0, 0);
    orientation->metaBoundBox = RectF(-1, -1, 1, 1);
    config->orientations.push_back(std::move(orientation));
    return config;
}

TEST(SlidingWindow, RejectsInvalidConfiguration) {
    static_assert(!std::default_initializable<SlidingWindow>);
    auto empty = SlidingWindow::create(1, 0, 0);
    ASSERT_FALSE(empty);
    EXPECT_NE(std::string_view(empty.error().what()).find("immersionResolution"),
              std::string_view::npos);
    EXPECT_FALSE(SlidingWindow::create(1, std::numeric_limits<std::size_t>::max(), 0));
    EXPECT_FALSE(SlidingWindow::create(-1, 1, 0));
    EXPECT_FALSE(SlidingWindow::create(0, 1, 0));
    constexpr float INFINITE_WINDOW = std::numeric_limits<float>::infinity();
    constexpr float NAN_SAMPLE = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(SlidingWindow::create(INFINITE_WINDOW, 1, 0));
    EXPECT_FALSE(SlidingWindow::create(1, 1, NAN_SAMPLE));
}

TEST(SlidingWindow, FailedSampleConsumesPeriodWithoutReplacingSlot) {
    auto window = SlidingWindow::create(3, 3, -1);
    ASSERT_TRUE(window);
    int calls = 0;
    auto fail = [&]() -> std::expected<float, StarException> {
        ++calls;
        return std::unexpected(StarException("liquid query failed"));
    };
    ASSERT_TRUE(window->update(0.75f, fail));
    EXPECT_EQ(calls, 0);
    EXPECT_FALSE(window->update(0.25f, fail));
    ASSERT_TRUE(window->update(0.75f, fail));
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(window->average(), -1);

    // Slots 1, 2, 0 receive the samples. Physical-order float addition loses
    // the unit in (1 + 2^24) - 2^24; chronological or double sums retain it.
    for (float value : {0x1p24f, -0x1p24f, 1.f}) {
        ASSERT_TRUE(window->update(10.f, [value, &calls]() -> std::expected<float, StarException> {
            ++calls;
            return value;
        }));
    }
    EXPECT_EQ(calls, 4);
    EXPECT_EQ(window->average(), 0);
}

const GameTestRegistration
    FARM_IMMERSION("FarmableObject", "ImmersionSampleThreshold", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto farming = (*assets)->json("/farming.config");
        ASSERT_TRUE(farming);
        auto duration = farming->get_float("immersionWindow");
        auto count = farming->get_uint("immersionResolution");
        ASSERT_TRUE(duration && count && *count);
        float period = *duration / *count;

        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto config = unanchored_physics_config();
        config->orientations.front()->spaces = {Vec2I(0, 0)};
        config->orientations.front()->frames = 1;
        config->orientations.front()->animationCycle = 1;
        EXPECT_FALSE(FarmableObject::create(root, config,
                                            JsonObject{{"minImmersion", 1}, {"maxImmersion", 0}}));
        for (int threshold : {0, 1}) {
            auto crop = FarmableObject::create(root, config,
                                               JsonObject{{"minImmersion", threshold},
                                                          {"maxImmersion", threshold}});
            ASSERT_TRUE(crop) << crop.error().what();
            ASSERT_TRUE((*crop)->set_tile_position({64, 64}));
            ASSERT_TRUE((*crop)->init(**world, 1, EntityMode::Master));
            auto release = make_scope_exit([&] { EXPECT_TRUE((*crop)->uninit()); });
            ASSERT_TRUE((*crop)->update(period / 2, 1));
            auto before = (*crop)->should_destroy();
            ASSERT_TRUE(before);
            EXPECT_FALSE(*before);
            ASSERT_TRUE((*crop)->update(period / 2, 2));
            auto after = (*crop)->should_destroy();
            ASSERT_TRUE(after);
            EXPECT_EQ(*after,
                      threshold !=
                          0);  // Dry soil: exactly at zero survives, strictly below one dies.
        }
    });

template <typename T>
concept typed_map_query =
    requires(EntityMap const& map, RectF const& bounds) { map.query<T>(bounds); };
static_assert(typed_map_query<PhysicsEntity> && !typed_map_query<int>);

const GameTestRegistration
    TYPED_TILE_QUERIES("EntityMap", "TypedLinesAndMutableWrappedTiles", [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        Vec2U size(128, 128);
        auto world = WorldServer::create(fixture.root(), size, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto config = unanchored_physics_config();
        config->orientations.front()->spaces = {Vec2I(0, 0), Vec2I(0, 0)};
        auto object = PhysicsObject::create(fixture.root(), config,
                                            JsonObject{{"physicsForces", JsonObject()}});
        ASSERT_TRUE(object) << object.error().what();
        Vec2I origin(127, 64);
        ASSERT_TRUE((*object)->set_tile_position(origin));
        EntityMap entities(size, 1, 10);
        ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
        auto release = make_scope_exit([&] {
            entities.remove_entity(1);
            EXPECT_TRUE((*object)->uninit());
        });
        ASSERT_TRUE(entities.add_entity(*object));
        int calls = 0;
        auto line =
            entities.line_query<PhysicsEntity>({126, 64}, {127, 64}, [&](auto const& physics) {
                ++calls;
                return physics == *object;
            });
        ASSERT_TRUE(line) << line.error().what();
        ASSERT_EQ(line->size(), 1u);
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(line->front(), *object);

        Vec2I wrapped(std::numeric_limits<int>::max(), 64);
        auto tiles = entities.at_tile<PhysicsEntity>(wrapped);
        ASSERT_TRUE(tiles) << tiles.error().what();
        EXPECT_EQ(tiles->size(), 2u);
        auto occupied = entities.tile_is_occupied(wrapped, true);
        ASSERT_TRUE(occupied);
        EXPECT_TRUE(*occupied);
        calls = 0;
        auto found =
            entities.find_entity_at_tile(wrapped, [&](auto const&) { return ++calls == 2; });
        ASSERT_TRUE(found);
        EXPECT_EQ(*found, *object);
        calls = 0;
        ASSERT_TRUE(entities.for_each_entity_at_tile(wrapped, [&](auto const& tile) {
            ++calls;
            return tile->set_tile_position({126, 64});
        }));
        EXPECT_EQ(calls, 1);
    });

const GameTestRegistration
    PREFERRED_ORIENTATION("ObjectDatabase", "PreferredOrientationFallback", [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ObjectConfig config{};
        auto neutral = std::make_shared<ObjectOrientation>();
        auto preferred = std::make_shared<ObjectOrientation>();
        preferred->directionAffinity = Direction::Right;
        config.orientations = {neutral, preferred};
        Vec2I position(64, 64);
        EXPECT_EQ(ObjectConfig::find_valid_orientation(config.orientations, **world, position), 0u);
        EXPECT_EQ(ObjectConfig::find_valid_orientation(config.orientations, **world, position,
                                                       Direction::Right),
                  1u);
        // An empty world's background cannot satisfy the preferred candidate's anchor.
        ObjectOrientation::Anchor anchor{};
        anchor.layer = TileLayer::Background;
        preferred->anchors.push_back(anchor);
        EXPECT_EQ(ObjectConfig::find_valid_orientation(config.orientations, **world, position,
                                                       Direction::Right),
                  0u);
    });

const GameTestRegistration
    LEGACY_ORIENTATION_ORDER("ObjectDatabase", "LegacyOrientationExpansion", [](GameTest& fixture) {
        auto parse = [&](Json const& entries) {
            return ObjectDatabase::parse_orientations(fixture.root(), "/test.object", entries,
                                                      JsonObject());
        };
        auto entries = Json::parse(R"([
    {"imageLayers":[]},
    {"imageLayers":[],"dualImage":null,"leftImage":"ignored"},
    {"imageLayers":[],"leftImage":"left"},
    {"imageLayers":[],"leftImage":"a","rightImage":"b"},
    {"imageLayers":[],"spaceScan":0,"imageKeys":{"color":"custom"}}
  ])");
        ASSERT_TRUE(entries);
        auto orientations = parse(*entries);
        ASSERT_TRUE(orientations) << orientations.error().what();
        JsonArray actual;
        for (auto const& orientation : *orientations)
            actual.emplace_back(orientation->config);
        auto expected = Json::parse(R"([
    {"imageLayers":[]},
    {"imageLayers":[],"dualImage":null,"leftImage":"ignored","image":null,"flipImages":true,"direction":"left"},
    {"imageLayers":[],"dualImage":null,"leftImage":"ignored","image":null,"direction":"right"},
    {"imageLayers":[],"leftImage":"left","image":"left","direction":"left"},
    {"imageLayers":[],"leftImage":"left","image":null,"direction":"right"},
    {"imageLayers":[],"leftImage":"a","rightImage":"b","image":"a","direction":"left"},
    {"imageLayers":[],"leftImage":"a","rightImage":"b","image":"b","direction":"right"},
    {"imageLayers":[],"spaceScan":0,"imageKeys":{"color":"custom"}}
  ])");
        ASSERT_TRUE(expected);
        EXPECT_EQ(Json(std::move(actual)), *expected);

        // The later non-object must fail before the earlier missing image is parsed.
        auto malformed = parse(JsonArray{JsonObject(), Json()});
        ASSERT_FALSE(malformed);
        EXPECT_NE(std::string_view(malformed.error().what())
                      .find("Improper conversion to JsonObject"),
                  std::string_view::npos);
    });

const GameTestRegistration OBJECT_ORIENTATION_NUMBERS(
    "ObjectDatabase", "RejectsInvalidFrameAndEmitterNumbers", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto parse = [&](JsonObject fields) {
            fields["imageLayers"] = JsonArray{};
            return ObjectDatabase::parse_orientations(root, "/orientation-numbers.object",
                                                      JsonArray{std::move(fields)}, JsonObject{});
        };
        // Materialize nonfinite JSON values even with finite-math-only compilation.
        volatile std::uint64_t nanBits = 0x7ff8000000000001ull;
        volatile std::uint64_t infinityBits = 0x7ff0000000000000ull;
        auto nan = std::bit_cast<double>(static_cast<std::uint64_t>(nanBits));
        auto infinity = std::bit_cast<double>(static_cast<std::uint64_t>(infinityBits));
        auto rejects = [&](JsonObject fields, std::string_view field) {
            auto parsed = parse(std::move(fields));
            ASSERT_FALSE(parsed) << field;
            auto error = std::string_view(parsed.error().what());
            EXPECT_TRUE(error.contains(field)) << error;
            EXPECT_TRUE(error.contains("/orientation-numbers.object")) << error;
        };
        for (auto frames : {Json(0), Json(-1), Json(1.5), Json(std::int64_t{1} << 31), Json(nan)})
            rejects({{"frames", frames}}, "frames");
        for (double cycle : {std::numeric_limits<double>::max(), nan, infinity})
            rejects({{"animationCycle", cycle}}, "animationCycle");
        // Non-positive finite cycles hold the first frame instead of failing to load.
        for (double cycle : {0.0, -0.5, 0x1p-160}) {
            auto parsed = parse({{"animationCycle", cycle}, {"frames", 2}});
            ASSERT_TRUE(parsed) << cycle;
            EXPECT_EQ(parsed->front()->frames, 2);
        }
        for (auto emitter :
             {JsonObject{{"emissionRate", infinity}}, JsonObject{{"emissionRate", 0x1p-140}},
              JsonObject{{"emissionRate", std::numeric_limits<float>::max()},
                         {"emissionVariance", 0x1p126}}})
            rejects({{"particleEmitter", emitter}}, "emissionRate");
        for (auto variance : {Json(-1), Json(nan), Json(infinity)})
            rejects({{"particleEmitters",
                      JsonArray{JsonObject{{"emissionRate", 1}, {"emissionVariance", variance}}}}},
                    "emissionVariance");

        auto valid =
            parse({{"frames", std::numeric_limits<int>::max()},
                   {"animationCycle", 0.125},
                   {"particleEmitter", JsonObject{{"emissionRate", -1}, {"emissionVariance", -2}}},
                   {"particleEmitters",
                    JsonArray{JsonObject{{"emissionRate", 0.4}, {"emissionVariance", 0.5}},
                              JsonObject{{"emissionRate", 0.3}, {"emissionVariance", 0.3}}}}});
        ASSERT_TRUE(valid) << valid.error().what();
        auto const& orientation = *valid->front();
        EXPECT_EQ(orientation.frames, std::numeric_limits<int>::max());
        EXPECT_EQ(orientation.animationCycle, 0.125f);
        ASSERT_EQ(orientation.particleEmitters.size(), 3u);
        EXPECT_EQ(orientation.particleEmitters[0].particleEmissionRate, -1);
        EXPECT_EQ(orientation.particleEmitters[1].particleEmissionRateVariance, 0.5f);
        EXPECT_EQ(orientation.particleEmitters[2].particleEmissionRate,
                  orientation.particleEmitters[2].particleEmissionRateVariance);
    });

const GameTestRegistration OBJECT_ANIMATION_CLOCK(
    "Object", "SamplesBeforeAdvanceAndClampsAfterOrientationChange", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto config = unanchored_physics_config();
        auto parsed = ObjectDatabase::
            parse_orientations(root, "/orientation-clock.object",
                               JsonArray{JsonObject{{"direction", "left"},
                                                    {"image", "/orientation-clock.png:<frame>"},
                                                    {"animationCycle", 10},
                                                    {"frames", 40}},
                                         JsonObject{{"direction", "right"},
                                                    {"image", "/orientation-clock.png:<frame>"},
                                                    {"animationCycle", 0.25},
                                                    {"frames", std::numeric_limits<int>::max()}}},
                               JsonObject{});
        ASSERT_TRUE(parsed) << parsed.error().what();
        config->orientations = std::move(*parsed);
        auto object = Object::create(root, config);
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position({64, 64}));
        ASSERT_TRUE((*object)->init(**world, 1, EntityMode::Master));
        auto release = make_scope_exit([&] { EXPECT_TRUE((*object)->uninit()); });
        auto checkFrame = [&](int frame) {
            auto drawables = (*object)->cursor_hint_drawables();
            ASSERT_TRUE(drawables) << drawables.error().what();
            ASSERT_EQ(drawables->size(), 1u);
            EXPECT_EQ(AssetPath::join(drawables->front().image_part().image),
                      "/orientation-clock.png:" + Star::to_string(frame));
        };
        ASSERT_TRUE((*object)->update(0.5f, 1));
        checkFrame(0);
        ASSERT_TRUE((*object)->update(1.5f, 2));
        checkFrame(2);
        (*object)->set_direction(Direction::Right);
        ASSERT_TRUE((*object)->update_orientation());
        ASSERT_TRUE((*object)->update(0.125f, 3));
        checkFrame(std::numeric_limits<int>::max() - 1);
        ASSERT_TRUE((*object)->update(0.125f, 4));
        checkFrame(1 << 30);
        ASSERT_TRUE((*object)->update(0.0f, 5));
        checkFrame(0);
    });

const GameTestRegistration LOCAL_FORCE_BOUNDS(
    "PhysicsObject", "LocalBoundsAndWorldForcesAtLargeCoordinates", [](GameTest& fixture) {
        // The empty world is sparse: no sectors or terrain need to be generated to
        // initialize an anchor-free object and index its physics bounds.
        Vec2U worldSize(32768, 32768);
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(fixture.root(), worldSize, std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        EntityMap entities(worldSize, 1, 100);

        // A minimal configuration is input to the real PhysicsObject implementation,
        // not a substitute Entity or World. An anchor-free orientation gives the
        // non-force bounds a known extent without requiring terrain.
        auto config = unanchored_physics_config();

        auto forceConfig = Json::parse(R"({
    "directional": {
      "type":"DirectionalForceRegion", "rectRegion":[-12,-4,-8,2],
      "xTargetVelocity":3, "controlForce":10
    },
    "gradient": {
      "type":"GradientForceRegion", "polyRegion":[[7,-9],[13,-9],[10,-5]],
      "gradient":[[7,-9],[13,-5]], "baseTargetVelocity":4, "baseControlForce":20
    },
    "radial": {
      "type":"RadialForceRegion", "center":[3,4], "outerRadius":4,
      "innerRadius":1, "targetRadialVelocity":5, "controlForce":30
    }
  })");
        ASSERT_TRUE(forceConfig) << forceConfig.error().what();
        RectF expectedBounds(-12, -9, 13, 8);
        Vec2I farPosition(EntityMap::MAXIMUM_ENTITY_BOUND_BOX + 1024,
                          EntityMap::MAXIMUM_ENTITY_BOUND_BOX + 2048);
        ASSERT_LT(farPosition[0] + 13, static_cast<int>(worldSize[0]));
        ASSERT_LT(farPosition[1] + 6, static_cast<int>(worldSize[1]));

        for (bool enabled : {false, true}) {
            SCOPED_TRACE(enabled ? "enabled" : "disabled");
            auto forces = forceConfig->to_object();
            ASSERT_TRUE(forces) << forces.error().what();
            for (auto&& pair : *forces) {
                auto changed = pair.second.set("enabled", enabled);
                ASSERT_TRUE(changed) << changed.error().what();
                pair.second = std::move(*changed);
            }
            auto objectResult =
                PhysicsObject::create(fixture.root(), config,
                                      JsonObject{{"physicsForces", std::move(*forces)}});
            ASSERT_TRUE(objectResult) << objectResult.error().what();
            auto object = *objectResult;
            std::optional<RectF> firstBounds;

            // Exercise ordinary, large-coordinate and horizontally wrapped bounds.
            int const worldWidth = static_cast<int>(worldSize[0]);
            for (auto const& tilePosition : {Vec2I(512, 256), farPosition, Vec2I(0, 256),
                                             Vec2I(worldWidth - 13, 256), Vec2I(12, 256)}) {
                SCOPED_TRACE(Star::format("position {}", tilePosition));
                ASSERT_TRUE(object->set_tile_position(tilePosition));
                auto id = entities.reserve_entity_id();
                ASSERT_TRUE(id) << id.error().what();
                auto initialized = object->init(*world, *id, EntityMode::Master);
                ASSERT_TRUE(initialized) << initialized.error().what();
                auto uninitObject = make_scope_exit([&] {
                    entities.remove_entity(*id);
                    EXPECT_TRUE(object->uninit());
                });
                Vec2F position(tilePosition);
                EXPECT_EQ(object->position(), position);
                EXPECT_EQ(object->meta_bound_box(), expectedBounds);
                if (firstBounds)
                    EXPECT_EQ(object->meta_bound_box(), *firstBounds);
                else
                    firstBounds = object->meta_bound_box();
                EXPECT_LT(object->meta_bound_box().width(), EntityMap::MAXIMUM_ENTITY_BOUND_BOX);
                EXPECT_LT(object->meta_bound_box().height(), EntityMap::MAXIMUM_ENTITY_BOUND_BOX);

                auto output = object->force_regions();
                ASSERT_TRUE(output) << output.error().what();
                if (enabled) {
                    ASSERT_EQ(output->size(), 3u);
                    ASSERT_TRUE(std::holds_alternative<DirectionalForceRegion>((*output)[0]));
                    ASSERT_TRUE(std::holds_alternative<GradientForceRegion>((*output)[1]));
                    ASSERT_TRUE(std::holds_alternative<RadialForceRegion>((*output)[2]));
                    auto const& directional = std::get<DirectionalForceRegion>((*output)[0]);
                    auto const& gradient = std::get<GradientForceRegion>((*output)[1]);
                    auto const& radial = std::get<RadialForceRegion>((*output)[2]);
                    EXPECT_EQ(directional.bounding_box(),
                              RectF(-12, -4, -8, 2).translated(position));
                    EXPECT_EQ(gradient.bounding_box(), RectF(7, -9, 13, -5).translated(position));
                    EXPECT_EQ(gradient.gradient.min(), position + Vec2F(7, -9));
                    EXPECT_EQ(gradient.gradient.max(), position + Vec2F(13, -5));
                    EXPECT_EQ(radial.center, position + Vec2F(3, 4));
                    EXPECT_EQ(radial.bounding_box(), RectF(-1, 0, 7, 8).translated(position));
                } else {
                    EXPECT_TRUE(output->empty());
                }

                object->set_unique_id(String("indexed-object"));
                auto added = entities.add_entity(object);
                ASSERT_TRUE(added) << added.error().what();
                auto expectQuery = [&](Vec2F localPoint, bool present) {
                    auto found = entities.entity_query(
                        RectF::with_size(position + localPoint, Vec2F(0.25f, 0.25f)));
                    ASSERT_TRUE(found) << found.error().what();
                    EXPECT_EQ(found->size(), present ? 1u : 0u);
                    if (present && !found->empty())
                        EXPECT_EQ((*found)[0].get(), object.get());
                };
                // Force-only areas must be indexed even while forces are disabled. The
                // old translated meta box missed the negative-side area and produced a
                // false hit far outside the local bounds at the first position.
                expectQuery(Vec2F(-11, -3), true);
                expectQuery(Vec2F(10, -8), true);
                expectQuery(Vec2F(3, 4), true);
                expectQuery(Vec2F(32, 32), false);
                expectQuery(-position, false);
                if (tilePosition[0] == 0) {
                    float const width = static_cast<float>(worldSize[0]);
                    float const y = position[1];
                    for (auto const& query : {RectF(width - 11, y, width - 10, y + 1),
                                              RectF(9, y, 10, y + 1), RectF(-11, y, 10, y + 1)}) {
                        auto hits = entities.entity_query(query);
                        ASSERT_TRUE(hits) << hits.error().what();
                        ASSERT_EQ(hits->size(), 1u);
                        EXPECT_EQ((*hits)[0], object);
                    }
                    int filterCalls = 0;
                    auto rejected =
                        entities.entity_query(RectF(-11, y, 10, y + 1),
                                              [&](std::shared_ptr<Entity> const&)
                                                  -> std::expected<bool, StarException> {
                                                  ++filterCalls;
                                                  return std::unexpected(
                                                      EntityMapException("seam filter"));
                                              });
                    ASSERT_FALSE(rejected);
                    EXPECT_TRUE(rejected.error().is<EntityMapException>());
                    EXPECT_EQ(filterCalls, 1);
                    auto other = PhysicsObject::create(fixture.root(), config,
                                                       JsonObject{{"physicsForces", JsonObject()}});
                    ASSERT_TRUE(other) << other.error().what();
                    ASSERT_TRUE((*other)->set_tile_position(Vec2I(128, 256)));
                    auto otherId = entities.reserve_entity_id();
                    ASSERT_TRUE(otherId);
                    ASSERT_TRUE((*other)->init(*world, *otherId, EntityMode::Master));
                    auto releaseOther = make_scope_exit([&] {
                        entities.remove_entity(*otherId);
                        EXPECT_TRUE((*other)->uninit());
                    });
                    (*other)->set_unique_id(String("second-object"));
                    ASSERT_TRUE(entities.add_entity(*other));
                    ASSERT_TRUE((*other)->set_tile_position(Vec2I(512, 256)));
                    (*other)->set_unique_id(String("indexed-object"));
                    auto conflict = entities.update_all_entities();
                    ASSERT_FALSE(conflict);
                    EXPECT_TRUE(conflict.error().is<EntityMapException>());
                    EXPECT_EQ(entities.unique_entity_id("indexed-object"), *id);
                    EXPECT_EQ(entities.unique_entity_id("second-object"), *otherId);
                    auto oldHits = entities.entity_query(RectF(128, 256, 128, 256));
                    ASSERT_TRUE(oldHits);
                    ASSERT_EQ(oldHits->size(), 1u);
                    EXPECT_EQ((*oldHits)[0], *other);
                    auto newHits = entities.entity_query(RectF(512, 256, 512, 256));
                    ASSERT_TRUE(newHits);
                    EXPECT_TRUE(newHits->empty());
                    (*other)->set_unique_id(String("second-object"));
                    ASSERT_TRUE(entities.update_all_entities());
                    newHits = entities.entity_query(RectF(512, 256, 512, 256));
                    ASSERT_TRUE(newHits);
                    ASSERT_EQ(newHits->size(), 1u);
                    EXPECT_EQ((*newHits)[0], *other);
                }
                if (tilePosition[0] == 12 || tilePosition[0] == worldWidth - 13) {
                    // Exact periodic contact, not a box straddling the seam.
                    bool const atLeft = tilePosition[0] == 12;
                    float const seam = atLeft ? static_cast<float>(worldWidth) : 0.f;
                    Vec2F const edge(seam, position[1]);
                    Vec2F const outside(seam + (atLeft ? -1.f : 1.f), position[1]);
                    auto pointHits = entities.entity_query(RectF(edge, edge));
                    ASSERT_TRUE(pointHits) << pointHits.error().what();
                    ASSERT_EQ(pointHits->size(), 1u);
                    EXPECT_EQ((*pointHits)[0], object);
                    auto lineHits = entities.entity_line_query(outside, edge);
                    ASSERT_TRUE(lineHits) << lineHits.error().what();
                    ASSERT_EQ(lineHits->size(), 1u);
                    EXPECT_EQ((*lineHits)[0], object);
                    auto diagonalMiss = entities.entity_line_query(outside, edge + Vec2F(0, 20));
                    ASSERT_TRUE(diagonalMiss) << diagonalMiss.error().what();
                    EXPECT_TRUE(diagonalMiss->empty());
                }
                ASSERT_TRUE(entities.update_all_entities());
                expectQuery(Vec2F(-11, -3), true);
                expectQuery(Vec2F(32, 32), false);
            }
        }
    });

const GameTestRegistration
    ENTITY_ID_RANGE("EntityMap", "InclusiveIdReservation", [](GameTest& fixture) {
        Vec2U worldSize(128, 128);
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), worldSize, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        EntityMap pair(worldSize, 7, 8);
        auto cleanup = make_scope_exit([&] {
            for (auto id : pair.entity_ids())
                EXPECT_TRUE(pair.remove_entity(id)->uninit());
        });

        auto config = unanchored_physics_config();
        // A collision with a foreign ID must fall back into the local range.
        // The foreign entity must not consume either of its two slots.
        std::array<std::pair<EntityId, EntityId>, 3> requests{
            {{42, 42}, {42, 7}, {NULL_ENTITY_ID, 8}}};
        for (auto [request, expectedId] : requests) {
            auto id = pair.reserve_entity_id(request);
            ASSERT_TRUE(id) << id.error().what();
            ASSERT_EQ(*id, expectedId);
            auto object = PhysicsObject::create(fixture.root(), config, JsonObject());
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->set_tile_position({64, 64}));
            ASSERT_TRUE((*object)->init(**world, *id, EntityMode::Master));
            ASSERT_TRUE(pair.add_entity(*object));
        }
        auto exhausted = pair.reserve_entity_id();
        ASSERT_FALSE(exhausted);
        EXPECT_TRUE(exhausted.error().is<EntityMapException>());
        auto conflict = pair.maybe_reserve_entity_id(7);
        ASSERT_TRUE(conflict);
        EXPECT_FALSE(*conflict);
        auto external = pair.reserve_entity_id(43);
        ASSERT_TRUE(external);
        EXPECT_EQ(*external, 43);
        auto released = pair.remove_entity(8);
        ASSERT_TRUE(released);
        EXPECT_TRUE(released->uninit());
        auto lastSlot = pair.reserve_entity_id(7);
        ASSERT_TRUE(lastSlot);
        EXPECT_EQ(*lastSlot, 8);

        EntityMap singleton(worldSize, 7, 7);
        auto onlyId = singleton.reserve_entity_id();
        ASSERT_TRUE(onlyId);
        EXPECT_EQ(*onlyId, 7);
        ASSERT_TRUE(singleton.add_entity(pair.entity(7)));
        EXPECT_FALSE(singleton.reserve_entity_id());
        ASSERT_TRUE(singleton.remove_entity(7));
        onlyId = singleton.reserve_entity_id();
        ASSERT_TRUE(onlyId);
        EXPECT_EQ(*onlyId, 7);
    });

const GameTestRegistration ENTITY_QUERY_GEOMETRY(
    "EntityMap", "InteractionRadiusAndWrappedOrdering", [](GameTest& fixture) {
        Vec2U worldSize(128, 128);
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), worldSize, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        EntityMap entities(worldSize, 1, 2);
        auto cleanup = make_scope_exit([&] {
            for (auto id : entities.entity_ids())
                EXPECT_TRUE(entities.remove_entity(id)->uninit());
        });
        auto add = [&](EntityId id, int x, RectF bounds, int interactionX) {
            auto config = unanchored_physics_config();
            config->orientations.front()->metaBoundBox = bounds;
            config->orientations.front()->interactiveSpaces = List<Vec2I>{{interactionX, 0}};
            auto object =
                PhysicsObject::create(fixture.root(), config,
                                      JsonObject{{"interactAction", "OpenCraftingInterface"}});
            ASSERT_TRUE(object) << object.error().what();
            ASSERT_TRUE((*object)->set_tile_position({x, 64}));
            ASSERT_TRUE((*object)->init(**world, id, EntityMode::Master));
            ASSERT_TRUE(entities.add_entity(*object));
        };
        auto expectNear = [&](float x, EntityId wanted) {
            auto found = entities.interactive_entity_near({x, 64.5f}, 4.f);
            ASSERT_TRUE(found) << found.error().what();
            EXPECT_EQ(*found ? (*found)->entity_id() : NULL_ENTITY_ID, wanted);
        };
        ASSERT_NO_FATAL_FAILURE(add(1, 127, RectF(0, 0, 2, 1), 0));
        // Across the seam, the tile center is at -0.5 and its bounds end at 1.
        expectNear(3.25f, 1);
        expectNear(3.5f, 1);
        expectNear(3.75f, NULL_ENTITY_ID);

        ASSERT_NO_FATAL_FAILURE(add(2, 2, RectF(-3, 0, 1, 1), -3));
        // Both objects offer the same interaction tile. Moving the cursor between
        // their distinct box centers must flip the tie-break, in either visit order.
        expectNear(0.f, 1);
        expectNear(1.f, 2);
        auto ordered = entities.entities_at({0.f, 64.5f});
        ASSERT_TRUE(ordered) << ordered.error().what();
        ASSERT_EQ(ordered->size(), 2u);
        EXPECT_EQ((*ordered)[0]->entity_id(), 1);
        EXPECT_EQ((*ordered)[1]->entity_id(), 2);
    });

void set_interaction_collision(WorldServer& world, Vec2I const& position, CollisionKind kind) {
    auto tile = world.modify_server_tile(position);
    ASSERT_TRUE(tile) << tile.error().what();
    ASSERT_TRUE(*tile) << "tile (" << position[0] << ", " << position[1] << ')';
    (*tile)->get().update_collision(kind);
}

const GameTestRegistration WRAPPED_VEHICLE_REACH(
    "WorldInteraction", "WrappedVehicleReachesVisibleEdgeMidpoint", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        ASSERT_TRUE(world.generate_region(RectI(-9, 56, 8, 73)));

        auto config = Json::parse(R"({
    "name":"wrapped-reach-vehicle", "script":"/scripts/util.lua", "boundBox":[-3,-6,3,6],
    "slaveControlTimeout":1, "slaveControlHeartbeat":1,
    "movementSettings":{"collisionPoly":[[-3,-6],[3,-6],[3,6],[-3,6]]},
    "animation":{"animatedParts":{"stateTypes":{},"parts":{}}}
  })");
        ASSERT_TRUE(config) << config.error().what();
        auto vehicle = Vehicle::create(root, *config, "/", JsonObject());
        ASSERT_TRUE(vehicle) << vehicle.error().what();
        (*vehicle)->set_position({123.5f, 64.5f});
        ASSERT_TRUE(world.add_entity(*vehicle));
        auto id = (*vehicle)->entity_id();
        auto remove = make_scope_exit([&] { EXPECT_TRUE(world.remove_entity(id, false)); });

        Vec2F const source(4.5f, 64.5f);
        Vec2F const nearMidpoint(126.5f, 64.5f);
        auto expectReach = [&](float range, bool expected, bool preferInteractive = true) {
            auto reachable = world.can_reach_entity(source, range, id, preferInteractive);
            ASSERT_TRUE(reachable) << reachable.error().what();
            EXPECT_EQ(*reachable, expected)
                << "range " << range << ", preferInteractive " << preferInteractive;
        };
        expectReach(6.f, true);

        // Seen from the source, the box spans x = [-7.5, -1.5]. Its far side is
        // the planar projection; the near side is exactly six tiles away.
        for (Vec2I wall : {Vec2I(124, 64), Vec2I(0, 60), Vec2I(0, 62), Vec2I(0, 66),
                           Vec2I(0, 68)})
            ASSERT_NO_FATAL_FAILURE(set_interaction_collision(world, wall, CollisionKind::Block));
        for (Vec2F endpoint : {Vec2F(120.5f, 64.5f), Vec2F(120.5f, 58.5f),
                               Vec2F(120.5f, 70.5f), Vec2F(126.5f, 70.5f),
                               Vec2F(126.5f, 58.5f)}) {
            auto blocked = world.line_tile_collision(source, endpoint);
            ASSERT_TRUE(blocked) << blocked.error().what();
            ASSERT_TRUE(*blocked) << "endpoint (" << endpoint[0] << ", " << endpoint[1] << ')';
        }
        auto clearMidpoint = world.line_tile_collision(source, nearMidpoint);
        ASSERT_TRUE(clearMidpoint) << clearMidpoint.error().what();
        ASSERT_FALSE(*clearMidpoint);
        expectReach(5.75f, false);
        expectReach(6.f, true);
        expectReach(10.f, false, false);  // The ray to the vehicle origin hits the far wall.

        // Non-tile reach includes the final tile. The last corner can still
        // make the vehicle reachable when the midpoint and other corners fail.
        ASSERT_NO_FATAL_FAILURE(
            set_interaction_collision(world, {126, 64}, CollisionKind::Block));
        expectReach(6.f, false);
        ASSERT_NO_FATAL_FAILURE(set_interaction_collision(world, {0, 60}, CollisionKind::None));
        expectReach(6.f, true);
    });

const GameTestRegistration WRAPPED_DOOR_REACH(
    "WorldInteraction", "WrappedTileTargetKeepsSelectionAndReachRules", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
        world.set_tile_protection_enabled(false);
        ASSERT_TRUE(world.generate_region(RectI(-4, 62, 5, 68)));

        auto config = unanchored_physics_config();
        auto& orientation = *config->orientations.front();
        orientation.boundBox = RectI(0, 0, 0, 1);
        orientation.metaBoundBox = RectF(-1, -1, 2, 3);
        orientation.spaces = {{0, 0}, {0, 1}};
        orientation.interactiveSpaces = List<Vec2I>{{0, 1}};
        orientation.materialSpaces = {{{0, 0}, OBJECT_SOLID_MATERIAL_ID},
                                      {{0, 1}, OBJECT_SOLID_MATERIAL_ID}};
        JsonObject const interaction{{"interactAction", "ShowPopup"}};
        auto door = Object::create(root, config, interaction);
        ASSERT_TRUE(door) << door.error().what();
        ASSERT_TRUE((*door)->set_tile_position({127, 64}));
        ASSERT_TRUE(world.add_entity(*door));
        auto doorId = (*door)->entity_id();
        auto removeDoor = make_scope_exit([&] { EXPECT_TRUE(world.remove_entity(doorId, false)); });

        auto rivalConfig = unanchored_physics_config();
        rivalConfig->orientations.front()->spaces = {{0, 0}};
        auto rival = Object::create(root, rivalConfig, interaction);
        ASSERT_TRUE(rival) << rival.error().what();
        ASSERT_TRUE((*rival)->set_tile_position({0, 65}));
        ASSERT_TRUE(world.add_entity(*rival));
        auto rivalId = (*rival)->entity_id();
        auto removeRival =
            make_scope_exit([&] { EXPECT_TRUE(world.remove_entity(rivalId, false)); });

        Vec2F const source(1.5f, 64.5f);
        Vec2F const doorAim(127.5f, 65.5f);
        auto expectReach = [&](float range, bool preferInteractive, bool expected) {
            auto reachable = world.can_reach_entity(source, range, doorId, preferInteractive);
            ASSERT_TRUE(reachable) << reachable.error().what();
            EXPECT_EQ(*reachable, expected)
                << "range " << range << ", preferInteractive " << preferInteractive;
        };
        auto blocked = world.line_tile_collision(source, doorAim);
        ASSERT_TRUE(blocked) << blocked.error().what();
        ASSERT_TRUE(*blocked);  // The door installed real collision on its endpoint.
        expectReach(2.25f, true, true);
        expectReach(2.f, true, false);
        expectReach(2.f, false, true);
        expectReach(1.75f, false, false);

        auto expectTarget = [&](Vec2F aim, Vec2F from, float range, EntityId wanted) {
            auto selected = world.get_interactive_in_range(aim, from, range);
            ASSERT_TRUE(selected) << selected.error().what();
            EXPECT_EQ(*selected ? (*selected)->entity_id() : NULL_ENTITY_ID, wanted);
        };
        // The cursor aims at the upper, interactive space, but source range
        // is satisfied by the lower, occupied space at exactly two tiles.
        expectTarget(doorAim, source, 2.f, doorId);
        Vec2F const fartherSource(2.25f, 64.5f);
        expectTarget({0.5f, 65.5f}, fartherSource, 2.5f, rivalId);
        // A source-range failure does not retarget to the runner-up.
        expectTarget(doorAim, fartherSource, 2.5f, NULL_ENTITY_ID);

        ASSERT_NO_FATAL_FAILURE(set_interaction_collision(world, {0, 65}, CollisionKind::Block));
        expectReach(2.25f, true, false);  // Only the final tile is excluded, not this wall.
        expectReach(2.25f, false, true);
        expectTarget(doorAim, source, 2.25f, doorId);  // Selection does not test line of sight.
    });

const GameTestRegistration MOVING_COLLISION_FILTER(
    "MovementController", "MovingPlatformAcrossSeam", [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto created = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto world = *created;
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE(world->close()); });
        // Indices follow key order: reject 0 by category, accept 1, stop before 2.
        auto shapes = Json::parse(R"({
    "a":{"collision":[[-1,0],[1,0],[1,1],[-1,1]],"categoryWhitelist":["vehicle"]},
    "b":{"collision":[[-1,0],[1,0],[1,1],[-1,1]],"collisionKind":"platform","categoryWhitelist":["actor"]},
    "c":{"collision":[[-1,0],[1,0],[1,1],[-1,1]]}
  })");
        ASSERT_TRUE(shapes) << shapes.error().what();
        auto object = PhysicsObject::create(fixture.root(), unanchored_physics_config(),
                                            JsonObject{{"physicsCollisions", *shapes}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position({0, 256}));
        auto added = world->add_entity(*object);
        ASSERT_TRUE(added) << added.error().what();
        auto remove = make_scope_exit(
            [&] { EXPECT_TRUE(world->remove_entity((*object)->entity_id(), false)); });
        MovementParameters parameters;
        parameters.physicsEffectCategories = StringSet{"actor"};
        auto controller = MovementController::create(fixture.root(), parameters);
        ASSERT_TRUE(controller) << controller.error().what();
        (*controller)->init(*world);
        auto release = make_scope_exit([&] { (*controller)->uninit(); });
        std::size_t visits = 0;
        PolyF retained;
        auto scan =
            (*controller)
                ->for_each_moving_collision(RectF(2047.25f, 256, 2047.75f, 257),
                                            [&](MovingCollisionId id, CollisionKind kind,
                                                PolyF&& poly, RectF const& bounds)
                                                -> std::expected<bool, StarException> {
                                                ++visits;
                                                EXPECT_EQ(id.physicsEntityId,
                                                          (*object)->entity_id());
                                                EXPECT_EQ(id.collisionIndex, 1u);
                                                EXPECT_EQ(kind, CollisionKind::Platform);
                                                EXPECT_EQ(bounds, RectF(2047, 256, 2049, 257));
                                                retained = std::move(poly);
                                                return false;
                                            });
        ASSERT_TRUE(scan) << scan.error().what();
        EXPECT_EQ(visits, 1u);
        EXPECT_EQ(retained, (PolyF{{2047, 256}, {2049, 256}, {2049, 257}, {2047, 257}}));
    });

// Observe the production solver's protected result without making it public game API.
class ForceTestController : public MovementController {
public:
    explicit ForceTestController(Root& root) : MovementController(root) {}
    using MovementController::initialize;
    using MovementController::applied_force_region;
    using MovementController::update_force_regions;
    using MovementController::surface_velocity;
};

const GameTestRegistration MOVING_PLATFORM_DETACHMENT(
    "MovementController", "MovingPlatformLaunchMomentum", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(bool(storage), "create ephemeral platform world storage"))
            return;
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!fixture.check(bool(world), "create platform world"))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*world)->close()), "close platform world"); });
        if (!fixture.check(bool((*world)->generate_region(RectI(1008, 1008, 1040, 1040))),
                           "generate platform region"))
            return;
        if (!fixture.check(bool((*world)->set_dungeon_gravity(NO_DUNGEON_ID, 60)),
                           "set deck gravity"))
            return;
        auto shapes = Json::parse(R"({"deck":{"collision":[[-2,0],[2,0],[2,1],[-2,1]]}})");
        if (!fixture.check(bool(shapes), "parse platform shape"))
            return;
        auto deck = PhysicsObject::create(root, unanchored_physics_config(),
                                          JsonObject{{"physicsCollisions", *shapes}});
        if (!fixture.check(bool(deck) && bool((*deck)->set_tile_position({1024, 1024})) &&
                               bool((*world)->add_entity(*deck)),
                           "place deck"))
            return;
        auto remove = make_scope_exit([&] {
            fixture.check(bool((*world)->remove_entity((*deck)->entity_id(), false)),
                          "remove deck");
        });

        ForceTestController rider(root);
        MovementParameters parameters;
        parameters.collisionPoly = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        parameters.frictionEnabled = false;
        parameters.gravityEnabled = true;
        parameters.gravityMultiplier = 1;
        parameters.airBuoyancy = 1;
        parameters.liquidBuoyancy = 1;
        parameters.enableSurfaceSlopeCorrection = true;
        parameters.speedLimit = 1000;
        parameters.maxMovementPerStep = 0;
        parameters.bounceFactor = 0;
        if (!fixture.check(bool(rider.initialize(parameters)), "initialize rider"))
            return;
        rider.init(**world);
        auto release = make_scope_exit([&] { rider.uninit(); });
        rider.set_position({1024, 1025.375f});
        rider.set_velocity({0, -30});
        constexpr float DT = 1.0f / 60;
        if (!fixture.check(bool(rider.tick_master(DT)) && rider.y_position() == 1025.25f,
                           "land on moving deck"))
            return;
        if (!fixture.check(bool((*deck)->set_tile_position({1025, 1024})), "shift supporting deck"))
            return;
        rider.set_velocity({0, 30});
        if (!fixture.check(bool(rider.tick_master(DT)), "launch from translated deck"))
            return;
        fixture.check(rider.position() == Vec2F(1025, 1025.75f) &&
                          rider.velocity() == Vec2F(1 / DT, 30),
                      "launch inherits deck motion exactly once");
        fixture.check(rider.surface_velocity() == Vec2F{},
                      "detached rider has no supporting surface velocity");

        auto nextDeck = PhysicsObject::create(root, unanchored_physics_config(),
                                              JsonObject{{"physicsCollisions", *shapes}});
        if (!fixture.check(bool(nextDeck) && bool((*nextDeck)->set_tile_position({1031, 1024})) &&
                               bool((*world)->add_entity(*nextDeck)),
                           "place second deck"))
            return;
        auto removeNext = make_scope_exit([&] {
            fixture.check(bool((*world)->remove_entity((*nextDeck)->entity_id(), false)),
                          "remove second deck");
        });
        rider.set_position({1025, 1025.375f});
        rider.set_velocity({0, -30});
        if (!fixture.check(bool(rider.tick_master(DT)) && rider.y_position() == 1025.25f,
                           "land back on first deck"))
            return;
        if (!fixture.check(bool((*deck)->set_tile_position({1026, 1024})),
                           "translate first deck again"))
            return;
        rider.set_velocity({300, -7.5f});
        if (!fixture.check(bool(rider.tick_master(DT)), "cross directly to second deck"))
            return;
        if (!fixture.check(rider.position() == Vec2F(1031, 1025.25f),
                           std::format("land on second deck, got ({}, {})", rider.x_position(),
                                       rider.y_position())))
            return;
        if (!fixture.check(rider.surface_velocity() == Vec2F{},
                           "second deck must not inherit first deck velocity"))
            return;
        rider.set_velocity({0, -7.5f});
        if (!fixture.check(bool(rider.tick_master(DT)), "stay on second deck"))
            return;
        if (!fixture.check(rider.position() == Vec2F(1031, 1025.25f),
                           std::format("stay on second deck, got ({}, {})", rider.x_position(),
                                       rider.y_position())))
            return;
        auto velocityBeforePause = rider.velocity();
        if (!fixture.check(bool((*nextDeck)->set_tile_position({1032, 1024})),
                           "translate deck while paused"))
            return;
        if (!fixture.check(bool(rider.tick_master(0)),
                           "synchronize attached rider at zero timestep"))
            return;
        fixture.check(rider.position() == Vec2F(1032, 1025.25f) &&
                          rider.velocity() == velocityBeforePause,
                      std::format("paused deck: pos ({}, {}), velocity ({}, {})",
                                  rider.x_position(), rider.y_position(), rider.x_velocity(),
                                  rider.y_velocity()));
    });

const GameTestRegistration FORCE_NARROW_PHASE(
    "MovementController", "ForceRegionNarrowPhaseAndOrder", [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto config = Json::parse(R"({
    "ring":{"type":"RadialForceRegion","innerRadius":4,"outerRadius":8,"targetRadialVelocity":10,"controlForce":8,"categoryWhitelist":["ring"]},
    "cone":{"type":"RadialForceRegion","innerRadius":0,"outerRadius":8,"targetRadialVelocity":10,"controlForce":8,"categoryWhitelist":["cone"]},
    "ramp":{"type":"RadialForceRegion","innerRadius":8,"outerRadius":8,"targetRadialVelocity":10,"controlForce":8,"categoryWhitelist":["ramp"]},
    "triangle":{"type":"DirectionalForceRegion","polyRegion":[[-4,-4],[4,-4],[-4,4]],"controlForce":8,"xTargetVelocity":10,"categoryWhitelist":["triangle"]},
    "collapsed":{"type":"GradientForceRegion","rectRegion":[-4,-4,4,4],"gradient":[[0,0],[0,0.000001]],"baseTargetVelocity":8,"baseControlForce":8,"categoryWhitelist":["collapsed"]},
    "half":{"type":"DirectionalForceRegion","rectRegion":[-4,-4,2,4],"controlForce":8,"xTargetVelocity":10,"categoryWhitelist":["half"]},
    "a_gradient":{"type":"GradientForceRegion","rectRegion":[-4,-4,4,4],"gradient":[[0,0],[4,0]],"baseTargetVelocity":4,"baseControlForce":4,"categoryWhitelist":["gradient","ordered"]},
    "b_direct":{"type":"DirectionalForceRegion","rectRegion":[-4,-4,4,4],"controlForce":1,"xTargetVelocity":-2,"categoryWhitelist":["ordered"]},
    "brake":{"type":"DirectionalForceRegion","rectRegion":[-4,-4,4,4],"controlForce":2,"xTargetVelocity":0,"categoryWhitelist":["brake"]},
    "inactive":{"type":"DirectionalForceRegion","rectRegion":[-4,-4,4,4],"controlForce":0,"xTargetVelocity":8,"categoryWhitelist":["inactive"]},
    "no_axes":{"type":"DirectionalForceRegion","rectRegion":[-4,-4,4,4],"controlForce":8,"categoryWhitelist":["no_axes"]}
  })");
        ASSERT_TRUE(config) << config.error().what();
        auto object = PhysicsObject::create(fixture.root(), unanchored_physics_config(),
                                            JsonObject{{"physicsForces", *config}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position({0, 256}));
        ASSERT_TRUE((*world)->add_entity(*object));
        auto remove = make_scope_exit(
            [&] { EXPECT_TRUE((*world)->remove_entity((*object)->entity_id(), false)); });

        MovementParameters parameters;
        parameters.mass = 1;
        parameters.collisionPoly = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        ForceTestController controller(fixture.root());
        ASSERT_TRUE(controller.initialize(parameters));
        controller.init(**world);
        auto release = make_scope_exit([&] { controller.uninit(); });
        controller.set_timestep(1);
        auto sample = [&](String category, Vec2F offset, float initial, float expected,
                          bool applied) {
            SCOPED_TRACE(Star::format("{} at {} from {}", category, offset, initial));
            MovementParameters patch;
            patch.physicsEffectCategories = StringSet{std::move(category)};
            ASSERT_TRUE(controller.apply_parameters(patch));
            controller.set_position(Vec2F(0, 256) + offset);
            controller.set_velocity({initial, 0});
            auto update = controller.update_force_regions();
            ASSERT_TRUE(update) << update.error().what();
            EXPECT_EQ(controller.applied_force_region(), applied);
            EXPECT_NEAR(controller.x_velocity(), expected, 0.00001f);
            EXPECT_NEAR(controller.y_velocity(), 0, 0.00001f);
        };
        sample("ring", {-6, 0}, 0, -4, true);  // Beyond the old half-width, across the world seam.
        sample("ring", {6, 6}, 0, 0, false);   // In the bounding square, outside the circle.
        sample("ring", {8, 0}, 0, 0, false);
        sample("ring", {0, 0}, 0, 0, false);
        sample("cone", {2, 0}, 0, 6, true);
        sample("ramp", {2, 0}, 0, 2, true);
        sample("triangle", {3, 3}, 0, 0, false);  // Overlapping rectangles, disjoint polygons.
        sample("half", {2, 0}, 0, 4, true);  // Exactly half of the body's area is inside the field.
        sample("collapsed", {2, 0}, 0, 0,
               false);  // A valid local gradient collapses after world translation.
        sample("gradient", {4, 0}, 0, 0, false);  // Nonzero overlap but the gradient has faded.
        sample("gradient", {-2, 0}, 0, 6, true);
        sample("ordered", {2, 0}, 0, 1,
               true);  // Gradient brings x to 2 before the later opposing force.
        sample("brake", {1, 0}, 5, 3,
               true);  // An explicit zero target brakes; it is not a missing target.
        sample("brake", {1, 0}, 0, 0, true);  // Already at target, but still under active control.
        sample("inactive", {1, 0}, 1, 1, false);
        sample("no_axes", {1, 0}, 1, 1, false);
        sample("rejected", {1, 0}, 1, 1, false);
        for (auto const& degenerate : {PolyF(Vec2F{}), PolyF{}}) {
            MovementParameters body;
            body.collisionPoly = degenerate;
            ASSERT_TRUE(controller.apply_parameters(body));
            sample("ordered", {2, 0}, 0, 0, false);
            sample("ring", {2, 0}, 0, 4, true);
        }
    });

const GameTestRegistration FORCE_PATH_RESET(
    "MovementController", "ForceRegionResetsOnlyAnAffectedPath", [](GameTest& fixture) {
        auto storage = File::ephemeral_file(fixture.root().random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(fixture.root(), Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ASSERT_TRUE((*world)->generate_region(RectI(1008, 1008, 1040, 1040)));
        auto config = Json::parse(
            R"({"field":{"type":"RadialForceRegion","innerRadius":4,"outerRadius":8,"targetRadialVelocity":0,"controlForce":8}})");
        ASSERT_TRUE(config);
        auto object = PhysicsObject::create(fixture.root(), unanchored_physics_config(),
                                            JsonObject{{"physicsForces", *config}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position({1024, 1024}));
        ASSERT_TRUE((*world)->add_entity(*object));
        auto remove = make_scope_exit(
            [&] { EXPECT_TRUE((*world)->remove_entity((*object)->entity_id(), false)); });
        ActorMovementParameters parameters;
        parameters.gravityEnabled = false;
        parameters.flySpeed = 8;
        parameters.pathExploreRate = 1000;
        parameters.standingPoly = PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f));
        parameters.crouchingPoly = parameters.standingPoly;
        platformer_a_star::Parameters search;
        search.mustEndOnGround = false;
        for (bool inside : {false, true}) {
            auto actor = ActorMovementController::create(fixture.root(), parameters);
            ASSERT_TRUE(actor) << actor.error().what();
            (*actor)->init(**world);
            auto release = make_scope_exit([&] { (*actor)->uninit(); });
            Vec2F start(1030, inside ? 1024.25f : 1030.25f);
            (*actor)->set_position(start);
            ASSERT_TRUE((*actor)->tick_master(1.f / 60));
            auto request = (*actor)->control_path_move(start + Vec2F(3, 0), false, search);
            ASSERT_TRUE(request) << request.error().what();
            ASSERT_FALSE(request->has_value());
            ASSERT_FALSE((*actor)->pathfinding());  // The path was found and is ready to move.
            ASSERT_TRUE((*actor)->tick_master(1.f / 60));
            EXPECT_EQ((*actor)->pathfinding(),
                      inside);  // Only a narrow-phase hit discards that path.
        }
    });

}  // namespace
