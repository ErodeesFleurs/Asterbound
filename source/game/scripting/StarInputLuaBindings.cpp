module;
import std;
import star.format;
import star.string;
import star.list;
import star.json;
import star.lua;
import star.lua_converters;
import star.input_event;
import star.bi_map;
import star.thread;
import star.listener;
import star.hash;

// Match client include order for SIMD intrinsics used by xxhash.
import star.input;

module star.input_lua_bindings;

import star.vector;
namespace Star {

// Copy before Lua allocation: a finalizer may rebind and invalidate the view.
static std::optional<List<Vec2F>> snapshot_positions(std::span<Vec2F const> positions) {
    if (positions.empty())
        return {};
    return List<Vec2F>(positions.begin(), positions.end());
}

std::expected<LuaCallbacks, StarException> lua_bindings::make_input_callbacks(Input& input) {
    LuaCallbacks callbacks;

    if (auto registration =
            callbacks.register_callback_with_signature<
                std::optional<unsigned>, String, String>("bindDown",
                                                         [&input](String const& categoryId,
                                                                  String const& bindId) {
                                                             return input.bind_down(categoryId,
                                                                                    bindId);
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                bool, String, String>("bindHeld",
                                      [&input](String const& categoryId, String const& bindId) {
                                          return input.bind_held(categoryId, bindId);
                                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                bool, String, String>("bind",
                                      [&input](String const& categoryId, String const& bindId) {
                                          return input.bind_held(categoryId, bindId);
                                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<std::optional<unsigned>, String,
                                                       String>("bindUp",
                                                               [&input](String const& categoryId,
                                                                        String const& bindId) {
                                                                   return input.bind_up(categoryId,
                                                                                        bindId);
                                                               });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks
                .register_callback("keyDown",
                                   [&input](String const& keyName,
                                            std::optional<StringList> const& modNames)
                                       -> std::expected<std::optional<unsigned>, StarException> {
                                       auto key = enum_value<KEY_NAMES>(keyName);
                                       if (!key)
                                           return std::unexpected(std::move(key.error()));
                                       std::optional<KeyMod> mod;
                                       if (modNames) {
                                           mod = KeyMod::NoMod;
                                           for (auto& modName : *modNames) {
                                               auto modifier = enum_value<KEY_MOD_NAMES>(modName);
                                               if (!modifier)
                                                   return std::unexpected(
                                                       std::move(modifier.error()));
                                               *mod |= *modifier;
                                           }
                                       }
                                       return input.key_down(*key, mod);
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    auto keyHeld = [&input](String const& keyName) -> std::expected<bool, StarException> {
        auto key = enum_value<KEY_NAMES>(keyName);
        if (!key)
            return std::unexpected(std::move(key.error()));
        return input.key_held(*key);
    };
    if (auto registration = callbacks.register_callback("keyHeld", keyHeld); !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback("key", keyHeld); !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback("keyUp",
                                   [&input](String const& keyName)
                                       -> std::expected<std::optional<unsigned>, StarException> {
                                       auto key = enum_value<KEY_NAMES>(keyName);
                                       if (!key)
                                           return std::unexpected(std::move(key.error()));
                                       return input.key_up(*key);
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks
                .register_callback("mouseDown",
                                   [&input](String const& buttonName)
                                       -> std::expected<std::optional<List<Vec2F>>, StarException> {
                                       auto button = enum_value<MOUSE_BUTTON_NAMES>(buttonName);
                                       if (!button)
                                           return std::unexpected(std::move(button.error()));
                                       return snapshot_positions(input.mouse_down(*button));
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));

    auto mouseHeld = [&input](String const& buttonName) -> std::expected<bool, StarException> {
        auto button = enum_value<MOUSE_BUTTON_NAMES>(buttonName);
        if (!button)
            return std::unexpected(std::move(button.error()));
        return input.mouse_held(*button);
    };
    if (auto registration = callbacks.register_callback("mouseHeld", mouseHeld); !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback("mouse", mouseHeld); !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback("mouseUp",
                                   [&input](String const& buttonName)
                                       -> std::expected<std::optional<List<Vec2F>>, StarException> {
                                       auto button = enum_value<MOUSE_BUTTON_NAMES>(buttonName);
                                       if (!button)
                                           return std::unexpected(std::move(button.error()));
                                       return snapshot_positions(input.mouse_up(*button));
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback_with_signature<
                void, String, String>("resetBinds",
                                      [&input](String const& categoryId, String const& bindId) {
                                          return input.reset_binds(categoryId, bindId);
                                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void, String, String, Json>("setBinds",
                                            [&input](String const& categoryId, String const& bindId,
                                                     Json const& binds) {
                                                return input.set_binds(categoryId, bindId, binds);
                                            });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                Json, String, String>("getDefaultBinds",
                                      [&input](String const& categoryId, String const& bindId) {
                                          return input.get_default_binds(categoryId, bindId);
                                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                Json, String, String>("getBinds",
                                      [&input](String const& categoryId, String const& bindId) {
                                          return input.get_binds(categoryId, bindId);
                                      });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback("events",
                                        [&input]() -> std::expected<Json, StarException> {
                                            JsonArray result;
                                            auto const& events = input.input_events_this_frame();
                                            result.reserve(events.size());
                                            for (auto const& [inputEvent, processed] : events) {
                                                auto event = Input::input_event_to_json(inputEvent,
                                                                                        processed);
                                                if (!event)
                                                    return std::unexpected(
                                                        std::move(event.error()));
                                                if (*event)
                                                    result.emplace_back(std::move(*event));
                                            }
                                            return result;
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks.register_callback_with_signature<Vec2F>("mousePosition",
                                                              [&input]() {
                                                                  return input.mouse_position();
                                                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<unsigned, String>("getTag",
                                                                         [&input](
                                                                             String const& name) {
                                                                             return input.get_tag(
                                                                                 name);
                                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

}  // namespace Star
