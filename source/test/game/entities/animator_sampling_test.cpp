#include "gtest/gtest.h"

import std;
import star.active_item;
import star.actor_movement_controller;
import star.algorithm;
import star.armors;
import star.asset_path;
import star.assets;
import star.color;
import star.directives;
import star.drawable;
import star.entity_rendering;
import star.entity_rendering_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.humanoid;
import star.image_metadata_database;
import star.item;
import star.json;
import star.light_source;
import star.line;
import star.list;
import star.logging;
import star.lua;
import star.lua_root;
import star.matrix3;
import star.mixer;
import star.movement_controller;
import star.movement_controller_lua_bindings;
import star.networked_animator;
import star.particle;
import star.player;
import star.poly;
import star.random;
import star.rect;
import star.root;
import star.set;
import star.status_controller;
import star.status_types;
import star.string;
import star.string_view;
import star.test_player_world;
import star.tool_user;
import star.vector;

using namespace Star;

const GameTestRegistration REFRESHED_MOVEMENT_CYCLES(
    "HumanoidRenderTest", "RefreshedRotatedWalkRunAdvanceVisibleFrames", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(config);
        auto legacy = config->erase("animation");
        ASSERT_TRUE(legacy);
        for (auto const& mode : {*legacy, *config}) {
            auto made = Humanoid::create(fixture.root(), mode);
            ASSERT_TRUE(made) << made.error().what();
            auto humanoid = *made;
            ASSERT_TRUE(humanoid->set_identity(HumanoidIdentity{}));
            for (auto state : {Humanoid::Walk, Humanoid::Run}) {
                for (float rotation : {std::numbers::pi_v<float> / 2, std::numbers::pi_v<float>}) {
                    humanoid->set_rotation(rotation);
                    for (bool backwards : {false, true}) {
                        ASSERT_TRUE(humanoid->set_moving_backwards(backwards));
                        std::set<String> frames;
                        for (int frame = 0; frame != 60; ++frame) {
                            ASSERT_TRUE(humanoid->set_state(state));
                            ASSERT_TRUE(humanoid->animate(1.f / 60, {}));
                            auto drawables = humanoid->render();
                            ASSERT_TRUE(drawables) << drawables.error().what();
                            String renderedFrames;
                            for (auto const& drawable : *drawables) {
                                if (drawable.is_image() && drawable.image_part().image.subPath)
                                    renderedFrames += AssetPath::join(drawable.image_part().image);
                            }
                            frames.insert(std::move(renderedFrames));
                        }
                        EXPECT_GT(frames.size(), 1u)
                            << "state=" << state << ", backwards=" << backwards;
                    }
                }
            }
        }
    });

const GameTestRegistration ARMOR_ANCHORS(
    "HumanoidRenderTest", "ArmorAnchorsResolveLayoutsOverridesAndWearerTags",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(File::relative_to(overlay, "species")));
        ASSERT_TRUE(File::write_file(String(R"([
          {"op":"add","path":"/buildScripts","value":["/humanoid/asterbound/build.lua"]}
        ])"),
                                     File::relative_to(overlay, "species/human.species.patch")));
        ASSERT_TRUE(File::write_file(String(R"({
          "version":1, "includes":["/humanoid/asterbound/humanoid.animation"],
          "partTagDefaults":{"chestLegsCosmetic":{"fabric":"shared"},"anchor":{"fabric":"base"}},
          "animatedParts":{"parts":{
            "chestLegsCosmetic":{"properties":{
              "offset":[3,4],"chestArmorOffset":[1,2],"legsArmorOffset":[-1,-2]}},
            "rack":{"properties":{"offset":[1,2],"hat":[1,0],"badge":[2,0],
                                  "belt":[3,0],"pack":[4,0],"broken":"bad"}}
          }}
        })"),
                                     File::relative_to(overlay, "armor-anchors.animation")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        HumanoidIdentity identity;
        JsonObject parameters{{"useAnimation", true},
                              {"globalOffset", JsonArray{0, 0}},
                              {"identityTags", JsonObject{{"style", "coat"}}},
                              {"chestArmorOffset", JsonArray{8, 16}},
                              {"legsArmorOffset", JsonArray{16, -8}}};
        auto native = Humanoid::create(**root, identity, parameters);
        ASSERT_TRUE(native) << native.error().what();
        auto nativeAnimator = (*native)->networked_animator();
        ASSERT_TRUE(nativeAnimator);
        ASSERT_TRUE(
            nativeAnimator->get().translate_transformation_group("globalTransformation", {3, 4}));
        auto expectNative = [&](String const& part, auto actual) {
            auto expected = nativeAnimator->get().part_point(part, "armorOffset");
            ASSERT_TRUE(expected && *expected);
            ASSERT_TRUE(actual) << actual.error().what();
            EXPECT_EQ(*actual, **expected);
        };
        expectNative("chestCosmetic", (*native)->chest_armor_offset());
        expectNative("legsCosmetic", (*native)->legs_armor_offset());

        parameters.set("animation", "/armor-anchors.animation");
        auto shared = Humanoid::create(**root, identity, parameters);
        ASSERT_TRUE(shared) << shared.error().what();
        auto& model = **shared;
        model.set_facing_direction(Direction::Left);
        EXPECT_EQ(model.chest_armor_offset().value(), Vec2F(-4, 6));
        EXPECT_EQ(model.legs_armor_offset().value(), Vec2F(-2, 2));
        model.set_facing_direction(Direction::Right);
        EXPECT_EQ(model.chest_armor_offset().value(), Vec2F(4, 6));
        EXPECT_EQ(model.legs_armor_offset().value(), Vec2F(2, 2));

        auto config = model.humanoid_config(false);
        ASSERT_TRUE(config);
        auto custom =
            Humanoid::create(**root,
                             json_merge(*config, JsonObject{{"headArmorOffsetPart", "rack"},
                                                            {"headArmorOffsetPartPoint", "hat"},
                                                            {"chestArmorOffsetPart", "rack"},
                                                            {"chestArmorOffsetPartPoint", "badge"},
                                                            {"legsArmorOffsetPart", "rack"},
                                                            {"legsArmorOffsetPartPoint", "belt"},
                                                            {"backArmorOffsetPart", "rack"},
                                                            {"backArmorOffsetPartPoint", "pack"}}));
        ASSERT_TRUE(custom) << custom.error().what();
        (*custom)->set_facing_direction(Direction::Right);
        EXPECT_EQ((*custom)->head_armor_offset().value(), Vec2F(2, 2));
        EXPECT_EQ((*custom)->chest_armor_offset().value(), Vec2F(3, 2));
        EXPECT_EQ((*custom)->legs_armor_offset().value(), Vec2F(4, 2));
        EXPECT_EQ((*custom)->back_armor_offset().value(), Vec2F(5, 2));
        ASSERT_TRUE(
            (*custom)->set_humanoid_parameters(JsonObject{{"backArmorOffsetPartPoint", "broken"}}));
        ASSERT_TRUE((*custom)->load_animation());
        EXPECT_FALSE((*custom)->back_armor_offset());

        String const icon = "/interface/inventory/portrait.png";
        JsonObject frames{{"body", icon}, {"frontSleeve", icon}, {"backSleeve", icon}};
        auto chest =
            ChestArmor::create(**root,
                               JsonObject{{"itemName", "anchored-chest"},
                                          {"rarity", "common"},
                                          {"inventoryIcon", icon},
                                          {"maleFrames", frames},
                                          {"femaleFrames", frames}},
                               "/items/",
                               JsonObject{{"humanoidAnimationTags",
                                           JsonObject{{"fabric<slot>", "<fabric>"},
                                                      {"file<slot>",
                                                       "<directory><style>-<gender>.png"}}}});
        ASSERT_TRUE(chest) << chest.error().what();
        for (bool missingPart : {false, true}) {
            JsonObject override{{"chestArmorOffsetPartPoint", "absent"}};
            if (missingPart)
                override.set("chestArmorOffsetPart", "absent");
            ASSERT_TRUE(model.set_humanoid_parameters(std::move(override)));
            ASSERT_TRUE(model.load_animation());
            ASSERT_TRUE(model.set_identity(identity));
            constexpr float ANGLE = std::numbers::pi_v<float> / 2;
            model.set_rotation(ANGLE);
            EXPECT_EQ(model.chest_armor_offset().value(), Vec2F(1, 2).rotate(ANGLE));
            ASSERT_TRUE(model.set_wearable_from_chest(0, **chest, identity.gender));
            ASSERT_TRUE(model.prepare_animator_pose());
            auto animator = model.networked_animator();
            ASSERT_TRUE(animator);
            EXPECT_EQ(animator->get().apply_part_tags("anchor", "<fabric1>").value(),
                      missingPart ? String("base") : String("shared"));
            EXPECT_EQ(animator->get().apply_part_tags("anchor", "<file1>").value(),
                      "/items/coat-male.png");
            ASSERT_TRUE(model.remove_wearable(0));
        }
    });

const GameTestRegistration ANIMATOR_INCLUDE_CHAIN(
    "HumanoidRenderTest", "AnimatorAllowsSharedIncludesAndRejectsCycles", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directories(overlay)),
                           "create include asset directory"))
            return;
        auto asset = [&](String const& file, String const& contents) {
            return fixture.check(bool(File::write_file(contents, File::relative_to(overlay, file))),
                                 "write animator include");
        };
        if (!asset("cycle-a.config", R"({"includes":["cycle-b.config"]})") ||
            !asset("cycle-b.config", R"({"includes":["cycle-a.config"]})") ||
            !asset("shared.config", R"({"transformationGroups":{"inherited":{}}})") ||
            !asset("left.config", R"({"includes":["shared.config"]})") ||
            !asset("right.config", R"({"includes":["shared.config"]})"))
            return;
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        if (!fixture.check(bool(root), "open private include root"))
            return;
        auto cyclic =
            NetworkedAnimator::create(**root,
                                      JsonObject{{"version", 1},
                                                 {"includes", JsonArray{"cycle-a.config"}}});
        if (!fixture.check(!cyclic &&
                               std::string_view(cyclic.error().what())
                                   .contains(
                                       "/cycle-a.config -> /cycle-b.config -> /cycle-a.config"),
                           "report the active include chain"))
            return;
        auto shared =
            NetworkedAnimator::create(**root, JsonObject{{"version", 1},
                                                         {"includes", JsonArray{"left.config",
                                                                                "right.config"}}});
        fixture.check(shared && (*shared)->has_transformation_group("inherited"),
                      "shared includes contribute their groups");
    });

const GameTestRegistration ANIMATOR_SEMANTIC_SAMPLING(
    "HumanoidRenderTest", "AnimatorSampleDrivesGeometryLightsAndScopedOverrides",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "transformationGroups":{"moving":{}},
      "rotationGroups":{"aim":{"angularVelocity":2,"rotationCenter":[1,2]}},
      "animatedParts":{
        "stateTypes":{"movement":{"default":"walk","states":{
          "walk":{"frames":2,"cycle":1,"mode":"loop"},
          "stop":{"frames":1,"cycle":1}
        }}},
        "parts":{"body":{
          "properties":{"transformationGroups":["moving"],"testPoint":[0,0]},
          "partStates":{"movement":{"walk":{
            "properties":{"interpolated":true},
            "frameProperties":{"transforms":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[4,0]]]]}
          }}}
        }}
      },
      "lights":{
        "glow":{"position":[0,0],"color":[255,255,255],"anchorPart":"body"},
        "beam":{"position":[2,1],"pointLight":true,"pointAngle":-30,"pointBeam":0.75,"beamAmbience":0.25,
                "rotationGroup":"aim","rotationCenter":[2,0]},
        "rim":{"position":[2,2],"pointLight":true,"pointAngle":30,"rotationGroup":"aim"},
        "zBroken":{"active":false,"anchorPart":"missing"}
      }
    })");
        ASSERT_TRUE(config);
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        auto line = Drawable::make_line(Line2F({0, 0}, {1, 0}), 1, Color::PALETTE_WHITE);
        animator.set_part_drawables("body", {line});
        NetworkedAnimator::DynamicTarget events;
        ASSERT_TRUE(animator.update(.1f, std::ref(events)));
        ASSERT_TRUE(animator.translate_transformation_group("moving", {2, 0}));
        ASSERT_TRUE(animator.rotate_group("aim", 1.f));
        ASSERT_TRUE(animator.update(.25f, std::ref(events)));
        auto logicalTimer = animator.state_timer("movement");
        ASSERT_TRUE(logicalTimer);
        animator.set_local_tag("pose", "logical");
        for (int repeat = 0; repeat != 3; ++repeat) {
            auto sample = animator.sample(.5f);
            auto other = animator.sample(.1f);
            auto otherPoint = other.part_point("body", "testPoint");
            ASSERT_TRUE(otherPoint);
            ASSERT_TRUE(*otherPoint);
            EXPECT_NEAR((**otherPoint)[0], 1.2f, 1e-5f);
            auto timer = sample.state_timer("movement");
            ASSERT_TRUE(timer);
            EXPECT_NEAR(*timer, .225f, 1e-5f);
            auto angle = sample.current_rotation_angle("aim");
            ASSERT_TRUE(angle);
            EXPECT_NEAR(*angle, .25f, 1e-5f);
            auto point = sample.part_point("body", "testPoint");
            ASSERT_TRUE(point);
            ASSERT_TRUE(*point);
            EXPECT_NEAR((**point)[0], 2.8f, 1e-5f);
            auto drawables = sample.drawables();
            ASSERT_TRUE(drawables) << drawables.error().what();
            ASSERT_EQ(drawables->size(), 1u);
            auto expected = line;
            expected.transform(Mat3F::translation({2.8f, 0}));
            EXPECT_NEAR((*drawables)[0].position[0], expected.position[0], 1e-5f);
            constexpr float PI = std::numbers::pi_v<float>;
            Vec2F const translation{3, -4};
            auto lights = sample.light_sources(translation);
            if (!fixture.check(bool(lights), "sampled animator lights") ||
                !fixture.check(lights->size() == 3u, "three active lights in animator order"))
                return;
            auto const& beam = (*lights)[0];
            auto checkNear = [&](float actual, float expected, std::string_view what,
                                 std::source_location at = std::source_location::current()) {
                fixture.check(std::abs(actual - expected) <= 1e-5f, what, at);
            };
            fixture.check(beam.type == LightType::Point, "beam is a point light");
            fixture.check(beam.pointBeam == .75f, "configured beam strength");
            fixture.check(beam.beamAmbience == .25f, "configured beam ambience");
            checkNear(beam.position[0], 5.f - std::sin(.25f), "beam x uses the overridden pivot");
            checkNear(beam.position[1], -4.f + std::cos(.25f), "beam y uses the overridden pivot");
            checkNear(beam.beamAngle, -PI / 6 + .25f, "beam angle includes sampled rotation");
            checkNear((*lights)[1].position[0], 5.8f, "glow tracks the animated anchor");
            checkNear((*lights)[2].position[0], 4.f + std::cos(.25f),
                      "rim x uses the inherited pivot");
            checkNear((*lights)[2].position[1], -2.f + std::sin(.25f),
                      "rim y uses the inherited pivot");
            checkNear((*lights)[2].beamAngle, PI / 6 + .25f, "rim angle includes sampled rotation");

            animator.set_zoom(2);
            animator.set_flipped(true, 1);
            List<LightSource> appended{beam};
            if (!fixture.check(bool(sample.append_light_sources(appended, translation)),
                               "append flipped sampled lights") ||
                !fixture.check(appended.size() == 4u, "three lights were appended"))
                return;
            fixture.check(appended[0].position == beam.position,
                          "append preserves the existing light");
            checkNear(appended[1].position[0], 1.f + 2.f * std::sin(.25f),
                      "flipped beam x uses the global center and zoom");
            checkNear(appended[1].position[1], -4.f + 2.f * std::cos(.25f),
                      "flipped beam y uses global zoom");
            checkNear(appended[1].beamAngle, -PI - beam.beamAngle, "flipped negative beam angle");
            checkNear(appended[2].position[0], -.6f,
                      "flipped glow still tracks the animated anchor");
            checkNear(appended[3].beamAngle, PI - (*lights)[2].beamAngle,
                      "flipped positive beam angle");
            auto logicalLights = animator.light_sources(translation);
            if (!fixture.check(bool(logicalLights), "logical animator lights") ||
                !fixture.check(logicalLights->size() == 3u, "three active logical lights"))
                return;
            checkNear((*logicalLights)[0].position[0], 1.f + 2.f * std::sin(.5f),
                      "logical beam uses current rather than sampled rotation");
            checkNear((*logicalLights)[0].beamAngle, -PI + PI / 6 - .5f,
                      "logical flipped beam angle");
            if (!fixture.check(bool(animator.set_light_active("zBroken", true)),
                               "enable the invalid light"))
                return;
            ASSERT_TRUE(sample.append_light_sources(appended, translation));
            ASSERT_EQ(appended.size(), 7u);
            EXPECT_EQ(appended[0].position, beam.position);
            for (std::size_t i = 1; i <= 3; ++i)
                EXPECT_EQ(appended[i + 3].position, appended[i].position);
            if (!fixture.check(bool(animator.set_light_active("zBroken", false)),
                               "disable the invalid light"))
                return;
            animator.set_flipped(false);
            animator.set_zoom(1);
            ASSERT_TRUE(sample.set_local_state("movement", "stop"));
            EXPECT_FALSE(sample.set_local_state("movement", "missing"));
            sample.set_local_tag("pose", "sampled");
            auto sampledTag = sample.apply_part_tags("body", "<pose>");
            auto otherTag = other.apply_part_tags("body", "<pose>");
            auto logicalTag = animator.apply_part_tags("body", "<pose>");
            ASSERT_TRUE(sampledTag);
            ASSERT_TRUE(otherTag);
            ASSERT_TRUE(logicalTag);
            EXPECT_EQ(*sampledTag, "sampled");
            EXPECT_EQ(*otherTag, "logical");
            EXPECT_EQ(*logicalTag, "logical");
            ASSERT_TRUE(sample.translate_local_transformation_group("moving", {10, 0}));
            auto state = sample.state("movement");
            ASSERT_TRUE(state);
            EXPECT_EQ(*state, "stop");
            {
                auto nested = sample;
                auto inherited = nested.state("movement");
                ASSERT_TRUE(inherited);
                EXPECT_EQ(*inherited, "stop");
                EXPECT_FLOAT_EQ(nested.interpolation(), .5f);
            }
            auto untouched = other.part_point("body", "testPoint");
            ASSERT_TRUE(untouched);
            ASSERT_TRUE(*untouched);
            EXPECT_NEAR((**untouched)[0], 1.2f, 1e-5f);
            auto logicalState = animator.state("movement");
            auto logicalLocal = animator.get_local_transformation_group("moving");
            ASSERT_TRUE(logicalState);
            ASSERT_TRUE(logicalLocal);
            EXPECT_EQ(*logicalState, "walk");
            EXPECT_EQ(*logicalLocal, Mat3F::identity());
            sample.set_part_drawables("body", std::nullopt);
            auto hidden = sample.drawables();
            auto untouchedDrawables = other.drawables();
            ASSERT_TRUE(hidden);
            ASSERT_TRUE(untouchedDrawables);
            EXPECT_TRUE(hidden->empty());
            EXPECT_EQ(untouchedDrawables->size(), 1u);
        }
        auto timer = animator.state_timer("movement");
        ASSERT_TRUE(timer);
        EXPECT_FLOAT_EQ(*timer, *logicalTimer);
        auto state = animator.state("movement");
        ASSERT_TRUE(state);
        EXPECT_EQ(*state, "walk");
        auto local = animator.get_local_transformation_group("moving");
        ASSERT_TRUE(local);
        EXPECT_FLOAT_EQ(local->transform_point(Vec2F{})[0], 0);
        EXPECT_TRUE(events.pull_new_audios().empty());
        EXPECT_TRUE(events.pull_new_particles().empty());
        ASSERT_TRUE(animator.rotate_group("aim", -2.f, true));
        auto sample = animator.sample(0);
        auto angle = sample.current_rotation_angle("aim");
        ASSERT_TRUE(angle);
        EXPECT_FLOAT_EQ(*angle, -2.f);
    });

const GameTestRegistration SAMPLED_PART_TRANSFORM_OVERRIDES(
    "HumanoidRenderTest", "SharedSampleTransformOverridesReachAnchorsAndConsumers",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "transformationGroups":{"moving":{}},
      "animatedParts":{
        "stateTypes":{"pose":{"default":"idle","states":{
          "idle":{"frames":1,"cycle":1,"properties":{"moving":[["reset"],["translate",[1,0]]]}},
          "shifted":{"frames":1,"cycle":1,"properties":{"moving":[["reset"],["translate",[3,0]]]}},
          "badGroup":{"frames":1,"cycle":1},
          "badAnchor":{"frames":1,"cycle":1}
        }}},
        "parts":{
          "parent":{
            "properties":{"offset":[2,0],"transformationGroups":["moving"]},
            "partStates":{"pose":{
              "idle":{},
              "shifted":{"properties":{"offset":[4,0]}},
              "badGroup":{"properties":{"transformationGroups":["missing"]}},
              "badAnchor":{}
            }}
          },
          "child":{
            "properties":{"anchorPart":"parent","offset":[0,3],"point":[1,0],"poly":[[0,0],[1,0],[0,1]]},
            "partStates":{"pose":{
              "idle":{},"shifted":{},"badGroup":{},
              "badAnchor":{"properties":{"anchorPart":"missing"}}
            }}
          }
        }
      },
      "lights":{"glow":{"active":true,"position":[0,0],"color":[255,255,255],"anchorPart":"child"}}
    })");
        ASSERT_TRUE(config);
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        ASSERT_TRUE(animator.update(0, {}));
        auto line = Drawable::make_line(Line2F({0, 0}, {1, 0}), 1, Color::PALETTE_WHITE);
        animator.set_part_drawables("child", {line});
        auto expectVec = [](Vec2F const& actual, Vec2F const& expected) {
            EXPECT_NEAR(actual[0], expected[0], 1e-5f);
            EXPECT_NEAR(actual[1], expected[1], 1e-5f);
        };
        auto expectPose = [&](NetworkedAnimator::Sample const& view, Mat3F const& parent,
                              Mat3F const& global = Mat3F::identity()) {
            auto child = parent * Mat3F::translation({0, 3});
            // Query the child first so the parent's transformation is also reached recursively.
            auto childTransform = view.part_transformation("child");
            auto parentTransform = view.part_transformation("parent");
            ASSERT_TRUE(childTransform);
            ASSERT_TRUE(parentTransform);
            for (auto point : {Vec2F{}, Vec2F{1, 0}, Vec2F{0, 1}}) {
                expectVec(childTransform->transform_point(point), child.transform_point(point));
                expectVec(parentTransform->transform_point(point), parent.transform_point(point));
            }
            auto final = global * child;
            auto point = view.part_point("child", "point");
            auto poly = view.part_poly("child", "poly");
            auto lights = view.light_sources();
            auto drawables = view.drawables();
            ASSERT_TRUE(point);
            ASSERT_TRUE(*point);
            ASSERT_TRUE(poly);
            ASSERT_TRUE(*poly);
            ASSERT_TRUE(lights);
            ASSERT_EQ(lights->size(), 1u);
            ASSERT_TRUE(drawables);
            ASSERT_EQ(drawables->size(), 1u);
            expectVec(**point, final.transform_point(Vec2F{1, 0}));
            ASSERT_EQ((**poly).sides(), 3u);
            expectVec((**poly)[0], final.transform_point(Vec2F{0, 0}));
            expectVec((**poly)[1], final.transform_point(Vec2F{1, 0}));
            expectVec((**poly)[2], final.transform_point(Vec2F{0, 1}));
            expectVec((*lights)[0].position, final.transform_point(Vec2F{0, 0}));
            auto expectedLine = line;
            expectedLine.transform(final);
            ASSERT_TRUE((*drawables)[0].is_line());
            expectVec((*drawables)[0].position, expectedLine.position);
            expectVec((*drawables)[0].line_part().line.min(), expectedLine.line_part().line.min());
            expectVec((*drawables)[0].line_part().line.max(), expectedLine.line_part().line.max());
        };
        auto idle = Mat3F::translation({3, 0});
        for (int reuse = 0; reuse != 2; ++reuse) {
            auto sample = animator.sample(.5f);
            auto independent = animator.sample(.5f);
            expectPose(sample, idle);
            expectPose(independent, idle);
            {
                auto shared = sample;
                ASSERT_TRUE(shared.translate_local_transformation_group("moving", {5, 2}));
                auto translated = Mat3F::translation({5, 2}) * idle;
                expectPose(sample, translated);
                expectPose(shared, translated);
                ASSERT_TRUE(
                    shared.rotate_local_transformation_group("moving",
                                                             std::numbers::pi_v<float> / 2));
                expectPose(sample, Mat3F::rotation(std::numbers::pi_v<float> / 2) * translated);
                ASSERT_TRUE(shared.reset_local_transformation_group("moving"));
                expectPose(sample, idle);
                ASSERT_TRUE(shared.set_local_state("pose", "shifted"));
                expectPose(sample, Mat3F::translation({7, 0}));
                EXPECT_FALSE(shared.set_local_state("pose", "missing"));
                EXPECT_FALSE(shared.translate_local_transformation_group("missing", {5, 2}));
                EXPECT_FALSE(shared.rotate_local_transformation_group("missing", 1));
                EXPECT_FALSE(shared.reset_local_transformation_group("missing"));
                EXPECT_FALSE(shared.part_transformation("missing"));
                expectPose(sample, Mat3F::translation({7, 0}));
                ASSERT_TRUE(shared.set_local_state("pose", "badGroup"));
                EXPECT_FALSE(sample.part_transformation("child"));
                ASSERT_TRUE(shared.set_local_state("pose", "badAnchor"));
                EXPECT_FALSE(sample.part_transformation("child"));
                ASSERT_TRUE(shared.set_local_state("pose", "idle"));
                expectPose(sample, idle);
            }
            expectPose(independent, idle);
            auto logical = animator.part_transformation("child");
            auto logicalState = animator.state("pose");
            auto logicalGroup = animator.get_local_transformation_group("moving");
            ASSERT_TRUE(logical);
            ASSERT_TRUE(logicalState);
            ASSERT_TRUE(logicalGroup);
            expectVec(logical->transform_point(Vec2F{0, 0}), {3, 3});
            EXPECT_EQ(*logicalState, "idle");
            EXPECT_EQ(*logicalGroup, Mat3F::identity());
            animator.set_zoom(2);
            animator.set_flipped(true);
            auto global = Mat3F::scaling(Vec2F{-1, 1}) * Mat3F::scaling(2.f);
            expectPose(sample, idle, global);
            expectPose(independent, idle, global);
            animator.set_flipped(false);
            animator.set_zoom(1);
            // Leave both state and local group overrides behind before the slot is reused.
            ASSERT_TRUE(sample.set_local_state("pose", "shifted"));
            ASSERT_TRUE(sample.translate_local_transformation_group("moving", {20, 0}));
            expectPose(sample, Mat3F::translation({27, 0}));
        }
    });

const GameTestRegistration ANIMATOR_ANCHOR_CYCLES(
    "HumanoidRenderTest", "DynamicAnimatorAnchorsDetectOnlyActiveCyclesAndRetry",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "animatedParts":{
        "stateTypes":{"pose":{"default":"idle","states":{
          "idle":{"frames":1,"cycle":1},
          "self":{"frames":1,"cycle":1},
          "looping":{"frames":2,"cycle":1,"mode":"loop"}
        }}},
        "parts":{
          "root":{"properties":{"offset":[3,0]}},
          "pivot":{"properties":{"offset":[1,0],"anchorPart":"root"},"partStates":{"pose":{
            "self":{"properties":{"anchorPart":"pivot"}},
            "looping":{"frameProperties":{"anchorPart":["root","tail"]}}
          }}},
          "tail":{"properties":{"offset":[0,2],"anchorPart":"pivot","point":[0,0]}},
          "sibling":{"properties":{"offset":[0,4],"anchorPart":"pivot"}}
        }
      },
      "lights":{"glow":{"active":true,"position":[0,0],"color":[255,255,255],"anchorPart":"tail"}},
      "particleEmitters":{
        "attached":{"anchorPart":"tail","particles":[{"particle":{"type":"text","text":"tail"}}]},
        "badAnchor":{"anchorPart":"absent","particles":[{"particle":{"type":"text","text":"bad"}}]},
        "badGroup":{"transformationGroups":["absent"],"particles":[{"particle":{"type":"text"}}]},
        "badRotation":{"rotationGroup":"absent","particles":[{"particle":{"type":"text"}}]},
        "badVariance":{"emissionRateVariance":-2,"active":true,"particles":[{"particle":{"type":"text"}}]},
        "invalid":{"particles":false},
        "mixed":{"anchorPart":"root","particles":[
          {"particle":{"type":"text","text":"first"}},
          {"particle":"missing-animator-particle"},
          {"particle":{"type":"text","text":"bad"},"offset":false},
          {"particle":{"type":"text","text":"last"},"offset":[0,3]}
        ]}
      }
    })");
        if (!fixture.check(bool(config), "parse dynamic anchor animation"))
            return;
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        if (!fixture.check(bool(made), "create dynamic anchor animator"))
            return;
        auto& animator = **made;
        auto checkPosition = [&](std::expected<Mat3F, StarException> const& transform,
                                 Vec2F expected, std::string_view context) {
            if (fixture.check(bool(transform), context))
                EXPECT_EQ(transform->transform_point(Vec2F{}), expected) << context;
        };
        {
            std::optional<NetworkedAnimator::Sample> shared;
            {
                auto sample = animator.sample(1.f);
                shared.emplace(sample);
                checkPosition(sample.part_transformation("tail"), {4, 2}, "cache acyclic tail");
                checkPosition(sample.part_transformation("sibling"), {4, 4},
                              "shared parent is not a cycle");
                if (!fixture.check(shared->set_local_state("pose", "self") == true,
                                   "enter self anchor through sample copy"))
                    return;
                auto failed = sample.part_transformation("tail");
                fixture.check(!failed && std::string_view(failed.error().what())
                                             .contains("tail -> pivot -> pivot"),
                              "self cycle invalidates cached descendant and reports the full path");
            }
            auto independent = animator.sample(1.f);
            checkPosition(independent.part_transformation("tail"), {4, 2},
                          "independent sample remains acyclic");
            auto failed = shared->part_transformation("tail");
            fixture.check(!failed && std::string_view(failed.error().what())
                                         .contains("tail -> pivot -> pivot"),
                          "copied sample keeps its slot after the original is destroyed");
            if (!fixture.check(shared->set_local_state("pose", "idle") == true,
                               "restore acyclic sampled pose"))
                return;
            checkPosition(shared->part_transformation("tail"), {4, 2},
                          "same sample retries self cycle successfully");
        }
        NetworkedAnimator::DynamicTarget events;
        for (std::string_view name :
             {"attached", "badAnchor", "badGroup", "badRotation", "invalid", "mixed"})
            ASSERT_TRUE(animator.burst_particle_emitter(name)) << name;
        ASSERT_TRUE(animator.set_state("pose", "looping"));
        ASSERT_TRUE(animator.update(.6f, std::ref(events)));
        auto particles = events.pull_new_particles();
        ASSERT_EQ(particles.size(), 2u);
        EXPECT_EQ(particles[0].string, "first");
        EXPECT_EQ(particles[0].position, Vec2F(3, 0));
        EXPECT_EQ(particles[1].string, "last");
        EXPECT_EQ(particles[1].position, Vec2F(3, 3));
        auto logicalFailed = animator.part_transformation("tail");
        fixture.check(!logicalFailed && std::string_view(logicalFailed.error().what())
                                            .contains("tail -> pivot -> tail"),
                      "logical frame reports the mutual anchor cycle");
        {
            auto previous = animator.sample(.25f);
            auto cyclic = animator.sample(1.f);
            checkPosition(previous.part_transformation("tail"), {4, 2},
                          "earlier sampled frame is acyclic");
            auto failed = cyclic.part_point("tail", "point");
            fixture.check(!failed && std::string_view(failed.error().what())
                                         .contains("tail -> pivot -> tail"),
                          "sample point query reports its cyclic frame");
            auto lights = cyclic.light_sources();
            ASSERT_TRUE(lights);
            EXPECT_TRUE(lights->empty()) << "omit only the cyclic light, not the sampled pose";
            if (!fixture.check(cyclic.set_local_state("pose", "idle") == true,
                               "restore acyclic sampled frame"))
                return;
            checkPosition(cyclic.part_transformation("sibling"), {4, 4},
                          "valid sibling after sampled cycle");
            checkPosition(cyclic.part_transformation("tail"), {4, 2},
                          "valid descendant after sampled cycle");
            fixture.check(!animator.part_transformation("tail"),
                          "sample repair does not rewrite logical pose");
        }
        ASSERT_TRUE(animator.update(.5f, std::ref(events)));
        EXPECT_TRUE(events.pull_new_particles().empty()) << "cyclic frame did not defer its burst";
        ASSERT_TRUE(animator.burst_particle_emitter("attached"));
        ASSERT_TRUE(animator.update(0, std::ref(events)));
        auto restored = events.pull_new_particles();
        ASSERT_EQ(restored.size(), 1u);
        EXPECT_EQ(restored.front().string, "tail");
        EXPECT_EQ(restored.front().position, Vec2F(4, 2));
        if (!fixture.check(animator.set_state("pose", "idle") == true,
                           "restore acyclic logical pose"))
            return;
        checkPosition(animator.part_transformation("tail"), {4, 2},
                      "same animator retries cycle successfully");
        checkPosition(animator.sample(1.f).part_transformation("tail"), {4, 2},
                      "reused sample slot remains valid");
    });

const GameTestRegistration ANIMATOR_TRANSFORM_CIRCUITS(
    "HumanoidRenderTest", "AnimatorFaultsRetryChangedPosesWithoutReplayingBursts",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
          "animatedParts":{
            "stateTypes":{"pose":{"default":"blink","states":{
              "blink":{"frames":2,"cycle":1,"mode":"loop"},"fixed":{}
            }}},
            "parts":{"pivot":{"properties":{"offset":[2,3]},"partStates":{"pose":{
              "blink":{"frameProperties":{"anchorPart":["pivot","base"]}}
            }}},"base":{"properties":{"offset":[1,0]}}}
          },
          "lights":{"bad":{"anchorPart":"pivot"},"ok":{"position":[7,8]},
                    "zMissing":{"active":false,"rotationGroup":"missingCircuitProbeRotation"}},
          "particleEmitters":{
            "bad":{"anchorPart":"pivot","particles":[{"particle":{"type":"text","text":"pivot"}}]},
            "ok":{"particles":[{"particle":{"type":"text","text":"ok"}}]}
          }
        })");
        ASSERT_TRUE(config);
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        auto& logger = fixture.root().logger();
        class WarningProbe final : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view message, LogLevel level) override {
                if (level == LogLevel::Warn && message.contains("Transforming animator light") &&
                    rejectLights.load())
                    return std::unexpected(StarException("light warning unavailable"));
                return {};
            }
            std::atomic<bool> rejectLights = false;
        };
        auto probe = std::make_shared<WarningProbe>();
        probe->set_level(LogLevel::Warn);
        logger.add_sink(probe);
        auto remove = make_scope_exit([&] { logger.remove_sink(probe); });
        auto before = logger.last_fault_id();
        NetworkedAnimator::DynamicTarget events;
        for (unsigned i = 0; i < 6; ++i) {
            ASSERT_TRUE(animator.burst_particle_emitter("bad"));
            ASSERT_TRUE(animator.burst_particle_emitter("ok"));
            ASSERT_TRUE(animator.update(0, std::ref(events)));
            auto emitted = events.pull_new_particles();
            ASSERT_EQ(emitted.size(), 1u);
            EXPECT_EQ(emitted.front().string, "ok");
            auto lights = animator.sample(1.f).light_sources();
            ASSERT_TRUE(lights);
            ASSERT_EQ(lights->size(), 1u);
            EXPECT_EQ(lights->front().position, Vec2F(7, 8));
        }
        auto faults = logger.recent_faults();
        for (auto operation :
             {"Transforming animator light", "Transforming animator particle emitter"}) {
            auto fault = std::ranges::find_if(faults, [&](auto const& record) {
                return record.id > before && record.operation == operation;
            });
            ASSERT_NE(fault, faults.end()) << operation;
            EXPECT_EQ(fault->count, 3u);
            EXPECT_EQ(fault->trips, 1u);
        }
        EXPECT_FALSE(animator.part_transformation("pivot"));
        // A sibling with a different, failing diagnostic must still reach the sink.
        // Infrastructure failure rolls back the healthy prefix of this append.
        ASSERT_TRUE(animator.set_light_active("zMissing", true));
        List<LightSource> lightsBefore;
        probe->rejectLights = true;
        auto failure = animator.sample(1.f).append_light_sources(lightsBefore);
        probe->rejectLights = false;
        ASSERT_FALSE(failure);
        EXPECT_TRUE(failure.error().what().contains("light warning unavailable"));
        EXPECT_TRUE(lightsBefore.empty());
        ASSERT_TRUE(animator.set_light_active("zMissing", false));
        {
            auto repaired = animator.sample(1.f);
            ASSERT_TRUE(repaired.set_local_state("pose", "fixed"));
            auto lights = repaired.light_sources();
            ASSERT_TRUE(lights);
            ASSERT_EQ(lights->size(), 2u);
            EXPECT_EQ(lights->front().position, Vec2F(2, 3));
        }
        ASSERT_TRUE(animator.update(.6f, std::ref(events)));
        EXPECT_TRUE(events.pull_new_particles().empty());
        ASSERT_TRUE(animator.burst_particle_emitter("bad"));
        ASSERT_TRUE(animator.update(0, std::ref(events)));
        auto emitted = events.pull_new_particles();
        ASSERT_EQ(emitted.size(), 1u);
        EXPECT_EQ(emitted.front().string, "pivot");
        EXPECT_EQ(emitted.front().position, Vec2F(3, 3));
    });

const GameTestRegistration HUMANOID_SEMANTIC_SAMPLING(
    "HumanoidRenderTest", "LegacyAndAnimatorHumanoidsSamplePoseWithoutAdvancing",
    [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(config);
        auto legacy = config->erase("animation");
        ASSERT_TRUE(legacy);
        for (auto const& mode : {*legacy, *config}) {
            auto made = Humanoid::create(fixture.root(), mode);
            ASSERT_TRUE(made);
            auto& humanoid = **made;
            ASSERT_TRUE(humanoid.set_identity(HumanoidIdentity{}));
            ASSERT_TRUE(humanoid.animate(1.f / 60, {}));
            humanoid.set_rotation(1.f);
            ASSERT_TRUE(humanoid.animate(1.f / 60, {}));
            auto previous = humanoid.render(false, true, 0);
            auto middle = humanoid.render(false, true, .5f);
            auto current = humanoid.render(false, true, 1);
            auto repeated = humanoid.render(false, true, .5f);
            ASSERT_TRUE(previous);
            ASSERT_TRUE(middle);
            ASSERT_TRUE(current);
            ASSERT_TRUE(repeated);
            EXPECT_EQ(*middle, *repeated);
            EXPECT_NE(*previous, *current);
            // Compare with a semantic rotation of the same fixed idle pose, not a
            // drawable-by-index blend. Sprite identity remains authored by the pose.
            Drawable::rotate_all(*previous, .5f);
            Drawable::rebase_all(*previous);
            ASSERT_EQ(previous->size(), middle->size());
            for (std::size_t i = 0; i != previous->size(); ++i) {
                if ((*previous)[i].is_image() && (*middle)[i].is_image()) {
                    EXPECT_EQ((*previous)[i].image_part().image, (*middle)[i].image_part().image);
                    EXPECT_NEAR((*previous)[i].position[0], (*middle)[i].position[0], 1e-5f);
                    EXPECT_NEAR((*previous)[i].position[1], (*middle)[i].position[1], 1e-5f);
                }
            }
            EXPECT_EQ(humanoid.state(), Humanoid::Idle);
            EXPECT_EQ(humanoid.emote_state(), HumanoidEmote::Idle);
        }
    });

const GameTestRegistration PLAYER_PRESENTATION_EVENTS(
    "HumanoidRenderTest", "PlayerEventsAreTickOwnedAndInvisibleEventsAreDiscarded",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        PlayerWorldContext setup;
        auto initialized = setup.init(root);
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto& player = *setup.player;
        ASSERT_TRUE(player.move_to(Vec2F(1024, 1024)));

        struct Events : NullRenderCallback {
            unsigned particles = 0;
            unsigned audios = 0;
            float alpha = 1.0f;
            PresentationContext presentation() const override {
                return PresentationContext(alpha);
            }
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                if (particle.string == "presentation-event-fixture")
                    ++particles;
                return {};
            }
            std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance>) override {
                ++audios;
                return {};
            }
        } events;
        NullRenderCallback discard;
        ASSERT_TRUE(player.collect_render_events(discard));
        Particle particle;
        particle.string = "presentation-event-fixture";
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto sounds = (*assets)->scan("/sfx/", ".ogg");
        ASSERT_TRUE(sounds);
        ASSERT_FALSE(sounds->empty());
        std::sort(sounds->begin(), sounds->end());
        ASSERT_TRUE(player.add_particles({particle}));
        ASSERT_TRUE(player.add_sound(sounds->front()));
        constexpr std::uint64_t GAMEPLAY_SEED = 0x50524553454e54;
        root.random().seed(GAMEPLAY_SEED);
        RandomSource untouchedGameplay(GAMEPLAY_SEED);
        for (float alpha : {0.0f, 0.25f, 0.75f, 1.0f, 0.5f}) {
            events.alpha = alpha;
            auto geometry = player.render(events);
            ASSERT_TRUE(geometry) << geometry.error().what();
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64())
                << "geometry alpha=" << alpha;
            auto lighting = player.render_light_sources(events);
            ASSERT_TRUE(lighting) << lighting.error().what();
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64())
                << "lighting alpha=" << alpha;
        }
        EXPECT_EQ(events.particles, 0u);
        EXPECT_EQ(events.audios, 0u);
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 1u);
        EXPECT_EQ(events.audios, 1u);
        ASSERT_TRUE(player.render(events));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 1u);
        EXPECT_EQ(events.audios, 1u);

        // A tick with no display render still delivers its effects exactly once.
        ASSERT_TRUE(player.add_particles({particle}));
        ASSERT_TRUE(player.add_sound(sounds->front()));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 2u);
        EXPECT_EQ(events.audios, 2u);
        ASSERT_TRUE(
            player.status_controller()
                .set_persistent_effects("presentationFixture",
                                        {StatModifier{StatValueModifier{"invisible", 1.0f}}}));
        ASSERT_TRUE(player.invisible());
        ASSERT_TRUE(player.add_particles({particle}));
        ASSERT_TRUE(player.add_sound(sounds->front()));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 2u);
        EXPECT_EQ(events.audios, 2u);
        ASSERT_TRUE(player.status_controller().clear_persistent_effects("presentationFixture"));
        ASSERT_FALSE(player.invisible());
        ASSERT_TRUE(player.render(events));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 2u);
        EXPECT_EQ(events.audios, 2u);

        auto lua = LuaRoot::create(root);
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context);
        auto callbacks =
            lua_bindings::make_movement_controller_callbacks(player.movement_controller());
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(context->set_callbacks("mcontroller", *callbacks));
        auto epoch = player.presentation_epoch();
        auto moved = context->eval<bool>(R"LUA(
      mcontroller.translate({0.1, 0})
      mcontroller.setXPosition(mcontroller.xPosition() + 0.1)
      return true
    )LUA");
        ASSERT_TRUE(moved);
        EXPECT_TRUE(*moved);
        EXPECT_EQ(player.presentation_epoch(), epoch);
        auto reset = context->eval<bool>("mcontroller.resetPresentation(); return true");
        ASSERT_TRUE(reset);
        EXPECT_TRUE(*reset);
        EXPECT_GT(player.presentation_epoch(), epoch);
        epoch = player.presentation_epoch();
        ASSERT_TRUE(player.move_to(Vec2F(1200, 1100)));
        EXPECT_GT(player.presentation_epoch(), epoch);
    });

const GameTestRegistration
    HIDDEN_LOOPING_PRESENTATION_AUDIO("HumanoidRenderTest",
                                      "HiddenPresentationDiscardsOneShotsButRetainsLoops",
                                      [](GameTest& fixture) {
                                          auto assets = fixture.root().assets();
                                          ASSERT_TRUE(assets);
                                          auto sounds = (*assets)->scan("/sfx/", ".ogg");
                                          ASSERT_TRUE(sounds);
                                          ASSERT_FALSE(sounds->empty());
                                          std::sort(sounds->begin(), sounds->end());
                                          auto sample = (*assets)->audio(sounds->front());
                                          ASSERT_TRUE(sample);
                                          auto oneShot = AudioInstance::create(**sample);
                                          auto loop = AudioInstance::create(**sample);
                                          ASSERT_TRUE(oneShot);
                                          ASSERT_TRUE(loop);
                                          (*loop)->set_loops(-1);
                                          List<std::shared_ptr<AudioInstance>> retained;
                                          NullRenderCallback hidden(retained);
                                          EXPECT_FALSE((*oneShot)->position());
                                          ASSERT_TRUE(hidden.add_audios({*oneShot}));
                                          ASSERT_TRUE((*oneShot)->position());
                                          EXPECT_EQ(*(*oneShot)->position(), Vec2F());
                                          EXPECT_TRUE(retained.empty());
                                          ASSERT_TRUE(hidden.add_audio(*loop));
                                          ASSERT_EQ(retained.size(), 1u);
                                          EXPECT_EQ(retained[0], *loop);
                                          // The original instance survives so animator position/volume/stop updates
                                          // while hidden still affect the instance eventually submitted on reveal.
                                          (*loop)->set_position(Vec2F(7, 9));
                                          EXPECT_EQ(*retained[0]->position(), Vec2F(7, 9));
                                          (*loop)->stop();
                                      });

const GameTestRegistration HELD_POSE_REBIND(
    "HumanoidRenderTest", "HeldPoseFollowsScriptChangesHandSwapsAndSuppression",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"(
            function init()
              activeItem.setBackArmFrame("rotation?multiply=ff0000")
              activeItem.setFrontArmFrame("rotation?multiply=ff0000")
            end
            function update()
              activeItem.setBackArmFrame("rotation?multiply=00ff00")
              activeItem.setFrontArmFrame("rotation?multiply=00ff00")
            end
        )"),
                                     File::relative_to(overlay, "hand-pose.lua")));
        auto root = headless_player_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext owner;
        ASSERT_TRUE(owner.init(**root));
        auto tools = ToolUser::create(**root);
        ASSERT_TRUE(tools);
        ASSERT_TRUE((*tools)->init(*owner.player));
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE((*tools)->uninit()); });
        auto made =
            Humanoid::create(**root, HumanoidIdentity{}, JsonObject{{"useAnimation", false}});
        ASSERT_TRUE(made) << made.error().what();
        auto& model = **made;
        model.set_facing_direction(Direction::Left);
        String const icon = "/interface/inventory/portrait.png";
        Json config = JsonObject{{"itemName", "handpose"},
                                 {"rarity", "common"},
                                 {"inventoryIcon", icon},
                                 {"animation", JsonObject{}},
                                 {"scripts", JsonArray{"/hand-pose.lua"}}};
        auto item = ActiveItem::create(**root, config, "/");
        ASSERT_TRUE(item) << item.error().what();
        auto check = [&](std::optional<ToolHand> hand, std::string_view directive) {
            ASSERT_TRUE((*tools)->setup_humanoid_hand_items(model, {}, {1, 0}));
            ASSERT_TRUE((*tools)->setup_humanoid_hand_item_drawables(model, .5f));
            EXPECT_EQ(model.hand_holding_item(ToolHand::Primary), hand == ToolHand::Primary);
            EXPECT_EQ(model.hand_holding_item(ToolHand::Alt), hand == ToolHand::Alt);
            auto rendered = model.render();
            ASSERT_TRUE(rendered) << rendered.error().what();
            unsigned icons = 0;
            unsigned tinted = 0;
            for (auto const& layer : *rendered) {
                if (!layer.is_image())
                    continue;
                auto const& image = layer.image_part().image;
                icons += image.basePath == icon;
                auto path = AssetPath::join(image);
                if (path.utf8().contains("?multiply=")) {
                    ++tinted;
                    EXPECT_EQ(image.basePath.utf8(), hand == ToolHand::Primary
                                                         ? "/humanoid/human/frontarm.png"
                                                         : "/humanoid/human/backarm.png");
                    EXPECT_TRUE(path.utf8().ends_with(directive));
                }
            }
            EXPECT_EQ(icons, hand ? 1u : 0u);
            EXPECT_EQ(tinted, hand ? 1u : 0u);
        };
        ASSERT_TRUE((*tools)->set_items(*item, {}));
        check(ToolHand::Primary, "?multiply=ff0000");
        ASSERT_TRUE((*tools)->tick(1.f / 60, false, {}));
        check(ToolHand::Primary, "?multiply=00ff00");
        ASSERT_TRUE((*tools)->set_items({}, *item));
        check(ToolHand::Alt, "?multiply=ff0000");
        (*tools)->suppress_items(true);
        check({}, {});
        (*tools)->suppress_items(false);
        check(ToolHand::Alt, "?multiply=ff0000");
        ASSERT_TRUE((*tools)->set_items({}, {}));
        check({}, {});
    });

const GameTestRegistration ARM_ROTATION_GROUP_ORDER(
    "HumanoidRenderTest", "ArmRotationPreservesGroupsOnBothSides", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto base = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(base) << base.error().what();
        auto animation = Json::parse(R"({
      "version":1,
      "transformationGroups":{"before":{},"after":{},"frontArmRotation":{},"backArmRotation":{}},
      "animatedParts":{
        "stateTypes":{
          "frontArm":{"default":"rotation","states":{"rotation":{},"plain":{},"broken":{}}},
          "backArm":{"default":"rotation","states":{"rotation":{}}}
        },
        "parts":{
          "anchor":{"properties":{"offset":[5,7]}},
          "frontHandItem":{"properties":{"offset":[5,9]},
            "partStates":{"frontArm":{"plain":{"properties":{"offset":[8,9]}}}}},
          "backHandItem":{"properties":{"offset":[-4,6]}},
          "frontArm":{"properties":{"anchorPart":"anchor","rotationCenter":[1,2]},
            "partStates":{"frontArm":{
              "rotation":{"properties":{"transformationGroups":["before","frontArmRotation","after"]}},
              "plain":{"properties":{"transformationGroups":["before","after"]}},
              "broken":{"properties":{"transformationGroups":["before","frontArmRotation","missing"]}}
            }}},
          "backArm":{"properties":{"anchorPart":"anchor","rotationCenter":[-1,1]},
            "partStates":{"backArm":{
              "rotation":{"properties":{"transformationGroups":["before","backArmRotation","after"]}}
            }}}
        }
      }
    })");
        ASSERT_TRUE(animation) << animation.error().what();
        auto config = base->set("animation", *animation);
        ASSERT_TRUE(config) << config.error().what();
        auto made = Humanoid::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& humanoid = **made;
        auto animator = humanoid.networked_animator();
        ASSERT_TRUE(animator);
        ASSERT_TRUE(animator->get().translate_transformation_group("before", {2, 3}));
        ASSERT_TRUE(animator->get().scale_transformation_group("after", Vec2F(2, 3)));
        // The supplied angle replaces each arm's stored transform rather than composing with it.
        ASSERT_TRUE(animator->get().translate_transformation_group("frontArmRotation", {100, 0}));
        ASSERT_TRUE(animator->get().translate_transformation_group("backArmRotation", {0, 100}));

        constexpr float ANGLE = std::numbers::pi_v<float> / 2;
        auto expectPosition = [&](ToolHand hand, Direction facing, Vec2F expected) {
            auto actual = humanoid.arm_position(hand, facing, ANGLE, {3, 4});
            ASSERT_TRUE(actual) << actual.error().what();
            EXPECT_NEAR((*actual)[0], expected[0], 1e-5f);
            EXPECT_NEAR((*actual)[1], expected[1], 1e-5f);
        };
        // Offset + pre-translation gives (5,7) relative to either center.
        // Quarter-turn to (-7,5), restore the center, scale, translate by anchor, then mirror.
        expectPosition(ToolHand::Primary, Direction::Left, {7, 28});
        expectPosition(ToolHand::Alt, Direction::Right, {-7, 28});
        expectPosition(ToolHand::Primary, Direction::Right, {-11, 25});
        expectPosition(ToolHand::Alt, Direction::Left, {11, 25});

        humanoid.set_hand_frame_overrides(ToolHand::Primary, "rotation", "plain");
        expectPosition(ToolHand::Alt, Direction::Right, {17, 34});  // No rotation marker.
        humanoid.set_hand_frame_overrides(ToolHand::Primary, "rotation", "broken");
        EXPECT_FALSE(humanoid.arm_position(ToolHand::Alt, Direction::Right, ANGLE, {3, 4}));

        auto expectOffset = [&](ToolHand hand, Direction facing, Vec2F expected) {
            EXPECT_EQ(humanoid.hand_offset(hand, facing), expected);
        };
        expectOffset(ToolHand::Primary, Direction::Right, {-3, 5});
        expectOffset(ToolHand::Alt, Direction::Right, {4, 7});
        ASSERT_TRUE(animator->get().set_local_state("frontArm", "plain"));
        expectOffset(ToolHand::Alt, Direction::Right, {7, 7});
        humanoid.set_hand_parameters(ToolHand::Primary, true, 0, 0, true, false, false);
        expectOffset(ToolHand::Primary, Direction::Right, {7, 7});
        expectOffset(ToolHand::Alt, Direction::Right, {-3, 5});
    });

const GameTestRegistration AUTHORED_ANIMATION_GROUP_SAMPLING(
    "HumanoidRenderTest", "SampledGroupCurvesRespectDiscreteAndInterpolatedFrames",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "transformationGroups":{"discrete":{"interpolated":false},"smooth":{"interpolated":true}},
      "animatedParts":{
        "stateTypes":{"body":{"default":"walk","states":{
          "walk":{"frames":2,"cycle":1,"mode":"loop","frameProperties":{
            "discrete":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[8,0]]]],
            "smooth":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[8,0]]]]
          }}
        }}},
        "parts":{"body":{"properties":{"transformationGroups":["discrete"],"point":[0,0]},
          "partStates":{"body":{"walk":{}}}}}
      }
    })");
        ASSERT_TRUE(config);
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        ASSERT_TRUE(animator.update(.4f, {}));
        ASSERT_TRUE(animator.update(.2f, {}));
        std::array const smoothGroups{String("smooth")};
        for (float alpha : {.25f, .75f, .25f}) {
            auto sample = animator.sample(alpha);
            auto opposite = animator.sample(1.f - alpha);
            auto otherFrame = opposite.state_frame("body");
            ASSERT_TRUE(otherFrame);
            EXPECT_EQ(*otherFrame, alpha < .5f ? 1 : 0);
            auto frame = sample.state_frame("body");
            ASSERT_TRUE(frame);
            EXPECT_EQ(*frame, alpha < .5f ? 0 : 1);
            auto discrete = sample.part_point("body", "point");
            ASSERT_TRUE(discrete);
            ASSERT_TRUE(*discrete);
            EXPECT_FLOAT_EQ((**discrete)[0], alpha < .5f ? 0 : 8);
            auto smooth = sample.group_transformation(smoothGroups);
            ASSERT_TRUE(smooth);
            EXPECT_NEAR(smooth->transform_point(Vec2F{})[0], 7.2f, 1e-5f);
        }
        auto logical = animator.group_transformation(std::array{String("discrete")});
        ASSERT_TRUE(logical);
        EXPECT_FLOAT_EQ(logical->transform_point(Vec2F{})[0], 8);
        auto timer = animator.state_timer("body");
        ASSERT_TRUE(timer);
        EXPECT_NEAR(*timer, .6f, 1e-5f);
    });

const GameTestRegistration ANIMATOR_IMAGE_CONSUMERS(
    "AnimatorTest", "ImageConsumersFollowExpandedTagsAcrossCachedDraws", [](GameTest& fixture) {
        auto config = Json::parse(R"({
          "version":1,
          "animatedParts":{"parts":{
            "body":{"properties":{"image":"<sheet>","zLevel":0,"imageParts":{
              "trim":{"image":"malehead.png","processingDirectives":"<tint>"}
            }}},
            "arm":{"properties":{"image":"<sheet>","zLevel":1}}
          }}
        })");
        ASSERT_TRUE(config);
        auto made =
            NetworkedAnimator::create(fixture.root(), *config, "/humanoid/human/test.animation");
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        String const sheet = "malehead.png";
        auto armor = asset_render_part("armor", "chest", "coat");
        auto cosmetic = asset_render_part("armor", "chestCosmetic", "jacket");
        animator.set_global_tag("sheet", sheet);
        animator.set_local_tag("sheet", sheet, armor);
        animator.set_local_tag("tint", "?flipx", cosmetic);

        auto check = [&](auto const& view, AssetRenderPartPtr const& source) {
            auto drawn = view.drawables();
            ASSERT_TRUE(drawn) << drawn.error().what();
            ASSERT_EQ(drawn->size(), 3u);
            auto expect = [&](std::size_t index, std::string_view name,
                              AssetRenderPartPtr const& tag) {
                auto const& path = (*drawn)[index].image_part().image;
                EXPECT_EQ(path.basePath, "/humanoid/human/malehead.png");
                ASSERT_TRUE(path.render.part);
                EXPECT_EQ(path.render.part->name, name);
                EXPECT_EQ(path.render.part->slot, tag ? tag->slot : "");
                EXPECT_EQ(path.render.part->item, tag ? tag->item : "");
            };
            expect(0, "body", source);
            expect(1, "body.imageParts.trim", cosmetic);
            expect(2, "arm", source);
        };
        {
            auto hand = asset_render_part("heldItem", "primary", "wand");
            AssetRenderScope scope(hand);
            auto held = animator.drawables();
            ASSERT_TRUE(held);
            ASSERT_EQ(held->size(), 3u);
            for (auto const& drawable : *held)
                EXPECT_EQ(drawable.image_part().image.render.part, hand);
        }
        {
            AssetRenderScope scope(asset_render_part("character"));
            check(animator, armor);
        }
        auto clone = NetworkedAnimator::create(animator);
        ASSERT_TRUE(clone);
        {
            auto sample = animator.sample(1.f);
            sample.set_local_tag("sheet", sheet, cosmetic);
            check(sample, cosmetic);
            sample.set_local_tag("sheet");
            check(sample, {});
        }
        check(animator.sample(1.f), armor);
        animator.set_local_tag("sheet", sheet);
        check(animator, {});
        animator.set_local_tag("sheet", sheet, cosmetic);
        check(animator, cosmetic);
        animator.set_local_tag("sheet");
        check(animator, {});
        check(**clone, armor);
    });

const GameTestRegistration ANIMATOR_IMAGE_LAYERS(
    "AnimatorTest", "ImagePartsSortInsideParentAndFollowPortraitFacing", [](GameTest& fixture) {
        auto config = Json::parse(R"({
          "version":1,
          "animatedParts":{"parts":{
            "body":{"properties":{
              "image":"malehead.png","zLevel":-2,"centered":false,"fullbright":true,
              "processingDirectives":"?flipx",
              "imageParts":{
                "glow":{"image":"<sprite>","flippedImage":"femalehead.png",
                        "zLevel":20,"flippedZLevel":-20,"centered":true,
                        "processingDirectives":"?multiply=<tint>"},
                "trim":{"image":"frontarm.png","fullbright":false,"zLevel":-10},
                "badge":{"image":"backarm.png","flippedImage":"","zLevel":-10},
                "absent":{"image":"<missing>:normal"}
              }
            }},
            "body.imageParts.glow":{"properties":{"image":"emote.png","zLevel":1}}
          }}
        })");
        ASSERT_TRUE(config);
        auto created =
            NetworkedAnimator::create(fixture.root(), *config, "/humanoid/human/test.animation");
        ASSERT_TRUE(created) << created.error().what();
        auto& animator = **created;
        animator.set_global_tag("tint", "112233");
        animator.set_part_tag("body", "sprite", "malehead.png");
        animator.set_local_tag("missing", "");
        auto line = Drawable::make_line(Line2F({0, 0}, {1, 0}), 1, Color::PALETTE_WHITE);
        animator.set_part_drawables("body", {line});
        auto right = animator.drawables_with_z_level();
        ASSERT_TRUE(right) << right.error().what();
        ASSERT_EQ(right->size(), 6u);
        for (std::size_t i = 0; i < 5; ++i)
            EXPECT_EQ((*right)[i].second, -2.f);
        EXPECT_EQ((*right)[5].second, 1.f);
        auto image = [](Drawable const& d) { return AssetPath::join(d.image_part().image); };
        EXPECT_EQ(image((*right)[0].first), "/humanoid/human/malehead.png?flipx");
        EXPECT_EQ(image((*right)[1].first), "/humanoid/human/backarm.png?flipx");
        EXPECT_EQ(image((*right)[2].first), "/humanoid/human/frontarm.png?flipx");
        EXPECT_EQ(image((*right)[3].first), "/humanoid/human/malehead.png?flipx?multiply=112233");
        EXPECT_EQ((*right)[4].first, line);
        EXPECT_EQ(image((*right)[5].first), "/humanoid/human/emote.png");
        EXPECT_TRUE((*right)[1].first.fullbright);
        EXPECT_FALSE((*right)[2].first.fullbright);
        EXPECT_TRUE((*right)[3].first.fullbright);
        auto origin = [](Drawable const& d) {
            return d.image_part().transformation.transform_point(Vec2F{}) + d.position;
        };
        EXPECT_EQ(origin((*right)[0].first), Vec2F{});
        EXPECT_LT(origin((*right)[3].first)[0], 0.f);

        auto portrait = animator.portrait_drawables(true);
        ASSERT_TRUE(portrait) << portrait.error().what();
        ASSERT_EQ(portrait->size(), 5u);
        EXPECT_EQ(image((*portrait)[1]), "/humanoid/human/femalehead.png?flipx?multiply=112233");
        EXPECT_EQ(image((*portrait)[2]), "/humanoid/human/frontarm.png?flipx");
        EXPECT_TRUE((*portrait)[3].is_line());
        EXPECT_FALSE(animator.flipped());
        EXPECT_EQ(animator.drawables_with_z_level(), *right);
        animator.set_flipped(true);
        EXPECT_EQ(animator.sample(1.f).drawables(), *portrait);

        auto retail = config->set_path("version", 0);
        ASSERT_TRUE(retail);
        auto old =
            NetworkedAnimator::create(fixture.root(), *retail, "/humanoid/human/test.animation");
        ASSERT_TRUE(old);
        auto plain = (*old)->drawables();
        ASSERT_TRUE(plain);
        ASSERT_EQ(plain->size(), 2u);
        EXPECT_EQ(image(plain->front()), "/humanoid/human/malehead.png?flipx");
        EXPECT_EQ(image(plain->back()), "/humanoid/human/emote.png");
    });

const GameTestRegistration ANIMATOR_LAYER_POSES(
    "AnimatorTest", "ImagePartsUseSampledFramesGroupsAndScopedTags", [](GameTest& fixture) {
        auto config = Json::parse(R"({
          "version":1, "transformationGroups":{"slide":{}},
          "animatedParts":{
            "stateTypes":{"pose":{"default":"walk","states":{
              "walk":{"frames":2,"cycle":1,"mode":"loop","properties":{"processingDirectives":"?flipy"}},
              "still":{},"broken":{},"badList":{},"off":{}
            }}},
            "parts":{"arm":{
              "properties":{"offset":[2,1],"centered":false,"imageParts":{
                "base":{"image":"/humanoid/human/backarm.png:idle.1"}}},
              "partStates":{"pose":{
                "walk":{"frameProperties":{"imageParts":[
                  {"beam":{"image":"/humanoid/human/<arm>.png:walk.<frame>",
                           "transformationGroups":["slide"],"processingDirectives":"?multiply=<color>"}},
                  {"beam":{"image":"/humanoid/human/backarm.png:walk.<frameIndex>","fullbright":true}}
                ]}},
                "still":{},
                "broken":{"properties":{"imageParts":{"beam":{"image":"<arm>.png","transformationGroups":["missing"]}}}},
                "badList":{"properties":{"imageParts":{"beam":{"image":"<arm>.png","transformationGroups":[42]}}}},
                "off":{"properties":{"imageParts":{}}}
              }}
            }}
          }
        })");
        ASSERT_TRUE(config);
        auto created =
            NetworkedAnimator::create(fixture.root(), *config, "/humanoid/human/test.animation");
        ASSERT_TRUE(created) << created.error().what();
        auto& animator = **created;
        animator.set_part_tag("arm", "arm", "frontarm");
        animator.set_global_tag("color", "ff0000");
        ASSERT_TRUE(animator.update(0.f, {}));
        ASSERT_TRUE(animator.translate_transformation_group("slide", {4, 0}));
        ASSERT_TRUE(animator.update(.75f, {}));
        auto early = animator.sample(.5f);
        auto late = animator.sample(1.f);
        early.set_local_tag("color", "00ff00");
        Vec2F const location{10, 20};
        auto check = [&](NetworkedAnimator::Sample const& view, String const& path, Vec2F expected,
                         bool lit) {
            auto drawn = view.drawables(location);
            ASSERT_TRUE(drawn) << drawn.error().what();
            ASSERT_EQ(drawn->size(), 1u);
            auto const& image = drawn->front().image_part();
            EXPECT_EQ(AssetPath::join(image.image), path);
            EXPECT_EQ(image.transformation.transform_point(Vec2F{}) + drawn->front().position,
                      expected);
            EXPECT_EQ(drawn->front().fullbright, lit);
        };
        auto checkWalk = [&] {
            check(early, "/humanoid/human/frontarm.png:walk.1?flipy?multiply=00ff00", {14, 21},
                  false);
            check(late, "/humanoid/human/backarm.png:walk.1?flipy", {12, 21}, true);
        };
        checkWalk();
        auto independent = animator.sample(.5f);
        check(independent, "/humanoid/human/frontarm.png:walk.1?flipy?multiply=ff0000", {14, 21},
              false);
        ASSERT_TRUE(early.translate_local_transformation_group("slide", {1, 2}));
        check(early, "/humanoid/human/frontarm.png:walk.1?flipy?multiply=00ff00", {15, 23}, false);
        ASSERT_TRUE(early.reset_local_transformation_group("slide"));
        checkWalk();
        for (String const& state : std::array<String, 2>{"broken", "badList"}) {
            ASSERT_TRUE(independent.set_local_state("pose", state));
            EXPECT_FALSE(independent.drawables());
            EXPECT_FALSE(independent.drawables_with_z_level());
            checkWalk();
        }
        ASSERT_TRUE(independent.set_local_state("pose", "off"));
        EXPECT_EQ(independent.drawables(), List<Drawable>{});
        ASSERT_TRUE(independent.set_local_state("pose", "still"));
        check(independent, "/humanoid/human/backarm.png:idle.1", {12, 21}, false);
        EXPECT_EQ(animator.state_timer("pose").value(), .75f);
        EXPECT_EQ(animator.drawables(), late.drawables().value());
    });

const GameTestRegistration ANIMATOR_DRAWABLE_CACHE(
    "HumanoidRenderTest", "AnimatorDrawableCacheRespectsCenterAndLiteralDirectivesInBothOrders",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "animatedParts":{
        "stateTypes":{"pose":{"default":"center","states":{
          "center":{"frames":1,"cycle":1},
          "corner":{"frames":1,"cycle":1,"properties":{"processingDirectives":"?flipy"}},
          "tagged":{"frames":1,"cycle":1,"properties":{"processingDirectives":"?<frame>"}}
        }}},
        "parts":{"sprite":{
          "properties":{"image":"<sheet>","zLevel":3},
          "partStates":{"pose":{
            "center":{"properties":{"centered":true,"processingDirectives":"?flipx"}},
            "corner":{"properties":{"centered":false}},
            "tagged":{"properties":{"centered":false}}
          }}
        }}
      }
    })");
        if (!GameTest::check(bool(config), "parse animator fixture"))
            return;
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!GameTest::check(bool(metadata), "load image metadata"))
            return;
        String const path = "/humanoid/human/malehead.png";
        auto size = (*metadata)->image_size(AssetPath(path));
        if (!GameTest::check(bool(size) && (*size)[0] > 0 && (*size)[1] > 0,
                             "load actual sprite dimensions"))
            return;
        Vec2F const extent = Vec2F(*size) / static_cast<float>(TILE_PIXELS);

        for (bool centerFirst : {true, false}) {
            auto made = NetworkedAnimator::create(fixture.root(), *config);
            if (!GameTest::check(bool(made), "create animator"))
                return;
            auto& animator = **made;
            animator.set_global_tag("sheet", path);
            animator.set_local_tag("frame", "flipx");
            animator.set_part_tag("sprite", "frame", "flipy");
            auto sample = animator.sample(1);
            for (bool centered : {centerFirst, !centerFirst, centerFirst}) {
                if (!GameTest::check(bool(sample.set_local_state("pose",
                                                                 centered ? "center" : "corner")),
                                     "switch sample state"))
                    return;
                auto tags = sample.apply_part_tags("sprite", "<frame>/<frameIndex>/<pose_state>");
                GameTest::check(bool(tags) && *tags == (centered ? "1/0/center" : "1/0/corner"),
                                "image frame tags use the active frame");

                auto plain = sample.drawables();
                if (!GameTest::check(bool(plain) && plain->size() == 1 && (*plain)[0].is_image(),
                                     "render one sprite"))
                    return;
                auto layered = sample.drawables_with_z_level();
                if (!GameTest::check(bool(layered) && layered->size() == 1,
                                     "render one sprite with a Z level"))
                    return;
                auto const& sprite = (*plain)[0];
                GameTest::check((*layered)[0].first == sprite && (*layered)[0].second == 3.f,
                                "plain and Z output retain the same sprite");
                auto const& image = sprite.image_part();
                GameTest::check(AssetPath::join(image.image) ==
                                    path + (centered ? "?flipx" : "?flipy"),
                                "part and state literal directives survive independently");
                Vec2F const low = centered ? -extent / 2.f : Vec2F{};
                EXPECT_EQ(image.transformation.transform_point(Vec2F{}) + sprite.position, low)
                    << "lower image vertex, centered=" << centered
                    << ", center first=" << centerFirst;
                EXPECT_EQ(image.transformation.transform_point(Vec2F(*size)) + sprite.position,
                          low + extent)
                    << "upper image vertex, centered=" << centered
                    << ", center first=" << centerFirst;
            }
            if (!GameTest::check(bool(sample.set_local_state("pose", "tagged")),
                                 "switch to a directive using the frame tag"))
                return;
            for (bool removeLocal : {false, true}) {
                if (removeLocal)
                    sample.set_local_tag("frame", std::nullopt);
                auto rendered = sample.drawables();
                if (!GameTest::check(bool(rendered) && rendered->size() == 1 &&
                                         (*rendered)[0].is_image(),
                                     "render sprite with a tagged directive"))
                    return;
                GameTest::check(AssetPath::join((*rendered)[0].image_part().image) ==
                                    path + (removeLocal ? "?flipy" : "?flipx"),
                                "directive frame tags follow normal precedence, including sample "
                                "removal");
            }
        }
    });
