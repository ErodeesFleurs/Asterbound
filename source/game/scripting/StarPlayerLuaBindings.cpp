module;
import star.json_extra;
import star.json;
import star.xx_hash;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.set;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.game_types;
import star.system_world;
import star.lua;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.id_map;
import star.rpc_promise;
import star.a_star;
import star.ordered_set;
import star.audio;
import star.map;
import star.periodic_function;
import star.strong_typedef;
import star.vector;
import star.weighted_pool;
import star.byte_array;
import star.data_stream_devices;

import std;
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.btree_database;
import star.image;

import star.lua_root;
import star.lua_actor_movement_component;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_recipe;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.player_tech;
import star.player_log;
import star.uuid;
import star.celestial_coordinate;
import star.warping;
import star.player_universe_map;
import star.host_address;
import star.sky_types;
import star.weather_types;
import star.world_parameters;
import star.celestial_parameters;
import star.chat_types;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.liquid_types;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.wiring;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.sky_parameters;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.universe_connection;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.universe_client;
import star.player_codexes;
import star.quest_descriptor;

module star.player_lua_bindings;
import star.codex;
import star.networked_animator_lua_bindings;
import star.tech_database;

import star.client_context;
import star.player_inventory;
import star.statistics;
import star.item_bag;
import star.team_client;

import star.quest_manager;
import star.quests;

namespace Star {

static std::expected<CustomBarIndex, StarException>
lua_action_bar_index(PlayerInventory const& inventory, std::int64_t slot) {
    if (slot < 1 || std::cmp_greater(slot, inventory.custom_bar_indexes()))
        return std::unexpected(StarException("Action bar slot out of range"));
    return static_cast<CustomBarIndex>(slot - 1);
}

template <typename Matcher>
requires std::invocable<Matcher&, Item const&> &&
         std::same_as<std::invoke_result_t<Matcher&, Item const&>,
                      std::expected<bool, StarException>>
static std::expected<void, StarException>
consume_filtered_items(PlayerInventory& inventory, std::uint64_t count, Matcher&& matches) {
    // A request for zero still evaluates the filter through the first match.
    std::optional<std::uint64_t> remaining{count};

    return inventory.for_each_item(
        [&](InventorySlot const&,
            std::shared_ptr<Item>& item) -> std::expected<void, StarException> {
            if (!remaining)
                return {};
            auto matched = matches(std::as_const(*item));
            if (!matched)
                return std::unexpected(std::move(matched.error()));
            if (*matched) {
                auto takeCount = std::min(item->count(), *remaining);
                // Consume the matched slot's live stack; another slot may share this item.
                if (item->consume(takeCount)) {
                    *remaining -= takeCount;
                    if (!*remaining)
                        remaining.reset();
                }
            }
            return {};
        });
}

enum class CodexListShape { Legacy, Summary };

template <CodexListShape shape>
struct CodexLuaList {
    List<CodexEntry> entries;
};

template <CodexListShape shape>
struct LuaConverter<CodexLuaList<shape>> {
    [[nodiscard]] static std::expected<void, StarException> from(LuaStack stack,
                                                                 CodexLuaList<shape> const& list) {
        constexpr bool LEGACY = shape == CodexListShape::Legacy;
        auto const size = list.entries.size();
        if (!std::in_range<int>(size))
            return std::unexpected(LuaException("Too many entries for a Lua codex list"));
        auto array = stack.create_table(static_cast<int>(size), 0);
        if (!array)
            return std::unexpected(std::move(array.error()));
        // The legacy JsonArray/JsonObject export tracks nil assignments and preserves
        // array identity even when empty. Summary tables have always been plain.
        if constexpr (LEGACY) {
            if (auto result = array->set_json_metatable(Json::Type::Array); !result)
                return result;
        }
        LuaInt index = 0;
        for (auto const& [codex, read] : list.entries) {
            auto row = stack.create_table(0, LEGACY ? 2 : 5);
            if (!row)
                return std::unexpected(std::move(row.error()));
            if (auto result = row->raw_set("id", codex->id()); !result)
                return result;
            if (auto result = row->raw_set("read", read); !result)
                return result;
            if constexpr (LEGACY) {
                if (auto result = row->set_json_metatable(Json::Type::Object); !result)
                    return result;
            } else {
                if (auto result = row->raw_set("title", codex->title()); !result)
                    return result;
                if (auto result = row->raw_set("icon", codex->icon()); !result)
                    return result;
                if (auto result = row->raw_set("species", codex->species()); !result)
                    return result;
            }
            if (auto result = array->raw_set(++index, *row); !result)
                return result;
            stack.pop();
        }
        return {};
    }
};

struct TechLuaList {
    StringSet const& names;
};

template <>
struct LuaConverter<TechLuaList> {
    [[nodiscard]] static std::expected<void, StarException> from(LuaStack stack,
                                                                 TechLuaList const& list) {
        return stack.push_array(list.names);
    }
};

struct QuestDialogPriority {
    LuaStackValue array;
};

template <>
struct LuaConverter<QuestDialogPriority> {
    [[nodiscard]] static std::expected<std::optional<QuestDialogPriority>, StarException>
    to(LuaStackValue value) {
        if (!value.is<LuaTable>())
            return std::nullopt;
        // This synchronous callback reads the argument in place without retaining a Lua table handle.
        return std::optional{QuestDialogPriority{value}};
    }
};

static std::expected<PlayerBusyState, StarException> busy_indicator(String const& name) {
    auto state = enum_value<PLAYER_BUSY_STATE_NAMES>(name);
    if (state && *state == PlayerBusyState::None)
        return std::unexpected(LuaException("Expected a 'menu' or 'chatting' indicator"));
    return state;
}

static bool control_name_matches(std::string_view value, std::string_view lowerName) {
    return std::ranges::equal(value, lowerName, {}, [](char byte) {
        return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte + ('a' - 'A')) : byte;
    });
}

std::expected<LuaCallbacks, StarException> lua_bindings::make_player_callbacks(Root& root,
                                                                               Player& player) {
    LuaCallbacks callbacks;

    if (auto registered =
            callbacks.register_callback("inWorld", [&player] { return player.in_world(); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("save",
                                        [&player]() -> std::expected<Json, StarException> {
                                            return player.disk_store();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("load",
                                   [&player](
                                       Json const& data) -> std::expected<void, StarException> {
                                       auto saved = player.disk_store();
                                       if (!saved)
                                           return std::unexpected(std::move(saved.error()));
                                       auto loaded = player.disk_load(data);
                                       if (loaded)
                                           return {};
                                       auto rollback = player.disk_load(*saved);
                                       if (!rollback)
                                           return std::unexpected(loaded.error().with_context(
                                               Star::
                                                   format("Player load failed; restoring saved "
                                                          "player state also failed: {}",
                                                          Star::print_exception(ExceptionDiagnostic(
                                                                                    rollback
                                                                                        .error()),
                                                                                true))));
                                       return std::unexpected(std::move(loaded.error()));
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("effectsAnimator",
                                        [&player]() -> std::expected<LuaCallbacks, StarException> {
                                            return lua_bindings::make_networked_animator_callbacks(
                                                *player.effects_animator());
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("busyState",
                                        [&player] {
                                            return enum_name<PLAYER_BUSY_STATE_NAMES>(
                                                       player.busy_state())
                                                .transform([](auto name) { return String(name); });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("busyStates",
                                        [&player]() -> std::expected<JsonArray, StarException> {
                                            // Keep the array marker even when no state is active.
                                            JsonArray names;
                                            for (auto state : {PlayerBusyState::Menu,
                                                               PlayerBusyState::Chatting}) {
                                                if (!player.busy_state_active(state))
                                                    continue;
                                                auto name =
                                                    enum_name<PLAYER_BUSY_STATE_NAMES>(state);
                                                if (!name)
                                                    return std::unexpected(std::move(name.error()));
                                                names.emplace_back(String(*name));
                                            }
                                            return names;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("busyIndicatorHidden",
                                        [&player](String const& name) {
                                            return busy_indicator(name).transform(
                                                [&player](auto state) {
                                                    return player.busy_indicator_hidden(state);
                                                });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setBusyIndicatorHidden",
                                        [&player](String const& name, bool hidden) {
                                            return busy_indicator(name).and_then([&](auto state) {
                                                return player.set_busy_indicator_hidden(state,
                                                                                        hidden);
                                            });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("teamName", [&player] { return player.team_name(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setTeamName",
                                        [&player](std::optional<String> name) {
                                            return player.set_team_name(std::move(name));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("teamPortrait",
                                                      [&player]() -> std::optional<Json> {
                                                          auto const& portrait =
                                                              player.team_portrait();
                                                          if (portrait.is_null())
                                                              return {};
                                                          return portrait;
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setTeamPortrait",
                                                      [&player](std::optional<Json> portrait) {
                                                          return player.set_team_portrait(
                                                              std::move(portrait).value_or(Json()));
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("teamMembers",
                                   [&player]()
                                       -> std::expected<std::optional<JsonArray>, StarException> {
                                       if (auto client = player.universe_client()) {
                                           return client->get()
                                               .team_client()
                                               ->members()
                                               .transformed(
                                                   [](TeamClient::Member const& member) -> Json {
                                                       return JsonObject{{"name", member.name},
                                                                         {"uuid",
                                                                          member.uuid.hex()},
                                                                         {"entity", member.entity},
                                                                         {"healthPercentage",
                                                                          member.healthPercentage},
                                                                         {"energyPercentage",
                                                                          member.energyPercentage}};
                                                   });
                                       }
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("humanoidIdentity",
                                        [&player]() -> std::expected<Json, StarException> {
                                            return player.humanoid()->identity().to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setHumanoidIdentity",
                                        [&player](
                                            Json const& id) -> std::expected<void, StarException> {
                                            auto identity = HumanoidIdentity::create(id);
                                            if (!identity)
                                                return std::unexpected(std::move(identity.error()));
                                            return player.set_identity(std::move(*identity));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setHumanoidParameter",
                                        [&player](String key, std::optional<Json> value)
                                            -> std::expected<void, StarException> {
                                            return player.set_humanoid_parameter(std::move(key),
                                                                                 std::move(value));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getHumanoidParameter",
                                        [&player](String key)
                                            -> std::expected<std::optional<Json>, StarException> {
                                            return player.get_humanoid_parameter(std::move(key));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setHumanoidParameters",
                                                      [&player](JsonObject parameters)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_humanoid_parameters(
                                                              std::move(parameters));
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getHumanoidParameters",
                                        [&player]() -> std::expected<JsonObject, StarException> {
                                            return player.get_humanoid_parameters();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("refreshHumanoidParameters",
                                        [&player]() -> std::expected<void, StarException> {
                                            return player.refresh_humanoid_parameters();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setDeathParticleBurst",
                                        [&player](std::optional<String> const& emitter) {
                                            player.set_death_particle_burst(emitter);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("humanoidConfig",
                                                      [&player](bool withOverrides)
                                                          -> std::expected<Json, StarException> {
                                                          return player.humanoid()->humanoid_config(
                                                              withOverrides);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("controlMovementState",
                                        [&player](std::optional<String> const& state)
                                            -> std::expected<void, StarException> {
                                            return player.control_movement_state(state);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("bodyDirectives",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().bodyDirectives.string();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setBodyDirectives",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_body_directives(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("emoteDirectives",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().emoteDirectives.string();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setEmoteDirectives",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_emote_directives(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hairGroup",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().hairGroup;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setHairGroup",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_hair_group(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("hairType",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().hairType;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setHairType",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_hair_type(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("hairDirectives",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().hairDirectives.string();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setHairDirectives",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_hair_directives(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("facialHairGroup",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().facialHairGroup;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setFacialHairGroup",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_facial_hair_group(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("facialHairType",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().facialHairType;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setFacialHairType",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_facial_hair_type(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("facialHairDirectives",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().facialHairDirectives.string();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setFacialHairDirectives",
                                        [&player](String const& str)
                                            -> std::expected<void, StarException> {
                                            return player.set_facial_hair_directives(str);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("facialMaskGroup",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().facialMaskGroup;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setFacialMaskGroup",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_facial_mask_group(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("facialMaskType",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().facialMaskType;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setFacialMaskType",
                                                      [&player](String const& str)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_facial_mask_type(str);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("facialMaskDirectives",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.identity().facialMaskDirectives.string();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setFacialMaskDirectives",
                                        [&player](String const& str)
                                            -> std::expected<void, StarException> {
                                            return player.set_facial_mask_directives(str);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("hair",
                                   [&player]()
                                       -> std::expected<
                                           decltype(lua_tuple_return(String(), String(), String())),
                                           StarException> {
                                       HumanoidIdentity const& identity = player.identity();
                                       return lua_tuple_return(identity.hairGroup,
                                                               identity.hairType,
                                                               identity.hairDirectives.string());
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("facialHair",
                                   [&player]()
                                       -> std::expected<
                                           decltype(lua_tuple_return(String(), String(), String())),
                                           StarException> {
                                       HumanoidIdentity const& identity = player.identity();
                                       return lua_tuple_return(identity.facialHairGroup,
                                                               identity.facialHairType,
                                                               identity.facialHairDirectives
                                                                   .string());
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("facialMask",
                                   [&player]()
                                       -> std::expected<
                                           decltype(lua_tuple_return(String(), String(), String())),
                                           StarException> {
                                       HumanoidIdentity const& identity = player.identity();
                                       return lua_tuple_return(identity.facialMaskGroup,
                                                               identity.facialMaskType,
                                                               identity.facialMaskDirectives
                                                                   .string());
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setFacialHair",
                                   [&player](std::optional<String> const& group,
                                             std::optional<String> const& type,
                                             std::optional<String> const& directives)
                                       -> std::expected<void, StarException> {
                                       if (group && type && directives)
                                           return player.set_facial_hair(*group, *type,
                                                                         *directives);
                                       if (group) {
                                           auto changed = player.set_facial_hair_group(*group);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       if (type) {
                                           auto changed = player.set_facial_hair_type(*type);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       if (directives) {
                                           auto changed =
                                               player.set_facial_hair_directives(*directives);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setFacialMask",
                                   [&player](std::optional<String> const& group,
                                             std::optional<String> const& type,
                                             std::optional<String> const& directives)
                                       -> std::expected<void, StarException> {
                                       if (group && type && directives)
                                           return player.set_facial_mask(*group, *type,
                                                                         *directives);
                                       if (group) {
                                           auto changed = player.set_facial_mask_group(*group);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       if (type) {
                                           auto changed = player.set_facial_mask_type(*type);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       if (directives) {
                                           auto changed =
                                               player.set_facial_mask_directives(*directives);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setHair",
                                   [&player](std::optional<String> const& group,
                                             std::optional<String> const& type,
                                             std::optional<String> const& directives)
                                       -> std::expected<void, StarException> {
                                       if (group && type && directives)
                                           return player.set_hair(*group, *type, *directives);
                                       if (group) {
                                           auto changed = player.set_hair_group(*group);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       if (type) {
                                           auto changed = player.set_hair_type(*type);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       if (directives) {
                                           auto changed = player.set_hair_directives(*directives);
                                           if (!changed)
                                               return std::unexpected(std::move(changed.error()));
                                       }
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("description",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.description();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setDescription",
                                                      [&player](String const& description)
                                                          -> std::expected<void, StarException> {
                                                          player.set_description(description);
                                                          return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("name",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.name();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setName",
                                                      [&player](String const& name)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_name(name);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("nametag",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.nametag();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setNametag",
                                        [&player](std::optional<String> const& nametag)
                                            -> std::expected<void, StarException> {
                                            return player.set_nametag(nametag);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("species",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.species();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setSpecies",
                                                      [&player](String const& species)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_species(species);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("imagePath",
                                        [&player]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            return player.identity().imagePath;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setImagePath",
                                        [&player](std::optional<String> const& imagePath)
                                            -> std::expected<void, StarException> {
                                            return player.set_image_path(imagePath);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("gender",
                                        [&player]() -> std::expected<String, StarException> {
                                            auto value = enum_name<GENDER_NAMES>(player.gender());
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            return String(*value);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setGender",
                                        [&player](String const& gender)
                                            -> std::expected<void, StarException> {
                                            auto value = enum_value<GENDER_NAMES>(gender);
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            return player.set_gender(*value);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("personality",
                                        [&player]() -> std::expected<Json, StarException> {
                                            return json_from_personality(
                                                player.identity().personality);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setPersonality",
                                        [&player](Json const& personalityConfig)
                                            -> std::expected<void, StarException> {
                                            Personality personality = player.identity().personality;
                                            auto parsed =
                                                parse_personality(personality, personalityConfig);
                                            if (!parsed)
                                                return std::unexpected(std::move(parsed.error()));
                                            return player.set_personality(personality);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("favoriteColor",
                                        [&player]() -> std::expected<Color, StarException> {
                                            return player.favorite_color();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setFavoriteColor",
                                                      [&player](Color color)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_favorite_color(color);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("mode",
                                        [&player]() -> std::expected<String, StarException> {
                                            auto value =
                                                enum_name<PLAYER_MODE_NAMES>(player.mode_type());
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            return String(*value);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("hungerEnabled",
                                        [&player]() { return player.mode_config().hunger; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("lastDamagedTarget",
                                                      [&player]() -> std::optional<EntityId> {
                                                          auto id = player.last_damaged_target();
                                                          return id == NULL_ENTITY_ID
                                                                     ? std::nullopt
                                                                     : std::optional<EntityId>(id);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("timeSinceLastGaveDamage",
                                        [&player]() {
                                            return player.time_since_last_gave_damage();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("position", [&player]() { return player.position(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setMode",
                                        [&player](String const& modeName)
                                            -> std::expected<void, StarException> {
                                            auto value = enum_value<PLAYER_MODE_NAMES>(modeName);
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            return player.set_mode_type(*value);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("interactRadius",
                                        [&player]() -> std::expected<float, StarException> {
                                            return player.interact_radius();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setInteractRadius",
                                                      [&player](float radius)
                                                          -> std::expected<void, StarException> {
                                                          player.set_interact_radius(radius);
                                                          return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setRenderLayer",
                                        [&player](std::optional<String> const& layer)
                                            -> std::expected<void, StarException> {
                                            if (layer) {
                                                auto parsed = parse_render_layer(*layer);
                                                if (!parsed)
                                                    return std::unexpected(
                                                        std::move(parsed.error()));
                                                return player.set_render_layer(*parsed);
                                            }
                                            return player.set_render_layer({});
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("actionBarGroup",
                                        [&player] {
                                            auto inventory = player.inventory();
                                            return lua_tuple_return(inventory->custom_bar_group() +
                                                                        1,
                                                                    inventory->custom_bar_groups());
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setActionBarGroup",
                                        [&player](std::int64_t group)
                                            -> std::expected<void, StarException> {
                                            if (group < 1)
                                                return std::unexpected(
                                                    StarException("Action bar group out of range"));
                                            return player.inventory()->set_custom_bar_group(
                                                static_cast<std::uint64_t>(group - 1));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("selectedActionBarSlot",
                                   [&player](LuaEngine& engine)
                                       -> std::expected<std::optional<LuaValue>, StarException> {
                                       auto location =
                                           player.inventory()->selected_action_bar_location();
                                       if (std::holds_alternative<CustomBarIndex>(location)) {
                                           auto value = engine.lua_from<int>(
                                               std::get<CustomBarIndex>(location) + 1);
                                           if (!value)
                                               return std::unexpected(std::move(value.error()));
                                           return std::optional<LuaValue>(std::move(*value));
                                       }
                                       if (std::holds_alternative<EssentialItem>(location)) {
                                           auto name = enum_name<ESSENTIAL_ITEM_NAMES>(
                                               std::get<EssentialItem>(location));
                                           if (!name)
                                               return std::unexpected(std::move(name.error()));
                                           auto value = engine.lua_from<std::string_view>(*name);
                                           if (!value)
                                               return std::unexpected(std::move(value.error()));
                                           return std::optional<LuaValue>(std::move(*value));
                                       }
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setSelectedActionBarSlot",
                                   [&player](
                                       std::variant<std::monostate, std::int64_t, String> const&
                                           slot) -> std::expected<void, StarException> {
                                       auto inventory = player.inventory();
                                       if (std::holds_alternative<std::monostate>(slot))
                                           return inventory->select_action_bar_location({});
                                       if (auto number = std::get_if<std::int64_t>(&slot)) {
                                           auto index = lua_action_bar_index(*inventory, *number);
                                           if (!index)
                                               return std::unexpected(std::move(index.error()));
                                           return inventory->select_action_bar_location(*index);
                                       }
                                       auto item =
                                           enum_value<ESSENTIAL_ITEM_NAMES>(std::get<String>(slot));
                                       if (!item)
                                           return std::unexpected(std::move(item.error()));
                                       return inventory->select_action_bar_location(*item);
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("actionBarSlotLink",
                                        [&player](std::int64_t slot, String const& handName)
                                            -> std::expected<std::optional<InventorySlot>,
                                                             StarException> {
                                            auto inventory = player.inventory();
                                            auto index = lua_action_bar_index(*inventory, slot);
                                            if (!index)
                                                return std::unexpected(std::move(index.error()));
                                            if (handName == "primary")
                                                return inventory->custom_bar_primary_slot(*index);
                                            if (handName == "alt")
                                                return inventory->custom_bar_secondary_slot(*index);
                                            return std::unexpected(
                                                StarException::format("Unknown tool hand {}",
                                                                      handName));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setActionBarSlotLink",
                                   [&player](std::int64_t slot, String const& handName,
                                             std::optional<InventorySlot> inventorySlot)
                                       -> std::expected<void, StarException> {
                                       auto inventory = player.inventory();
                                       auto index = lua_action_bar_index(*inventory, slot);
                                       if (!index)
                                           return std::unexpected(std::move(index.error()));
                                       if (inventorySlot && !inventory->slot_valid(*inventorySlot))
                                           return std::unexpected(
                                               StarException("Inventory slot out of range"));
                                       if (handName == "primary")
                                           return inventory
                                               ->set_custom_bar_primary_slot(*index,
                                                                             std::move(
                                                                                 inventorySlot));
                                       if (handName == "alt")
                                           return inventory
                                               ->set_custom_bar_secondary_slot(*index,
                                                                               std::move(
                                                                                   inventorySlot));
                                       return std::unexpected(
                                           StarException::format("Unknown tool hand {}", handName));
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    struct ActionBarViewCache {
        std::weak_ptr<PlayerInventory const> inventory;
        List<std::shared_ptr<Item>> items;
        List<unsigned> flags;
        SelectedActionBarLocation selection;
        unsigned group = 0;
        std::uint64_t revision = 0;
    };
    if (auto registered =
            callbacks
                .register_callback("actionBarView",
                                   [&player,
                                    cache = ActionBarViewCache{}](LuaEngine& engine,
                                                                  std::optional<std::uint64_t>
                                                                      knownRevision) mutable
                                       -> std::expected<std::optional<LuaTable>, StarException> {
                                       auto inventory = player.inventory();
                                       auto indexes = inventory->custom_bar_indexes();
                                       std::size_t size = indexes * 2 + ESSENTIAL_ITEM_COUNT + 1;
                                       bool rebound = cache.inventory.owner_before(inventory) ||
                                                      inventory.owner_before(cache.inventory);
                                       bool changed =
                                           rebound || cache.items.size() != size ||
                                           cache.selection !=
                                               inventory->selected_action_bar_location() ||
                                           cache.group != inventory->custom_bar_group();
                                       if (rebound)
                                           cache.inventory = inventory;
                                       cache.items.resize(size);
                                       cache.flags.resize(size);
                                       auto remember = [&](std::size_t i,
                                                           std::shared_ptr<Item> item) {
                                           unsigned flags =
                                               item
                                                   ? (item->two_handed() ? 1u : 0u) |
                                                         (item->has_secondary_drawables() ? 2u : 0u)
                                                   : 0u;
                                           changed = changed || cache.items[i] != item ||
                                                     cache.flags[i] != flags;
                                           cache.items[i] = std::move(item);
                                           cache.flags[i] = flags;
                                       };
                                       for (std::size_t i = 0; i < indexes; ++i) {
                                           auto primary = inventory->custom_bar_primary_slot(i);
                                           if (!primary)
                                               return std::unexpected(std::move(primary.error()));
                                           auto secondary = inventory->custom_bar_secondary_slot(i);
                                           if (!secondary)
                                               return std::unexpected(std::move(secondary.error()));
                                           auto first = *primary
                                                            ? inventory->items_at(**primary)
                                                            : std::expected<std::shared_ptr<Item>,
                                                                            StarException>(
                                                                  std::shared_ptr<Item>{});
                                           if (!first)
                                               return std::unexpected(std::move(first.error()));
                                           auto second = *secondary
                                                             ? inventory->items_at(**secondary)
                                                             : std::expected<std::shared_ptr<Item>,
                                                                             StarException>(
                                                                   std::shared_ptr<Item>{});
                                           if (!second)
                                               return std::unexpected(std::move(second.error()));
                                           remember(i * 2, std::move(*first));
                                           remember(i * 2 + 1, std::move(*second));
                                       }
                                       for (unsigned i = 0; i < ESSENTIAL_ITEM_COUNT; ++i)
                                           remember(indexes * 2 + i,
                                                    inventory->essential_item(
                                                        static_cast<EssentialItem>(i)));
                                       remember(size - 1, inventory->swap_slot_item());
                                       cache.selection = inventory->selected_action_bar_location();
                                       cache.group = inventory->custom_bar_group();
                                       // Context rebinding must not reuse a token still held by a session pane.
                                       static std::atomic<std::uint64_t> nextRevision{0};
                                       if (changed || !cache.revision)
                                           cache.revision =
                                               nextRevision.fetch_add(1,
                                                                      std::memory_order_relaxed) +
                                               1;
                                       if (knownRevision && *knownRevision == cache.revision)
                                           return {};
                                       auto view = engine.create_table(0, 7);
                                       if (!view)
                                           return std::unexpected(std::move(view.error()));
                                       auto put = [&](std::string_view name, auto value) {
                                           return view->set(name, std::move(value));
                                       };
                                       if (auto r = put("revision", cache.revision); !r)
                                           return std::unexpected(std::move(r.error()));
                                       if (auto r = put("indexes", indexes); !r)
                                           return std::unexpected(std::move(r.error()));
                                       if (auto r = put("groups", inventory->custom_bar_groups());
                                           !r)
                                           return std::unexpected(std::move(r.error()));
                                       if (auto r = put("group", cache.group + 1); !r)
                                           return std::unexpected(std::move(r.error()));
                                       if (auto index =
                                               std::get_if<CustomBarIndex>(&cache.selection)) {
                                           if (auto r = put("selected", *index + 1); !r)
                                               return std::unexpected(std::move(r.error()));
                                       } else if (auto essential = std::get_if<EssentialItem>(
                                                      &cache.selection)) {
                                           auto name = enum_name<ESSENTIAL_ITEM_NAMES>(*essential);
                                           if (!name)
                                               return std::unexpected(std::move(name.error()));
                                           if (auto r = put("selected", *name); !r)
                                               return std::unexpected(std::move(r.error()));
                                       }
                                       auto items = engine.create_table(static_cast<int>(size), 0);
                                       if (!items)
                                           return std::unexpected(std::move(items.error()));
                                       for (std::size_t i = 0; i < size; ++i) {
                                           auto entry = engine.create_table(0, 4);
                                           if (!entry)
                                               return std::unexpected(std::move(entry.error()));
                                           if (auto const& item = cache.items[i]) {
                                               auto handle = engine.create_userdata(item);
                                               if (!handle)
                                                   return std::unexpected(
                                                       std::move(handle.error()));
                                               if (auto r =
                                                       entry->set("handle", std::move(*handle));
                                                   !r)
                                                   return std::unexpected(std::move(r.error()));
                                               std::size_t identity = 0;
                                               while (cache.items[identity] != item)
                                                   ++identity;
                                               if (auto r = entry->set("identity", identity + 1);
                                                   !r)
                                                   return std::unexpected(std::move(r.error()));
                                           }
                                           if (auto r = entry->set("twoHanded",
                                                                   (cache.flags[i] & 1) != 0);
                                               !r)
                                               return std::unexpected(std::move(r.error()));
                                           if (auto r = entry->set("secondaryDrawables",
                                                                   (cache.flags[i] & 2) != 0);
                                               !r)
                                               return std::unexpected(std::move(r.error()));
                                           if (auto r = items->set(i + 1, std::move(*entry)); !r)
                                               return std::unexpected(std::move(r.error()));
                                       }
                                       if (auto r = put("items", std::move(*items)); !r)
                                           return std::unexpected(std::move(r.error()));
                                       return std::optional<LuaTable>(std::move(*view));
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("linkActionBarSwap",
                                        [&player](std::int64_t slot, bool primary)
                                            -> std::expected<void, StarException> {
                                            auto inventory = player.inventory();
                                            auto index = lua_action_bar_index(*inventory, slot);
                                            if (!index)
                                                return std::unexpected(std::move(index.error()));
                                            return inventory->link_custom_bar_swap(*index, primary);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("clearActionBarLink",
                                        [&player](std::int64_t slot, bool primary)
                                            -> std::expected<void, StarException> {
                                            auto inventory = player.inventory();
                                            auto index = lua_action_bar_index(*inventory, slot);
                                            if (!index)
                                                return std::unexpected(std::move(index.error()));
                                            return inventory->clear_custom_bar_link(*index,
                                                                                    primary);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("itemBagSize",
                                   [&player](String const& bagName)
                                       -> std::expected<std::optional<unsigned>, StarException> {
                                       if (auto bag = player.inventory()->bag_contents(bagName))
                                           return static_cast<unsigned>(bag->size());
                                       else
                                           return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    auto makeItem = [&content = root.content()](
                        Json const& item) -> std::expected<std::shared_ptr<Item>, StarException> {
        auto binding = content.pin();
        auto database = binding.snapshot().get<ItemDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto descriptor = ItemDescriptor::create(item);
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        return (*database)->item(*descriptor);
    };
    if (auto registered =
            callbacks.register_callback("itemAllowedInBag",
                                        [makeItem, &player](String const& bagName, Json const& item)
                                            -> std::expected<bool, StarException> {
                                            auto inventory = player.inventory();
                                            if (!inventory->bag_contents(bagName))
                                                return false;
                                            auto created = makeItem(item);
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            return inventory->item_allowed_in_bag(*created,
                                                                                  bagName);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("item",
                                        [&player](InventorySlot const& slot)
                                            -> std::expected<std::optional<Json>, StarException> {
                                            if (!player.inventory()->slot_valid(slot))
                                                return {};
                                            auto item = player.inventory()->items_at(slot);
                                            if (!item)
                                                return std::unexpected(std::move(item.error()));
                                            if (!*item)
                                                return {};
                                            return item_safe_descriptor(*item).to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setItem",
                                        [makeItem, &player](InventorySlot const& slot,
                                                            Json const& item)
                                            -> std::expected<void, StarException> {
                                            if (!player.inventory()->slot_valid(slot))
                                                return {};
                                            auto created = makeItem(item);
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            auto changed =
                                                player.inventory()->set_item(slot, *created);
                                            if (!changed)
                                                return std::unexpected(std::move(changed.error()));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setDamageTeam",
                                        [&player](String const& typeName,
                                                  std::optional<std::uint16_t> teamNumber)
                                            -> std::expected<void, StarException> {
                                            auto type = enum_value<TEAM_TYPE_NAMES>(typeName);
                                            if (!type)
                                                return std::unexpected(std::move(type.error()));
                                            player.set_team(
                                                EntityDamageTeam(*type, teamNumber.value_or(0)));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("say",
                                                      [&player](String const& message)
                                                          -> std::expected<void, StarException> {
                                                          return player.add_chat_message(message);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("emote",
                                        [&player](String const& emote,
                                                  std::optional<float> cooldown)
                                            -> std::expected<void, StarException> {
                                            auto value = enum_value<HUMANOID_EMOTE_NAMES>(emote);
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            player.add_emote(*value, cooldown);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("currentEmote",
                                   [&player]() -> std::expected<decltype(lua_tuple_return(String(),
                                                                                          float())),
                                                                StarException> {
                                       auto emote = player.current_emote();
                                       auto name = enum_name<HUMANOID_EMOTE_NAMES>(emote.first);
                                       if (!name)
                                           return std::unexpected(std::move(name.error()));
                                       return lua_tuple_return(String(*name), emote.second);
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("dance",
                                                      [&player](std::optional<String> const& dance)
                                                          -> std::expected<void, StarException> {
                                                          return player.set_dance(dance);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("currentState",
                                        [&player]() -> std::expected<String, StarException> {
                                            auto value = enum_name<Player::STATE_NAMES>(
                                                player.current_state());
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            return String(*value);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("aimPosition",
                                        [&player]() -> std::expected<Vec2F, StarException> {
                                            return player.aim_position();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("controlAimPosition",
                                        [&player](Vec2F const& position) { player.aim(position); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("controlShifting",
                                        [&player](std::optional<bool> shifting) {
                                            player.set_shifting(shifting.value_or(false));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("controlTrigger",
                                                      [&player](std::optional<bool> pressed) {
                                                          if (pressed.value_or(false))
                                                              player.begin_trigger();
                                                          else
                                                              player.end_trigger();
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("controlFire",
                                        [&player](std::optional<String> const& mode)
                                            -> std::expected<void, StarException> {
                                            if (!mode) {
                                                player.end_primary_fire();
                                                player.end_alt_fire();
                                                return {};
                                            }
                                            auto name = mode->utf8();
                                            if (control_name_matches(name, "primary") ||
                                                control_name_matches(name, "beginprimary"))
                                                player.begin_primary_fire();
                                            else if (control_name_matches(name, "endprimary"))
                                                player.end_primary_fire();
                                            else if (control_name_matches(name, "alt") ||
                                                     control_name_matches(name, "beginalt"))
                                                player.begin_alt_fire();
                                            else if (control_name_matches(name, "endalt"))
                                                player.end_alt_fire();
                                            else
                                                return std::unexpected(
                                                    LuaException::
                                                        format("Unknown player fire control '{}'",
                                                               *mode));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("controlAction",
                                   [&player](std::optional<String> const& action)
                                       -> std::expected<void, StarException> {
                                       if (!action)
                                           return {};
                                       constexpr std::pair<std::string_view, void (Player::*)()>
                                           ACTIONS[] = {
                                               {"left", &Player::move_left},
                                               {"right", &Player::move_right},
                                               {"up", &Player::move_up},
                                               {"down", &Player::move_down},
                                               {"jump", &Player::jump},
                                               {"begintrigger", &Player::begin_trigger},
                                               {"endtrigger", &Player::end_trigger},
                                               {"beginprimaryfire", &Player::begin_primary_fire},
                                               {"endprimaryfire", &Player::end_primary_fire},
                                               {"beginaltfire", &Player::begin_alt_fire},
                                               {"endaltfire", &Player::end_alt_fire},
                                       };
                                       auto name = action->utf8();
                                       for (auto const& [key, invoke] : ACTIONS) {
                                           if (control_name_matches(name, key)) {
                                               (player.*invoke)();
                                               return {};
                                           }
                                       }
                                       if (control_name_matches(name, "shift"))
                                           player.set_shifting(true);
                                       else if (control_name_matches(name, "unshift"))
                                           player.set_shifting(false);
                                       else if (control_name_matches(name, "special1"))
                                           return player.special(1);
                                       else if (control_name_matches(name, "special2"))
                                           return player.special(2);
                                       else if (control_name_matches(name, "special3"))
                                           return player.special(3);
                                       else if (control_name_matches(name, "dropitem"))
                                           return player.drop_item();
                                       else
                                           return std::unexpected(
                                               LuaException::
                                                   format("Unknown player control action '{}'",
                                                          *action));
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("id",
                                        [&player]() -> std::expected<EntityId, StarException> {
                                            return player.entity_id();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("uniqueId",
                                        [&player]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            return player.unique_id();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("isAdmin",
                                        [&player]() -> std::expected<bool, StarException> {
                                            return player.is_admin();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("interact",
                                        [&player](String const& type, Json configData,
                                                  std::optional<EntityId> sourceEntityId)
                                            -> std::expected<void, StarException> {
                                            auto action =
                                                InteractAction::create(type,
                                                                       sourceEntityId.value_or(
                                                                           NULL_ENTITY_ID),
                                                                       std::move(configData));
                                            if (!action)
                                                return std::unexpected(std::move(action.error()));
                                            if (!sourceEntityId &&
                                                action->type == InteractActionType::Message)
                                                action->entityId = player.entity_id();
                                            return player.interact(std::move(*action));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("shipUpgrades",
                                        [&player]() -> std::expected<Json, StarException> {
                                            return player.ship_upgrades().to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("upgradeShip",
                                        [&player](
                                            Json upgrades) -> std::expected<void, StarException> {
                                            return player.apply_ship_upgrades(std::move(upgrades));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setUniverseFlag",
                                        [&player](
                                            String flagName) -> std::expected<void, StarException> {
                                            auto invoked = player.client_context()
                                                               ->rpc_interface()
                                                               ->invoke_remote("universe.setFlag",
                                                                               std::move(flagName));
                                            if (!invoked)
                                                return std::unexpected(std::move(invoked.error()));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("giveBlueprint",
                                        [&player](Json const& item)
                                            -> std::expected<void, StarException> {
                                            auto descriptor = ItemDescriptor::create(item);
                                            if (!descriptor)
                                                return std::unexpected(
                                                    std::move(descriptor.error()));
                                            auto given = player.add_blueprint(*descriptor);
                                            if (!given)
                                                return std::unexpected(std::move(given.error()));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("blueprintKnown",
                                        [&player](Json const& item)
                                            -> std::expected<bool, StarException> {
                                            auto descriptor = ItemDescriptor::create(item);
                                            if (!descriptor)
                                                return std::unexpected(
                                                    std::move(descriptor.error()));
                                            return player.blueprint_known(*descriptor);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback(
            "availableRecipes",
            [&content = root.content(), &player](
                std::optional<StringSet> const& filter) -> std::expected<JsonArray, StarException> {
                auto binding = content.pin();
                auto database = binding.snapshot().get<ItemDatabase>();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto inventory = player.inventory();
                auto items = inventory->available_items();
                if (!items)
                    return std::unexpected(std::move(items.error()));
                auto recipes =
                    (*database)->recipes_from_bag_contents(*items,
                                                           inventory->available_currencies(),
                                                           filter.value_or(StringSet{}));
                JsonArray result;
                result.reserve(recipes.size());
                for (auto const& recipe : recipes) {
                    auto json = recipe.to_json();
                    if (!json)
                        return std::unexpected(std::move(json.error()));
                    result.push_back(std::move(*json));
                }
                return result;
            });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("makeTechAvailable",
                                                      [&player](String const& tech)
                                                          -> std::expected<void, StarException> {
                                                          player.techs().make_available(tech);
                                                          return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("makeTechUnavailable",
                                                      [&player](String const& tech)
                                                          -> std::expected<void, StarException> {
                                                          player.techs().make_unavailable(tech);
                                                          return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("enableTech",
                                                      [&player](String const& tech)
                                                          -> std::expected<void, StarException> {
                                                          return player.techs().enable(tech);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("equipTech",
                                                      [&root, &player](String const& tech)
                                                          -> std::expected<void, StarException> {
                                                          return player.techs().equip(root, tech);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("unequipTech",
                                                      [&player](String const& tech)
                                                          -> std::expected<void, StarException> {
                                                          player.techs().unequip(tech);
                                                          return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("availableTechs",
                                        [&player] {
                                            return TechLuaList{player.techs().available_techs()};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("enabledTechs",
                                        [&player] {
                                            return TechLuaList{player.techs().enabled_techs()};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("equippedTech",
                                        [&player](String const& typeName)
                                            -> std::expected<std::optional<std::string_view>,
                                                             StarException> {
                                            auto techType = enum_value<TECH_TYPE_NAMES>(typeName);
                                            if (!techType)
                                                return std::unexpected(std::move(techType.error()));
                                            if (auto equipped =
                                                    player.techs().equipped_tech(*techType))
                                                return std::optional<std::string_view>(
                                                    equipped->get().utf8());
                                            return std::nullopt;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("currency",
                                        [&player](String const& currencyType)
                                            -> std::expected<std::uint64_t, StarException> {
                                            return player.currency(currencyType);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("addCurrency",
                                        [&player](String const& currencyType, std::uint64_t amount)
                                            -> std::expected<void, StarException> {
                                            return player.inventory()->add_currency(currencyType,
                                                                                    amount);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("consumeCurrency",
                                        [&player](String const& currencyType, std::uint64_t amount)
                                            -> std::expected<bool, StarException> {
                                            return player.inventory()
                                                ->consume_currency(currencyType, amount);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("cleanupItems",
                                        [&player]() -> std::expected<void, StarException> {
                                            return player.inventory()->cleanup();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("giveItem",
                                                      [&player](Json const& item)
                                                          -> std::expected<void, StarException> {
                                                          auto descriptor =
                                                              ItemDescriptor::create(item);
                                                          if (!descriptor)
                                                              return std::unexpected(
                                                                  std::move(descriptor.error()));
                                                          return player.give_item(*descriptor);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("giveEssentialItem",
                                        [makeItem, &player](String const& slotName,
                                                            Json const& item)
                                            -> std::expected<void, StarException> {
                                            auto slot = enum_value<ESSENTIAL_ITEM_NAMES>(slotName);
                                            if (!slot)
                                                return std::unexpected(std::move(slot.error()));
                                            auto created = makeItem(item);
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            player.inventory()->set_essential_item(*slot, *created);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("essentialItem",
                                        [&player](String const& slotName)
                                            -> std::expected<Json, StarException> {
                                            auto slot = enum_value<ESSENTIAL_ITEM_NAMES>(slotName);
                                            if (!slot)
                                                return std::unexpected(std::move(slot.error()));
                                            return item_safe_descriptor(
                                                       player.inventory()->essential_item(*slot))
                                                .to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("removeEssentialItem",
                                        [&player](String const& slotName)
                                            -> std::expected<void, StarException> {
                                            auto slot = enum_value<ESSENTIAL_ITEM_NAMES>(slotName);
                                            if (!slot)
                                                return std::unexpected(std::move(slot.error()));
                                            player.inventory()->set_essential_item(*slot, {});
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setEquippedItem",
                                        [makeItem, &player](String const& slotName,
                                                            Json const& item)
                                            -> std::expected<void, StarException> {
                                            auto slot = enum_value<EQUIPMENT_SLOT_NAMES>(slotName);
                                            if (!slot)
                                                return std::unexpected(std::move(slot.error()));
                                            auto created = makeItem(item);
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            auto changed =
                                                player.inventory()->set_item(InventorySlot(*slot),
                                                                             *created);
                                            if (!changed)
                                                return std::unexpected(std::move(changed.error()));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("equippedItem",
                                        [&player](String const& slotName)
                                            -> std::expected<Json, StarException> {
                                            auto slot = enum_value<EQUIPMENT_SLOT_NAMES>(slotName);
                                            if (!slot)
                                                return std::unexpected(std::move(slot.error()));
                                            auto item =
                                                player.inventory()->items_at(InventorySlot(*slot));
                                            if (!item)
                                                return std::unexpected(std::move(item.error()));
                                            if (*item)
                                                return (*item)->descriptor().to_json();
                                            return Json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("armorVisible",
                                        [&player](String const& slotName)
                                            -> std::expected<std::optional<bool>, StarException> {
                                            auto slot =
                                                maybe_enum_value<EQUIPMENT_SLOT_NAMES>(slotName);
                                            if (!slot)
                                                return std::unexpected(std::move(slot.error()));
                                            if (*slot)
                                                return player.inventory()->equipment_visibility(
                                                    **slot);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setArmorVisible",
                                   [&player](String const& slotName,
                                             bool visible) -> std::expected<bool, StarException> {
                                       auto slot = maybe_enum_value<EQUIPMENT_SLOT_NAMES>(slotName);
                                       if (!slot)
                                           return std::unexpected(std::move(slot.error()));
                                       if (*slot) {
                                           player.inventory()->set_equipment_visibility(**slot,
                                                                                        visible);
                                           return true;
                                       }
                                       return false;
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasItem",
                                        [&player](Json const& item, std::optional<bool> exactMatch)
                                            -> std::expected<bool, StarException> {
                                            auto descriptor = ItemDescriptor::create(item);
                                            if (!descriptor)
                                                return std::unexpected(
                                                    std::move(descriptor.error()));
                                            return player.has_item(*descriptor,
                                                                   exactMatch.value_or(false));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasCountOfItem",
                                        [&player](Json const& item, std::optional<bool> exactMatch)
                                            -> std::expected<std::uint64_t, StarException> {
                                            auto descriptor = ItemDescriptor::create(item);
                                            if (!descriptor)
                                                return std::unexpected(
                                                    std::move(descriptor.error()));
                                            return player.has_count_of_item(*descriptor,
                                                                            exactMatch.value_or(
                                                                                false));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("consumeItem",
                                        [&player](Json const& item,
                                                  std::optional<bool> consumePartial,
                                                  std::optional<bool> exactMatch)
                                            -> std::expected<Json, StarException> {
                                            auto descriptor = ItemDescriptor::create(item);
                                            if (!descriptor)
                                                return std::unexpected(
                                                    std::move(descriptor.error()));
                                            auto taken =
                                                player.take_item(*descriptor,
                                                                 consumePartial.value_or(false),
                                                                 exactMatch.value_or(false));
                                            if (!taken)
                                                return std::unexpected(std::move(taken.error()));
                                            return taken->to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("inventoryTags",
                                        [&player]() -> std::expected<StringMap<std::size_t>,
                                                                     StarException> {
                                            auto items = player.inventory()->all_items();
                                            if (!items)
                                                return std::unexpected(std::move(items.error()));
                                            StringMap<std::size_t> counts;
                                            for (auto const& item : *items) {
                                                auto tags = item->item_tags();
                                                if (!tags)
                                                    return std::unexpected(std::move(tags.error()));
                                                for (auto const& tag : *tags)
                                                    ++counts[tag];
                                            }
                                            return counts;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("itemsWithTag",
                                        [&player](String const& tag)
                                            -> std::expected<JsonArray, StarException> {
                                            auto inventory = player.inventory()->all_items();
                                            if (!inventory)
                                                return std::unexpected(
                                                    std::move(inventory.error()));
                                            JsonArray items;
                                            for (auto const& item : *inventory) {
                                                auto tags = item->item_tags();
                                                if (!tags)
                                                    return std::unexpected(std::move(tags.error()));
                                                for (auto const& itemTag : *tags) {
                                                    if (itemTag == tag)
                                                        items.push_back(
                                                            item->descriptor().to_json());
                                                }
                                            }
                                            return items;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("consumeTaggedItem",
                                   [&player](String const& tag, std::uint64_t count) {
                                       return consume_filtered_items(*player.inventory(), count,
                                                                     [&](Item const& item) {
                                                                         return item.has_item_tag(
                                                                             tag);
                                                                     });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasItemWithParameter",
                                        [&player](String const& parameterName,
                                                  Json const& parameterValue)
                                            -> std::expected<bool, StarException> {
                                            auto items = player.inventory()->all_items();
                                            if (!items)
                                                return std::unexpected(std::move(items.error()));
                                            for (auto const& item : *items) {
                                                auto value =
                                                    item->instance_value(parameterName, Json());
                                                if (!value)
                                                    return std::unexpected(
                                                        std::move(value.error()));
                                                if (*value == parameterValue)
                                                    return true;
                                            }
                                            return false;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback(
            "consumeItemWithParameter",
            [&player](String const& parameterName, Json const& parameterValue,
                      std::uint64_t count) {
                return consume_filtered_items(*player.inventory(), count,
                                              [&](Item const& item)
                                                  -> std::expected<bool, StarException> {
                                                  auto value =
                                                      item.instance_value(parameterName, Json());
                                                  if (!value)
                                                      return std::unexpected(
                                                          std::move(value.error()));
                                                  return *value == parameterValue;
                                              });
            });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("getItemWithParameter",
                                        [&player](String const& parameterName,
                                                  Json const& parameterValue)
                                            -> std::expected<Json, StarException> {
                                            auto items = player.inventory()->all_items();
                                            if (!items)
                                                return std::unexpected(std::move(items.error()));
                                            for (auto const& item : *items) {
                                                auto value =
                                                    item->instance_value(parameterName, Json());
                                                if (!value)
                                                    return std::unexpected(
                                                        std::move(value.error()));
                                                if (*value == parameterValue)
                                                    return item->descriptor().to_json();
                                            }
                                            return Json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("primaryHandItem",
                                   [&player]()
                                       -> std::expected<std::optional<Json>, StarException> {
                                       if (!player.primary_hand_item())
                                           return {};
                                       return player.primary_hand_item()->descriptor().to_json();
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("altHandItem",
                                        [&player]()
                                            -> std::expected<std::optional<Json>, StarException> {
                                            if (!player.alt_hand_item())
                                                return {};
                                            return player.alt_hand_item()->descriptor().to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("primaryHandItemTags",
                                        [&player]() -> std::expected<StringSet, StarException> {
                                            if (!player.primary_hand_item())
                                                return {};
                                            return player.primary_hand_item()->item_tags();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("altHandItemTags",
                                        [&player]() -> std::expected<StringSet, StarException> {
                                            if (!player.alt_hand_item())
                                                return {};
                                            return player.alt_hand_item()->item_tags();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("swapSlotItem",
                                        [&player]()
                                            -> std::expected<std::optional<Json>, StarException> {
                                            if (!player.inventory()->swap_slot_item())
                                                return {};
                                            return player.inventory()
                                                ->swap_slot_item()
                                                ->descriptor()
                                                .to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setSwapSlotItem",
                                        [makeItem, &player](Json const& item)
                                            -> std::expected<void, StarException> {
                                            auto created = makeItem(item);
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            return player.inventory()->set_swap_slot_item(*created);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("canStartQuest",
                                        [&root, &player](Json const& quest)
                                            -> std::expected<bool, StarException> {
                                            auto arc = QuestArcDescriptor::from_json(root, quest);
                                            if (!arc)
                                                return std::unexpected(std::move(arc.error()));
                                            return player.quest_manager()->can_start(*arc);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("startQuest",
                                        [&root, &player](Json const& quest,
                                                         std::optional<String> const& serverUuid,
                                                         std::optional<String> const& worldId)
                                            -> std::expected<String, StarException> {
                                            auto arc = QuestArcDescriptor::from_json(root, quest);
                                            if (!arc)
                                                return std::unexpected(std::move(arc.error()));
                                            auto created =
                                                Quest::create(root, std::move(*arc), 0, player);
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            auto followUp = std::move(*created);
                                            if (serverUuid) {
                                                auto uuid = Uuid::from_hex((*serverUuid).utf8());
                                                if (!uuid)
                                                    return std::unexpected(std::move(uuid.error()));
                                                followUp->set_server_uuid(*uuid);
                                            }
                                            if (worldId) {
                                                auto id = parse_world_id(*worldId);
                                                if (!id)
                                                    return std::unexpected(std::move(id.error()));
                                                followUp->set_world_id(*id);
                                            }
                                            auto offered = player.quest_manager()->offer(followUp);
                                            if (!offered)
                                                return std::unexpected(std::move(offered.error()));
                                            return followUp->quest_id();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("questIds",
                                        [&player]() -> std::expected<StringList, StarException> {
                                            return player.quest_manager()->quest_ids();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("serverQuestIds",
                                        [&player]() -> std::expected<StringList, StarException> {
                                            return player.quest_manager()->server_quest_ids();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("quest",
                                        [&player](String const& questId)
                                            -> std::expected<Json, StarException> {
                                            if (auto quest =
                                                    player.quest_manager()->find_quest(questId))
                                                return quest->disk_store();
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("questPortrait",
                                        [&player](String const& questId, String const& portraitName)
                                            -> std::expected<std::optional<List<Drawable>>,
                                                             StarException> {
                                            if (auto quest =
                                                    player.quest_manager()->find_quest(questId))
                                                if (auto layers = quest->portrait(portraitName))
                                                    return std::optional<List<Drawable>>(
                                                        layers->get());
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("questState",
                                        [&player](String const& questId)
                                            -> std::expected<std::optional<String>, StarException> {
                                            auto quest =
                                                player.quest_manager()->find_quest(questId);
                                            if (!quest)
                                                return {};
                                            auto state =
                                                enum_name<QUEST_STATE_NAMES>(quest->state());
                                            if (!state)
                                                return std::unexpected(std::move(state.error()));
                                            return String(*state);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("questObjectives",
                                   [&player](String const& questId)
                                       -> std::expected<std::optional<JsonArray>, StarException> {
                                       auto quest = player.quest_manager()->get_quest(questId);
                                       if (!quest)
                                           return std::unexpected(std::move(quest.error()));
                                       return (*quest)->objective_list();
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("callQuest",
                                   [&player](String const& questId, String const& func,
                                             LuaVariadic<LuaValue> const& args)
                                       -> std::expected<std::optional<LuaValue>, StarException> {
                                       if (auto quest = player.quest_manager()->find_quest(questId))
                                           return quest->call_script(func, args);
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasQuest",
                                        [&player](String const& questId)
                                            -> std::expected<bool, StarException> {
                                            return player.quest_manager()->has_quest(questId);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasAcceptedQuest",
                                        [&player](String const& questId)
                                            -> std::expected<bool, StarException> {
                                            return player.quest_manager()->has_accepted_quest(
                                                questId);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasActiveQuest",
                                        [&player](String const& questId)
                                            -> std::expected<bool, StarException> {
                                            return player.quest_manager()->is_active(questId);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasCompletedQuest",
                                        [&player](String const& questId)
                                            -> std::expected<bool, StarException> {
                                            return player.quest_manager()->has_completed(questId);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("trackedQuestId",
                                        [&player]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            return player.quest_manager()->tracked_quest_id();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setTrackedQuest",
                                        [&player](String const& questId)
                                            -> std::expected<void, StarException> {
                                            if (!player.quest_manager()->is_current(questId))
                                                player.quest_manager()->set_as_tracked(questId);
                                            else
                                                player.quest_manager()->set_as_tracked({});
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("canTurnInQuest",
                                        [&player](String const& questId)
                                            -> std::expected<bool, StarException> {
                                            return player.quest_manager()->can_turn_in(questId);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("currentQuestId",
                                        [&player]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            return player.quest_manager()->tracked_quest_id();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("currentQuest",
                                        [&player]() -> std::expected<Json, StarException> {
                                            if (auto quest =
                                                    player.quest_manager()->current_quest())
                                                return quest->disk_store();
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("currentQuestView",
                                        [&player]() -> Json {
                                            auto current = player.quest_manager()->current_quest();
                                            if (!current)
                                                return {};
                                            auto const& quest = *current;
                                            JsonObject view;
                                            view.reserve(4);
                                            view.set("id", quest.quest_id());
                                            if (auto const& objectives = quest.objective_list())
                                                view.set("objectives", *objectives);
                                            if (auto progress = quest.progress())
                                                view.set("progress", *progress);
                                            if (auto direction = quest.compass_direction())
                                                view.set("compassDirection", *direction);
                                            return view;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("pendingQuestDialog",
                                        [&player](String const& kind) {
                                            return player.quest_manager()->pending_dialog(kind);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("nextQuestDialog",
                                        [&player](QuestDialogPriority priority)
                                            -> std::expected<Json, StarException> {
                                            auto length = priority.array.raw_length();
                                            if (!length)
                                                return std::unexpected(std::move(length.error()));
                                            SmallList<String, 4> ordered;
                                            for (LuaInt index = 0; index < *length; ++index) {
                                                auto kind =
                                                    priority.array.raw_get<String>(index + 1);
                                                if (!kind)
                                                    return std::unexpected(std::move(kind.error()));
                                                ordered.emplace_back(std::move(*kind));
                                            }
                                            return player.quest_manager()->pending_dialog(
                                                std::span<String const>(ordered.data(),
                                                                        ordered.size()));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("questDialogValid",
                                        [&player](std::uint64_t token) {
                                            return player.quest_manager()->dialog_valid(token);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("acknowledgeQuestDialog",
                                        [&player](std::uint64_t token) {
                                            return player.quest_manager()->acknowledge_dialog(
                                                token);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("questDialogCinema",
                                        [&player](std::uint64_t token) {
                                            return player.quest_manager()->dialog_cinema(token);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("finishQuestDialog",
                                        [&player](std::uint64_t token, String const& decision) {
                                            return player.quest_manager()->finish_dialog(token,
                                                                                         decision);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("questLogEntries",
                                        [&player](bool completed) -> Json {
                                            auto manager = player.quest_manager();
                                            auto quests = completed
                                                              ? manager->list_completed_quests()
                                                              : manager->list_active_quests();
                                            auto playerWorld =
                                                player.client_context()
                                                    ? player.client_context()->player_world_id()
                                                    : WorldId{};
                                            JsonArray entries;
                                            entries.reserve(quests.size());
                                            for (auto const& quest : quests) {
                                                auto const& world = quest->world_id();
                                                entries.emplace_back(
                                                    JsonObject{{"id", quest->quest_id()},
                                                               {"title", quest->title()},
                                                               {"main", quest->main_quest()},
                                                               {"unread", quest->unread()},
                                                               {"tracked", manager->is_current(
                                                                               quest->quest_id())},
                                                               {"currentWorld",
                                                                world && playerWorld == *world},
                                                               {"portraitRevision",
                                                                quest->portrait_revision()}});
                                            }
                                            JsonObject result{{"entries", std::move(entries)}};
                                            if (auto current = manager->current_quest())
                                                result.set("current", current->quest_id());
                                            return result;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("questLogDetails",
                                   [&player](String const& id,
                                             std::optional<std::uint64_t> knownRevision,
                                             std::optional<std::uint64_t> knownPortraitRevision,
                                             std::optional<std::uint64_t> knownRewardsRevision)
                                       -> std::expected<Json, StarException> {
                                       auto manager = player.quest_manager();
                                       auto found = manager->find_quest(id);
                                       if (!found)
                                           return Json{};
                                       auto const& quest = *found;
                                       bool active = quest.state() == QuestState::Active;
                                       bool abandonable = false;
                                       if (active) {
                                           auto allowed = quest.can_be_abandoned();
                                           if (!allowed)
                                               return std::unexpected(std::move(allowed.error()));
                                           abandonable = *allowed;
                                       }
                                       JsonObject result{{"active", active},
                                                         {"tracked", manager->is_current(id)},
                                                         {"canAbandon", abandonable},
                                                         {"revision",
                                                          quest.presentation_revision()},
                                                         {"portraitRevision",
                                                          quest.portrait_revision()},
                                                         {"rewardsRevision",
                                                          quest.rewards_revision()}};
                                       if (!knownRevision ||
                                           *knownRevision != quest.presentation_revision()) {
                                           result.set("title", quest.title());
                                           result.set("text", quest.text());
                                       }
                                       if (!knownPortraitRevision ||
                                           *knownPortraitRevision != quest.portrait_revision()) {
                                           result.set("portraitTitle", "");
                                           if (auto portrait = quest.portrait("Objective")) {
                                               auto json =
                                                   json_from_list(portrait->get(),
                                                                  [](Drawable const& drawable) {
                                                                      return drawable.to_json();
                                                                  });
                                               if (!json)
                                                   return std::unexpected(std::move(json.error()));
                                               result.set("portrait", std::move(*json));
                                               result.set("portraitTitle",
                                                          quest.portrait_title("Objective")
                                                              .value_or(""));
                                           }
                                       }
                                       if (!knownRewardsRevision ||
                                           *knownRewardsRevision != quest.rewards_revision()) {
                                           JsonArray rewards;
                                           rewards.reserve(quest.rewards().size());
                                           for (auto const& reward : quest.rewards())
                                               rewards.emplace_back(reward->descriptor().to_json());
                                           result.set("rewards", std::move(rewards));
                                       }
                                       return result;
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("markQuestRead",
                                                      [&player](String const& id) {
                                                          player.quest_manager()->mark_as_read(id);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("abandonQuest",
                                        [&player](String const& id)
                                            -> std::expected<bool, StarException> {
                                            auto manager = player.quest_manager();
                                            auto quest = manager->find_quest(id);
                                            if (!quest || quest->state() != QuestState::Active)
                                                return false;
                                            auto allowed = quest->can_be_abandoned();
                                            if (!allowed)
                                                return std::unexpected(std::move(allowed.error()));
                                            if (!*allowed)
                                                return false;
                                            auto abandoned = quest->abandon();
                                            if (!abandoned)
                                                return std::unexpected(
                                                    std::move(abandoned.error()));
                                            return true;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("currentQuestWorld",
                                        [&player]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            if (auto quest =
                                                    player.quest_manager()->current_quest()) {
                                                if (auto const& worldId = quest->world_id()) {
                                                    auto id = Star::print_world_id(*worldId);
                                                    if (!id)
                                                        return std::unexpected(
                                                            std::move(id.error()));
                                                    return std::move(*id);
                                                }
                                            }
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("questWorlds",
                                        [&player]() -> std::expected<List<std::pair<String, bool>>,
                                                                     StarException> {
                                            List<std::pair<String, bool>> result;
                                            auto current = player.quest_manager()->current_quest();
                                            for (auto const& quest :
                                                 player.quest_manager()->list_active_quests()) {
                                                if (auto const& worldId = quest->world_id()) {
                                                    auto id = Star::print_world_id(*worldId);
                                                    if (!id)
                                                        return std::unexpected(
                                                            std::move(id.error()));
                                                    bool selected =
                                                        current &&
                                                        current->quest_id() == quest->quest_id();
                                                    result.push_back({std::move(*id), selected});
                                                }
                                            }
                                            return result;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("currentQuestLocation",
                                        [&player]() -> std::expected<Json, StarException> {
                                            if (auto quest =
                                                    player.quest_manager()->current_quest()) {
                                                if (auto location = quest->location()) {
                                                    return JsonObject{{"system",
                                                                       json_from_vec3i(
                                                                           location->first)},
                                                                      {"location",
                                                                       json_from_system_location(
                                                                           location->second)}};
                                                }
                                            }
                                            return Json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("questLocations",
                                        [&player]() -> std::expected<List<std::pair<Json, bool>>,
                                                                     StarException> {
                                            List<std::pair<Json, bool>> result;
                                            auto current = player.quest_manager()->current_quest();
                                            for (auto const& quest :
                                                 player.quest_manager()->list_active_quests()) {
                                                if (auto location = quest->location()) {
                                                    Json locationJson =
                                                        JsonObject{{"system", json_from_vec3i(
                                                                                  location->first)},
                                                                   {"location",
                                                                    json_from_system_location(
                                                                        location->second)}};
                                                    bool selected =
                                                        current &&
                                                        current->quest_id() == quest->quest_id();
                                                    result.push_back(
                                                        {std::move(locationJson), selected});
                                                }
                                            }
                                            return result;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("enableMission",
                                        [&player](String const& mission)
                                            -> std::expected<void, StarException> {
                                            AiState& state = player.ai_state();
                                            if (!state.completedMissions.contains(mission))
                                                state.availableMissions.add(mission);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("completeMission",
                                                      [&player](String const& mission)
                                                          -> std::expected<void, StarException> {
                                                          AiState& state = player.ai_state();
                                                          state.availableMissions.remove(mission);
                                                          state.completedMissions.add(mission);
                                                          return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hasCompletedMission",
                                        [&player](String const& mission)
                                            -> std::expected<bool, StarException> {
                                            return player.ai_state().completedMissions.contains(
                                                mission);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("radioMessage",
                                        [&player](Json const& messageConfig,
                                                  std::optional<float> const& delay)
                                            -> std::expected<void, StarException> {
                                            return player.queue_radio_message(messageConfig,
                                                                              delay.value_or(0));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("interruptRadioMessage",
                                        [&player]() { return player.interrupt_radio_message(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("pullPendingRadioMessage",
                                        [&player]()
                                            -> std::expected<std::optional<Json>, StarException> {
                                            auto pending = player.pull_pending_radio_message();
                                            if (!pending)
                                                return std::unexpected(std::move(pending.error()));
                                            if (!*pending)
                                                return std::optional<Json>{};
                                            auto const& message = **pending;
                                            return std::optional<Json>{
                                                JsonObject{{"messageId", message.messageId},
                                                           {"text", message.text},
                                                           {"senderName", message.senderName},
                                                           {"portraitImage", message.portraitImage},
                                                           {"portraitFrames",
                                                            message.portraitFrames},
                                                           {"portraitSpeed", message.portraitSpeed},
                                                           {"textSpeed", message.textSpeed},
                                                           {"persistTime", message.persistTime},
                                                           {"chatterSound", message.chatterSound}}};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("worldId",
                                        [&player]() -> std::expected<String, StarException> {
                                            return Star::print_world_id(
                                                player.client_context()->player_world_id());
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("serverUuid",
                                        [&player]() -> std::expected<String, StarException> {
                                            return player.client_context()->server_uuid().hex();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("ownShipWorldId",
                                        [&player]() -> std::expected<String, StarException> {
                                            auto uuid = player.uuid();
                                            if (!uuid)
                                                return std::unexpected(std::move(uuid.error()));
                                            return Star::print_world_id(ClientShipWorldId(*uuid));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("lounge",
                                        [&player](EntityId entityId,
                                                  std::optional<std::size_t> anchorIndex)
                                            -> std::expected<bool, StarException> {
                                            return player.lounge(entityId, anchorIndex.value_or(0));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("isLounging",
                                        [&player]() -> std::expected<bool, StarException> {
                                            return static_cast<bool>(player.lounging_in());
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("loungingIn",
                                        [&player]() -> std::expected<std::optional<EntityId>,
                                                                     StarException> {
                                            if (auto anchorState = player.lounging_in())
                                                return anchorState->entityId;
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("stopLounging",
                                        [&player]() -> std::expected<void, StarException> {
                                            return player.stop_lounging();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("playTime",
                                        [&player]() -> std::expected<double, StarException> {
                                            return player.log().play_time();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("introComplete",
                                        [&player]() -> std::expected<bool, StarException> {
                                            return player.log().intro_complete();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setIntroComplete",
                                                      [&player](bool complete)
                                                          -> std::expected<void, StarException> {
                                                          player.log().set_intro_complete(complete);
                                                          return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("warp",
                                        [&player](String action, std::optional<String> animation,
                                                  std::optional<bool> deploy)
                                            -> std::expected<void, StarException> {
                                            player.set_pending_warp(action, animation,
                                                                    deploy.value_or(false));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("canDeploy",
                                        [&player]() -> std::expected<bool, StarException> {
                                            return player.can_deploy();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("isDeployed",
                                        [&player]() -> std::expected<bool, StarException> {
                                            return player.is_deployed();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("confirm",
                                        [&player](Json dialogConfig)
                                            -> std::expected<RpcPromise<Json>, StarException> {
                                            auto pair = RpcPromise<Json>::make_pair();
                                            player.queue_confirmation(dialogConfig, pair.second);
                                            return pair.first;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("playCinematic",
                                        [&player](Json const& cinematic, std::optional<bool> unique)
                                            -> std::expected<void, StarException> {
                                            return player.set_pending_cinematic(cinematic,
                                                                                unique.value_or(
                                                                                    false));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("recordEvent",
                                        [&player](String eventName, Json fields)
                                            -> std::expected<void, StarException> {
                                            player.statistics()->record_event(std::move(eventName),
                                                                              std::move(fields));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("worldHasOrbitBookmark",
                                        [&player](Json const& coords)
                                            -> std::expected<bool, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return player.universe_map()->has_world_bookmark(
                                                *coordinate);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("orbitBookmarks",
                                        [&player]() -> std::expected<List<std::pair<Vec3I, Json>>,
                                                                     StarException> {
                                            return player.universe_map()->orbit_bookmarks_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("systemBookmarks",
                                        [&player](Json const& coords)
                                            -> std::expected<List<Json>, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return player.universe_map()->system_bookmarks_json(
                                                *coordinate);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("addOrbitBookmark",
                                        [&player](Json const& system, Json const& bookmarkConfig)
                                            -> std::expected<bool, StarException> {
                                            auto coordinate = CelestialCoordinate::create(system);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            auto bookmark =
                                                OrbitBookmark::from_json(bookmarkConfig);
                                            if (!bookmark)
                                                return std::unexpected(std::move(bookmark.error()));
                                            return player.universe_map()
                                                ->add_orbit_bookmark(*coordinate,
                                                                     std::move(*bookmark));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("removeOrbitBookmark",
                                        [&player](Json const& system, Json const& bookmarkConfig)
                                            -> std::expected<bool, StarException> {
                                            auto coordinate = CelestialCoordinate::create(system);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            auto bookmark =
                                                OrbitBookmark::from_json(bookmarkConfig);
                                            if (!bookmark)
                                                return std::unexpected(std::move(bookmark.error()));
                                            return player.universe_map()
                                                ->remove_orbit_bookmark(*coordinate, *bookmark);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("teleportBookmarks",
                                        [&player]() -> std::expected<List<Json>, StarException> {
                                            return player.universe_map()->teleport_bookmarks_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("addTeleportBookmark",
                                        [&player](Json const& bookmarkConfig)
                                            -> std::expected<bool, StarException> {
                                            auto bookmark =
                                                TeleportBookmark::from_json(bookmarkConfig);
                                            if (!bookmark)
                                                return std::unexpected(std::move(bookmark.error()));
                                            return player.universe_map()->add_teleport_bookmark(
                                                std::move(*bookmark));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("removeTeleportBookmark",
                                        [&player](Json const& bookmarkConfig)
                                            -> std::expected<bool, StarException> {
                                            auto bookmark =
                                                TeleportBookmark::from_json(bookmarkConfig);
                                            if (!bookmark)
                                                return std::unexpected(std::move(bookmark.error()));
                                            return player.universe_map()->remove_teleport_bookmark(
                                                *bookmark);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("isMapped",
                                        [&player](Json const& coords)
                                            -> std::expected<bool, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return player.universe_map()->is_mapped(*coordinate);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("mappedObjects",
                                        [&player](Json const& coords)
                                            -> std::expected<Json, StarException> {
                                            auto coordinate = CelestialCoordinate::create(coords);
                                            if (!coordinate)
                                                return std::unexpected(
                                                    std::move(coordinate.error()));
                                            return player.universe_map()->mapped_objects_json(
                                                *coordinate);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("collectables",
                                        [&player](String const& collection)
                                            -> std::expected<StringList, StarException> {
                                            return player.log().collectables(collection);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("getProperty",
                                        [&player](String const& name,
                                                  std::optional<Json> const& defaultValue)
                                            -> std::expected<Json, StarException> {
                                            return player
                                                .get_generic_property(name, defaultValue.value_or(
                                                                                Json()));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setProperty",
                                        [&player](String const& name, Json const& value)
                                            -> std::expected<void, StarException> {
                                            player.set_generic_property(name, value);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("addScannedObject",
                                        [&player](String const& objectName)
                                            -> std::expected<bool, StarException> {
                                            return player.log().add_scanned_object(objectName);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("removeScannedObject",
                                        [&player](String const& objectName)
                                            -> std::expected<void, StarException> {
                                            player.log().remove_scanned_object(objectName);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    // codex bindings
    if (auto registered = callbacks.register_callback("isCodexKnown",
                                                      [&player](String const& id) {
                                                          return player.codexes()->contains(id);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("isCodexRead",
                                                      [&player](String const& id) {
                                                          return player.codexes()->is_read(id);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("markCodexRead",
                                                      [&player](String const& id) {
                                                          return player.codexes()->set_read(id,
                                                                                            true);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("markCodexUnread",
                                                      [&player](String const& id) {
                                                          return player.codexes()->set_read(id,
                                                                                            false);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("learnCodex",
                                        [&player](String const& id, std::optional<bool> markRead)
                                            -> std::expected<void, StarException> {
                                            auto learned =
                                                player.codexes()->learn(id,
                                                                        markRead.value_or(false));
                                            if (!learned)
                                                return std::unexpected(std::move(learned.error()));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("getCodexes",
                                        [&player]() -> std::expected<Json, StarException> {
                                            return player.codexes()->to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback(
            "getCodex",
            [&player](String const& id) -> std::expected<Json, StarException> {
                auto codex = player.codexes()->find(id);
                if (!codex)
                    return Json();
                return JsonObject{{"id", codex->id()},
                                  {"species", codex->species()},
                                  {"title", codex->title()},
                                  {"description", codex->description()},
                                  {"icon", codex->icon()},
                                  {"contentPages", json_from_string_list(codex->pages())}};
            });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("getCodexList",
                                        [&player] {
                                            return CodexLuaList<CodexListShape::Legacy>{
                                                player.codexes()->entries()};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("codexRevision",
                                        [&player] {
                                            auto const& domain = player.codexes();
                                            return LuaTupleReturn<
                                                std::uint64_t, std::uint64_t>{domain->revision(),
                                                                              domain->domain_id()};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("getCodexSummaries",
                                        [&player] {
                                            return CodexLuaList<CodexListShape::Summary>{
                                                player.codexes()->entries()};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("getNewCodexId",
                                        [&player]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            if (auto codex = player.codexes()->first_unread())
                                                return codex->id();
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("getNewCodex",
                                        [&player]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            if (auto codex = player.codexes()->first_unread())
                                                return codex->title();

                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setAnimationParameter",
                                        [&player](String name, Json value)
                                            -> std::expected<void, StarException> {
                                            return player.set_animation_parameter(std::move(name),
                                                                                  std::move(value));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setCameraFocusEntity",
                                        [&player](std::optional<EntityId> const& entityId)
                                            -> std::expected<void, StarException> {
                                            player.set_camera_focus_entity(entityId);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("headRotation",
                                        [&player]() -> std::expected<Json, StarException> {
                                            return player.get_secret_property(
                                                "humanoid.headRotation");
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    // more accurate than mcontroller.facingDirection
    if (auto registered =
            callbacks.register_callback("facingDirection",
                                        [&player]() -> std::expected<int, StarException> {
                                            return numerical_direction(
                                                player.humanoid()->facing_direction());
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    return callbacks;
}

}  // namespace Star
