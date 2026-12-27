import std;
import star.byte_array;
import star.color;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.either;
import star.json;
import star.list;
import star.sky_parameters;
import star.sky_render_data;
import star.sky_types;
import star.static_random;
import star.string;
import star.test_check;
import star.vector;
import star.world_parameters;

#include "gtest/gtest.h"

using namespace Star;

TEST(SkyPresentationTest, SkyColorPairsReadOnlyTheFirstTwoEntries) {
    auto const base = SkyColoring{}.to_json();
    Json const red = JsonArray{255, 0, 0};
    Json const blue = JsonArray{0, 0, 255};
    auto extended = base.set("dayColors", JsonArray{red, blue, false});
    auto truncated = base.set("dayColors", JsonArray{red});
    ASSERT_TRUE(extended && truncated);
    auto sky = SkyColoring::create(*extended);
    ASSERT_TRUE(sky);
    EXPECT_EQ(sky->dayColors.first, Color::rgb(255, 0, 0));
    EXPECT_EQ(sky->dayColors.second, Color::rgb(0, 0, 255));
    EXPECT_FALSE(SkyColoring::create(*truncated));
}

TEST(SkyPresentationTest, ChangingWorldKindDropsOnlyTerrestrialFields) {
    auto earth = std::make_shared<TerrestrialWorldParameters>();
    earth->dayLength = 111;
    earth->spaceLayer.layerMinHeight = 256;
    earth->atmosphereLayer.layerMinHeight = 128;
    SkyParameters original;
    original.seed = 912;
    original.settings = JsonObject{{"tag", 123}};
    original.horizonImages.emplace_back("west", "east");
    original.read_visitable_parameters(earth);
    if (!test_check(original.dayLength == 111 && original.spaceLevel == 256 &&
                        original.surfaceLevel == 128,
                    "terrestrial sky has an explicit day and both atmosphere levels"))
        return;
    auto asteroids = std::make_shared<AsteroidsWorldParameters>();
    asteroids->ambientLightLevel = Color::rgba(20, 40, 60, 255);
    auto dungeon = std::make_shared<FloatingDungeonWorldParameters>();
    dungeon->ambientLightLevel = Color::rgba(80, 100, 120, 255);
    auto checkBarren = [&](std::shared_ptr<VisitableWorldParameters const> const& world,
                           Color expectedLight) {
        SkyParameters derived(original, world);
        auto light = derived.skyColoring.maybe_right_ref();
        test_check(!derived.dayLength && !derived.spaceLevel && !derived.surfaceLevel &&
                       derived.skyType == SkyType::Barren && !derived.horizonClouds && light &&
                       light->get() == expectedLight,
                   "barren sky uses only the new world's ambient light");
        test_check(derived.seed == original.seed && derived.settings == original.settings &&
                       derived.horizonImages == original.horizonImages,
                   "derivation retains independent sky fields");
    };
    checkBarren(asteroids, asteroids->ambientLightLevel);
    checkBarren(dungeon, dungeon->ambientLightLevel);
    checkBarren({}, Color::PALETTE_BLACK);
}

TEST(SkyParametersTest, StandaloneWireMatchesLegacyPairBodies) {
    using LegacySkyBody = std::pair<List<std::pair<String, float>>, Vec2F>;
    std::optional<LegacySkyBody> const legacyPlanet =
        LegacySkyBody{{{"planet", 1.25f}, {"clouds", 0.75f}}, Vec2F(0.5f, 0.25f)};
    List<LegacySkyBody> const legacyMoons = {LegacySkyBody{{{"first", 2.0f}, {"glow", 0.5f}},
                                                           Vec2F(-0.25f, 0.75f)},
                                             LegacySkyBody{{{"second", 0.25f}},
                                                           Vec2F(0.125f, -0.5f)}};
    SkyParameters parameters;
    parameters.seed = 635;
    parameters.dayLength = 123;
    parameters.nearbyPlanet = SkyBody{legacyPlanet->first, legacyPlanet->second};
    for (auto const& [layers, position] : legacyMoons)
        parameters.nearbyMoons.push_back({layers, position});
    parameters.horizonImages.emplace_back("west", "east");
    parameters.horizonClouds = false;
    parameters.skyType = SkyType::Atmospheric;
    parameters.spaceLevel = 1200;
    parameters.surfaceLevel = 700;
    parameters.sunType = "sun";
    parameters.settings = JsonObject{{"tag", 35}};

    for (unsigned version : {2u, 3u}) {
        DataStreamBuffer legacy;
        legacy.set_stream_compatibility_version(version);
        auto fields = legacy << parameters.seed << parameters.dayLength << legacyPlanet
                             << legacyMoons << parameters.horizonImages << parameters.horizonClouds
                             << parameters.skyType << parameters.skyColoring
                             << parameters.spaceLevel << parameters.surfaceLevel
                             << parameters.sunType;
        if (!test_check(bool(fields), "write legacy fields and pair bodies"))
            return;
        if (version >= 3 &&
            !test_check(bool(legacy << parameters.settings), "write legacy v3 settings"))
            return;

        DataStreamBuffer actual;
        actual.set_stream_compatibility_version(version);
        if (!test_check(bool(parameters.write(actual)), "write standalone sky parameters"))
            return;
        test_check(actual.data() == legacy.data(),
                   "standalone wire bytes match the legacy pair layout");

        DataStreamReader reader(legacy.span());
        reader.set_stream_compatibility_version(version);
        SkyParameters decoded;
        if (!test_check(bool(decoded.read(reader)), "read legacy standalone sky parameters"))
            return;
        test_check(decoded.seed == parameters.seed, "decoded seed matches");
        if (!test_check(decoded.nearbyPlanet.has_value(), "decoded planet is present"))
            return;
        test_check(decoded.nearbyPlanet->layers == legacyPlanet->first,
                   "decoded planet layers match in order");
        test_check(decoded.nearbyPlanet->position == legacyPlanet->second,
                   "decoded planet position matches");
        if (!test_check(decoded.nearbyMoons.size() == legacyMoons.size(),
                        "decoded moon count matches"))
            return;
        for (std::size_t i = 0; i < legacyMoons.size(); ++i) {
            test_check(decoded.nearbyMoons[i].layers == legacyMoons[i].first,
                       "decoded moon layers match in order");
            test_check(decoded.nearbyMoons[i].position == legacyMoons[i].second,
                       "decoded moon position matches");
        }
        test_check(decoded.settings == (version >= 3 ? parameters.settings : Json(JsonObject{})),
                   "only v3 and newer store settings");
        auto done = reader.at_end();
        if (!test_check(bool(done), "check the legacy stream boundary"))
            return;
        test_check(*done, "legacy record was consumed in full");
    }
}

TEST(SkyParametersTest, JsonBodiesPreservePositionPriorityAndOptionalArrays) {
    for (Json const& config : {Json{}, Json(JsonObject{{"seed", 101}}),
                               Json(JsonObject{{"seed", 101},
                                               {"planet", Json{}},
                                               {"satellites", Json{}},
                                               {"horizonImages", Json{}}})}) {
        auto sky = SkyParameters::create(config);
        if (!test_check(bool(sky), "null or omitted optional bodies and arrays decode"))
            return;
        test_check(!sky->nearbyPlanet, "null or omitted planet is absent");
        test_check(sky->nearbyMoons.empty(), "null or omitted satellites are empty");
        test_check(sky->horizonImages.empty(), "null or omitted horizon images are empty");
    }

    std::uint64_t const skySeed = 101;
    std::uint64_t const moonSeed = 37;
    JsonArray const planetLayers = {JsonObject{{"image", "planet"}, {"scale", 1.25}},
                                    JsonObject{{"image", "clouds"}, {"scale", 0.75}}};
    JsonArray const horizons = {JsonObject{{"left", "west"}, {"right", "east"}}};
    Json const coloring = SkyColoring{}.to_json();
    auto sky = SkyParameters::create(
        JsonObject{{"seed", skySeed},
                   {"planet", JsonObject{{"pos", JsonArray{0.25, 0.75}},
                                         {"seed", false},
                                         {"layers", planetLayers}}},
                   {"satellites", JsonArray{JsonObject{{"pos", Json{}},
                                                       {"seed", moonSeed},
                                                       {"layers", JsonArray{}}},
                                            JsonObject{{"layers", JsonArray{}}}}},
                   {"horizonImages", horizons},
                   {"skyColoring", coloring},
                   {"ambientLightLevel", false}});
    if (!test_check(bool(sky),
                    "explicit position and coloring take precedence over invalid fallbacks"))
        return;
    if (!test_check(sky->nearbyPlanet.has_value(), "planet is present"))
        return;
    test_check(sky->nearbyPlanet->position == Vec2F(0.25f, 0.75f),
               "explicit planet position matches");
    test_check(sky->nearbyPlanet->layers ==
                   List<std::pair<String, float>>{{"planet", 1.25f}, {"clouds", 0.75f}},
               "planet layers and scales match in order");
    Vec2F const seededPosition(static_random_float(skySeed, moonSeed, "x"),
                               static_random_float(skySeed, moonSeed, "y"));
    if (!test_check(sky->nearbyMoons.size() == 2u, "both satellites decode"))
        return;
    test_check(sky->nearbyMoons[0].position == seededPosition, "null position falls back to seed");
    test_check(sky->nearbyMoons[1].position == Vec2F(),
               "omitted position and seed default to zero");
    test_check(sky->horizonImages == List<std::pair<String, String>>{{"west", "east"}},
               "horizon images match");

    auto encoded = sky->to_json();
    if (!test_check(bool(encoded), "encode decoded sky parameters as JSON"))
        return;
    auto planet = encoded->get("planet");
    if (!test_check(bool(planet), "encoded planet is present"))
        return;
    test_check(*planet ==
                   Json(JsonObject{{"layers", planetLayers}, {"pos", JsonArray{0.25, 0.75}}}),
               "planet JSON stores ordered layers and explicit position");
    auto moons = encoded->get("satellites");
    if (!test_check(bool(moons), "encoded satellites are present"))
        return;
    test_check(*moons ==
                   Json(JsonArray{JsonObject{{"layers", JsonArray{}},
                                             {"pos",
                                              JsonArray{seededPosition[0], seededPosition[1]}}},
                                  JsonObject{{"layers", JsonArray{}}, {"pos", JsonArray{0, 0}}}}),
               "satellite JSON stores resolved positions in order");
    auto encodedColoring = encoded->get("skyColoring");
    if (!test_check(bool(encodedColoring), "encoded coloring is present"))
        return;
    test_check(*encodedColoring == coloring, "preferred sky coloring is preserved");

    for (auto const& key : StringList{"planet", "satellites", "horizonImages"})
        test_check(!SkyParameters::create(JsonObject{{"seed", skySeed}, {key, false}}),
                   "reject a non-null malformed optional field");
    test_check(!SkyParameters::create(
                   JsonObject{{"seed", skySeed}, {"satellites", JsonArray{Json{}}}}),
               "reject a null satellite within the array");
    test_check(!SkyParameters::create(
                   JsonObject{{"seed", skySeed}, {"horizonImages", JsonArray{false}}}),
               "reject a malformed horizon entry");
    test_check(!SkyParameters::create(JsonObject{{"seed", skySeed}, {"planet", JsonObject{}}}),
               "reject a planet without layers");
    for (Json const& badLayers : {Json{}, Json(false), Json(JsonArray{false})})
        test_check(!SkyParameters::create(
                       JsonObject{{"seed", skySeed},
                                  {"planet", JsonObject{{"layers", badLayers}}}}),
                   "reject null or malformed layers");
    test_check(!SkyParameters::create(JsonObject{{"seed", skySeed},
                                                 {"planet", JsonObject{{"pos", JsonArray{0}},
                                                                       {"seed", moonSeed},
                                                                       {"layers", JsonArray{}}}}}),
               "reject malformed explicit position instead of falling back to a valid seed");
}

TEST(SkyPresentationTest, ReadsAndWritesLegacySnapshotFieldOrder) {
    using LegacySkyBody = std::pair<List<std::pair<String, float>>, Vec2F>;
    auto definition = std::make_shared<SkyRenderDefinition>();
    definition->settings = JsonObject{{"tag", 17}};
    auto& p = definition->parameters;
    p.seed = 0xabcde;
    p.settings = JsonObject{{"tag", 34}};
    p.dayLength = 123;
    p.horizonImages.emplace_back("left", "right");
    p.sunType = "sun";
    definition->starFrames = 3;
    definition->starList = {"star"};
    definition->hyperStarList = {"hyper"};
    SkyRenderData sample{};
    sample.definition = definition;
    sample.type = SkyType::Warp;
    sample.dayLevel = 0.4f;
    sample.skyAlpha = 0.75f;
    sample.dayLength = 123;
    sample.timeOfDay = 13;
    sample.epochTime = 1981;
    sample.starOffset = {1, 2};
    sample.starRotation = 3;
    sample.worldOffset = {4, 5};
    sample.worldRotation = 6;
    sample.orbitAngle = 7;
    sample.environmentLight = Color::rgba(11, 12, 13, 14);
    sample.mainSkyColor = Color::rgba(21, 22, 23, 24);
    sample.topRectColor = Color::rgba(31, 32, 33, 34);
    sample.bottomRectColor = Color::rgba(41, 42, 43, 44);
    sample.flashColor = Color::rgba(51, 52, 53, 54);
    for (auto version : {2u, 3u}) {
        DataStreamBuffer legacy, actual;
        legacy.set_stream_compatibility_version(version);
        actual.set_stream_compatibility_version(version);
        auto fields = legacy << definition->settings << p.seed << p.dayLength
                             << std::optional<LegacySkyBody>{} << List<LegacySkyBody>{}
                             << p.horizonImages << p.horizonClouds << p.skyType << p.skyColoring
                             << p.spaceLevel << p.surfaceLevel << p.sunType;
        if (version >= 3)
            fields = fields << p.settings;
        fields = fields << sample.type << sample.dayLevel << sample.skyAlpha << sample.dayLength
                        << sample.timeOfDay << sample.epochTime << sample.starOffset
                        << sample.starRotation << sample.worldOffset << sample.worldRotation
                        << sample.orbitAngle;
        if (!test_check(fields && legacy.write_vlq_s(3), "encode the original snapshot prefix"))
            return;
        auto tail = legacy << definition->starList << definition->hyperStarList
                           << sample.environmentLight << sample.mainSkyColor << sample.topRectColor
                           << sample.bottomRectColor << sample.flashColor;
        if (!test_check(tail && (actual << sample) && actual.data() == legacy.data(),
                        "snapshot must match legacy bytes"))
            return;
        DataStreamReader input(legacy.span());
        input.set_stream_compatibility_version(version);
        SkyRenderData decoded{};
        if (!test_check(bool(input >> decoded), "read the legacy snapshot"))
            return;
        if (!test_check(decoded.star_types() == definition->hyperStarList &&
                            decoded.definition->parameters.seed == p.seed &&
                            decoded.definition->parameters.settings ==
                                (version >= 3 ? p.settings : Json(JsonObject{})) &&
                            decoded.flashColor == sample.flashColor,
                        "versioned parameters, warp list and color survive"))
            return;
        DataStreamReader truncated(legacy.span().first(legacy.size() - 1));
        truncated.set_stream_compatibility_version(version);
        auto retained = decoded.definition;
        decoded.worldRotation = -19;
        test_check(!(truncated >> decoded) && decoded.definition == retained &&
                       decoded.worldRotation == -19,
                   "a truncated color must not replace the active snapshot");
    }
}
