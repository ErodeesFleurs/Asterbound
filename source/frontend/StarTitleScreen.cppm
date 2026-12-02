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

class TitleScreen {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<TitleScreen>, StarException>
    create(GuiContext& context, std::shared_ptr<PlayerStorage> player_storage,
           std::shared_ptr<Mixer> mixer, std::shared_ptr<UniverseClient> client);
    ~TitleScreen();
    [[nodiscard]] std::expected<void, StarException> close();

    [[nodiscard]] std::expected<void, StarException> renderInit(std::shared_ptr<Renderer> renderer);

    [[nodiscard]] std::expected<void, StarException> render(float interpolation);

    [[nodiscard]] std::expected<bool, StarException> handleInputEvent(InputEvent const& event);
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    [[nodiscard]] std::expected<bool, StarException> textInputActive() const;

    using TitlePaneManager = RegisteredPaneManager<String>;
    TitlePaneManager& paneManager();

    TitleState currentState() const;
    // TitleState is StartSinglePlayer, StartMultiPlayer, or Quit
    bool finishedState() const;
    [[nodiscard]] std::expected<void, StarException> resetState();
    // Switches to multi player select character screen immediately, skipping the
    // connection screen if 'skipConnection' is true.  If the player backs out of
    // the multiplayer menu, the skip connection is forgotten.
    [[nodiscard]] std::expected<void, StarException>
    goToMultiPlayerSelectCharacter(bool skipConnection);
    [[nodiscard]] std::expected<void, StarException> showConnectionError(String const& field,
                                                                         String const& message);

    void stop_music();

    std::shared_ptr<Player> currentlySelectedPlayer() const;

    String multiPlayerAddress() const;
    [[nodiscard]] std::expected<void, StarException> setMultiPlayerAddress(String address);

    String multiPlayerPort() const;
    [[nodiscard]] std::expected<void, StarException> setMultiPlayerPort(String port);

    String multiPlayerAccount() const;
    [[nodiscard]] std::expected<void, StarException> setMultiPlayerAccount(String account);

    String multiPlayerPassword() const;
    [[nodiscard]] std::expected<void, StarException> setMultiPlayerPassword(String password);

    bool multiPlayerForceLegacy() const;
    [[nodiscard]] std::expected<void, StarException>
    setMultiPlayerForceLegacy(bool const& forceLegacy);
private:
    TitleScreen(GuiContext& context, std::shared_ptr<PlayerStorage> player_storage,
                std::shared_ptr<Mixer> mixer);
    [[nodiscard]] std::expected<void, StarException>
    initialize(std::shared_ptr<UniverseClient> client);
    [[nodiscard]] std::expected<void, StarException> initMainMenu();
    [[nodiscard]] std::expected<void, StarException> positionUpdateButton(Vec2I const& viewport);
    void refreshUpdateButton(bool openFailed = false);
    void discardUpdateButton(StarException const& error);
    [[nodiscard]] std::expected<void, StarException> initCharSelectionMenu();
    [[nodiscard]] std::expected<void, StarException> initCharCreationMenu();
    [[nodiscard]] std::expected<void, StarException> initMultiPlayerMenu();
    [[nodiscard]] std::expected<void, StarException>
    initOptionsMenu(std::shared_ptr<UniverseClient> client);
    [[nodiscard]] std::expected<void, StarException> initModsMenu();

    [[nodiscard]] std::expected<void, StarException> renderCursor();

    [[nodiscard]] std::expected<void, StarException> switchState(TitleState titleState);
    [[nodiscard]] std::expected<void, StarException> back();

    [[nodiscard]] std::expected<void, StarException> populateServerList(ListWidget& list);

    float interfaceScale() const;

    using ScriptComponent = LuaUpdateScript;
    std::shared_ptr<ScriptComponent> m_scriptComponent;

    GuiContext& m_guiContext;

    std::shared_ptr<Renderer> m_renderer;
    std::shared_ptr<EnvironmentPainter> m_environmentPainter;

    std::shared_ptr<Pane> m_multiPlayerMenu;
    std::shared_ptr<Pane> m_serverSelectPane;
    Json m_serverList;

    std::shared_ptr<TitlePaneManager> m_paneManager;
    std::weak_ptr<OptionsMenu> m_optionsMenu;

    Vec2I m_cursorScreenPos;
    std::shared_ptr<InterfaceCursor> m_cursor;
    TitleState m_titleState;

    std::shared_ptr<Pane> m_mainMenu;
    std::shared_ptr<Pane> m_backgroundMenu;
    List<std::pair<std::shared_ptr<ButtonWidget>, Vec2I>> m_rightAnchoredButtons;
    ReleaseCheck m_releaseCheck;
    StandaloneUpdateState m_updateState = StandaloneUpdateState::Unsupported;
    std::shared_ptr<ButtonWidget> m_modsButton;
    std::shared_ptr<ButtonWidget> m_updateButton;

    std::shared_ptr<Player> m_mainAppPlayer;
    std::shared_ptr<PlayerStorage> m_player_storage;

    bool m_skipMultiPlayerConnection;
    String m_connectionAddress;
    String m_connectionPort;
    String m_account;
    String m_password;
    bool m_forceLegacy;

    std::shared_ptr<CelestialMasterDatabase> m_celestial_database;

    std::shared_ptr<Mixer> m_mixer;

    std::shared_ptr<Sky> m_skyBackdrop;
    Vec4B m_skyBackdropDarken{0, 0, 0, 64};

    StringList m_dayMusic, m_nightMusic;
    std::shared_ptr<AudioInstance> m_current_music_track;
    AmbientManager m_music_track_manager;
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
