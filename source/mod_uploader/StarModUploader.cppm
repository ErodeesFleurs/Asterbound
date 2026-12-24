export module star.mod_uploader;

import std;
import star.format;
import star.logging;
import star.random;

export namespace Star {
[[nodiscard]] std::expected<int, StarException>
run_mod_uploader(Logger& logger, RandomService& random, bool offline, std::string_view directory);
}
