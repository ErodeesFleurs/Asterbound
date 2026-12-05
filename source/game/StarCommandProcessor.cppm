module;

import std;
import star.thread;
import star.lua;
import star.json;
import star.game_types;
import star.message_types;
import star.string;
import star.byte_array;
import star.encode;
import star.bytes;
import star.format;
import star.lua_components;
import star.lua_root;

namespace Star {

class UniverseServer;
class Root;

class CommandProcessor {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    CommandProcessor(ConstructionKey, Root& root, UniverseServer& universe);
    [[nodiscard]] static std::expected<std::shared_ptr<CommandProcessor>, StarException>
    create(Root& root, UniverseServer& universe);
    [[nodiscard]] std::expected<void, StarException> close();

    [[nodiscard]] std::expected<ServerCommandResult, StarException>
    admin_command(String const& command, String const& argumentString);
    [[nodiscard]] std::expected<ServerCommandResult, StarException>
    user_command(ConnectionId clientId, String const& command, String const& argumentString);
private:
    [[nodiscard]] static std::expected<std::optional<ConnectionId>, StarException>
    player_cid_from_command_(String const& player, UniverseServer& universe);

    [[nodiscard]] std::expected<String, StarException> help_(ConnectionId connectionId,
                                                             String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> admin_(ConnectionId connectionId,
                                                              String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> server_debug_(ConnectionId connectionId,
                                                                     String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> pvp_(ConnectionId connectionId,
                                                            String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> whoami_(ConnectionId connectionId,
                                                               String const& argumentString);

    [[nodiscard]] std::expected<String, StarException> warp_(ConnectionId connectionId,
                                                             String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> warp_random_(ConnectionId connectionId,
                                                                    String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> timewarp_(ConnectionId connectionId,
                                                                 String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> timescale_(ConnectionId connectionId,
                                                                  String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> tickrate_(ConnectionId connectionId,
                                                                 String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    set_tile_protection_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    set_dungeon_id_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    set_player_start_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> spawn_item_(ConnectionId connectionId,
                                                                   String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    spawn_treasure_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> spawn_monster_(ConnectionId connectionId,
                                                                      String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> spawn_npc_(ConnectionId connectionId,
                                                                  String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> spawn_vehicle_(ConnectionId connectionId,
                                                                      String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    spawn_stagehand_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    clear_stagehand_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> spawn_liquid_(ConnectionId connectionId,
                                                                     String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> kick_(ConnectionId connectionId,
                                                             String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> ban_(ConnectionId connectionId,
                                                            String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> unban_ip_(ConnectionId connectionId,
                                                                 String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> unban_uuid_(ConnectionId connectionId,
                                                                   String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> list_(ConnectionId connectionId,
                                                             String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    client_coordinate_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> server_reload_(ConnectionId connectionId,
                                                                      String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> eval_(ConnectionId connectionId,
                                                             String const& lua);
    [[nodiscard]] std::expected<String, StarException> entity_eval_(ConnectionId connectionId,
                                                                    String const& lua);
    template <bool enabled>
    [[nodiscard]] std::expected<String, StarException> set_spawning_(ConnectionId connectionId,
                                                                     String const&);
    [[nodiscard]] std::expected<String, StarException> place_dungeon_(ConnectionId connectionId,
                                                                      String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    set_universe_flag_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    reset_universe_flags_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    add_biome_region_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    expand_biome_region_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    update_planet_type_(ConnectionId connectionId, String const& argumentString);
    [[nodiscard]] std::expected<String, StarException> set_weather_(ConnectionId connectionId,
                                                                    String const& argumentString);
    [[nodiscard]] std::expected<String, StarException>
    set_environment_biome_(ConnectionId connectionId, String const& argumentString);

    using CommandHandler =
        std::expected<String, StarException> (CommandProcessor::*)(ConnectionId, String const&);
    struct Command {
        CommandHandler handler;
        std::string_view adminAction;
        bool localOnly = false;
    };
    using CommandMap = CaseInsensitiveStringMap<Command>;
    static const std::expected<CommandMap, StarException> S_COMMAND_MAP;
    [[nodiscard]] static std::expected<CommandMap, StarException> make_command_map_();

    mutable std::mutex mutex_;

    [[nodiscard]] std::expected<ServerCommandResult, StarException>
    handle_command_(ConnectionId connectionId, String const& command, String const& argumentString);
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    admin_check_(ConnectionId connectionId, std::string_view commandDescription) const;
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    local_check_(ConnectionId connectionId, std::string_view commandDescription) const;
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_command_callbacks_();

    Root& root_;
    UniverseServer& universe_;

    // CommandProcessor can be accessed from multiple threads.
    // To avoid issues of thread unsafe accesses where an rcon command might be handled while a universe server script context is running, CommandProcessor instances have their own lua root instead.
    std::shared_ptr<LuaRoot> luaRoot_;
    LuaBaseComponent scriptComponent_;
};

}  // namespace Star

export module star.command_processor;

export namespace Star {
using ::Star::UniverseServer;
using ::Star::CommandProcessor;
}  // namespace Star
