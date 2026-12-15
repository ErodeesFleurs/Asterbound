module;
import std;
import star.format;
import star.json;

import star.poly;
import star.bi_map;
import star.game_types;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.ordered_map;

import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.humanoid;
import star.mixer;
import star.gui_context;
import star.widget;
import star.pane;
import star.game_timers;
import star.pane_manager;
import star.registered_pane_manager;

namespace Star {

inline constexpr auto EMOTE_BINDINGS =
    std::to_array<std::pair<InterfaceAction, HumanoidEmote>>({
        {InterfaceAction::EmoteBlabbering, HumanoidEmote::Blabbering},
        {InterfaceAction::EmoteShouting, HumanoidEmote::Shouting},
        {InterfaceAction::EmoteHappy, HumanoidEmote::Happy},
        {InterfaceAction::EmoteSad, HumanoidEmote::Sad},
        {InterfaceAction::EmoteNeutral, HumanoidEmote::Neutral},
        {InterfaceAction::EmoteLaugh, HumanoidEmote::Laugh},
        {InterfaceAction::EmoteAnnoyed, HumanoidEmote::Annoyed},
        {InterfaceAction::EmoteOh, HumanoidEmote::Oh},
        {InterfaceAction::EmoteOooh, HumanoidEmote::Oooh},
        {InterfaceAction::EmoteBlink, HumanoidEmote::Blink},
        {InterfaceAction::EmoteWink, HumanoidEmote::Wink},
        {InterfaceAction::EmoteEat, HumanoidEmote::Eat},
        {InterfaceAction::EmoteSleep, HumanoidEmote::Sleep},
    });

enum class MainInterfacePanes {
    Inventory,
    Cockpit,
    Tech,
    Ai,
    Confirmation,
    HttpTrustDialog,  // sorry i need it here
    JoinRequest,
    Options,
    WireInterface,
    CraftingPlain,
    MmUpgrade,
    Collections,
    CharacterSwap
};

inline constexpr auto MAIN_INTERFACE_PANES_NAMES =
    sorted_enum_names(std::to_array<std::pair<MainInterfacePanes, std::string_view>>(
        {{MainInterfacePanes::Inventory, "Inventory"},
         {MainInterfacePanes::Cockpit, "Cockpit"},
         {MainInterfacePanes::Tech, "Tech"},
         {MainInterfacePanes::Ai, "Ai"},
         {MainInterfacePanes::Confirmation, "Confirmation"},
         {MainInterfacePanes::HttpTrustDialog, "HttpTrustDialog"},
         {MainInterfacePanes::JoinRequest, "JoinRequest"},
         {MainInterfacePanes::Options, "Options"},
         {MainInterfacePanes::WireInterface, "WireInterface"},
         {MainInterfacePanes::CraftingPlain, "CraftingPlain"},
         {MainInterfacePanes::MmUpgrade, "MmUpgrade"},
         {MainInterfacePanes::Collections, "Collections"},
         {MainInterfacePanes::CharacterSwap, "CharacterSwap"}}));

using MainInterfacePaneManager = RegisteredPaneManager<MainInterfacePanes>;

struct MainInterfaceConfig {
    [[nodiscard]] static std::expected<std::unique_ptr<MainInterfaceConfig>, StarException>
    load_from_assets(GuiContext& context);

    TextStyle textStyle;

    Vec2I itemCountRightAnchor;
    Vec2I inventoryItemMouseOffset;

    bool renderVirtualCursor;
    Json cursorItemSlot;

    Vec2I debugOffset;
    TextStyle debugTextStyle;
    float debugSpatialClearTime;
    float debugMapClearTime;
    Color debugBackgroundColor;
    int debugBackgroundPad;

    StringMap<StringList> macroCommands;
};

}  // namespace Star

export module star.main_interface_types;

export namespace Star {
using ::Star::MainInterfaceConfig;
using ::Star::MainInterfacePanes;
using ::Star::EMOTE_BINDINGS;
using ::Star::MAIN_INTERFACE_PANES_NAMES;
using ::Star::MainInterfacePaneManager;
}  // namespace Star
