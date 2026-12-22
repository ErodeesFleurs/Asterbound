#include "gtest/gtest.h"

import std;
import star.animated_part_set;
import star.json;
import star.matrix3;
import star.string;
import star.vector;

using namespace Star;

namespace {

TEST(HumanoidRenderTest, PartSamplingWrapsAndResetsWithoutChangingLogicalFrames) {
    auto config = Json::parse(R"({
      "stateTypes":{"movement":{"default":"walk","states":{
        "walk":{"frames":2,"cycle":1,"mode":"loop"},
        "stop":{"frames":1,"cycle":1,"mode":"end"},
        "change":{"frames":2,"cycle":0.1,"mode":"transition","transition":"stop"}
      }}},
      "parts":{"body":{"partStates":{"movement":{"walk":{
        "properties":{"interpolated":true},
        "frameProperties":{"transforms":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[8,0]]]]}
      }}}}}
    })");
    ASSERT_TRUE(config);
    auto parts = AnimatedPartSet::create(*config, 1);
    ASSERT_TRUE(parts);
    ASSERT_TRUE(parts->update(.4f));
    auto logical = parts->active_state("movement");
    ASSERT_TRUE(logical);
    EXPECT_FLOAT_EQ(logical->get().timer, .4f);
    AnimatedPartSet::Sample sample;
    parts->prepare_sample(sample, .5f);
    auto sampled = parts->active_state("movement", sample);
    ASSERT_TRUE(sampled);
    EXPECT_FLOAT_EQ(sampled->get().timer, .2f);
    auto body = parts->active_part("body", sample);
    ASSERT_TRUE(body);
    EXPECT_NEAR(body->get().animation_affine_transform().transform_point(Vec2F{})[0], 3.2f,
                1e-5f);
    logical = parts->active_state("movement");
    ASSERT_TRUE(logical);
    EXPECT_FLOAT_EQ(logical->get().timer, .4f);
    ASSERT_TRUE(parts->update(.5f));
    ASSERT_TRUE(parts->update(.2f));
    parts->prepare_sample(sample, .25f);
    sampled = parts->active_state("movement", sample);
    ASSERT_TRUE(sampled);
    EXPECT_NEAR(sampled->get().timer, .95f, 1e-5f);
    parts->prepare_sample(sample, .75f);
    sampled = parts->active_state("movement", sample);
    ASSERT_TRUE(sampled);
    EXPECT_NEAR(sampled->get().timer, .05f, 1e-5f);
    ASSERT_TRUE(parts->restart_state("movement"));
    parts->prepare_sample(sample, 0);
    sampled = parts->active_state("movement", sample);
    ASSERT_TRUE(sampled);
    EXPECT_FLOAT_EQ(sampled->get().timer, 0);
    ASSERT_TRUE(parts->set_active_state("movement", "change"));
    ASSERT_TRUE(parts->update(.2f));
    parts->prepare_sample(sample, .5f);
    sampled = parts->active_state("movement", sample);
    ASSERT_TRUE(sampled);
    EXPECT_EQ(sampled->get().stateName, "stop");
    EXPECT_FLOAT_EQ(sampled->get().timer, 0);
    ASSERT_TRUE(parts->set_active_state("movement", "walk", true, true));
    ASSERT_TRUE(parts->update(.4f));
    parts->prepare_sample(sample, .5f);
    sampled = parts->active_state("movement", sample);
    ASSERT_TRUE(sampled);
    EXPECT_EQ(sampled->get().frame, 1u);
    EXPECT_EQ(sampled->get().nextFrame, 0u);
    EXPECT_NEAR(sampled->get().frameProgress, .4f, 1e-5f);
}

TEST(HumanoidRenderTest, AdditivePartSamplingKeepsIndependentVisualAndLogicalPoses) {
    auto config = Json::parse(R"({
      "stateTypes":{"movement":{"states":{"walk":{"frames":2,"cycle":1,"mode":"loop"}}}},
      "parts":{"body":{"partStates":{"movement":{"walk":{
        "properties":{"interpolated":true},
        "frameProperties":{"transforms":[[["translate",[0,0]]],[["translate",[8,0]]]]}
      }}}}}
    })");
    ASSERT_TRUE(config);
    auto parts = AnimatedPartSet::create(*config, 1);
    ASSERT_TRUE(parts);
    AnimatedPartSet::Sample early;
    AnimatedPartSet::Sample late;
    auto check = [](auto const& result, float x) {
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_NEAR(result->get().xTranslationAnimation, x, 1e-5f);
    };
    ASSERT_TRUE(parts->update(.4f));
    parts->prepare_sample(early, .25f);
    parts->prepare_sample(late, .75f);
    check(parts->active_part("body", early), 1.6f);
    check(parts->active_part("body"), 6.4f);
    check(parts->active_part("body", late), 4.8f);
    parts->prepare_sample(early, .5f);
    check(parts->active_part("body", early), 3.2f);
    check(parts->active_part("body"), 6.4f);

    ASSERT_TRUE(parts->update(.05f));
    parts->prepare_sample(early, .5f);
    check(parts->active_part("body", early), 13.2f);
    check(parts->active_part("body"), 13.6f);
    parts->prepare_sample(late, 1.f);
    check(parts->active_part("body", late), 13.6f);
    check(parts->active_part("body", early), 13.2f);
}

TEST(HumanoidRenderTest, PartSampleRebindsAfterOwnerAssignmentAndRetainedLayoutEdits) {
    auto firstConfig = Json::parse(R"({"parts":{"body":{"properties":{"value":1}},
                                                     "head":{"properties":{"value":2}}}})");
    auto secondConfig = Json::parse(R"({"parts":{"body":{"properties":{"value":3}},
                                                      "feet":{"properties":{"value":4}}}})");
    ASSERT_TRUE(firstConfig && secondConfig);
    auto first = AnimatedPartSet::create(*firstConfig, 1);
    auto second = AnimatedPartSet::create(*secondConfig, 1);
    ASSERT_TRUE(first && second);
    AnimatedPartSet::Sample sample;
    auto check = [&](AnimatedPartSet const& parts, String const& name, int value) {
        auto result = parts.active_part(name, sample);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(result->get().partName, name);
        auto property = result->get().properties.get("value");
        ASSERT_TRUE(property);
        EXPECT_EQ(property->get(), Json(value));
    };
    first->prepare_sample(sample, 0);
    check(*first, "body", 1);
    check(*first, "head", 2);

    auto copy = *first;
    EXPECT_FALSE(copy.active_part("body", sample));
    copy.prepare_sample(sample, 0);
    check(copy, "head", 2);
    copy = *second;
    EXPECT_FALSE(copy.active_part("body", sample));
    copy.prepare_sample(sample, 0);
    check(copy, "body", 3);
    check(copy, "feet", 4);
    EXPECT_FALSE(copy.active_part("head", sample));

    auto& retained = copy.parts();
    copy = std::move(*first);
    copy.prepare_sample(sample, 0);
    check(copy, "body", 1);
    auto replacement = retained.get("body");
    ASSERT_TRUE(replacement);
    auto part = replacement->get();
    retained.clear();
    retained["hand"] = part;
    retained["tail"] = std::move(part);
    retained["hand"].partProperties["value"] = 5;
    copy.prepare_sample(sample, 0);
    check(copy, "hand", 5);
    check(copy, "tail", 1);
    EXPECT_FALSE(copy.active_part("body", sample));

    retained.clear();
    copy.prepare_sample(sample, 0);
    EXPECT_FALSE(copy.active_part("hand", sample));
    retained["wing"].partProperties["value"] = 6;
    copy.prepare_sample(sample, 0);
    check(copy, "wing", 6);
}

}  // namespace
