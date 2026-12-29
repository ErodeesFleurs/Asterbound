import star.hash;
import star.json;
import star.json_codec;
import star.json_extra;
import star.input_event;
import star.thread;
import star.listener;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.list;
import star.image_processing;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import std;
import star.string;
import star.format;

import star.input;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

import star.vector;
import star.algorithm;
namespace Star {

static String const INPUT_BINDING_CONFIG_ROOT = "modBindings";

namespace {
KeyMod const LOCK_MODS = KeyMod::Num | KeyMod::Caps | KeyMod::Scroll;

// Move only bundled actions. Mods may still own other entries in the old group.
std::expected<void, StarException> migrate_bindings(Configuration& config) {
    auto saved = config.get(INPUT_BINDING_CONFIG_ROOT);
    if (!saved)
        return std::unexpected(std::move(saved.error()));
    if (!saved->is_type(Json::Type::Object))
        return {};
    auto old = saved->get("opensb", {});
    if (!old)
        return std::unexpected(std::move(old.error()));
    if (!old->is_type(Json::Type::Object))
        return {};
    auto current = saved->get("asterbound", JsonObject{});
    if (!current)
        return std::unexpected(std::move(current.error()));
    if (!current->is_type(Json::Type::Object))
        return {};

    auto legacy = old->object_ptr();
    auto active = current->object_ptr();
    auto groups = saved->object_ptr();
    if (!legacy || !active || !groups)
        return std::unexpected(!legacy   ? legacy.error()
                               : !active ? active.error()
                                         : groups.error());
    JsonObject remaining = **legacy;
    JsonObject merged = **active;
    static String const ACTIONS[] = {"zoomIn",
                                     "zoomOut",
                                     "pushToTalk",
                                     "takeAll",
                                     "materialCollisionCycle",
                                     "buildingRadiusGrow",
                                     "buildingRadiusShrink",
                                     "blockSwapToggle",
                                     "editingCopyItemJson",
                                     "editingPasteItemJson"};
    for (auto const& id : ACTIONS) {
        if (auto it = remaining.find(id); it != remaining.end()) {
            merged.try_emplace(id, it->second);
            remaining.erase(it);
        }
    }
    if (remaining.size() == (*legacy)->size())
        return {};
    JsonObject updated = **groups;
    updated["asterbound"] = std::move(merged);
    if (remaining.empty())
        updated.erase("opensb");
    else
        updated["opensb"] = std::move(remaining);
    return config.set(INPUT_BINDING_CONFIG_ROOT, std::move(updated));
}

}  // namespace

// Keep mod binding wire names separate from the game's LMeta/RMeta spellings.
constexpr auto MOD_BIND_MODIFIER_NAMES = sorted_enum_names(
    std::to_array<std::pair<KeyMod, std::string_view>>({{KeyMod::LShift, "LShift"},
                                                        {KeyMod::RShift, "RShift"},
                                                        {KeyMod::LCtrl, "LCtrl"},
                                                        {KeyMod::RCtrl, "RCtrl"},
                                                        {KeyMod::LAlt, "LAlt"},
                                                        {KeyMod::RAlt, "RAlt"},
                                                        {KeyMod::LGui, "LGui"},
                                                        {KeyMod::RGui, "RGui"},
                                                        {KeyMod::Num, "Num"},
                                                        {KeyMod::Caps, "Caps"},
                                                        {KeyMod::AltGr, "AltGr"},
                                                        {KeyMod::Scroll, "Scroll"}}));

Json key_mods_to_json(KeyMod mod) {
    JsonArray array;

    for (auto const& [bit, name] : MOD_BIND_MODIFIER_NAMES)
        if (static_cast<bool>(mod & bit))
            array.emplace_back(name);

    return array.empty() ? Json() : std::move(array);
}

[[nodiscard]] static std::expected<KeyMod, StarException> key_mods_from_json(Json const& json) {
    KeyMod mod = KeyMod::NoMod;
    if (json.is_null())
        return mod;
    auto array = json.iterate_array();
    if (!array)
        return std::unexpected(std::move(array.error()));
    for (Json const& jMod : *array) {
        auto text = jMod.as<String>();
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto named = maybe_enum_value<MOD_BIND_MODIFIER_NAMES>(*text);
        if (!named)
            return std::unexpected(std::move(named.error()));
        KeyMod bit;
        if (*named) {
            bit = **named;
        } else {
            auto legacy = enum_value<KEY_MOD_NAMES>(*text);
            if (!legacy)
                return legacy;
            bit = *legacy;
        }
        mod |= bit;
    }
    return mod;
}

std::size_t ValueHash<InputVariant>::operator()(InputVariant const& source) const {
    // Tag disjoint device namespaces; preserve the entire controller instance ID.
    std::uint64_t value;
    if (std::holds_alternative<Key>(source))
        value = std::to_underlying(std::get<Key>(source));
    else if (std::holds_alternative<MouseButton>(source))
        value = std::to_underlying(std::get<MouseButton>(source));
    else {
        auto pad = std::get<ControllerSource>(source);
        value = (std::uint64_t{pad.controller} << 8) | std::to_underlying(pad.button);
    }
    return hash_of((value << 2) | source.index());
}

std::expected<Json, StarException> Input::input_event_to_json(InputEvent const& input,
                                                              std::optional<bool> processed) {
    String type;
    Json data;

    if (std::holds_alternative<KeyDownEvent>(input)) {
        auto const& keyDown = std::get<KeyDownEvent>(input);
        type = "KeyDown";
        auto name = enum_name<KEY_NAMES>(keyDown.key);
        if (!name)
            return std::unexpected(std::move(name.error()));
        data = JsonObject{{"key", String(*name)}, {"mods", key_mods_to_json(keyDown.mods)}};
    } else if (std::holds_alternative<KeyUpEvent>(input)) {
        auto const& keyUp = std::get<KeyUpEvent>(input);
        type = "KeyUp";
        auto name = enum_name<KEY_NAMES>(keyUp.key);
        if (!name)
            return std::unexpected(std::move(name.error()));
        data = JsonObject{{"key", String(*name)}};
    } else if (std::holds_alternative<MouseButtonDownEvent>(input)) {
        auto const& mouseDown = std::get<MouseButtonDownEvent>(input);
        type = "MouseButtonDown";
        auto name = enum_name<MOUSE_BUTTON_NAMES>(mouseDown.mouseButton);
        if (!name)
            return std::unexpected(std::move(name.error()));
        data = JsonObject{{"mouseButton", String(*name)},
                          {"mousePosition", json_from_vec2f(mouseDown.mousePosition)}};
    } else if (std::holds_alternative<MouseButtonUpEvent>(input)) {
        auto const& mouseUp = std::get<MouseButtonUpEvent>(input);
        type = "MouseButtonUp";
        auto name = enum_name<MOUSE_BUTTON_NAMES>(mouseUp.mouseButton);
        if (!name)
            return std::unexpected(std::move(name.error()));
        data = JsonObject{{"mouseButton", String(*name)},
                          {"mousePosition", json_from_vec2f(mouseUp.mousePosition)}};
    } else if (std::holds_alternative<MouseWheelEvent>(input)) {
        auto const& mouseWheel = std::get<MouseWheelEvent>(input);
        type = "MouseWheel";
        data = JsonObject{{"mouseWheel", mouseWheel.mouseWheel == MouseWheel::Up ? 1 : -1},
                          {"mousePosition", json_from_vec2f(mouseWheel.mousePosition)}};
    } else if (std::holds_alternative<MouseMoveEvent>(input)) {
        auto const& mouseMove = std::get<MouseMoveEvent>(input);
        type = "MouseMove";
        data = JsonObject{{"mouseMove", json_from_vec2f(mouseMove.mouseMove)},
                          {"mousePosition", json_from_vec2f(mouseMove.mousePosition)}};
    } else if (std::holds_alternative<ControllerButtonDownEvent>(input)) {
        auto const& controllerDown = std::get<ControllerButtonDownEvent>(input);
        type = "ControllerButtonDown";
        auto name = enum_name<CONTROLLER_BUTTON_NAMES>(controllerDown.controllerButton);
        if (!name)
            return std::unexpected(std::move(name.error()));
        data = JsonObject{{"controllerButton", String(*name)},
                          {"controller", controllerDown.controller}};
    } else if (std::holds_alternative<ControllerButtonUpEvent>(input)) {
        auto const& controllerUp = std::get<ControllerButtonUpEvent>(input);
        type = "ControllerButtonUp";
        auto name = enum_name<CONTROLLER_BUTTON_NAMES>(controllerUp.controllerButton);
        if (!name)
            return std::unexpected(std::move(name.error()));
        data = JsonObject{{"controllerButton", String(*name)},
                          {"controller", controllerUp.controller}};
    } else if (std::holds_alternative<ControllerAxisEvent>(input)) {
        auto const& controllerAxis = std::get<ControllerAxisEvent>(input);
        type = "ControllerAxis";
        auto name = enum_name<CONTROLLER_AXIS_NAMES>(controllerAxis.controllerAxis);
        if (!name)
            return std::unexpected(std::move(name.error()));
        data = JsonObject{{"controllerAxis", String(*name)},
                          {"controllerAxisValue", controllerAxis.controllerAxisValue},
                          {"controller", controllerAxis.controller}};
    }

    if (!data)
        return data;
    JsonObject event{{"type", std::move(type)}, {"data", std::move(data)}};
    if (processed)
        event.emplace("processed", *processed);
    return event;
}

std::expected<Input::Bind, StarException> Input::bind_from_json(Json const& json) {
    Bind bind;
    if (json.is_null())
        return bind;

    auto typeResult = json.get<String>("type");
    if (!typeResult)
        return std::unexpected(std::move(typeResult.error()));
    String const& type = *typeResult;
    if (type != "key" && type != "mouse" && type != "controller")
        return bind;
    auto valueResult = json.get("value", {});
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    Json const& value = *valueResult;
    auto text = value.as<String>();
    if (!text)
        return std::unexpected(std::move(text.error()));

    if (type == "key") {
        KeyBind keyBind;
        auto key = maybe_enum_value<KEY_NAMES>(*text);
        if (!key)
            return std::unexpected(std::move(key.error()));
        if (!*key)
            return bind;
        keyBind.key = **key;
        auto mods = json.get("mods", Json());
        if (!mods)
            return std::unexpected(std::move(mods.error()));
        auto parsed = key_mods_from_json(*mods);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        keyBind.mods = *parsed;
        keyBind.priority = static_cast<std::uint8_t>(std::popcount(std::to_underlying(*parsed)));
        bind = keyBind;
    } else if (type == "mouse") {
        MouseBind mouseBind;
        auto button = maybe_enum_value<MOUSE_BUTTON_NAMES>(*text);
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (!*button)
            return bind;
        mouseBind.button = **button;
        auto mods = json.get("mods", Json());
        if (!mods)
            return std::unexpected(std::move(mods.error()));
        auto parsed = key_mods_from_json(*mods);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        mouseBind.mods = *parsed;
        mouseBind.priority = static_cast<std::uint8_t>(std::popcount(std::to_underlying(*parsed)));
        bind = mouseBind;
    } else if (type == "controller") {
        ControllerBind controllerBind;
        auto button = maybe_enum_value<CONTROLLER_BUTTON_NAMES>(*text);
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (!*button)
            return bind;
        controllerBind.button = **button;
        auto controller = json.get<std::uint64_t>("controller", 0);
        if (!controller)
            return std::unexpected(std::move(controller.error()));
        if (!std::in_range<ControllerId>(*controller))
            return std::unexpected(InputException("Controller identifier is out of range"));
        controllerBind.controller = static_cast<ControllerId>(*controller);
        bind = controllerBind;
    }

    return bind;
}

std::expected<Json, StarException> Input::bind_to_json(Bind const& bind) {
    if (std::holds_alternative<KeyBind>(bind)) {
        auto const& keyBind = std::get<KeyBind>(bind);
        auto name = enum_name<KEY_NAMES>(keyBind.key);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto obj =
            JsonObject{{"type", "key"},
                       {"value", String(*name)}};  // don't want empty mods to exist as null entry
        if (auto mods = key_mods_to_json(keyBind.mods))
            obj.emplace("mods", std::move(mods));
        return obj;
    } else if (std::holds_alternative<MouseBind>(bind)) {
        auto const& mouseBind = std::get<MouseBind>(bind);
        auto name = enum_name<MOUSE_BUTTON_NAMES>(mouseBind.button);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto obj = JsonObject{{"type", "mouse"}, {"value", String(*name)}};
        if (auto mods = key_mods_to_json(mouseBind.mods))
            obj.emplace("mods", std::move(mods));
        return obj;
    } else if (std::holds_alternative<ControllerBind>(bind)) {
        auto const& controllerBind = std::get<ControllerBind>(bind);
        auto name = enum_name<CONTROLLER_BUTTON_NAMES>(controllerBind.button);
        if (!name)
            return std::unexpected(std::move(name.error()));
        return JsonObject{{"type", "controller"},
                          {"value", String(*name)},
                          {"controller", controllerBind.controller}};
    }

    return Json();
}

namespace {

// The editor owns display names. Keep rejecting ill-typed names without storing
// a second copy of either the display name or the map's ID on every entry.
std::expected<void, StarException> validate_bind_name(Json const& config) {
    auto field = config.find("name");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (*field && !(*field)->get().is_null() && !(*field)->get().is_type(Json::Type::String))
        return std::unexpected(JsonException("Bind name must be a string"));
    return {};
}

std::expected<void, StarException> load_bind_list(Root& root, JsonArray const& descriptors,
                                                  String const& categoryId, String const& bindId,
                                                  std::string_view origin,
                                                  List<Input::Bind>& binds) {
    binds.reserve(descriptors.size());
    for (auto const& descriptor : descriptors) {
        auto bind = Input::bind_from_json(descriptor);
        if (!bind) {
            if (!bind.error().is<JsonException>())
                return std::unexpected(std::move(bind.error()));
            if (auto logged =
                    root.logger()
                        .error_exception(Star::format("Binds: Error loading {} bind in {}.{}",
                                                      origin, categoryId, bindId),
                                         ExceptionDiagnostic(bind.error()));
                !logged)
                return logged;
        } else {
            binds.emplace_back(*bind);
        }
    }
    return {};
}

std::expected<void, StarException> load_category(Root& root, String const& categoryId,
                                                 Json const& config, Json const& overrides,
                                                 Input::BindCategory& entries,
                                                 std::size_t& nextId) {
    if (auto name = validate_bind_name(config); !name)
        return name;
    auto configured = config.get("binds", {});
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    if (configured->is_null())
        return {};
    auto members = configured->object_ptr();
    if (!members)
        return std::unexpected(std::move(members.error()));
    entries.reserve((*members)->size());
    for (auto const& [bindId, definition] : **members) {
        if (!definition.is_type(Json::Type::Object))
            continue;
        if (auto name = validate_bind_name(definition); !name)
            return name;
        auto& entry = entries[bindId];
        entry.stateId = nextId++;
        auto tags = definition.find("tags");
        if (!tags)
            return std::unexpected(std::move(tags.error()));
        if (*tags) {
            auto list = json_decode<StringList>((*tags)->get());
            if (!list)
                return std::unexpected(std::move(list.error()));
            entry.tags = std::move(*list);
        }
        auto defaults = definition.get("default", {});
        if (!defaults)
            return std::unexpected(std::move(defaults.error()));
        if (!defaults->is_null()) {
            auto descriptors = defaults->array_ptr();
            if (!descriptors)
                return std::unexpected(std::move(descriptors.error()));
            if (auto result = load_bind_list(root, **descriptors, categoryId, bindId, "default",
                                             entry.defaultBinds);
                !result)
                return result;
        }
        if (!overrides.is_type(Json::Type::Object))
            continue;
        auto saved = overrides.find(bindId);
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        if (!*saved || !(*saved)->get().is_type(Json::Type::Array))
            continue;
        auto descriptors = (*saved)->get().array_ptr();
        if (!descriptors)
            return std::unexpected(std::move(descriptors.error()));
        auto& custom = entry.customBinds.emplace();
        if (auto result = load_bind_list(root, **descriptors, categoryId, bindId, "user", custom);
            !result)
            return result;
        // Malformed descriptors are skipped; only a literally empty override unbinds.
        if (!(*descriptors)->empty() && custom.empty())
            entry.customBinds.reset();
    }
    return {};
}

std::expected<Json, StarException> serialize_binds(List<Input::Bind> const& binds) {
    JsonArray array;
    array.reserve(binds.size());
    for (auto const& bind : binds) {
        auto descriptor = Input::bind_to_json(bind);
        if (!descriptor)
            return descriptor;
        array.emplace_back(std::move(*descriptor));
    }
    return Json(std::move(array));
}

}  // namespace

void Input::press_source_(InputVariant source, KeyMod mods) {
    auto found = bindMappings_.find(source);
    if (found == bindMappings_.end())
        return;
    auto& mapping = found->second;
    if (mapping.held) {
        for (auto id : mapping.heldEntries)
            ++bindStates_.find(id)->second.presses;
        return;
    }

    mapping.held = true;
    std::uint8_t priority = 0;
    // Mod bindings allow extra modifiers and ignore lock state for matching.
    auto available = mods | LOCK_MODS;
    for (auto const& candidate : mapping.candidates) {
        if (candidate.priority < priority)
            break;
        if ((available & candidate.mods) != candidate.mods)
            continue;
        priority = candidate.priority;
        auto const& entry = candidate.entry.get();
        // Candidates are sorted by priority, then by entry ID.
        if (!mapping.heldEntries.empty() &&
            mapping.heldEntries[mapping.heldEntries.size() - 1] == entry.stateId)
            continue;
        mapping.heldEntries.emplace_back(entry.stateId);
        auto [it, inserted] = bindStates_.try_emplace(entry.stateId, entry);
        ++it->second.presses;
        ++it->second.sources;
        if (inserted)
            for (auto const& tag : entry.tags)
                ++activeTags_[tag];
    }
}

void Input::release_source_(InputVariant source) {
    auto found = bindMappings_.find(source);
    if (found == bindMappings_.end())
        return;
    auto& mapping = found->second;
    for (auto id : mapping.heldEntries) {
        auto& state = bindStates_.find(id)->second;
        ++state.releases;
        --state.sources;
    }
    mapping.heldEntries.clear();
    mapping.held = false;
}

std::optional<std::reference_wrapper<Input::BindEntry>>
Input::maybe_bind_entry_(String const& categoryId, String const& bindId) {
    sync_();
    if (auto category = bindCategories_.find_ref(categoryId))
        return category->get().find_ref(bindId);
    return std::nullopt;
}

std::expected<std::reference_wrapper<Input::BindEntry>, StarException>
Input::bind_entry_(String const& categoryId, String const& bindId) {
    if (auto entry = maybe_bind_entry_(categoryId, bindId))
        return *entry;
    return std::unexpected(
        InputException::format("Could not find bind entry {}.{}", categoryId, bindId));
}

std::optional<std::reference_wrapper<Input::BindInputState>>
Input::maybe_bind_state_(String const& categoryId, String const& bindId) {
    if (auto entry = maybe_bind_entry_(categoryId, bindId))
        return bindStates_.find_ref(entry->get().stateId);
    return std::nullopt;
}

Input::Input(ConstructionKey, Root& root) : root_(root) {}

std::expected<std::shared_ptr<Input>, StarException> Input::create(Root& root) {
    auto config = root.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto migrated = migrate_bindings(**config); !migrated)
        return std::unexpected(std::move(migrated.error()));
    auto result = std::make_shared<Input>(ConstructionKey{}, root);
    if (auto r = result->reload(); !r)
        return std::unexpected(std::move(r.error()));
    auto input = std::ref(*result);
    result->validator_ =
        std::make_shared<CallbackListener>([input]() -> std::expected<void, StarException> {
            auto prepared = input.get().prepare_();
            if (!prepared)
                return std::unexpected(std::move(prepared.error()));
            input.get().staged_.emplace(std::move(*prepared));
            return {};
        });
    result->validationSubscription_ = root.subscribe_validation(result->validator_);
    result->rootReloadListener_ =
        std::make_shared<CallbackListener>([input]() -> std::expected<void, StarException> {
            auto& owner = input.get();
            std::lock_guard lock(owner.publicationMutex_);
            if (owner.staged_) {
                owner.published_.emplace(std::move(*owner.staged_));
                owner.staged_.reset();
                owner.pendingGeneration_.store(owner.root_.assets_generation(),
                                               std::memory_order_release);
            }
            return {};
        });
    result->rootReloadSubscription_ = root.subscribe_reload(result->rootReloadListener_);
    return result;
}

Input::~Input() {
    validationSubscription_.disconnect();
    rootReloadSubscription_.disconnect();
}

List<std::pair<InputEvent, bool>> const& Input::input_events_this_frame() const {
    return inputEvents_;
}

void Input::finish_tick() {
    sync_();
    inputEvents_.clear();
    Star::erase_if(keyStates_, [](decltype(keyStates_)::iterator::reference item) {
        auto& state = item.second;
        if (!state.held)
            return true;
        state.presses.clear();
        state.releases = 0;
        return false;
    });
    Star::erase_if(mouseStates_, [](decltype(mouseStates_)::iterator::reference item) {
        auto& state = item.second;
        if (!state.held)
            return true;
        state.pressPositions.clear();
        state.releasePositions.clear();
        return false;
    });
    Star::erase_if(bindStates_, [this](decltype(bindStates_)::iterator::reference item) {
        auto& state = item.second;
        if (state.sources) {
            state.presses = state.releases = 0;
            return false;
        }
        for (auto const& tag : state.entry.get().tags) {
            auto it = activeTags_.find(tag);
            if (!--it->second)
                activeTags_.erase(it);
        }
        return true;
    });
}

void Input::clear_binding_state() {
    keyStates_.clear();
    mouseStates_.clear();
    bindStates_.clear();
    activeTags_.clear();
    for (auto&& [source, mapping] : bindMappings_) {
        mapping.heldEntries.clear();
        mapping.held = false;
    }
}

void Input::clear_input_state() {
    clear_binding_state();
    inputEvents_.clear();
    pressedMods_ = KeyMod::NoMod;
}

void Input::handle_input(InputEvent const& input, bool gameProcessed) {
    sync_();
    inputEvents_.emplace_back(input, gameProcessed);
    if (std::holds_alternative<KeyDownEvent>(input)) {
        auto const& event = std::get<KeyDownEvent>(input);
        pressedMods_ = event.mods | physical_modifier(event.key);
        if (!gameProcessed && !textInputActive_) {
            auto& state = keyStates_[event.key];
            auto& presses = state.presses;
            if (!presses.empty() && presses[presses.size() - 1].mods == event.mods)
                ++presses[presses.size() - 1].count;
            else
                presses.emplace_back(ModifierPresses{event.mods, 1});
            state.held = true;
            press_source_(event.key, event.mods);
        }
    } else if (std::holds_alternative<KeyUpEvent>(input)) {
        auto key = std::get<KeyUpEvent>(input).key;
        pressedMods_ &= ~physical_modifier(key);
        if (auto state = keyStates_.find_ref(key);
            state && std::exchange(state->get().held, false)) {
            ++state->get().releases;
            release_source_(key);
        }
    } else if (std::holds_alternative<MouseButtonDownEvent>(input)) {
        auto const& event = std::get<MouseButtonDownEvent>(input);
        mousePosition_ = event.mousePosition;
        if (!gameProcessed) {
            auto& state = mouseStates_[event.mouseButton];
            state.pressPositions.emplace_back(event.mousePosition);
            state.held = true;
            press_source_(event.mouseButton, pressedMods_);
        }
    } else if (std::holds_alternative<MouseButtonUpEvent>(input)) {
        auto const& event = std::get<MouseButtonUpEvent>(input);
        mousePosition_ = event.mousePosition;
        if (auto state = mouseStates_.find_ref(event.mouseButton);
            state && std::exchange(state->get().held, false)) {
            state->get().releasePositions.emplace_back(event.mousePosition);
            release_source_(event.mouseButton);
        }
    } else if (std::holds_alternative<MouseMoveEvent>(input)) {
        mousePosition_ = std::get<MouseMoveEvent>(input).mousePosition;
    } else if (std::holds_alternative<ControllerButtonDownEvent>(input)) {
        if (!gameProcessed) {
            auto const& event = std::get<ControllerButtonDownEvent>(input);
            press_source_(ControllerSource{event.controller, event.controllerButton}, pressedMods_);
        }
    } else if (std::holds_alternative<ControllerButtonUpEvent>(input)) {
        auto const& event = std::get<ControllerButtonUpEvent>(input);
        release_source_(ControllerSource{event.controller, event.controllerButton});
    }
}

Input::BindMappings Input::rebuild_mappings_(BindCategories const& categories,
                                             std::optional<Replacement> replacement) {
    BindMappings mappings;
    for (auto const& category : categories.value_view()) {
        for (auto const& entry : category.value_view()) {
            auto const& binds = replacement && replacement->stateId == entry.stateId
                                    ? replacement->binds
                                    : entry.binds();
            for (auto const& bind : binds) {
                if (std::holds_alternative<KeyBind>(bind)) {
                    auto const& key = std::get<KeyBind>(bind);
                    mappings[key.key].candidates.emplace_back(key.mods, key.priority,
                                                              std::cref(entry));
                } else if (std::holds_alternative<MouseBind>(bind)) {
                    auto const& mouse = std::get<MouseBind>(bind);
                    mappings[mouse.button].candidates.emplace_back(mouse.mods, mouse.priority,
                                                                   std::cref(entry));
                } else if (std::holds_alternative<ControllerBind>(bind)) {
                    auto const& controller = std::get<ControllerBind>(bind);
                    mappings[controller].candidates.emplace_back(KeyMod::NoMod, std::uint8_t{0},
                                                                 std::cref(entry));
                }
            }
        }
    }
    for (auto& mapping : mappings.value_view()) {
        mapping.candidates.sort([](BindRef const& a, BindRef const& b) {
            if (a.priority != b.priority)
                return a.priority > b.priority;
            return a.entry.get().stateId < b.entry.get().stateId;
        });
    }
    return mappings;
}

std::expected<void, StarException> Input::reload() {
    auto binding = root_.content().pin();
    sync_();
    auto prepared = prepare_();
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    apply_(*prepared);
    return {};
}

bool Input::pending_() const {
    auto generation = pendingGeneration_.load(std::memory_order_acquire);
    return generation && generation <= root_.assets_generation();
}

void Input::sync_() {
    if (!pending_())
        return;
    std::lock_guard lock(publicationMutex_);
    if (pending_()) {
        apply_(*published_);
        published_.reset();
        pendingGeneration_.store(0, std::memory_order_release);
    }
}

std::expected<Input::Bindings, StarException> Input::prepare_() {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto paths = (*assets)->scan_extension("binds");
    if (!paths)
        return std::unexpected(std::move(paths.error()));
    StringMap<Json> definitions;
    for (auto const& path : paths->get()) {
        auto json = (*assets)->json(path.string());
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto categories = json->iterate_object();
        if (!categories)
            return std::unexpected(std::move(categories.error()));
        for (auto const& [categoryId, config] : *categories) {
            if (!config.is_type(Json::Type::Object))
                continue;
            auto [it, inserted] = definitions.try_emplace(categoryId, config);
            if (!inserted)
                it->second = json_merge(it->second, config);
        }
    }
    auto config = root_.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto userBinds = (*config)->get(INPUT_BINDING_CONFIG_ROOT);
    if (!userBinds)
        return std::unexpected(std::move(userBinds.error()));
    BindCategories categories;
    categories.reserve(definitions.size());
    std::size_t count = 0;
    for (auto const& [categoryId, definition] : definitions) {
        Json overrides;
        if (userBinds->is_type(Json::Type::Object)) {
            auto saved = userBinds->get(categoryId, {});
            if (!saved)
                return std::unexpected(std::move(saved.error()));
            overrides = std::move(*saved);
        }
        if (auto r = load_category(root_, categoryId, definition, overrides, categories[categoryId],
                                   count);
            !r)
            return std::unexpected(std::move(r.error()));
    }
    auto mappings = rebuild_mappings_(categories, std::nullopt);
    if (auto r = root_.logger().info("Binds: Loaded {} bind{}", count, count == 1 ? "" : "s"); !r)
        return std::unexpected(std::move(r.error()));
    return Bindings{std::move(categories), std::move(mappings)};
}

void Input::apply_(Bindings& bindings) {
    clear_binding_state();
    bindCategories_.swap(bindings.categories);
    bindMappings_.swap(bindings.mappings);
}

void Input::set_text_input_active(bool active) {
    textInputActive_ = active;
}

std::optional<unsigned> Input::bind_down(String const& categoryId, String const& bindId) {
    if (auto state = maybe_bind_state_(categoryId, bindId); state && state->get().presses)
        return state->get().presses;
    return {};
}

bool Input::bind_held(String const& categoryId, String const& bindId) {
    auto state = maybe_bind_state_(categoryId, bindId);
    return state && state->get().sources;
}

std::optional<unsigned> Input::bind_up(String const& categoryId, String const& bindId) {
    if (auto state = maybe_bind_state_(categoryId, bindId); state && state->get().releases)
        return state->get().releases;
    return {};
}

std::optional<unsigned> Input::key_down(Key key, std::optional<KeyMod> keyMod) const {
    if (pending_())
        return {};
    if (auto state = keyStates_.find_ref(key)) {
        unsigned matches = 0;
        auto requested = keyMod.value_or(KeyMod::NoMod);
        auto mask = ~LOCK_MODS | requested;
        for (auto const& press : state->get().presses)
            if (!keyMod || (press.mods & mask) == requested)
                matches += press.count;
        if (matches)
            return matches;
    }
    return {};
}

bool Input::key_held(Key key) const {
    if (pending_())
        return false;
    auto state = keyStates_.find_ref(key);
    return state && state->get().held;
}

std::optional<unsigned> Input::key_up(Key key) const {
    if (pending_())
        return {};
    if (auto state = keyStates_.find_ref(key); state && state->get().releases)
        return state->get().releases;
    return {};
}

std::span<Vec2F const> Input::mouse_down(MouseButton button) const {
    if (pending_())
        return {};
    if (auto state = mouseStates_.find_ref(button))
        return state->get().pressPositions;
    return {};
}

bool Input::mouse_held(MouseButton button) const {
    if (pending_())
        return false;
    auto state = mouseStates_.find_ref(button);
    return state && state->get().held;
}

std::span<Vec2F const> Input::mouse_up(MouseButton button) const {
    if (pending_())
        return {};
    if (auto state = mouseStates_.find_ref(button))
        return state->get().releasePositions;
    return {};
}

Vec2F Input::mouse_position() const {
    return mousePosition_;
}

std::expected<void, StarException> Input::write_binds_(String const& categoryId,
                                                       String const& bindId, BindEntry& entry,
                                                       std::optional<List<Bind>> replacement) {
    auto const& binds = replacement ? *replacement : entry.defaultBinds;
    auto serialized = serialize_binds(binds);
    if (!serialized)
        return std::unexpected(std::move(serialized.error()));
    auto config = root_.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto mappings = rebuild_mappings_(bindCategories_, Replacement{entry.stateId, binds});
    std::array keys{std::cref(INPUT_BINDING_CONFIG_ROOT), std::cref(categoryId), std::cref(bindId)};
    if (auto result = (*config)->set_object_path(keys, std::move(*serialized)); !result)
        return result;
    clear_binding_state();
    entry.customBinds = std::move(replacement);
    bindMappings_.swap(mappings);
    return {};
}

std::expected<void, StarException> Input::reset_binds(String const& categoryId,
                                                      String const& bindId) {
    auto entry = bind_entry_(categoryId, bindId);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return write_binds_(categoryId, bindId, entry->get(), {});
}

std::expected<Json, StarException> Input::get_default_binds(String const& categoryId,
                                                            String const& bindId) {
    auto entry = bind_entry_(categoryId, bindId);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return serialize_binds(entry->get().defaultBinds);
}

std::expected<Json, StarException> Input::get_binds(String const& categoryId,
                                                    String const& bindId) {
    auto entry = bind_entry_(categoryId, bindId);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return serialize_binds(entry->get().binds());
}

std::expected<void, StarException> Input::set_binds(String const& categoryId, String const& bindId,
                                                    Json const& binds) {
    auto entry = bind_entry_(categoryId, bindId);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto array = binds.array_ptr();
    if (!array)
        return std::unexpected(std::move(array.error()));
    List<Bind> replacement;
    replacement.reserve((*array)->size());
    for (auto const& descriptor : **array) {
        auto bind = bind_from_json(descriptor);
        if (!bind)
            return std::unexpected(std::move(bind.error()));
        replacement.emplace_back(*bind);
    }
    return write_binds_(categoryId, bindId, entry->get(), std::move(replacement));
}

unsigned Input::get_tag(String const& tagName) const {
    if (pending_())
        return 0;
    auto tag = activeTags_.find_ref(tagName);
    return tag ? tag->get() : 0;
}

Input::ClipboardUnlock::ClipboardUnlock(Input& input) : input_(input) {
    ++input.clipboardAllowed_;
}

Input::ClipboardUnlock::ClipboardUnlock(ClipboardUnlock&& other) noexcept
    : input_(std::exchange(other.input_, std::nullopt)) {}

Input::ClipboardUnlock::~ClipboardUnlock() {
    if (input_)
        --input_->get().clipboardAllowed_;
}

Input::ClipboardUnlock Input::unlock_clipboard() {
    return Input::ClipboardUnlock(*this);
}

bool Input::clipboard_allowed() const {
    return clipboardAllowed_ != 0 || get_tag("clipboard") > 0;
}

}  // namespace Star