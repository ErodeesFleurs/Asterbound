import std;
import star.json;
import star.list;
import star.root_base;
import star.input_event;
import star.string;
import star.string_view;
import star.bi_map;
import star.map;
import star.format;
import star.output_proxy;
import star.logging;
import star.key_bindings;
import star.root;

namespace Star {

constexpr unsigned KEY_CHORD_MOD_MASK = [] {
    unsigned mask = 0;
    for (auto const& pair : KEY_CHORD_MODS)
        mask |= std::to_underlying(pair.second);
    return mask;
}();

namespace {
constexpr auto INTERFACE_ACTION_NAMES =
    std::to_array<std::pair<InterfaceAction, std::string_view>>({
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
static_assert(valid_enum_names<INTERFACE_ACTION_NAMES>());
static_assert(INTERFACE_ACTION_NAMES.size() == std::to_underlying(InterfaceAction::Count));
static_assert([] {
    for (std::size_t i = 0; i < KEY_NAMES.size(); ++i)
        if (std::to_underlying(KEY_NAMES[i].first) != i)
            return false;
    for (std::size_t i = 0; i < INTERFACE_ACTION_NAMES.size(); ++i)
        if (static_cast<std::size_t>(INTERFACE_ACTION_NAMES[i].first) != i)
            return false;
    return true;
}());

std::expected<KeyChord, StarException> parse_chord(Json const& json) {
    auto type = json_detail::require_field(json, "type").and_then([](auto field) {
        return field.get().string_ref();
    });
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (type->get() != "key")
        return std::unexpected(StarException::format("Improper bindings type '{}'", type->get()));
    auto value = json_detail::require_field(json, "value");
    if (!value)
        return std::unexpected(std::move(value.error()));
    KeyChord chord{};
    if (value->get().is_type(Json::Type::String)) {
        auto name = value->get().string_ref();
        auto parsed = enum_value<KEY_NAMES>(name->get());
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        chord.key = *parsed;
    } else {
        auto code = value->get().exact_int();
        if (!code || *code < 0 || std::cmp_greater_equal(*code, KEY_NAMES.size()))
            return std::unexpected(StarException("Invalid numeric key code"));
        chord.key = static_cast<Key>(*code);
    }
    auto mods = json_detail::require_field(json, "mods");
    if (!mods)
        return std::unexpected(std::move(mods.error()));
    auto entries = mods->get().iterate_array();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        auto name = entry.string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parsed = enum_value<KEY_MOD_NAMES>(name->get());
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        chord.mods |= *parsed;
    }
    return chord;
}

bool resolve_actions(auto candidates, KeyMod held, auto match) {
    int best = -1;
    for (auto const& binding : candidates) {
        if (binding.priority < best)
            break;
        if ((held & binding.required) != binding.required)
            continue;
        best = binding.priority;
        if (match(binding.action))
            return true;
    }
    return false;
}
}  // namespace

JsonArray InterfaceActions::names() const {
    JsonArray names;
    if (!empty()) {
        names.reserve(bits_.count());
        for (auto action : ordered())
            names.emplace_back(String(INTERFACE_ACTION_NAMES[std::to_underlying(action)].second));
    }
    return names;
}

std::expected<KeyBindings, StarException> KeyBindings::create(Root& root, Json const& json,
                                                              Mode mode) {
    KeyBindings result;
    auto entries = json.iterate_object();
    if (!entries)
        return std::unexpected(
            entries.error().with_context("Could not set keybindings from configuration"));
    for (auto const& [name, descriptors] : *entries) {
        auto action = enum_value<INTERFACE_ACTION_NAMES>(name);
        if (!action)
            return std::unexpected(
                action.error().with_context("Could not set keybindings from configuration"));
        auto inputs = descriptors.iterate_array();
        if (!inputs)
            return std::unexpected(
                inputs.error().with_context(Star::format("Bindings for {}", name)));
        for (auto const& input : *inputs) {
            auto chord = parse_chord(input);
            if (!chord) {
                if (mode == Mode::Strict)
                    return std::unexpected(
                        chord.error().with_context(Star::format("Binding for {}", name)));
                if (auto logged = root.logger().warn("Could not load keybinding for {}: {}\n", name,
                                                     Star::output_exception(ExceptionDiagnostic(
                                                                                chord.error()),
                                                                            false));
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                continue;
            }
            auto priority = std::popcount(std::to_underlying(chord->mods) & KEY_CHORD_MOD_MASK);
            result.bindings_.push_back(
                {chord->key, chord->mods, *action, static_cast<std::uint8_t>(priority)});
        }
    }
    auto& bindings = result.bindings_;
    std::ranges::sort(bindings, [](Binding const& a, Binding const& b) {
        if (a.key != b.key)
            return a.key < b.key;
        if (a.priority != b.priority)
            return a.priority > b.priority;
        return std::tie(a.required, a.action) < std::tie(b.required, b.action);
    });
    bindings.erase(std::unique(bindings.begin(), bindings.end()), bindings.end());
    for (auto const& binding : bindings)
        ++result.offsets_[std::to_underlying(binding.key) + 1];
    std::partial_sum(result.offsets_.begin(), result.offsets_.end(), result.offsets_.begin());
    return result;
}

std::span<KeyBindings::Binding const> KeyBindings::candidates_(Key key) const noexcept {
    auto const i = std::to_underlying(key);
    if (i >= KEY_NAMES.size())
        return {};
    return std::span(bindings_).subspan(offsets_[i], offsets_[i + 1] - offsets_[i]);
}

InterfaceActions KeyBindings::actions(Key key) const {
    return actions(KeyChord{key, KeyMod::NoMod});
}

InterfaceActions KeyBindings::actions(InputEvent const& event) const {
    if (!std::holds_alternative<KeyDownEvent>(event))
        return {};
    auto const& down = std::get<KeyDownEvent>(event);
    return actions(KeyChord{down.key, down.mods});
}

InterfaceActions KeyBindings::actions(KeyChord chord) const {
    InterfaceActions result;
    resolve_actions(candidates_(chord.key), chord.mods, [&](InterfaceAction action) {
        result.add(action);
        return false;
    });
    return result;
}

bool KeyBindings::has_action(InputEvent const& event, InterfaceAction action) const {
    if (!std::holds_alternative<KeyDownEvent>(event))
        return false;
    auto const& down = std::get<KeyDownEvent>(event);
    return resolve_actions(candidates_(down.key), down.mods,
                           [action](InterfaceAction candidate) { return candidate == action; });
}

bool KeyBindings::has_action_for_key(Key key, InterfaceAction action) const {
    return std::ranges::any_of(candidates_(key), [action](Binding const& binding) {
        return binding.action == action;
    });
}

InterfaceActions KeyBindings::actions_for_key(Key key) const {
    InterfaceActions result;
    for (auto const& binding : candidates_(key))
        result.add(binding.action);
    return result;
}

}  // namespace Star
