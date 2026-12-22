import std;
import star.assets;
import star.format;
import star.game_test;
import star.game_timers;
import star.interpolation_tracker;
import star.json;
import star.root;
import star.string;
#include "gtest/gtest.h"

using namespace Star;

namespace {

bool check(bool passed, std::string_view message,
           std::source_location at = std::source_location::current()) {
    if (!passed)
        ADD_FAILURE_AT(at.file_name(), static_cast<int>(at.line())) << message;
    return passed;
}

const GameTestRegistration CONFIG_SOURCES(
    "InterpolationTracker", "ConfigSourcesAndDisabledCadence", [](GameTest& fixture) {
        for (Json const& config : {Json{}, Json(JsonObject{})}) {
            auto defaults = InterpolationTracker::create(fixture.root(), config);
            if (!check(defaults.has_value(), "default configuration"))
                return;
            check(!defaults->interpolation_enabled() && defaults->entity_update_delta() == 0.05f,
                  "default cadence");
        }
        auto disabled =
            InterpolationTracker::create(fixture.root(), JsonObject{{"entityUpdateDelta", 0},
                                                                    {"extrapolationHint", 9},
                                                                    {"stepLead", 60}});
        if (!check(disabled.has_value(), "inline configuration"))
            return;
        GameTimer timer(disabled->entity_update_delta());
        for (double localTime : {5, 9, 0}) {
            disabled->receive_time_update(localTime + 4);
            disabled->update(localTime);
            check(!disabled->interpolation_enabled() && disabled->interpolation_lead_time() == 0 &&
                      disabled->extrapolation_hint() == 0,
                  "disabled clock has no lead or hint");
            check(disabled->entity_update_delta() == 0 && timer.wrap_tick(0.016f),
                  "explicit zero interval expires on every call");
        }

        String const path("/client.config:interpolationSettings.local");
        auto assets = fixture.root().assets();
        if (!check(assets.has_value(), "root assets"))
            return;
        auto config = (*assets)->json(path);
        if (!check(config.has_value(), "real local interpolation config"))
            return;
        auto resolved = InterpolationTracker::create(fixture.root(), Json(path));
        auto direct = InterpolationTracker::from_config(*config);
        if (!check(resolved && direct, "asset path and inline object"))
            return;
        check(resolved->interpolation_enabled() == direct->interpolation_enabled() &&
                  resolved->entity_update_delta() == direct->entity_update_delta() &&
                  resolved->extrapolation_hint() == direct->extrapolation_hint(),
              "resolved asset settings");
        for (double remote : {32, 34, 40}) {
            direct->receive_time_update(remote);
            resolved->receive_time_update(remote);
            direct->update(0);
            resolved->update(0);
            check(resolved->interpolation_lead_time() == direct->interpolation_lead_time(),
                  "resolved asset clock");
        }
        check(!InterpolationTracker::from_config(Json(path)),
              "rootless parser does not resolve paths");
        check(!InterpolationTracker::
                  create(fixture.root(),
                         Json("/client.config:interpolationSettings.local.entityUpdateDelta")),
              "invalid resolved config type is not silently defaulted");
    });

}  // namespace
