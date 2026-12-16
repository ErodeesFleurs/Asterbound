import star.json_extra;
import star.json;
import star.xx_hash;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.message_types;
import star.strong_typedef;
import star.list;
import star.rpc_promise;
import star.vector;
import star.rect;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.string;
import star.byte_array;
import star.encode;
import star.bytes;
import star.format;
import star.optional;
import star.lexical_cast;
import star.weighted_pool;
import star.parametric_function;
import star.logging;
import star.set;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.lua;
import star.periodic_function;
import star.audio;
import star.map;
import star.image;
import star.math_common;
import star.worker_pool;

import std;
import star.output_proxy;
import star.sector_array_2d;
import star.net_compatibility;
import star.perlin;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.io_device;

using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.ref_ptr;
import star.listener;

import star.lua_root;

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
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.shell_parser;
import star.lua_components;

import star.command_processor;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.entity_rendering_types;
import star.lounging_entities;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.npc_database;
import star.effect_emitter;
import star.npc;
import star.tile_sector_array;
import star.liquid_types;
import star.weather_types;
import star.sky_types;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.warping;
import star.wiring;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.cellular_liquid;
import star.world_structure;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawn_type_database;
import star.spawner;
import star.world_server;
import star.universe;
import star.host_address;
import star.world_server_thread;
import star.world_template;
import star.system_world_server;
import star.system_world_server_thread;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.net_packet_socket;
import star.universe_connection;
import star.universe_server;
import star.universe_settings;
import star.asset_source;
import star.assets;
import star.root;
import star.configuration;
import star.item_drop;
import star.inventory_types;
import star.ai_types;
import star.entity_rendering;
import star.radio_message_database;
import star.player;
import star.aggressive_entity;
import star.monster_database;
import star.monster;
import star.stagehand;
import star.chat_processor;
import star.vehicle;
import star.treasure;

import star.vehicle_database;
import star.liquids_database;
import star.universe_server_lua_bindings;
import star.celestial_lua_bindings;
import star.stagehand_database;
import star.item_database;
import star.celestial_database;

import star.algorithm;
namespace Star {

namespace {

template <typename T>
concept command_number = (std::integral<T> || std::floating_point<T>) && !std::same_as<T, bool>;

template <command_number T>
std::expected<std::optional<T>, StarException> number_argument(StringList const& arguments,
                                                               std::size_t index) {
    if (index >= arguments.size())
        return std::optional<T>{};
    return lexical_cast<T>(arguments[index]).transform([](T value) {
        return std::optional<T>(value);
    });
}

std::expected<Json, StarException> object_argument(StringList const& arguments, std::size_t index) {
    if (index >= arguments.size())
        return JsonObject();
    auto parsed = Json::parse(arguments[index]);
    if (!parsed)
        return parsed;
    auto object = parsed->object_ptr();
    if (!object)
        return std::unexpected(std::move(object.error()));
    return parsed;
}

template <typename T, auto setPosition>
concept aim_placeable = std::derived_from<T, Entity> && requires(T& entity, Vec2F const& position) {
    { std::invoke(setPosition, entity, position) } -> std::same_as<void>;
};

template <auto setPosition, typename T>
requires aim_placeable<T, setPosition>
std::expected<String, StarException>
place_at_aim(UniverseServer& universe, ConnectionId connectionId, std::shared_ptr<T> entity) {
    auto done =
        universe.execute_for_client(connectionId,
                                    [&entity](WorldServer& world,
                                              std::shared_ptr<Player> const& player)
                                        -> std::expected<void, StarException> {
                                        auto position = player->aim_position();
                                        if (!position)
                                            return std::unexpected(std::move(position.error()));
                                        std::invoke(setPosition, *entity, *position);
                                        return world.add_entity(std::move(entity));
                                    });
    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? String() : String("Invalid client state");
}

}  // namespace
CommandProcessor::CommandProcessor(ConstructionKey, Root& root, UniverseServer& universe)
    : root_(root),
      universe_(universe),
      scriptComponent_(root) {}

std::expected<std::shared_ptr<CommandProcessor>, StarException>
CommandProcessor::create(Root& root, UniverseServer& universe) {
    auto processor = std::make_shared<CommandProcessor>(ConstructionKey{}, root, universe);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/universe_server.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto luaRoot = LuaRoot::create(root);
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    processor->luaRoot_ = std::move(*luaRoot);
    auto pause = config->get_float("luaGcPause");
    if (!pause)
        return std::unexpected(std::move(pause.error()));
    auto step = config->get_float("luaGcStepMultiplier");
    if (!step)
        return std::unexpected(std::move(step.error()));
    processor->luaRoot_->tune_auto_garbage_collection(*pause, *step);
    auto universeCallbacks = lua_bindings::make_universe_server_callbacks(root, universe);
    if (!universeCallbacks)
        return std::unexpected(std::move(universeCallbacks.error()));
    auto celestialCallbacks = lua_bindings::make_celestial_callbacks(root, universe);
    if (!celestialCallbacks)
        return std::unexpected(std::move(celestialCallbacks.error()));
    auto universeAdded = processor->scriptComponent_.add_callbacks("universe", *universeCallbacks);
    if (!universeAdded)
        return std::unexpected(std::move(universeAdded.error()));
    auto celestialAdded =
        processor->scriptComponent_.add_callbacks("celestial", *celestialCallbacks);
    if (!celestialAdded)
        return std::unexpected(std::move(celestialAdded.error()));
    auto universeThreadAdded =
        processor->scriptComponent_.add_thread_callbacks("universe", *universeCallbacks);
    if (!universeThreadAdded)
        return std::unexpected(std::move(universeThreadAdded.error()));
    auto celestialThreadAdded =
        processor->scriptComponent_.add_thread_callbacks("celestial", *celestialCallbacks);
    if (!celestialThreadAdded)
        return std::unexpected(std::move(celestialThreadAdded.error()));
    auto commandCallbacks = processor->make_command_callbacks_();
    if (!commandCallbacks)
        return std::unexpected(std::move(commandCallbacks.error()));
    auto commandsAdded =
        processor->scriptComponent_.add_callbacks("CommandProcessor", std::move(*commandCallbacks));
    if (!commandsAdded)
        return std::unexpected(std::move(commandsAdded.error()));
    auto scriptJson = config->get("commandProcessorScripts");
    if (!scriptJson)
        return std::unexpected(std::move(scriptJson.error()));
    auto scripts = json_to_string_list(*scriptJson);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    auto scriptsSet = processor->scriptComponent_.set_scripts(std::move(*scripts));
    if (!scriptsSet)
        return std::unexpected(std::move(scriptsSet.error()));
    auto rootSet = processor->scriptComponent_.set_lua_root(processor->luaRoot_);
    if (!rootSet)
        return std::unexpected(std::move(rootSet.error()));
    auto initialized = recover_lua_script_error(processor->scriptComponent_.init());
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return processor;
}

std::expected<void, StarException> CommandProcessor::close() {
    std::lock_guard locker(mutex_);
    return recover_lua_script_error(scriptComponent_.uninit());
}

std::expected<ServerCommandResult, StarException>
CommandProcessor::admin_command(String const& command, String const& argumentString) {
    std::lock_guard locker(mutex_);
    return handle_command_(SERVER_CONNECTION_ID, command, argumentString);
}

std::expected<ServerCommandResult, StarException>
CommandProcessor::user_command(ConnectionId connectionId, String const& command,
                               String const& argumentString) {
    std::lock_guard locker(mutex_);
    if (connectionId == SERVER_CONNECTION_ID)
        return std::unexpected(
            StarException("CommandProcessor::userCommand called with server_connection_id"));
    return handle_command_(connectionId, command, argumentString);
}

std::expected<String, StarException> CommandProcessor::help_(ConnectionId connectionId,
                                                             String const& argumentString) {
    auto arguments = split_shell_words(argumentString);
    if (!arguments)
        return std::unexpected(std::move(arguments.error()));
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/help.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    struct Section {
        String commands;
        String heading;
        bool adminOnly;
    };
    static const Section sections[] = {
        {"basicCommands", "basicHelpText", false},
        {"openSbCommands", "openSbHelpText", false},
        {"adminCommands", "adminHelpText", true},
        {"debugCommands", "debugHelpText", true},
        {"openSbDebugCommands", "openSbDebugHelpText", true},
    };
    std::array<Json, std::size(sections)> groups;
    bool const hasTopic = !arguments->empty();
    auto loadGroup = [&](std::size_t i) -> std::expected<void, StarException> {
        auto value = config->get(sections[i].commands);
        if (!value)
            return std::unexpected(std::move(value.error()));
        groups[i] = std::move(*value);
        return {};
    };
    if (hasTopic) {
        for (std::size_t i = 0; i < groups.size(); ++i) {
            if (auto loaded = loadGroup(i); !loaded)
                return std::unexpected(std::move(loaded.error()));
            auto text = groups[i].opt_string((*arguments)[0]);
            if (!text)
                return std::unexpected(std::move(text.error()));
            if (*text)
                return std::move(**text);
        }
    }
    auto denied = admin_check_(connectionId, {});
    if (!denied)
        return std::unexpected(std::move(denied.error()));
    String result;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        auto const& section = sections[i];
        if (section.adminOnly && *denied)
            break;
        if (!hasTopic) {
            if (auto loaded = loadGroup(i); !loaded)
                return std::unexpected(std::move(loaded.error()));
        }
        auto object = groups[i].object_ptr();
        if (!object)
            return std::unexpected(std::move(object.error()));
        std::vector<std::string_view> names;
        names.reserve((*object)->size());
        std::size_t bytes = 1;
        for (auto const& name : (*object)->key_view()) {
            names.emplace_back(name.utf8());
            bytes += name.utf8().size();
        }
        std::ranges::sort(names);
        String description;
        description.reserve(bytes + (names.empty() ? 0 : 3 * (names.size() - 1)));
        description += "/";
        for (std::size_t j = 0; j < names.size(); ++j) {
            if (j)
                description += ", /";
            description += names[j];
        }
        auto heading = config->get_string(section.heading);
        if (!heading)
            return std::unexpected(std::move(heading.error()));
        std::array<std::pair<std::string_view, std::string_view>, 1> bindings{
            {{"commands", description.utf8()}}};
        auto formatted = Star::format_tags(heading->utf8(), bindings);
        if (!formatted)
            return std::unexpected(std::move(formatted.error()));
        result += *formatted;
        result += "\n";
    }
    auto help = groups.front().get_string("help");
    if (!help)
        return std::unexpected(std::move(help.error()));
    result += *help;
    return result;
}

std::expected<String, StarException> CommandProcessor::admin_(ConnectionId connectionId,
                                                              String const& argumentString) {
    auto config = root_.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto arguments = split_shell_words(argumentString);
    if (!arguments)
        return std::unexpected(std::move(arguments.error()));
    ConnectionId targetClientId = connectionId;
    if (!arguments->empty()) {
        auto permission = admin_check_(connectionId, "make user admin");
        if (!permission)
            return std::unexpected(std::move(permission.error()));
        if (*permission)
            return **permission;
        auto target = player_cid_from_command_((*arguments)[0], universe_);
        if (!target)
            return std::unexpected(std::move(target.error()));
        if (!*target)
            return Star::format("No user with specifier {} found.", (*arguments)[0]);
        targetClientId = **target;
    } else {
        auto canBecome = universe_.can_become_admin(connectionId);
        if (!canBecome)
            return std::unexpected(std::move(canBecome.error()));
        if (!*canBecome) {
            auto admin = universe_.is_admin(connectionId);
            if (!admin)
                return std::unexpected(std::move(admin.error()));
            if (!*admin)
                return "Insufficient privileges to make self admin.";
        }
    }
    if (targetClientId == SERVER_CONNECTION_ID)
        return "Invalid client state";
    auto allowJson = (*config)->get("allowAdminCommands");
    if (!allowJson)
        return std::unexpected(std::move(allowJson.error()));
    auto allow = allowJson->to_bool();
    if (!allow)
        return std::unexpected(std::move(allow.error()));
    if (!*allow)
        return "Admin commands disabled on this server.";
    auto wasAdmin = universe_.is_admin(targetClientId);
    if (!wasAdmin)
        return std::unexpected(std::move(wasAdmin.error()));
    auto set = universe_.set_admin(targetClientId, !*wasAdmin);
    if (!set)
        return std::unexpected(std::move(set.error()));
    auto nick = universe_.client_nick(targetClientId);
    if (!nick)
        return std::unexpected(std::move(nick.error()));
    if (!*wasAdmin)
        return Star::format("Admin privileges now given to {}", *nick);
    return Star::format("Admin privileges taken away from {}", *nick);
}

std::expected<String, StarException> CommandProcessor::server_debug_(ConnectionId connectionId,
                                                                     String const&) {
    auto local = universe_.is_local(connectionId);
    if (!local)
        return std::unexpected(std::move(local.error()));
    if (*local)
        return "Server is local, server debug already active";
    auto version = universe_.client_connection_version(connectionId);
    if (!version)
        return std::unexpected(std::move(version.error()));
    if (*version < 17)
        return "Client is not new enough to debug server";
    auto enabled = universe_.server_debug(connectionId);
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));
    auto set = universe_.set_server_debug(connectionId, !*enabled);
    if (!set)
        return std::unexpected(std::move(set.error()));
    return Star::format("Server debug {}",
                        !*enabled ? std::string_view("enabled") : std::string_view("disabled"));
}

std::expected<String, StarException> CommandProcessor::pvp_(ConnectionId connectionId,
                                                            String const&) {
    auto wasPvp = universe_.is_pvp(connectionId);
    if (!wasPvp)
        return std::unexpected(std::move(wasPvp.error()));
    auto set = universe_.set_pvp(connectionId, !*wasPvp);
    if (!set)
        return std::unexpected(std::move(set.error()));
    auto nowPvp = universe_.is_pvp(connectionId);
    if (!nowPvp)
        return std::unexpected(std::move(nowPvp.error()));
    if (*nowPvp != *wasPvp) {
        auto nick = universe_.client_nick(connectionId);
        if (!nick)
            return std::unexpected(std::move(nick.error()));
        auto sent = universe_.admin_broadcast(
            *nowPvp ? Star::format("Player {} is now PVP", *nick)
                    : Star::format("Player {} is a big wimp and is no longer PVP", *nick));
        if (!sent)
            return std::unexpected(std::move(sent.error()));
    }
    auto pvp = universe_.is_pvp(connectionId);
    if (!pvp)
        return std::unexpected(std::move(pvp.error()));
    return *pvp ? String("PVP active") : String("PVP inactive");
}

std::expected<String, StarException> CommandProcessor::whoami_(ConnectionId connectionId,
                                                               String const&) {
    auto nick = universe_.client_nick(connectionId);
    if (!nick)
        return std::unexpected(std::move(nick.error()));
    auto admin = universe_.is_admin(connectionId);
    if (!admin)
        return std::unexpected(std::move(admin.error()));
    return Star::format("Server: You are {}. You are {}an Admin", *nick,
                        *admin ? std::string_view() : std::string_view("not "));
}

std::expected<String, StarException> CommandProcessor::warp_(ConnectionId connectionId,
                                                             String const& argumentString) {
    auto result = [&]() -> std::expected<String, StarException> {
        auto action = parse_warp_action(argumentString);
        if (!action)
            return std::unexpected(std::move(action.error()));
        auto warped = universe_.client_warp_player(connectionId, *action);
        if (!warped)
            return std::unexpected(std::move(warped.error()));
        return "Lets do the space warp again";
    }();
    if (result)
        return std::move(*result);
    auto const& exception = result.error();
    auto logged = root_.logger().warn_exception("Could not parse warp target",
                                                ExceptionDiagnostic(exception));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return Star::format("Could not parse the argument {} as a warp target", argumentString);
}

std::expected<String, StarException> CommandProcessor::warp_random_(ConnectionId connectionId,
                                                                    String const& typeName) {
    Vec2I size = {2, 2};
    auto celestialDatabase = universe_.celestial_database();
    std::optional<CelestialCoordinate> target;
    auto validPlanet =
        [&](CelestialCoordinate const& planet) -> std::expected<bool, StarException> {
        auto parameters = celestialDatabase->parameters(planet);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        if (*parameters) {
            if (auto visitable = (*parameters)->visitable_parameters())
                return visitable->typeName == typeName;
        }
        return false;
    };
    while (!target) {
        RectI region =
            RectI::with_size(Vec2I(root_.random().next_i32(), root_.random().next_i32()), size);
        while (true) {
            auto loaded = celestialDatabase->scan_region_fully_loaded(region);
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            if (*loaded)
                break;
            auto scanned = celestialDatabase->scan_systems(region);
            if (!scanned)
                return std::unexpected(std::move(scanned.error()));
        }
        auto systems = celestialDatabase->scan_systems(region);
        if (!systems)
            return std::unexpected(std::move(systems.error()));
        for (auto const& system : *systems) {
            auto planets = celestialDatabase->children(system);
            if (!planets)
                return std::unexpected(std::move(planets.error()));
            for (auto const& planet : *planets) {
                auto valid = validPlanet(planet);
                if (!valid)
                    return std::unexpected(std::move(valid.error()));
                if (*valid)
                    target = planet;
                if (!target) {
                    auto moons = celestialDatabase->children(planet);
                    if (!moons)
                        return std::unexpected(std::move(moons.error()));
                    for (auto const& moon : *moons) {
                        auto validMoon = validPlanet(moon);
                        if (!validMoon)
                            return std::unexpected(std::move(validMoon.error()));
                        if (*validMoon) {
                            target = moon;
                            break;
                        }
                    }
                }
            }
        }
        if (size.magnitude() > 1024)
            return "could not find a matching world";
        size *= 2;
    }
    auto warped =
        universe_.client_warp_player(connectionId, WarpToWorld(CelestialWorldId(*target)));
    if (!warped)
        return std::unexpected(std::move(warped.error()));
    return Star::format("warping to {}", *target);
}

std::expected<String, StarException> CommandProcessor::timewarp_(ConnectionId,
                                                                 String const& argumentsString) {
    auto parsedArguments = split_shell_words(argumentsString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    if (arguments.empty())
        return "Not enough arguments to /timewarp";

    auto time = maybe_lexical_cast<double>(arguments[0]);
    if (!time)
        return Star::format("Could not parse the argument {} as a time adjustment", arguments[0]);
    if (*time == 0.0)
        return "You suck at time travel.";
    if (*time < 0.0 && (arguments.size() < 2 || arguments[1] != "please"))
        return "Great Scott! We can't go back in time!";
    universe_.universe_clock()->adjust_time(*time);
    return *time > 0.0 ? String("It's just a jump to the left...")
                       : String("And then a step to the right...");
}

std::expected<String, StarException> CommandProcessor::timescale_(ConnectionId,
                                                                  String const& argumentsString) {
    auto parsedArguments = split_shell_words(argumentsString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return Star::format("Current timescale is {:6.6f}x", root_.timing().time_scale());

    auto parsedScale = lexical_cast<float>(arguments[0]);
    if (!parsedScale)
        return std::unexpected(std::move(parsedScale.error()));
    float timescale = std::clamp(*parsedScale, 0.001f, 32.0f);
    auto set = universe_.set_timescale(timescale);
    if (!set)
        return std::unexpected(std::move(set.error()));
    return Star::format("Set timescale to {:6.6f}x", timescale);
}

std::expected<String, StarException> CommandProcessor::tickrate_(ConnectionId,
                                                                 String const& argumentsString) {
    auto parsedArguments = split_shell_words(argumentsString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return Star::format("Current tick rate is {:4.2f}Hz",
                            1.0f / root_.timing().server_time_step());

    auto parsedRate = lexical_cast<float>(arguments[0]);
    if (!parsedRate)
        return std::unexpected(std::move(parsedRate.error()));
    float tickRate = std::clamp(*parsedRate, 5.f, 500.f);
    universe_.set_tick_rate(tickRate);
    return Star::format("Set tick rate to {:4.2f}Hz", tickRate);
}

std::expected<String, StarException>
CommandProcessor::set_tile_protection_(ConnectionId connectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.size() < 2)
        return "Not enough arguments to /settileprotection. Use /settileprotection <dungeonId> "
               "<protected>";

    auto result = [&]() -> std::expected<String, StarException> {
        auto last = arguments.take_back();
        if (!last)
            return std::unexpected(std::move(last.error()));
        auto protectedJson = Json::parse(*last);
        if (!protectedJson)
            return std::unexpected(std::move(protectedJson.error()));
        auto protectedValue = protectedJson->to_bool();
        if (!protectedValue)
            return std::unexpected(std::move(protectedValue.error()));
        bool isProtected = *protectedValue;
        List<DungeonId> dungeonIds;
        for (auto& banana : arguments) {
            auto sliced = banana.split("..");
            if (!sliced)
                return std::unexpected(std::move(sliced.error()));
            auto slices = std::move(*sliced);
            auto it = slices.begin();
            DungeonId previous = 0;
            while (it != slices.end()) {
                auto currentResult = lexical_cast<DungeonId>(*it);
                if (!currentResult)
                    return std::unexpected(std::move(currentResult.error()));
                DungeonId current = *currentResult;
                dungeonIds.push_back(current);
                if (it++ != slices.begin() && previous != current) {
                    if (current < previous)
                        std::swap(previous, current);
                    for (DungeonId id = previous + 1; id != current; ++id)
                        dungeonIds.push_back(id);
                }
                previous = current;
            }
        }
        std::size_t changed = 0;
        auto executed =
            universe_.execute_for_client(connectionId,
                                         [&](WorldServer& world, std::shared_ptr<Player> const&)
                                             -> std::expected<void, StarException> {
                                             auto count =
                                                 world.set_tile_protection(dungeonIds, isProtected);
                                             if (!count)
                                                 return std::unexpected(std::move(count.error()));
                                             changed = *count;
                                             return {};
                                         });
        if (!executed)
            return std::unexpected(std::move(executed.error()));
        if (!*executed) {
            return "Invalid client state";
        }
        String output = Star::format("{} {} dungeon IDs",
                                     isProtected ? std::string_view("Protected")
                                                 : std::string_view("Unprotected"),
                                     changed);
        return changed < dungeonIds.size()
                   ? Star::format("{} ({} unchanged)", output, dungeonIds.size() - changed)
                   : output;
    }();
    if (result)
        return std::move(*result);
    if (result.error().is<BadLexicalCast>())
        return "Could not parse /settileprotection parameters. Use /settileprotection "
               "<dungeonId...> <protected>";
    return std::unexpected(std::move(result.error()));
}

std::expected<String, StarException>
CommandProcessor::set_dungeon_id_(ConnectionId connectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    if (arguments.empty())
        return "Not enough arguments to /setdungeonid. Use /setdungeonid <dungeonId>";

    auto result = [&]() -> std::expected<String, StarException> {
        auto dungeonIdResult = lexical_cast<DungeonId>(arguments[0]);
        if (!dungeonIdResult)
            return std::unexpected(std::move(dungeonIdResult.error()));
        DungeonId dungeonId = *dungeonIdResult;

        auto done =
            universe_
                .execute_for_client(connectionId,
                                    [dungeonId](WorldServer& world,
                                                std::shared_ptr<Player> const& player)
                                        -> std::expected<void, StarException> {
                                        auto aimPosition = player->aim_position();
                                        if (!aimPosition)
                                            return std::unexpected(std::move(aimPosition.error()));
                                        return world
                                            .set_dungeon_id(RectI::with_size(Vec2I((*aimPosition)),
                                                                             Vec2I(1, 1)),
                                                            dungeonId);
                                    });

        if (!done)
            return std::unexpected(std::move(done.error()));
        return *done ? String() : String("Failed to set dungeon id.");
    }();
    if (result)
        return std::move(*result);
    if (result.error().is<BadLexicalCast>())
        return "Could not parse /setdungeonid parameters. Use /setdungeonid <dungeonId>!";
    return std::unexpected(std::move(result.error()));
}

std::expected<String, StarException> CommandProcessor::set_player_start_(ConnectionId connectionId,
                                                                         String const&) {
    auto executed =
        universe_.execute_for_client(connectionId,
                                     [](WorldServer& world, std::shared_ptr<Player> const& player)
                                         -> std::expected<void, StarException> {
                                         auto feetOffset = player->feet_offset();
                                         if (!feetOffset)
                                             return std::unexpected(std::move(feetOffset.error()));
                                         world.set_player_start(player->position() + *feetOffset);
                                         return {};
                                     });
    if (!executed)
        return std::unexpected(std::move(executed.error()));

    return "";
}
namespace {

std::expected<String, StarException> item_spawn_error(Root& root, std::string_view command,
                                                      String const& kind,
                                                      StarException const& error) {
    std::string diagnostic;
    if (error.is<JsonParsingException>())
        diagnostic = Star::format("Error while processing /{} '{}' command. Json parse problem",
                                  command, kind);
    else if (error.is<ItemException>())
        diagnostic =
            Star::format("Error while processing /{} '{}' command. Item instantiation problem",
                         command, kind);
    else if (error.is<BadLexicalCast>())
        diagnostic = Star::format("Error while processing /{} command. Number expected", command);
    else
        diagnostic = Star::format("Error while processing /{} '{}' command", command, kind);
    auto logged = root.logger().warn_exception(diagnostic, ExceptionDiagnostic(error));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    if (error.is<JsonParsingException>())
        return "Could not parse item parameters";
    return Star::format("Could not load item '{}'", kind);
}

}  // namespace

std::expected<String, StarException> CommandProcessor::spawn_item_(ConnectionId connectionId,
                                                                   String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return "Not enough arguments to /spawnitem";

    auto result = [&]() -> std::expected<String, StarException> {
        auto amount = number_argument<std::uint64_t>(arguments, 1);
        if (!amount)
            return std::unexpected(std::move(amount.error()));
        auto parameters = arguments.size() > 2 ? Json::parse(arguments[2])
                                               : std::expected<Json, StarException>(JsonObject());
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto level = number_argument<float>(arguments, 3);
        if (!level)
            return std::unexpected(std::move(level.error()));
        auto seed = number_argument<std::uint64_t>(arguments, 4);
        if (!seed)
            return std::unexpected(std::move(seed.error()));

        auto done =
            universe_
                .execute_for_client(connectionId,
                                    [&](WorldServer& world, std::shared_ptr<Player> const& player)
                                        -> std::expected<void, StarException> {
                                        auto itemDatabaseResult =
                                            root_.content().get<ItemDatabase>();
                                        if (!itemDatabaseResult)
                                            return std::unexpected(
                                                std::move(itemDatabaseResult.error()));
                                        auto const& itemDatabase = *itemDatabaseResult;
                                        auto descriptor =
                                            ItemDescriptor::create(arguments[0],
                                                                   amount->value_or(1),
                                                                   std::move(*parameters));
                                        if (!descriptor)
                                            return std::unexpected(std::move(descriptor.error()));
                                        auto item =
                                            itemDatabase->item(*descriptor, *level, *seed, true);
                                        if (!item)
                                            return std::unexpected(std::move(item.error()));
                                        auto aimPosition = player->aim_position();
                                        if (!aimPosition)
                                            return std::unexpected(std::move(aimPosition.error()));
                                        auto drop =
                                            ItemDrop::create_randomized_drop(root_, *item,
                                                                             (*aimPosition));
                                        if (!drop)
                                            return std::unexpected(std::move(drop.error()));
                                        return world.add_entity(*drop);
                                    });

        if (!done)
            return std::unexpected(std::move(done.error()));
        return *done ? String() : String("Invalid client state");
    }();
    if (result)
        return std::move(*result);
    return item_spawn_error(root_, "spawnitem", arguments[0], result.error());
}

std::expected<String, StarException>
CommandProcessor::spawn_treasure_(ConnectionId connectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return "Not enough arguments to /spawntreasure";

    auto result = [&]() -> std::expected<String, StarException> {
        auto level = number_argument<float>(arguments, 1);
        if (!level)
            return std::unexpected(std::move(level.error()));

        auto done =
            universe_
                .execute_for_client(connectionId,
                                    [&](WorldServer& world, std::shared_ptr<Player> const& player)
                                        -> std::expected<void, StarException> {
                                        auto treasureDatabaseResult =
                                            root_.content().get<TreasureDatabase>();
                                        if (!treasureDatabaseResult)
                                            return std::unexpected(
                                                std::move(treasureDatabaseResult.error()));
                                        auto treasureDatabase = std::move(*treasureDatabaseResult);
                                        auto treasure =
                                            treasureDatabase
                                                ->create_treasure(arguments[0], level->value_or(1),
                                                                  root_.random().next_u64());
                                        if (!treasure)
                                            return std::unexpected(std::move(treasure.error()));
                                        for (auto const& treasureItem : *treasure) {
                                            auto aimPosition = player->aim_position();
                                            if (!aimPosition)
                                                return std::unexpected(
                                                    std::move(aimPosition.error()));
                                            auto drop =
                                                ItemDrop::create_randomized_drop(root_,
                                                                                 treasureItem,
                                                                                 (*aimPosition));
                                            if (!drop)
                                                return std::unexpected(std::move(drop.error()));
                                            auto added = world.add_entity(*drop);
                                            if (!added)
                                                return std::unexpected(std::move(added.error()));
                                        }
                                        return {};
                                    });

        if (!done)
            return std::unexpected(std::move(done.error()));
        return *done ? String() : String("Invalid client state");
    }();
    if (result)
        return std::move(*result);
    return item_spawn_error(root_, "spawntreasure", arguments[0], result.error());
}

std::expected<String, StarException>
CommandProcessor::spawn_monster_(ConnectionId connectionId, String const& argumentString) {
    StringList arguments;
    auto result = [&]() -> std::expected<String, StarException> {
        auto parsedArguments = split_shell_words(argumentString);
        if (!parsedArguments)
            return std::unexpected(std::move(parsedArguments.error()));
        arguments = std::move(*parsedArguments);
        auto requiredArgument = arguments.at(0);
        if (!requiredArgument)
            return std::unexpected(std::move(requiredArgument.error()));

        auto monsterDatabaseResult = root_.content().get<MonsterDatabase>();
        if (!monsterDatabaseResult)
            return std::unexpected(std::move(monsterDatabaseResult.error()));
        auto monsterDatabase = std::move(*monsterDatabaseResult);
        auto level = number_argument<float>(arguments, 1);
        if (!level)
            return std::unexpected(std::move(level.error()));
        auto parameters = object_argument(arguments, 2);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto variant = monsterDatabase->random_monster(arguments[0], *parameters);
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        auto created = monsterDatabase->create_monster(std::move(*variant), level->value_or(1));
        if (!created)
            return std::unexpected(std::move(created.error()));
        return place_at_aim<&Monster::set_position>(universe_, connectionId, std::move(*created));
    }();
    if (result)
        return std::move(*result);
    auto const& exception = result.error();
    auto logged =
        root_.logger().warn_exception(Star::format("Could not spawn Monster of type '{}'",
                                                   arguments.empty()
                                                       ? std::string_view{}
                                                       : std::string_view(arguments[0].utf8())),
                                      ExceptionDiagnostic(exception));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return Star::format("Could not spawn Monster of type '{}'", argumentString);
}

std::expected<String, StarException> CommandProcessor::spawn_npc_(ConnectionId connectionId,
                                                                  String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    auto result = [&]() -> std::expected<String, StarException> {
        auto npcDatabaseResult = root_.content().get<NpcDatabase>();
        if (!npcDatabaseResult)
            return std::unexpected(std::move(npcDatabaseResult.error()));
        auto npcDatabase = std::move(*npcDatabaseResult);
        auto defaultSeed = root_.random().next_u64();

        if (arguments.size() < 2)
            return "You must specify a species and NPC type to spawn.";

        auto level = number_argument<float>(arguments, 2);
        if (!level)
            return std::unexpected(std::move(level.error()));
        auto seed = number_argument<std::uint64_t>(arguments, 3);
        if (!seed)
            return std::unexpected(std::move(seed.error()));
        auto overrides = arguments.size() > 4 ? object_argument(arguments, 4)
                                              : std::expected<Json, StarException>(Json());
        if (!overrides)
            return std::unexpected(std::move(overrides.error()));
        auto variant =
            npcDatabase->generate_npc_variant(arguments[0], arguments[1], level->value_or(1),
                                              seed->value_or(defaultSeed), *overrides);
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        auto npcResult = npcDatabase->create_npc(std::move(*variant));
        if (!npcResult)
            return std::unexpected(std::move(npcResult.error()));
        return place_at_aim<&Npc::set_position>(universe_, connectionId, std::move(*npcResult));
    }();
    if (result)
        return std::move(*result);
    auto const& exception = result.error();
    auto logged =
        root_.logger().warn_exception(Star::format("Could not spawn NPC of species '{}'",
                                                   arguments.empty()
                                                       ? std::string_view{}
                                                       : std::string_view(arguments[0].utf8())),
                                      ExceptionDiagnostic(exception));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return Star::format("Could not spawn NPC of species '{}'", argumentString);
}

std::expected<String, StarException>
CommandProcessor::spawn_vehicle_(ConnectionId connectionId, String const& argumentString) {
    auto result = [&]() -> std::expected<String, StarException> {
        auto vehicleDatabaseResult = root_.content().get<VehicleDatabase>();
        if (!vehicleDatabaseResult)
            return std::unexpected(std::move(vehicleDatabaseResult.error()));
        auto vehicleDatabase = std::move(*vehicleDatabaseResult);
        auto parsedArguments = split_shell_words(argumentString);
        if (!parsedArguments)
            return std::unexpected(std::move(parsedArguments.error()));
        auto& arguments = *parsedArguments;
        auto requiredArgument = arguments.at(0);
        if (!requiredArgument)
            return std::unexpected(std::move(requiredArgument.error()));

        auto parameters = object_argument(arguments, 1);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto created = vehicleDatabase->create(arguments[0], std::move(*parameters));
        if (!created)
            return std::unexpected(std::move(created.error()));
        return place_at_aim<&Vehicle::set_position>(universe_, connectionId, std::move(*created));
    }();
    if (result)
        return std::move(*result);
    auto const& exception = result.error();
    auto logged =
        root_.logger().warn_exception("Could not spawn vehicle", ExceptionDiagnostic(exception));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return "Could not spawn vehicle";
}

std::expected<String, StarException>
CommandProcessor::spawn_stagehand_(ConnectionId connectionId, String const& argumentString) {
    StringList arguments;
    auto result = [&]() -> std::expected<String, StarException> {
        auto parsedArguments = split_shell_words(argumentString);
        if (!parsedArguments)
            return std::unexpected(std::move(parsedArguments.error()));
        arguments = std::move(*parsedArguments);
        auto requiredArgument = arguments.at(0);
        if (!requiredArgument)
            return std::unexpected(std::move(requiredArgument.error()));

        auto stagehandDatabaseResult = root_.content().get<StagehandDatabase>();
        if (!stagehandDatabaseResult)
            return std::unexpected(std::move(stagehandDatabaseResult.error()));
        auto stagehandDatabase = std::move(*stagehandDatabaseResult);

        auto parameters = object_argument(arguments, 1);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto created = stagehandDatabase->create_stagehand(arguments[0], *parameters);
        if (!created)
            return std::unexpected(std::move(created.error()));
        return place_at_aim<&Stagehand::set_position>(universe_, connectionId, std::move(*created));
    }();
    if (result)
        return std::move(*result);
    auto const& exception = result.error();
    auto logged =
        root_.logger().warn_exception(Star::format("Could not spawn Stagehand of type '{}'",
                                                   arguments.empty()
                                                       ? std::string_view{}
                                                       : std::string_view(arguments[0].utf8())),
                                      ExceptionDiagnostic(exception));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return Star::format("Could not spawn Stagehand of type '{}'", argumentString);
}

std::expected<String, StarException> CommandProcessor::clear_stagehand_(ConnectionId connectionId,
                                                                        String const&) {
    unsigned removed = 0;
    auto done =
        universe_.execute_for_client(connectionId,
                                     [&](WorldServer& world, std::shared_ptr<Player> player)
                                         -> std::expected<void, StarException> {
                                         auto aimPosition = player->aim_position();
                                         if (!aimPosition)
                                             return std::unexpected(std::move(aimPosition.error()));
                                         auto queryRect =
                                             RectF::with_center((*aimPosition), Vec2F{2, 2});
                                         auto stagehands = world.query<Stagehand>(queryRect);
                                         if (!stagehands)
                                             return std::unexpected(std::move(stagehands.error()));
                                         for (auto const& stagehand : *stagehands) {
                                             auto removedEntity =
                                                 world.remove_entity(stagehand->entity_id(), true);
                                             if (!removedEntity)
                                                 return std::unexpected(
                                                     std::move(removedEntity.error()));
                                             ++removed;
                                         }
                                         return {};
                                     });
    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? Star::format("Removed {} stagehands", removed) : String("Invalid client state");
}

std::expected<String, StarException> CommandProcessor::spawn_liquid_(ConnectionId connectionId,
                                                                     String const& argumentString) {
    StringList arguments;
    auto result = [&]() -> std::expected<String, StarException> {
        auto parsedArguments = split_shell_words(argumentString);
        if (!parsedArguments)
            return std::unexpected(std::move(parsedArguments.error()));
        arguments = std::move(*parsedArguments);
        auto requiredArgument = arguments.at(0);
        if (!requiredArgument)
            return std::unexpected(std::move(requiredArgument.error()));

        auto liquidsDatabaseResult = root_.content().get<LiquidsDatabase>();
        if (!liquidsDatabaseResult)
            return std::unexpected(std::move(liquidsDatabaseResult.error()));
        auto liquidsDatabase = std::move(*liquidsDatabaseResult);

        if (!liquidsDatabase->is_liquid_name(arguments[0]))
            return Star::format("No such liquid {}", arguments[0]);

        auto liquidResult = liquidsDatabase->liquid_id(arguments[0]);
        if (!liquidResult)
            return std::unexpected(std::move(liquidResult.error()));
        LiquidId liquid = *liquidResult;

        float quantity = 1.0f;
        if (arguments.size() > 1) {
            if (auto maybeQuantity = maybe_lexical_cast<float>(arguments[1]))
                quantity = *maybeQuantity;
            else
                return Star::format("Could not parse quantity value '{}'", arguments[1]);
        }

        auto done =
            universe_
                .execute_for_client(connectionId,
                                    [&](WorldServer& world, std::shared_ptr<Player> const& player)
                                        -> std::expected<void, StarException> {
                                        auto aimPosition = player->aim_position();
                                        if (!aimPosition)
                                            return std::unexpected(std::move(aimPosition.error()));
                                        auto modified =
                                            world.modify_tile(Vec2I((*aimPosition).floor()),
                                                              PlaceLiquid{liquid, quantity}, true);
                                        if (!modified)
                                            return std::unexpected(std::move(modified.error()));
                                        return {};
                                    });
        if (!done)
            return std::unexpected(std::move(done.error()));
        return *done ? String() : String("Invalid client state");
    }();
    if (result)
        return std::move(*result);
    auto const& exception = result.error();
    auto logged =
        root_.logger().warn_exception(Star::format("Could not spawn liquid '{}'",
                                                   arguments.empty()
                                                       ? std::string_view{}
                                                       : std::string_view(arguments[0].utf8())),
                                      ExceptionDiagnostic(exception));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return "Could not spawn liquid.";
}

std::expected<String, StarException> CommandProcessor::kick_(ConnectionId,
                                                             String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return "No player specified";

    auto toKickResult = player_cid_from_command_(arguments[0], universe_);
    if (!toKickResult)
        return std::unexpected(std::move(toKickResult.error()));
    auto toKick = *toKickResult;
    if (!toKick)
        return Star::format("No user with specifier {} found.", arguments[0]);

    // Like IRC, if only the nick is passed then the nick is used as the reason
    if (arguments.size() == 1) {
        auto nick = universe_.client_nick(*toKick);
        if (!nick)
            return std::unexpected(std::move(nick.error()));
        arguments.push_back(*nick);
    }

    auto disconnected = universe_.disconnect_client(*toKick, arguments[1]);
    if (!disconnected)
        return std::unexpected(std::move(disconnected.error()));

    return Star::
        format("Successfully kicked user with specifier {}. ConnectionId: {}. Reason given: {}",
               arguments[0], Star::output_optional(toKick), arguments[1]);
}

std::expected<String, StarException> CommandProcessor::ban_(ConnectionId,
                                                            String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return "No player specified";

    auto toKickResult = player_cid_from_command_(arguments[0], universe_);
    if (!toKickResult)
        return std::unexpected(std::move(toKickResult.error()));
    auto toKick = *toKickResult;
    if (!toKick)
        return Star::format("No user with specifier {} found.", arguments[0]);

    String reason = arguments[0];
    if (arguments.size() < 2) {
        auto nick = universe_.client_nick(*toKick);
        if (!nick)
            return std::unexpected(std::move(nick.error()));
        reason = *nick;
    } else
        reason = arguments[1];

    std::pair<bool, bool> type = {true, true};

    if (arguments.size() >= 3) {
        if (arguments[2] == "ip") {
            type = {true, false};
        } else if (arguments[2] == "uuid") {
            type = {false, true};
        } else if (arguments[2] == "both") {
            type = {true, true};
        } else {
            return Star::format("Invalid argument {} passed as ban type to /ban.  Options are ip, "
                                "uuid, or both.",
                                arguments[2]);
        }
    }

    std::optional<int> banTime;
    if (arguments.size() == 4) {
        auto parsedTime = lexical_cast<int>(arguments[3]);
        if (!parsedTime) {
            if (parsedTime.error().is<BadLexicalCast>())
                return Star::format("Invalid argument {} passed as ban time to /ban.",
                                    arguments[3]);
            return std::unexpected(std::move(parsedTime.error()));
        }
        banTime = *parsedTime;
    }

    auto banned = universe_.ban_user(*toKick, reason, type, banTime);
    if (!banned)
        return std::unexpected(std::move(banned.error()));

    return Star::
        format("Successfully kicked user with specifier {}. ConnectionId: {}. Reason given: {}",
               arguments[0], Star::output_optional(toKick), reason);
}

std::expected<String, StarException> CommandProcessor::unban_ip_(ConnectionId,
                                                                 String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return "No IP specified";

    auto success = universe_.unban_ip(arguments[0]);
    if (!success)
        return std::unexpected(std::move(success.error()));

    if (*success)
        return Star::format("Successfully removed IP {} from ban list", arguments[0]);
    else
        return Star::format("'{}' is not a valid IP or was not found in the bans list",
                            arguments[0]);
}

std::expected<String, StarException> CommandProcessor::unban_uuid_(ConnectionId,
                                                                   String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;

    if (arguments.empty())
        return "No UUID specified";

    auto success = universe_.unban_uuid(arguments[0]);
    if (!success)
        return std::unexpected(std::move(success.error()));

    if (*success)
        return Star::format("Successfully removed UUID {} from ban list", arguments[0]);
    else
        return Star::format("'{}' is not a valid UUID or was not found in the bans list",
                            arguments[0]);
}

std::expected<String, StarException> CommandProcessor::list_(ConnectionId, String const&) {
    StringList res;
    for (auto cid : universe_.client_ids()) {
        auto nick = universe_.client_nick(cid);
        if (!nick)
            return std::unexpected(std::move(nick.error()));
        res.push_back(
            Star::format("${} : {} : ${}", cid, *nick, universe_.uuid_for_client(cid)->hex()));
    }

    return res.join("\n");
}

std::expected<String, StarException>
CommandProcessor::client_coordinate_(ConnectionId connectionId, String const& argumentString) {
    ConnectionId targetClientId = connectionId;
    String targetLabel = "Your";
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    auto permission = admin_check_(connectionId, "find other players");
    if (!permission)
        return std::unexpected(std::move(permission.error()));
    if (!*permission) {
        if (!arguments.empty()) {
            auto cidResult = player_cid_from_command_(arguments[0], universe_);
            if (!cidResult)
                return std::unexpected(std::move(cidResult.error()));
            auto cid = *cidResult;
            if (!cid)
                return Star::format("No user with specifier {} found.", arguments[0]);
            targetClientId = *cid;
            targetLabel = Star::format("Client {}'s", arguments[0]);
        }
    }

    if (targetClientId) {
        auto worldId = universe_.client_world(targetClientId);
        if (!worldId)
            return std::unexpected(std::move(worldId.error()));
        auto world = Star::print_world_id(*worldId);
        if (!world)
            return std::unexpected(std::move(world.error()));
        return Star::format("{} current location is {}", targetLabel, *world);
    } else {
        return "";
    }
}

std::expected<String, StarException> CommandProcessor::server_reload_(ConnectionId, String const&) {
    auto& root = root_;
    auto reloaded = root.reload();
    if (!reloaded)
        return std::unexpected(std::move(reloaded.error()));
    auto loaded = root.fully_load();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return "";
}

std::expected<String, StarException> CommandProcessor::eval_(ConnectionId, String const& lua) {
    if (!scriptComponent_.context())
        return std::unexpected(LuaException("Lua script component is not initialized"));
    auto value = scriptComponent_.context()->eval(lua);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return Star::print_lua_value(*value);
}

std::expected<String, StarException> CommandProcessor::entity_eval_(ConnectionId connectionId,
                                                                    String const& lua) {
    String message;
    auto done =
        universe_
            .execute_for_client(connectionId,
                                [&lua, &message](WorldServer& world,
                                                 std::shared_ptr<Player> const& player)
                                    -> std::expected<void, StarException> {
                                    auto aimPosition = player->aim_position();
                                    if (!aimPosition)
                                        return std::unexpected(std::move(aimPosition.error()));
                                    auto queryRect =
                                        RectF::with_center((*aimPosition), Vec2F{2, 2});
                                    auto query = world.query<ScriptedEntity>(queryRect);
                                    if (!query)
                                        return std::unexpected(std::move(query.error()));
                                    auto entities = std::move(*query);
                                    if (entities.empty()) {
                                        message = "Could not find scripted entity at cursor";
                                        return {};
                                    }

                                    std::shared_ptr<ScriptedEntity> targetEntity;
                                    for (auto const& entity : entities) {
                                        if (!targetEntity ||
                                            vmag_squared(entity->position() - (*aimPosition)) <
                                                vmag_squared(targetEntity->position() -
                                                             (*aimPosition)))
                                            targetEntity = entity;
                                    }

                                    auto res = targetEntity->eval_script(lua);
                                    if (!res)
                                        return std::unexpected(std::move(res.error()));
                                    if (*res) {
                                        auto printed = Star::print_lua_value(**res);
                                        if (!printed)
                                            return std::unexpected(std::move(printed.error()));
                                        message = std::move(*printed);
                                    } else {
                                        message =
                                            "Error evaluating script in entity context, check log";
                                    }
                                    return {};
                                });

    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? message : String("failed to do entity eval");
}

template <bool enabled>
std::expected<String, StarException> CommandProcessor::set_spawning_(ConnectionId connectionId,
                                                                     String const&) {
    auto done = universe_.execute_for_client(connectionId,
                                             [](WorldServer& world, std::shared_ptr<Player> const&)
                                                 -> std::expected<void, StarException> {
                                                 world.set_spawning_enabled(enabled);
                                                 return {};
                                             });
    if (!done)
        return std::unexpected(std::move(done.error()));
    if (*done)
        return enabled ? String("enabled monster spawning") : String("disabled monster spawning");
    return enabled ? String("enabling monster spawning failed")
                   : String("disabling monster spawning failed");
}

std::expected<String, StarException>
CommandProcessor::place_dungeon_(ConnectionId connectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    auto requiredArgument = arguments.at(0);
    if (!requiredArgument)
        return std::unexpected(std::move(requiredArgument.error()));
    String const& dungeonName = arguments[0];

    std::optional<Vec2I> targetPosition;
    if (arguments.size() > 1) {
        auto pos = arguments[1].split(",", 1);
        if (!pos)
            return std::unexpected(std::move(pos.error()));
        auto xText = pos->at(0);
        if (!xText)
            return std::unexpected(std::move(xText.error()));
        auto yText = pos->at(1);
        if (!yText)
            return std::unexpected(std::move(yText.error()));
        auto x = lexical_cast<int>(xText->get());
        if (!x)
            return std::unexpected(std::move(x.error()));
        auto y = lexical_cast<int>(yText->get());
        if (!y)
            return std::unexpected(std::move(y.error()));
        targetPosition = Vec2I(*x, *y);
    }

    auto done =
        universe_.execute_for_client(connectionId,
                                     [dungeonName,
                                      targetPosition](WorldServer& world,
                                                      std::shared_ptr<Player> const& player)
                                         -> std::expected<void, StarException> {
                                         auto aimPosition = player->aim_position();
                                         if (!aimPosition)
                                             return std::unexpected(std::move(aimPosition.error()));
                                         auto placed =
                                             world.place_dungeon(dungeonName,
                                                                 targetPosition.value_or(
                                                                     Vec2I::floor((*aimPosition))),
                                                                 true);
                                         if (!placed)
                                             return std::unexpected(std::move(placed.error()));
                                         return {};
                                     });

    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? String() : "Unable to place dungeon " + dungeonName;
}

std::expected<String, StarException>
CommandProcessor::set_universe_flag_(ConnectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    auto requiredArgument = arguments.at(0);
    if (!requiredArgument)
        return std::unexpected(std::move(requiredArgument.error()));
    String const& flag = arguments[0];
    auto set = universe_.universe_settings()->set_flag(flag);
    if (!set)
        return std::unexpected(std::move(set.error()));

    return "set universe flag " + flag;
}

std::expected<String, StarException> CommandProcessor::reset_universe_flags_(ConnectionId,
                                                                             String const&) {
    universe_.universe_settings()->reset_flags();
    return "universe flags reset!";
}

std::expected<String, StarException>
CommandProcessor::add_biome_region_(ConnectionId connectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    auto requiredArgument = arguments.at(1);
    if (!requiredArgument)
        return std::unexpected(std::move(requiredArgument.error()));

    String const& biomeName = arguments[0];
    auto widthResult = lexical_cast<int>(arguments[1]);
    if (!widthResult)
        return std::unexpected(std::move(widthResult.error()));
    int width = *widthResult;

    String subBlockSelector = "largeClumps";
    if (arguments.size() > 2)
        subBlockSelector = arguments[2];

    auto done =
        universe_.execute_for_client(connectionId,
                                     [biomeName, width,
                                      subBlockSelector](WorldServer& world,
                                                        std::shared_ptr<Player> const& player)
                                         -> std::expected<void, StarException> {
                                         auto aimPosition = player->aim_position();
                                         if (!aimPosition)
                                             return std::unexpected(std::move(aimPosition.error()));
                                         return world.add_biome_region(Vec2I::floor((*aimPosition)),
                                                                       biomeName, subBlockSelector,
                                                                       width);
                                     });

    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? Star::format("added region of biome {} with width {}", biomeName, width)
                 : String("failed to add biome region");
}

std::expected<String, StarException>
CommandProcessor::expand_biome_region_(ConnectionId connectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    auto requiredArgument = arguments.at(0);
    if (!requiredArgument)
        return std::unexpected(std::move(requiredArgument.error()));

    auto newWidthResult = lexical_cast<int>(arguments[0]);
    if (!newWidthResult)
        return std::unexpected(std::move(newWidthResult.error()));
    int newWidth = *newWidthResult;

    auto done =
        universe_.execute_for_client(connectionId,
                                     [newWidth](WorldServer& world,
                                                std::shared_ptr<Player> const& player)
                                         -> std::expected<void, StarException> {
                                         auto aimPosition = player->aim_position();
                                         if (!aimPosition)
                                             return std::unexpected(std::move(aimPosition.error()));
                                         return world.expand_biome_region(Vec2I::floor(
                                                                              (*aimPosition)),
                                                                          newWidth);
                                     });

    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? Star::format("expanded region to width {}", newWidth)
                 : String("failed to expand biome region");
}

std::expected<String, StarException>
CommandProcessor::update_planet_type_(ConnectionId, String const& argumentString) {
    auto parsedArguments = split_shell_words(argumentString);
    if (!parsedArguments)
        return std::unexpected(std::move(parsedArguments.error()));
    auto& arguments = *parsedArguments;
    auto requiredArgument = arguments.at(2);
    if (!requiredArgument)
        return std::unexpected(std::move(requiredArgument.error()));

    auto coordinateResult = CelestialCoordinate::create(Json(arguments[0]));
    if (!coordinateResult)
        return std::unexpected(std::move(coordinateResult.error()));
    auto coordinate = *coordinateResult;
    auto newType = arguments[1];
    auto weatherBiome = arguments[2];

    auto done = universe_.update_planet_type(coordinate, newType, weatherBiome);

    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? Star::format("set planet at {} to type {} weatherBiome {}", coordinate, newType,
                                weatherBiome)
                 : String("failed to update planet type");
}

std::expected<String, StarException> CommandProcessor::set_weather_(ConnectionId connectionId,
                                                                    String const& argumentString) {
    auto parsed = split_shell_words(argumentString);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto arguments = std::move(*parsed);
    if (arguments.empty()) {
        StringList list;
        auto done =
            universe_.execute_for_client(connectionId,
                                         [&list](WorldServer& world,
                                                 std::shared_ptr<Player> const& player)
                                             -> std::expected<void, StarException> {
                                             auto weather = world.weather_list(player->position());
                                             if (!weather)
                                                 return std::unexpected(std::move(weather.error()));
                                             list = std::move(*weather);
                                             return {};
                                         });
        if (!done)
            return std::unexpected(std::move(done.error()));
        return *done ? Star::format("weathers: {}", list.join(", "))
                     : String("failed to query weather");
    }
    String const& weatherName = arguments[0];
    bool force = false;
    CelestialCoordinate coordinate;
    if (arguments.size() >= 2) {
        if (arguments[1] == "force") {
            force = true;
            if (arguments.size() >= 3) {
                auto parsedCoordinate = CelestialCoordinate::create(Json(arguments[2]));
                if (!parsedCoordinate)
                    return std::unexpected(std::move(parsedCoordinate.error()));
                coordinate = *parsedCoordinate;
            }
        } else {
            auto parsedCoordinate = CelestialCoordinate::create(Json(arguments[1]));
            if (!parsedCoordinate)
                return std::unexpected(std::move(parsedCoordinate.error()));
            coordinate = *parsedCoordinate;
        }
    }
    std::expected<bool, StarException> done;
    if (coordinate.is_null()) {
        done =
            universe_.execute_for_client(connectionId,
                                         [weatherName, force](WorldServer& world,
                                                              std::shared_ptr<Player> const& player)
                                             -> std::expected<void, StarException> {
                                             return world.set_weather(player->position(),
                                                                      weatherName, force);
                                         });
    } else {
        done = universe_.set_weather(coordinate, weatherName, force);
    }
    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? (coordinate.is_null()
                        ? Star::format("set weather to {}{}", weatherName,
                                       force ? std::string_view(" (forced)") : std::string_view())
                        : Star::format("set weather for {} to {}{}", coordinate, weatherName,
                                       force ? std::string_view(" (forced)") : std::string_view()))
                 : String("failed to set weather");
}

std::expected<String, StarException>
CommandProcessor::set_environment_biome_(ConnectionId connectionId, String const&) {
    auto done =
        universe_.execute_for_client(connectionId,
                                     [](WorldServer& world, std::shared_ptr<Player> const& player)
                                         -> std::expected<void, StarException> {
                                         auto aimPosition = player->aim_position();
                                         if (!aimPosition)
                                             return std::unexpected(std::move(aimPosition.error()));
                                         return world.set_layer_environment_biome(
                                             Vec2I::floor((*aimPosition)));
                                     });

    if (!done)
        return std::unexpected(std::move(done.error()));
    return *done ? String("set environment biome for world layer")
                 : String("failed to set environment biome");
}

std::expected<std::optional<ConnectionId>, StarException>
CommandProcessor::player_cid_from_command_(String const& player, UniverseServer& universe) {
    constexpr std::string_view USERNAME_MARKER = "@";
    constexpr std::string_view CID_MARKER = "$";
    constexpr std::string_view UUID_MARKER = "$$";
    auto username = player.starts_with(USERNAME_MARKER);
    if (!username)
        return std::unexpected(std::move(username.error()));
    if (*username) {
        auto name = player.substr(USERNAME_MARKER.size());
        if (!name)
            return std::unexpected(std::move(name.error()));
        return universe.find_nick(*name);
    }
    auto uuidPrefix = player.starts_with(UUID_MARKER);
    if (!uuidPrefix)
        return std::unexpected(std::move(uuidPrefix.error()));
    if (*uuidPrefix) {
        auto text = player.substr(UUID_MARKER.size());
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto uuid = Uuid::from_hex((*text).utf8());
        if (uuid)
            return universe.client_for_uuid(*uuid);
        if (!uuid.error().is<UuidException>())
            return std::unexpected(std::move(uuid.error()));
    } else {
        auto cidPrefix = player.starts_with(CID_MARKER);
        if (!cidPrefix)
            return std::unexpected(std::move(cidPrefix.error()));
        if (*cidPrefix) {
            auto text = player.substr(CID_MARKER.size());
            if (!text)
                return std::unexpected(std::move(text.error()));
            auto cid = maybe_lexical_cast<ConnectionId>(*text).value_or(SERVER_CONNECTION_ID);
            if (universe.is_connected_client(cid))
                return std::optional<ConnectionId>(cid);
        }
    }
    return universe.find_nick(player);
}

std::expected<CommandProcessor::CommandMap, StarException> CommandProcessor::make_command_map_() {
    struct Registration {
        std::string_view name;
        Command command;
    };
    static constexpr Registration REGISTRATIONS[] = {
        {"admin", {&CommandProcessor::admin_, {}}},
        {"serverdebug", {&CommandProcessor::server_debug_, "debug server"}},
        {"timewarp", {&CommandProcessor::timewarp_, "do the time warp again"}},
        {"timescale", {&CommandProcessor::timescale_, "mess with time"}},
        {"tickrate", {&CommandProcessor::tickrate_, "change the tick rate"}},
        {"settileprotection", {&CommandProcessor::set_tile_protection_, "modify world properties"}},
        {"setdungeonid", {&CommandProcessor::set_dungeon_id_, "set dungeon id"}},
        {"setspawnpoint", {&CommandProcessor::set_player_start_, "modify world properties"}},
        {"spawnitem", {&CommandProcessor::spawn_item_, "spawn items"}},
        {"spawntreasure", {&CommandProcessor::spawn_treasure_, "spawn items"}},
        {"spawnmonster", {&CommandProcessor::spawn_monster_, "spawn monsters"}},
        {"spawnnpc", {&CommandProcessor::spawn_npc_, "spawn NPCs"}},
        {"spawnstagehand", {&CommandProcessor::spawn_stagehand_, "spawn stagehands"}},
        {"clearstagehand", {&CommandProcessor::clear_stagehand_, "remove stagehands"}},
        {"spawnvehicle", {&CommandProcessor::spawn_vehicle_, "spawn vehicles"}},
        {"spawnliquid", {&CommandProcessor::spawn_liquid_, "spawn liquid"}},
        {"pvp", {&CommandProcessor::pvp_, {}}},
        {"serverwhoami", {&CommandProcessor::whoami_, {}}},
        {"kick", {&CommandProcessor::kick_, "kick a user"}},
        {"ban", {&CommandProcessor::ban_, "ban a user"}},
        {"unbanip", {&CommandProcessor::unban_ip_, "unban a user"}},
        {"unbanuuid", {&CommandProcessor::unban_uuid_, "unban a user"}},
        {"list", {&CommandProcessor::list_, "list clients"}},
        {"help", {&CommandProcessor::help_, {}}},
        {"warp", {&CommandProcessor::warp_, "do the space warp again"}},
        {"warprandom", {&CommandProcessor::warp_random_, "warp to random world"}},
        {"whereami", {&CommandProcessor::client_coordinate_, {}}},
        {"whereis", {&CommandProcessor::client_coordinate_, {}}},
        {"serverreload", {&CommandProcessor::server_reload_, "trigger root reload"}},
        {"eval", {&CommandProcessor::eval_, "execute server script", true}},
        {"entityeval", {&CommandProcessor::entity_eval_, "execute server entity script", true}},
        {"enablespawning", {&CommandProcessor::set_spawning_<true>, "enable world spawning"}},
        {"disablespawning", {&CommandProcessor::set_spawning_<false>, "disable world spawning"}},
        {"placedungeon", {&CommandProcessor::place_dungeon_, "place dungeons"}},
        {"setuniverseflag", {&CommandProcessor::set_universe_flag_, "set universe flags"}},
        {"resetuniverseflags", {&CommandProcessor::reset_universe_flags_, "reset universe flags"}},
        {"addbiomeregion", {&CommandProcessor::add_biome_region_, "add biome regions"}},
        {"expandbiomeregion", {&CommandProcessor::expand_biome_region_, "expand biome regions"}},
        {"updateplanettype", {&CommandProcessor::update_planet_type_, "update planet type"}},
        {"setweather", {&CommandProcessor::set_weather_, "set weather"}},
        {"setenvironmentbiome",
         {&CommandProcessor::set_environment_biome_, "update layer environment biome"}},
    };
    CommandMap map;
    map.reserve(std::size(REGISTRATIONS));
    for (auto const& entry : REGISTRATIONS) {
        auto key = CaseInsensitiveString::create(String(entry.name));
        if (!key)
            return std::unexpected(std::move(key.error()));
        map.try_emplace(std::move(*key), entry.command);
    }
    return map;
}

const std::expected<CommandProcessor::CommandMap, StarException> CommandProcessor::S_COMMAND_MAP =
    make_command_map_();

std::expected<ServerCommandResult, StarException>
CommandProcessor::handle_command_(ConnectionId connectionId, String const& command,
                                  String const& argumentString) {
    if (!S_COMMAND_MAP)
        return std::unexpected(S_COMMAND_MAP.error());
    auto key = CaseInsensitiveStringView::create(command);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto it = S_COMMAND_MAP->find(*key);
    if (it != S_COMMAND_MAP->end()) {
        auto const& entry = it->second;
        if (entry.localOnly) {
            auto denied = local_check_(connectionId, entry.adminAction);
            if (!denied)
                return std::unexpected(std::move(denied.error()));
            if (*denied)
                return ServerCommandResult(std::move(**denied));
        }
        if (!entry.adminAction.empty()) {
            auto denied = admin_check_(connectionId, entry.adminAction);
            if (!denied)
                return std::unexpected(std::move(denied.error()));
            if (*denied)
                return ServerCommandResult(std::move(**denied));
        }
        auto response = (this->*entry.handler)(connectionId, argumentString);
        if (!response)
            return std::unexpected(std::move(response.error()));
        return ServerCommandResult(std::move(*response));
    }
    auto arguments = split_shell_words(argumentString);
    if (!arguments)
        return std::unexpected(std::move(arguments.error()));
    auto invoked = recover_lua_script_error(
        scriptComponent_.invoke<std::variant<RpcPromise<Json>, LuaValue>>("command", command,
                                                                          connectionId,
                                                                          json_from_string_list(
                                                                              *arguments)));
    if (!invoked)
        return std::unexpected(std::move(invoked.error()));
    if (*invoked) {
        auto& result = **invoked;
        if (std::holds_alternative<RpcPromise<Json>>(result)) {
            auto& promise = std::get<RpcPromise<Json>>(result);
            auto wrapped = promise.wrap([](Json res) -> std::expected<String, StarException> {
                if (res.is_type(Json::Type::String)) {
                    auto text = res.string_ptr();
                    if (!text)
                        return std::unexpected(std::move(text.error()));
                    return **text;
                }
                if (!res.is_null())
                    return res.repr(1, true);
                return String();
            });
            if (!wrapped)
                return std::unexpected(std::move(wrapped.error()));
            return ServerCommandResult(std::move(*wrapped));
        }
        auto printed = Star::print_lua_value(std::get<LuaValue>(result));
        if (!printed)
            return std::unexpected(std::move(printed.error()));
        return ServerCommandResult(std::move(*printed));
    }
    return ServerCommandResult(Star::format("No such command {}", command));
}

std::expected<std::optional<String>, StarException>
CommandProcessor::admin_check_(ConnectionId connectionId,
                               std::string_view commandDescription) const {
    if (connectionId == SERVER_CONNECTION_ID)
        return std::optional<String>{};
    auto configResult = root_.configuration();
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);
    auto allowJson = config->get("allowAdminCommands");
    if (!allowJson)
        return std::unexpected(std::move(allowJson.error()));
    auto allow = allowJson->to_bool();
    if (!allow)
        return std::unexpected(std::move(allow.error()));
    if (!*allow)
        return std::optional<String>("Admin commands disabled on this server.");
    auto anyoneJson = config->get("allowAdminCommandsFromAnyone");
    if (!anyoneJson)
        return std::unexpected(std::move(anyoneJson.error()));
    auto anyone = anyoneJson->to_bool();
    if (!anyone)
        return std::unexpected(std::move(anyone.error()));
    if (!*anyone) {
        auto admin = universe_.is_admin(connectionId);
        if (!admin)
            return std::unexpected(std::move(admin.error()));
        if (!*admin)
            return std::optional<String>(
                Star::format("Insufficient privileges to {}.", commandDescription));
    }
    return std::optional<String>{};
}

std::expected<std::optional<String>, StarException>
CommandProcessor::local_check_(ConnectionId connectionId,
                               std::string_view commandDescription) const {
    if (connectionId == SERVER_CONNECTION_ID)
        return std::optional<String>{};
    auto local = universe_.is_local(connectionId);
    if (!local)
        return std::unexpected(std::move(local.error()));
    if (!*local)
        return std::optional<String>(
            Star::format("The {} command can only be used locally.", commandDescription));
    return std::optional<String>{};
}

std::expected<LuaCallbacks, StarException> CommandProcessor::make_command_callbacks_() {
    LuaCallbacks callbacks;
    auto registered = callbacks.register_callback_with_signature<
        std::expected<std::optional<String>, StarException>, ConnectionId,
        String>("adminCheck", [this](ConnectionId connectionId, String const& commandDescription) {
        return admin_check_(connectionId, commandDescription.utf8());
    });
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    return callbacks;
}

}  // namespace Star
