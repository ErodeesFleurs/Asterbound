import star.json;
import star.json_extra;
import star.ordered_map;
import star.bi_map;
import star.list;
import star.string_view;
import star.string;
import star.file;
import star.format;
import std;
import star.animated_part_set;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.set;
import star.algorithm;

#include "gtest/gtest.h"

using namespace Star;

const GameTestRegistration ASSETS_CONST_ANIMATION_CACHES_REFRESH_FRAMES_AND_PARTS(
    "AssetsTest", "ConstAnimationCachesRefreshFramesAndParts", [](GameTest&) {
        auto config = Json::parse(R"({
    "stateTypes": {
      "movement": {
        "default": "walk",
        "states": {
          "walk": {
            "frames": 2,
            "cycle": 1.0,
            "mode": "loop",
            "frameProperties": {"stateFrame": [10, 20]}
          }
        }
      }
    },
    "parts": {
      "body": {
        "properties": {"base": true},
        "partStates": {
          "movement": {
            "walk": {"frameProperties": {"partFrame": [30, 40]}}
          }
        }
      }
    }
  })");
        ASSERT_TRUE(config);
        auto created = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(created);
        auto animation = std::move(*created);
        ASSERT_TRUE(animation.update(0.75f));
        AnimatedPartSet const frozen = animation;
        auto partResult = frozen.active_part("body");
        ASSERT_TRUE(partResult);
        auto const& part = partResult->get();
        ASSERT_TRUE(part.activeState);
        EXPECT_EQ(part.activeState->frame, 1u);
        auto partFrame = part.properties.get("partFrame");
        ASSERT_TRUE(partFrame);
        auto partFrameValue = partFrame->get().as<std::int64_t>();
        ASSERT_TRUE(partFrameValue);
        EXPECT_EQ(*partFrameValue, 40);
        auto nextPartFrame = part.nextProperties.get("partFrame");
        ASSERT_TRUE(nextPartFrame);
        auto nextPartFrameValue = nextPartFrame->get().as<std::int64_t>();
        ASSERT_TRUE(nextPartFrameValue);
        EXPECT_EQ(*nextPartFrameValue, 30);
        auto stateResult = frozen.active_state("movement");
        ASSERT_TRUE(stateResult);
        auto const& state = stateResult->get();
        EXPECT_EQ(state.frame, 1u);
        EXPECT_EQ(state.nextFrame, 0u);
        EXPECT_FLOAT_EQ(state.frameProgress, 0.5f);
        auto stateFrame = state.properties.get("stateFrame");
        ASSERT_TRUE(stateFrame);
        auto stateFrameValue = stateFrame->get().as<std::int64_t>();
        ASSERT_TRUE(stateFrameValue);
        EXPECT_EQ(*stateFrameValue, 20);

        AnimatedPartSet const callbackCopy = animation;
        unsigned stateCount = 0;
        ASSERT_TRUE(callbackCopy.for_each_active_state(
            [&](String const& name, auto const& active) -> std::expected<void, StarException> {
                EXPECT_EQ(name, "movement");
                EXPECT_EQ(active.frame, 1u);
                ++stateCount;
                return {};
            }));
        unsigned partCount = 0;
        ASSERT_TRUE(callbackCopy.for_each_active_part(
            [&](String const& name, auto const& active) -> std::expected<void, StarException> {
                EXPECT_EQ(name, "body");
                auto frame = active.properties.get("partFrame");
                if (!frame)
                    return std::unexpected(std::move(frame.error()));
                auto value = frame->get().template as<std::int64_t>();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                EXPECT_EQ(*value, 40);
                ++partCount;
                return {};
            }));
        EXPECT_EQ(stateCount, 1u);
        EXPECT_EQ(partCount, 1u);

        auto writablePart = animation.parts().get("body");
        ASSERT_TRUE(writablePart);
        writablePart->get().partProperties["base"] = false;
        writablePart->get().activePartDirty = true;
        auto updatedPart = animation.active_part("body");
        ASSERT_TRUE(updatedPart);
        auto base = updatedPart->get().properties.get("base");
        ASSERT_TRUE(base);
        auto baseValue = base->get().as<bool>();
        ASSERT_TRUE(baseValue);
        EXPECT_FALSE(*baseValue);
        ASSERT_TRUE(animation.set_state_type_enabled("movement", false));
        auto disabledPart = animation.active_part("body");
        ASSERT_TRUE(disabledPart);
        EXPECT_FALSE(disabledPart->get().activeState);
    });

const GameTestRegistration ASSETS_ANIMATION_TRANSFORM_CENTERS(
    "AssetsTest", "TransformCentersPreserveValidationAndRecovery", [](GameTest&) {
        auto config = Json::parse(
            R"({"parts":{"body":{"properties":{"transforms":[["reset"],["scale",[2,3]]]}}}})");
        ASSERT_TRUE(config);
        auto animation = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(animation);
        auto part = animation->active_part("body");
        ASSERT_TRUE(part);
        EXPECT_FLOAT_EQ(part->get().xScaleAnimation, 2);
        EXPECT_FLOAT_EQ(part->get().yScaleAnimation, 3);
        EXPECT_FLOAT_EQ(part->get().xTranslationAnimation, 0);
        EXPECT_FLOAT_EQ(part->get().yTranslationAnimation, 0);
        auto definition = animation->parts().get("body");
        ASSERT_TRUE(definition);
        definition->get().partProperties["transforms"] =
            JsonArray{JsonArray{"reset"}, JsonArray{"scale", JsonArray{2, 3}, JsonArray{1, 2}}};
        definition->get().partProperties["scalingCenter"] = JsonArray{"unused invalid coordinate"};
        definition->get().activePartDirty = true;
        auto explicitCenter = animation->active_part("body");
        ASSERT_TRUE(explicitCenter);
        EXPECT_FLOAT_EQ(explicitCenter->get().xTranslationAnimation, -1);
        EXPECT_FLOAT_EQ(explicitCenter->get().yTranslationAnimation, -4);
        // A supplied default's array type is still checked before using an explicit center.
        definition->get().partProperties["scalingCenter"] = 7;
        definition->get().activePartDirty = true;
        auto invalidDefault = animation->active_part("body");
        ASSERT_FALSE(invalidDefault);
        EXPECT_TRUE(invalidDefault.error().is<JsonException>());
        definition->get().partProperties["scalingCenter"] = JsonArray{0, 0};
        definition->get().activePartDirty = true;
        auto recovered = animation->active_part("body");
        ASSERT_TRUE(recovered);
        EXPECT_FLOAT_EQ(recovered->get().xTranslationAnimation, -1);
        EXPECT_FLOAT_EQ(recovered->get().yTranslationAnimation, -4);
    });

const GameTestRegistration ASSETS_SAMPLE_DISCRETE_PROPERTIES(
    "AssetsTest", "SamplePropertiesPreservePriorityFramesAndContinuousPose", [](GameTest&) {
        auto config = Json::parse(R"({
      "stateTypes": {
        "movement": {
          "priority": 1, "default": "walk", "properties": {"value": "type", "typeOnly": true},
          "states": {
            "walk": {
              "frames": 2, "cycle": 1, "mode": "loop", "properties": {"value": "state"},
              "frameProperties": {"value": ["state0", "state1"]}
            },
            "idle": {"properties": {"value": "idle"}}
          }
        },
        "overlay": {
          "priority": 2, "enabled": false, "default": "on",
          "states": {"on": {}, "invalid": {"frameProperties": {"unused": 7}}}
        }
      },
      "parts": {
        "body": {
          "properties": {"value": "base", "baseOnly": true, "interpolated": true},
          "partStates": {
            "movement": {
              "walk": {
                "properties": {"value": "part"},
                "frameProperties": {
                  "value": ["part0", "part1"],
                  "transforms": [[["reset"], ["translate", [0, 0]]], [["reset"], ["translate", [10, 0]]]]
                }
              },
              "idle": {"properties": {"value": "idlePart"}}
            },
            "overlay": {"on": {"properties": {"value": "overlay"}}}
          }
        }
      }
    })");
        ASSERT_TRUE(config);
        auto animation = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(animation);
        ASSERT_TRUE(animation->update(0.4f));
        AnimatedPartSet::Sample early;
        AnimatedPartSet::Sample late;
        auto check = [&](AnimatedPartSet::Sample& sample, unsigned frame, String const& value,
                         String const& next, float translation) {
            auto result = animation->active_part("body", sample);
            ASSERT_TRUE(result);
            auto const& part = result->get();
            ASSERT_TRUE(part.activeState);
            EXPECT_EQ(part.activeState->frame, frame);
            auto currentValue = part.properties.get("value");
            auto nextValue = part.nextProperties.get("value");
            ASSERT_TRUE(currentValue);
            ASSERT_TRUE(nextValue);
            EXPECT_EQ(currentValue->get(), Json(value));
            EXPECT_EQ(nextValue->get(), Json(next));
            EXPECT_NEAR(part.xTranslationAnimation, translation, 0.0001f);
            auto base = part.properties.get("baseOnly");
            ASSERT_TRUE(base);
            EXPECT_EQ(base->get(), Json(true));
        };
        animation->prepare_sample(early, 0.25f);
        animation->prepare_sample(late, 0.75f);
        check(early, 0, "part0", "part1", 2);
        check(late, 0, "part0", "part1", 6);
        check(early, 0, "part0", "part1", 2);
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "part0", "part1", 4);
        auto state = animation->active_state("movement", early);
        ASSERT_TRUE(state);
        auto stateValue = state->get().properties.get("value");
        auto nextStateValue = state->get().nextProperties.get("value");
        ASSERT_TRUE(stateValue);
        ASSERT_TRUE(nextStateValue);
        EXPECT_EQ(stateValue->get(), Json("state0"));
        EXPECT_EQ(nextStateValue->get(), Json("state1"));
        auto typeOnly = state->get().properties.get("typeOnly");
        ASSERT_TRUE(typeOnly);
        EXPECT_EQ(typeOnly->get(), Json(true));

        ASSERT_TRUE(animation->set_presentation_state("movement", "idle", false, false, early));
        check(early, 0, "idlePart", "idlePart", 0);
        check(late, 0, "part0", "part1", 6);
        auto logical = animation->active_state("movement");
        ASSERT_TRUE(logical);
        EXPECT_EQ(logical->get().stateName, "walk");
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "part0", "part1", 4);

        ASSERT_TRUE(animation->update(0.4f));
        animation->prepare_sample(early, 0.5f);
        check(early, 1, "part1", "part0", 8);
        ASSERT_TRUE(animation->set_active_state("movement", "walk", true, true));
        ASSERT_TRUE(animation->update(0.4f));
        animation->prepare_sample(early, 0.25f);
        check(early, 1, "part1", "part0", 8);
        animation->prepare_sample(early, 0.75f);
        check(early, 1, "part1", "part0", 4);
        auto reversed = animation->active_part("body", early);
        ASSERT_TRUE(reversed);
        EXPECT_TRUE(reversed->get().activeState->reverse);

        ASSERT_TRUE(animation->set_state_type_enabled("overlay", true));
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "overlay", "overlay", 0);
        ASSERT_TRUE(animation->set_presentation_state("overlay", "invalid", false, false, early));
        auto invalid = animation->active_part("body", early);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>());
        // Preparing again discards the local override, including its failed cache.
        animation->prepare_sample(early, 0.5f);
        check(early, 0, "overlay", "overlay", 0);
        ASSERT_TRUE(animation->set_state_type_enabled("overlay", false));
        animation->prepare_sample(early, 0.5f);
        check(early, 1, "part1", "part0", 6);
    });

const GameTestRegistration ASSETS_SAMPLE_RETAINED_MUTABLE_DEFINITIONS(
    "AssetsTest", "SamplePropertiesRecoverFromRetainedEditsAndOwnerReplacement", [](GameTest&) {
        auto config = Json::parse(R"({
      "parts":{"body":{"properties":{"value": 1, "transforms":[["reset"],["scale",[2,3]]]}}}
    })");
        auto otherConfig = Json::parse(R"({"parts":{"body":{"properties":{"value": 9}}}})");
        ASSERT_TRUE(config);
        ASSERT_TRUE(otherConfig);
        auto animation = AnimatedPartSet::create(*config, 1);
        auto other = AnimatedPartSet::create(*otherConfig, 1);
        ASSERT_TRUE(animation);
        ASSERT_TRUE(other);
        AnimatedPartSet::Sample sample;
        auto check = [&](AnimatedPartSet& owner, int expected) {
            owner.prepare_sample(sample, 0.5f);
            auto result = owner.active_part("body", sample);
            ASSERT_TRUE(result);
            auto value = result->get().properties.get("value");
            ASSERT_TRUE(value);
            EXPECT_EQ(value->get(), Json(expected));
        };
        check(*animation, 1);
        check(*other, 9);
        check(*animation, 1);
        auto& retainedParts = animation->parts();
        auto definition = retainedParts.get("body");
        ASSERT_TRUE(definition);
        definition->get().partProperties["value"] = 2;
        definition->get().activePartDirty = true;
        check(*animation, 2);
        // No further parts() call: a reference escaped before the previous prepare.
        definition->get().partProperties["value"] = 3;
        definition->get().partProperties["scalingCenter"] = 7;
        definition->get().activePartDirty = true;
        animation->prepare_sample(sample, 0.5f);
        auto invalid = animation->active_part("body", sample);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>());
        definition->get().partProperties["scalingCenter"] = JsonArray{0, 0};
        definition->get().activePartDirty = true;
        // A failed query remains retryable even without preparing again.
        auto recovered = animation->active_part("body", sample);
        ASSERT_TRUE(recovered);
        auto recoveredValue = recovered->get().properties.get("value");
        ASSERT_TRUE(recoveredValue);
        EXPECT_EQ(recoveredValue->get(), Json(3));
        EXPECT_FLOAT_EQ(recovered->get().xScaleAnimation, 2);
        check(*animation, 3);
        AnimatedPartSet copy = *animation;
        check(copy, 3);
        definition->get().partProperties["value"] = 4;
        definition->get().activePartDirty = true;
        check(*animation, 4);
        check(copy, 3);

        // Assignment must not forget the escaped map reference in the destination,
        // even when its source has never exposed mutable definitions.
        *animation = *other;
        check(*animation, 9);
        auto replacement = retainedParts.get("body");
        ASSERT_TRUE(replacement);
        replacement->get().partProperties["value"] = 10;
        replacement->get().activePartDirty = true;
        check(*animation, 10);
        auto fresh = AnimatedPartSet::create(*otherConfig, 1);
        ASSERT_TRUE(fresh);
        *animation = std::move(*fresh);
        check(*animation, 9);
        replacement = retainedParts.get("body");
        ASSERT_TRUE(replacement);
        replacement->get().partProperties["value"] = 11;
        replacement->get().activePartDirty = true;
        check(*animation, 11);
        check(*other, 9);
    });

const GameTestRegistration
    ASSETS_ANIMATION_ENABLED_NAMES("AssetsTest", "AnimationEnabledNamesAreAtomic", [](GameTest&) {
        auto config = Json::parse(R"({"stateTypes":{
    "base":{"default":"on","states":{"on":{}}},
    "overlay":{"enabled":false,"default":"on","states":{"on":{}}}
  }})");
        ASSERT_TRUE(config);
        auto set = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(set);
        EXPECT_FALSE(set->set_enabled_state_types({"overlay", "missing"}));
        auto base = set->state_type_enabled("base");
        auto overlay = set->state_type_enabled("overlay");
        ASSERT_TRUE(base);
        ASSERT_TRUE(overlay);
        EXPECT_TRUE(*base);
        EXPECT_FALSE(*overlay);
    });

static std::expected<AnimatedPartSet, StarException> animation_cursor_fixture() {
    auto config = Json::parse(R"({
      "stateTypes": {
        "movement": {
          "priority": 2, "default": "start",
          "states": {
            "start": {"mode": "transition", "transition": "stop", "frames": 4,
                "frameProperties": {"value": [10, 11, 12, 13]}},
            "stop": {"frames": 2, "frameProperties": {"value": [20, 21]}}
          }
        },
        "overlay": {
          "default": "missingStart",
          "states": {
            "missingStart": {"mode": "transition", "transition": "missingLink", "frames": 4,
                "frameProperties": {"value": [30, 31, 32, 33]}},
            "missingLink": {"mode": "transition", "transition": "missingTarget", "frames": 4,
                "frameProperties": {"value": [40, 41, 42, 43]}},
            "ringStart": {"mode": "transition", "transition": "ringA", "frames": 4,
                "frameProperties": {"value": [50, 51, 52, 53]}},
            "ringA": {"mode": "transition", "transition": "ringB"},
            "ringB": {"mode": "transition", "transition": "ringA"},
            "idle": {"frames": 2, "frameProperties": {"value": [60, 61]}}
          }
        }
      },
      "parts": {
        "body": {"partStates": {"movement": {
          "start": {"frameProperties": {"value": [100, 101, 102, 103]}},
          "stop": {"frameProperties": {"value": [200, 201]}}
        }}},
        "effect": {"partStates": {"overlay": {
          "missingStart": {"frameProperties": {"value": [300, 301, 302, 303]}},
          "missingLink": {"frameProperties": {"value": [400, 401, 402, 403]}},
          "ringStart": {"frameProperties": {"value": [500, 501, 502, 503]}},
          "idle": {"frameProperties": {"value": [600, 601]}}
        }}}
      }
    })");
    if (!config)
        return std::unexpected(std::move(config.error()));
    return AnimatedPartSet::create(std::move(*config), 1);
}

static void expect_animation_cursor(
    AnimatedPartSet const& set, String const& type, String const& partName, String const& stateName,
    float timer, unsigned frame, int stateValue, int partValue,
    std::optional<std::reference_wrapper<AnimatedPartSet::Sample>> sample = std::nullopt) {
    auto state = sample ? set.active_state(type, sample->get()) : set.active_state(type);
    ASSERT_TRUE(state);
    EXPECT_EQ(state->get().stateName, stateName);
    EXPECT_FLOAT_EQ(state->get().timer, timer);
    EXPECT_EQ(state->get().frame, frame);
    auto stateProperty = state->get().properties.get("value");
    ASSERT_TRUE(stateProperty);
    EXPECT_EQ(stateProperty->get(), Json(stateValue));

    auto part = sample ? set.active_part(partName, sample->get()) : set.active_part(partName);
    ASSERT_TRUE(part);
    ASSERT_TRUE(part->get().activeState);
    EXPECT_EQ(part->get().activeState->stateName, stateName);
    EXPECT_EQ(part->get().activeState->frame, frame);
    auto partProperty = part->get().properties.get("value");
    ASSERT_TRUE(partProperty);
    EXPECT_EQ(partProperty->get(), Json(partValue));
}

const GameTestRegistration ASSETS_ANIMATION_FINISH_ATOMIC(
    "AssetsTest", "AnimationFinishIsAtomicAcrossStateTypes", [](GameTest&) {
        for (bool ring : {false, true}) {
            SCOPED_TRACE(ring ? "transition ring" : "missing transition target");
            auto set = animation_cursor_fixture();
            ASSERT_TRUE(set);
            String stateName = ring ? String("ringStart") : String("missingStart");
            int value = ring ? 51 : 31;
            int partValue = ring ? 501 : 301;
            ASSERT_TRUE(set->set_active_state("overlay", stateName));
            ASSERT_TRUE(set->update(0.125f));
            ASSERT_TRUE(set->update(0.25f));
            AnimatedPartSet::Sample sample;
            auto check = [&] {
                expect_animation_cursor(*set, "movement", "body", "start", 0.375f, 1, 11, 101);
                expect_animation_cursor(*set, "overlay", "effect", stateName, 0.375f, 1, value,
                                        partValue);
                set->prepare_sample(sample, 0.25f);
                expect_animation_cursor(*set, "movement", "body", "start", 0.1875f, 0, 10, 100,
                                        std::ref(sample));
            };
            check();

            auto finish = set->finish_animations();
            ASSERT_FALSE(finish);
            if (ring)
                EXPECT_TRUE(finish.error().is<AnimatedPartSetException>());
            else
                EXPECT_NE(std::string_view(finish.error().what()).find("missingTarget"),
                          std::string_view::npos);
            check();
            EXPECT_FALSE(set->finish_animations());
            check();

            ASSERT_TRUE(set->set_active_state("overlay", "idle"));
            ASSERT_TRUE(set->finish_animations());
            expect_animation_cursor(*set, "movement", "body", "stop", 1.f, 1, 21, 201);
            expect_animation_cursor(*set, "overlay", "effect", "idle", 1.f, 1, 61, 601);
            set->prepare_sample(sample, 0.25f);
            expect_animation_cursor(*set, "movement", "body", "stop", 1.f, 1, 21, 201,
                                    std::ref(sample));
        }
    });

const GameTestRegistration ASSETS_ANIMATION_UPDATE_ATOMIC(
    "AssetsTest", "AnimationUpdateIsAtomicAcrossStateTypes", [](GameTest&) {
        auto set = animation_cursor_fixture();
        ASSERT_TRUE(set);
        ASSERT_TRUE(set->set_active_state("overlay", "missingLink"));
        ASSERT_TRUE(set->update(0.125f));
        ASSERT_TRUE(set->update(0.25f));
        AnimatedPartSet::Sample sample;
        auto check = [&] {
            expect_animation_cursor(*set, "movement", "body", "start", 0.375f, 1, 11, 101);
            expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.375f, 1, 41, 401);
            set->prepare_sample(sample, 0.25f);
            expect_animation_cursor(*set, "movement", "body", "start", 0.1875f, 0, 10, 100,
                                    std::ref(sample));
            expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.1875f, 0, 40, 400,
                                    std::ref(sample));
        };
        check();

        auto update = set->update(0.75f);
        ASSERT_FALSE(update);
        EXPECT_NE(std::string_view(update.error().what()).find("missingTarget"),
                  std::string_view::npos);
        check();
        EXPECT_FALSE(set->update(0.75f));
        check();

        // Both transitions succeed. Even with time left over, only one hop is taken.
        ASSERT_TRUE(set->set_active_state("overlay", "missingStart"));
        ASSERT_TRUE(set->update(1.125f));
        expect_animation_cursor(*set, "movement", "body", "stop", 0.f, 0, 20, 200);
        expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.f, 0, 40, 400);
        set->prepare_sample(sample, 0.25f);
        expect_animation_cursor(*set, "movement", "body", "stop", 0.f, 0, 20, 200,
                                std::ref(sample));
        expect_animation_cursor(*set, "overlay", "effect", "missingLink", 0.f, 0, 40, 400,
                                std::ref(sample));
    });

const GameTestRegistration ASSETS_ANIMATION_DURATION_LIMITS(
    "AssetsTest", "AnimationRejectsInvalidFrameAndCycleBounds", [](GameTest&) {
        auto create = [](Json frames, Json cycle, String const& mode) {
            JsonObject state{{"frames", std::move(frames)},
                             {"cycle", std::move(cycle)},
                             {"mode", mode}};
            JsonObject type{{"default", "idle"},
                            {"states", JsonObject{{"idle", std::move(state)}}}};
            return AnimatedPartSet::create(JsonObject{{"stateTypes",
                                                       JsonObject{{"movement", std::move(type)}}}},
                                           1);
        };
        EXPECT_FALSE(create(0, 1, "end"));
        EXPECT_FALSE(create(-1, 1, "end"));
        EXPECT_FALSE(create(std::int64_t{2147483648}, 1, "end"));
        EXPECT_FALSE(create(1, 1e100, "end"));
        EXPECT_FALSE(create(1, -1e100, "end"));
        // A fast-math caller need not materialize literal infinity or NaN arguments.
        for (auto bits : {0x7ff0000000000000ULL, 0x7ff8000000000001ULL}) {
            volatile std::uint64_t input = bits;
            Json cycle(std::bit_cast<double>(static_cast<std::uint64_t>(input)));
            auto stored = cycle.as<double>();
            ASSERT_TRUE(stored);
            ASSERT_EQ(std::bit_cast<std::uint64_t>(*stored), bits);
            EXPECT_FALSE(create(1, std::move(cycle), "end"));
        }
        // Mods use non-positive cycles to hold a frame; upstream never rejected them.
        for (auto [frames, cycle, mode] :
             std::initializer_list<std::tuple<int, double, char const*>>{{2, 0.0, "end"},
                                                                         {1, 0.0, "loop"},
                                                                         {3, 0.0, "loop"},
                                                                         {1, -1.0, "end"},
                                                                         {3, -2.5, "loop"}}) {
            auto set = create(Json(frames), Json(cycle), String(std::string_view(mode)));
            ASSERT_TRUE(set);
            ASSERT_TRUE(set->update(0.5f));
            AnimatedPartSet::Sample sample;
            set->prepare_sample(sample, 0.5f);
            auto frame = set->active_state("movement", sample);
            ASSERT_TRUE(frame);
            EXPECT_EQ(frame->get().frame, 0u);
            EXPECT_FLOAT_EQ(frame->get().frameProgress, 0.f);
        }
        // A zero-duration transition still advances to its target on the next update.
        auto transitionConfig = Json::parse(R"({
            "stateTypes":{"movement":{"default":"firing","states":{
              "firing":{"frames":2,"cycle":0,"mode":"transition","transition":"armed"},
              "armed":{"frames":1,"cycle":1,"mode":"end"}}}}})");
        ASSERT_TRUE(transitionConfig);
        auto transition = AnimatedPartSet::create(*transitionConfig, 1);
        ASSERT_TRUE(transition);
        ASSERT_TRUE(transition->update(0.1f));
        AnimatedPartSet::Sample transitionSample;
        transition->prepare_sample(transitionSample, 0.5f);
        auto armed = transition->active_state("movement", transitionSample);
        ASSERT_TRUE(armed);
        EXPECT_EQ(armed->get().stateName, String("armed"));
        // State diagnostics name the state type and state.
        auto badFrames = create(0, 1, "end");
        ASSERT_FALSE(badFrames);
        EXPECT_NE(std::string_view(badFrames.error().what()).find("movement/idle"),
                  std::string_view::npos);
        auto badCycle = create(1, 1e100, "end");
        ASSERT_FALSE(badCycle);
        EXPECT_NE(std::string_view(badCycle.error().what()).find("movement/idle"),
                  std::string_view::npos);
    });

const GameTestRegistration ASSETS_ANIMATION_SAMPLE_VALIDATION(
    "AssetsTest", "AnimationSampleErrorsAreRecoverable", [](GameTest&) {
        auto config = Json::parse(
            R"({"stateTypes":{"movement":{"default":"idle","states":{"idle":{}}}},"parts":{"body":{}}})");
        auto otherConfig = Json::parse(
            R"({"stateTypes":{"color":{"default":"on","states":{"on":{}}}},"parts":{"head":{}}})");
        ASSERT_TRUE(config);
        ASSERT_TRUE(otherConfig);
        auto set = AnimatedPartSet::create(*config, 1);
        auto other = AnimatedPartSet::create(*otherConfig, 1);
        ASSERT_TRUE(set);
        ASSERT_TRUE(other);
        AnimatedPartSet::Sample sample;
        EXPECT_FALSE(set->active_state("movement", sample));
        EXPECT_FALSE(set->active_part("body", sample));
        EXPECT_FALSE(set->set_presentation_state("movement", "idle", true, false, sample));
        other->prepare_sample(sample, 1);
        EXPECT_FALSE(set->active_part("body", sample));
        EXPECT_FALSE(set->active_state("movement", sample));
        set->prepare_sample(sample, 1);
        EXPECT_TRUE(set->active_part("body", sample));
        EXPECT_TRUE(set->active_state("movement", sample));
        auto copy = *set;
        EXPECT_FALSE(copy.active_state("movement", sample));
        unsigned visits = 0;
        auto visit = [&](String const&, auto const&) -> std::expected<void, StarException> {
            ++visits;
            return {};
        };
        EXPECT_FALSE(copy.for_each_active_part(visit, sample));
        EXPECT_EQ(visits, 0u);
        copy.prepare_sample(sample, 1);
        EXPECT_TRUE(copy.for_each_active_part(visit, sample));
        EXPECT_EQ(visits, 1u);
    });

const GameTestRegistration ASSETS_LOGICAL_ANIMATION_DISCRETE_PROPERTIES(
    "AssetsTest", "LogicalAnimationReusesAndRefreshesDiscreteProperties", [](GameTest&) {
        auto config = Json::parse(R"({"stateTypes":{"movement":{"default":"walk","states":{
          "walk":{"frames":3,"cycle":3,"mode":"loop","frameProperties":{"step":[10,20,30]}},
          "run":{"frames":3,"cycle":3,"mode":"loop","frameProperties":{"step":[40,50,60]}},
          "invalid":{"frames":3,"cycle":3,"frameProperties":{"step":7}}
        }}}})");
        ASSERT_TRUE(config);
        auto set = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(set);
        auto check = [](AnimatedPartSet const& animation, unsigned frame, unsigned nextFrame,
                        float progress, int value, int nextValue) {
            auto result = animation.active_state("movement");
            ASSERT_TRUE(result);
            auto const& state = result->get();
            EXPECT_EQ(state.frame, frame);
            EXPECT_EQ(state.nextFrame, nextFrame);
            EXPECT_FLOAT_EQ(state.frameProgress, progress);
            auto current = state.properties.get("step");
            auto next = state.nextProperties.get("step");
            ASSERT_TRUE(current);
            ASSERT_TRUE(next);
            EXPECT_EQ(current->get(), Json(value));
            EXPECT_EQ(next->get(), Json(nextValue));
        };
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 2, 0.25f, 20, 30);
        auto copy = *set;
        ASSERT_TRUE(copy.update(0.25f));
        check(copy, 1, 2, 0.5f, 20, 30);
        ASSERT_TRUE(set->set_active_state("movement", "walk", false, true));
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 0, 0.25f, 20, 10);
        ASSERT_TRUE(set->set_active_state("movement", "invalid"));
        for (unsigned attempt = 0; attempt != 2; ++attempt) {
            auto invalid = set->active_state("movement");
            ASSERT_FALSE(invalid);
            EXPECT_TRUE(invalid.error().is<JsonException>());
        }
        ASSERT_TRUE(set->set_active_state("movement", "walk", false, true));
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 0, 0.25f, 20, 10);
        ASSERT_TRUE(set->set_active_state("movement", "run", false, true));
        ASSERT_TRUE(set->update(1.25f));
        check(*set, 1, 0, 0.25f, 50, 40);
        check(copy, 1, 2, 0.5f, 20, 30);
    });

const GameTestRegistration ASSETS_SAMPLE_DEFERRED_FRAME_VALIDATION(
    "AssetsTest", "SampleOnlyValidatesTransformFramesWhenConsumed", [](GameTest&) {
        auto config = Json::parse(R"({
      "stateTypes":{"movement":{"default":"walk","states":{"walk":{"frames":3,"cycle":3,"mode":"loop"}}}},
      "parts":{"body":{
        "properties":{"interpolated":false},
        "partStates":{"movement":{"walk":{"frameProperties":{
          "transforms":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[10,0]]],7]
        }}}}
      }}
    })");
        ASSERT_TRUE(config);
        auto animation = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(animation);
        ASSERT_TRUE(animation->update(1.25f));
        AnimatedPartSet::Sample sample;
        animation->prepare_sample(sample, 1);
        auto currentOnly = animation->active_part("body", sample);
        ASSERT_TRUE(currentOnly);
        EXPECT_FLOAT_EQ(currentOnly->get().xTranslationAnimation, 10);
        animation->prepare_sample(sample, 1);
        ASSERT_TRUE(animation->active_part("body", sample));
        auto definition = animation->parts().get("body");
        ASSERT_TRUE(definition);
        definition->get().partProperties["interpolated"] = true;
        definition->get().activePartDirty = true;
        animation->prepare_sample(sample, 1);
        auto invalidNext = animation->active_part("body", sample);
        ASSERT_FALSE(invalidNext);
        EXPECT_TRUE(invalidNext.error().is<JsonException>());
        definition->get().partProperties["interpolated"] = false;
        definition->get().activePartDirty = true;
        auto recovered = animation->active_part("body", sample);
        ASSERT_TRUE(recovered);
        EXPECT_FLOAT_EQ(recovered->get().xTranslationAnimation, 10);
        ASSERT_TRUE(animation->update(1));
        animation->prepare_sample(sample, 1);
        auto invalidCurrent = animation->active_part("body", sample);
        ASSERT_FALSE(invalidCurrent);
        EXPECT_TRUE(invalidCurrent.error().is<JsonException>());
        ASSERT_TRUE(animation->set_state_type_enabled("movement", false));
        animation->prepare_sample(sample, 1);
        auto unused = animation->active_part("body", sample);
        ASSERT_TRUE(unused);
        EXPECT_FALSE(unused->get().activeState);
        EXPECT_FLOAT_EQ(unused->get().xTranslationAnimation, 0);
    });
