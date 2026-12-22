import std;
import star.game_test;
import star.json;
import star.sky;
import star.sky_parameters;
import star.sky_render_data;
import star.sky_types;
import star.string;
import star.vector;

using namespace Star;

namespace {

const GameTestRegistration RETAINED_SKY(
    "SkyPresentationTest", "OldFrameRetainsItsHorizonAndOrderedSatellites", [](GameTest& test) {
        SkyParameters parameters;
        parameters.skyType = SkyType::Atmospheric;
        parameters.settings = JsonObject{{"planetHorizon", JsonObject{{"cloudCount", false}}}};
        parameters.horizonImages.emplace_back("west", "east");
        parameters.nearbyPlanet = SkyBody{{{"planet", 1}}, {0.5f, 0.5f}};
        parameters.nearbyMoons.push_back({{{"moon", 1}, {"moon-light", 2}}, {0.25f, 0.75f}});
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
