module;

import std;
import star.format;
import star.json;
import star.input_event;

namespace Star {

class Root;

enum class InterfaceAction {
    None,
    PlayerUp,
    PlayerDown,
    PlayerLeft,
    PlayerRight,
    PlayerJump,
    PlayerMainItem,
    PlayerAltItem,
    PlayerDropItem,
    PlayerInteract,
    PlayerShifting,
    PlayerTechAction1,
    PlayerTechAction2,
    PlayerTechAction3,
    EmoteBlabbering,
    EmoteShouting,
    EmoteHappy,
    EmoteSad,
    EmoteNeutral,
    EmoteLaugh,
    EmoteAnnoyed,
    EmoteOh,
    EmoteOooh,
    EmoteBlink,
    EmoteWink,
    EmoteEat,
    EmoteSleep,
    ShowLabels,
    CameraShift,
    TitleBack,
    CinematicSkip,
    CinematicNext,
    GuiClose,
    GuiShifting,
    KeybindingClear,
    KeybindingCancel,
    ChatPageUp,
    ChatPageDown,
    ChatPreviousLine,
    ChatNextLine,
    ChatSendLine,
    ChatBegin,
    ChatBeginCommand,
    ChatStop,
    InterfaceShowHelp,
    InterfaceHideHud,
    InterfaceChangeBarGroup,
    InterfaceDeselectHands,
    InterfaceBar1,
    InterfaceBar2,
    InterfaceBar3,
    InterfaceBar4,
    InterfaceBar5,
    InterfaceBar6,
    InterfaceBar7,
    InterfaceBar8,
    InterfaceBar9,
    InterfaceBar10,
    EssentialBar1,
    EssentialBar2,
    EssentialBar3,
    EssentialBar4,
    InterfaceRepeatCommand,
    InterfaceToggleFullscreen,
    InterfaceReload,
    InterfaceEscapeMenu,
    InterfaceInventory,
    InterfaceCodex,
    InterfaceQuest,
    InterfaceCrafting,
    // Cardinality for local action snapshots; not a bindable action.
    Count,
};
class InterfaceActions {
public:
    constexpr InterfaceActions() = default;
    constexpr InterfaceActions(std::initializer_list<InterfaceAction> actions) {
        for (auto action : actions)
            add(action);
    }

    constexpr void add(InterfaceAction action) {
        bits_.set(std::to_underlying(action));
    }
    constexpr InterfaceActions& operator|=(InterfaceActions const& other) noexcept {
        bits_ |= other.bits_;
        return *this;
    }
    [[nodiscard]] constexpr bool contains(InterfaceAction action) const noexcept {
        auto index = static_cast<std::size_t>(action);
        return index < bits_.size() && bits_[index];
    }
    [[nodiscard]] constexpr bool empty() const noexcept {
        return bits_.none();
    }
    bool operator==(InterfaceActions const&) const = default;

    // Preserve the original set's enum order for Lua and native dispatch.
    [[nodiscard]] auto ordered() const& {
        return std::views::iota(0, std::to_underlying(InterfaceAction::Count)) |
               std::views::transform([](int i) { return static_cast<InterfaceAction>(i); }) |
               std::views::filter([this](InterfaceAction action) { return contains(action); });
    }
    void ordered() const&& = delete;
    [[nodiscard]] JsonArray names() const;
private:
    std::bitset<std::to_underlying(InterfaceAction::Count)> bits_;
};

struct KeyChord {
    Key key;
    KeyMod mods;

    auto operator<=>(KeyChord const& rhs) const = default;
};

class KeyBindings {
public:
    enum class Mode { Runtime, Strict };
    [[nodiscard]] static std::expected<KeyBindings, StarException>
    create(Root& root, Json const& json, Mode mode = Mode::Runtime);

    [[nodiscard]] InterfaceActions actions(Key key) const;
    [[nodiscard]] InterfaceActions actions(InputEvent const& event) const;
    [[nodiscard]] InterfaceActions actions(KeyChord chord) const;
    [[nodiscard]] InterfaceActions actions_for_key(Key key) const;
    [[nodiscard]] bool has_action(InputEvent const& event, InterfaceAction action) const;
    [[nodiscard]] bool has_action_for_key(Key key, InterfaceAction action) const;
private:
    struct Binding {
        Key key;
        KeyMod required;
        InterfaceAction action;
        std::uint8_t priority;
        bool operator==(Binding const&) const = default;
    };
    [[nodiscard]] std::span<Binding const> candidates_(Key key) const noexcept;
    std::array<std::size_t, KEY_NAMES.size() + 1> offsets_{};
    std::vector<Binding> bindings_;
};

}  // namespace Star

export module star.key_bindings;

export namespace Star {
using ::Star::InterfaceAction;
using ::Star::KeyChord;
using ::Star::KeyBindings;
using ::Star::InterfaceActions;
}  // namespace Star
