module;
import std;
import star.format;
import star.json;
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
import star.bi_map;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.ordered_map;

import star.lua_components;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.pane;
import star.game_timers;
import star.pane_manager;
import star.registered_pane_manager;
import star.release_check;
import star.application_controller;

import star.animation;

import star.interface_cursor;
import star.widget_parsing;
import star.gui_reader;
import star.list_widget;
import star.ambient;

namespace Star {
class UniverseClient;
class Renderer;
}  // namespace Star

namespace Star {

class Player;
class PlayerStorage;
class CharCreationPane;
class CharSelectionPane;
class OptionsMenu;
class ModsMenu;
class GuiContext;
class Pane;
class PaneManager;
class Mixer;
class EnvironmentPainter;
class CelestialMasterDatabase;
class ButtonWidget;
class Sky;

enum class TitleState {
    Main,
    Options,
    Mods,
    SinglePlayerSelectCharacter,
    SinglePlayerCreateCharacter,
    MultiPlayerSelectCharacter,
    MultiPlayerCreateCharacter,
    MultiPlayerConnect,
    StartSinglePlayer,
    StartMultiPlayer,
    Quit
};

class TitleScreen : public std::enable_shared_from_this<TitleScreen> {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<TitleScreen>, StarException>
    create(GuiContext& context, std::shared_ptr<PlayerStorage> playerStorage,
           std::shared_ptr<Mixer> mixer, std::shared_ptr<UniverseClient> client);
    ~TitleScreen();
    [[nodiscard]] std::expected<void, StarException> close();

    [[nodiscard]] std::expected<void, StarException>
    render_init(std::shared_ptr<Renderer> renderer);

    [[nodiscard]] std::expected<void, StarException> render(float interpolation,
                                                            bool shaderFallback);

    [[nodiscard]] std::expected<bool, StarException> handle_input_event(InputEvent const& event);
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    [[nodiscard]] std::expected<bool, StarException> text_input_active() const;

    using TitlePaneManager = RegisteredPaneManager<String>;
    TitlePaneManager& pane_manager();

    TitleState current_state() const;
    // TitleState is StartSinglePlayer, StartMultiPlayer, or Quit
    bool finished_state() const;
    [[nodiscard]] std::expected<void, StarException> reset_state();
    // Switches to multi player select character screen immediately, skipping the
    // connection screen if 'skipConnection' is true.  If the player backs out of
    // the multiplayer menu, the skip connection is forgotten.
    [[nodiscard]] std::expected<void, StarException>
    go_to_multi_player_select_character(bool skipConnection);
    [[nodiscard]] std::expected<void, StarException> show_connection_error(String const& field,
                                                                           String const& message);

    void stop_music();

    std::shared_ptr<Player> currently_selected_player() const;

    String multi_player_address() const;
    [[nodiscard]] std::expected<void, StarException> set_multi_player_address(String address);

    String multi_player_port() const;
    [[nodiscard]] std::expected<void, StarException> set_multi_player_port(String port);

    String multi_player_account() const;
    [[nodiscard]] std::expected<void, StarException> set_multi_player_account(String account);

    String multi_player_password() const;
    [[nodiscard]] std::expected<void, StarException> set_multi_player_password(String password);

    bool multi_player_force_legacy() const;
    [[nodiscard]] std::expected<void, StarException>
    set_multi_player_force_legacy(bool const& forceLegacy);
private:
    TitleScreen(GuiContext& context, std::shared_ptr<PlayerStorage> playerStorage,
                std::shared_ptr<Mixer> mixer);
    [[nodiscard]] std::expected<void, StarException>
    initialize_(std::shared_ptr<UniverseClient> client);
    [[nodiscard]] std::expected<void, StarException> init_main_menu_();
    [[nodiscard]] std::expected<void, StarException> position_update_button_(Vec2I const& viewport);
    void refresh_update_button_(bool openFailed = false);
    void discard_update_button_(StarException const& error);
    [[nodiscard]] std::expected<void, StarException> init_char_selection_menu_();
    [[nodiscard]] std::expected<void, StarException> init_char_creation_menu_();
    [[nodiscard]] std::expected<void, StarException> init_multi_player_menu_();
    [[nodiscard]] std::expected<void, StarException>
    init_options_menu_(std::shared_ptr<UniverseClient> client);
    [[nodiscard]] std::expected<void, StarException> init_mods_menu_();

    [[nodiscard]] std::expected<void, StarException> render_cursor_();

    [[nodiscard]] std::expected<void, StarException> switch_state_(TitleState titleState);
    [[nodiscard]] std::expected<void, StarException> back_();

    [[nodiscard]] std::expected<void, StarException> populate_server_list_(ListWidget& list,
                                                                           Json const& servers);
    [[nodiscard]] std::expected<void, StarException> save_server_list_(ListWidget& list,
                                                                       Json servers);
    [[nodiscard]] std::expected<void, StarException> select_server_(ListWidget& list);

    float interface_scale_() const;

    using ScriptComponent = LuaUpdateScript;
    std::shared_ptr<ScriptComponent> scriptComponent_;

    GuiContext& guiContext_;

    std::shared_ptr<Renderer> renderer_;
    std::shared_ptr<EnvironmentPainter> environmentPainter_;

    std::shared_ptr<Pane> multiPlayerMenu_;
    std::shared_ptr<Pane> serverSelectPane_;
    Json serverList_;

    std::shared_ptr<TitlePaneManager> paneManager_;
    std::weak_ptr<OptionsMenu> optionsMenu_;

    Vec2I cursorScreenPos_;
    std::shared_ptr<InterfaceCursor> cursor_;
    TitleState titleState_;
    bool switchingState_{};
    bool stateReady_{};

    std::shared_ptr<Pane> mainMenu_;
    std::shared_ptr<Pane> backgroundMenu_;
    List<std::pair<std::shared_ptr<ButtonWidget>, Vec2I>> rightAnchoredButtons_;
    ReleaseCheck releaseCheck_;
    StandaloneUpdateState updateState_ = StandaloneUpdateState::Unsupported;
    std::shared_ptr<ButtonWidget> modsButton_;
    std::shared_ptr<ButtonWidget> updateButton_;

    std::shared_ptr<Player> mainAppPlayer_;
    std::shared_ptr<PlayerStorage> playerStorage_;

    bool skipMultiPlayerConnection_;
    String connectionAddress_;
    String connectionPort_;
    String account_;
    String password_;
    bool forceLegacy_;

    std::shared_ptr<CelestialMasterDatabase> celestialDatabase_;

    std::shared_ptr<Mixer> mixer_;

    std::shared_ptr<Sky> skyBackdrop_;
    Vec4B skyBackdropDarken_{0, 0, 0, 64};

    StringList dayMusic_, nightMusic_;
    std::shared_ptr<AudioInstance> currentMusicTrack_;
    AmbientManager musicTrackManager_;
};

}  // namespace Star

export module star.title_screen;

export namespace Star {
using ::Star::Player;
using ::Star::PlayerStorage;
using ::Star::CharCreationPane;
using ::Star::CharSelectionPane;
using ::Star::OptionsMenu;
using ::Star::ModsMenu;
using ::Star::GuiContext;
using ::Star::Pane;
using ::Star::PaneManager;
using ::Star::Mixer;
using ::Star::EnvironmentPainter;
using ::Star::CelestialMasterDatabase;
using ::Star::ButtonWidget;
using ::Star::Sky;
using ::Star::TitleScreen;
using ::Star::TitleState;
}  // namespace Star
