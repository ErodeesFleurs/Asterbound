import std;
import star.json;
import star.json_extra;
import star.input_event;
import star.set;
import star.ordered_map;
import star.map;
import star.string;
import star.bi_map;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.listener;
import star.format;
import star.output_proxy;
import star.logging;

import star.key_bindings;
import star.asset_source;
import star.assets;
import star.root_base;
import star.root;
import star.configuration;

namespace Star {

constexpr unsigned KEY_CHORD_MOD_MASK = [] {
    unsigned mask = 0;
    for (auto const& pair : KEY_CHORD_MODS)
        mask |= std::to_underlying(pair.second);
    return mask;
}();

extern std::expected<EnumMap<InterfaceAction>, StarException> const INTERFACE_ACTION_NAMES =
    EnumMap<InterfaceAction>::create({
        {InterfaceAction::None, "None"},
        {InterfaceAction::PlayerUp, "PlayerUp"},
        {InterfaceAction::PlayerDown, "PlayerDown"},
        {InterfaceAction::PlayerLeft, "PlayerLeft"},
        {InterfaceAction::PlayerRight, "PlayerRight"},
        {InterfaceAction::PlayerJump, "PlayerJump"},
        {InterfaceAction::PlayerMainItem, "PlayerMainItem"},
        {InterfaceAction::PlayerAltItem, "PlayerAltItem"},
        {InterfaceAction::PlayerDropItem, "PlayerDropItem"},
        {InterfaceAction::PlayerInteract, "PlayerInteract"},
        {InterfaceAction::PlayerShifting, "PlayerShifting"},
        {InterfaceAction::PlayerTechAction1, "PlayerTechAction1"},
        {InterfaceAction::PlayerTechAction2, "PlayerTechAction2"},
        {InterfaceAction::PlayerTechAction3, "PlayerTechAction3"},
        {InterfaceAction::EmoteBlabbering, "EmoteBlabbering"},
        {InterfaceAction::EmoteShouting, "EmoteShouting"},
        {InterfaceAction::EmoteHappy, "EmoteHappy"},
        {InterfaceAction::EmoteSad, "EmoteSad"},
        {InterfaceAction::EmoteNeutral, "EmoteNeutral"},
        {InterfaceAction::EmoteLaugh, "EmoteLaugh"},
        {InterfaceAction::EmoteAnnoyed, "EmoteAnnoyed"},
        {InterfaceAction::EmoteOh, "EmoteOh"},
        {InterfaceAction::EmoteOooh, "EmoteOooh"},
        {InterfaceAction::EmoteBlink, "EmoteBlink"},
        {InterfaceAction::EmoteWink, "EmoteWink"},
        {InterfaceAction::EmoteEat, "EmoteEat"},
        {InterfaceAction::EmoteSleep, "EmoteSleep"},
        {InterfaceAction::ShowLabels, "ShowLabels"},
        {InterfaceAction::CameraShift, "CameraShift"},
        {InterfaceAction::TitleBack, "TitleBack"},
        {InterfaceAction::CinematicSkip, "CinematicSkip"},
        {InterfaceAction::CinematicNext, "CinematicNext"},
        {InterfaceAction::GuiClose, "GuiClose"},
        {InterfaceAction::GuiShifting, "GuiShifting"},
        {InterfaceAction::KeybindingClear, "KeybindingClear"},
        {InterfaceAction::KeybindingCancel, "KeybindingCancel"},
        {InterfaceAction::ChatPageUp, "ChatPageUp"},
        {InterfaceAction::ChatPageDown, "ChatPageDown"},
        {InterfaceAction::ChatPreviousLine, "ChatPreviousLine"},
        {InterfaceAction::ChatNextLine, "ChatNextLine"},
        {InterfaceAction::ChatSendLine, "ChatSendLine"},
        {InterfaceAction::ChatBegin, "ChatBegin"},
        {InterfaceAction::ChatBeginCommand, "ChatBeginCommand"},
        {InterfaceAction::ChatStop, "ChatStop"},
        {InterfaceAction::InterfaceShowHelp, "InterfaceShowHelp"},
        {InterfaceAction::InterfaceHideHud, "InterfaceHideHud"},
        {InterfaceAction::InterfaceChangeBarGroup, "InterfaceChangeBarGroup"},
        {InterfaceAction::InterfaceDeselectHands, "InterfaceDeselectHands"},
        {InterfaceAction::InterfaceBar1, "InterfaceBar1"},
        {InterfaceAction::InterfaceBar2, "InterfaceBar2"},
        {InterfaceAction::InterfaceBar3, "InterfaceBar3"},
        {InterfaceAction::InterfaceBar4, "InterfaceBar4"},
        {InterfaceAction::InterfaceBar5, "InterfaceBar5"},
        {InterfaceAction::InterfaceBar6, "InterfaceBar6"},
        {InterfaceAction::InterfaceBar7, "InterfaceBar7"},
        {InterfaceAction::InterfaceBar8, "InterfaceBar8"},
        {InterfaceAction::InterfaceBar9, "InterfaceBar9"},
        {InterfaceAction::InterfaceBar10, "InterfaceBar10"},
        {InterfaceAction::EssentialBar1, "EssentialBar1"},
        {InterfaceAction::EssentialBar2, "EssentialBar2"},
        {InterfaceAction::EssentialBar3, "EssentialBar3"},
        {InterfaceAction::EssentialBar4, "EssentialBar4"},
        {InterfaceAction::InterfaceRepeatCommand, "InterfaceRepeatCommand"},
        {InterfaceAction::InterfaceToggleFullscreen, "InterfaceToggleFullscreen"},
        {InterfaceAction::InterfaceReload, "InterfaceReload"},
        {InterfaceAction::InterfaceEscapeMenu, "InterfaceEscapeMenu"},
        {InterfaceAction::InterfaceInventory, "InterfaceInventory"},
        {InterfaceAction::InterfaceCodex, "InterfaceCodex"},
        {InterfaceAction::InterfaceQuest, "InterfaceQuest"},
        {InterfaceAction::InterfaceCrafting, "InterfaceCrafting"},
    });

std::expected<KeyChord, StarException> input_descriptor_from_json(Json const& json) {
    Key key;
    auto type = json.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type != "key")
        return std::unexpected(StarException::format("Improper bindings type '{}'", *type));
    auto value = json.get("value");
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (value->is_type(Json::Type::String)) {
        auto name = value->to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parsed = enum_value<KEY_NAMES>(*name);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        key = *parsed;
    } else if (value->can_convert(Json::Type::Int)) {
        auto number = value->to_uint();
        if (!number)
            return std::unexpected(std::move(number.error()));
        key = static_cast<Key>(*number);
    } else {
        auto repr = value->repr();
        if (!repr)
            return std::unexpected(std::move(repr.error()));
        return std::unexpected(StarException::format("Improper key value '{}'", *repr));
    }
    auto modsJson = json.get("mods");
    if (!modsJson)
        return std::unexpected(std::move(modsJson.error()));
    auto entries = modsJson->iterate_array();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    KeyMod mods = KeyMod::NoMod;
    for (auto const& entry : *entries) {
        auto name = entry.to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parsed = enum_value<KEY_MOD_NAMES>(*name);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        mods |= *parsed;
    }
    return KeyChord{.key = key, .mods = mods};
}

std::expected<Json, StarException> input_descriptor_to_json(KeyChord const& chord) {
    JsonArray modNames;
    for (auto const& p : KEY_MOD_NAMES) {
        if ((chord.mods & p.first) != KeyMod::NoMod)
            modNames.push_back(String(p.second));
    }
    auto name = enum_name<KEY_NAMES>(chord.key);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return JsonObject{{"type", "key"}, {"value", String(*name)}, {"mods", modNames}};
}

std::expected<String, StarException> print_input_descriptor(KeyChord chord) {
    StringList modNames;
    for (auto const& p : KEY_MOD_NAMES) {
        if ((chord.mods & p.first) != KeyMod::NoMod)
            modNames.push_back(String(p.second));
    }
    auto name = enum_name<KEY_NAMES>(chord.key);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return String::join_with(" + ", modNames.join(" + "), String(*name));
}

KeyBindings::KeyBindings() = default;

std::expected<KeyBindings, StarException> KeyBindings::create(Root& root, Json const& json) {
    if (!INTERFACE_ACTION_NAMES)
        return std::unexpected(INTERFACE_ACTION_NAMES.error().with_context(
            "Could not set keybindings from configuration"));
    KeyBindings bindings;
    auto entries = json.iterate_object();
    if (!entries)
        return std::unexpected(
            entries.error().with_context("Could not set keybindings from configuration"));
    for (auto const& entry : *entries) {
        auto action = INTERFACE_ACTION_NAMES->get_left(entry.first);
        if (!action)
            return std::unexpected(
                action.error().with_context("Could not set keybindings from configuration"));
        auto inputs = entry.second.iterate_array();
        if (!inputs)
            return std::unexpected(
                inputs.error().with_context("Could not set keybindings from configuration"));
        for (auto const& input : *inputs) {
            auto chord = input_descriptor_from_json(input);
            if (!chord) {
                auto logged =
                    root.logger().warn("Could not load keybinding for {}: {}\n", entry.first,
                                       Star::output_exception(ExceptionDiagnostic(chord.error()),
                                                              false));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }
            bindings.actions_[chord->key].push_back({chord->mods, action->get()});
        }
    }
    return bindings;
}

Set<InterfaceAction> KeyBindings::actions(Key key) const {
    return actions(KeyChord{.key = key, .mods = KeyMod::NoMod});
}

Set<InterfaceAction> KeyBindings::actions(InputEvent const& event) const {
    if (!std::holds_alternative<KeyDownEvent>(event))
        return {};
    auto const& down{std::get<KeyDownEvent>(event)};
    return actions(KeyChord{down.key, down.mods});
}

namespace {
void resolve_actions(auto const& bindings, KeyMod held, auto onMatch) {
    if (!bindings)
        return;
    int best{};
    for (auto const& [required, action] : bindings->get()) {
        if ((required & held) != required)
            continue;
        // Lock states can be required, but don't increase a chord's priority.
        int const priority{std::popcount(std::to_underlying(required) & KEY_CHORD_MOD_MASK)};
        if (priority < best)
            continue;
        onMatch(action, priority > best);
        best = priority;
    }
}
}  // namespace

Set<InterfaceAction> KeyBindings::actions(KeyChord chord) const {
    Set<InterfaceAction> matching;
    resolve_actions(actions_.find_ref(chord.key), chord.mods,
                    [&](InterfaceAction action, bool moreSpecific) {
                        if (moreSpecific)
                            matching.clear();
                        matching.add(action);
                    });
    return matching;
}

bool KeyBindings::has_action(InputEvent const& event, InterfaceAction action) const {
    if (!std::holds_alternative<KeyDownEvent>(event))
        return false;
    auto const& down{std::get<KeyDownEvent>(event)};
    bool found{};
    resolve_actions(actions_.find_ref(down.key), down.mods,
                    [&](InterfaceAction candidate, bool moreSpecific) {
                        found = candidate == action || (!moreSpecific && found);
                    });
    return found;
}

bool KeyBindings::has_action_for_key(Key key, InterfaceAction action) const {
    // Key releases have no modifiers, so any binding on the primary key counts.
    if (auto bindings = actions_.find_ref(key)) {
        for (auto const& binding : bindings->get())
            if (binding.second == action)
                return true;
    }
    return false;
}

Set<InterfaceAction> KeyBindings::actions_for_key(Key key) const {
    Set<InterfaceAction> matching;
    if (auto bindings = actions_.find_ref(key)) {
        for (auto const& pair : bindings->get())
            matching.add(pair.second);
    }
    return matching;
}

}  // namespace Star
