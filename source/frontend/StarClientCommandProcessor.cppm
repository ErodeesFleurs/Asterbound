module;
import std;
import star.json;
import star.string;
import star.byte_array;
import star.encode;
import star.bytes;
import star.format;
import star.thread;
import star.time;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.input_event;
import star.bi_map;
import star.text;
import star.audio;
import star.map;
import star.set;
import star.rpc_promise;
import star.game_types;
import star.casting;
import star.listener;
import star.ordered_map;

import star.lua_components;
import star.lua_root;

import star.drawable;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.mixer;

import star.cinematic;

import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.gui_context;
import star.widget;
import star.pane;
import star.game_timers;
import star.pane_manager;
import star.registered_pane_manager;

import star.main_interface_types;

namespace Star {
class UniverseClient;
class Cinematic;
}  // namespace Star

namespace Star {

class Quest;

class PendingClientCommands {
public:
    void push(RpcPromise<Json> promise) {
        pending_.push_back(std::move(promise));
    }
    [[nodiscard]] std::expected<void, StarException> poll(StringList& replies);
private:
    std::vector<RpcPromise<Json>> pending_;
    bool polling_ = false;
};

class ClientCommandProcessor;
template <typename Function>
concept client_builtin_command =
    requires(Function function, ClientCommandProcessor& self, String const& arguments) {
        { (self.*function)(arguments) } -> std::same_as<std::expected<String, StarException>>;
    } || requires(Function function, ClientCommandProcessor& self) {
        { (self.*function)() } -> std::same_as<std::expected<String, StarException>>;
    };

class ClientCommandProcessor {
public:
    ClientCommandProcessor(GuiContext& context, std::shared_ptr<UniverseClient> universeClient,
                           std::shared_ptr<Cinematic> cinematicOverlay,
                           MainInterfacePaneManager& paneManager,
                           StringMap<StringList> macroCommands);
    void detach_interface() {
        paneManager_.reset();
    }

    [[nodiscard]] std::expected<StringList, StarException>
    handle_command(String const& commandLine);
    [[nodiscard]] std::expected<void, StarException> poll_replies(StringList& replies) {
        return pending_.poll(replies);
    }

    bool debug_display_enabled() const;
    bool debug_hud_enabled() const;
    bool fixed_camera_enabled() const;
private:
    [[nodiscard]] std::expected<bool, StarException> admin_command_allowed_() const;
    [[nodiscard]] std::expected<String, StarException>
    preview_quest_dialog_(StringList const& arguments, String const& kind);
    using MacroPath = std::vector<std::string_view>;
    [[nodiscard]] std::expected<void, StarException>
    append_command_(String const& commandLine, StringList& output, MacroPath& path);
    [[nodiscard]] std::expected<void, StarException>
    execute_command_(String const& commandLine, StringList& output, MacroPath& path);

    [[nodiscard]] std::expected<String, StarException> reload_();
    [[nodiscard]] std::expected<String, StarException> hot_reload_();
    [[nodiscard]] std::expected<String, StarException> faults_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> whoami_();
    [[nodiscard]] std::expected<String, StarException> gravity_();
    [[nodiscard]] std::expected<String, StarException> debug_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> boxes_();
    [[nodiscard]] std::expected<String, StarException> fullbright_();
    [[nodiscard]] std::expected<String, StarException> async_lighting_();
    [[nodiscard]] std::expected<String, StarException> set_gravity_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> reset_gravity_();
    [[nodiscard]] std::expected<String, StarException> fixed_camera_();
    [[nodiscard]] std::expected<String, StarException> monochrome_lighting_();
    [[nodiscard]] std::expected<String, StarException>
    radio_message_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> clear_radio_messages_();
    [[nodiscard]] std::expected<String, StarException> clear_cinematics_();
    [[nodiscard]] std::expected<String, StarException> start_quest_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException>
    complete_quest_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> fail_quest_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException>
    preview_new_quest_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException>
    preview_quest_complete_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException>
    preview_quest_failed_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> clear_scanned_objects_();
    [[nodiscard]] std::expected<String, StarException> play_time_();
    [[nodiscard]] std::expected<String, StarException> death_count_();
    [[nodiscard]] std::expected<String, StarException> cinema_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> suicide_();
    [[nodiscard]] std::expected<String, StarException> naked_();
    [[nodiscard]] std::expected<String, StarException> reset_achievements_();
    [[nodiscard]] std::expected<String, StarException> statistic_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException>
    give_essential_item_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException>
    make_tech_available_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> enable_tech_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> upgrade_ship_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> swap_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException>
    respawn_in_world_(String const& argumentsString);
    [[nodiscard]] std::expected<String, StarException> render_(String const& imagePath);

    using BuiltinCommand =
        std::reference_wrapper<std::expected<String, StarException>(ClientCommandProcessor&,
                                                                    String const&)>;
    template <client_builtin_command auto command>
    [[nodiscard]] static std::expected<String, StarException>
    invoke_builtin_(ClientCommandProcessor& self, String const& arguments) {
        if constexpr (std::invocable<decltype(command), ClientCommandProcessor&, String const&>) {
            return (self.*command)(arguments);
        } else {
            return (self.*command)();
        }
    }
    [[nodiscard]] static std::expected<CaseInsensitiveStringMap<BuiltinCommand>, StarException>
    make_builtin_commands_();
    static const std::expected<CaseInsensitiveStringMap<BuiltinCommand>, StarException>
        BUILTIN_COMMANDS;
    GuiContext& context_;

    std::shared_ptr<UniverseClient> universeClient_;
    std::shared_ptr<Cinematic> cinematicOverlay_;
    std::optional<std::reference_wrapper<MainInterfacePaneManager>> paneManager_;
    StringMap<StringList> const macroCommands_;
    PendingClientCommands pending_;
    bool debugDisplayEnabled_ = false;
    bool debugHudEnabled_ = true;
    bool fixedCameraEnabled_ = false;
};

}  // namespace Star

export module star.client_command_processor;

export namespace Star {
using ::Star::Quest;
using ::Star::PendingClientCommands;
using ::Star::ClientCommandProcessor;
}  // namespace Star
