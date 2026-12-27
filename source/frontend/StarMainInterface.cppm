module;
import std;
import star.format;
import star.logging;
import star.json;
import star.id_map;
import star.game_types;
import star.entity_rendering_types;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.string;
import star.text;
import star.poly;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.strong_typedef;
import star.rpc_promise;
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
import star.inventory_types;
import star.item_descriptor;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;
import star.tile_damage;

import star.interaction_types;

import star.celestial_coordinate;
import star.quest_descriptor;

import star.interactive_entity;
import star.collision_block;

import star.tile_entity;

import star.container_entity;

import star.container_interactor;

import star.game_timers;

import star.inventory;

import star.animation;

import star.interface_cursor;

import star.pane_manager;
import star.registered_pane_manager;

import star.main_interface_types;
import star.uuid;
import star.warping;
import star.chat_types;

namespace Star {
enum class P2PJoinRequestReply;
class InventoryPane;
class ItemSlotWidget;
}  // namespace Star

namespace Star {

class UniverseClient;
class WorldPainter;
class Item;
class PortraitEntity;
class BaseScriptPane;
class LuaRoot;
class WorldClient;
class TeamClient;
class ClientCommandProcessor;
class OptionsMenu;
class WirePane;
class ContainerPane;
class CraftingPane;
class MerchantPane;
class Songbook;
class AiInterface;
class ConfirmationDialog;
class JoinRequestDialog;
class TeleportDialog;
class LabelWidget;
class Cinematic;
class NameplatePainter;
class QuestIndicatorPainter;
class ContainerInteractor;
class ScriptPane;
class ChatBubbleManager;
class CanvasWidget;

// A session starts after asset loading. Only new reports and circuit openings
// advance the notification cursor; ordinary repeats stay in /faults.
class FaultNotifications {
public:
    explicit FaultNotifications(Logger const& logger)
        : epoch_(logger.fault_epoch()), shown_(logger.last_fault_id()) {}

    std::uint64_t poll(Logger const& logger, float dt) {
        if (epoch_ != logger.fault_epoch()) {
            *this = FaultNotifications(logger);
            return 0;
        }
        if (delay_ > 0.0f) {
            delay_ -= dt;
            if (delay_ > 0.0f)
                return 0;
        }
        auto latest = logger.last_fault_id();
        if (latest == shown_)
            return 0;
        delay_ = 15.0f;
        return latest - std::exchange(shown_, latest);
    }
private:
    std::uint64_t epoch_;
    std::uint64_t shown_;
    float delay_ = 1.0f;
};

class MainInterface {
public:
    enum RunningState { Running, ReturnToTitle };

    [[nodiscard]] static std::expected<std::unique_ptr<MainInterface>, StarException>
    create(GuiContext& guiContext, std::shared_ptr<UniverseClient> client,
           std::shared_ptr<WorldPainter> painter, std::shared_ptr<Cinematic> cinematicOverlay);

    ~MainInterface();
    [[nodiscard]] std::expected<void, StarException> close();

    RunningState current_state() const;
    void return_to_title();

    MainInterfacePaneManager& pane_manager();
    GuiContext& context() const;
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    item_tooltip(std::shared_ptr<Item> const& item);
    [[nodiscard]] std::expected<void, StarException> play_cinematic(Json const& config);
    bool cinematic_active() const;
    [[nodiscard]] std::expected<Json, StarException> travel_state() const;
    [[nodiscard]] std::expected<bool, StarException> travel(String const& operation,
                                                            std::optional<Uuid> const& member);
    std::shared_ptr<PortraitEntity> portrait_entity(std::optional<EntityId> id) const;
    Json cursor_view() const;
    bool inventory_changed() const;
    // Escaped callbacks borrow this interface only until terminal close.
    std::stop_token callback_stop_token() const;

    [[nodiscard]] std::expected<bool, StarException> pause_requested() const;

    [[nodiscard]] std::expected<void, StarException>
    open_crafting_window(Json const& config, EntityId sourceEntityId = NULL_ENTITY_ID);
    [[nodiscard]] std::expected<void, StarException>
    open_merchant_window(Json const& config, EntityId sourceEntityId = NULL_ENTITY_ID);
    [[nodiscard]] std::expected<void, StarException> toggle_plain_crafting_window();

    bool windows_open() const;

    std::shared_ptr<MerchantPane> active_merchant_pane() const;

    // Return true if this event was consumed or should be handled elsewhere.
    [[nodiscard]] std::expected<bool, StarException> handle_input_event(InputEvent const& event);
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input();
    // Return true if mouse / keyboard events are currently locked here
    [[nodiscard]] std::expected<bool, StarException> input_focus() const;
    // If input is focused, should MainInterface also accept text input events?
    [[nodiscard]] std::expected<bool, StarException> text_input_active() const;
    [[nodiscard]] std::expected<void, StarException>
    handle_interact_action(InteractAction interactAction);

    [[nodiscard]] std::expected<void, StarException> pre_update(float dt);
    // Handles incoming client messages, aims main player, etc.
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    // Render things e.g. quest indicators that should be drawn in the world
    // behind interface e.g. chat bubbles
    [[nodiscard]] std::expected<void, StarException>
    render_in_world_elements(PresentationContext presentation);
    [[nodiscard]] std::expected<void, StarException> render();

    Vec2F cursor_world_position() const;

    bool is_debug_displayed();

    [[nodiscard]] std::expected<StringList, StarException>
    execute_client_command(String const& command);
    [[nodiscard]] std::expected<void, StarException>
    add_chat_messages(List<ChatReceivedMessage> const& messages, bool showPane = true);
    [[nodiscard]] std::expected<std::optional<Json>, StarException>
    call_pane(String const& id, String const& method, JsonArray const& arguments = {});
    [[nodiscard]] std::expected<std::optional<Json>, StarException>
    call_ui(String const& id, String const& method, JsonArray const& arguments = {});
    [[nodiscard]] std::expected<void, StarException>
    send_pane_event(String const& id, String const& event, Json payload);
    [[nodiscard]] std::expected<void, StarException> create_pane(String const& id, Json config,
                                                                 String const& layer);
    [[nodiscard]] std::expected<void, StarException> destroy_pane(String const& id);
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_client_callbacks();
    Json ui_session() const;
    [[nodiscard]] static std::expected<bool, StarException> pane_id_available(String const& id);
    [[nodiscard]] std::expected<JsonArray, StarException> pane_input_targets() const;
    [[nodiscard]] std::expected<bool, StarException> pane_layer_occupied(String const& layer) const;
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    find_registered_pane(String const& id);
    [[nodiscard]] std::expected<void, StarException> display_registered_pane(String const& id);
    [[nodiscard]] std::expected<void, StarException> toggle_pane(String const& id);

    [[nodiscard]] std::expected<void, StarException>
    queue_message(String const& message, std::optional<float> cooldown, float spring);
    [[nodiscard]] std::expected<void, StarException> queue_message(String const& message);

    [[nodiscard]] std::expected<void, StarException>
    queue_item_pickup_text(std::shared_ptr<Item> const& item);
    [[nodiscard]] std::expected<void, StarException>
    queue_join_request(std::pair<String, RpcPromiseKeeper<P2PJoinRequestReply>> request);

    bool fixed_camera() const;
    bool hud_visible() const;
    void set_hud_visible(bool visible = true);

    [[nodiscard]] std::expected<void, StarException> warp_to_orbited_world(bool deploy = false);
    [[nodiscard]] std::expected<void, StarException> warp_to_own_ship();
    [[nodiscard]] std::expected<void, StarException> warp_to(WarpAction const& warpAction);

    [[nodiscard]] std::expected<std::shared_ptr<CanvasWidget>, StarException>
    fetch_canvas(String const& canvasName, bool ignoreInterfaceScale = false);

    std::shared_ptr<ClientCommandProcessor> command_processor() const;

    [[nodiscard]] std::expected<void, StarException> prepare_player_reload();
    [[nodiscard]] std::expected<void, StarException> finish_player_reload(bool resetInterfaces,
                                                                          bool playerReplaced);
private:
    MainInterface(GuiContext& guiContext, std::shared_ptr<UniverseClient> client,
                  std::shared_ptr<WorldPainter> painter,
                  std::shared_ptr<Cinematic> cinematicOverlay);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<void, StarException> init_main_bar_panes_();
    [[nodiscard]] std::expected<void, StarException> bind_player_panes_();
    [[nodiscard]] std::expected<void, StarException> init_ui_controller_();
    [[nodiscard]] std::expected<void, StarException> synchronize_ui_session_();
    [[nodiscard]] std::expected<void, StarException> init_character_swap_();
    [[nodiscard]] std::expected<void, StarException> init_world_overlays_();
    [[nodiscard]] std::expected<void, StarException> handle_inventory_dismissed_();
    [[nodiscard]] std::expected<void, StarException> init_http_trust_dialog_();

    struct ScriptPaneInfo {
        std::optional<MainInterfacePanes> registeredId;
        Json config;
        EntityId sourceEntityId;
        bool visible;
        Vec2I position;
    };
    [[nodiscard]] std::expected<void, StarException> take_script_panes_();
    [[nodiscard]] std::expected<void, StarException> revive_script_panes_();

    float interface_scale_() const;
    [[nodiscard]] std::expected<unsigned, StarException> window_height_() const;
    [[nodiscard]] std::expected<void, StarException> render_windows_();
    [[nodiscard]] std::expected<void, StarException> render_debug_();

    [[nodiscard]] std::expected<void, StarException> update_cursor_();
    [[nodiscard]] std::expected<void, StarException> render_cursor_();

    [[nodiscard]] std::expected<void, StarException>
    display_script_pane_(std::shared_ptr<ScriptPane>& scriptPane, EntityId sourceEntity);

    std::reference_wrapper<GuiContext> guiContext_;
    std::unique_ptr<MainInterfaceConfig const> config_;
    std::shared_ptr<InterfaceCursor> cursor_;

    RunningState state_{Running};

    std::shared_ptr<UniverseClient> client_;
    std::shared_ptr<WorldPainter> worldPainter_;
    std::shared_ptr<Cinematic> cinematicOverlay_;

    MainInterfacePaneManager paneManager_;
    FaultNotifications faultNotifications_;
    std::stop_source callbackStopSource_;
    std::vector<std::weak_ptr<TeleportDialog>> teleportDialogs_;

    std::shared_ptr<InventoryPane> inventoryWindow_;
    std::shared_ptr<CraftingPane> plainCraftingWindow_;
    std::shared_ptr<CraftingPane> craftingWindow_;
    std::shared_ptr<MerchantPane> merchantWindow_;
    std::shared_ptr<OptionsMenu> optionsMenu_;
    std::shared_ptr<ContainerPane> containerPane_;
    std::shared_ptr<ConfirmationDialog> confirmationDialog_;
    std::shared_ptr<JoinRequestDialog> joinRequestDialog_;
    std::shared_ptr<TeleportDialog> teleportDialog_;
    std::shared_ptr<ScriptPane> mmUpgrade_;
    std::shared_ptr<ScriptPane> collections_;
    Map<EntityId, std::shared_ptr<Pane>> interactionScriptPanes_;
    List<ScriptPaneInfo> reloadScriptPanes_;
    std::optional<Vec2I> reloadInventoryPosition_;
    bool preparingPlayerReload_ = false;

    StringMap<std::shared_ptr<CanvasWidget>> canvases_;

    Map<String, std::pair<std::shared_ptr<BaseScriptPane>, PaneLayer>> paneInstances_;
    // Borrow stable Map keys only while the corresponding registration exists.
    HashMap<std::shared_ptr<Pane>, std::reference_wrapper<String const>> paneIds_;
    std::unique_ptr<LuaUpdateScript> uiController_;
    Map<String, LuaCallbacks> uiCapabilities_;
    std::shared_ptr<Player> uiPlayer_;
    std::optional<Uuid> uiPlayerUuid_;
    std::shared_ptr<Songbook> uiSongbook_;
    std::shared_ptr<WorldClient> uiWorld_;
    std::shared_ptr<TeamClient> uiTeam_;
    std::shared_ptr<LuaRoot> uiRoot_;
    WorldId uiWorldId_;
    std::uint64_t uiRootGeneration_ = 0;
    std::uint64_t uiWorldGeneration_ = 0;
    std::uint64_t uiPlayerGeneration_ = 0;
    bool uiInWorld_ = false;
    std::shared_ptr<ClientCommandProcessor> clientCommandProcessor_;
    std::shared_ptr<WirePane> wireInterface_;

    Vec2F cursorScreenPos_{};
    Vec2I cursorScreenIPos_{};
    std::shared_ptr<ItemSlotWidget> cursorItem_;

    GameTimer debugSpatialClearTimer_;
    GameTimer debugMapClearTimer_;
    bool debugSpatialClearDue_ = false;
    bool debugMapClearDue_ = false;
    RectF debugTextRect_{RectF::null()};

    std::unique_ptr<NameplatePainter> nameplatePainter_;
    std::unique_ptr<QuestIndicatorPainter> questIndicatorPainter_;
    std::unique_ptr<ChatBubbleManager> chatBubbleManager_;

    bool disableHud_ = false;

    String lastCommand_;
    bool commandInput_ = false;

    List<std::pair<String, RpcPromiseKeeper<P2PJoinRequestReply>>> queuedJoinRequests_;

    std::shared_ptr<ContainerInteractor> containerInteractor_;
};

}  // namespace Star

export module star.main_interface;

export namespace Star {
using ::Star::UniverseClient;
using ::Star::WorldPainter;
using ::Star::Item;
using ::Star::BaseScriptPane;
using ::Star::ClientCommandProcessor;
using ::Star::OptionsMenu;
using ::Star::WirePane;
using ::Star::ContainerPane;
using ::Star::CraftingPane;
using ::Star::MerchantPane;
using ::Star::Songbook;
using ::Star::AiInterface;
using ::Star::ConfirmationDialog;
using ::Star::JoinRequestDialog;
using ::Star::TeleportDialog;
using ::Star::LabelWidget;
using ::Star::Cinematic;
using ::Star::NameplatePainter;
using ::Star::QuestIndicatorPainter;
using ::Star::ContainerInteractor;
using ::Star::ScriptPane;
using ::Star::ChatBubbleManager;
using ::Star::CanvasWidget;
using ::Star::FaultNotifications;
using ::Star::MainInterface;
}  // namespace Star
