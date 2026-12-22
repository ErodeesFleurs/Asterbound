import star.json;
import star.json_extra;
import star.bi_map;
import star.list;
import star.string_view;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.asset_source;
import star.memory_asset_source;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.emote_processor;
import star.humanoid;
import star.set;
import star.lua;
import star.lua_game_converters;
import star.dance_database;
import star.game_types;
import star.algorithm;

#include "gtest/gtest.h"

using namespace Star;

const GameTestRegistration
    EMOTE_MATCHER_DIFFERENTIAL("AssetsTest", "EmoteMatcherDifferential", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        std::string longBinding(160, 'x');
        longBinding.front() = 'y';  // Its 1.60 length bonus beats "x" one codepoint later.
        // The later "x" is at codepoint 1 but byte 3 in both messages.
        // The first fixture exposes byte offsets; the second exposes byte lengths.
        std::string multibyteOffsetBinding = "界" + std::string(159, 'x');
        std::string multibyteLengthBinding = "界x";
        for (int i = 0; i != 60; ++i)
            multibyteLengthBinding += "界";
        std::optional<HumanoidEmote> firstTie;
        for (bool withEmpty : {false, true}) {
            // The extra empty groups change the hash layout so "碰杯" ties in opposite orders.
            String config(
                std::string(
                    R"json({"emoteBindings":{"notAnEmote":[],"Happy":[":)",":o","共享",")json") +
                longBinding + "\",\"" + multibyteOffsetBinding + "\",\"" + multibyteLengthBinding +
                R"("],"Oh":[":O",":D","共享","中","x","碰杯"],"Idle":["碰杯"])" +
                (withEmpty ? R"(,"Sad":[""],"alsoNotAnEmote":[])" : "") + "}}");
            ASSERT_TRUE(File::write_file(config, File::relative_to(*directory, "emotes.config")));
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {*directory});
            ASSERT_TRUE(assets);
            auto processor = EmoteProcessor::create(**assets);
            ASSERT_TRUE(processor);
            auto json = (*assets)->json("/emotes.config");
            ASSERT_TRUE(json);
            // The legacy constructor iterated a copy, so ties use the copied object's order.
            auto groups = json->get<JsonObject>("emoteBindings");
            ASSERT_TRUE(groups);
            for (String const& message : List<String>{"",
                                                      "ABC",
                                                      "Aa",
                                                      "aAB",
                                                      "ABabc",
                                                      "好ABC啊",
                                                      "界aABàé",
                                                      "界AbÉÖ",
                                                      "中:) :D :)",
                                                      ":) :D :)",
                                                      ":O",
                                                      ":o",
                                                      "共享",
                                                      "碰杯",
                                                      String(longBinding),
                                                      String(multibyteOffsetBinding),
                                                      String(multibyteLengthBinding),
                                                      String(std::string("a\0:D", 4)),
                                                      String(std::string(":)\xff")),
                                                      String(std::string("\xe4\xb8"))}) {
                SCOPED_TRACE(message.utf8());
                auto result = (*processor)->detect_emotes(message);
                auto begin = message.begin();
                if (!begin) {
                    ASSERT_FALSE(result);
                    EXPECT_EQ(result.error().what(), begin.error().what());
                    continue;
                }
                int balance = 0;
                for (auto it = *begin; it != message.end(); ++it) {
                    auto point = *it;
                    if (String::to_upper(point) != String::to_lower(point))
                        balance += String::to_upper(point) == point ? 1 : -1;
                }
                auto expected = message.empty() ? HumanoidEmote::Idle
                                : balance > 0   ? HumanoidEmote::Shouting
                                                : HumanoidEmote::Blabbering;
                float best = -1;
                for (auto const& [name, group] : *groups) {
                    auto bindings = group.as<JsonArray>();
                    ASSERT_TRUE(bindings);
                    for (auto const& binding : *bindings) {
                        auto text = binding.as<String>();
                        ASSERT_TRUE(text);
                        auto position = message.find(*text);
                        ASSERT_TRUE(position);
                        if (*position == std::string::npos)
                            continue;
                        auto length = text->length();
                        ASSERT_TRUE(length);
                        float score = *position + static_cast<float>(*length) * 0.01f;
                        if (score > best) {
                            auto emote = enum_value<HUMANOID_EMOTE_NAMES>(name);
                            ASSERT_TRUE(emote);
                            expected = *emote;
                            best = score;
                        }
                    }
                }
                ASSERT_TRUE(result);
                EXPECT_EQ(*result, expected);
                if (message == "碰杯") {
                    if (firstTie)
                        EXPECT_NE(*firstTie, expected);
                    else
                        firstTie = expected;
                }
            }
        }

        // JSON source parsing rejects malformed UTF-8. The Lua asset patch injects
        // the raw binding into the in-memory JSON value after validation of the file.
        ASSERT_TRUE(File::write_file(String(R"({"emoteBindings":{"Happy":["za"],"Oh":["x"]}})"),
                                     File::relative_to(*directory, "emotes.config")));
        ASSERT_TRUE(File::write_file(String(R"lua(
      function patch(asset)
        asset.emoteBindings.Happy[1] = "za" .. string.char(255)
        return asset
      end
    )lua"),
                                     File::relative_to(*directory, "emotes.config.patch.lua")));
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto binding =
            (*assets)->json("/emotes.config:emoteBindings.Happy[0]").and_then(&Json::as<String>);
        ASSERT_TRUE(binding);
        EXPECT_EQ(*binding, String(std::string("za\xff")));
        auto processor = EmoteProcessor::create(**assets);
        ASSERT_TRUE(processor);
        for (auto const& [message, expected] :
             std::array{std::pair{String(""), HumanoidEmote::Idle},
                        std::pair{String("x"), HumanoidEmote::Oh},
                        std::pair{String("界x"), HumanoidEmote::Oh},
                        std::pair{String("zb"), HumanoidEmote::Blabbering},
                        std::pair{String("za"), HumanoidEmote::Blabbering}}) {
            SCOPED_TRACE(message.utf8());
            auto result = (*processor)->detect_emotes(message);
            ASSERT_TRUE(result);
            EXPECT_EQ(*result, expected);
        }
        auto bindingFailure = String("zab").find(*binding);
        ASSERT_FALSE(bindingFailure);
        for (String const& message : List<String>{"zab", "界zab"}) {
            SCOPED_TRACE(message.utf8());
            auto result = (*processor)->detect_emotes(message);
            ASSERT_FALSE(result);
            EXPECT_EQ(result.error().what(), bindingFailure.error().what());
        }
        String invalidMessage(std::string("za\xe4\xb8"));
        auto messageFailure = invalidMessage.begin();
        ASSERT_FALSE(messageFailure);
        EXPECT_NE(messageFailure.error().what(), bindingFailure.error().what());
        auto result = (*processor)->detect_emotes(invalidMessage);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().what(), messageFailure.error().what());
    });

#pragma float_control(precise, on, push)
const GameTestRegistration
    DANCE_STEP_FORMATS("AssetsTest", "DanceStepFormatsAndFrameBoundaries", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"poses","states":["idle"],"cycle":1,"cyclic":true,"duration":0.25,
      "steps":[
        ["idle.1",null,"idle.4",[1,2],null,[3,4]],
        {"frontArmFrame":"front","frontArmOffset":[5,6],"frontArmRotation":0.25},
        {"backArmRotation":-0.5},
        {"frontArmRotation":0.5,"backArmRotation":-0.25}
      ]
    })"),
                                     File::relative_to(*directory, "poses.dance")));
        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                     settings, {*directory});
        ASSERT_TRUE(assets);
        auto database = DanceDatabase::create(**assets, logger);
        ASSERT_TRUE(database);
        auto poses = (*database)->get_dance("poses");
        ASSERT_TRUE(poses);
        auto const& dance = **poses;
        ASSERT_EQ(dance.steps.size(), 4u);
        auto first = dance.step_at(-std::numeric_limits<float>::max());
        ASSERT_TRUE(first);
        EXPECT_EQ(first->get().bodyFrame, String("idle.1"));
        EXPECT_FALSE(first->get().frontArmFrame);
        EXPECT_EQ(first->get().backArmFrame, String("idle.4"));
        EXPECT_EQ(first->get().headOffset, Vec2F(1, 2));
        EXPECT_EQ(first->get().frontArmOffset, Vec2F{});
        EXPECT_EQ(first->get().backArmOffset, Vec2F(3, 4));
        EXPECT_EQ(first->get().frontArmRotation, 0.f);
        EXPECT_EQ(first->get().backArmRotation, 0.f);
        auto front = dance.step_at(0.25f);
        ASSERT_TRUE(front);
        EXPECT_EQ(front->get().frontArmFrame, String("front"));
        EXPECT_EQ(front->get().frontArmOffset, Vec2F(5, 6));
        EXPECT_EQ(front->get().frontArmRotation, 0.25f);
        EXPECT_EQ(front->get().backArmRotation, 0.25f);
        auto back = dance.step_at(0.5f);
        ASSERT_TRUE(back);
        EXPECT_EQ(back->get().frontArmRotation, 0.f);
        EXPECT_EQ(back->get().backArmRotation, -0.5f);
        auto both = dance.step_at(1.75f);
        ASSERT_TRUE(both);
        EXPECT_EQ(both->get().frontArmRotation, 0.5f);
        EXPECT_EQ(both->get().backArmRotation, -0.25f);
        auto wrapped = dance.step_at(1.f);
        ASSERT_TRUE(wrapped);
        EXPECT_EQ(wrapped->get().bodyFrame, first->get().bodyFrame);
        constexpr float NAN = std::numeric_limits<float>::quiet_NaN();
        constexpr float INFINITY = std::numeric_limits<float>::infinity();
        EXPECT_FALSE(dance.step_at(NAN));
        EXPECT_FALSE(dance.step_at(INFINITY));

        Dance once;
        once.steps.resize(2);
        once.steps[1].bodyFrame = "last";
        once.cycle = std::numeric_limits<float>::max();
        for (float timer : {once.cycle * 0.75f, once.cycle}) {
            auto last = once.step_at(timer);
            ASSERT_TRUE(last);
            EXPECT_EQ(last->get().bodyFrame, String("last"));
        }
        once.cycle = 1;
        auto ended = once.step_at(std::numeric_limits<float>::max());
        ASSERT_TRUE(ended);
        EXPECT_EQ(ended->get().bodyFrame, String("last"));
        once.cycle = 0;
        EXPECT_FALSE(once.step_at(0));
    });
#pragma float_control(pop)
