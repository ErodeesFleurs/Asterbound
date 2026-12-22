#include "gtest/gtest.h"

import std;
import star.json;
import star.player_factory;
import star.string;
import star.test_check;

using namespace Star;

namespace {

TEST(PlayerDeployment, RejectsUnrepresentableScriptPeriods) {
    auto parse = [](Json delta) {
        return DeploymentConfig::parse(JsonObject{{"scriptDelta", std::move(delta)}});
    };
    auto zero = parse(0);
    auto max = parse(std::uint64_t(std::numeric_limits<unsigned>::max()));
    auto defaults = DeploymentConfig::parse(JsonObject{});
    test_check(zero && zero->update_delta() == 0 && max &&
                   max->update_delta() == std::numeric_limits<unsigned>::max(),
               "zero and the full unsigned period remain representable");
    test_check(defaults && defaults->update_delta() == 10 && defaults->scripts().empty(),
               "legacy absent fields");
    test_check(!parse(-1) && !parse(1.5) &&
                   !parse(std::uint64_t(std::numeric_limits<unsigned>::max()) + 1),
               "invalid periods are not silently truncated or wrapped");
}

}  // namespace
