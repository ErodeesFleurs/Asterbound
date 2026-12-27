#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.animated_part_set;
import star.armors;
import star.asset_path;
import star.assets;
import star.byte_array;
import star.casting;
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
import star.item_database;
import star.item_descriptor;
import star.json;
import star.light_source;
import star.line;
import star.list;
import star.logging;
import star.matrix3;
import star.mixer;
import star.monster;
import star.monster_database;
import star.networked_animator;
import star.particle;
import star.random;
import star.root;
import star.species_database;
import star.string;
import star.string_view;
import star.vector;

using namespace Star;

TEST(HumanoidIdentity, FlatAppearanceDefaultsAndOmittedImagePath) {
    for (auto const& emote : {Json(), Json("")}) {
        auto identity = HumanoidIdentity::create(JsonObject{
            {"bodyDirectives", "?flipx"}, {"emoteDirectives", emote},
            {"personalityHeadOffset", JsonArray{2, -1}}, {"imagePath", Json()}});
        ASSERT_TRUE(identity);
        auto saved = identity->to_json();
        ASSERT_TRUE(saved);
        EXPECT_EQ(saved->get("emoteDirectives"), emote.is_null() ? Json("?flipx") : Json(""));
        EXPECT_EQ(saved->get("personalityHeadOffset"), Json(JsonArray{2, -1}));
        EXPECT_EQ(saved->contains("imagePath"), false);
    }
    EXPECT_FALSE(HumanoidIdentity::create(JsonObject{{"color", Json()}}));
    EXPECT_FALSE(HumanoidIdentity::create(JsonObject{{"personalityArmOffset", Json()}}));
}

namespace {
// Vanilla species use the legacy renderer; opt in through the real builder,
// which supplies the state tables and attachment points for animator rendering.
std::expected<std::unique_ptr<Root>, StarException> human_animation_root(GameTest& fixture,
                                                                         String const& directory) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto made = File::create_directories(File::relative_to(overlay, "species")); !made)
        return std::unexpected(std::move(made.error()));
    if (auto wrote = File::write_file(String(R"([
    {"op":"add","path":"/buildScripts","value":["/humanoid/asterbound/build.lua"]}
  ])"),
                                      File::relative_to(overlay, "species/human.species.patch"));
        !wrote)
        return std::unexpected(std::move(wrote.error()));
    return create_private_overlay_root(fixture.root_settings(), directory, overlay);
}
}  // namespace

static void exercise_movement_transitions(Root& root, Json const& config) {
    auto bobConfig = config.set_path("runBob", JsonArray{0, 1, 2, 3, 4, 5, 6, 7});
    ASSERT_TRUE(bobConfig);
    for (bool breakBody : {true, false}) {
        JsonObject broken{{"body",
                           JsonArray{breakBody ? Json("missing") : Json("walk"), true, true}},
                          {"bodyHighPriority",
                           JsonArray{breakBody ? Json("walk") : Json("missing"), true, true}}};
        auto forward = bobConfig->set_path("stateAnimations.jump", broken);
        ASSERT_TRUE(forward);
        auto both = forward->set_path("stateAnimationsBackwards.run", broken);
        ASSERT_TRUE(both);
        auto made = Humanoid::create(root, *both);
        ASSERT_TRUE(made) << made.error().what();
        auto& model = **made;
        ASSERT_TRUE(model.set_state(Humanoid::Run));
        {
            auto& animator = model.networked_animator().value().get();
            auto cycle = animator.state_cycle("body", {}).value();
            ASSERT_TRUE(model.animate(cycle * .26f, {}));
            ASSERT_TRUE(model.animate(cycle * .28f, {}));
            auto previous = animator.sample(0.f).state_timer("body").value();
            auto current = animator.state_timer("body").value();
            auto previousBob = model.bob_y_offset(0.f).value();
            auto currentBob = model.bob_y_offset(1.f).value();
            ASSERT_NE(previous, current);
            ASSERT_NE(previousBob, currentBob);
            for (int attempt = 0; attempt < 2; ++attempt) {
                for (bool backwards : {false, true}) {
                    EXPECT_FALSE(backwards ? model.set_moving_backwards(true)
                                           : model.set_state(Humanoid::Jump));
                    EXPECT_EQ(model.state(), Humanoid::Run);
                    EXPECT_FALSE(model.moving_backwards());
                    EXPECT_EQ(model.bob_y_offset(0.f).value(), previousBob);
                    EXPECT_EQ(model.bob_y_offset(1.f).value(), currentBob);
                    for (auto const& type : {String("body"), String("bodyHighPriority")}) {
                        EXPECT_EQ(animator.state(type).value(), "run");
                        EXPECT_FALSE(animator.state_reverse(type).value());
                        EXPECT_EQ(animator.sample(0.f).state_timer(type).value(), previous);
                        EXPECT_EQ(animator.state_timer(type).value(), current);
                    }
                }
            }
            EXPECT_FALSE(model.set_state(Humanoid::state_size));
        }
        JsonObject repaired{{"body", JsonArray{"run", false, false}},
                            {"bodyHighPriority", JsonArray{"run", true, false}}};
        ASSERT_TRUE(model.set_humanoid_parameters(
            JsonObject{{"stateAnimations", JsonObject{{"jump", repaired}}},
                       {"stateAnimationsBackwards", JsonObject{{"run", repaired}}}}));
        ASSERT_TRUE(model.load_animation());
        auto& animator = model.networked_animator().value().get();
        ASSERT_TRUE(animator.set_local_state("body", "run"));
        ASSERT_TRUE(animator.set_local_state("bodyHighPriority", "run"));
        ASSERT_TRUE(model.animate(.05f, {}));
        auto timer = animator.state_timer("body").value();
        ASSERT_GT(timer, 0.f);
        ASSERT_TRUE(model.set_moving_backwards(true));
        EXPECT_EQ(animator.state_timer("body").value(), timer);
        EXPECT_EQ(animator.state_timer("bodyHighPriority").value(), 0.f);
        ASSERT_TRUE(model.animate(.04f, {}));
        timer = animator.state_timer("body").value();
        auto highTimer = animator.state_timer("bodyHighPriority").value();
        ASSERT_GT(highTimer, 0.f);
        ASSERT_TRUE(model.set_moving_backwards(true));  // Same direction never restarts.
        EXPECT_EQ(animator.state_timer("bodyHighPriority").value(), highTimer);
        ASSERT_TRUE(model.set_state(Humanoid::Jump));  // No backwards group: use forward.
        EXPECT_EQ(animator.state_timer("body").value(), timer);
        EXPECT_EQ(animator.state_timer("bodyHighPriority").value(), 0.f);
    }
}

static void exercise_dummy_preview(Root& root, Json const& config) {
    auto database = root.content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    String headName, backName;
    for (auto const& name : (*database)->all_items()) {
        auto type = (*database)->item_type(name);
        ASSERT_TRUE(type);
        if (*type == ItemType::HeadArmor && headName.empty())
            headName = name;
        if (*type == ItemType::BackArmor && backName.empty())
            backName = name;
        if (!headName.empty() && !backName.empty())
            break;
    }
    ASSERT_FALSE(headName.empty() || backName.empty());
    auto item = [&](String const& name, JsonObject parameters) {
        auto descriptor = ItemDescriptor::create(name, 1, std::move(parameters));
        return (*database)->item(descriptor.value()).value();
    };
    auto back = as<BackArmor>(item(backName, {}));
    ASSERT_TRUE(back);
    auto gender = Gender::Male;
    auto backImage = AssetPath::split(back->frameset(gender)).basePath;
    auto showsBack = [&](List<Drawable> const& drawables) {
        return std::ranges::any_of(drawables, [&](Drawable const& d) {
            return d.is_image() && d.image_part().image.basePath == backImage;
        });
    };
    auto legacy = config.erase("animation");
    ASSERT_TRUE(legacy);
    for (bool animated : {true, false}) {
        auto made = Humanoid::create(root, animated ? config : *legacy);
        ASSERT_TRUE(made) << made.error().what();
        auto& model = **made;
        ASSERT_TRUE(model.set_identity(HumanoidIdentity{}));
        auto animator = model.networked_animator();
        ASSERT_TRUE(animator);
        // Legacy humanoids own an empty animator for the shared network path.
        ASSERT_EQ(animator->get().parts().contains("frontArm"), animated);
        auto headA = as<HeadArmor>(item(headName, {{"mask", "?multiply=ffbbbb"}}));
        JsonObject tags;
        if (animated)
            tags = JsonObject{{"previewProbe", "preview"}};
        auto headB = as<HeadArmor>(
            item(headName, {{"mask", "?multiply=bbbbff"}, {"humanoidAnimationTags", tags}}));
        auto bad = as<HeadArmor>(item(headName, {{"mask", ""}, {"humanoidAnimationTags", false}}));
        ASSERT_TRUE(headA && headB && bad);
        ASSERT_TRUE(model.set_wearable_from_head(3, *headA, gender));
        ASSERT_TRUE(model.set_wearable_from_back(0, *back, gender));
        ASSERT_TRUE(model.set_state(Humanoid::Walk));
        model.set_head_rotation(.21f);
        ASSERT_TRUE(model.animate(.08f, {}));
        auto real = model.render();
        ASSERT_TRUE(real) << real.error().what();
        ASSERT_TRUE(showsBack(*real));
        String realTags;
        String tagsQuery = "<backCosmetic1Frameset>|<headCosmetic4Frameset>|<helmetMaskDirectives>"
                           "|<hairFrameset>|<previewProbe>";
        if (animated) {
            animator->get().set_local_tag("previewProbe", String("real"));
            realTags = animator->get().apply_part_tags("body", tagsQuery).value();
        }
        auto checkRestored = [&] {
            EXPECT_EQ(model.state(), Humanoid::Walk);
            EXPECT_EQ(model.back_armor_frameset(), back->frameset(gender));
            if (animated)  // Observe logical tags before a render could repair them.
                EXPECT_EQ(animator->get().apply_part_tags("body", tagsQuery).value(), realTags);
            EXPECT_EQ(model.render().value(), *real);
        };
        auto previewA = [&] {
            return model.render_dummy(gender, std::cref(*headA), {}, {}, std::cref(*back));
        };
        auto a = previewA();
        ASSERT_TRUE(a) << a.error().what();
        EXPECT_TRUE(showsBack(*a));
        checkRestored();
        auto b = model.render_dummy(gender, std::cref(*headB));
        ASSERT_TRUE(b) << b.error().what();
        EXPECT_FALSE(showsBack(*b));
        checkRestored();
        EXPECT_EQ(previewA().value(), *a);
        checkRestored();
        EXPECT_FALSE(model.render_dummy(gender, std::cref(*bad)));
        checkRestored();
        if (animated) {
            // Fail after the sample received B's tags, not during armor parsing.
            auto& props = animator->get().parts().get("frontArm").value().get().partProperties;
            auto center = props.get("rotationCenter").value().get();
            props.set("rotationCenter", false);
            EXPECT_FALSE(model.render_dummy(gender, std::cref(*headB)));
            props.set("rotationCenter", center);
            checkRestored();
            EXPECT_EQ(previewA().value(), *a);
        }
    }
}

const GameTestRegistration EMOTE_TRANSACTION(
    "HumanoidRenderTest", "EmoteTransitionsAndForcedResetAreRetryable", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = human_animation_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto built =
            Humanoid::create(**root, HumanoidIdentity{}, JsonObject{{"useAnimation", true}});
        ASSERT_TRUE(built) << built.error().what();
        auto config = (*built)->humanoid_config(false);
        ASSERT_TRUE(config);
        exercise_movement_transitions(**root, *config);
        exercise_dummy_preview(**root, *config);
        // Try both targets as the broken one: iteration order is not a contract.
        for (bool breakBody : {false, true}) {
            JsonObject group{{"body",
                              JsonArray{breakBody ? Json("missing") : Json("walk"), true, true}},
                             {"emote",
                              JsonArray{breakBody ? Json("happy") : Json("missing"), true, false}}};
            auto broken = config->set_path("emoteAnimations.happy", group);
            ASSERT_TRUE(broken);
            auto made = Humanoid::create(**root, *broken);
            ASSERT_TRUE(made) << made.error().what();
            auto& model = **made;
            ASSERT_TRUE(model.set_identity(HumanoidIdentity{}));
            ASSERT_TRUE(model.set_state(Humanoid::Run));
            ASSERT_TRUE(model.set_emote_state(HumanoidEmote::Laugh));
            ASSERT_TRUE(model.animate(.05f, {}));
            ASSERT_TRUE(model.animate(.06f, {}));
            auto handle = model.networked_animator();
            ASSERT_TRUE(handle);
            {
                auto& animator = handle->get();
                auto before = animator.sample(0.f).state_timer("emote");
                auto after = animator.state_timer("emote");
                auto body = animator.state_timer("body");
                ASSERT_TRUE(before && after && body);
                EXPECT_GT(*before, 0.f);
                EXPECT_GT(*after, *before);
                for (int attempt = 0; attempt < 2; ++attempt) {
                    EXPECT_FALSE(model.set_emote_state(HumanoidEmote::Happy));
                    EXPECT_EQ(model.emote_state(), HumanoidEmote::Laugh);
                    EXPECT_EQ(animator.state("emote").value(), "laugh");
                    EXPECT_EQ(animator.state("body").value(), "run");
                    EXPECT_EQ(animator.sample(0.f).state_timer("emote").value(), *before);
                    EXPECT_EQ(animator.state_timer("emote").value(), *after);
                    EXPECT_EQ(animator.state_timer("body").value(), *body);
                }
                EXPECT_FALSE(model.set_emote_state(static_cast<HumanoidEmote>(-1)));
            }

            JsonObject repaired{{"body", JsonArray{"run", false, false}},
                                {"emote", JsonArray{"laugh", false, false}}};
            ASSERT_TRUE(model.set_humanoid_parameters(
                JsonObject{{"emoteAnimations", JsonObject{{"happy", repaired}}}}));
            ASSERT_TRUE(model.load_animation());
            auto& animator = model.networked_animator().value().get();
            ASSERT_TRUE(animator.set_local_state("emote", "laugh"));
            ASSERT_TRUE(model.animate(.05f, {}));
            auto timer = animator.state_timer("emote").value();
            ASSERT_GT(timer, 0.f);
            ASSERT_TRUE(model.set_emote_state(HumanoidEmote::Happy));
            EXPECT_EQ(model.emote_state(), HumanoidEmote::Happy);
            EXPECT_EQ(animator.state_timer("emote").value(), timer);  // Authored startNew=false.

            // A late pose error follows both state groups and local transform writes.
            // It must not finish or restart any logical cursor, or clear a transform.
            ASSERT_TRUE(animator.translate_local_transformation_group("headRotation", {2, 3}));
            auto transform = animator.get_local_transformation_group("headRotation").value();
            auto arm = animator.parts().get("frontArm");
            ASSERT_TRUE(arm);
            auto& properties = arm->get().partProperties;
            auto center = properties.get("rotationCenter").value().get();
            properties.set("rotationCenter", false);
            EXPECT_FALSE(model.reset_animation());
            EXPECT_EQ(animator.state_timer("emote").value(), timer);
            EXPECT_EQ(animator.get_local_transformation_group("headRotation").value(), transform);
            properties.set("rotationCenter", center);
            ASSERT_TRUE(model.reset_animation());
            EXPECT_EQ(animator.sample(0.f).state_timer("emote").value(), 0.f);
            EXPECT_EQ(animator.state_timer("emote").value(),
                      0.f);  // Forced restart even for the same state.
        }
    });

const GameTestRegistration HUMANOID_DIRECTIONAL_FRAMESETS(
    "HumanoidRenderTest", "DirectionalIdentityLayersAndMasksFollowWorldButNotPortraits",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = human_animation_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();

        // Compare the actual sprite frames and mask operands, not animator tags. The two
        // masked body pieces share a z level, so their relative order isn't contractual.
        auto check = [](auto const& drawn, std::initializer_list<AssetPath> expected) {
            ASSERT_TRUE(drawn) << drawn.error().what();
            EXPECT_EQ(drawn->size(), expected.size());
            for (auto const& path : expected) {
                EXPECT_EQ(std::ranges::count_if(*drawn,
                                                [&](Drawable const& d) {
                                                    return d.is_image() &&
                                                           d.image_part().image == path;
                                                }),
                          1)
                    << AssetPath::join(path).utf8();
            }
        };
        std::initializer_list<AssetPath> const right{"/humanoid/human/femalebody.png:idle.1",
                                                     "/humanoid/human/femalehead.png:normal",
                                                     "/humanoid/human/frontarm.png:idle.1",
                                                     "/humanoid/human/backarm.png:idle.1",
                                                     "/humanoid/human/emote.png:idle.1",
                                                     "/humanoid/human/hair/male1.png:normal",
                                                     "/humanoid/human/hair/male2.png:normal",
                                                     "/humanoid/human/hair/male3.png:normal"};
        std::initializer_list<AssetPath> const left{"/humanoid/human/malebody.png:idle.1",
                                                    "/humanoid/human/malehead.png:normal",
                                                    "/humanoid/human/backarm.png:idle.1",
                                                    "/humanoid/human/hair/male2.png:normal",
                                                    "/humanoid/human/hair/male3.png:normal"};
        for (bool animated : {false, true}) {
            SCOPED_TRACE(animated ? "animator" : "legacy");
            HumanoidIdentity identity;
            identity.name = "malehead";
            identity.facialHairGroup = "hair";
            identity.facialHairType = "male2";
            identity.facialMaskGroup = "human";
            identity.facialMaskType = "male3";
            JsonObject layers{{"bodyFrameset", "<variant>body.png"},
                              {"bodyFlippedFrameset", "/humanoid/human/<gender>body.png"},
                              {"headFrameset", "<variant>head.png"},
                              {"headFlippedFrameset", "<name>.png"},
                              {"frontArmFlippedFrameset", "/humanoid/human/backarm.png"},
                              {"backArmFlippedFrameset", ""},
                              {"emoteFlippedFrameset", ""},
                              {"hairFlippedFrameset", ""},
                              {"facialHairFrameset",
                               "/humanoid/human/<facialHairGroup>/<facialHairType>.png"},
                              {"facialMaskFrameset",
                               "/humanoid/<facialMaskGroup>/hair/<facialMaskType>.png"}};
            auto made =
                Humanoid::create(**root, identity,
                                 JsonObject{{"useAnimation", animated},
                                            {"identityTags", JsonObject{{"variant", "female"}}},
                                            {"identityFramesetTags", std::move(layers)}});
            ASSERT_TRUE(made) << made.error().what();
            auto& model = **made;
            model.set_facing_direction(Direction::Right);
            check(model.render(), right);
            auto portrait = model.render_portrait(PortraitMode::Full);
            ASSERT_TRUE(portrait) << portrait.error().what();
            check(portrait, right);
            model.set_facing_direction(Direction::Left);
            check(model.render(), left);
            EXPECT_EQ(model.render_portrait(PortraitMode::Full), *portrait);
            check(model.render(), left);

            // Change the root without rebuilding the animator. Only the head is relative
            // on this side; the two inherited facial layers must retain absolute paths.
            auto other = identity;
            other.imagePath = "human/hair";
            other.name = "male1";
            ASSERT_TRUE(model.set_identity(other));
            check(model.render(),
                  {"/humanoid/human/malebody.png:idle.1", "/humanoid/human/hair/male1.png:normal",
                   "/humanoid/human/backarm.png:idle.1", "/humanoid/human/hair/male2.png:normal",
                   "/humanoid/human/hair/male3.png:normal"});
            ASSERT_TRUE(model.set_identity(identity));
            check(model.render(), left);
            model.set_facing_direction(Direction::Right);
            check(model.render(), right);

            ASSERT_TRUE(
                model.load_config(JsonObject{{"identityTags", JsonObject{{"variant", "male"}}}}));
            EXPECT_EQ(model.get_head_from_identity(), "/humanoid/human/malehead.png");
            EXPECT_FALSE(
                model.load_config(JsonObject{{"identityTags", JsonObject{{"variant", false}}}}));
            EXPECT_EQ(model.get_body_from_identity(), "/humanoid/human/malebody.png");
            ASSERT_TRUE(model.load_config(JsonObject{}));
            check(model.render(), right);
            identity.imagePath = "";
            identity.hairType = "";
            ASSERT_TRUE(model.set_identity(identity));
            EXPECT_TRUE(model.get_hair_from_identity().empty());
            EXPECT_EQ(model.get_head_from_identity(), "/humanoid/human/femalehead.png");

            JsonObject masks{{"hairFrameset", ""},
                             {"emoteFrameset", ""},
                             {"headFrameset", ""},
                             {"frontArmFrameset", ""},
                             {"backArmFrameset", ""},
                             {"bodyMaskFrameset", "frontarm.png"},
                             {"bodyHeadMaskFrameset", "/humanoid/human/femalebody.png"},
                             {"bodyMaskFlippedFrameset", "/humanoid/human/backarm.png"},
                             {"bodyHeadMaskFlippedFrameset", "frontarm.png"}};
            auto masked = [&] {
                return Humanoid::create(**root, HumanoidIdentity{},
                                        JsonObject{{"useAnimation", animated},
                                                   {"useBodyMask", true},
                                                   {"useBodyHeadMask", true},
                                                   {"identityFramesetTags", masks}});
            };
            auto body = masked();
            ASSERT_TRUE(body) << body.error().what();
            (*body)->set_facing_direction(Direction::Right);
            check((*body)->render(), {"/humanoid/human/malebody.png:idle.1"
                                      "?addmask=/humanoid/human/frontarm.png:idle.1;0;0",
                                      "/humanoid/human/malebody.png:idle.1"
                                      "?addmask=/humanoid/human/femalebody.png:idle.1;0;0"});
            auto maskedPortrait = (*body)->render_portrait(PortraitMode::Full);
            ASSERT_TRUE(maskedPortrait) << maskedPortrait.error().what();
            (*body)->set_facing_direction(Direction::Left);
            EXPECT_EQ((*body)->render_portrait(PortraitMode::Full), *maskedPortrait);
            check((*body)->render(), {"/humanoid/human/malebody.png:idle.1"
                                      "?addmask=/humanoid/human/backarm.png:idle.1;0;0",
                                      "/humanoid/human/malebody.png:idle.1"
                                      "?addmask=/humanoid/human/frontarm.png:idle.1;0;0"});

            masks.set("bodyFrameset", "");
            masks.set("bodyFlippedFrameset", "malebody.png");
            masks.set("bodyMaskFlippedFrameset", "");
            masks.set("bodyHeadMaskFlippedFrameset", "");
            auto sparse = masked();
            ASSERT_TRUE(sparse) << sparse.error().what();
            // The held-arm route must not manufacture a bare ":rotation" image either.
            (*sparse)->set_hand_frame_overrides(ToolHand::Primary, "rotation", "rotation");
            (*sparse)->set_hand_parameters(ToolHand::Primary, true, 0, 0, false, false, false);
            (*sparse)->set_facing_direction(Direction::Right);
            check((*sparse)->render(), {});
            (*sparse)->set_facing_direction(Direction::Left);
            check((*sparse)->render(), {"/humanoid/human/malebody.png:idle.1"});
        }
    });

const GameTestRegistration HUMANOID_ANIMATED_PORTRAITS(
    "HumanoidRenderTest", "AnimatedPortraitModesMatchIsolatedZeroTickAndPreserveLivePose",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto created = human_animation_root(fixture, *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        HumanoidIdentity identity;
        identity.personality = {"idle.2", "idle.3", {3, -2}, {-1, 2}};
        auto built = Humanoid::create(root, identity, JsonObject{{"useAnimation", true}});
        ASSERT_TRUE(built) << built.error().what();
        auto config = (*built)->humanoid_config(false);
        ASSERT_TRUE(config);
        auto species = root.content().get<SpeciesDatabase>();
        ASSERT_TRUE(species);
        auto human = (*species)->species(identity.species);
        ASSERT_TRUE(human);
        ASSERT_FALSE((*human)->personalities().empty());
        auto const& neutral = (*human)->personalities().front();

        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(items);
        String backName;
        for (auto const& name : (*items)->all_items()) {
            if ((backName.empty() || name < backName) &&
                (*items)->item_type(name) == ItemType::BackArmor)
                backName = name;
        }
        ASSERT_FALSE(backName.empty());
        auto descriptor = ItemDescriptor::create(backName, 1, JsonObject{{"rotateWithHead", true}});
        ASSERT_TRUE(descriptor);
        auto item = (*items)->item(std::move(*descriptor));
        ASSERT_TRUE(item);
        auto back = as<BackArmor>(std::move(*item));
        ASSERT_TRUE(back);

        // The custom group accumulates once per update, including update(0). Only the
        // head portrait references a missing light, after all local pose overrides.
        auto custom = Json::parse(R"({
          "animation":{"animatedParts":{"stateTypes":{
            "body":{"properties":{"globalTransformation":[["translate",[0.5,0]]]}},
            "portraitMode":{"states":{"head":{"properties":{"lightsOn":["missingProbe"]}}}}
          }}}
        })");
        ASSERT_TRUE(custom);
        for (bool authored : {false, true}) {
            SCOPED_TRACE(authored ? "accumulating transform" : "standard builder");
            auto made = Humanoid::create(root, authored ? json_merge(*config, *custom) : *config);
            ASSERT_TRUE(made) << made.error().what();
            auto& model = **made;
            ASSERT_TRUE(model.set_identity(identity));
            model.set_facing_direction(Direction::Left);
            ASSERT_TRUE(model.set_wearable_from_back(0, *back, identity.gender));
            ASSERT_TRUE(model.set_state(Humanoid::Run));
            ASSERT_TRUE(model.set_emote_state(HumanoidEmote::Laugh));
            model.set_head_rotation(.4f);
            for (auto hand : {ToolHand::Primary, ToolHand::Alt}) {
                model.set_hand_frame_overrides(hand, "rotation", "rotation");
                model.set_hand_parameters(hand, true, .6f, .3f, false, false, false);
            }
            ASSERT_TRUE(model.animate(.07f, {}));
            ASSERT_TRUE(model.animate(.09f, {}));
            auto handle = model.networked_animator();
            ASSERT_TRUE(handle);
            auto& animator = handle->get();
            auto line = Drawable::make_line(Line2F({0, 0}, {1, 0}), 1, Color::PALETTE_WHITE);
            animator.set_part_drawables("frontHandItem", {line});
            animator.set_part_drawables("backHandItem", {line});
            auto live = animator.drawables();
            ASSERT_TRUE(live) << live.error().what();
            ASSERT_EQ(std::ranges::count_if(*live, &Drawable::is_line), 2);
            auto other = animator.sample(.375f);
            auto interpolated = other.drawables();
            ASSERT_TRUE(interpolated);
            auto timer = animator.state_timer("body");
            ASSERT_TRUE(timer);

            for (auto mode : {PortraitMode::Full, PortraitMode::FullNeutralNude, PortraitMode::Bust,
                              PortraitMode::FullNude, PortraitMode::FullNeutral, PortraitMode::Head,
                              PortraitMode::Full}) {
                SCOPED_TRACE(static_cast<int>(mode));
                // Reference the builder's known states on a separate logical animator, not
                // the presentation sample or a second invocation of render_portrait().
                auto copy = NetworkedAnimator::create(animator);
                ASSERT_TRUE(copy);
                auto& reference = **copy;
                reference.set_flipped(false);
                reference.set_part_drawables("frontHandItem", {});
                reference.set_part_drawables("backHandItem", {});
                for (auto const& group :
                     std::array<String, 4>{"headRotation", "frontArmRotation", "backArmRotation",
                                           "backCosmetic1Rotation"})
                    ASSERT_TRUE(reference.reset_local_transformation_group(group));
                ASSERT_TRUE(reference.set_local_state("frontArm", "idle"));
                ASSERT_TRUE(reference.set_local_state("backArm", "idle"));
                ASSERT_TRUE(reference.set_local_state("body", "idle", true));
                if (mode == PortraitMode::Head || mode == PortraitMode::Bust) {
                    String state = mode == PortraitMode::Head ? "head" : "bust";
                    ASSERT_TRUE(reference.set_local_state("portraitMode", state, true));
                }
                if (mode == PortraitMode::FullNeutral || mode == PortraitMode::FullNeutralNude) {
                    reference.set_local_tag("personalityIdle", neutral.idle);
                    reference.set_local_tag("personalityArmIdle", neutral.armIdle);
                    ASSERT_TRUE(reference.set_local_transformation_group("personalityHeadOffset",
                                                                         Mat3F::translation(
                                                                             neutral.headOffset /
                                                                             TILE_PIXELS)));
                    ASSERT_TRUE(reference.set_local_transformation_group("personalityArmOffset",
                                                                         Mat3F::translation(
                                                                             neutral.armOffset /
                                                                             TILE_PIXELS)));
                }
                if (mode == PortraitMode::FullNude || mode == PortraitMode::FullNeutralNude) {
                    reference.set_local_tag("helmetMaskDirectives");
                    reference.set_local_tag("backCosmetic1Frameset");
                    reference.set_local_tag("backCosmetic1Directives");
                }
                auto tick = reference.update(0, {});
                auto actual = model.render_portrait(mode);
                if (authored && mode == PortraitMode::Head) {
                    ASSERT_FALSE(tick);
                    ASSERT_FALSE(actual);
                    EXPECT_EQ(actual.error().what(), tick.error().what());
                } else {
                    ASSERT_TRUE(tick) << tick.error().what();
                    ASSERT_TRUE(actual) << actual.error().what();
                    auto expected = reference.drawables();
                    ASSERT_TRUE(expected) << expected.error().what();
                    Drawable::scale_all(*expected, TILE_PIXELS);
                    EXPECT_EQ(*actual, *expected);
                }
                EXPECT_TRUE(animator.flipped());
                EXPECT_EQ(animator.state_timer("body"), *timer);
                EXPECT_EQ(animator.drawables(), *live);
                EXPECT_EQ(other.drawables(), *interpolated);
                EXPECT_EQ(animator.sample(.375f).drawables(), *interpolated);
            }
        }
    });

const GameTestRegistration MONSTER_ANIMATED_PORTRAITS(
    "HumanoidRenderTest", "MonsterPortraitFlipsGeometryImageAndLayerOrderOnlyForPortrait",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto monsters = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(monsters);
        auto config = Json::parse(R"({
          "version":1,
          "transformationGroups":{"step":{}},
          "animatedParts":{
            "stateTypes":{"motion":{"default":"idle","states":{"idle":{
              "frames":1,"cycle":1,"properties":{"step":[["translate",[4,0]]]}
            }}}},
            "parts":{
              "face":{"properties":{"image":"/humanoid/human/malehead.png",
                "flippedImage":"/humanoid/human/femalehead.png","centered":false,
                "offset":[2,-1],"transformationGroups":["step"],"zLevel":0,"flippedZLevel":2}},
              "mask":{"properties":{"image":"/humanoid/portraitMask.png","zLevel":1}}
            }
          }
        })");
        ASSERT_TRUE(config);
        struct Sink final : NullRenderCallback {
            List<Drawable> layers;
            std::expected<void, StarException> add_drawable(Drawable layer,
                                                            EntityRenderLayer) override {
                layers.push_back(std::move(layer));
                return {};
            }
        };
        for (bool reversed : {false, true}) {
            SCOPED_TRACE(reversed);
            auto variant = (*monsters)->monster_variant("poptop", 53);
            ASSERT_TRUE(variant) << variant.error().what();
            variant->animatorConfig = *config;
            variant->animatorPartTags.clear();
            variant->portraitIcon.reset();
            variant->reversed = reversed;
            variant->scale = 1.5f;
            auto monster = Monster::create(root, std::move(*variant), 1.f);
            ASSERT_TRUE(monster) << monster.error().what();
            Sink before;
            ASSERT_TRUE((*monster)->render(before));
            ASSERT_EQ(before.layers.size(), 2u);
            for (auto mode : {PortraitMode::Full, PortraitMode::Head}) {
                auto portrait = (*monster)->portrait(mode);
                ASSERT_TRUE(portrait) << portrait.error().what();
                ASSERT_EQ(portrait->size(), 2u);
                auto const& face = (*portrait)[reversed ? 0 : 1];
                ASSERT_TRUE(face.is_image());
                auto const& image = face.image_part();
                std::string_view path =
                    reversed ? "/humanoid/human/malehead.png" : "/humanoid/human/femalehead.png";
                EXPECT_EQ(image.image.basePath, path);
                // No zero tick for monsters: the authored step must not move the face.
                float xScale = reversed ? 1.5f : -1.5f;
                auto origin = face.position + image.transformation.transform_point(Vec2F{});
                EXPECT_EQ(origin, Vec2F(2 * xScale, -1.5f) * TILE_PIXELS);
                EXPECT_EQ(face.position + image.transformation.transform_point(Vec2F{1, 0}),
                          origin + Vec2F(xScale, 0));
                Sink after;
                ASSERT_TRUE((*monster)->render(after));
                EXPECT_EQ(after.layers, before.layers);
            }
        }
    });

const GameTestRegistration HUMANOID_TICK_OWNED_POSE(
    "HumanoidRenderTest", "TickPoseAndFreshLightSamplesDoNotDependOnPreviousRender",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto createdRoot = human_animation_root(fixture, *directory);
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto baseHumanoid =
            Humanoid::create(root, HumanoidIdentity{}, JsonObject{{"useAnimation", true}});
        ASSERT_TRUE(baseHumanoid) << baseHumanoid.error().what();
        auto config = (*baseHumanoid)->humanoid_config(false);
        ASSERT_TRUE(config) << config.error().what();
        auto animation = config->get("animation");
        ASSERT_TRUE(animation) << animation.error().what();
        auto lights = Json::parse(R"({
      "headProbe":{"position":[1,0],"anchorPart":"head","color":[255,255,255]},
      "armProbe":{"position":[1,0],"anchorPart":"frontArm","color":[255,255,255]}
    })");
        ASSERT_TRUE(lights);
        auto augmentedAnimation = animation->set("lights", *lights);
        ASSERT_TRUE(augmentedAnimation);
        auto augmentedConfig = config->set("animation", *augmentedAnimation);
        ASSERT_TRUE(augmentedConfig);
        auto made = Humanoid::create(root, *augmentedConfig);
        ASSERT_TRUE(made) << made.error().what();
        auto& humanoid = **made;
        ASSERT_TRUE(humanoid.set_identity(HumanoidIdentity{}));
        humanoid.set_facing_direction(Direction::Right);
        humanoid.set_hand_frame_overrides(ToolHand::Primary, "rotation", "rotation");
        humanoid.set_hand_parameters(ToolHand::Primary, true, 0, 0, true, false, false);
        auto firstTick = humanoid.animate(1.f / 60, {});
        ASSERT_TRUE(firstTick) << firstTick.error().what();
        auto beforeMouth = humanoid.mouth_offset();
        auto beforeArmor = humanoid.head_armor_offset();
        ASSERT_TRUE(beforeMouth);
        ASSERT_TRUE(beforeArmor);
        humanoid.set_head_rotation(1.f);
        humanoid.set_hand_parameters(ToolHand::Primary, true, 1.f, 1.f, true, false, false);
        auto secondTick = humanoid.animate(1.f / 60, {});
        ASSERT_TRUE(secondTick) << secondTick.error().what();
        auto mouth = humanoid.mouth_offset();
        auto armor = humanoid.head_armor_offset();
        ASSERT_TRUE(mouth);
        ASSERT_TRUE(armor);
        EXPECT_NE(*mouth, *beforeMouth);
        EXPECT_NE(*armor, *beforeArmor);
        auto animatorRef = humanoid.networked_animator();
        ASSERT_TRUE(animatorRef);
        auto& animator = animatorRef->get();
        auto logicalHead = animator.get_local_transformation_group("headRotation");
        auto logicalArm = animator.get_local_transformation_group("frontArmRotation");
        ASSERT_TRUE(logicalHead);
        ASSERT_TRUE(logicalArm);
        for (float alpha : {0.f, .5f, 1.f, .5f}) {
            List<LightSource> sampledLights;
            {
                auto sample = animator.sample(alpha);
                ASSERT_TRUE(humanoid.prepare_animator_pose(sample));
                if (!fixture.check(bool(sample.append_light_sources(sampledLights)),
                                   "append lights before rendering") ||
                    !fixture.check(sampledLights.size() == 2u, "two lights before rendering"))
                    return;
            }
            {
                auto sample = animator.sample(alpha);
                auto drawables = humanoid.render(sample, true, true);
                ASSERT_TRUE(drawables) << drawables.error().what();
                auto afterGeometry = sample.light_sources();
                if (!fixture.check(bool(afterGeometry), "query lights after rendering") ||
                    !fixture.check(afterGeometry->size() == sampledLights.size(),
                                   "rendering preserves the light count"))
                    return;
                for (std::size_t i = 0; i != sampledLights.size(); ++i) {
                    fixture.check(std::abs((*afterGeometry)[i].position[0] -
                                           sampledLights[i].position[0]) <= 1e-5f,
                                  "rendering preserves the light x position");
                    fixture.check(std::abs((*afterGeometry)[i].position[1] -
                                           sampledLights[i].position[1]) <= 1e-5f,
                                  "rendering preserves the light y position");
                }
            }
            auto preservedMouth = humanoid.mouth_offset();
            auto preservedArmor = humanoid.head_armor_offset();
            auto preservedHead = animator.get_local_transformation_group("headRotation");
            auto preservedArm = animator.get_local_transformation_group("frontArmRotation");
            ASSERT_TRUE(preservedMouth);
            ASSERT_TRUE(preservedArmor);
            ASSERT_TRUE(preservedHead);
            ASSERT_TRUE(preservedArm);
            EXPECT_EQ(*preservedMouth, *mouth);
            EXPECT_EQ(*preservedArmor, *armor);
            EXPECT_EQ(*preservedHead, *logicalHead);
            EXPECT_EQ(*preservedArm, *logicalArm);
        }
    });

const GameTestRegistration HUMANOID_DANCE_PLAYBACK(
    "HumanoidRenderTest", "DancePoseItemsTimingAndReloadOnBothRenderers", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        auto dancePath = File::relative_to(overlay, "renderprobe.dance");
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"renderprobe","states":["idle"],"cycle":1,"duration":2,"cyclic":false,
      "steps":[{"bodyFrame":"idle.2","frontArmFrame":"idle.3","backArmFrame":"rotation?flipx",
                "headOffset":[5,-3],"frontArmOffset":[2,3],"backArmOffset":[-3,2],
                "frontArmRotation":0.5,"backArmRotation":-0.25},{}]
    })"),
                                     dancePath));
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"emptyprobe","states":["idle"],"cycle":1,"duration":1,"cyclic":true,"steps":[]
    })"),
                                     File::relative_to(overlay, "emptyprobe.dance")));
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"loopprobe","states":["idle"],"cycle":1,"duration":4,"cyclic":true,
      "steps":[{"bodyFrame":"idle.2"},{"bodyFrame":"idle.3"}]
    })"),
                                     File::relative_to(overlay, "loopprobe.dance")));
        auto root = human_animation_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto metadata = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata);
        HumanoidIdentity identity;
        identity.personality.headOffset = {1, 2};
        std::array<std::shared_ptr<Humanoid>, 2> models;
        auto findSprite = [](List<Drawable> const& drawables, String const& path)
            -> std::optional<std::reference_wrapper<Drawable::ImagePart const>> {
            for (auto const& drawable : drawables)
                if (drawable.is_image() && drawable.image_part().image.basePath == path)
                    return std::cref(drawable.image_part());
            return {};
        };
        auto checkPose = [&](List<Drawable> const& drawables, String const& bodyFrame, bool held) {
            auto body = findSprite(drawables, "/humanoid/human/malebody.png");
            ASSERT_TRUE(body);
            EXPECT_EQ(body->get().image.subPath, bodyFrame);
            EXPECT_EQ(std::ranges::count_if(drawables, &Drawable::is_line), held ? 2 : 0);
        };
        auto near = [](Vec2F actual, Vec2F expected) {
            EXPECT_NEAR(actual[0], expected[0], 1e-5f);
            EXPECT_NEAR(actual[1], expected[1], 1e-5f);
        };
        for (std::size_t i = 0; i != models.size(); ++i) {
            bool animated = i != 0;
            SCOPED_TRACE(animated ? "animator" : "legacy");
            auto made = Humanoid::create(**root, identity, JsonObject{{"useAnimation", animated}});
            ASSERT_TRUE(made) << made.error().what();
            models[i] = std::move(*made);
            auto& model = *models[i];
            auto config = model.humanoid_config(false);
            ASSERT_TRUE(config);
            EXPECT_EQ(config->contains("animation"), animated);
            ASSERT_TRUE(model.set_state(Humanoid::Walk));
            for (String key : {String("armWalkSeq"), String("walkBob")}) {
                ASSERT_TRUE(model.load_config(JsonObject{{key, JsonArray{}}}));
                auto drawn = model.render(false);
                if (animated) {
                    ASSERT_TRUE(drawn) << drawn.error().what();
                    EXPECT_TRUE(findSprite(*drawn, "/humanoid/human/malebody.png"));
                } else {
                    EXPECT_FALSE(drawn) << key.utf8();
                }
            }
            if (!animated) {
                // Reverse arms use the arm sequence's length, but body and bob use stateFrames.
                ASSERT_TRUE(model.load_config(
                    JsonObject{{"armWalkSeq", JsonArray{1, 1, 1, 1, 1, 1, 1, 2, 3}},
                               {"walkBob", JsonArray{0, 0, 0, 0, 0, 0, 0, 5}}}));
                ASSERT_TRUE(model.set_moving_backwards(true));
                auto backwards = model.render(false);
                ASSERT_TRUE(backwards) << backwards.error().what();
                auto arm = findSprite(*backwards, "/humanoid/human/frontarm.png");
                auto body = findSprite(*backwards, "/humanoid/human/malebody.png");
                ASSERT_TRUE(arm);
                ASSERT_TRUE(body);
                EXPECT_EQ(arm->get().image.subPath, "walk.3");
                EXPECT_EQ(body->get().image.subPath, "walk.8");
                EXPECT_EQ(model.bob_y_offset(), 5.f / TILE_PIXELS);
                ASSERT_TRUE(model.set_moving_backwards(false));
            }
            ASSERT_TRUE(model.set_state(Humanoid::Idle));
            ASSERT_TRUE(model.load_config(JsonObject{{"globalOffset", JsonArray{2, -3}}}));
            model.set_facing_direction(Direction::Left);
            model.set_scale({2, 3});
            model.set_rotation(.4f);
            auto unprefixed = model.render(true);
            ASSERT_TRUE(unprefixed) << unprefixed.error().what();
            auto alt = Drawable::make_line(Line2F({0, 0}, {1, 0}), 2, Color::PALETTE_WHITE, {1, 2});
            auto primary =
                Drawable::make_line(Line2F({0, 0}, {0, 1}), 3, Color::PALETTE_WHITE, {3, 4});
            model.set_hand_non_rotated_drawables(ToolHand::Alt, {alt});
            model.set_hand_non_rotated_drawables(ToolHand::Primary, {primary});
            auto prefixed = model.render(true);
            ASSERT_TRUE(prefixed) << prefixed.error().what();
            ASSERT_EQ(prefixed->size(), unprefixed->size() + 2);
            EXPECT_TRUE(std::equal(prefixed->begin() + 2, prefixed->end(), unprefixed->begin()));
            for (auto& expected : {std::ref(alt), std::ref(primary)}) {
                auto& layer = expected.get();
                if (!animated) {
                    layer.translate(Vec2F(2, -3) / TILE_PIXELS);
                    layer.scale(Vec2F(2, 3));
                    layer.rotate(.4f);
                }
                layer.rebase();
            }
            EXPECT_EQ((*prefixed)[0], alt);
            EXPECT_EQ((*prefixed)[1], primary);
            model.set_hand_non_rotated_drawables(ToolHand::Alt, {});
            model.set_hand_non_rotated_drawables(ToolHand::Primary, {});
            model.set_rotation(0);
            model.set_scale({1, 1});
            ASSERT_TRUE(model.load_config(JsonObject{}));
            model.set_facing_direction(Direction::Right);
            for (auto hand : {ToolHand::Primary, ToolHand::Alt}) {
                model.set_hand_frame_overrides(hand, "rotation", "rotation");
                model.set_hand_parameters(hand, true, 0, 0, false, false, false);
                model.set_hand_drawables(hand, {Drawable::make_line(Line2F({0, 0}, {1, 0}), 1,
                                                                    Color::PALETTE_WHITE)});
            }
            auto idle = model.render();
            ASSERT_TRUE(idle) << idle.error().what();
            checkPose(*idle, "idle.1", true);
            auto idleHead = findSprite(*idle, "/humanoid/human/malehead.png");
            ASSERT_TRUE(idleHead);

            ASSERT_TRUE(model.set_dance("renderprobe"));
            ASSERT_TRUE(model.animate(.25f, {}));
            auto animator = model.networked_animator();
            if (animated) {
                ASSERT_TRUE(animator);
                EXPECT_EQ(animator->get().state("bodyDance"), "idle.2");    // exact authored state
                EXPECT_EQ(animator->get().state("backArmDance"), "dance");  // custom frame tag
            }
            ASSERT_TRUE(model.animate(.75f, {}));  // presentation spans [.25, 1]
            for (float alpha : {.25f, .75f, .25f}) {
                auto shown = model.render(true, true, alpha);
                ASSERT_TRUE(shown) << shown.error().what();
                bool first = alpha == .25f;
                checkPose(*shown, first ? "idle.2" : "idle.1", false);
                auto head = findSprite(*shown, "/humanoid/human/malehead.png");
                ASSERT_TRUE(head);
                auto delta = head->get().transformation.transform_point(Vec2F{}) -
                             idleHead->get().transformation.transform_point(Vec2F{});
                near(delta, ((first ? Vec2F(5, -3) : Vec2F{}) - identity.personality.headOffset) /
                                TILE_PIXELS);
                if (first) {
                    auto body = findSprite(*shown, "/humanoid/human/malebody.png");
                    ASSERT_TRUE(body);
                    auto bodySize = (*metadata)->image_size(body->get().image);
                    ASSERT_TRUE(bodySize);
                    auto bodyCenter =
                        body->get().transformation.transform_point(Vec2F(*bodySize) / 2);
                    for (bool front : {false, true}) {
                        auto arm =
                            findSprite(*shown, front ? String("/humanoid/human/frontarm.png")
                                                     : String("/humanoid/human/backarm.png"));
                        ASSERT_TRUE(arm);
                        EXPECT_EQ(arm->get().image.subPath,
                                  front ? String("idle.3") : String("rotation"));
                        auto const& matrix = arm->get().transformation;
                        float rotation = front ? .5f : -.25f;
                        near(matrix.transform_direction(Vec2F(1, 0)),
                             Vec2F(1.f / TILE_PIXELS, 0).rotate(rotation));
                        auto armSize = (*metadata)->image_size(arm->get().image);
                        ASSERT_TRUE(armSize);
                        // The offset is translated before the arm is rotated about the origin.
                        auto offset = (front ? Vec2F(2, 3) : Vec2F(-3, 2)) / TILE_PIXELS;
                        near(matrix.transform_point(Vec2F(*armSize) / 2) - bodyCenter,
                             offset.rotate(rotation));
                    }
                }
                if (animated) {
                    auto sample = animator->get().sample(alpha);
                    ASSERT_TRUE(model.prepare_animator_pose(sample));
                    EXPECT_EQ(sample.apply_part_tags("body", "<bodyDanceFrame>|<frontArmDanceFrame>"
                                                             "|<backArmDanceFrame>"),
                              first ? String("idle.2|idle.3|rotation?flipx")
                                    : String("default|default|default"));
                    EXPECT_EQ(sample.state("bodyDance"), first ? String("idle.2") : String("idle"));
                    EXPECT_EQ(sample.state("frontArmDance"),
                              first ? String("idle.3") : String("idle"));
                    EXPECT_EQ(sample.state("backArmDance"),
                              first ? String("dance") : String("idle"));
                    EXPECT_EQ(animator->get().state("bodyDance"), "idle");
                }
            }
            ASSERT_TRUE(model.set_dance("renderprobe"));  // same name preserves phase
            ASSERT_TRUE(model.animate(1.f, {}));
            EXPECT_EQ(model.dance_cyclic_or_ended(), false);  // duration, not cycle
            ASSERT_TRUE(model.animate(.25f, {}));
            EXPECT_EQ(model.dance_cyclic_or_ended(), true);
            auto finalPose = model.render();
            ASSERT_TRUE(finalPose);
            checkPose(*finalPose, "idle.1", false);  // last step, not wrapped
            ASSERT_TRUE(model.set_state(Humanoid::Duck));
            ASSERT_TRUE(model.animate(0.f, {}));
            auto filtered = model.render();
            ASSERT_TRUE(filtered);
            checkPose(*filtered, "duck.1", true);
            ASSERT_TRUE(model.set_state(Humanoid::Idle));
            ASSERT_TRUE(model.set_dance("emptyprobe"));
            ASSERT_TRUE(model.animate(0.f, {}));
            auto empty = model.render();
            ASSERT_TRUE(empty);
            checkPose(*empty, "idle.1", true);
            ASSERT_TRUE(model.set_dance("loopprobe"));
            ASSERT_TRUE(model.animate(.5f, {}));
            auto second = model.render();
            ASSERT_TRUE(second);
            checkPose(*second, "idle.3", false);
            ASSERT_TRUE(model.animate(.5f, {}));
            auto wrapped = model.render();
            ASSERT_TRUE(wrapped);
            checkPose(*wrapped, "idle.2", false);
            ASSERT_TRUE(model.set_dance("renderprobe"));
            ASSERT_TRUE(model.animate(.25f, {}));
        }
        // The selected name stays unchanged across a Root reload. Both models have
        // already cached and played the old definition; do not call set_dance again.
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"renderprobe","states":["idle"],"cycle":1,"duration":2,"cyclic":false,
      "steps":[{"bodyFrame":"idle.4"}]
    })"),
                                     dancePath));
        ASSERT_TRUE((*root)->reload());
        for (auto& model : models) {
            ASSERT_TRUE(model->animate(0.f, {}));
            auto replaced = model->render();
            ASSERT_TRUE(replaced) << replaced.error().what();
            checkPose(*replaced, "idle.4", false);
            ASSERT_TRUE(model->set_dance({}));
            auto stopped = model->render();
            ASSERT_TRUE(stopped);
            checkPose(*stopped, "idle.1", true);
        }
    });

const GameTestRegistration ANIMATOR_SOUND_ISOLATION(
    "HumanoidRenderTest", "AnimatorSoundSwitchesAndSignalOrderSurviveFailedLoads",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        auto soundDirectory = File::relative_to(overlay, "eventprobe");
        if (!GameTest::check(bool(File::create_directories(soundDirectory)),
                             "create sound overlay"))
            return;
        auto writeWave = [&](String const& name, std::uint32_t frames) {
            ByteArray bytes;
            auto text = [&](std::string_view value) { bytes.append(std::span(value)); };
            auto littleEndian = [&](std::uint32_t value, unsigned width) {
                for (unsigned i = 0; i < width; ++i)
                    bytes.push_back(static_cast<char>(value >> (8 * i)));
            };
            text("RIFF");
            littleEndian(36 + frames * 2, 4);
            text("WAVEfmt ");
            littleEndian(16, 4);
            littleEndian(1, 2);
            littleEndian(1, 2);
            littleEndian(8000, 4);
            littleEndian(16000, 4);
            littleEndian(2, 2);
            littleEndian(16, 2);
            text("data");
            littleEndian(frames * 2, 4);
            for (std::uint32_t frame = 0; frame < frames; ++frame)
                littleEndian(12000, 2);
            return File::write_file(bytes, File::relative_to(soundDirectory, name));
        };
        if (!GameTest::check(writeWave("base.wav", 64) && writeWave("long.wav", 128),
                             "write distinct PCM sounds"))
            return;
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.assetsSettings.missingAudio.reset();
        // The expected stream mirrors every sound draw; maintenance must not reseed it.
        settings.mixRandomEntropy = false;
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!GameTest::check(bool(root), "open private asset root"))
            return;
        if (!GameTest::check(bool((*root)->assets()),
                             "warm the asset source before seeding sound randomness"))
            return;

        auto config = Json::parse(R"({
      "animatedParts":{"stateTypes":{"motion":{"default":"old","states":{
        "old":{"properties":{
          "persistentSound":["base.wav","long.wav"],"immediateSound":["base.wav","long.wav"],
          "persistentSoundRangeMultiplier":2,"immediateSoundRangeMultiplier":3}},
        "replacement":{"properties":{
          "persistentSound":"replacement.wav","immediateSound":"late.wav",
          "persistentSoundRangeMultiplier":4,"immediateSoundRangeMultiplier":5}},
        "invalid":{"properties":{"persistentSound":"base.wav","persistentSoundStopTime":"invalid",
                                 "immediateSound":"base.wav"}},
        "badImmediate":{"properties":{"persistentSound":"base.wav","immediateSound":[false]}}
      }}}}
    })");
        if (!GameTest::check(bool(config), "parse state sound fixture"))
            return;
        auto made = NetworkedAnimator::create(**root, *config, "/eventprobe/animator.animation");
        if (!GameTest::check(bool(made), made ? "load state sound fixture" : made.error().what()))
            return;
        auto& animator = **made;
        NetworkedAnimator::DynamicTarget target;
        auto tick = [&] { return animator.update(0, std::ref(target)); };
        auto mix = [&](std::shared_ptr<AudioInstance> const& audio) {
            Mixer mixer((*root)->logger(), 8000, 1);
            std::array<std::int16_t, 8> output{};
            return mixer.play(audio) && mixer.read(output, output.size());
        };
        auto& random = (*root)->random();
        constexpr std::uint64_t SEED = 0x534f554e44504f4f;
        random.seed(SEED);
        RandomService expected(SEED);
        StringList pool{"base.wav", "long.wav"};
        auto checkDuration = [](AudioInstance const& audio, String const& selected) {
            auto total = audio.total_time();
            ASSERT_TRUE(total) << total.error().what();
            EXPECT_NEAR(*total, (selected == "base.wav" ? 64.0 : 128.0) / 8000, 1e-8)
                << selected.utf8();
        };
        auto persistent = expected.sample_value(pool);
        auto immediate = expected.sample_value(pool);
        if (!GameTest::check(persistent && immediate && tick(), "start both state sounds"))
            return;
        auto first = target.pull_new_audios();
        ASSERT_EQ(first.size(), 2u);
        EXPECT_EQ(first[0]->loops(), -1);
        EXPECT_EQ(first[1]->loops(), 0);
        EXPECT_EQ(first[0]->range_multiplier(), 2);
        EXPECT_EQ(first[1]->range_multiplier(), 3);
        checkDuration(*first[0], *persistent);
        checkDuration(*first[1], *immediate);
        GameTest::check(random.next_u64() == expected.next_u64(),
                        "initial sound selection uses the original RNG stream");
        auto stablePersistent = expected.sample_value(pool);
        auto stableImmediate = expected.sample_value(pool);
        if (!GameTest::check(stablePersistent && stableImmediate && tick() &&
                                 target.pull_new_audios().empty(),
                             "unchanged pools do not publish replacements"))
            return;
        GameTest::check(random.next_u64() == expected.next_u64(),
                        "stable sound pools still consume the legacy draws");

        ASSERT_TRUE(animator.set_state("motion", "replacement"));
        ASSERT_TRUE(tick());
        EXPECT_TRUE(target.pull_new_audios().empty());
        ASSERT_TRUE(mix(first[0]));
        EXPECT_TRUE(first[0]->finished()) << "a missing replacement must retire the old loop";
        ASSERT_TRUE(writeWave("replacement.wav", 64));
        ASSERT_TRUE(writeWave("late.wav", 64));
        ASSERT_TRUE((*root)->reload());
        ASSERT_TRUE(tick());
        EXPECT_TRUE(target.pull_new_audios().empty())
            << "repaired assets do not replay previously rejected events";

        ASSERT_TRUE(animator.set_state("motion", "invalid"));
        ASSERT_TRUE(tick());
        auto oneShot = target.pull_new_audios();
        ASSERT_EQ(oneShot.size(), 1u);
        EXPECT_EQ(oneShot.front()->loops(), 0);
        checkDuration(*oneShot.front(), "base.wav");
        ASSERT_TRUE(tick());
        EXPECT_TRUE(target.pull_new_audios().empty());

        ASSERT_TRUE(animator.set_state("motion", "replacement"));
        ASSERT_TRUE(tick());
        auto replacement = target.pull_new_audios();
        ASSERT_EQ(replacement.size(), 2u);
        EXPECT_EQ(replacement[0]->loops(), -1);
        EXPECT_EQ(replacement[0]->range_multiplier(), 4);
        EXPECT_EQ(replacement[1]->loops(), 0);
        EXPECT_EQ(replacement[1]->range_multiplier(), 5);
        ASSERT_TRUE(tick());
        EXPECT_TRUE(target.pull_new_audios().empty());

        ASSERT_TRUE(animator.set_state("motion", "invalid"));
        ASSERT_TRUE(tick());
        ASSERT_TRUE(mix(replacement[0]));
        EXPECT_TRUE(replacement[0]->finished());
        ASSERT_EQ(target.pull_new_audios().size(), 1u);
        ASSERT_TRUE(animator.set_state("motion", "badImmediate"));
        ASSERT_TRUE(tick());
        auto loop = target.pull_new_audios();
        ASSERT_EQ(loop.size(), 1u);
        EXPECT_EQ(loop.front()->loops(), -1);
        checkDuration(*loop.front(), "base.wav");
        ASSERT_TRUE(tick());
        EXPECT_TRUE(target.pull_new_audios().empty());

        auto independent =
            NetworkedAnimator::create(**root,
                                      JsonObject{
                                          {"sounds",
                                           JsonObject{
                                               {"invalid", JsonObject{{"volume", false}}},
                                               {"voice", JsonArray{false, "/eventprobe/base.wav"}}}}});
        if (!GameTest::check(bool(independent), "create independent-only animator"))
            return;
        auto& sounds = **independent;
        NetworkedAnimator::DynamicTarget soundTarget;
        if (!GameTest::check(sounds.play_sound("invalid", -1) && sounds.play_sound("voice", -1) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "a broken channel does not prevent a healthy independent loop"))
            return;
        auto existing = soundTarget.pull_new_audios();
        StringList interruptedPool{"/eventprobe/base.wav", "/eventprobe/missing.wav"};
        std::optional<std::uint64_t> interruptedSeed;
        for (std::uint64_t candidate = 1; candidate <= 64; ++candidate) {
            RandomService probe(candidate);
            auto firstPick = probe.sample_value(interruptedPool);
            auto secondPick = probe.sample_value(interruptedPool);
            auto thirdPick = probe.sample_value(interruptedPool);
            if (firstPick && secondPick && thirdPick && *firstPick == interruptedPool.front() &&
                *secondPick == interruptedPool.back() && *thirdPick == interruptedPool.front()) {
                interruptedSeed = candidate;
                break;
            }
        }
        if (!GameTest::check(existing.size() == 1 && interruptedSeed &&
                                 sounds.set_sound_pool("voice", interruptedPool),
                             "choose a stream where the first play works and the next fails"))
            return;
        auto queueSignals = [&] {
            random.seed(*interruptedSeed);
            return sounds.stop_all_sounds("voice") && sounds.play_sound("voice", -1) &&
                   sounds.play_sound("voice", -1) && sounds.stop_all_sounds("voice") &&
                   sounds.play_sound("voice", -1);
        };
        ASSERT_TRUE(queueSignals());
        ASSERT_TRUE(sounds.update(0, std::ref(soundTarget)));
        ASSERT_TRUE(mix(existing[0]));
        EXPECT_TRUE(existing[0]->finished());
        auto delivered = soundTarget.pull_new_audios();
        ASSERT_EQ(delivered.size(), 2u);
        ASSERT_TRUE(mix(delivered[0]) && mix(delivered[1]));
        EXPECT_TRUE(delivered[0]->finished());
        EXPECT_FALSE(delivered[1]->finished());
        ASSERT_TRUE(sounds.update(0, std::ref(soundTarget)));
        EXPECT_TRUE(soundTarget.pull_new_audios().empty());

        // A rejected warning is an infrastructure error, not a consumed play.
        class RejectWarning final : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (level == LogLevel::Warn && message.contains("Loading animator sound"))
                    return std::unexpected(StarException("animator warning unavailable"));
                return {};
            }
        };
        // Exercise actual sink delivery, not a repeat of the previous rejected play.
        (*root)->logger().reset_exception_repeats();
        ASSERT_TRUE(queueSignals());
        auto sink = std::make_shared<RejectWarning>();
        sink->set_level(LogLevel::Warn);
        (*root)->logger().add_sink(sink);
        auto failed = sounds.update(0, std::ref(soundTarget));
        (*root)->logger().remove_sink(sink);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().what().contains("animator warning unavailable"));
        ASSERT_TRUE(mix(delivered[1]));
        EXPECT_TRUE(delivered[1]->finished());
        auto prefix = soundTarget.pull_new_audios();
        if (!GameTest::
                check(prefix.size() == 1 && mix(prefix[0]) && !prefix[0]->finished(),
                      "the successful prefix is published without applying the retained stop"))
            return;
        if (!GameTest::check(sounds.set_sound_pool("voice", {"/eventprobe/base.wav"}) &&
                                 sounds.play_sound("voice", -1) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "retry the undelivered signals before the new play"))
            return;
        auto played = soundTarget.pull_new_audios();
        if (!GameTest::check(played.size() == 3 && mix(prefix[0]) && prefix[0]->finished() &&
                                 mix(played[0]) && played[0]->finished() && mix(played[1]) &&
                                 !played[1]->finished() && mix(played[2]) && !played[2]->finished(),
                             "only the voices before the retained stop are stopped, with no "
                             "duplicate prefix"))
            return;
        played[1]->stop();
        if (!GameTest::check(mix(played[1]) && played[1]->finished(),
                             "finish a still-tracked independent sound"))
            return;
        std::weak_ptr<AudioInstance> finished = played[1];
        played[1].reset();
        if (!GameTest::check(sounds.set_sound_position("voice", {3, 5}) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "update the remaining independent voice"))
            return;
        soundTarget.update_position({7, 11});
        if (!GameTest::
                check(finished.expired() && played[2]->position() == Vec2F(10, 16) &&
                          soundTarget.pull_new_audios().empty(),
                      "position update releases finished voices and still tracks active ones"))
            return;
        played[2]->stop();
        if (!GameTest::check(mix(played[2]) && played[2]->finished(),
                             "finish another independent voice"))
            return;
        finished = played[2];
        played[2].reset();
        if (!GameTest::check(sounds.play_sound("voice", -1) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "queue another voice without a position update"))
            return;
        GameTest::check(soundTarget.pull_new_audios().size() == 1 && finished.expired(),
                        "event-only consumers release finished voices when publishing new audio");
    });

const GameTestRegistration ANIMATOR_PARTICLE_BURSTS(
    "HumanoidRenderTest", "AnimatorParticleBurstsPreserveShuffleOrderAndCheckCycleOverflow",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "particleEmitters":{
        "picked":{"burstCount":2,"randomSelectCount":2,"particles":[
          {"particle":{"type":"text","text":"a"}},
          {"particle":{"type":"text","text":"b"},"count":2},
          {"particle":{"type":"text","text":"c"}}
        ]},
        "silent":{"randomSelectCount":0,"particles":[
          {"particle":{"type":"text","text":"d"}},
          {"particle":{"type":"text","text":"e"}}
        ]}
      }
    })");
        if (!GameTest::check(bool(config), "parse particle burst fixture"))
            return;
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        if (!GameTest::check(bool(made),
                             made ? "load particle burst fixture" : made.error().what()))
            return;
        auto& animator = **made;
        NetworkedAnimator::DynamicTarget target;
        constexpr std::uint64_t SEED = 0x4255525354494458;
        auto& random = fixture.root().random();
        random.seed(SEED);
        RandomService expected(SEED);
        std::array<String, 3> ids{"a", "b", "c"};
        for (unsigned bursts : {2u, 1u}) {
            for (unsigned i = 0; i < bursts; ++i) {
                if (!GameTest::check(bool(animator.burst_particle_emitter("picked")),
                                     "queue a particle burst"))
                    return;
            }
            if (!GameTest::check(animator.burst_particle_emitter("silent") &&
                                     animator.update(0, std::ref(target)),
                                 "deliver accumulated bursts in emitter order"))
                return;
            StringList expectedIds;
            for (unsigned i = 0; i < 2 * bursts; ++i) {
                auto order = ids;
                expected.shuffle(order);
                for (auto const& id : std::span(order).first(2)) {
                    for (unsigned copies = id == "b" ? 2 : 1; copies > 0; --copies) {
                        expectedIds.push_back(id);
                        std::array<float, 11> varianceDraws;
                        expected.fill_uniform(varianceDraws);
                    }
                }
            }
            std::array<unsigned, 2> silent{0, 1};
            expected.shuffle(silent);
            StringList actualIds;
            for (auto const& emitted : target.pull_new_particles())
                actualIds.push_back(emitted.string);
            GameTest::
                check(actualIds == expectedIds,
                      "each cycle shuffles a fresh authored order and preserves multiplicity");
            GameTest::check(random.next_u64() == expected.next_u64(),
                            "shuffle including zero picks and particle creation preserve RNG");
        }

        constexpr unsigned MAX_CYCLES = std::numeric_limits<unsigned>::max();
        if (!GameTest::check(animator.set_particle_emitter_burst_count("picked",
                                                                       MAX_CYCLES / 2 + 1) &&
                                 animator.burst_particle_emitter("picked") &&
                                 animator.burst_particle_emitter("picked"),
                             "queue a burst product that would wrap to zero"))
            return;
        auto overflow = animator.update(0, std::ref(target));
        if (!GameTest::check(!overflow && overflow.error().is<NetworkedAnimatorException>() &&
                                 target.pull_new_particles().empty(),
                             "reject burst product overflow without publishing particles"))
            return;
        if (!GameTest::check(animator.set_particle_emitter_active("picked", true) &&
                                 animator.set_particle_emitter_burst_count("picked", MAX_CYCLES) &&
                                 animator.burst_particle_emitter("picked"),
                             "queue a burst whose addition to the first timer cycle would wrap"))
            return;
        overflow = animator.update(0, std::ref(target));
        if (!GameTest::check(!overflow && overflow.error().is<NetworkedAnimatorException>() &&
                                 target.pull_new_particles().empty(),
                             "reject burst plus timer overflow"))
            return;
        if (!GameTest::check(animator.set_particle_emitter_active("picked", false) &&
                                 animator.set_particle_emitter_burst_count("picked", 1) &&
                                 animator.burst_particle_emitter("picked") &&
                                 animator.update(0, std::ref(target)),
                             "schedule a valid burst after two errors"))
            return;
        auto count = target.pull_new_particles().size();
        GameTest::check(count == 2 || count == 3,
                        "a later valid burst is not affected by a dropped overflow");
    });
