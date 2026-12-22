export module star.test_lighting;

import std;
import star.json;
import star.string;

export namespace Star {

Json scalar_tile_seed_config() {
    // Keep the six-cell border, but don't let propagation hide which tiles emit light.
    return JsonObject{{"spreadPasses", 0}, {"spreadMaxAir", 4},     {"spreadMaxObstacle", 1},
                      {"pointMaxAir", 6},  {"pointMaxObstacle", 2}, {"pointObstacleBoost", 0}};
}

}  // namespace Star
