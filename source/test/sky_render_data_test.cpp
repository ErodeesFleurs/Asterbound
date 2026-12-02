import std;
import star.byte_array;
import star.color;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.either;
import star.game_test;
import star.json;
import star.list;
import star.sky;
import star.sky_parameters;
import star.sky_render_data;
import star.sky_types;
import star.string;
import star.vector;

using namespace Star;

namespace {
using LegacySkyBody = std::pair<List<std::pair<String, float>>, Vec2F>;

const GameTestRegistration
    sky_wire("SkyPresentationTest", "ReadsAndWritesLegacySnapshotFieldOrder", [](GameTest& test) {
        auto definition = std::make_shared<SkyRenderDefinition>();
        definition->settings = JsonObject{{"tag", 17}};
        auto& p = definition->parameters;
        p.seed = 0xabcde;
        p.settings = JsonObject{{"tag", 34}};
        p.day_length = 123;
        p.horizon_images.emplace_back("left", "right");
        p.sun_type = "sun";
        definition->star_frames = 3;
        definition->star_list = {"star"};
        definition->hyper_star_list = {"hyper"};
        SkyRenderData sample{};
        sample.definition = definition;
        sample.type = SkyType::Warp;
        sample.day_level = 0.4f;
        sample.sky_alpha = 0.75f;
        sample.day_length = 123;
        sample.time_of_day = 13;
        sample.epoch_time = 1981;
        sample.star_offset = {1, 2};
        sample.star_rotation = 3;
        sample.world_offset = {4, 5};
        sample.world_rotation = 6;
        sample.orbit_angle = 7;
        sample.environment_light = Color::rgba(11, 12, 13, 14);
        sample.main_sky_color = Color::rgba(21, 22, 23, 24);
        sample.top_rect_color = Color::rgba(31, 32, 33, 34);
        sample.bottom_rect_color = Color::rgba(41, 42, 43, 44);
        sample.flash_color = Color::rgba(51, 52, 53, 54);
        for (auto version : {2u, 3u}) {
            DataStreamBuffer legacy, actual;
            legacy.set_stream_compatibility_version(version);
            actual.set_stream_compatibility_version(version);
            auto fields = legacy << definition->settings << p.seed << p.day_length
                                 << std::optional<LegacySkyBody>{} << List<LegacySkyBody>{}
                                 << p.horizon_images << p.horizon_clouds << p.sky_type
                                 << p.sky_coloring << p.space_level << p.surface_level
                                 << p.sun_type;
            if (version >= 3)
                fields = fields << p.settings;
            fields = fields << sample.type << sample.day_level << sample.sky_alpha
                            << sample.day_length << sample.time_of_day << sample.epoch_time
                            << sample.star_offset << sample.star_rotation << sample.world_offset
                            << sample.world_rotation << sample.orbit_angle;
            if (!test.check(fields && legacy.write_vlq_s(3), "encode the original snapshot prefix"))
                return;
            auto tail = legacy << definition->star_list << definition->hyper_star_list
                               << sample.environment_light << sample.main_sky_color
                               << sample.top_rect_color << sample.bottom_rect_color
                               << sample.flash_color;
            if (!test.check(tail && (actual << sample) && actual.data() == legacy.data(),
                            "snapshot must match legacy bytes"))
                return;
            DataStreamReader input(legacy.span());
            input.set_stream_compatibility_version(version);
            SkyRenderData decoded{};
            if (!test.check(bool(input >> decoded), "read the legacy snapshot"))
                return;
            if (!test.check(decoded.star_types() == definition->hyper_star_list &&
                                decoded.definition->parameters.seed == p.seed &&
                                decoded.definition->parameters.settings ==
                                    (version >= 3 ? p.settings : Json(JsonObject{})) &&
                                decoded.flash_color == sample.flash_color,
                            "versioned parameters, warp list and color survive"))
                return;
            DataStreamReader truncated(legacy.span().first(legacy.size() - 1));
            truncated.set_stream_compatibility_version(version);
            auto retained = decoded.definition;
            decoded.world_rotation = -19;
            test.check(!(truncated >> decoded) && decoded.definition == retained &&
                           decoded.world_rotation == -19,
                       "a truncated color must not replace the active snapshot");
        }
    });

const GameTestRegistration retained_sky(
    "SkyPresentationTest", "OldFrameRetainsItsHorizonAndOrderedSatellites", [](GameTest& test) {
        SkyParameters parameters;
        parameters.sky_type = SkyType::Atmospheric;
        parameters.settings = JsonObject{{"planetHorizon", JsonObject{{"cloudCount", false}}}};
        parameters.horizon_images.emplace_back("west", "east");
        parameters.nearby_planet = SkyBody{{{"planet", 1}}, {0.5f, 0.5f}};
        parameters.nearby_moons.push_back({{{"moon", 1}, {"moon-light", 2}}, {0.25f, 0.75f}});
        auto sky = Sky::create(test.root(), parameters, false);
        if (!test.check(bool(sky), "create sky with unused invalid orbital clouds"))
            return;
        auto atmospheric = (*sky)->render_data(1);
        auto sun = atmospheric.front_orbiters({160, 120});
        if (!test.check(sun && sun->size() == 1 && sun->front().type == SkyOrbiterType::Sun,
                        "an unused cloud option cannot hide the sun"))
            return;
        (*sky)->set_type(SkyType::Orbital);
        auto orbital = (*sky)->render_data(1);
        auto horizon = orbital.world_horizon({160, 120});
        if (!test.check(horizon && !orbital.front_orbiters({160, 120}),
                        "invalid clouds fail only when sampled in orbit"))
            return;
        if (!test.check(bool((*sky)->jump_to(SkyParameters{})), "publish a different sky"))
            return;
        auto layers = orbital.back_orbiters({160, 120});
        if (!test.check(layers && layers->size() == 3 && (*layers)[0].image == "planet" &&
                            (*layers)[1].image == "moon" && (*layers)[2].image == "moon-light",
                        "retired snapshot keeps the original layer order"))
            return;
        orbital = SkyRenderData{};
        atmospheric = SkyRenderData{};
        auto images = horizon->layers();
        test.check(images.size() == 1 && images.front().first == "west" &&
                       images.front().second == "east",
                   "a retained horizon owns its layers even after both original snapshots are "
                   "released");
    });
}  // namespace
