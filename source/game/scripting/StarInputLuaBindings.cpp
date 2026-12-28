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
    auto keyHeld = [&input](String const& name) {
        return enum_value<KEY_NAMES>(name).transform(
            [&input](Key key) { return input.key_held(key); });
    };
    auto mouseHeld = [&input](String const& name) {
        return enum_value<MOUSE_BUTTON_NAMES>(name).transform(
            [&input](MouseButton button) { return input.mouse_held(button); });
    };

    LuaCallbacks callbacks;
    auto result =
        callbacks
            .register_all(bind_method<&Input::bind_down>("bindDown", input),
                          bind_method<&Input::bind_held>("bindHeld", input),
                          bind_method<&Input::bind_held>("bind", input),
                          bind_method<&Input::bind_up>("bindUp", input),
                          bind_callback("keyDown",
                                        [&input](String const& name,
                                                 std::optional<StringList> const& modNames)
                                            -> std::expected<std::optional<unsigned>,
                                                             StarException> {
                                            auto key = enum_value<KEY_NAMES>(name);
                                            if (!key)
                                                return std::unexpected(std::move(key.error()));
                                            // Omitted modifiers accept any chord; an empty list requests no modifiers.
                                            std::optional<KeyMod> mod;
                                            if (modNames) {
                                                mod = KeyMod::NoMod;
                                                for (auto const& modName : *modNames) {
                                                    auto modifier =
                                                        enum_value<KEY_MOD_NAMES>(modName);
                                                    if (!modifier)
                                                        return std::unexpected(
                                                            std::move(modifier.error()));
                                                    *mod |= *modifier;
                                                }
                                            }
                                            return input.key_down(*key, mod);
                                        }),
                          bind_callback("keyHeld", keyHeld), bind_callback("key", keyHeld),
                          bind_callback("keyUp",
                                        [&input](String const& name) {
                                            return enum_value<KEY_NAMES>(name).transform(
                                                [&input](Key key) { return input.key_up(key); });
                                        }),
                          bind_callback("mouseDown",
                                        [&input](String const& name) {
                                            return enum_value<MOUSE_BUTTON_NAMES>(name).transform(
                                                [&input](MouseButton button) {
                                                    return snapshot_positions(
                                                        input.mouse_down(button));
                                                });
                                        }),
                          bind_callback("mouseHeld", mouseHeld), bind_callback("mouse", mouseHeld),
                          bind_callback("mouseUp",
                                        [&input](String const& name) {
                                            return enum_value<MOUSE_BUTTON_NAMES>(name).transform(
                                                [&input](MouseButton button) {
                                                    return snapshot_positions(
                                                        input.mouse_up(button));
                                                });
                                        }),
                          bind_method<&Input::reset_binds>("resetBinds", input),
                          bind_method<&Input::set_binds>("setBinds", input),
                          bind_method<&Input::get_default_binds>("getDefaultBinds", input),
                          bind_method<&Input::get_binds>("getBinds", input),
                          bind_callback("events",
                                        [&input]() -> std::expected<Json, StarException> {
                                            JsonArray result;
                                            auto const& events = input.input_events_this_frame();
                                            result.reserve(events.size());
                                            for (auto const& [inputEvent, processed] : events) {
                                                auto event = Input::input_event_to_json(inputEvent,
                                                                                        processed);
                                                if (!event)
                                                    return event;
                                                if (*event)
                                                    result.emplace_back(std::move(*event));
                                            }
                                            return result;
                                        }),
                          bind_method<&Input::mouse_position>("mousePosition", input),
                          bind_method<&Input::get_tag>("getTag", input));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
