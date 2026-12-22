import std;
import star.input;
import star.input_event;
import star.json;
import star.json_extra;
import star.map;
import star.string;
import star.unicode;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

TEST(InputNameSerialization, EventJsonPreservesCanonicalNamesAndUnknownEnumErrors) {
    auto key = Input::input_event_to_json(KeyDownEvent{Key::F16, KeyMod::LGui | KeyMod::AltGr});
    ASSERT_TRUE(key) << key.error().what();
    EXPECT_EQ(*key,
              Json(JsonObject{{"type", "KeyDown"},
                              {"data", JsonObject{{"key", "F16"},
                                                  {"mods", JsonArray{"LGui", "AltGr"}}}}}));
    auto mouse =
        Input::input_event_to_json(MouseButtonUpEvent{MouseButton::FourthButton, Vec2F(3, 4)});
    ASSERT_TRUE(mouse) << mouse.error().what();
    EXPECT_EQ(*mouse,
              Json(JsonObject{{"type", "MouseButtonUp"},
                              {"data", JsonObject{{"mouseButton", "MouseFourth"},
                                                  {"mousePosition", JsonArray{3.0, 4.0}}}}}));
    auto controller =
        Input::input_event_to_json(ControllerButtonDownEvent{7, ControllerButton::Invalid});
    ASSERT_TRUE(controller) << controller.error().what();
    EXPECT_EQ(*controller, Json(JsonObject{{"type", "ControllerButtonDown"},
                                           {"data", JsonObject{{"controllerButton", "Invalid"},
                                                               {"controller", 7}}}}));
    auto axis =
        Input::input_event_to_json(ControllerAxisEvent{2, ControllerAxis::TriggerRight, 0.5f});
    ASSERT_TRUE(axis) << axis.error().what();
    EXPECT_EQ(*axis, Json(JsonObject{{"type", "ControllerAxis"},
                                     {"data", JsonObject{{"controllerAxis", "TriggerRight"},
                                                         {"controllerAxisValue", 0.5},
                                                         {"controller", 2}}}}));
    auto unknownKey = Input::input_event_to_json(KeyUpEvent{static_cast<Key>(65535)});
    ASSERT_FALSE(unknownKey);
    EXPECT_TRUE(unknownKey.error().is<MapException>());
    auto unknownAxis =
        Input::input_event_to_json(ControllerAxisEvent{2, ControllerAxis::Invalid, 0.5f});
    ASSERT_FALSE(unknownAxis);
    EXPECT_TRUE(unknownAxis.error().is<MapException>());
}

TEST(InputNameSerialization, BindJsonPreservesCaseFirstErrorsAndUnknownNames) {
    auto key =
        Input::bind_from_json(JsonObject{{"type", "key"},
                                         {"value", "eSc"},
                                         {"mods", JsonArray{"rShIfT", "lCtRl", "RSHIFT",
                                                            "LMeta", "RGui", "Scroll"}}});
    ASSERT_TRUE(key) << key.error().what();
    ASSERT_TRUE(std::holds_alternative<Input::KeyBind>(*key));
    auto const& keyBind = std::get<Input::KeyBind>(*key);
    EXPECT_EQ(keyBind.key, Key::Escape);
    EXPECT_EQ(keyBind.mods,
              KeyMod::RShift | KeyMod::LCtrl | KeyMod::LGui | KeyMod::RGui | KeyMod::Scroll);
    EXPECT_EQ(keyBind.priority, 5);
    auto serializedKey = Input::bind_to_json(*key);
    ASSERT_TRUE(serializedKey) << serializedKey.error().what();
    EXPECT_EQ(*serializedKey, Json(JsonObject{{"type", "key"},
                                              {"value", "Esc"},
                                              {"mods", JsonArray{"RShift", "LCtrl", "LGui",
                                                                 "RGui", "Scroll"}}}));
    auto reparsedKey = Input::bind_from_json(*serializedKey);
    ASSERT_TRUE(reparsedKey) << reparsedKey.error().what();
    ASSERT_TRUE(std::holds_alternative<Input::KeyBind>(*reparsedKey));
    auto const& reparsedKeyBind = std::get<Input::KeyBind>(*reparsedKey);
    EXPECT_EQ(reparsedKeyBind.key, keyBind.key);
    EXPECT_EQ(reparsedKeyBind.mods, keyBind.mods);
    EXPECT_EQ(reparsedKeyBind.priority, keyBind.priority);

    for (Json const& json : JsonArray{JsonObject{{"type", "mouse"}, {"value", "mOuSeFiFtH"}},
                                      JsonObject{{"type", "controller"},
                                                 {"value", "tOuChPaD"},
                                                 {"controller", 7}}}) {
        auto bind = Input::bind_from_json(json);
        ASSERT_TRUE(bind) << bind.error().what();
        auto serialized = Input::bind_to_json(*bind);
        ASSERT_TRUE(serialized) << serialized.error().what();
        auto type = json.get<String>("type");
        ASSERT_TRUE(type);
        EXPECT_EQ(*serialized, *type == "mouse" ? Json(JsonObject{{"type", "mouse"},
                                                                  {"value", "MouseFifth"}})
                                                : Json(JsonObject{{"type", "controller"},
                                                                  {"value", "Touchpad"},
                                                                  {"controller", 7}}));
    }
    String malformed(std::string_view("zzzz\xff", 5));
    auto unknown = Input::bind_from_json(
        JsonObject{{"type", "key"}, {"value", "not a key"}, {"mods", JsonArray{malformed}}});
    ASSERT_TRUE(unknown) << unknown.error().what();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(*unknown));
    auto invalidName = Input::bind_from_json(JsonObject{{"type", "key"}, {"value", malformed}});
    ASSERT_FALSE(invalidName);
    EXPECT_TRUE(invalidName.error().is<UnicodeException>());
    auto firstUnknown =
        Input::bind_from_json(JsonObject{{"type", "key"},
                                         {"value", "A"},
                                         {"mods", JsonArray{"unknown modifier", malformed}}});
    ASSERT_FALSE(firstUnknown);
    EXPECT_TRUE(firstUnknown.error().is<MapException>());
    auto firstInvalid =
        Input::bind_from_json(JsonObject{{"type", "key"},
                                         {"value", "A"},
                                         {"mods", JsonArray{malformed, "unknown modifier"}}});
    ASSERT_FALSE(firstInvalid);
    EXPECT_TRUE(firstInvalid.error().is<UnicodeException>());
    auto invalidValue = Input::bind_to_json(Input::KeyBind{static_cast<Key>(65535)});
    ASSERT_FALSE(invalidValue);
    EXPECT_TRUE(invalidValue.error().is<MapException>());
}

TEST(InputNameSerialization, ModifierPresencePreservesTypeErrorsAndPriority) {
    Json plain = JsonObject{{"type", "key"}, {"value", "A"}};
    auto nullModifiers = plain.set("mods", Json());
    ASSERT_TRUE(nullModifiers);
    for (Json const& config : JsonArray{plain, *nullModifiers}) {
        auto decoded = Input::bind_from_json(config);
        ASSERT_TRUE(decoded);
        ASSERT_TRUE(std::holds_alternative<Input::KeyBind>(*decoded));
        auto const& binding = std::get<Input::KeyBind>(*decoded);
        EXPECT_EQ(binding.mods, KeyMod::NoMod);
        EXPECT_EQ(binding.priority, 0);
    }
    auto badModifiers = plain.set("mods", JsonObject{});
    ASSERT_TRUE(badModifiers);
    auto invalid = Input::bind_from_json(*badModifiers);
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<JsonException>());
}
