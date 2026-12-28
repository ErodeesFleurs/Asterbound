module;
import std;
import star.json;
import star.string;
import star.list;
import star.vector;
import star.byte_array;
import star.application;
import star.fixed_scheduler;
import star.input_event;
import star.host_address;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.world_render_data;
import star.key_bindings;
import star.assets;
import star.root;
import star.logging;
import star.format;
import star.world_camera;
import star.renderer;

namespace Star {

struct ConfigurationSnapshot;
class Input;
class Voice;
class MainMixer;
class GuiContext;
class Cinematic;
class ErrorScreen;
class PlayerStorage;
class Statistics;
class UniverseClient;
class TitleScreen;
class Player;
class WorldPainter;
class MainInterface;
class UniverseServer;
class LuaHttpSession;
class LuaCallbacks;
class WorldClient;

class ClientApplication : public Application {
public:
    Logger& logger() const override {
        return root_->logger();
    }
    ~ClientApplication() override;
    [[nodiscard]] std::expected<void, StarException>
    set_post_process_layer_passes(String const& layer, unsigned const& passes);
    [[nodiscard]] std::expected<void, StarException>
    set_post_process_group_enabled(String const& group, bool const& enabled,
                                   std::optional<bool> const& save);
    [[nodiscard]] std::expected<bool, StarException>
    post_process_group_enabled(String const& group);
    [[nodiscard]] std::expected<Json, StarException> post_process_groups();
    unsigned frames_skipped() const override;

    struct GpuTimingCursor {
        std::chrono::steady_clock::time_point expires{};
        std::uint64_t revision = 0;
    };
    [[nodiscard]] std::optional<std::reference_wrapper<GpuTimings const>>
    poll_gpu_timings(GpuTimingCursor& cursor);
protected:
    [[nodiscard]] std::expected<void, StarException>
    startup(StringList const& cmdLineArgs) override;
    [[nodiscard]] std::expected<void, StarException> shutdown() override;

    [[nodiscard]] std::expected<void, StarException> window_changed(WindowMode windowMode,
                                                                    Vec2U screenSize) override;
    [[nodiscard]] std::expected<void, StarException> window_focus_lost() override;

    [[nodiscard]] std::expected<void, StarException>
    process_input(InputEvent const& event) override;

    [[nodiscard]] std::expected<void, StarException> update() override;
    [[nodiscard]] std::expected<void, StarException> render() override;
    [[nodiscard]] std::expected<void, StarException> frame_presented() override;

    [[nodiscard]] std::expected<void, StarException> get_audio_data(std::span<std::int16_t> stream,
                                                                    std::size_t len) override;
private:
    [[nodiscard]] std::expected<void, StarException> application_init() override;
    [[nodiscard]] std::expected<void, StarException> render_init() override;

    enum class MainAppState {
        Quit,
        Startup,
        SteamFlatpakWarning,
        Mods,
        ModsWarning,
        Splash,
        Error,
        Title,
        SinglePlayer,
        MultiPlayer
    };

    struct PendingMultiPlayerConnection {
        std::variant<P2PNetworkingPeerId, HostAddressWithPort> server;
        String account;
        String password;
        bool forceLegacy;
    };

    struct PostProcessGroup {
        bool enabled;
    };

    struct PostProcessLayer {
        List<String> effects;
        unsigned passes;
        std::optional<std::reference_wrapper<PostProcessGroup>> group;
        bool worldEmission;
    };

    struct CameraSmoothingSettings {
        float radius;
        float factor;
        float deadzone;
    };

    struct CameraSmoothingCache {
        std::weak_ptr<Assets const> assets;
        std::weak_ptr<JsonObject const> document;
        std::uint64_t epoch;
        CameraSmoothingSettings settings;
    };

    struct SurfaceEffects {
        bool water;
        bool spriteMask;
        unsigned shadowDivisor;
        bool bounce;
        bool operator==(SurfaceEffects const&) const = default;
    };
    [[nodiscard]] static std::expected<SurfaceEffects, StarException>
    surface_effects_(Json const& settings);

    [[nodiscard]] std::expected<void, StarException>
    sync_render_effects_(ConfigurationSnapshot const& snapshot);
    [[nodiscard]] std::expected<void, StarException> apply_render_settings_(Json const& settings);
    [[nodiscard]] std::expected<void, StarException> sync_playback_(Json const& settings);

    [[nodiscard]] std::expected<void, StarException> change_state_(MainAppState newState);
    [[nodiscard]] std::expected<void, StarException>
    prepare_state_cinematic_(MainAppState newState);
    [[nodiscard]] std::expected<void, StarException> teardown_transition_(MainAppState oldState,
                                                                          MainAppState newState);
    [[nodiscard]] std::expected<void, StarException> prepare_title_services_();
    void install_player_reload_callbacks_();
    void clear_local_input_();
    void reset_player_camera_();
    [[nodiscard]] std::expected<void, StarException> prepare_title_form_();
    [[nodiscard]] std::expected<void, StarException> start_session_(MainAppState newState);
    // False means setError completed recovery to the title, not a ready session.
    [[nodiscard]] std::expected<bool, StarException> activate_session_player_();
    [[nodiscard]] std::expected<bool, StarException> connect_multi_player_();
    [[nodiscard]] std::expected<bool, StarException> connect_single_player_();
    [[nodiscard]] std::expected<void, StarException> prepare_session_interface_();
    [[nodiscard]] std::expected<void, StarException> update_http_();
    [[nodiscard]] std::expected<void, StarException>
    install_lua_callbacks_(String const& name,
                           std::expected<LuaCallbacks, StarException> callbacks);
    [[nodiscard]] std::expected<void, StarException>
    recover_to_title_(std::expected<void, StarException> logged,
                      std::expected<void, StarException> displayed);
    [[nodiscard]] std::expected<void, StarException> set_error_(String const& error);
    [[nodiscard]] std::expected<void, StarException> set_error_(String const& error,
                                                                ExceptionDiagnostic const& e);

    [[nodiscard]] std::expected<void, StarException> load_mods_();
    [[nodiscard]] std::expected<StringList, StarException>
    collect_ugc_directories_(UserGeneratedContentService const& service);
    [[nodiscard]] std::expected<void, StarException> update_steam_flatpak_warning_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_mods_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_mods_warning_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_splash_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_error_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_title_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_running_(float dt);

    bool is_held_action_taken_(InterfaceAction action) const;

    [[nodiscard]] std::expected<void, StarException> update_camera_(float dt);
    [[nodiscard]] std::expected<CameraSmoothingSettings, StarException>
    camera_smoothing_settings_();
    void restore_presented_camera_();

    std::unique_ptr<Root> root_;
    std::optional<Root::Loading> rootLoader_;

    MainAppState state_ = MainAppState::Startup;

    enum class Playback { Starting, Always, FocusedOnly };
    std::atomic<Playback> playback_ = Playback::Starting;

    // Valid after applicationInit is called
    std::unique_ptr<MainMixer> mainMixer_;
    std::shared_ptr<GuiContext> guiContext_;
    std::shared_ptr<Input> input_;
    std::shared_ptr<Voice> voice_;
    std::shared_ptr<LuaHttpSession> httpSession_;
    std::optional<std::uint64_t> displayedApproval_;

    // Valid after renderInit is called the first time
    std::shared_ptr<Cinematic> cinematicOverlay_;
    std::shared_ptr<ErrorScreen> errorScreen_;

    // Valid if main app state >= Title
    std::shared_ptr<PlayerStorage> playerStorage_;
    std::shared_ptr<Statistics> statistics_;
    std::shared_ptr<UniverseClient> universeClient_;
    std::shared_ptr<TitleScreen> titleScreen_;

    // Valid if main app state > Title
    std::shared_ptr<Player> player_;
    std::shared_ptr<WorldPainter> worldPainter_;
    WorldFrames frames_;
    RenderTimeline renderTimeline_;
    std::unique_ptr<MainInterface> mainInterface_;

    StringMap<PostProcessGroup> postProcessGroups_;
    List<PostProcessLayer> postProcessLayers_;
    bool worldEmissionRequested_ = false;
    bool shaderFallback_ = false;
    StringMap<std::size_t> labelledPostProcessLayers_;

    // Valid if main app state == SinglePlayer
    std::shared_ptr<UniverseServer> universeServer_;

    float cameraXOffset_ = 0.0f;
    float cameraYOffset_ = 0.0f;
    bool snapBackCameraOffset_ = false;
    float cameraOffsetDownTime_ = 0.f;
    Vec2F cameraPositionSmoother_;
    Vec2F cameraSmoothDelta_;
    std::optional<CameraSmoothingCache> cameraSmoothingCache_;
    int cameraZoomDirection_ = 0;
    std::weak_ptr<WorldClient> presentedWorld_;
    std::weak_ptr<Player> presentedPlayer_;
    std::uint64_t presentedPlayerEpoch_ = 0;
    std::uint64_t presentedRenderEpoch_ = 0;
    struct PresentedCamera {
        WorldCamera::RenderTransform transform;
        std::weak_ptr<WorldClient> world;
        std::weak_ptr<Player> player;
        std::uint64_t playerEpoch;
        std::uint64_t renderEpoch;
    };
    // Main acknowledges presentation; only the application owner touches these.
    std::optional<PresentedCamera> preparedCamera_;
    std::optional<PresentedCamera> inputCamera_;
    float appliedRenderFpsLimit_ = -1.0f;
    bool appliedVSync_ = true;
    std::optional<SurfaceEffects> loadedSurfaceEffects_;
    std::uint64_t surfaceConfigRevision_ = 0;
    std::optional<std::uint64_t> renderPublication_;

    std::optional<std::chrono::steady_clock::time_point> scriptGpuTimingUntil_;
    std::optional<GpuTimings> lastGpuSample_;
    std::uint64_t gpuSampleRevision_ = 0;

    unsigned framesSkipped_ = 0;
    float minInterfaceScale_ = 2;
    float maxInterfaceScale_ = 3;
    Vec2F crossoverRes_;

    bool controllerInput_;
    Vec2F controllerLeftStick_;
    Vec2F controllerRightStick_;
    List<KeyDownEvent> heldKeyEvents_;
    List<KeyDownEvent> edgeKeyEvents_;

    std::optional<PendingMultiPlayerConnection> pendingMultiPlayerConnection_;
    std::optional<HostAddressWithPort> currentRemoteJoin_;
    std::int64_t timeSinceJoin_ = 0;
    std::shared_ptr<JsonObject const> observedDiscord_;
    std::optional<Json> observedActivityDetails_;
    std::variant<std::monostate, std::shared_ptr<String const>, StringList> activityDetails_;

    ByteArray immediateFont_;

    bool loggedUgcCheck_ = false;
};

}  // namespace Star

export module star.client_application;

export namespace Star {
using ::Star::ClientApplication;
}
