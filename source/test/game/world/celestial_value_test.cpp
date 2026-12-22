import std;
import star.byte_array;
import star.celestial_coordinate;
import star.celestial_parameters;
import star.data_stream_devices;
import star.directives;
import star.list;
import star.weighted_pool;
import star.format;
import star.json;
import star.string;
import star.vector;
import star.world_parameters;
#include "gtest/gtest.h"

using namespace Star;

namespace {

TEST(CelestialCoordinate, RoundTripsEveryHierarchyInTextFilenameAndJson) {
    Vec3I const location{-17, 5, -9};
    CelestialCoordinate const system(location), planet(location, 2), moon(location, 2, 7);
    for (auto const& [coordinate, id] :
         {std::pair{CelestialCoordinate(), String("null")}, std::pair{system, String("-17:5:-9")},
          std::pair{planet, String("-17:5:-9:2")}, std::pair{moon, String("-17:5:-9:2:7")}}) {
        EXPECT_EQ(coordinate.id(), id);
        for (Json const& representation :
             {Json(id), Json(coordinate.filename()), coordinate.to_json()}) {
            auto decoded = CelestialCoordinate::create(representation);
            ASSERT_TRUE(decoded) << decoded.error().what();
            EXPECT_EQ(*decoded, coordinate);
        }
    }
    for (std::string_view text : {"", "nUlL", "0:0:0"})
        EXPECT_EQ(CelestialCoordinate::create(Json(text)), CelestialCoordinate());
    EXPECT_EQ(CelestialCoordinate::create("  -17_5::-9 2_7 "), moon);
    EXPECT_EQ(CelestialCoordinate::create("-17:5:-9:2:0"), planet);
    EXPECT_TRUE(system.is_system());
    EXPECT_TRUE(planet.is_planetary_body());
    EXPECT_TRUE(moon.is_satellite_body());
    EXPECT_EQ(system.child(2), planet);
    EXPECT_EQ(planet.child(7), moon);
    EXPECT_EQ(moon.parent(), planet);
    EXPECT_EQ(planet.parent(), system);
    EXPECT_EQ(moon.planet(), planet);
    EXPECT_EQ(moon.system(), system);
    EXPECT_EQ(system.orbit_number(), 0);
    EXPECT_EQ(moon.orbit_number(), 7);
    EXPECT_FALSE(system.parent());
    EXPECT_FALSE(system.child(0));
    EXPECT_FALSE(planet.child(-1));
    EXPECT_FALSE(moon.child(1));
    EXPECT_FALSE(CelestialCoordinate().child(1));
}

TEST(CelestialCoordinate, RejectsMalformedHierarchyAndNarrowing) {
    for (std::string_view text : {"1:2", "1:2:3:0:1", "1:2:3:-1", "1:2:3:1:-1", "1:2:3:1:2:3",
                                  "1:2:3:2147483648", "-2147483649:2:3", "5x:2:3"})
        EXPECT_FALSE(CelestialCoordinate::create(Json(text))) << text;
    for (Json const& location :
         {Json(JsonArray{1, 2}), Json(JsonArray{1, 2, 3, 4}), Json(JsonArray{1, 2147483648LL, 3}),
          Json(JsonArray{-2147483649LL, 2, 3}), Json(JsonArray{1, 2, 0.5})})
        EXPECT_FALSE(CelestialCoordinate::create(JsonObject{{"location", location}}));
    for (auto const& [planet, satellite] :
         {std::pair{0LL, 1LL}, std::pair{-1LL, 0LL}, std::pair{1LL, -1LL},
          std::pair{4294967297LL, 1LL}, std::pair{2LL, 2147483648LL}})
        EXPECT_FALSE(CelestialCoordinate::create(JsonObject{{"location", JsonArray{1, 2, 3}},
                                                            {"planet", planet},
                                                            {"satellite", satellite}}));
    EXPECT_EQ(CelestialCoordinate::create(
                  JsonObject{{"location", JsonArray{1.0, -2, 3}}, {"planet", Json()}}),
              CelestialCoordinate(Vec3I{1, -2, 3}));
    EXPECT_FALSE(celestial_integer<unsigned>(-1));
    EXPECT_FALSE(celestial_integer<std::size_t>(0x1p64));
    EXPECT_EQ(celestial_integer<unsigned>(4294967295LL), 4294967295U);
}

TEST(CelestialCoordinate, DistanceWidensBeforePlanarSubtraction) {
    auto lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
    CelestialCoordinate const first({lo, hi, 4}, 3), second({hi, lo, 6}, 2, 1);
    double span = double(hi) - lo;
    EXPECT_DOUBLE_EQ(first.distance(second), std::hypot(span, span));
    EXPECT_DOUBLE_EQ(second.distance(first), std::hypot(span, span));
    EXPECT_EQ(first.distance(CelestialCoordinate({lo, hi, lo})), 0.0);
}

TEST(CelestialCoordinate, LegacyWireBytesAndTransactionalHierarchyCheck) {
    CelestialCoordinate const moon({-1, 2, 3}, 4, 5);
    DataStreamBuffer stream;
    ASSERT_TRUE(stream.write(moon));
    constexpr std::array<unsigned char, 20> WIRE{255, 255, 255, 255, 0, 0, 0, 2, 0, 0,
                                                 0,   3,   0,   0,   0, 4, 0, 0, 0, 5};
    ASSERT_EQ(stream.size(), WIRE.size());
    for (std::size_t i = 0; i < WIRE.size(); ++i)
        EXPECT_EQ(static_cast<unsigned char>(stream.span()[i]), WIRE[i]);
    ASSERT_TRUE(stream.seek(0));
    CelestialCoordinate result;
    ASSERT_TRUE(stream.read(result));
    EXPECT_EQ(result, moon);
    // Satellite five without a planet must not replace the previous value.
    stream.span()[15] = 0;
    ASSERT_TRUE(stream.seek(0));
    EXPECT_FALSE(stream.read(result));
    EXPECT_EQ(result, moon);
}

std::expected<CelestialParameters, StarException> parameters_for(Json parameters) {
    return CelestialParameters::create(JsonObject{{"coordinate", Json()},
                                                  {"name", "sample"},
                                                  {"seed", 987654321},
                                                  {"parameters", std::move(parameters)},
                                                  {"visitableParameters", Json()}});
}

void expect_sample(std::expected<Json, StarException> const& actual, Json const& expected) {
    ASSERT_TRUE(actual) << actual.error().what();
    EXPECT_EQ(actual->type(), expected.type());
    EXPECT_EQ(*actual, expected);
}

TEST(CelestialParameters, KeepsLegacyNamedAndUnnamedSeededChoices) {
    JsonArray const range{-15, 21}, floating{1.0, 9.0};
    JsonArray const full{std::numeric_limits<std::int64_t>::min(),
                         std::numeric_limits<std::int64_t>::max()};
    auto values =
        parameters_for(JsonObject{{"range", range},
                                  {"float", floating},
                                  {"full", full},
                                  {"list", JsonArray{"a", "b", "c", "d", "e", "f", "g"}}});
    ASSERT_TRUE(values) << values.error().what();
    // Frozen old hash inputs: signed int32 mix, uint64 seed, then name bytes.
    expect_sample(values->randomize_parameter_list("list", -17), "f");
    expect_sample(values->randomize_parameter_range("range", -17), 2);
    expect_sample(values->randomize_parameter_range(range, -17, "range"), 2);
    expect_sample(values->randomize_parameter_range(range, -17), 19);
    expect_sample(values->randomize_parameter_range("float", -17), 0x1.dcab1a07c6d25p+1);
    expect_sample(values->randomize_parameter_range(floating, -17), 0x1.8e415bd6161d4p+0);
    expect_sample(values->randomize_parameter_range("full", -17), -7607046758783600576LL);
    expect_sample(values->randomize_parameter_range(full, -17), 640660950120256621LL);
    expect_sample(values->randomize_parameter_range(JsonArray{-4, -4}), -4);
    expect_sample(values->randomize_parameter_range(JsonArray{1.5, 1.5}), 1.5);
    expect_sample(values->randomize_parameter_range(JsonArray{-4, -3.75}, -17), -3);
    expect_sample(values->randomize_parameter_list("missing"), Json());
    expect_sample(values->randomize_parameter_range("missing"), Json());
}

TEST(CelestialParameters, BothRangeEntriesRejectMalformedBounds) {
    volatile std::uint64_t infinityBits = 0x7ff0000000000000ull;
    auto infinity = std::bit_cast<double>(static_cast<std::uint64_t>(infinityBits));
    int sample = 0;
    for (JsonArray const& range :
         {JsonArray{}, JsonArray{1}, JsonArray{1, 2, 3}, JsonArray{0, -1}, JsonArray{3.5, 2.5},
          JsonArray{infinity, 4.0}, JsonArray{0, -0.5},
          JsonArray{0x1p63, std::numeric_limits<std::int64_t>::max()}, JsonArray{1, "bad"}}) {
        SCOPED_TRACE(sample++);
        auto values = parameters_for(JsonObject{{"range", range}});
        ASSERT_TRUE(values) << values.error().what();
        EXPECT_FALSE(values->randomize_parameter_range("range"));
        EXPECT_FALSE(values->randomize_parameter_range(range));
    }
    auto values = parameters_for(JsonObject{{"empty", JsonArray{}}, {"scalar", true}});
    ASSERT_TRUE(values) << values.error().what();
    EXPECT_FALSE(values->randomize_parameter_range("scalar"));
    EXPECT_FALSE(values->randomize_parameter_list("scalar"));
    EXPECT_FALSE(values->randomize_parameter_list("empty"));
}

using namespace std::string_view_literals;

// Historical big-endian wire fields, with literal VLQ counts and one-byte tags.
// No DataStream writer is used to produce the reference records.
constexpr auto LEGACY_BASE_PREFIX = "\x04"
                                    "test"
                                    "\x3f\x40\0\0"          // threatLevel = 0.75
                                    "\0\0\x02\0\0\0\0\x80"  // worldSize = (512, 128)
                                    "\x3f\xa0\0\0\x01"      // gravity = 1.25, airless
                                    "\x02"
                                    "\x3f\xe0\0\0\0\0\0\0\x04"
                                    "rain"
                                    "\x40\0\0\0\0\0\0\0\x04"
                                    "snow"  // two (double weight, string) entries
                                    "\x01\x04"
                                    "cold"  // one status effect
                                    "\x01\x01\x04"
                                    "dash"  // present tech list, one entry
                                    "\x01\x01\x06"
                                    "?flipx"sv;  // present directives list, one entry
constexpr auto LEGACY_BASE_FLAGS = "\x03\x01\0\x03"sv;
constexpr auto LEGACY_MAGENTA = "\x3f\x80\0\0\0\0\0\0\x3f\x80\0\0\x3f\x80\0\0"sv;
constexpr auto LEGACY_CYAN = "\0\0\0\0\x3f\x80\0\0\x3f\x80\0\0\x3f\x80\0\0"sv;

void append_wire(ByteArray& bytes, std::string_view fragment) {
    bytes.append(std::span<char const>(fragment));
}

ByteArray legacy_world_base(std::string_view type) {
    auto bytes = ByteArray::from_string(type);
    append_wire(bytes, LEGACY_BASE_PREFIX);
    append_wire(bytes, LEGACY_BASE_FLAGS);
    return bytes;
}

ByteArray legacy_asteroids_wire() {
    auto bytes = legacy_world_base("\x01"sv);
    append_wire(bytes, "\0\0\0\x60\xff\xff\xff\xfe"  // asteroid top = 96, bottom = -2
                       "\x40\x80\0\0\x04"
                       "dust"sv);  // blendSize = 4
    append_wire(bytes, LEGACY_MAGENTA);
    return bytes;
}

ByteArray legacy_floating_dungeon_wire() {
    auto bytes = legacy_world_base("\x02"sv);
    append_wire(bytes, "\0\0\0\x10\0\0\0\x30\xff\xff\xff\xf8"  // heights = 16, 48, -8
                       "\x05"
                       "tower"
                       "\x01\x04"
                       "moss"sv);
    append_wire(bytes, LEGACY_CYAN);
    append_wire(bytes, "\x01\x03"
                       "day"
                       "\0\0\x01\x04"
                       "wind"sv);
    return bytes;
}

ByteArray legacy_terrestrial_wire(bool includeSubRegions = true) {
    auto bytes = legacy_world_base("\0"sv);
    append_wire(bytes, "\x04"
                       "loam"
                       "\xff\x04"
                       "tiny"
                       "\x3f\0\0\0"sv);
    append_wire(bytes, LEGACY_MAGENTA);
    bytes.resize(bytes.size() + 12 * LEGACY_MAGENTA.size(), '\0');  // remaining sky RGBA floats
    append_wire(bytes, "\x42\x80\0\0\x41\0\0\0"                     // dayLength = 64, blendSize = 8
                       "\x03\x01\x05\x04"
                       "wind"sv);  // JSON true, then JSON string

    auto appendPlainLayer = [&](std::string_view heights) {
        append_wire(bytes, heights);
        constexpr std::size_t EMPTY_REGION_BYTES = 7 + 1 + 4 + 1 + 4 + 2;
        // Empty dungeons, zero x variance, two empty regions, empty secondary
        // lists, and four zero floats.
        bytes.resize(bytes.size() + 1 + 4 + 2 * EMPTY_REGION_BYTES + 2 + 16, '\0');
    };
    auto appendRegion = [&](std::string_view biome) {
        append_wire(bytes, biome);  // biome length is included in the fragment
        append_wire(bytes, "\x01"
                           "b"
                           "\x01"
                           "f"
                           "\x01"
                           "g"
                           "\x01"
                           "o"
                           "\x01"
                           "p"
                           "\x01"
                           "s"
                           "\xff\x3f\0\0\0\0\xff\xff\xff\xfd\x01\0"sv);
    };
    appendPlainLayer("\0\0\0\x50\0\0\0\x60"sv);  // space
    appendPlainLayer("\0\0\0\x40\0\0\0\x50"sv);  // atmosphere
    append_wire(bytes, "\0\0\0\x12\0\0\0\x1e\x01\x05"
                       "vault"
                       "\0\0\0\x09"sv);
    appendRegion("\x05"
                 "stone"sv);
    appendRegion("\x04"
                 "sand"sv);
    append_wire(bytes, "\x01"sv);
    appendRegion("\x04"
                 "moss"sv);
    if (includeSubRegions) {
        append_wire(bytes, "\x02"sv);
        appendRegion("\x03"
                     "ash"sv);
        appendRegion("\x04"
                     "silt"sv);
    } else {
        append_wire(bytes, "\0"sv);
    }
    append_wire(bytes, "\x3e\0\0\0\x3e\x80\0\0\x3e\xc0\0\0\x3f\0\0\0"sv);
    appendPlainLayer("\0\0\0\x0c\0\0\0\x12"sv);  // subsurface
    append_wire(bytes, "\x01"sv);
    appendPlainLayer("\0\0\0\x04\0\0\0\x0c"sv);  // underground
    appendPlainLayer("\0\0\0\0\0\0\0\x04"sv);    // core
    return bytes;
}

void expect_legacy_world(ByteArray const& wire, WorldParametersType type,
                         JsonObject const& fields) {
    auto decoded = net_load_visitable_world_parameters(wire.span());
    ASSERT_TRUE(decoded) << decoded.error().what();
    ASSERT_TRUE(*decoded);
    EXPECT_EQ((*decoded)->type(), type);

    auto stored = disk_store_visitable_world_parameters(*decoded);
    ASSERT_TRUE(stored) << stored.error().what();
    for (auto const& [field, value] : fields) {
        SCOPED_TRACE(field.utf8());
        expect_sample(stored->query(field), value);
    }
    expect_sample(stored->get("typeName"), "test");
    expect_sample(stored->get("threatLevel"), 0.75);
    expect_sample(stored->get("worldSize"), JsonArray{512, 128});
    expect_sample(stored->get("gravity"), 1.25);
    expect_sample(stored->get("airless"), true);
    expect_sample(stored->get("weatherPool"),
                  JsonArray{JsonObject{{"weight", 0.5}, {"item", "rain"}},
                            JsonObject{{"weight", 2.0}, {"item", "snow"}}});
    expect_sample(stored->get("environmentStatusEffects"), JsonArray{"cold"});
    expect_sample(stored->get("overrideTech"), JsonArray{"dash"});
    expect_sample(stored->get("globalDirectives"), JsonArray{"?flipx"});
    expect_sample(stored->get("beamUpRule"), "AnywhereWithWarning");
    expect_sample(stored->get("disableDeathDrops"), true);
    expect_sample(stored->get("terraformed"), false);
    expect_sample(stored->get("worldEdgeForceRegions"), "TopAndBottom");

    auto encoded = net_store_visitable_world_parameters(*decoded);
    ASSERT_TRUE(encoded) << encoded.error().what();
    EXPECT_EQ(*encoded, wire);

    auto withTail = wire;
    append_wire(withTail, "\xff\0"sv);
    auto decodedWithTail = net_load_visitable_world_parameters(withTail.span());
    ASSERT_TRUE(decodedWithTail) << decodedWithTail.error().what();
    EXPECT_EQ(disk_store_visitable_world_parameters(*decodedWithTail), *stored);

    for (std::size_t size = 1; size < wire.size(); ++size) {
        SCOPED_TRACE(size);
        EXPECT_FALSE(net_load_visitable_world_parameters(wire.span().first(size)));
    }
}

TEST(VisitableWorldParameters, HistoricalWireRecordsPreserveDataAndAllowTailBytes) {
    expect_legacy_world(legacy_asteroids_wire(), WorldParametersType::AsteroidsWorldParameters,
                        {{"asteroidTopLevel", 96},
                         {"asteroidBottomLevel", -2},
                         {"blendSize", 4.0},
                         {"asteroidBiome", "dust"},
                         {"ambientLightLevel", JsonArray{255, 0, 255}}});
    expect_legacy_world(legacy_floating_dungeon_wire(),
                        WorldParametersType::FloatingDungeonWorldParameters,
                        {{"dungeonBaseHeight", 16},
                         {"dungeonSurfaceHeight", 48},
                         {"dungeonUndergroundLevel", -8},
                         {"primaryDungeon", "tower"},
                         {"biome", "moss"},
                         {"ambientLightLevel", JsonArray{0, 255, 255}},
                         {"dayMusicTrack", "day"},
                         {"nightMusicTrack", Json()},
                         {"dayAmbientNoises", Json()},
                         {"nightAmbientNoises", "wind"}});
    expect_legacy_world(legacy_terrestrial_wire(), WorldParametersType::TerrestrialWorldParameters,
                        {{"primaryBiome", "loam"},
                         {"surfaceLiquid", 255},
                         {"sizeName", "tiny"},
                         {"hueShift", 0.5},
                         {"skyColoring.mainColor", JsonArray{255, 0, 255}},
                         {"dayLength", 64.0},
                         {"blendSize", 8.0},
                         {"blockNoise", true},
                         {"blendNoise", "wind"},
                         {"spaceLayer.layerMinHeight", 80},
                         {"atmosphereLayer.layerMinHeight", 64},
                         {"surfaceLayer.layerMinHeight", 18},
                         {"surfaceLayer.layerBaseHeight", 30},
                         {"surfaceLayer.dungeons", JsonArray{"vault"}},
                         {"surfaceLayer.dungeonXVariance", 9},
                         {"surfaceLayer.primaryRegion", JsonObject{{"biome", "stone"},
                                                                   {"blockSelector", "b"},
                                                                   {"fgCaveSelector", "f"},
                                                                   {"bgCaveSelector", "g"},
                                                                   {"fgOreSelector", "o"},
                                                                   {"bgOreSelector", "p"},
                                                                   {"subBlockSelector", "s"},
                                                                   {"caveLiquid", 255},
                                                                   {"caveLiquidSeedDensity", 0.5},
                                                                   {"oceanLiquid", 0},
                                                                   {"oceanLiquidLevel", -3},
                                                                   {"encloseLiquids", true},
                                                                   {"fillMicrodungeons", false}}},
                         {"surfaceLayer.primarySubRegion.biome", "sand"},
                         {"surfaceLayer.secondaryRegions[0].biome", "moss"},
                         {"surfaceLayer.secondarySubRegions[0].biome", "ash"},
                         {"surfaceLayer.secondarySubRegions[1].biome", "silt"},
                         {"surfaceLayer.secondaryRegionSizeRange", JsonArray{0.125, 0.25}},
                         {"surfaceLayer.subRegionSizeRange", JsonArray{0.375, 0.5}},
                         {"subsurfaceLayer.layerMinHeight", 12},
                         {"undergroundLayers[0].layerMinHeight", 4},
                         {"coreLayer.layerBaseHeight", 4}});
}

TEST(VisitableWorldParameters, EmptyRecordsAreDistinctFromUnknownTypes) {
    auto emptyWire = net_load_visitable_world_parameters({});
    ASSERT_TRUE(emptyWire);
    EXPECT_FALSE(*emptyWire);
    EXPECT_EQ(net_store_visitable_world_parameters({}), ByteArray{});
    auto emptyDisk = disk_load_visitable_world_parameters(Json());
    ASSERT_TRUE(emptyDisk);
    EXPECT_FALSE(*emptyDisk);
    EXPECT_EQ(disk_store_visitable_world_parameters({}), Json());

    auto unknownWire = legacy_world_base("\xff"sv);
    EXPECT_FALSE(net_load_visitable_world_parameters(unknownWire.span()));
    EXPECT_FALSE(disk_load_visitable_world_parameters(JsonObject{{"type", "UnknownWorld"}}));
}

TEST(VisitableWorldParameters, RejectsUnknownInnerEnumsBeforeReadingLaterFields) {
    constexpr std::size_t BEAM_OFFSET = 1 + LEGACY_BASE_PREFIX.size();
    constexpr std::size_t EDGE_OFFSET = BEAM_OFFSET + LEGACY_BASE_FLAGS.size() - 1;
    for (auto const& [offset, field] : {std::pair{BEAM_OFFSET, "beamUpRule"sv},
                                        std::pair{EDGE_OFFSET, "worldEdgeForceRegions"sv}}) {
        SCOPED_TRACE(field);
        auto wire = legacy_floating_dungeon_wire();
        wire[offset] = '\x04';
        auto full = net_load_visitable_world_parameters(wire.span());
        ASSERT_FALSE(full);
        EXPECT_NE(std::string_view(full.error().what()).find(field), std::string_view::npos);

        auto truncated = net_load_visitable_world_parameters(wire.span().first(offset + 1));
        ASSERT_FALSE(truncated);
        EXPECT_EQ(std::string_view(truncated.error().what()), full.error().what());
    }
}

std::expected<Json, StarException> legacy_terrestrial_disk() {
    auto wire = legacy_terrestrial_wire();
    return net_load_visitable_world_parameters(wire.span()).and_then([](auto const& world) {
        return disk_store_visitable_world_parameters(world);
    });
}

TEST(VisitableWorldParameters, LoadingAgainResetsMissingAndNullFieldsButKeepsEmptyTech) {
    AsteroidsWorldParameters world;
    Json populated = JsonObject{{"worldSize", JsonArray{512, 128}},
                                {"threatLevel", 0.75},
                                {"gravity", 1.25},
                                {"weatherPool", JsonArray{JsonArray{2, "snow"}}},
                                {"environmentStatusEffects", JsonArray{"cold"}},
                                {"overrideTech", JsonArray{"dash"}},
                                {"globalDirectives", JsonArray{"?flipx"}},
                                {"beamUpRule", "Anywhere"},
                                {"worldEdgeForceRegions", "Top"}};
    ASSERT_TRUE(world.load(populated));
    ASSERT_EQ(world.weatherPool.size(), 1u);
    EXPECT_EQ(world.weatherPool.items().front().second, String("snow"));
    ASSERT_TRUE(world.overrideTech);
    ASSERT_TRUE(world.globalDirectives);
    EXPECT_EQ(world.beamUpRule, BeamUpRule::Anywhere);
    EXPECT_EQ(world.worldEdgeForceRegions, WorldEdgeForceRegionType::Top);

    Json sparse = JsonObject{{"worldSize", JsonArray{256, 64}}, {"threatLevel", 2},
                             {"weatherPool", Json()},           {"gravity", Json()},
                             {"overrideTech", JsonArray{}},     {"beamUpRule", Json()}};
    ASSERT_TRUE(world.load(sparse));
    EXPECT_EQ(world.worldSize, Vec2U(256, 64));
    EXPECT_EQ(world.gravity, 1.0f);
    EXPECT_TRUE(world.environmentStatusEffects.empty());
    EXPECT_EQ(world.weatherPool.size(), 0u);
    ASSERT_TRUE(world.overrideTech);
    EXPECT_TRUE(world.overrideTech->empty());
    EXPECT_FALSE(world.globalDirectives);
    EXPECT_EQ(world.beamUpRule, BeamUpRule::Surface);
    EXPECT_EQ(world.worldEdgeForceRegions, WorldEdgeForceRegionType::None);

    auto invalid = populated.set_all(
        {{"beamUpRule", "invalid"}, {"overrideTech", Json()}, {"disableDeathDrops", true}});
    ASSERT_TRUE(invalid);
    EXPECT_FALSE(world.load(*invalid));
    EXPECT_FALSE(world.overrideTech);
    EXPECT_EQ(world.beamUpRule, BeamUpRule::Surface);
    EXPECT_FALSE(world.disableDeathDrops);
    EXPECT_EQ(world.worldEdgeForceRegions, WorldEdgeForceRegionType::None);
}

TEST(VisitableWorldParameters, SecondaryRegionListsPreserveSurplusAndRejectShortPairs) {
    auto shortWire = legacy_terrestrial_wire(false);
    EXPECT_FALSE(net_load_visitable_world_parameters(shortWire.span()));

    auto disk = legacy_terrestrial_disk();
    ASSERT_TRUE(disk) << disk.error().what();
    auto subRegions = disk->query<JsonArray>("surfaceLayer.secondarySubRegions");
    ASSERT_TRUE(subRegions) << subRegions.error().what();
    ASSERT_EQ(subRegions->size(), 2u);
    auto tooShort = disk->set_path("surfaceLayer.secondarySubRegions", JsonArray{});
    ASSERT_TRUE(tooShort) << tooShort.error().what();
    auto rejected = disk_load_visitable_world_parameters(*tooShort);
    ASSERT_FALSE(rejected);
    ASSERT_TRUE(rejected.error().diagnostic_summary()->json);
    EXPECT_EQ(rejected.error().diagnostic_summary()->json->path(), "surfaceLayer");

    auto exact = disk->set_path("surfaceLayer.secondarySubRegions", JsonArray{(*subRegions)[0]});
    ASSERT_TRUE(exact) << exact.error().what();
    for (Json const& valid : {*disk, *exact}) {
        auto loaded = disk_load_visitable_world_parameters(valid);
        ASSERT_TRUE(loaded) << loaded.error().what();
        auto restored = disk_store_visitable_world_parameters(*loaded);
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(*restored, valid);
    }
}

TEST(VisitableWorldParameters, TerrestrialDiskListsMustBePresentAndContainValidEntries) {
    auto disk = legacy_terrestrial_disk();
    ASSERT_TRUE(disk) << disk.error().what();
    for (String const& field :
         {String("undergroundLayers"), String("surfaceLayer.secondaryRegions"),
          String("surfaceLayer.secondarySubRegions")}) {
        SCOPED_TRACE(field.utf8());
        auto missing = disk->erase_path(field);
        ASSERT_TRUE(missing) << missing.error().what();
        EXPECT_FALSE(disk_load_visitable_world_parameters(*missing));
        for (Json const& invalid : {Json(), Json(false), Json(JsonArray{false})}) {
            auto changed = disk->set_path(field, invalid);
            ASSERT_TRUE(changed) << changed.error().what();
            EXPECT_FALSE(disk_load_visitable_world_parameters(*changed));
        }
    }
}

TEST(VisitableWorldParameters, TerrestrialLiquidIdsCannotWrapOnDiskLoad) {
    auto disk = legacy_terrestrial_disk();
    ASSERT_TRUE(disk) << disk.error().what();
    for (String const& field :
         {String("surfaceLiquid"), String("surfaceLayer.primaryRegion.caveLiquid"),
          String("surfaceLayer.primaryRegion.oceanLiquid")}) {
        SCOPED_TRACE(field.utf8());
        for (int invalid : {-1, 256}) {
            auto changed = disk->set_path(field, invalid);
            ASSERT_TRUE(changed) << changed.error().what();
            auto rejected = disk_load_visitable_world_parameters(*changed);
            ASSERT_FALSE(rejected);
            ASSERT_TRUE(rejected.error().diagnostic_summary()->json);
            EXPECT_EQ(rejected.error().diagnostic_summary()->json->path(), field.utf8());
        }
        for (int valid : {0, 255}) {
            auto changed = disk->set_path(field, valid);
            ASSERT_TRUE(changed) << changed.error().what();
            auto loaded = disk_load_visitable_world_parameters(*changed);
            ASSERT_TRUE(loaded) << loaded.error().what();
            auto restored = disk_store_visitable_world_parameters(*loaded);
            ASSERT_TRUE(restored) << restored.error().what();
            expect_sample(restored->query(field), valid);
        }
    }
}

TEST(VisitableWorldParameters, TerrestrialCopyAssignmentCopiesBaseAndDerivedData) {
    auto disk = legacy_terrestrial_disk();
    ASSERT_TRUE(disk) << disk.error().what();
    auto source = TerrestrialWorldParameters::create(*disk);
    ASSERT_TRUE(source) << source.error().what();
    auto destination = std::make_shared<TerrestrialWorldParameters>();
    destination->typeName = "old";
    *destination = **source;
    auto assigned = disk_store_visitable_world_parameters(destination);
    ASSERT_TRUE(assigned) << assigned.error().what();
    EXPECT_EQ(*assigned, *disk);
}

}  // namespace
