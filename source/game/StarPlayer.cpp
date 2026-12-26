#include <assert.h>
import star.json;
import star.xx_hash;
import star.json_extra;
import star.data_stream_extra;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.poly;
import star.list;
import star.bi_map;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.json_rpc;
import star.strong_typedef;
import star.vector;
import star.string;
import star.byte_array;
import star.encode;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.color;
import star.asset_path;
import star.rpc_promise;
import star.set;
import star.optional;
import star.a_star;
import star.ordered_set;
import star.audio;
import star.map;
import star.interpolation;
import star.periodic_function;
import star.matrix3;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.format;
import star.output_proxy;
import star.spline;
import star.lua;
import star.weighted_pool;
import star.data_stream_devices;

import std;
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.math_common;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.btree_database;
import star.image;

import star.utility_lua_bindings;
import star.lua_root;
import star.lua_actor_movement_component;
import star.lua_components;
import star.lua_animation_component;
import star.collision_block;
import star.item_descriptor;
import star.drawable;
import star.item;
import star.item_recipe;
import star.player_deployment;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.uuid;
import star.warping;
import star.quests;
import star.quest_manager;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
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
import star.player;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.non_rotated_drawables_item;
import star.tool_user_item;
import star.beam_item;
import star.status_effect_item;
import star.fireable_item;
import star.swingable_item;
import star.durability_item;
import star.pointable_item;
struct PreviewTile;
import star.preview_tile_tool;
import star.tools;
import star.scripted_entity;
import star.item_drop;
import star.effect_source_item;
import star.previewable_item;
import star.armors;

import star.animation;
import star.particle;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.stat_collection;
import star.status_effect_database;
import star.status_controller;
import star.player_blueprints;
import star.player_universe_map;
import star.player_codexes;
import star.player_tech;
import star.player_log;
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
import star.system_world;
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

import star.species_database;
import star.ai_database;
import star.player_lua_bindings;
import star.entity_lua_bindings;
import star.networked_animator_lua_bindings;
import star.inspection_tool;
import star.songbook_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.celestial_lua_bindings;
import star.universe_client_lua_bindings;
import star.status_controller_lua_bindings;
import star.dance_database;
import star.collection_database;
import star.emote_processor;
import star.radio_message_database;
import star.material_database;
import star.item_database;

import star.player_inventory;
import star.client_context;
import star.item_bag;
import star.player_companions;
import star.statistics;
import star.player_factory;

import star.effect_emitter;

import star.songbook;

import star.armor_wearer;
import star.tool_user;
import star.tech_controller;
import star.entity_splash;

import star.algorithm;
namespace Star {

namespace {

std::expected<void, StarException>
apply_lounge_cosmetic_overrides(Root& root, JsonObject const& overrides, ArmorWearer& armor) {
    std::shared_ptr<ItemDatabase const> itemDatabase;
    auto apply = [&]<std::derived_from<ArmorItem> Armor>(std::string_view key, EquipmentSlot slot)
        -> std::expected<void, StarException> {
        auto entry = overrides.find(key);
        if (entry == overrides.end())
            return {};
        if (!itemDatabase) {
            auto acquired = root.content().get<ItemDatabase>();
            if (!acquired)
                return std::unexpected(std::move(acquired.error()));
            itemDatabase = std::move(*acquired);
        }
        auto descriptor = ItemDescriptor::create(entry->second);
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        auto item = itemDatabase->item(std::move(*descriptor));
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (PlayerInventory::item_allowed_as_equipment(*item, slot))
            armor.set_item(static_cast<std::uint8_t>(slot), as<Armor>(std::move(*item)));
        return {};
    };

    if (auto result = apply.operator()<HeadArmor>("head", EquipmentSlot::HeadCosmetic); !result)
        return result;
    if (auto result = apply.operator()<ChestArmor>("chest", EquipmentSlot::ChestCosmetic); !result)
        return result;
    if (auto result = apply.operator()<LegsArmor>("legs", EquipmentSlot::LegsCosmetic); !result)
        return result;
    return apply.operator()<BackArmor>("back", EquipmentSlot::BackCosmetic);
}

}  // namespace

std::expected<std::shared_ptr<Player>, StarException>
Player::create(Root& root, std::shared_ptr<PlayerConfig const> config,
               std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts) {
    return create(root, std::move(config), Uuid(root.random()), scriptContexts);
}

Player::Player(Root& rootOwner)
    : Entity(rootOwner),
      netHumanoid_([&rootOwner] { return NetHumanoid::create(rootOwner); }),
      scriptedAnimator_(rootOwner) {}

Player::~Player() {
    if (inventory_)
        inventory_->set_player(std::nullopt);
    if (questManager_)
        questManager_->detach_player();
}

std::expected<std::shared_ptr<Player>, StarException>
Player::create(Root& root, std::shared_ptr<PlayerConfig const> config, Uuid uuid,
               std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts) {
    auto player = std::shared_ptr<Player>(new Player(root));
    auto initialized = player->initialize_(std::move(config), std::move(uuid), scriptContexts);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return player;
}

std::expected<void, StarException>
Player::initialize_(std::shared_ptr<PlayerConfig const> config, Uuid uuid,
                    std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts) {
    auto assetsResult = root().assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);

    config_ = std::move(config);
    client_.reset();

    state_ = State::Idle;
    emoteState_ = HumanoidEmote::Idle;

    footstepTimer_ = 0.0f;
    teleportTimer_ = 0.0f;
    teleportAnimationType_ = "default";

    shifting_ = false;

    aimPosition_ = Vec2F();

    set_unique_id(uuid.hex());
    identity_ = config_->defaultIdentity;
    identityUpdated_ = true;

    questManager_ = std::make_shared<QuestManager>(root(), *this);
    auto toolsResult = ToolUser::create(root());
    if (!toolsResult)
        return std::unexpected(std::move(toolsResult.error()));
    auto tools = std::move(*toolsResult);
    tools_ = std::move(tools);
    auto armorResult = ArmorWearer::create(root());
    if (!armorResult)
        return std::unexpected(std::move(armorResult.error()));
    auto armor = std::move(*armorResult);
    armor_ = std::move(armor);
    companions_ = std::make_shared<PlayerCompanions>(root(), config_->companionsConfig);

    auto const& contexts = scriptContexts ? scriptContexts->get() : config_->genericScriptContexts;
    for (auto const& p : contexts) {
        auto scriptComponent = std::make_shared<GenericScriptComponent>(root());
        if (auto result = scriptComponent->set_script(p.second); !result)
            return std::unexpected(std::move(result.error()));
        genericScriptContexts_.set(p.first, scriptComponent);
    }

    // Disk and network loads replace this later. Default initialization can
    // fail or advance Root's RNG when the humanoid animation has flicker.
    if (auto result = install_humanoid_(); !result)
        return std::unexpected(std::move(result.error()));
    auto movementParameters = decode_humanoid_movement_parameters_();
    if (!movementParameters)
        return std::unexpected(std::move(movementParameters.error()));
    // Only initial controller creation injects the player physics category.
    if (!movementParameters->physicsEffectCategories)
        movementParameters->physicsEffectCategories = StringSet({"player"});
    auto movementControllerResult = ActorMovementController::create(root(), *movementParameters);
    if (!movementControllerResult)
        return std::unexpected(std::move(movementControllerResult.error()));
    auto movementController = std::move(*movementControllerResult);
    movementController_ = std::move(movementController);

    auto techControllerResult = TechController::create(root());
    if (!techControllerResult)
        return std::unexpected(std::move(techControllerResult.error()));
    auto techController = std::move(*techControllerResult);
    techController_ = std::move(techController);
    auto statusControllerResult =
        StatusController::create(root(), config_->statusControllerSettings);
    if (!statusControllerResult)
        return std::unexpected(std::move(statusControllerResult.error()));
    auto statusController = std::move(*statusControllerResult);
    statusController_ = std::move(statusController);
    deployment_ = std::make_unique<PlayerDeployment>(root(), config_->deploymentConfig);

    auto inventoryResult = PlayerInventory::create(root());
    if (!inventoryResult)
        return std::unexpected(std::move(inventoryResult.error()));
    auto inventory = std::move(*inventoryResult);
    inventory_ = std::move(inventory);
    inventory_->set_player(std::ref(*this));

    blueprints_ = std::make_shared<PlayerBlueprints>();
    universeMap_ = std::make_shared<PlayerUniverseMap>();
    codexes_ = std::make_shared<PlayerCodexes>(root());

    if (auto result = set_mode_type(PlayerMode::Casual); !result)
        return std::unexpected(std::move(result.error()));

    set_team(EntityDamageTeam(TeamType::Friendly));

    auto footstepVolumeVarianceJsonResult = assets->json("/sfx.config:footstepVolumeVariance");
    if (!footstepVolumeVarianceJsonResult)
        return std::unexpected(std::move(footstepVolumeVarianceJsonResult.error()));
    auto footstepVolumeVarianceJson = std::move(*footstepVolumeVarianceJsonResult);
    auto footstepVolumeVarianceResult = footstepVolumeVarianceJson.as<float>();
    if (!footstepVolumeVarianceResult)
        return std::unexpected(std::move(footstepVolumeVarianceResult.error()));
    auto footstepVolumeVariance = std::move(*footstepVolumeVarianceResult);
    footstepVolumeVariance_ = footstepVolumeVariance;
    auto landingVolumeJsonResult = assets->json("/sfx.config:landingVolume");
    if (!landingVolumeJsonResult)
        return std::unexpected(std::move(landingVolumeJsonResult.error()));
    auto landingVolumeJson = std::move(*landingVolumeJsonResult);
    auto landingVolumeResult = landingVolumeJson.as<float>();
    if (!landingVolumeResult)
        return std::unexpected(std::move(landingVolumeResult.error()));
    auto landingVolume = std::move(*landingVolumeResult);
    landingVolume_ = landingVolume;

    auto effectsConfigResult = assets->fetch_json(config_->effectsAnimator);
    if (!effectsConfigResult)
        return std::unexpected(std::move(effectsConfigResult.error()));
    auto effectsConfig = std::move(*effectsConfigResult);
    auto effectsAnimatorResult = NetworkedAnimator::create(root(), effectsConfig);
    if (!effectsAnimatorResult)
        return std::unexpected(std::move(effectsAnimatorResult.error()));
    auto effectsAnimator = std::move(*effectsAnimatorResult);
    effectsAnimator_ = std::move(effectsAnimator);
    auto emitterResult = EffectEmitter::create(root());
    if (!emitterResult)
        return std::unexpected(std::move(emitterResult.error()));
    auto emitter = std::move(*emitterResult);
    effectEmitter_ = std::move(emitter);

    interactRadius_ = config_->interactRadius;

    if (landingVolume_ <= 1)
        landingVolume_ = 6;

    isAdmin_ = false;

    emoteCooldownTimer_ = GameTimer(config_->emoteCooldown);
    blinkCooldownTimer_ = GameTimer(0);

    chatMessageChanged_ = false;
    chatMessageUpdated_ = false;

    interruptRadioMessage_ = false;

    auto songbookResult = Songbook::create(root(), species());
    if (!songbookResult)
        return std::unexpected(std::move(songbookResult.error()));
    auto songbook = std::move(*songbookResult);
    songbook_ = std::move(songbook);

    lastDamagedOtherTimer_ = 0;
    lastDamagedTarget_ = NULL_ENTITY_ID;

    ageItemsTimer_ = GameTimer(config_->ageItemsEvery);

    if (auto result = refresh_equipment(); !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = synchronize_equipment_status_effects(*armor_, *tools_, *statusController_);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = statusController_->reset_all_resources(); !result)
        return std::unexpected(std::move(result.error()));

    landingNoisePending_ = false;
    footstepPending_ = false;

    set_keep_alive(true);

    {
        if (auto result = netGroup_.add_net_element(stateNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(shiftingNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(xAimPositionNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(yAimPositionNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(identityNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(teamNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(landedNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(chatMessageNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(newChatMessageNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(emoteNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }

    xAimPositionNetState_.set_fixed_point_base(0.003125);
    yAimPositionNetState_.set_fixed_point_base(0.003125);
    yAimPositionNetState_.set_interpolator(lerp<float, float>);

    {
        if (auto result = netGroup_.add_net_element(*inventory_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*tools_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*armor_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*songbook_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*movementController_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*effectEmitter_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*effectsAnimator_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*statusController_); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = netGroup_.add_net_element(*techController_); !result)
            return std::unexpected(std::move(result.error()));
    }

    netHumanoid_.set_compatibility_version(10);
    {
        if (auto result = netGroup_.add_net_element(netHumanoid_); !result)
            return std::unexpected(std::move(result.error()));
    }
    refreshedHumanoidParameters_.set_compatibility_version(10);
    {
        if (auto result = netGroup_.add_net_element(refreshedHumanoidParameters_); !result)
            return std::unexpected(std::move(result.error()));
    }

    scriptedAnimationParameters_.set_compatibility_version(10);
    {
        if (auto result = netGroup_.add_net_element(scriptedAnimationParameters_); !result)
            return std::unexpected(std::move(result.error()));
    }

    deathParticleBurst_.set_compatibility_version(10);
    {
        if (auto result = netGroup_.add_net_element(deathParticleBurst_); !result)
            return std::unexpected(std::move(result.error()));
    }

    humanoidDanceNetState_.set_compatibility_version(13);
    {
        if (auto result = netGroup_.add_net_element(humanoidDanceNetState_); !result)
            return std::unexpected(std::move(result.error()));
    }

    netGroup_.set_needs_load_callback([this](bool initial) { return get_net_states_(initial); });
    netGroup_.set_needs_store_callback([this]() { return set_net_states_(); });
    return {};
}

std::expected<std::shared_ptr<Player>, StarException>
Player::create(Root& rootOwner, std::shared_ptr<PlayerConfig const> config,
               ByteArray const& netStore, NetCompatibilityRules rules) {
    auto player = create(rootOwner, std::move(config), std::nullopt);
    if (!player)
        return std::unexpected(std::move(player.error()));
    auto loaded = (*player)->net_load_(netStore, rules);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return player;
}

std::expected<void, StarException> Player::net_load_(ByteArray const& netStore,
                                                     NetCompatibilityRules rules) {
    DataStreamReader ds(netStore.span());
    ds.set_stream_compatibility_version(rules);
    auto idResult = ds.read<String>();
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    set_unique_id(std::move(id));
    if (auto result = ds.read(description_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(modeType_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(identity_); !result)
        return std::unexpected(std::move(result.error()));
    if (rules.version() >= 10) {
        if (auto result = ds.read(humanoidParameters_); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = install_humanoid_(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = reset_humanoid_movement_parameters_(); !result)
        return std::unexpected(std::move(result.error()));
    deathParticleBurst_.set(humanoid()->default_death_particles());
    return {};
}

std::expected<void, StarException> Player::install_humanoid_() {
    auto currentResult = NetHumanoid::create(root(), identity_, humanoidParameters_, Json());
    if (!currentResult)
        return std::unexpected(std::move(currentResult.error()));
    auto current = std::move(*currentResult);
    netHumanoid_.clear_net_elements();
    if (auto result = netHumanoid_.add_net_element(current); !result)
        return std::unexpected(std::move(result.error()));
    currentNetHumanoid_ = std::move(current);
    return {};
}

std::expected<ActorMovementParameters, StarException>
Player::decode_humanoid_movement_parameters_() const {
    auto currentHumanoid = humanoid();
    auto const& overrides = currentHumanoid->player_movement_parameters();
    return ActorMovementParameters::create(
        json_merge(currentHumanoid->default_movement_parameters(),
                   overrides ? *overrides : config_->movementParameters));
}

std::expected<void, StarException> Player::reset_humanoid_movement_parameters_() const {
    auto parameters = decode_humanoid_movement_parameters_();
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return movementController_->reset_base_parameters(*parameters);
}

std::expected<std::shared_ptr<Player>, StarException>
Player::create(Root& rootOwner, std::shared_ptr<PlayerConfig const> config, Json const& diskStore) {
    auto player = create(rootOwner, std::move(config), std::nullopt);
    if (!player)
        return std::unexpected(std::move(player.error()));
    auto loaded = (*player)->disk_load(diskStore);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return player;
}

std::expected<void, StarException> Player::disk_load(Json const& diskStore) {
    auto idResult = diskStore.get<String>("uuid");
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    bool const changingCharacter = unique_id() != id;
    if (temporary_ && changingCharacter)
        return std::unexpected(PlayerException("Cannot change a temporary character's UUID"));
    set_unique_id(std::move(id));
    auto descriptionResult = diskStore.get<String>("description");
    if (!descriptionResult)
        return std::unexpected(std::move(descriptionResult.error()));
    auto description = std::move(*descriptionResult);
    description_ = std::move(description);
    auto modeNameResult = diskStore.get<String>("modeType");
    if (!modeNameResult)
        return std::unexpected(std::move(modeNameResult.error()));
    auto modeResult = enum_value<PLAYER_MODE_NAMES>(*modeNameResult);
    if (!modeResult)
        return std::unexpected(std::move(modeResult.error()));
    if (auto result = set_mode_type(*modeResult); !result)
        return std::unexpected(std::move(result.error()));
    auto shipResult = diskStore.get("shipUpgrades");
    if (!shipResult)
        return std::unexpected(std::move(shipResult.error()));
    auto ship = std::move(*shipResult);
    auto shipUpgradesResult = ShipUpgrades::create(ship);
    if (!shipUpgradesResult)
        return std::unexpected(std::move(shipUpgradesResult.error()));
    auto shipUpgrades = std::move(*shipUpgradesResult);
    shipUpgrades_ = std::move(shipUpgrades);
    auto blueprintsJson = diskStore.get("blueprints");
    if (!blueprintsJson)
        return std::unexpected(std::move(blueprintsJson.error()));
    auto blueprints = PlayerBlueprints::create(*blueprintsJson);
    if (!blueprints)
        return std::unexpected(std::move(blueprints.error()));
    blueprints_ = std::make_shared<PlayerBlueprints>(std::move(*blueprints));
    auto universeMap = diskStore.get("universeMap").and_then(PlayerUniverseMap::create);
    if (!universeMap)
        return std::unexpected(std::move(universeMap.error()));
    if (clientContext_)
        universeMap->set_server_uuid(clientContext_->server_uuid());
    // The connected system world retains this instance even across character swaps.
    *universeMap_ = std::move(*universeMap);
    auto codexesJson = diskStore.get("codexes");
    if (!codexesJson)
        return std::unexpected(std::move(codexesJson.error()));
    auto codexes = PlayerCodexes::create(root(), *codexesJson);
    if (!codexes)
        return std::unexpected(std::move(codexes.error()));
    auto loadedTechs = diskStore.get("techs").and_then(
        [&](Json const& value) { return PlayerTech::create(root(), value); });
    if (!loadedTechs)
        return std::unexpected(std::move(loadedTechs.error()));
    techs_ = std::move(*loadedTechs);
    auto identityJsonResult = diskStore.get("identity");
    if (!identityJsonResult)
        return std::unexpected(std::move(identityJsonResult.error()));
    auto identityJson = std::move(*identityJsonResult);
    auto identityResult = HumanoidIdentity::create(identityJson);
    if (!identityResult)
        return std::unexpected(std::move(identityResult.error()));
    auto identity = std::move(*identityResult);
    identity_ = std::move(identity);
    identityUpdated_ = true;
    auto teamJsonResult = diskStore.get("team");
    if (!teamJsonResult)
        return std::unexpected(std::move(teamJsonResult.error()));
    auto teamJson = std::move(*teamJsonResult);
    auto teamResult = EntityDamageTeam::create(teamJson);
    if (!teamResult)
        return std::unexpected(std::move(teamResult.error()));
    auto team = std::move(*teamResult);
    set_team(std::move(team));
    state_ = State::Idle;
    auto inventoryResult = diskStore.get("inventory");
    if (!inventoryResult)
        return std::unexpected(std::move(inventoryResult.error()));
    auto inventory = std::move(*inventoryResult);
    if (auto result = inventory_->load(inventory); !result)
        return std::unexpected(std::move(result.error()));
    auto movementResult = diskStore.get("movementController");
    if (!movementResult)
        return std::unexpected(std::move(movementResult.error()));
    auto movement = std::move(*movementResult);
    if (auto result = movementController_->load_state(movement); !result)
        return std::unexpected(std::move(result.error()));
    auto techControllerResult = diskStore.get("techController");
    if (!techControllerResult)
        return std::unexpected(std::move(techControllerResult.error()));
    auto techController = std::move(*techControllerResult);
    if (auto result = techController_->disk_load(techController); !result)
        return std::unexpected(std::move(result.error()));
    auto statusControllerResult = diskStore.get("statusController");
    if (!statusControllerResult)
        return std::unexpected(std::move(statusControllerResult.error()));
    auto statusController = std::move(*statusControllerResult);
    if (auto result = statusController_->disk_load(statusController); !result)
        return std::unexpected(std::move(result.error()));
    auto loadedLog = diskStore.get("log").and_then(PlayerLog::create);
    if (!loadedLog)
        return std::unexpected(std::move(loadedLog.error()));
    log_ = std::move(*loadedLog);
    inspectionDelivery_.clear();
    auto speciesDatabaseResult = root().content().get<SpeciesDatabase>();
    if (!speciesDatabaseResult)
        return std::unexpected(std::move(speciesDatabaseResult.error()));
    auto speciesDatabase = std::move(*speciesDatabaseResult);
    auto speciesDefResult = speciesDatabase->species(identity_.species);
    if (!speciesDefResult)
        return std::unexpected(std::move(speciesDefResult.error()));
    auto speciesDef = std::move(*speciesDefResult);
    auto shipSpeciesResult = diskStore.get<String>("shipSpecies", identity_.species);
    if (!shipSpeciesResult)
        return std::unexpected(std::move(shipSpeciesResult.error()));
    auto shipSpecies = std::move(*shipSpeciesResult);
    shipSpecies_ = std::move(shipSpecies);
    auto questsResult = diskStore.get("quests", JsonObject{});
    if (!questsResult)
        return std::unexpected(std::move(questsResult.error()));
    auto quests = std::move(*questsResult);
    if (auto result = questManager_->disk_load(quests); !result)
        return std::unexpected(std::move(result.error()));
    auto companionsResult = diskStore.get("companions", JsonObject{});
    if (!companionsResult)
        return std::unexpected(std::move(companionsResult.error()));
    if (auto result = companions_->disk_load(*companionsResult); !result)
        return std::unexpected(std::move(result.error()));
    auto deploymentResult = diskStore.get("deployment", JsonObject{});
    if (!deploymentResult)
        return std::unexpected(std::move(deploymentResult.error()));
    auto deployment = std::move(*deploymentResult);
    if (auto result = deployment_->disk_load(deployment); !result)
        return std::unexpected(std::move(result.error()));
    auto parametersResult = diskStore.get<JsonObject>("humanoidParameters", JsonObject());
    if (!parametersResult)
        return std::unexpected(std::move(parametersResult.error()));
    auto parameters = std::move(*parametersResult);
    humanoidParameters_ = std::move(parameters);
    if (auto result = install_humanoid_(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = reset_humanoid_movement_parameters_(); !result)
        return std::unexpected(std::move(result.error()));
    effectsAnimator_->set_global_tag("effectDirectives", speciesDef->effect_directives());
    deathParticleBurst_.set(humanoid()->default_death_particles());
    auto propertiesResult = diskStore.get<JsonObject>("genericProperties");
    if (!propertiesResult)
        return std::unexpected(std::move(propertiesResult.error()));
    auto properties = std::move(*propertiesResult);
    genericProperties_ = std::move(properties);
    armor_->reset();
    if (auto result = refresh_armor(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = set_net_armor_secrets_(true); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = (*codexes)->learn_initial(species()); !result)
        return std::unexpected(std::move(result.error()));
    auto aiJson = diskStore.find("aiState");
    if (!aiJson)
        return std::unexpected(std::move(aiJson.error()));
    if (*aiJson) {
        auto state = AiState::create((*aiJson)->get());
        if (!state)
            return std::unexpected(std::move(state.error()));
        aiState_ = std::move(*state);
    } else {
        aiState_ = {};
    }
    for (auto&& script : genericScriptContexts_) {
        if (auto result = script.second->set_script_storage({}); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto storageJsonResult = diskStore.get("genericScriptStorage", JsonObject{});
    if (!storageJsonResult)
        return std::unexpected(std::move(storageJsonResult.error()));
    auto storageJson = std::move(*storageJsonResult);
    auto storageResult = storageJson.as<JsonObject>();
    if (!storageResult)
        return std::unexpected(std::move(storageResult.error()));
    auto storage = std::move(*storageResult);
    for (auto&& p : storage) {
        if (auto script = genericScriptContexts_.maybe(p.first).value_or(
                std::shared_ptr<GenericScriptComponent>{})) {
            auto objectResult = p.second.as<JsonObject>();
            if (!objectResult)
                return std::unexpected(std::move(objectResult.error()));
            auto object = std::move(*objectResult);
            if (auto result = script->set_script_storage(std::move(object)); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    for (auto const& descriptor : config_->defaultBlueprints)
        blueprints_->add(descriptor);
    for (auto const& descriptor : speciesDef->default_blueprints())
        blueprints_->add(descriptor);
    if (identity_.gender == Gender::Male &&
        description_ == "This gal seems to have nothing to say for herself.")
        description_ = "This guy seems to have nothing to say for himself.";
    else if (identity_.gender == Gender::Female &&
             description_ == "This guy seems to have nothing to say for himself.")
        description_ = "This gal seems to have nothing to say for herself.";
    codexes_ = std::move(*codexes);
    if (changingCharacter) {
        if (auto cleared = update_busy_indicator_(0, 0); !cleared)
            return cleared;
        reset_team_appearance_();
    }
    return {};
}

std::shared_ptr<ClientContext> Player::client_context() const {
    return clientContext_;
}

void Player::set_client_context(std::shared_ptr<ClientContext> clientContext) {
    if (clientContext_ && clientContext_ != clientContext) {
        hiddenBusyIndicators_ = 0;
        reset_team_appearance_();
    }
    clientContext_ = std::move(clientContext);
    if (universeMap_)
        universeMap_->set_server_uuid(clientContext_ ? std::optional(clientContext_->server_uuid())
                                                     : std::nullopt);
}

std::shared_ptr<Statistics> Player::statistics() const {
    return statistics_;
}

void Player::set_statistics(std::shared_ptr<Statistics> statistics) {
    statistics_ = std::move(statistics);
}

void Player::set_universe_client(std::optional<std::reference_wrapper<UniverseClient>> client) {
    client_ = client;
    questManager_->set_universe_client(client);
}

std::optional<std::reference_wrapper<UniverseClient>> Player::universe_client() const {
    return client_;
}

EntityType Player::entity_type() const {
    return EntityType::Player;
}

ClientEntityMode Player::client_entity_mode() const {
    return ClientEntityMode::ClientPresenceMaster;
}

std::expected<void, StarException> Player::init(World& world, EntityId entityId, EntityMode mode) {
    hiddenLoopAudios_.clear();
    presentationBars_.clear();
    controlMovementState_.reset();
    movementAnimationState_.reset();
    movementController_->set_network_moving_direction({});
    if (auto result = Entity::init(world, entityId, mode); !result)
        return std::unexpected(std::move(result.error()));
    inspectionDelivery_.clear();
    if (auto result = tools_->init(*this); !result)
        return std::unexpected(std::move(result.error()));
    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});
    if (auto result = statusController_->init(*this, *movementController_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = techController_->init(*this, *movementController_, *statusController_);
        !result)
        return std::unexpected(std::move(result.error()));
    auto speciesDatabaseResult = root().content().get<SpeciesDatabase>();
    if (!speciesDatabaseResult)
        return std::unexpected(std::move(speciesDatabaseResult.error()));
    auto speciesDatabase = std::move(*speciesDatabaseResult);
    auto speciesDefinitionResult = speciesDatabase->species(identity_.species);
    if (!speciesDefinitionResult)
        return std::unexpected(std::move(speciesDefinitionResult.error()));
    auto speciesDefinition = std::move(*speciesDefinitionResult);
    if (mode == EntityMode::Master) {
        scriptedAnimationParameters_.clear();
        movementController_->set_rotation(0);
        statusController_->set_status_property("ouchNoise",
                                               speciesDefinition->ouch_noise(identity_.gender));
        emoteState_ = HumanoidEmote::Idle;
        if (auto result = questManager_->init(*this, world); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = companions_->init(*this, world); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = deployment_->init(*this, world); !result)
            return std::unexpected(std::move(result.error()));
        missionRadioMessages_.clear();
        if (auto result =
                statusController_->set_persistent_effects("species",
                                                          speciesDefinition->status_effects());
            !result)
            return std::unexpected(std::move(result.error()));
        for (auto&& p : genericScriptContexts_) {
            if (auto result = p.second->add_actor_movement_callbacks(*movementController_); !result)
                return std::unexpected(std::move(result.error()));
            auto playerCallbacksResult = lua_bindings::make_player_callbacks(root(), *this);
            if (!playerCallbacksResult)
                return std::unexpected(std::move(playerCallbacksResult.error()));
            auto playerCallbacks = std::move(*playerCallbacksResult);
            if (auto result = p.second->add_callbacks("player", std::move(playerCallbacks));
                !result)
                return std::unexpected(std::move(result.error()));
            auto entityCallbacksResult = lua_bindings::make_entity_callbacks(*this);
            if (!entityCallbacksResult)
                return std::unexpected(std::move(entityCallbacksResult.error()));
            auto entityCallbacks = std::move(*entityCallbacksResult);
            if (auto result = p.second->add_callbacks("entity", std::move(entityCallbacks));
                !result)
                return std::unexpected(std::move(result.error()));
            auto statusCallbacksResult =
                lua_bindings::make_status_controller_callbacks(*statusController_);
            if (!statusCallbacksResult)
                return std::unexpected(std::move(statusCallbacksResult.error()));
            auto statusCallbacks = std::move(*statusCallbacksResult);
            if (auto result = p.second->add_callbacks("status", std::move(statusCallbacks));
                !result)
                return std::unexpected(std::move(result.error()));
            auto songbookCallbacksResult = lua_bindings::make_songbook_callbacks(*songbook_);
            if (!songbookCallbacksResult)
                return std::unexpected(std::move(songbookCallbacksResult.error()));
            auto songbookCallbacks = std::move(*songbookCallbacksResult);
            if (auto result = p.second->add_callbacks("songbook", std::move(songbookCallbacks));
                !result)
                return std::unexpected(std::move(result.error()));
            auto animatorCallbacksResult = lua_bindings::make_networked_animator_callbacks(
                humanoid()->networked_animator()->get());
            if (!animatorCallbacksResult)
                return std::unexpected(std::move(animatorCallbacksResult.error()));
            auto animatorCallbacks = std::move(*animatorCallbacksResult);
            if (auto result = p.second->add_callbacks("animator", std::move(animatorCallbacks));
                !result)
                return std::unexpected(std::move(result.error()));
            if (client_) {
                auto celestialCallbacksResult =
                    lua_bindings::make_celestial_callbacks(root(), client_->get());
                if (!celestialCallbacksResult)
                    return std::unexpected(std::move(celestialCallbacksResult.error()));
                auto celestialCallbacks = std::move(*celestialCallbacksResult);
                if (auto result =
                        p.second->add_callbacks("celestial", std::move(celestialCallbacks));
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            if (auto client = universe_client(); client && world.is_client()) {
                auto callbacks = lua_bindings::make_client_character_callbacks(client->get());
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                if (auto result = p.second->add_callbacks("client", std::move(*callbacks)); !result)
                    return std::unexpected(std::move(result.error()));
            }
            if (auto result = p.second->init(world, *this); !result)
                return std::unexpected(std::move(result.error()));
        }
        for (auto& p : inventory_->pull_overflow()) {
            auto dropResult =
                ItemDrop::create_randomized_drop(root(), p, movementController_->position(), true);
            if (!dropResult)
                return std::unexpected(std::move(dropResult.error()));
            auto drop = std::move(*dropResult);
            if (auto result = world.add_entity(std::move(drop)); !result)
                return std::unexpected(std::move(result.error()));
        }
        if (auto result = set_net_armor_secrets_(); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (world.is_client()) {
        if (auto result = scriptedAnimator_.set_scripts(humanoid()->animation_scripts()); !result)
            return std::unexpected(std::move(result.error()));
        auto animationCallbacksResult = lua_bindings::
            make_scripted_animator_callbacks(humanoid()->networked_animator()->get(),
                                             [&parameters =
                                                  scriptedAnimationParameters_](String const& name,
                                                                                Json const&
                                                                                    defaultValue)
                                                 -> std::expected<Json, StarException> {
                                                 return parameters.value(name, defaultValue);
                                             });
        if (!animationCallbacksResult)
            return std::unexpected(std::move(animationCallbacksResult.error()));
        auto animationCallbacks = std::move(*animationCallbacksResult);
        if (auto result =
                scriptedAnimator_.add_callbacks("animationConfig", std::move(animationCallbacks));
            !result)
            return std::unexpected(std::move(result.error()));
        auto entityCallbacksResult = lua_bindings::make_entity_callbacks(*this);
        if (!entityCallbacksResult)
            return std::unexpected(std::move(entityCallbacksResult.error()));
        auto entityCallbacks = std::move(*entityCallbacksResult);
        if (auto result = scriptedAnimator_.add_callbacks("entity", std::move(entityCallbacks));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = recover_lua_script_error(scriptedAnimator_.init(world, *this)); !result)
            return std::unexpected(std::move(result.error()));
    }
    xAimPositionNetState_.set_interpolator(world.geometry().x_lerp_function());
    if (auto result = refresh_equipment(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = update_humanoid_directives_(); !result)
        return std::unexpected(std::move(result.error()));
    return humanoid()->prepare_animator_pose();
}

std::expected<void, StarException> Player::uninit() {
    inspectionDelivery_.clear();
    for (auto const& audio : hiddenLoopAudios_)
        audio->stop();
    hiddenLoopAudios_.clear();
    presentationBars_.clear();
    std::optional<StarException> error;
    auto remember = [&error](auto result) {
        if (!result) {
            if (!error)
                error = std::move(result.error());
            else
                error = error->with_related(result.error(),
                                            "Additional error while uninitializing player");
        }
    };
    remember(techController_->uninit());
    movementController_->uninit();
    set_wire_connector(std::nullopt);
    remember(tools_->uninit());
    remember(statusController_->uninit());
    if (is_master()) {
        remember(set_busy_states(false, false));
        remember(questManager_->uninit());
        remember(companions_->uninit());
        remember(deployment_->uninit());
        for (auto&& p : genericScriptContexts_) {
            remember(p.second->uninit());
            for (auto group :
                 std::array<std::string_view, 8>{"animator", "entity", "player", "mcontroller",
                                                 "status", "songbook", "world", "client"})
                remember(p.second->remove_callbacks(group));
            if (client_)
                remember(p.second->remove_callbacks("celestial"));
        }
    }
    if (auto world = maybe_world(); world && world->get().is_client()) {
        if (is_master())
            clear_local_controls();
        remember(recover_lua_script_error(scriptedAnimator_.uninit()));
        remember(scriptedAnimator_.remove_callbacks("animationConfig"));
        remember(scriptedAnimator_.remove_callbacks("entity"));
    }
    controlMovementState_.reset();
    movementAnimationState_.reset();
    movementController_->set_network_moving_direction({});
    pendingAltMusic_.reset();
    remember(Entity::uninit());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> Player::update_humanoid_directives_() {
    DirectivesGroup directives;
    Vec2F scale = Vec2F::filled(1.f);
    for (auto const& group : {std::cref(techController_->parent_directives()),
                              std::cref(statusController_->parent_directives())}) {
        for (auto const& entry : group.get().list()) {
            auto extracted = Humanoid::extract_scale_from_directives(entry);
            if (!extracted)
                return std::unexpected(std::move(extracted.error()));
            scale = scale.piecewise_multiply(extracted->first);
            directives.append(extracted->second);
        }
    }
    humanoid()->set_scale(scale);
    presentationHumanoidDirectives_ = std::move(directives);
    return {};
}

std::expected<List<Drawable>, StarException> Player::drawables_(float interpolation) const {
    List<Drawable> drawables;
    if (!is_teleporting()) {
        auto status = statusController_->layered_drawables(interpolation);
        if (!status)
            return std::unexpected(std::move(status.error()));
        auto tech = techController_->layered_drawables(interpolation);
        if (!tech)
            return std::unexpected(std::move(tech.error()));
        if (status->back.empty()) {
            drawables = std::move(tech->back);
        } else {
            drawables = std::move(status->back);
            drawables.append_range(std::move(tech->back));
        }
        if (!techController_->parent_hidden()) {
            if (auto result =
                    tools_->setup_humanoid_hand_item_drawables(*humanoid(), interpolation);
                !result)
                return std::unexpected(std::move(result.error()));
            auto const& directives = presentationHumanoidDirectives_;
            auto renderedResult = humanoid()->render(true, true, interpolation);
            if (!renderedResult)
                return std::unexpected(std::move(renderedResult.error()));
            auto const offset = position() + techController_->parent_offset();
            auto const anchor = as<LoungeAnchor>(movementController_->entity_anchor());
            bool const hasExtra = anchor && anchor->directives && !anchor->directives->empty();
            std::shared_ptr<ImageMetadataDatabase const> metadata;
            for (auto& drawable : *renderedResult) {
                drawable.translate(offset);
                if (!drawable.is_image() || (directives.empty() && !hasExtra))
                    continue;
                if (!metadata) {
                    auto loaded = root().content().get<ImageMetadataDatabase>();
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    metadata = std::move(*loaded);
                }
                auto& part = drawable.image_part();
                if (auto applied = part.add_directives_group(*metadata, directives, true); !applied)
                    return std::unexpected(std::move(applied.error()));
                if (hasExtra) {
                    if (auto applied = part.add_directives(*metadata, *anchor->directives, true);
                        !applied)
                        return std::unexpected(std::move(applied.error()));
                }
            }
            if (drawables.empty()) {
                drawables = std::move(*renderedResult);
            } else {
                drawables.reserve(drawables.size() + renderedResult->size() + tech->front.size() +
                                  status->front.size());
                drawables.append_range(std::move(*renderedResult));
            }
        }
        drawables.append_range(std::move(tech->front));
        drawables.append_range(std::move(status->front));
        auto rangeResult = in_tool_range();
        if (!rangeResult)
            return std::unexpected(std::move(rangeResult.error()));
        auto range = std::move(*rangeResult);
        auto previewsResult = tools_->render_object_previews(aimPosition_, walking_direction(),
                                                             range, favorite_color());
        if (!previewsResult)
            return std::unexpected(std::move(previewsResult.error()));
        auto previews = std::move(*previewsResult);
        drawables.append_range(std::move(previews));
    }
    auto effectsSample = effectsAnimator_->sample(interpolation);
    auto effectsResult = effectsSample.drawables(position());
    if (!effectsResult)
        return std::unexpected(std::move(effectsResult.error()));
    auto effects = std::move(*effectsResult);
    drawables.append_range(std::move(effects));
    return drawables;
}

std::expected<List<Particle>, StarException> Player::particles_() {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto generated =
        config_->splashConfig.generate_particles(position(), movementController_->velocity(),
                                                 currentWorld->get());
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    auto particles = std::move(*generated);
    particles.append_range(std::exchange(callbackParticles_, {}));
    particles.append_range(humanoidDynamicTarget_.pull_new_particles());
    particles.append_range(techController_->pull_new_particles());
    particles.append_range(statusController_->pull_new_particles());
    return particles;
}

std::expected<void, StarException> Player::add_particles(List<Particle> const& particles) {
    callbackParticles_.append_range(particles);
    return {};
}

std::expected<void, StarException> Player::add_sound(String const& sound, float volume,
                                                     float pitch) {
    callbackSounds_.emplace_back(sound, volume, pitch);
    return {};
}

std::expected<void, StarException>
Player::add_ephemeral_status_effects(List<EphemeralStatusEffect> const& statusEffects) {
    if (is_slave())
        return std::unexpected(PlayerException(
            "Adding status effects to an entity can only be done directly on the master entity."));
    return statusController_->add_ephemeral_effects(statusEffects);
}

std::expected<ActiveUniqueStatusEffectSummary, StarException>
Player::active_unique_status_effect_summary() const {
    return statusController_->active_unique_status_effect_summary();
}

std::expected<float, StarException> Player::power_multiplier() const {
    return statusController_->stat("powerMultiplier");
}

bool Player::is_dead() const {
    return !(Player::health() > 0.f);
}

std::expected<void, StarException> Player::kill() {
    return statusController_->set_resource("health", 0);
}

bool Player::wire_tool_in_use() const {
    return static_cast<bool>(as<WireTool>(tools_->primary_hand_item()));
}

void Player::set_wire_connector(
    std::optional<std::reference_wrapper<WireConnector>> wireConnector) const {
    if (auto wireTool = as<WireTool>(tools_->primary_hand_item()))
        wireTool->set_connector(wireConnector);
}

std::expected<List<Drawable>, StarException> Player::portrait(PortraitMode mode) const {
    AssetRenderScope rendering(entity_render_context(*this));
    if (is_perma_dead())
        return humanoid()->render_skull();
    if (invisible())
        return List<Drawable>{};
    if (!in_world()) {
        if (auto result = refresh_humanoid(); !result)
            return std::unexpected(std::move(result.error()));
    }
    return humanoid()->render_portrait(mode);
}

bool Player::underwater() const {
    if (!in_world())
        return false;
    return maybe_world()->get().liquid_level(Vec2I(position() + config_->underwaterSensor)).level >=
           config_->underwaterMinWaterLevel;
}

std::expected<List<LightSource>, StarException> Player::light_sources() const {
    return presentation_light_sources_(std::nullopt);
}

std::expected<List<LightSource>, StarException> Player::presentation_light_sources_(
    std::optional<std::reference_wrapper<RenderCallback>> renderer) const {
    auto const interpolation = renderer ? renderer->get().presentation().interpolation() : 1.f;
    List<LightSource> lights;
    if (auto result = tools_->append_light_sources(lights, renderer); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = statusController_->append_light_sources(lights, interpolation); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = techController_->append_light_sources(lights, interpolation); !result)
        return std::unexpected(std::move(result.error()));

    auto actor = humanoid();
    auto sample = actor->networked_animator()->get().sample(interpolation);
    if (auto prepared = actor->prepare_animator_pose(sample); !prepared)
        return std::unexpected(std::move(prepared.error()));
    if (auto result = sample.append_light_sources(lights); !result)
        return std::unexpected(std::move(result.error()));
    return lights;
}

RectF Player::meta_bound_box() const {
    return config_->metaBoundBox;
}

std::expected<std::optional<HitType>, StarException>
Player::query_hit(DamageSource const& source) const {
    if (!in_world() || is_dead() || isAdmin_ || is_teleporting() ||
        statusController_->stat_positive("invulnerable"))
        return std::optional<HitType>{};
    auto shieldResult = tools_->query_shield_hit(source);
    if (!shieldResult)
        return std::unexpected(std::move(shieldResult.error()));
    auto shield = std::move(*shieldResult);
    if (shield)
        return std::optional<HitType>{HitType::ShieldHit};
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    auto intersectsResult =
        source.intersects_with_poly(currentWorld.geometry(), movementController_->collision_body());
    if (!intersectsResult)
        return std::unexpected(std::move(intersectsResult.error()));
    auto intersects = std::move(*intersectsResult);
    if (intersects)
        return std::optional<HitType>{HitType::Hit};
    return std::optional<HitType>{};
}

std::expected<std::optional<PolyF>, StarException> Player::hit_poly() const {
    return movementController_->collision_body();
}

std::expected<List<DamageNotification>, StarException>
Player::apply_damage(DamageRequest const& request) {
    if (!in_world() || is_dead() || isAdmin_)
        return {};

    return statusController_->apply_damage_request(request);
}

std::expected<List<DamageNotification>, StarException> Player::self_damage_notifications() {
    return statusController_->pull_self_damage_notifications();
}

std::expected<void, StarException> Player::hit_other(EntityId targetEntityId,
                                                     DamageRequest const& damageRequest) {
    if (!is_master())
        return {};
    statusController_->hit_other(targetEntityId, damageRequest);
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    if (as<DamageBarEntity>(currentWorld.entity(targetEntityId))) {
        lastDamagedOtherTimer_ = 0;
        lastDamagedTarget_ = targetEntityId;
    }
    return {};
}

std::expected<void, StarException> Player::damaged_other(DamageNotification const& damage) {
    if (is_master())
        statusController_->damaged_other(damage);
    return {};
}

std::expected<List<DamageSource>, StarException> Player::damage_sources() const {
    return damageSources_;
}

std::expected<bool, StarException> Player::should_destroy() const {
    return is_dead();
}

std::expected<void, StarException>
Player::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    state_ = State::Idle;
    emoteState_ = HumanoidEmote::Idle;
    if (renderCallback && deathParticleBurst_.get()) {
        auto const& burst = *deathParticleBurst_.get();
        auto particles = humanoid()->particles(burst);
        if (!particles) {
            (void)root().logger().warn("Skipping player death particles '{}': {}", burst,
                                       particles.error().what());
        } else if (auto added =
                       renderCallback->get().add_particles(std::move(*particles), position());
                   !added) {
            (void)root().logger().warn("Skipping player death particles '{}': {}", burst,
                                       added.error().what());
        }
    }
    if (is_master()) {
        log_.record_death();
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto& currentWorld = currentWorldResult->get();
        auto disabledResult = currentWorld.disable_death_drops();
        if (!disabledResult)
            return std::unexpected(std::move(disabledResult.error()));
        if (!*disabledResult) {
            auto const& policy = modeConfig_.deathDropPolicy;
            if (policy.drops_all()) {
                if (auto result = drop_everything(); !result)
                    return std::unexpected(std::move(result.error()));
            } else {
                auto types = policy.selected_types();
                if (!types)
                    return std::unexpected(std::move(types.error()));
                if (*types) {
                    auto database = root().content().get<ItemDatabase>();
                    if (!database)
                        return std::unexpected(std::move(database.error()));
                    auto& itemDatabase = **database;
                    if (auto result = drop_selected_items(
                            [types = **types, &itemDatabase](std::shared_ptr<Item> const& item)
                                -> std::expected<bool, StarException> {
                                auto type = itemDatabase.item_type(item->name());
                                if (!type)
                                    return std::unexpected(std::move(type.error()));
                                return types.contains(*type);
                            });
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
            }
        }
    }
    songbook_->stop();
    return {};
}

std::optional<EntityAnchorState> Player::lounging_in() const {
    if (is<LoungeAnchor>(movementController_->entity_anchor()))
        return movementController_->anchor_state();
    return {};
}

std::expected<bool, StarException> Player::lounge(EntityId loungeableEntityId,
                                                  std::size_t anchorIndex) {
    if (!can_use_tool())
        return false;
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    auto loungeableEntity = currentWorld.get<LoungeableEntity>(loungeableEntityId);
    if (!loungeableEntity || anchorIndex >= loungeableEntity->anchor_count())
        return false;
    auto loungersResult = loungeableEntity->entities_lounging_in(anchorIndex);
    if (!loungersResult)
        return std::unexpected(std::move(loungersResult.error()));
    auto loungers = std::move(*loungersResult);
    if (!loungers.empty())
        return false;
    auto anchorResult = loungeableEntity->lounge_anchor(anchorIndex);
    if (!anchorResult)
        return std::unexpected(std::move(anchorResult.error()));
    auto anchor = std::move(*anchorResult);
    if (!anchor)
        return false;
    state_ = State::Lounge;
    if (auto result = movementController_->set_anchor_state({loungeableEntityId, anchorIndex});
        !result)
        return std::unexpected(std::move(result.error()));
    return true;
}

std::expected<void, StarException> Player::stop_lounging() {
    if (lounging_in()) {
        {
            if (auto result = movementController_->reset_anchor_state(); !result)
                return std::unexpected(std::move(result.error()));
        }
        state_ = State::Idle;
        {
            if (auto result = statusController_->set_persistent_effects("lounging", {}); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

Vec2F Player::position() const {
    return movementController_->position();
}

Vec2F Player::velocity() const {
    return movementController_->velocity();
}

std::expected<Vec2F, StarException> Player::mouth_offset(bool ignoreAdjustments) const {
    auto offsetResult = humanoid()->mouth_offset(ignoreAdjustments);
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    return Vec2F(offset[0] * numerical_direction(facing_direction()), offset[1]);
}

std::expected<Vec2F, StarException> Player::feet_offset() const {
    auto offsetResult = humanoid()->feet_offset();
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    return Vec2F(offset[0] * numerical_direction(facing_direction()), offset[1]);
}

std::expected<Vec2F, StarException> Player::head_armor_offset() const {
    auto offsetResult = humanoid()->head_armor_offset();
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    return Vec2F(offset[0] * numerical_direction(facing_direction()), offset[1]);
}

std::expected<Vec2F, StarException> Player::chest_armor_offset() const {
    auto offsetResult = humanoid()->chest_armor_offset();
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    return Vec2F(offset[0] * numerical_direction(facing_direction()), offset[1]);
}

std::expected<Vec2F, StarException> Player::back_armor_offset() const {
    auto offsetResult = humanoid()->back_armor_offset();
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    return Vec2F(offset[0] * numerical_direction(facing_direction()), offset[1]);
}

std::expected<Vec2F, StarException> Player::legs_armor_offset() const {
    auto offsetResult = humanoid()->legs_armor_offset();
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    return Vec2F(offset[0] * numerical_direction(facing_direction()), offset[1]);
}

std::expected<Vec2F, StarException> Player::mouth_position() const {
    return mouth_position(true);
}

std::expected<Vec2F, StarException> Player::mouth_position(bool ignoreAdjustments) const {
    auto offsetResult = mouth_offset(ignoreAdjustments);
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    return position() + offset;
}

RectF Player::collision_area() const {
    return movementController_->collision_poly().bounding_box();
}

std::expected<void, StarException> Player::revive(Vec2F const& footPosition) {
    if (!is_dead())
        return {};
    state_ = State::Idle;
    emoteState_ = HumanoidEmote::Idle;
    if (auto result = synchronize_equipment_status_effects(*armor_, *tools_, *statusController_);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = statusController_->reset_all_resources(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = statusController_->clear_ephemeral_effects(); !result)
        return std::unexpected(std::move(result.error()));
    end_primary_fire();
    end_alt_fire();
    end_trigger();
    effectEmitter_->reset();
    auto offsetResult = feet_offset();
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    reset_presentation();
    movementController_->set_position(footPosition - offset);
    movementController_->set_velocity(Vec2F());
    if (auto result = techController_->reload_tech(); !result)
        return std::unexpected(std::move(result.error()));
    float moneyCost = inventory_->currency("money") * modeConfig_.reviveCostPercentile;
    inventory_->consume_currency("money",
                                 std::min(static_cast<std::uint64_t>(std::round(moneyCost)),
                                          inventory_->currency("money")));
    return {};
}

bool Player::shifting() const {
    return shifting_;
}

void Player::set_shifting(bool shifting) {
    shifting_ = shifting;
}

std::expected<void, StarException> Player::special(int specialKey) {
    auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor());
    if (loungeAnchor && loungeAnchor->controllable) {
        auto anchorState = movementController_->anchor_state();
        if (!anchorState)
            return std::unexpected(PlayerException("Player lounge anchor has no anchor state"));
        {
            auto currentWorldResult = world();
            if (!currentWorldResult)
                return std::unexpected(std::move(currentWorldResult.error()));
            auto& currentWorld = currentWorldResult->get();
            if (auto loungeableEntity = currentWorld.get<LoungeableEntity>(anchorState->entityId)) {
                if (specialKey == 1)
                    return loungeableEntity->lounge_control(anchorState->positionIndex,
                                                            LoungeControl::Special1);
                if (specialKey == 2)
                    return loungeableEntity->lounge_control(anchorState->positionIndex,
                                                            LoungeControl::Special2);
                if (specialKey == 3)
                    return loungeableEntity->lounge_control(anchorState->positionIndex,
                                                            LoungeControl::Special3);
                return {};
            }
        }
    }
    techController_->special(specialKey);
    return {};
}

void Player::set_move_vector(Vec2F const& vec) {
    moveVector_ = vec;
}

static constexpr std::uint8_t move_control_bit(MoveControlType move) {
    return static_cast<std::uint8_t>(1u << std::to_underlying(move));
}

void Player::move_left() {
    pendingMoves_ |= move_control_bit(MoveControlType::Left);
}

void Player::move_right() {
    pendingMoves_ |= move_control_bit(MoveControlType::Right);
}

void Player::move_up() {
    pendingMoves_ |= move_control_bit(MoveControlType::Up);
}

void Player::move_down() {
    pendingMoves_ |= move_control_bit(MoveControlType::Down);
}

void Player::jump() {
    pendingMoves_ |= move_control_bit(MoveControlType::Jump);
}

std::expected<void, StarException> Player::drop_item() {
    auto currentWorld = maybe_world();
    if (!currentWorld || !can_use_tool())
        return {};
    Vec2F throwDirection = currentWorld->get().geometry().diff(aimPosition_, position());
    auto primarySlotResult = inventory_->primary_held_slot();
    if (!primarySlotResult)
        return std::unexpected(std::move(primarySlotResult.error()));
    auto primarySlot = std::move(*primarySlotResult);
    auto secondarySlotResult = inventory_->secondary_held_slot();
    if (!secondarySlotResult)
        return std::unexpected(std::move(secondarySlotResult.error()));
    auto secondarySlot = std::move(*secondarySlotResult);
    for (auto const& throwSlot : {primarySlot, secondarySlot}) {
        if (throwSlot) {
            auto dropResult = inventory_->take_slot(*throwSlot);
            if (!dropResult)
                return std::unexpected(std::move(dropResult.error()));
            auto drop = std::move(*dropResult);
            if (drop) {
                auto entityResult =
                    ItemDrop::throw_drop(root(), drop, position(), velocity(), throwDirection);
                if (!entityResult)
                    return std::unexpected(std::move(entityResult.error()));
                auto entity = std::move(*entityResult);
                return currentWorld->get().add_entity(std::move(entity));
            }
        }
    }
    return {};
}

std::optional<Player::PresentationMessage> Player::presentation_message(String const& message) {
    if (message == "playCinematic")
        return PresentationMessage::Cinematic;
    if (message == "playAltMusic")
        return PresentationMessage::PlayMusic;
    if (message == "stopAltMusic")
        return PresentationMessage::StopMusic;
    return {};
}

std::expected<std::optional<String>, StarException>
Player::process_presentation_message(Root& root, PresentationMessage message, JsonArray const& args,
                                     std::optional<std::reference_wrapper<Player>> recipient) {
    std::shared_ptr<Assets const> assets;
    auto checkPath =
        [&](String const& path) -> std::expected<std::optional<String>, StarException> {
        auto locator = AssetPath::split(path);
        if (locator.basePath.empty() || !locator.directives.empty() ||
            (locator.subPath && message != PresentationMessage::Cinematic))
            return Star::format("Invalid presentation asset path '{}'", path);
        if (!assets) {
            auto loaded = root.assets();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            assets = std::move(*loaded);
        }
        // asset_exists only validates/folds the supplied UTF-8 key and probes the index.
        auto exists = assets->asset_exists(locator.basePath);
        if (!exists)
            return String(exists.error().what());
        if (!*exists)
            return Star::format("Unknown presentation asset '{}'", path);
        return {};
    };

    if (message == PresentationMessage::Cinematic) {
        if (args.empty() ||
            !(args[0].is_type(Json::Type::Object) || args[0].is_type(Json::Type::String)))
            return String("playCinematic requires an object or an asset path");
        bool unique = false;
        if (args.size() > 1) {
            auto value = args[1].as<bool>();
            if (!value)
                return String("playCinematic unique must be a boolean");
            unique = *value;
        }
        if (args[0].is_type(Json::Type::String)) {
            auto path = args[0].string_ptr();
            if (!path)
                return std::unexpected(std::move(path.error()));
            auto checked = checkPath(**path);
            if (!checked || *checked)
                return checked;
        }
        if (recipient) {
            auto queued = recipient->get().set_pending_cinematic(args[0], unique);
            if (!queued)
                return std::unexpected(std::move(queued.error()));
        }
        return {};
    }

    AltMusicRequest request;
    bool play = message == PresentationMessage::PlayMusic;
    std::size_t fadeIndex = play ? 1 : 0;
    if (args.size() > fadeIndex) {
        auto fade = args[fadeIndex].as<double>();
        if (!fade || !is_finite(*fade) || *fade < 0 || *fade > std::numeric_limits<float>::max())
            return String("Music fade time must be a finite nonnegative duration");
        request.fadeTime = static_cast<float>(*fade);
    }
    if (play) {
        if (args.empty())
            return String("playAltMusic requires a track or playlist");
        if (args.size() > 2) {
            auto loops = args[2].as<std::int64_t>();
            if (!loops || !std::in_range<int>(*loops))
                return String("playAltMusic loops must fit in an integer");
            request.loops = static_cast<int>(*loops);
        }
        if (recipient)
            request.tracks.emplace();
        auto track = [&](Json const& value) -> std::expected<std::optional<String>, StarException> {
            auto path = value.string_ptr();
            if (!path)
                return String("playAltMusic tracks must be asset paths");
            auto checked = checkPath(**path);
            if (checked && !*checked && recipient)
                request.tracks->push_back(**path);
            return checked;
        };
        if (args[0].is_type(Json::Type::Array)) {
            auto tracks = args[0].array_ptr();
            if (!tracks)
                return std::unexpected(std::move(tracks.error()));
            if (recipient)
                request.tracks->reserve((*tracks)->size());
            for (auto const& value : **tracks) {
                auto checked = track(value);
                if (!checked || *checked)
                    return checked;
            }
        } else {
            auto checked = track(args[0]);
            if (!checked || *checked)
                return checked;
        }
    }
    if (recipient)
        recipient->get().pendingAltMusic_ = std::move(request);
    return {};
}

MessageResponseResult Player::receive_message(ConnectionId fromConnection, String const& message,
                                              JsonArray const& args) {
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    bool localMessage = fromConnection == currentWorld.connection();
    if (message == "queueRadioMessage" && !args.empty()) {
        float delay = 0;
        if (args.size() > 1 && args[1].can_convert(Json::Type::Float)) {
            auto valueResult = args[1].as<float>();
            if (!valueResult)
                return std::unexpected(std::move(valueResult.error()));
            auto value = std::move(*valueResult);
            delay = value;
        }
        auto checked = process_radio_message_(args[0], delay);
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        if (*checked)
            return ChainableJsonMessageResponse(
                RpcPromise<Json>::make_failed(std::move(**checked)));
        return ChainableJsonMessageResponse(Json{});
    } else if (message == "warp") {
        std::optional<String> animation;
        if (args.size() > 1) {
            auto valueResult = args[1].as<String>();
            if (!valueResult)
                return std::unexpected(std::move(valueResult.error()));
            auto value = std::move(*valueResult);
            animation = std::move(value);
        }
        bool deploy = false;
        if (args.size() > 2) {
            auto valueResult = args[2].as<bool>();
            if (!valueResult)
                return std::unexpected(std::move(valueResult.error()));
            auto value = std::move(*valueResult);
            deploy = value;
        }
        auto actionResult = args.get(0).as<String>();
        if (!actionResult)
            return std::unexpected(std::move(actionResult.error()));
        auto action = std::move(*actionResult);
        set_pending_warp(action, animation, deploy);
    } else if (message == "interruptRadioMessage") {
        interruptRadioMessage_ = true;
    } else if (auto presentation = presentation_message(message)) {
        auto checked = process_presentation_message(root(), *presentation, args, std::ref(*this));
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        if (*checked)
            return ChainableJsonMessageResponse(
                RpcPromise<Json>::make_failed(std::move(**checked)));
        return ChainableJsonMessageResponse(Json{});
    } else if (message == "recordEvent") {
        auto eventJsonResult = args.at(0);
        if (!eventJsonResult)
            return std::unexpected(std::move(eventJsonResult.error()));
        auto const& eventJson = eventJsonResult->get();
        auto fieldsResult = args.at(1);
        if (!fieldsResult)
            return std::unexpected(std::move(fieldsResult.error()));
        auto const& fields = fieldsResult->get();
        auto eventResult = eventJson.as<String>();
        if (!eventResult)
            return std::unexpected(std::move(eventResult.error()));
        auto event = std::move(*eventResult);
        statistics()->record_event(std::move(event), fields);
    } else if (message == "addCollectable") {
        auto collectionResult = args.get(0).as<String>();
        if (!collectionResult)
            return std::unexpected(std::move(collectionResult.error()));
        auto collection = std::move(*collectionResult);
        auto collectableResult = args.get(1).as<String>();
        if (!collectableResult)
            return std::unexpected(std::move(collectableResult.error()));
        auto collectable = std::move(*collectableResult);
        auto databaseResult = root().content().get<CollectionDatabase>();
        if (!databaseResult)
            return std::unexpected(std::move(databaseResult.error()));
        auto database = std::move(*databaseResult);
        if (database->contains(collection, collectable)) {
            if (auto result = add_collectable(collection, collectable); !result)
                return std::unexpected(std::move(result.error()));
        }
    } else {
        if (auto response = tools_->receive_message(message, localMessage, args);
            !response || *response)
            return response;
        if (auto response = statusController_->receive_message(message, localMessage, args);
            !response || *response)
            return response;
        if (auto response = companions_->receive_message(message, localMessage, args);
            !response || *response)
            return response;
        if (auto response = deployment_->receive_message(message, localMessage, args);
            !response || *response)
            return response;
        if (auto response = techController_->receive_message(message, localMessage, args);
            !response || *response)
            return response;
        if (auto response = questManager_->receive_message(message, localMessage, args);
            !response || *response)
            return response;
        for (auto const& entry : genericScriptContexts_) {
            auto response = entry.second->handle_message(message, localMessage, args);
            if (!response || *response)
                return response;
        }
    }
    return std::nullopt;
}

std::expected<void, StarException> Player::update(float dt, std::uint64_t) {
    // Scan callbacks are synchronous. A nested tick must not run ahead of the
    // in-flight delivery or its continuation after a world transition.
    if (inspectionDelivery_.delivering())
        return {};
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    movementController_->set_timestep(dt);

    // Player scripts run after movement but before the tool tick. Preserve
    // current input for tools, and keep newly issued moves for the next tick.
    for (auto moves = std::exchange(pendingMoves_, 0); moves != 0; moves &= moves - 1)
        tickMoves_.add(static_cast<MoveControlType>(std::countr_zero(moves)));

    if (is_master()) {
        // Requests from postUpdate, messages before this tick, or a prior world
        // must not outlive the generic update that actually refreshes them.
        controlMovementState_.reset();
        if (emoteCooldownTimer_.tick(dt))
            emoteState_ = HumanoidEmote::Idle;
        dance_.tick(dt);

        if (chatMessageUpdated_) {
            auto state = EmoteProcessor::detect_chat_emote(root(), chatMessage_);
            if (!state)
                return std::unexpected(std::move(state.error()));
            if (*state != HumanoidEmote::Idle)
                add_emote(*state);
            chatMessageUpdated_ = false;
        }

        if (blinkCooldownTimer_.tick(dt)) {
            auto const& range = config_->blinkInterval;
            auto blinkIntervalResult = root().random().uniform_float(range[0], range[1]);
            if (!blinkIntervalResult)
                return std::unexpected(std::move(blinkIntervalResult.error()));
            auto blinkInterval = std::move(*blinkIntervalResult);
            blinkCooldownTimer_ = GameTimer(blinkInterval);
            auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor());
            if (emoteState_ == HumanoidEmote::Idle && (!loungeAnchor || !loungeAnchor->emote))
                add_emote(HumanoidEmote::Blink);
        }

        lastDamagedOtherTimer_ += dt;

        if (movementController_->zero_g())
            movementController_->control_parameters(config_->zeroGMovementParameters);

        if (is_teleporting()) {
            teleportTimer_ -= dt;
            if (teleportTimer_ <= 0 && state_ == State::TeleportIn) {
                state_ = State::Idle;
                {
                    if (auto result = effectsAnimator_->burst_particle_emitter(
                            teleportAnimationType_ + "Burst");
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
            }
        }

        if (!is_teleporting()) {
            {
                if (auto result = process_controls_(); !result)
                    return std::unexpected(std::move(result.error()));
            }

            {
                if (auto result = questManager_->update(dt); !result)
                    return std::unexpected(std::move(result.error()));
            }
            {
                if (auto result = companions_->update(dt); !result)
                    return std::unexpected(std::move(result.error()));
            }
            {
                if (auto result = deployment_->update(dt, position()); !result)
                    return std::unexpected(std::move(result.error()));
            }

            // Keep the existing input cutoff. A failed eligible edge retries before
            // a newer press queued by a callback after this point.
            if (!useEdgeReady_)
                useEdgeReady_ = std::exchange(useEdgePending_, false);

            {
                if (auto result = inventory_->cleanup(); !result)
                    return std::unexpected(std::move(result.error()));
            }
            {
                if (auto result = refresh_equipment(); !result)
                    return std::unexpected(std::move(result.error()));
            }

            auto conflictingAnchorResult = in_conflicting_lounge_anchor();
            if (!conflictingAnchorResult)
                return std::unexpected(std::move(conflictingAnchorResult.error()));
            auto conflictingAnchor = std::move(*conflictingAnchorResult);
            if (conflictingAnchor) {
                if (auto result = movementController_->reset_anchor_state(); !result)
                    return std::unexpected(std::move(result.error()));
            }

            if (state_ == State::Lounge) {
                if (auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor())) {
                    {
                        if (auto result = statusController_
                                              ->set_persistent_effects("lounging",
                                                                       loungeAnchor->statusEffects);
                            !result)
                            return std::unexpected(std::move(result.error()));
                    }
                    {
                        if (auto result = add_effect_emitters(loungeAnchor->effectEmitters);
                            !result)
                            return std::unexpected(std::move(result.error()));
                    }
                    if (loungeAnchor->emote) {
                        if (auto result = request_emote(*loungeAnchor->emote); !result)
                            return std::unexpected(std::move(result.error()));
                    }

                    // Equipment refresh has already restored inventory cosmetics for this tick.
                    auto const& overrides = loungeAnchor->armorCosmeticOverrides;
                    if (!overrides.empty()) {
                        if (auto result =
                                apply_lounge_cosmetic_overrides(root(), overrides, *armor_);
                            !result)
                            return std::unexpected(std::move(result.error()));
                    }
                } else {
                    state_ = State::Idle;
                    {
                        if (auto result = movementController_->reset_anchor_state(); !result)
                            return std::unexpected(std::move(result.error()));
                    }
                }
            } else {
                {
                    if (auto result = movementController_->reset_anchor_state(); !result)
                        return std::unexpected(std::move(result.error()));
                }
                {
                    if (auto result = statusController_->set_persistent_effects("lounging", {});
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
            }

            if (!force_nude()) {
                if (auto result = armor_->effects(*effectEmitter_); !result)
                    return std::unexpected(std::move(result.error()));
            }

            {
                if (auto result = tools_->effects(*effectEmitter_); !result)
                    return std::unexpected(std::move(result.error()));
            }

            auto aimRelative =
                currentWorld.geometry()
                    .diff(aimPosition_, position());  // dumb, but due to how things are ordered
            {
                if (auto result = movementController_->tick_master(dt); !result)
                    return std::unexpected(std::move(result.error()));
            }
            aimPosition_ = position() + aimRelative;  // it's gonna have to be like this for now

            {
                if (auto result = techController_->tick_master(dt); !result)
                    return std::unexpected(std::move(result.error()));
            }

            for (auto&& p : genericScriptContexts_) {
                if (auto result = p.second->update(p.second->update_dt(dt)); !result)
                    return std::unexpected(std::move(result.error()));
            }

            if (useEdgeReady_) {
                auto anchor = as<LoungeAnchor>(movementController_->entity_anchor());
                bool toolAvailable = can_use_tool();
                if (anchor && (!toolAvailable || anchor->controllable)) {
                    if (auto result = movementController_->reset_anchor_state(); !result)
                        return std::unexpected(std::move(result.error()));
                } else if (toolAvailable) {
                    auto target = best_interaction_entity(true);
                    if (!target)
                        return std::unexpected(std::move(target.error()));
                    if (*target) {
                        if (auto result = dispatch_use_interaction_(*target); !result)
                            return std::unexpected(std::move(result.error()));
                    }
                }
                useEdgeReady_ = false;
            }

            if (auto result =
                    synchronize_equipment_status_effects(*armor_, *tools_, *statusController_);
                !result)
                return std::unexpected(std::move(result.error()));

            if (auto result = techController_->sync_equipped_tech(techs_.equipped_techs()); !result)
                return std::unexpected(std::move(result.error()));

            if (!is_dead()) {
                if (auto result = statusController_->tick_master(dt); !result)
                    return std::unexpected(std::move(result.error()));
            }

            if (!modeConfig_.hunger) {
                if (auto result = statusController_->reset_resource("food"); !result)
                    return std::unexpected(std::move(result.error()));
            }

            if (!(statusController_->actor_resource(StatusController::ActorResource::Food) > 0.f)) {
                if (auto result =
                        statusController_->set_persistent_effects("hunger",
                                                                  config_->foodEmptyStatusEffects);
                    !result)
                    return std::unexpected(std::move(result.error()));
            } else {
                auto foodResult = statusController_->resource_percentage("food");
                if (!foodResult)
                    return std::unexpected(std::move(foodResult.error()));
                auto food = std::move(*foodResult);
                if (food.value_or(0.0f) <= config_->foodLowThreshold) {
                    if (auto result =
                            statusController_
                                ->set_persistent_effects("hunger", config_->foodLowStatusEffects);
                        !result)
                        return std::unexpected(std::move(result.error()));
                } else {
                    if (auto result = statusController_->set_persistent_effects("hunger", {});
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
            }

            auto retained = delayedRadioMessages_.begin();
            auto const end = delayedRadioMessages_.end();
            for (auto entry = retained; entry != end; ++entry) {
                auto& [timer, message] = *entry;
                if (timer.tick(dt)) {
                    enqueue_radio_message_(std::move(message));
                } else {
                    if (retained != entry)
                        *retained = std::move(*entry);
                    ++retained;
                }
            }
            if (retained != end)
                delayedRadioMessages_.erase(retained, end);
        }

        if (isAdmin_) {
            {
                if (auto result = statusController_->reset_resource("health"); !result)
                    return std::unexpected(std::move(result.error()));
            }
            {
                if (auto result = statusController_->reset_resource("energy"); !result)
                    return std::unexpected(std::move(result.error()));
            }
            {
                if (auto result = statusController_->reset_resource("food"); !result)
                    return std::unexpected(std::move(result.error()));
            }
            {
                if (auto result = statusController_->reset_resource("breath"); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }

        log_.add_play_time(root().timing().time_step());

        if (ageItemsTimer_.wrap_tick(dt)) {
            auto itemDatabaseResult = root().content().get<ItemDatabase>();
            if (!itemDatabaseResult)
                return std::unexpected(std::move(itemDatabaseResult.error()));
            auto itemDatabase = std::move(*itemDatabaseResult);
            if (auto result = inventory_->for_each_item(
                    [&](InventorySlot const&,
                        std::shared_ptr<Item>& item) -> std::expected<void, StarException> {
                        if (auto result = itemDatabase->age_item(item, ageItemsTimer_.duration);
                            !result)
                            return std::unexpected(std::move(result.error()));
                        return {};
                    });
                !result)
                return std::unexpected(std::move(result.error()));
        }

        auto scans = inspectionDelivery_.deliver(
            [&](InspectionTool::ScanEvent const& event) -> std::expected<void, StarException> {
                auto dispatched =
                    questManager_->receive_message("objectScanned", true,
                                                   {event.objectName, event.entityId});
                if (!dispatched)
                    return std::unexpected(std::move(dispatched.error()));
                return {};
            },
            [&](String const& name) { log_.add_scanned_object(name); },
            [&](String const& message) {
                return add_chat_message(message,
                                        JsonObject{
                                            {"message",
                                             JsonObject{{"context",
                                                         JsonObject{{"mode", "RadioMessage"}}},
                                                        {"fromConnection",
                                                         currentWorld.connection()},
                                                        {"text", message}}}});
            });
        if (!scans)
            return std::unexpected(std::move(scans.error()));
        if (!*scans)
            return {};

        auto interestingObjects = questManager_->interesting_objects();
        if (!interestingObjects)
            return std::unexpected(std::move(interestingObjects.error()));
        interestingObjects_ = std::move(*interestingObjects);

    } else {
        {
            if (auto result = netGroup_.tick_net_interpolation(dt); !result)
                return std::unexpected(std::move(result.error()));
        }
        {
            if (auto result = movementController_->tick_slave(dt); !result)
                return std::unexpected(std::move(result.error()));
        }
        {
            if (auto result = techController_->tick_slave(dt); !result)
                return std::unexpected(std::move(result.error()));
        }
        {
            if (auto result = statusController_->tick_slave(dt); !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    update_movement_animation_state_();

    humanoid()->set_rotation(movementController_->rotation());

    bool suppressedItems = !can_use_tool();

    auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor());
    if (loungeAnchor && loungeAnchor->dance) {
        if (auto result = humanoid()->set_dance(*loungeAnchor->dance); !result)
            return std::unexpected(std::move(result.error()));
    } else if (dance_.name) {
        if (auto result = humanoid()->set_dance(dance_.name); !result)
            return std::unexpected(std::move(result.error()));
    } else {
        bool clearDance =
            !suppressedItems && (tools_->primary_hand_item() || tools_->alt_hand_item());
        if (!clearDance) {
            auto cyclicOrEnded = humanoid()->dance_cyclic_or_ended();
            if (!cyclicOrEnded)
                return std::unexpected(std::move(cyclicOrEnded.error()));
            clearDance = *cyclicOrEnded || movementController_->running();
        }
        if (clearDance) {
            if (auto result = humanoid()->set_dance({}); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    bool isClient = currentWorld.is_client();

    tools_->suppress_items(suppressedItems);
    {
        auto result = tools_->tick(dt, shifting_, tickMoves_);
        // Take ownership before a later equipment refresh can detach either tool.
        if (is_master()) {
            for (auto const& tool : {tools_->primary_hand_item(), tools_->alt_hand_item()})
                if (auto scanner = as<InspectionTool>(tool))
                    inspectionDelivery_.append(scanner->take_inspection_results());
        }
        if (!result)
            return std::unexpected(std::move(result.error()));
    }

    Direction facingDirection = movementController_->facing_direction();

    auto overrideFacingDirectionResult =
        tools_->setup_humanoid_hand_items(*humanoid(), position(), aimPosition_);
    if (!overrideFacingDirectionResult)
        return std::unexpected(std::move(overrideFacingDirectionResult.error()));
    auto overrideFacingDirection = std::move(*overrideFacingDirectionResult);
    if (!lounging_in() && overrideFacingDirection)
        movementController_->control_face(facingDirection = *overrideFacingDirection);

    humanoid()->set_facing_direction(facingDirection);
    Direction movingDirection = movementController_->moving_direction();
    if (movementAnimationState_) {
        auto tangent = Vec2F::with_angle(movementController_->rotation());
        auto velocity = movementController_->velocity();
        float tangentVelocity = velocity.x() * tangent.x() + velocity.y() * tangent.y();
        movingDirection = tangentVelocity == 0.f  ? facingDirection
                          : tangentVelocity < 0.f ? Direction::Left
                                                  : Direction::Right;
    }
    if (is_master())
        movementController_->set_network_moving_direction(
            movementAnimationState_ ? std::optional(movingDirection) : std::nullopt);
    if (auto result = humanoid()->set_moving_backwards(facingDirection != movingDirection); !result)
        return std::unexpected(std::move(result.error()));

    {
        if (auto result = refresh_humanoid(); !result)
            return std::unexpected(std::move(result.error()));
    }

    auto scale = Mat3F::scaling(Vec2F(facingDirection == Direction::Right ? 1.f : -1.f, 1.f));
    {
        if (auto result = effectsAnimator_->set_transformation_group("flip", scale); !result)
            return std::unexpected(std::move(result.error()));
    }

    if (state_ == State::Walk || state_ == State::Run) {
        if ((footstepTimer_ += dt) > config_->footstepTiming) {
            footstepPending_ = true;
            footstepTimer_ = 0.0;
        }
    }

    if (isClient) {
        {
            if (auto result = effectsAnimator_->update(dt, std::ref(effectsAnimatorDynamicTarget_));
                !result)
                return std::unexpected(std::move(result.error()));
        }
        effectsAnimatorDynamicTarget_.update_position(position() +
                                                      techController_->parent_offset());
    } else {
        {
            if (auto result = effectsAnimator_->update(dt, std::nullopt); !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    if (!is_teleporting()) {
        if (auto result = process_state_changes_(dt); !result)
            return std::unexpected(std::move(result.error()));
    }

    auto damageSourcesResult = tools_->damage_sources();
    if (!damageSourcesResult)
        return std::unexpected(std::move(damageSourcesResult.error()));
    auto damageSources = std::move(*damageSourcesResult);
    damageSources_ = std::move(damageSources);
    for (auto& damageSource : damageSources_) {
        damageSource.sourceEntityId = entity_id();
        damageSource.team = get_team();
    }

    {
        if (auto result = songbook_->update(*entity_mode(), currentWorld); !result)
            return std::unexpected(std::move(result.error()));
    }

    effectEmitter_->set_source_position("normal", position());
    auto mouthOffsetResult = mouth_offset(true);
    if (!mouthOffsetResult)
        return std::unexpected(std::move(mouthOffsetResult.error()));
    auto mouthOffset = std::move(*mouthOffsetResult);
    effectEmitter_->set_source_position("mouth", mouthOffset + position());
    auto feetOffsetResult = feet_offset();
    if (!feetOffsetResult)
        return std::unexpected(std::move(feetOffsetResult.error()));
    auto feetOffset = std::move(*feetOffsetResult);
    effectEmitter_->set_source_position("feet", feetOffset + position());
    auto headArmorOffsetResult = head_armor_offset();
    if (!headArmorOffsetResult)
        return std::unexpected(std::move(headArmorOffsetResult.error()));
    auto headArmorOffset = std::move(*headArmorOffsetResult);
    effectEmitter_->set_source_position("headArmor", headArmorOffset + position());
    auto chestArmorOffsetResult = chest_armor_offset();
    if (!chestArmorOffsetResult)
        return std::unexpected(std::move(chestArmorOffsetResult.error()));
    auto chestArmorOffset = std::move(*chestArmorOffsetResult);
    effectEmitter_->set_source_position("chestArmor", chestArmorOffset + position());
    auto legsArmorOffsetResult = legs_armor_offset();
    if (!legsArmorOffsetResult)
        return std::unexpected(std::move(legsArmorOffsetResult.error()));
    auto legsArmorOffset = std::move(*legsArmorOffsetResult);
    effectEmitter_->set_source_position("legsArmor", legsArmorOffset + position());
    auto backArmorOffsetResult = back_armor_offset();
    if (!backArmorOffsetResult)
        return std::unexpected(std::move(backArmorOffsetResult.error()));
    auto backArmorOffset = std::move(*backArmorOffsetResult);
    effectEmitter_->set_source_position("backArmor", backArmorOffset + position());

    auto primaryOffsetResult = hand_position(ToolHand::Primary);
    if (!primaryOffsetResult)
        return std::unexpected(std::move(primaryOffsetResult.error()));
    auto primaryOffset = std::move(*primaryOffsetResult);
    effectEmitter_->set_source_position("primary", primaryOffset + position());
    auto altOffsetResult = hand_position(ToolHand::Alt);
    if (!altOffsetResult)
        return std::unexpected(std::move(altOffsetResult.error()));
    auto altOffset = std::move(*altOffsetResult);
    effectEmitter_->set_source_position("alt", altOffset + position());

    effectEmitter_->set_direction(facingDirection);

    {
        if (auto result = effectEmitter_->tick(dt, *entity_mode()); !result)
            return std::unexpected(std::move(result.error()));
    }

    if (isClient) {
        bool calculateHeadRotation = is_master();
        if (!calculateHeadRotation) {
            auto headRotationPropertyResult = get_secret_property("humanoid.headRotation");
            if (!headRotationPropertyResult)
                return std::unexpected(std::move(headRotationPropertyResult.error()));
            auto headRotationProperty = std::move(*headRotationPropertyResult);
            if (headRotationProperty.is_type(Json::Type::Float)) {
                auto rotationResult = headRotationProperty.as<float>();
                if (!rotationResult)
                    return std::unexpected(std::move(rotationResult.error()));
                auto rotation = std::move(*rotationResult);
                humanoid()->set_head_rotation(rotation);
            } else
                calculateHeadRotation = true;
        }
        if (calculateHeadRotation) {  // master or not an OpenStarbound player
            float headRotation = 0.f;
            auto headRotationEnabled = root().humanoid_head_rotation_enabled();
            if (!headRotationEnabled)
                return std::unexpected(std::move(headRotationEnabled.error()));
            if (*headRotationEnabled &&
                (humanoid()->hand_holding_item(ToolHand::Primary) ||
                 humanoid()->hand_holding_item(ToolHand::Alt) || humanoid()->dance())) {
                auto primary = tools_->primary_hand_item();
                auto alt = tools_->alt_hand_item();
                String const disableFlag = "disableHeadRotation";
                auto statusFlag = statusController_->status_property(disableFlag);
                bool disabled = false;
                if (statusFlag.is_type(Json::Type::Bool)) {
                    auto flagResult = statusFlag.as<bool>();
                    if (!flagResult)
                        return std::unexpected(std::move(flagResult.error()));
                    auto flag = std::move(*flagResult);
                    disabled = flag;
                }
                if (!disabled && primary) {
                    auto flagResult = primary->instance_value(disableFlag);
                    if (!flagResult)
                        return std::unexpected(std::move(flagResult.error()));
                    auto flag = std::move(*flagResult);
                    disabled = bool(flag);
                }
                if (!disabled && alt) {
                    auto flagResult = alt->instance_value(disableFlag);
                    if (!flagResult)
                        return std::unexpected(std::move(flagResult.error()));
                    auto flag = std::move(*flagResult);
                    disabled = bool(flag);
                }
                if (!disabled) {
                    auto mouthResult = mouth_position();
                    if (!mouthResult)
                        return std::unexpected(std::move(mouthResult.error()));
                    auto mouth = std::move(*mouthResult);
                    auto diff = currentWorld.geometry().diff(aimPosition_, mouth);
                    diff.set_x(std::fabsf(diff.x()));
                    headRotation =
                        diff.angle() * .25f * numerical_direction(humanoid()->facing_direction());
                }
            }
            humanoid()->set_head_rotation(headRotation);
            if (is_master()) {
                if (auto result = set_secret_property("humanoid.headRotation", headRotation);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }

    if (is_master()) {
        for (auto&& p : genericScriptContexts_) {
            if (auto result = p.second->invoke("postUpdate"); !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    tickMoves_.clear();

    if (isClient)
        root().spatial_logger().log_poly("world", movementController_->collision_body(),
                                         is_master() ? Color::PALETTE_ORANGE.to_rgba()
                                                     : Color::PALETTE_YELLOW.to_rgba());
    return {};
}

float Player::time_since_last_gave_damage() const {
    return lastDamagedOtherTimer_;
}

EntityId Player::last_damaged_target() const {
    return lastDamagedTarget_;
}

std::uint64_t Player::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

std::expected<void, StarException> Player::collect_render_events(RenderCallback& callback) {
    NullRenderCallback discard(hiddenLoopAudios_);
    bool hidden = invisible();
    RenderCallback& renderCallback = hidden ? static_cast<RenderCallback&>(discard) : callback;
    if (!hidden && !is_teleporting()) {
        auto bars = statusController_->overhead_bars();
        if (!bars)
            return std::unexpected(std::move(bars.error()));
        presentationBars_ = std::move(*bars);
    } else {
        presentationBars_.clear();
    }
    if (!hidden) {
        for (auto& audio : std::exchange(hiddenLoopAudios_, {})) {
            if (!audio->finished()) {
                if (auto result = callback.add_audio(std::move(audio)); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    Vec2I sensor = Vec2I((config_->footstepSensor + movementController_->position()).floor());
    auto soundResult = get_footstep_sound_(sensor);
    if (!soundResult)
        return std::unexpected(std::move(soundResult.error()));
    auto sound = std::move(*soundResult);
    if (!sound.empty() && !techController_->parent_state() && !techController_->parent_hidden()) {
        if (landingNoisePending_ || footstepPending_) {
            auto assetsResult = root().assets();
            if (!assetsResult)
                return std::unexpected(std::move(assetsResult.error()));
            auto assets = std::move(*assetsResult);
            auto audioResult = assets->audio(sound);
            if (!audioResult)
                return std::unexpected(std::move(audioResult.error()));
            auto audio = std::move(*audioResult);
            if (landingNoisePending_) {
                auto noiseResult = AudioInstance::create(*audio);
                if (!noiseResult)
                    return std::unexpected(std::move(noiseResult.error()));
                auto noise = std::move(*noiseResult);
                auto offsetResult = feet_offset();
                if (!offsetResult)
                    return std::unexpected(std::move(offsetResult.error()));
                auto offset = std::move(*offsetResult);
                noise->set_position(position() + offset);
                noise->set_volume(landingVolume_);
                if (auto result = renderCallback.add_audio(std::move(noise)); !result)
                    return std::unexpected(std::move(result.error()));
            }
            if (footstepPending_) {
                auto noiseResult = AudioInstance::create(*audio);
                if (!noiseResult)
                    return std::unexpected(std::move(noiseResult.error()));
                auto noise = std::move(*noiseResult);
                auto offsetResult = feet_offset();
                if (!offsetResult)
                    return std::unexpected(std::move(offsetResult.error()));
                auto offset = std::move(*offsetResult);
                noise->set_position(position() + offset);
                auto varianceResult = root().random().uniform_float(0, footstepVolumeVariance_);
                if (!varianceResult)
                    return std::unexpected(std::move(varianceResult.error()));
                auto variance = std::move(*varianceResult);
                noise->set_volume(1 - variance);
                if (auto result = renderCallback.add_audio(std::move(noise)); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    } else {
        footstepTimer_ = config_->footstepTiming;
    }
    footstepPending_ = false;
    landingNoisePending_ = false;
    if (auto result = renderCallback.add_audios(effectsAnimatorDynamicTarget_.pull_new_audios());
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            renderCallback.add_particles(effectsAnimatorDynamicTarget_.pull_new_particles());
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = renderCallback.add_audios(techController_->pull_new_audios()); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = renderCallback.add_audios(statusController_->pull_new_audios()); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = renderCallback.add_audios(humanoidDynamicTarget_.pull_new_audios()); !result)
        return std::unexpected(std::move(result.error()));
    for (auto const& pending : std::exchange(callbackSounds_, {})) {
        auto assetsResult = root().assets();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto sampleResult = assets->audio(std::get<0>(pending));
        if (!sampleResult)
            return std::unexpected(std::move(sampleResult.error()));
        auto sample = std::move(*sampleResult);
        auto audioInstance = AudioInstance::create(*sample);
        if (!audioInstance)
            return std::unexpected(std::move(audioInstance.error()));
        auto audio = std::move(*audioInstance);
        audio->set_volume(std::get<1>(pending));
        audio->set_pitch_multiplier(std::get<2>(pending));
        audio->set_position(position());
        if (auto result = renderCallback.add_audio(std::move(audio)); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto emittedResult = particles_();
    if (!emittedResult)
        return std::unexpected(std::move(emittedResult.error()));
    if (auto result = renderCallback.add_particles(std::move(*emittedResult)); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = tools_->collect_render_events(renderCallback); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = effectEmitter_->collect_render_events(renderCallback); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = songbook_->collect_render_events(renderCallback); !result)
        return std::unexpected(std::move(result.error()));
    if (is_master())
        return deployment_->collect_render_events(renderCallback, position());
    return {};
}

std::expected<void, StarException> Player::render(RenderCallback& renderCallback) {
    if (invisible())
        return {};
    auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor());
    EntityRenderLayer layer = RENDER_LAYER_PLAYER;
    auto overrideLayerResult = get_secret_property("overrideRenderLayer");
    if (!overrideLayerResult)
        return std::unexpected(std::move(overrideLayerResult.error()));
    auto overrideLayer = std::move(*overrideLayerResult);
    if (overrideLayer.can_convert(Json::Type::Int)) {
        auto valueResult = overrideLayer.as<std::uint64_t>();
        if (!valueResult)
            return std::unexpected(std::move(valueResult.error()));
        layer = *valueResult;
    }
    if (loungeAnchor)
        layer = loungeAnchor->loungeRenderLayer;
    AssetRenderScope rendering(entity_render_context(*this, layer));
    auto renderedResult = drawables_(renderCallback.presentation().interpolation());
    if (!renderedResult)
        return std::unexpected(std::move(renderedResult.error()));
    if (auto result = renderCallback.add_drawables(std::move(*renderedResult), layer); !result)
        return std::unexpected(std::move(result.error()));
    if (!is_teleporting()) {
        if (auto result = renderCallback.add_overhead_bars(presentationBars_, position()); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = tools_->render(renderCallback, shifting_, layer); !result)
        return std::unexpected(std::move(result.error()));
    if (is_master())
        return deployment_->render(renderCallback, position());
    return {};
}

std::expected<void, StarException> Player::render_light_sources(RenderCallback& renderCallback) {
    auto lights = presentation_light_sources_(renderCallback);
    if (!lights)
        return std::unexpected(std::move(lights.error()));
    if (auto result = renderCallback.add_light_sources(*lights); !result)
        return std::unexpected(std::move(result.error()));
    return deployment_->render_light_sources(renderCallback);
}

std::expected<void, StarException>
Player::set_render_layer(std::optional<EntityRenderLayer> layer) {
    return set_secret_property("overrideRenderLayer", layer ? Json(*layer) : Json());
}

Json Player::get_generic_property(String const& name, Json const& defaultValue) const {
    return genericProperties_.value(name, defaultValue);
}

void Player::set_generic_property(String const& name, Json const& value) {
    if (value.is_null())
        genericProperties_.erase(name);
    else
        genericProperties_.set(name, value);
}

std::shared_ptr<PlayerInventory> Player::inventory() const {
    return inventory_;
}

std::expected<std::uint64_t, StarException>
Player::items_can_hold(std::shared_ptr<Item> const& items) const {
    return inventory_->items_can_fit(items);
}

std::expected<std::shared_ptr<Item>, StarException>
Player::pickup_items(std::shared_ptr<Item> const& items, bool silent) {
    return pickup_items_impl_(items, silent, {});
}

std::expected<std::shared_ptr<Item>, StarException>
Player::pickup_items_impl_(std::shared_ptr<Item> const& items, bool silent,
                           std::optional<std::reference_wrapper<bool>> effectsStarted) {
    if (is_dead() || !items)
        return items;
    auto capacityResult = inventory_->items_can_fit(items);
    if (!capacityResult)
        return std::unexpected(std::move(capacityResult.error()));
    auto capacity = std::move(*capacityResult);
    if (capacity == 0)
        return items;
    // Pickup events and inventory insertion can both fail after committing part of their work.
    if (effectsStarted)
        effectsStarted->get() = true;
    if (auto result = trigger_pickup_events(items); !result)
        return std::unexpected(std::move(result.error()));
    if (!silent) {
        auto soundResult = items->pickup_sound();
        if (!soundResult)
            return std::unexpected(std::move(soundResult.error()));
        auto sound = std::move(*soundResult);
        if (!sound.empty()) {
            if (auto result = effectsAnimator_->set_sound_pool("pickup", {sound}); !result)
                return std::unexpected(std::move(result.error()));
            float pitch = 1.f - (static_cast<float>(items->count()) /
                                 static_cast<float>(items->max_stack())) *
                                    0.5f;
            auto varianceResult = root().random().uniform_float(0.8f, 1.2f);
            if (!varianceResult)
                return std::unexpected(std::move(varianceResult.error()));
            auto variance = std::move(*varianceResult);
            if (auto result =
                    effectsAnimator_->set_sound_pitch_multiplier("pickup",
                                                                 std::clamp(pitch * variance, 0.f,
                                                                            2.f));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = effectsAnimator_->play_sound("pickup"); !result)
                return std::unexpected(std::move(result.error()));
        }
        auto databaseResult = root().content().get<ItemDatabase>();
        if (!databaseResult)
            return std::unexpected(std::move(databaseResult.error()));
        auto database = std::move(*databaseResult);
        auto sharedResult = database->item_shared(items->descriptor());
        if (!sharedResult)
            return std::unexpected(std::move(sharedResult.error()));
        auto shared = std::move(*sharedResult);
        queue_item_pickup_message(shared);
    }
    return inventory_->add_items(items);
}

std::expected<void, StarException> Player::give_item(std::shared_ptr<Item> const& item) {
    auto spillResult = pickup_items(item, false);
    if (!spillResult)
        return std::unexpected(std::move(spillResult.error()));
    auto spill = std::move(*spillResult);
    return spill ? drop_item_(spill->descriptor()) : std::expected<void, StarException>{};
}

std::expected<void, StarException> Player::drop_item_(ItemDescriptor const& item) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto drop = ItemDrop::create_randomized_drop(root(), item, position());
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    // A rejected ItemDrop is not published; clients commit it when the spawn packet is queued.
    return currentWorld->get().add_entity(std::move(*drop));
}

std::expected<void, StarException>
Player::trigger_pickup_events(std::shared_ptr<Item> const& source) {
    // Blueprint and collection lookups can re-enter item builders; hold the pickup item across them.
    auto const item = source;
    if (!item)
        return {};
    for (auto const& blueprint : item->learn_blueprints_on_pickup()) {
        if (auto result = add_blueprint(blueprint); !result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& collectable : item->collectables_on_pickup()) {
        if (auto result = add_collectable(collectable.first, collectable.second); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto messagesResult = item->instance_value("radioMessagesOnPickup", JsonArray());
    if (!messagesResult)
        return std::unexpected(std::move(messagesResult.error()));
    auto messages = std::move(*messagesResult);
    auto messageArrayResult = messages.as<JsonArray>();
    if (!messageArrayResult)
        return std::unexpected(std::move(messageArrayResult.error()));
    auto messageArray = std::move(*messageArrayResult);
    for (auto const& message : messageArray) {
        if (message.is_type(Json::Type::Array)) {
            auto partsResult = message.as<JsonArray>();
            if (!partsResult)
                return std::unexpected(std::move(partsResult.error()));
            auto parts = std::move(*partsResult);
            if (parts.size() >= 2 && parts[1].can_convert(Json::Type::Float)) {
                auto delayResult = parts[1].as<float>();
                if (!delayResult)
                    return std::unexpected(std::move(delayResult.error()));
                auto delay = std::move(*delayResult);
                if (auto result = queue_radio_message(parts[0], delay); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else {
            if (auto result = queue_radio_message(message); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto cinematicResult = item->instance_value("cinematicOnPickup", Json());
    if (!cinematicResult)
        return std::unexpected(std::move(cinematicResult.error()));
    auto cinematic = std::move(*cinematicResult);
    if (cinematic) {
        if (auto result = set_pending_cinematic(cinematic, true); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto questsResult = item->pickup_quest_templates();
    if (!questsResult)
        return std::unexpected(std::move(questsResult.error()));
    auto quests = std::move(*questsResult);
    for (auto& arc : quests) {
        auto canStartResult = questManager_->can_start(arc);
        if (!canStartResult)
            return std::unexpected(std::move(canStartResult.error()));
        auto canStart = std::move(*canStartResult);
        if (canStart) {
            auto questResult = Quest::create(root(), std::move(arc), 0, *this);
            if (!questResult)
                return std::unexpected(std::move(questResult.error()));
            auto quest = std::move(*questResult);
            if (auto result = questManager_->offer(quest); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto consumeResult = item->instance_value("consumeOnPickup", Json());
    if (!consumeResult)
        return std::unexpected(std::move(consumeResult.error()));
    auto consume = std::move(*consumeResult);
    if (consume) {
        auto enabledResult = consume.as<bool>();
        if (!enabledResult)
            return std::unexpected(std::move(enabledResult.error()));
        auto enabled = std::move(*enabledResult);
        if (enabled)
            item->consume(item->count());
    }
    auto categoryResult = item->instance_value("eventCategory", item->category());
    if (!categoryResult)
        return std::unexpected(std::move(categoryResult.error()));
    auto category = std::move(*categoryResult);
    statistics()->record_event("item", JsonObject{{"itemName", item->name()},
                                                  {"count", item->count()},
                                                  {"category", std::move(category)}});
    return {};
}

std::shared_ptr<Item> Player::essential_item(EssentialItem essentialItem) const {
    return inventory_->essential_item(essentialItem);
}

bool Player::has_item(ItemDescriptor const& descriptor, bool exactMatch) const {
    return inventory_->has_item(descriptor, exactMatch);
}

std::uint64_t Player::has_count_of_item(ItemDescriptor const& descriptor, bool exactMatch) const {
    return inventory_->has_count_of_item(descriptor, exactMatch);
}

std::expected<ItemDescriptor, StarException>
Player::take_item(ItemDescriptor const& descriptor, bool consumePartial, bool exactMatch) {
    return inventory_->take_items(descriptor, consumePartial, exactMatch);
}

std::expected<void, StarException> Player::give_item(ItemDescriptor const& descriptor) {
    auto databaseResult = root().content().get<ItemDatabase>();
    if (!databaseResult)
        return std::unexpected(std::move(databaseResult.error()));
    auto database = std::move(*databaseResult);
    auto itemResult = database->item(descriptor);
    if (!itemResult)
        return std::unexpected(std::move(itemResult.error()));
    auto item = std::move(*itemResult);
    return give_item(item);
}

std::expected<void, StarException> Player::clear_swap() {
    auto clearedResult = inventory_->clear_swap();
    if (!clearedResult)
        return std::unexpected(std::move(clearedResult.error()));
    auto cleared = std::move(*clearedResult);
    if (!cleared) {
        if (auto currentWorld = maybe_world()) {
            auto itemResult = inventory_->take_slot(SwapSlot());
            if (!itemResult)
                return std::unexpected(std::move(itemResult.error()));
            auto item = std::move(*itemResult);
            auto dropResult = ItemDrop::create_randomized_drop(root(), item, position());
            if (!dropResult)
                return std::unexpected(std::move(dropResult.error()));
            auto drop = std::move(*dropResult);
            if (auto result = currentWorld->get().add_entity(std::move(drop)); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    end_primary_fire();
    end_alt_fire();
    end_trigger();
    return {};
}

void Player::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    detail.species = identity_.species.utf8();
    add_entity_asset(detail, config_->origin);

    // Read the live slots, including replicated tools and lounge overrides.
    if (auto item = tools_->primary_hand_item())
        detail.fields.emplace_back("Primary hand", item->name_ref().utf8());
    if (auto item = tools_->alt_hand_item())
        detail.fields.emplace_back("Alt hand", item->name_ref().utf8());
    for (auto const& [slot, label] : EQUIPMENT_SLOT_NAMES) {
        auto name = armor_->item_name(std::to_underlying(slot));
        if (!name.empty())
            detail.fields.emplace_back(std::format("Equipment ({})", label), name);
    }
}

std::expected<void, StarException> Player::refresh_items() {
    if (is_slave())
        return {};
    auto primaryResult = inventory_->primary_held_item();
    if (!primaryResult)
        return std::unexpected(std::move(primaryResult.error()));
    auto primary = std::move(*primaryResult);
    auto secondaryResult = inventory_->secondary_held_item();
    if (!secondaryResult)
        return std::unexpected(std::move(secondaryResult.error()));
    auto secondary = std::move(*secondaryResult);
    return tools_->set_items(std::move(primary), std::move(secondary));
}

std::expected<void, StarException> Player::refresh_armor() {
    if (is_slave())
        return {};

    bool shouldSetArmorSecrets =
        clientContext_ && clientContext_->net_compatibility_rules().version() < 9;
    for (std::uint8_t i = 0; i != 20; ++i) {
        auto slot = static_cast<EquipmentSlot>(i);
        auto item = inventory_->equipment(slot);
        bool visible = inventory_->equipment_visibility(slot);
        if (armor_->set_item(i, item, visible)) {
            if (slot >= EquipmentSlot::Cosmetic1 && shouldSetArmorSecrets) {
                if (auto result = set_net_armor_secret_(slot, item, visible); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> Player::refresh_humanoid() const {
    auto refreshed = [&]() -> std::expected<void, StarException> {
        auto changedResult = armor_->setup_humanoid(*humanoid(), force_nude());
        if (!changedResult)
            return std::unexpected(std::move(changedResult.error()));
        if (*changedResult)
            return reset_humanoid_movement_parameters_();
        return {};
    }();
    if (!refreshed && is_master())
        return std::unexpected(std::move(refreshed.error()));
    return {};
}

std::expected<void, StarException> Player::refresh_equipment() {
    {
        if (auto result = refresh_armor(); !result)
            return std::unexpected(std::move(result.error()));
    }
    {
        if (auto result = refresh_items(); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::shared_ptr<PlayerBlueprints> Player::blueprints() const {
    return blueprints_;
}

std::expected<bool, StarException> Player::add_blueprint(ItemDescriptor const& descriptor,
                                                         bool showFailure) {
    if (descriptor.is_null())
        return false;
    bool const known = blueprints_->is_known(descriptor);
    if (known && !showFailure)
        return false;
    auto database = root().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto item = (*database)->item(descriptor);
    if (!item)
        return std::unexpected(std::move(item.error()));
    auto config = live_config_();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& text = known ? (*config)->blueprintAlreadyKnown : (*config)->blueprintUnlock;
    if (!text)
        return std::unexpected(text.error());
    auto formatted = text->replace("<ItemName>", (*item)->friendly_name());
    if (!formatted)
        return std::unexpected(std::move(formatted.error()));
    if (auto queued = queue_ui_message(*formatted); !queued)
        return std::unexpected(std::move(queued.error()));
    if (!known)
        blueprints_->add(descriptor);
    return !known;
}

bool Player::blueprint_known(ItemDescriptor const& descriptor) const {
    if (descriptor.is_null())
        return false;

    return blueprints_->is_known(descriptor);
}

std::expected<bool, StarException> Player::add_collectable(String const& collectionName,
                                                           String const& collectableName) {
    if (log_.has_collectable(collectionName, collectableName))
        return false;
    auto database = root().content().get<CollectionDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto collection = (*database)->collection(collectionName);
    if (!collection)
        return std::unexpected(std::move(collection.error()));
    auto entry = (*database)->collectable(collectionName, collectableName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto config = live_config_();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto message = (*config)
                       ->collectableUnlock
                       .and_then([&](String const& text) {
                           return text.replace("<collectable>", entry->title);
                       })
                       .and_then([&](String const& text) {
                           return text.replace("<collection>", collection->title);
                       });
    if (!message)
        return std::unexpected(std::move(message.error()));
    if (!log_.add_collectable(collectionName, collectableName))
        return false;
    if (auto queued = queue_ui_message(*message); !queued)
        return std::unexpected(std::move(queued.error()));
    return true;
}

std::shared_ptr<PlayerUniverseMap> Player::universe_map() const {
    return universeMap_;
}

std::shared_ptr<PlayerCodexes> const& Player::codexes() const& {
    return codexes_;
}

PlayerTech& Player::techs() & {
    return techs_;
}

PlayerTech const& Player::techs() const& {
    return techs_;
}

std::expected<void, StarException>
Player::override_tech(std::optional<StringList> const& techModules) {
    if (techModules) {
        if (auto result = techController_->set_override_tech(*techModules); !result)
            return std::unexpected(std::move(result.error()));
    } else {
        if (auto result = techController_->clear_override_tech(); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

bool Player::tech_overridden() const {
    return techController_->tech_overridden();
}

std::shared_ptr<PlayerCompanions> Player::companions() const {
    return companions_;
}

PlayerLog& Player::log() & {
    return log_;
}

PlayerLog const& Player::log() const& {
    return log_;
}

std::expected<std::shared_ptr<InteractiveEntity>, StarException>
Player::best_interaction_entity(bool includeNearby) {
    if (!in_world())
        return std::shared_ptr<InteractiveEntity>{};
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    auto entityResult =
        currentWorld.get_interactive_in_range(aimPosition_, is_admin() ? aimPosition_ : position(),
                                              interactRadius_);
    if (!entityResult)
        return std::unexpected(std::move(entityResult.error()));
    auto entity = std::move(*entityResult);
    if (!entity && includeNearby) {
        Vec2F bias = config_->walkIntoInteractBias;
        if (facing_direction() == Direction::Left)
            bias[0] *= -1;
        auto nearbyResult =
            currentWorld.get_interactive_in_range(position() + bias, position(), interactRadius_);
        if (!nearbyResult)
            return std::unexpected(std::move(nearbyResult.error()));
        auto nearby = std::move(*nearbyResult);
        entity = std::move(nearby);
    }
    if (!entity)
        return std::shared_ptr<InteractiveEntity>{};
    if (is_admin())
        return entity;
    auto reachableResult =
        currentWorld.can_reach_entity(position(), interactRadius_, entity->entity_id());
    if (!reachableResult)
        return std::unexpected(std::move(reachableResult.error()));
    auto reachable = std::move(*reachableResult);
    return reachable ? entity : std::shared_ptr<InteractiveEntity>{};
}

std::expected<void, StarException>
Player::dispatch_use_interaction_(std::shared_ptr<InteractiveEntity> const& entity) {
    bool questIntercepted = false;
    for (auto const& quest : questManager_->list_active_quests()) {
        // A quest can act even if its interaction hook declines or returns an error.
        useEdgeReady_ = false;
        auto intercepted = quest->interact_with_entity(entity->entity_id());
        if (!intercepted)
            return std::unexpected(std::move(intercepted.error()));
        if (*intercepted)
            questIntercepted = true;
    }
    if (questIntercepted)
        return {};
    bool anyTurnedIn = false;
    auto turnIns = entity->turn_in_quests();
    if (!turnIns)
        return std::unexpected(std::move(turnIns.error()));
    for (auto const& questId : *turnIns) {
        if (auto quest = questManager_->turn_in_quest(questId)) {
            if (auto result = quest->set_entity_parameter("questReceiver", entity); !result)
                return std::unexpected(std::move(result.error()));
            useEdgeReady_ = false;
            if (auto result = quest->complete(); !result)
                return std::unexpected(std::move(result.error()));
            anyTurnedIn = true;
        }
    }
    if (anyTurnedIn)
        return {};
    if (auto offers = entity->offered_quests()) {
        for (auto const& arc : *offers) {
            auto canStart = questManager_->can_start(arc);
            if (!canStart)
                return std::unexpected(std::move(canStart.error()));
            if (*canStart) {
                auto quest = Quest::create(root(), arc, 0, *this);
                if (!quest)
                    return std::unexpected(std::move(quest.error()));
                (*quest)->set_world_id(client_context()->player_world_id());
                (*quest)->set_server_uuid(client_context()->server_uuid());
                if (auto result = (*quest)->set_entity_parameter("questGiver", entity); !result)
                    return std::unexpected(std::move(result.error()));
                useEdgeReady_ = false;
                return questManager_->offer(*quest);
            }
        }
    }
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    // The world may deliver synchronously and return a handler error afterward.
    useEdgeReady_ = false;
    auto action = currentWorld->get().interact(
        InteractRequest{entity_id(), position(), entity->entity_id(), aimPosition_});
    if (!action)
        return std::unexpected(std::move(action.error()));
    queue_interact_action(std::move(*action));
    return {};
}

void Player::aim(Vec2F const& position) {
    techController_->set_aim_position(position);
    aimPosition_ = position;
}

std::expected<Vec2F, StarException> Player::aim_position() const {
    return aimPosition_;
}

std::expected<Vec2F, StarException> Player::arm_position(ToolHand hand, Direction facingDirection,
                                                         float armAngle, Vec2F offset) const {
    return humanoid()->arm_position(hand, facingDirection, armAngle, offset);
}

std::expected<Vec2F, StarException> Player::hand_offset(ToolHand hand,
                                                        Direction facingDirection) const {
    return humanoid()->hand_offset(hand, facingDirection);
}

std::expected<Vec2F, StarException> Player::hand_position(ToolHand hand,
                                                          Vec2F const& handOffset) const {
    return humanoid()->hand_position(hand, handOffset);
}

std::shared_ptr<Item> Player::hand_item(ToolHand hand) const {
    if (hand == ToolHand::Primary)
        return tools_->primary_hand_item();
    else
        return tools_->alt_hand_item();
}

std::expected<Vec2F, StarException> Player::arm_adjustment() const {
    return humanoid()->arm_adjustment();
}

void Player::set_camera_focus_entity(std::optional<EntityId> const& cameraFocusEntity) {
    cameraFocusEntity_ = cameraFocusEntity;
}

std::expected<void, StarException> Player::play_emote(HumanoidEmote emote) {
    add_emote(emote);
    return {};
}

bool Player::can_use_tool() const {
    bool canUse = !is_dead() && !is_teleporting() && !techController_->tool_usage_suppressed() &&
                  !statusController_->tool_usage_suppressed();
    if (canUse) {
        if (auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor()))
            if (loungeAnchor->suppressTools.value_or(loungeAnchor->controllable))
                return false;
    }
    return canUse;
}

void Player::begin_primary_fire() {
    techController_->begin_primary_fire();
    tools_->begin_primary_fire();
}

void Player::begin_alt_fire() {
    techController_->begin_alt_fire();
    tools_->begin_alt_fire();
}

void Player::end_primary_fire() {
    techController_->end_primary_fire();
    tools_->end_primary_fire();
}

void Player::end_alt_fire() {
    techController_->end_alt_fire();
    tools_->end_alt_fire();
}

void Player::begin_trigger() {
    if (!useDown_)
        useEdgePending_ = true;
    useDown_ = true;
}

void Player::end_trigger() {
    useDown_ = false;
}

void Player::clear_local_controls() {
    techController_->end_primary_fire();
    techController_->end_alt_fire();
    // A focus loss or handoff is not a release that can fire a charged tool.
    tools_->cancel_firing();
    end_trigger();
    useEdgePending_ = false;
    useEdgeReady_ = false;
    techController_->reset_moves();
    pendingMoves_ = 0;
    tickMoves_.clear();
    moveVector_ = {};
    shifting_ = false;
    pendingInteractActions_.clear();
    pendingWarp_.reset();
}

std::expected<float, StarException> Player::tool_radius() const {
    auto radiusResult = tools_->tool_radius();
    if (!radiusResult)
        return std::unexpected(std::move(radiusResult.error()));
    auto radius = std::move(*radiusResult);
    if (radius)
        return *radius;
    return interactRadius_;
}

std::expected<float, StarException> Player::interact_radius() const {
    return interactRadius_;
}

void Player::set_interact_radius(float interactRadius) {
    interactRadius_ = interactRadius;
}

void Player::queue_interact_action(RpcPromise<InteractAction> action) {
    pendingInteractActions_.push_back(std::move(action));
}

std::expected<List<InteractAction>, StarException> Player::pull_interact_actions() {
    auto& queue = pendingInteractActions_;
    auto const count = queue.size();
    auto firstFinished = count;
    List<std::size_t> pendingAfterGap;
    List<InteractAction> actions;
    for (std::size_t i = 0; i < count; ++i) {
        auto status = queue[i].status();
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (*status == RpcPromiseStatus::Pending) {
            if (firstFinished != count)
                pendingAfterGap.push_back(i);
            continue;
        }
        if (firstFinished == count)
            firstFinished = i;
        if (*status == RpcPromiseStatus::Succeeded) {
            // Success is terminal. Read the shared value without consuming it for other observers.
            auto action = queue[i].result();
            if (!action)
                return std::unexpected(std::move(action.error()));
            actions.push_back(std::move(**action));
        }
    }

    // Nothing is removed until every query succeeded. Keep the pending prefix in place.
    if (firstFinished != count) {
        auto write = firstFinished;
        for (auto read : pendingAfterGap)
            queue[write++] = std::move(queue[read]);
        queue.erase(queue.begin() + write, queue.begin() + count);
    }
    return actions;
}

std::expected<void, StarException> Player::process_secondary_interactions() {
    if (pendingInteractActions_.empty())
        return {};
    auto actions = pull_interact_actions();
    if (!actions)
        return std::unexpected(std::move(actions.error()));

    auto dispatch = [this](InteractAction const& action) -> std::expected<void, StarException> {
        switch (action.type) {
            case InteractActionType::None:
                return {};
            case InteractActionType::SitDown:
                {
                    auto index = action.data.as<std::uint64_t>();
                    if (!index)
                        return std::unexpected(std::move(index.error()));
                    auto lounged = lounge(action.entityId, *index);
                    if (!lounged)
                        return std::unexpected(std::move(lounged.error()));
                    return {};
                }
            case InteractActionType::Message:
                {
                    auto type = action.data.get<String>("messageType");
                    if (!type)
                        return std::unexpected(std::move(type.error()));
                    auto arguments = action.data.get<JsonArray>("messageArgs");
                    if (!arguments)
                        return std::unexpected(std::move(arguments.error()));
                    auto owner = connection_for_entity(action.entityId);
                    if (!owner)
                        return root()
                            .logger()
                            .warn("Ignoring interaction message from unowned entity {}",
                                  action.entityId);
                    auto received = dispatch_message(*owner, *type, *arguments);
                    if (!received)
                        return std::unexpected(std::move(received.error()));
                    return {};
                }
            default:
                return root().logger().warn("Rejecting interaction action {} for secondary player "
                                            "{}: no secondary UI",
                                            std::to_underlying(action.type), entity_id());
        }
    };
    // The queue has been consumed; a failing action must not drop the rest of
    // this batch or replay an earlier action that may already have side effects.
    std::optional<StarException> error;
    for (auto const& action : *actions) {
        if (auto result = dispatch(action); !result) {
            if (error)
                error = error->with_related(result.error(),
                                            "Additional error applying secondary interaction");
            else
                error = std::move(result.error());
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::uint64_t Player::currency(String const& currencyType) const {
    return inventory_->currency(currencyType);
}

float Player::health() const {
    return statusController_->actor_resource(StatusController::ActorResource::Health);
}

std::expected<float, StarException> Player::max_health() const {
    auto valueResult = statusController_->resource_max("health");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (!value)
        return std::unexpected(PlayerException("Missing required player resource 'health'"));
    return *value;
}

DamageBarType Player::damage_bar() const {
    return DamageBarType::Default;
}

std::expected<float, StarException> Player::health_percentage() const {
    auto valueResult = statusController_->resource_percentage("health");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (!value)
        return std::unexpected(PlayerException("Missing required player resource 'health'"));
    return *value;
}

std::expected<float, StarException> Player::energy() const {
    return statusController_->actor_resource(StatusController::ActorResource::Energy);
}

std::expected<float, StarException> Player::max_energy() const {
    auto valueResult = statusController_->resource_max("energy");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (!value)
        return std::unexpected(PlayerException("Missing required player resource 'energy'"));
    return *value;
}

std::expected<float, StarException> Player::energy_percentage() const {
    auto valueResult = statusController_->resource_percentage("energy");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (!value)
        return std::unexpected(PlayerException("Missing required player resource 'energy'"));
    return *value;
}

std::expected<float, StarException> Player::energy_regen_block_percent() const {
    auto valueResult = statusController_->resource_percentage("energyRegenBlock");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (!value)
        return std::unexpected(
            PlayerException("Missing required player resource 'energyRegenBlock'"));
    return *value;
}

std::expected<bool, StarException> Player::full_energy() const {
    auto maximumResult = max_energy();
    if (!maximumResult)
        return std::unexpected(std::move(maximumResult.error()));
    auto maximum = std::move(*maximumResult);
    return statusController_->actor_resource(StatusController::ActorResource::Energy) >= maximum;
}

std::expected<bool, StarException> Player::energy_locked() const {
    return statusController_->resource_locked("energy");
}

std::expected<bool, StarException> Player::consume_energy(float energy) {
    if (isAdmin_)
        return true;
    return statusController_->over_consume_resource("energy", energy);
}

std::expected<float, StarException> Player::food_percentage() const {
    auto valueResult = statusController_->resource_percentage("food");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (!value)
        return std::unexpected(PlayerException("Missing required player resource 'food'"));
    return *value;
}

float Player::breath() const {
    return statusController_->resource("breath");
}

std::expected<float, StarException> Player::max_breath() const {
    auto valueResult = statusController_->resource_max("breath");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (!value)
        return std::unexpected(PlayerException("Missing required player resource 'breath'"));
    return *value;
}

float Player::protection() const {
    return statusController_->stat("protection");
}

bool Player::force_nude() const {
    return statusController_->stat_positive("nude");
}

std::expected<String, StarException> Player::description() const {
    return description_;
}

void Player::set_description(String const& description) {
    description_ = description;
}

Direction Player::walking_direction() const {
    return movementController_->moving_direction();
}

Direction Player::facing_direction() const {
    return movementController_->facing_direction();
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Player::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> Player::read_net_state(ByteArray const& data,
                                                          float interpolationTime,
                                                          NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<void, StarException> Player::enable_interpolation(float) {
    return netGroup_.enable_net_interpolation();
}

std::expected<void, StarException> Player::disable_interpolation() {
    return netGroup_.disable_net_interpolation();
}

std::expected<void, StarException> Player::process_controls_() {
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    bool run = !shifting_ && !statusController_->stat_positive("encumberance");

    bool useMoveVector = moveVector_.x() != 0.0f;
    if (useMoveVector) {
        for (auto move : tickMoves_) {
            if (move == MoveControlType::Left || move == MoveControlType::Right) {
                useMoveVector = false;
                break;
            }
        }
    }

    if (useMoveVector) {
        tickMoves_.insert(moveVector_.x() < 0.0f ? MoveControlType::Left : MoveControlType::Right);
        movementController_->set_move_speed_multiplier(
            std::clamp(std::abs(moveVector_.x()), 0.0f, 1.0f));
    } else
        movementController_->set_move_speed_multiplier(1.0f);

    if (auto fireableMain = as<FireableItem>(tools_->primary_hand_item())) {
        if (fireableMain->in_use() && fireableMain->walk_while_firing())
            run = false;
    }

    if (auto fireableAlt = as<FireableItem>(tools_->alt_hand_item())) {
        if (fireableAlt->in_use() && fireableAlt->walk_while_firing())
            run = false;
    }

    bool move = true;

    if (auto fireableMain = as<FireableItem>(tools_->primary_hand_item())) {
        if (fireableMain->in_use() && fireableMain->stop_while_firing())
            move = false;
    }

    if (auto fireableAlt = as<FireableItem>(tools_->alt_hand_item())) {
        if (fireableAlt->in_use() && fireableAlt->stop_while_firing())
            move = false;
    }

    auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor());
    if (loungeAnchor && loungeAnchor->controllable) {
        auto anchorState = movementController_->anchor_state();
        if (!anchorState)
            return std::unexpected(PlayerException("Player lounge anchor has no anchor state"));
        if (auto loungeableEntity = currentWorld.get<LoungeableEntity>(anchorState->entityId)) {
            for (auto move : tickMoves_) {
                if (move == MoveControlType::Up) {
                    if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                       LoungeControl::Up);
                        !result)
                        return std::unexpected(std::move(result.error()));
                } else if (move == MoveControlType::Down) {
                    if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                       LoungeControl::Down);
                        !result)
                        return std::unexpected(std::move(result.error()));
                } else if (move == MoveControlType::Left) {
                    if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                       LoungeControl::Left);
                        !result)
                        return std::unexpected(std::move(result.error()));
                } else if (move == MoveControlType::Right) {
                    if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                       LoungeControl::Right);
                        !result)
                        return std::unexpected(std::move(result.error()));
                } else if (move == MoveControlType::Jump) {
                    if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                       LoungeControl::Jump);
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
            }
            if (tools_->firing_primary()) {
                if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                   LoungeControl::PrimaryFire);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            if (tools_->firing_alt()) {
                if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                   LoungeControl::AltFire);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            if (shifting_) {
                if (auto result = loungeableEntity->lounge_control(anchorState->positionIndex,
                                                                   LoungeControl::Walk);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            {
                if (auto result =
                        loungeableEntity->lounge_aim(anchorState->positionIndex, aimPosition_);
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
        move = false;
    }

    techController_->set_should_run(run);

    if (move) {
        for (auto move : tickMoves_) {
            switch (move) {
                case MoveControlType::Right:
                    techController_->move_right();
                    break;
                case MoveControlType::Left:
                    techController_->move_left();
                    break;
                case MoveControlType::Up:
                    techController_->move_up();
                    break;
                case MoveControlType::Down:
                    techController_->move_down();
                    break;
                case MoveControlType::Jump:
                    techController_->jump();
                    break;
            }
        }
    }

    if (state_ == State::Lounge && !tickMoves_.empty() && move) {
        if (auto result = stop_lounging(); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException>
Player::control_movement_state(std::optional<String> const& state) {
    if (!state) {
        controlMovementState_.reset();
        return {};
    }
    Humanoid::State parsed;
    if (*state == "idle")
        parsed = Humanoid::Idle;
    else if (*state == "walk")
        parsed = Humanoid::Walk;
    else if (*state == "run")
        parsed = Humanoid::Run;
    else if (*state == "jump")
        parsed = Humanoid::Jump;
    else if (*state == "fall")
        parsed = Humanoid::Fall;
    else if (*state == "duck")
        parsed = Humanoid::Duck;
    else
        return std::unexpected(
            PlayerException("Movement state must be idle, walk, run, jump, fall, duck, or nil"));
    if (in_world() && is_master())
        controlMovementState_ = parsed;
    return {};
}

void Player::update_movement_animation_state_() {
    movementAnimationState_ = is_master() ? controlMovementState_ : std::nullopt;
    if (is_dead() || is_teleporting() || state_ == State::Lounge ||
        movementController_->entity_anchor() || techController_->parent_state())
        movementAnimationState_.reset();
}

std::expected<void, StarException> Player::process_state_changes_(float dt) {
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    if (is_master()) {

        // Set the current player state based on what movement controller tells us
        // we're doing and do some state transition logic
        State oldState = state_;

        if (movementController_->zero_g()) {
            if (movementController_->flying())
                state_ = State::Swim;
            else if (state_ != State::Lounge)
                state_ = State::SwimIdle;
        } else if (movementController_->ground_movement()) {
            if (movementController_->running()) {
                state_ = State::Run;
            } else if (movementController_->walking()) {
                state_ = State::Walk;
            } else if (movementController_->crouching()) {
                state_ = State::Crouch;
            } else {
                if (state_ != State::Lounge)
                    state_ = State::Idle;
            }
        } else if (movementController_->liquid_movement()) {
            if (movementController_->jumping()) {
                state_ = State::Swim;
            } else {
                if (state_ != State::Lounge)
                    state_ = State::SwimIdle;
            }
        } else {
            if (movementController_->jumping()) {
                state_ = State::Jump;
            } else {
                if (movementController_->falling()) {
                    state_ = State::Fall;
                }
                if (movementController_->velocity()[1] > 0) {
                    if (state_ != State::Lounge)
                        state_ = State::Jump;
                }
            }
        }

        if (moveVector_.x() != 0.0f && (state_ == State::Run))
            state_ = std::abs(moveVector_.x()) > 0.5f ? State::Run : State::Walk;

        if (state_ == State::Jump && (oldState == State::Idle || oldState == State::Run ||
                                      oldState == State::Walk || oldState == State::Crouch)) {
            if (auto result = effectsAnimator_->burst_particle_emitter("jump"); !result)
                return std::unexpected(std::move(result.error()));
        }

        if (!movementController_->is_null_colliding()) {
            if (oldState == State::Fall && oldState != state_ && state_ != State::Swim &&
                state_ != State::SwimIdle && state_ != State::Jump) {
                {
                    if (auto result = effectsAnimator_->burst_particle_emitter("landing"); !result)
                        return std::unexpected(std::move(result.error()));
                }
                landedNetState_.trigger();
                landingNoisePending_ = true;
            }
        }
    }
    if (auto result = update_humanoid_directives_(); !result)
        return std::unexpected(std::move(result.error()));
    if (currentWorld.is_client()) {
        {
            if (auto result = humanoid()->animate(dt, std::ref(humanoidDynamicTarget_)); !result)
                return std::unexpected(std::move(result.error()));
        }
        humanoidDynamicTarget_.update_position(position() + (techController_->parent_offset()));
    } else {
        {
            if (auto result = humanoid()->animate(dt, {}); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    if (auto result = recover_lua_script_error(scriptedAnimator_.update()); !result)
        return std::unexpected(std::move(result.error()));

    if (auto techState = techController_->parent_state()) {
        if (techState == TechController::ParentState::Stand) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Idle); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Fly) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Jump); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Fall) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Fall); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Sit) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Sit); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Lay) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Lay); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Duck) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Duck); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Walk) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Walk); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Run) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Run); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::Swim) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Swim); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (techState == TechController::ParentState::SwimIdle) {
            {
                if (auto result = humanoid()->set_state(Humanoid::SwimIdle); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    } else if (movementAnimationState_) {
        if (auto result = humanoid()->set_state(*movementAnimationState_); !result)
            return std::unexpected(std::move(result.error()));
    } else {
        auto loungeAnchor = as<LoungeAnchor>(movementController_->entity_anchor());
        if (state_ == State::Idle) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Idle); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Walk) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Walk); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Run) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Run); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Jump) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Jump); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Fall) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Fall); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Swim) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Swim); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::SwimIdle) {
            {
                if (auto result = humanoid()->set_state(Humanoid::SwimIdle); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Crouch) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Duck); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Lounge && loungeAnchor &&
                   loungeAnchor->orientation == LoungeOrientation::Sit) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Sit); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Lounge && loungeAnchor &&
                   loungeAnchor->orientation == LoungeOrientation::Lay) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Lay); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (state_ == State::Lounge && loungeAnchor &&
                   loungeAnchor->orientation == LoungeOrientation::Stand) {
            {
                if (auto result = humanoid()->set_state(Humanoid::Idle); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }

    {

        if (auto result = humanoid()->set_emote_state(emoteState_); !result)

            return std::unexpected(std::move(result.error()));
    }
    return humanoid()->prepare_animator_pose();
}

std::expected<String, StarException> Player::get_footstep_sound_(Vec2I const& sensor) const {
    auto databaseResult = root().content().get<MaterialDatabase>();
    if (!databaseResult)
        return std::unexpected(std::move(databaseResult.error()));
    auto const& database = **databaseResult;
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    String fallback = database.default_footstep_sound();
    List<Vec2I> scanOrder{{0, 0}, {0, -1}, {-1, 0}, {1, 0}, {-1, -1}, {1, -1}};
    for (auto const& subSensor : scanOrder) {
        auto soundResult =
            database.footstep_sound(currentWorld.material(sensor + subSensor,
                                                          TileLayer::Foreground),
                                    currentWorld.mod(sensor + subSensor, TileLayer::Foreground));
        if (!soundResult)
            return std::unexpected(std::move(soundResult.error()));
        auto sound = std::move(*soundResult);
        if (!sound.empty() && sound != fallback)
            return sound;
    }
    return fallback;
}

std::expected<bool, StarException> Player::in_interaction_range() const {
    return in_interaction_range(center_of_tile(aimPosition_));
}

std::expected<bool, StarException> Player::in_interaction_range(Vec2F aimPos) const {
    if (is_admin())
        return true;
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    return currentWorld.geometry().diff(aimPos, position()).magnitude() < interactRadius_;
}

std::expected<bool, StarException> Player::in_tool_range() const {
    return in_tool_range(center_of_tile(aimPosition_));
}

std::expected<bool, StarException> Player::in_tool_range(Vec2F const& aimPos) const {
    if (is_admin())
        return true;
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    auto radiusResult = tool_radius();
    if (!radiusResult)
        return std::unexpected(std::move(radiusResult.error()));
    auto radius = std::move(*radiusResult);
    return currentWorld.geometry().diff(aimPos, position()).magnitude() < radius;
}

std::expected<void, StarException> Player::get_net_states_(bool initial) {
    auto current = netHumanoid_.last_net_element_owner();
    if (!current)
        return std::unexpected(std::move(current.error()));
    currentNetHumanoid_ = std::move(*current);
    state_ = static_cast<State>(stateNetState_.get());
    shifting_ = shiftingNetState_.get();
    aimPosition_[0] = xAimPositionNetState_.get();
    aimPosition_[1] = yAimPositionNetState_.get();
    if (identityNetState_.pull_updated() && !initial) {
        auto newIdentity = identityNetState_.get();
        if (identity_.species == newIdentity.species &&
            identity_.imagePath == newIdentity.imagePath) {
            if (auto result = humanoid()->set_identity(newIdentity); !result)
                return std::unexpected(std::move(result.error()));
        }
        identity_ = std::move(newIdentity);
    }
    if (refreshedHumanoidParameters_.pull_occurred() && !initial) {
        if (auto result = refresh_humanoid_parameters(); !result)
            return std::unexpected(std::move(result.error()));
    }
    set_team(teamNetState_.get());
    if (landedNetState_.pull_occurred() && !initial)
        landingNoisePending_ = true;
    if (newChatMessageNetState_.pull_occurred() && !initial) {
        chatMessage_ = chatMessageNetState_.get();
        chatMessageUpdated_ = true;
        pendingChatActions_.push_back(
            SayChatAction{entity_id(), chatMessage_, movementController_->position()});
    }
    auto emote = enum_value<HUMANOID_EMOTE_NAMES>(emoteNetState_.get());
    if (!emote)
        return std::unexpected(std::move(emote.error()));
    emoteState_ = *emote;
    dance_.name = humanoidDanceNetState_.get();
    return apply_net_armor_secrets_();
}

std::expected<void, StarException> Player::set_net_states_() {
    // The legacy player-state field controls remote presentation, not the local
    // movement controller or native movement effects. Keep its type and slot.
    // Teleport/lounge/death can start after update (for example in postUpdate).
    // They must not be hidden by a presentation request already resolved above.
    if (is_dead() || is_teleporting() || state_ == State::Lounge ||
        movementController_->entity_anchor() || techController_->parent_state()) {
        movementAnimationState_.reset();
        movementController_->set_network_moving_direction({});
    }
    State state = state_;
    if (movementAnimationState_) {
        switch (*movementAnimationState_) {
            case Humanoid::Idle:
                state = State::Idle;
                break;
            case Humanoid::Walk:
                state = State::Walk;
                break;
            case Humanoid::Run:
                state = State::Run;
                break;
            case Humanoid::Jump:
                state = State::Jump;
                break;
            case Humanoid::Fall:
                state = State::Fall;
                break;
            case Humanoid::Duck:
                state = State::Crouch;
                break;
            default:
                break;
        }
    }
    stateNetState_.set(static_cast<unsigned>(state));
    shiftingNetState_.set(shifting_);
    xAimPositionNetState_.set(aimPosition_[0]);
    yAimPositionNetState_.set(aimPosition_[1]);
    if (identityUpdated_) {
        identityNetState_.push(identity_);
        identityUpdated_ = false;
    }
    teamNetState_.set(get_team());
    if (chatMessageChanged_) {
        chatMessageChanged_ = false;
        chatMessageNetState_.push(chatMessage_);
        newChatMessageNetState_.trigger();
    }
    auto emote = enum_name<HUMANOID_EMOTE_NAMES>(emoteState_);
    if (!emote)
        return std::unexpected(std::move(emote.error()));
    if (emoteNetState_.get() != *emote)
        emoteNetState_.push(String(*emote));
    humanoidDanceNetState_.set(dance_.name);
    return {};
}

std::expected<void, StarException>
Player::set_net_armor_secret_(EquipmentSlot slot, std::shared_ptr<ArmorItem> const& armor,
                              bool visible) {
    auto slotNameResult = enum_name<EQUIPMENT_SLOT_NAMES>(slot);
    if (!slotNameResult)
        return std::unexpected(std::move(slotNameResult.error()));
    auto const& slotName = *slotNameResult;
    ItemDescriptor descriptor = visible ? item_safe_descriptor(armor) : ItemDescriptor();
    auto versioningResult = root().content().get<VersioningDatabase>();
    if (!versioningResult)
        return std::unexpected(std::move(versioningResult.error()));
    auto versioning = std::move(*versioningResult);
    auto storeResult = descriptor.disk_store(*versioning);
    if (!storeResult)
        return std::unexpected(std::move(storeResult.error()));
    auto store = std::move(*storeResult);
    if (auto result = set_secret_property(Star::format("armorWearer.{}.data", slotName), store);
        !result)
        return std::unexpected(std::move(result.error()));
    if (armorSecretNetVersions_.empty()) {
        if (auto result = set_secret_property("armorWearer.replicating", true); !result)
            return std::unexpected(std::move(result.error()));
    }
    return set_secret_property(Star::format("armorWearer.{}.version", slotName),
                               ++armorSecretNetVersions_[slot]);
}

std::expected<void, StarException> Player::set_net_armor_secrets_(bool includeEmpty) {
    if (clientContext_ && clientContext_->net_compatibility_rules().version() < 9) {
        for (std::uint8_t i = 0; i != 12; ++i) {
            auto slot = EquipmentSlot(static_cast<std::uint8_t>(EquipmentSlot::Cosmetic1) + i);
            auto storedResult = inventory_->items_at(slot);
            if (!storedResult)
                return std::unexpected(std::move(storedResult.error()));
            auto stored = std::move(*storedResult);
            auto item = as<ArmorItem>(stored);
            bool visible = inventory_->equipment_visibility(slot);
            if ((item && visible) || includeEmpty) {
                if (auto result = set_net_armor_secret_(slot, item, visible); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> Player::apply_net_armor_secrets_() {
    if (!is_slave() || !get_secret_property_ref("armorWearer.replicating"))
        return {};
    auto database = root().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    for (std::uint8_t i = 0; i != 12; ++i) {
        auto slot = EquipmentSlot(static_cast<std::uint8_t>(EquipmentSlot::Cosmetic1) + i);
        auto name = enum_name<EQUIPMENT_SLOT_NAMES>(slot);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto version = get_secret_property(Star::format("armorWearer.{}.version", *name), 0);
        if (!version)
            return std::unexpected(std::move(version.error()));
        if (!version->is_type(Json::Type::Int))
            continue;
        auto revision = version->as<std::uint64_t>();
        if (!revision)
            return std::unexpected(std::move(revision.error()));
        if (*revision <= armorSecretNetVersions_.value(slot, 0))
            continue;
        std::shared_ptr<ArmorItem> item;
        if (auto data = get_secret_property_ref(Star::format("armorWearer.{}.data", *name))) {
            DataStreamReader reader{std::span<char const>(data->get().utf8())};
            auto store = reader.read<Json>();
            if (!store)
                return std::unexpected(std::move(store.error()));
            if (auto loaded = (*database)->disk_load(*store, item); !loaded)
                return std::unexpected(std::move(loaded.error()));
        }
        auto applied = inventory_->set_item(slot, item);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        if (!*applied)
            return std::unexpected(ItemException("Could not apply replicated cosmetic armor"));
        armor_->set_cosmetic_item(i, item);
        armorSecretNetVersions_[slot] = *revision;
    }
    return {};
}

void Player::set_admin(bool isAdmin) {
    isAdmin_ = isAdmin;
}

bool Player::is_admin() const {
    return isAdmin_;
}

std::expected<void, StarException> Player::set_favorite_color(Color color) {
    identity_.color = color.to_rgba();
    return update_identity();
}

Color Player::favorite_color() const {
    return Color::rgba(identity_.color);
}

bool Player::is_teleporting() const {
    return (state_ == State::TeleportIn) || (state_ == State::TeleportOut);
}

bool Player::is_teleporting_out() const {
    return in_world() && (state_ == State::TeleportOut) && teleportTimer_ >= 0.0f;
}

std::expected<bool, StarException> Player::can_deploy() {
    return deployment_->can_deploy();
}

void Player::deploy_abort(String const& animationType) {
    teleportAnimationType_ = animationType;
    deployment_->set_deploying(false);
}

bool Player::is_deploying() const {
    return deployment_->is_deploying();
}

bool Player::is_deployed() const {
    return deployment_->is_deployed();
}

static PlayerBusyState strongest_busy_state(std::uint8_t states) {
    if (states & std::to_underlying(PlayerBusyState::Menu))
        return PlayerBusyState::Menu;
    if (states & std::to_underlying(PlayerBusyState::Chatting))
        return PlayerBusyState::Chatting;
    return PlayerBusyState::None;
}

PlayerBusyState Player::busy_state() const {
    return strongest_busy_state(busyStates_);
}

bool Player::busy_state_active(PlayerBusyState state) const {
    return busyStates_ & std::to_underlying(state);
}

bool Player::busy_indicator_hidden(PlayerBusyState state) const {
    return hiddenBusyIndicators_ & std::to_underlying(state);
}

std::expected<void, StarException> Player::set_busy_states(bool menu, bool chatting) {
    auto active = (menu ? std::to_underlying(PlayerBusyState::Menu) : 0) |
                  (chatting ? std::to_underlying(PlayerBusyState::Chatting) : 0);
    return update_busy_indicator_(active, hiddenBusyIndicators_);
}

std::expected<void, StarException> Player::set_busy_indicator_hidden(PlayerBusyState state,
                                                                     bool hidden) {
    auto bit = std::to_underlying(state);
    return update_busy_indicator_(busyStates_, hidden ? hiddenBusyIndicators_ | bit
                                                      : hiddenBusyIndicators_ & ~bit);
}

std::expected<void, StarException> Player::update_busy_indicator_(std::uint8_t active,
                                                                  std::uint8_t hidden) {
    if (busyStates_ == active && hiddenBusyIndicators_ == hidden)
        return {};
    auto shown = strongest_busy_state(active & ~hidden);
    if (shown != strongest_busy_state(busyStates_ & ~hiddenBusyIndicators_)) {
        auto name = enum_name<PLAYER_BUSY_STATE_NAMES>(shown);
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (auto result = effectsAnimator_->set_state("busy", String(*name)); !result)
            return std::unexpected(std::move(result.error()));
    }
    busyStates_ = active;
    hiddenBusyIndicators_ = hidden;
    return {};
}

void Player::reset_team_appearance_() {
    teamName_.reset();
    teamPortrait_ = Json();
    ++teamAppearanceRevision_;
}

std::expected<void, StarException> Player::set_team_name(std::optional<String> name) {
    if (name && name->empty())
        name.reset();
    if (name) {
        auto length = name->size();
        if (!length)
            return std::unexpected(std::move(length.error()));
        if (*length > 64) {
            auto truncated = name->substr(0, 64);
            if (!truncated)
                return std::unexpected(std::move(truncated.error()));
            name = std::move(*truncated);
        }
    }
    if (teamName_ != name) {
        teamName_ = std::move(name);
        ++teamAppearanceRevision_;
    }
    return {};
}

std::expected<void, StarException> Player::set_team_portrait(Json const& portrait) {
    if (teamPortrait_ == portrait)
        return {};
    Json replacement;
    if (!portrait.is_null()) {
        auto layers = portrait.array_ref();
        if (!layers)
            return std::unexpected(std::move(layers.error()));
        if (layers->get().size() > 32)
            return std::unexpected(PlayerException("Team portrait exceeds 32 drawables"));
        auto metadata = root().content().get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        // Publish only a fully validated, canonical wire image. Null restores the head;
        // an empty array is an explicit portrait with no layers.
        JsonArray canonical;
        canonical.reserve(layers->get().size());
        for (auto const& layer : layers->get()) {
            auto drawable = Drawable::create(**metadata, layer);
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            if (std::holds_alternative<std::monostate>(drawable->part))
                return std::unexpected(PlayerException("Expected an image, line or poly drawable"));
            auto encoded = drawable->to_json();
            if (!encoded)
                return std::unexpected(std::move(encoded.error()));
            canonical.push_back(std::move(*encoded));
        }
        replacement = std::move(canonical);
    }
    if (teamPortrait_ != replacement) {
        teamPortrait_ = std::move(replacement);
        ++teamAppearanceRevision_;
    }
    return {};
}

std::expected<void, StarException> Player::teleport_out(String const& animationType, bool deploy) {
    reset_presentation();
    state_ = State::TeleportOut;
    teleportAnimationType_ = animationType;
    {
        if (auto result = effectsAnimator_->set_state("teleport", teleportAnimationType_ + "Out");
            !result)
            return std::unexpected(std::move(result.error()));
    }
    deployment_->set_deploying(deploy);
    {
        if (auto result = deployment_->teleport_out(); !result)
            return std::unexpected(std::move(result.error()));
    }
    teleportTimer_ = deploy ? config_->deployOutTime : config_->teleportOutTime;
    return {};
}

std::expected<void, StarException> Player::teleport_in() {
    reset_presentation();
    state_ = State::TeleportIn;
    if (auto result = effectsAnimator_->set_state("teleport", teleportAnimationType_ + "In");
        !result)
        return std::unexpected(std::move(result.error()));
    teleportTimer_ = deployment_->is_deployed() ? config_->deployInTime : config_->teleportInTime;
    auto config = live_config_();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& effects = (*config)->teleportInStatusEffects;
    if (!effects)
        return std::unexpected(effects.error());
    return statusController_->add_ephemeral_effects(*effects);
}

std::expected<void, StarException> Player::teleport_abort() {
    reset_presentation();
    state_ = State::TeleportIn;
    {
        if (auto result = effectsAnimator_->set_state("teleport", "abort"); !result)
            return std::unexpected(std::move(result.error()));
    }
    deployment_->set_deploying(deployment_->is_deployed());
    teleportTimer_ = config_->teleportInTime;
    return {};
}

std::expected<void, StarException> Player::move_to(Vec2F const& footPosition) {
    auto offsetResult = feet_offset();
    if (!offsetResult)
        return std::unexpected(std::move(offsetResult.error()));
    auto offset = std::move(*offsetResult);
    reset_presentation();
    movementController_->set_position(footPosition - offset);
    movementController_->set_velocity(Vec2F());
    return {};
}

std::shared_ptr<Item> Player::primary_hand_item() const {
    return tools_->primary_hand_item();
}

std::shared_ptr<Item> Player::alt_hand_item() const {
    return tools_->alt_hand_item();
}

std::expected<Uuid, StarException> Player::uuid() const {
    auto id = unique_id();
    if (!id)
        return std::unexpected(PlayerException("Player has no unique id"));
    return Uuid::from_hex((*id).utf8());
}

PlayerMode Player::mode_type() const {
    return modeType_;
}

std::expected<void, StarException> Player::set_mode_type(PlayerMode mode) {
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/playermodes.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto name = enum_name<PLAYER_MODE_NAMES>(mode);
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto rules = config->get(String(*name)).and_then([](Json const& value) {
        return PlayerModeConfig::create(value);
    });
    if (!rules)
        return std::unexpected(std::move(rules.error()));
    modeConfig_ = std::move(*rules);
    modeType_ = mode;
    return {};
}

PlayerModeConfig const& Player::mode_config() const& {
    return modeConfig_;
}

ShipUpgrades const& Player::ship_upgrades() const& {
    return shipUpgrades_;
}

void Player::set_ship_upgrades(ShipUpgrades const& shipUpgrades) {
    if (shipUpgrades_ != shipUpgrades)
        shipUpgrades_ = shipUpgrades;
}

std::expected<void, StarException> Player::apply_ship_upgrades(Json upgrades) {
    auto playerUuid = uuid();
    if (!playerUuid)
        return std::unexpected(std::move(playerUuid.error()));
    if (clientContext_->player_uuid() == *playerUuid) {
        if (auto result = clientContext_->rpc_interface()->invoke_remote("ship.applyShipUpgrades",
                                                                         std::move(upgrades));
            !result)
            return std::unexpected(std::move(result.error()));
    } else {
        if (auto result = shipUpgrades_.apply(upgrades); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

void Player::set_ship_species(String species) {
    shipSpecies_ = std::move(species);
}

String Player::ship_species() const {
    return shipSpecies_;
}

std::expected<String, StarException> Player::name() const {
    return identity_.name;
}

std::expected<void, StarException> Player::set_name(String const& name) {
    identity_.name = name;
    return update_identity();
}

std::optional<String> Player::status_text() const {
    return {};
}

bool Player::display_nametag() const {
    return true;
}

std::expected<Vec3B, StarException> Player::nametag_color() const {
    auto config = live_config_();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->nametagColor;
}

std::expected<Vec2F, StarException> Player::nametag_origin() const {
    return mouth_position(false);
}

std::expected<String, StarException> Player::nametag() const {
    auto valueResult = get_secret_property("nametag");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    if (value.is_type(Json::Type::String))
        return value.as<String>();
    return identity_.name;
}

std::expected<void, StarException> Player::set_nametag(std::optional<String> nametag) {
    return set_secret_property("nametag", nametag ? Json(*nametag) : Json());
}

std::expected<void, StarException> Player::update_identity() {
    identityUpdated_ = true;
    auto const& oldIdentity = humanoid()->identity();
    identity_.record_image_changes(oldIdentity);
    // Rebuilding the humanoid also reloads unrelated species and equipment assets.
    ImageScriptScope native({});
    if (identity_.species != oldIdentity.species || identity_.imagePath != oldIdentity.imagePath)
        return refresh_humanoid_parameters();
    return humanoid()->set_identity(identity_);
}

std::expected<void, StarException> Player::set_humanoid_parameter(String key,
                                                                  std::optional<Json> value) {
    auto parameters = humanoidParameters_;
    if (value)
        parameters.set(std::move(key), std::move(*value));
    else
        parameters.erase(key);
    return set_humanoid_parameters(std::move(parameters));
}

std::optional<Json> Player::get_humanoid_parameter(String key) {
    return humanoidParameters_.maybe(key);
}

std::expected<void, StarException> Player::set_humanoid_parameters(JsonObject parameters) {
    auto applied = currentNetHumanoid_->set_humanoid_parameters(parameters);
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    humanoidParameters_ = std::move(parameters);
    return {};
}

JsonObject Player::get_humanoid_parameters() {
    return humanoidParameters_;
}

void Player::set_death_particle_burst(std::optional<String> const& emitter) {
    deathParticleBurst_.set(emitter);
}

std::expected<void, StarException> Player::set_body_directives(String const& directives) {
    identity_.bodyDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_emote_directives(String const& directives) {
    identity_.emoteDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_hair_group(String const& group) {
    identity_.hairGroup = group;
    return update_identity();
}

std::expected<void, StarException> Player::set_hair_type(String const& type) {
    identity_.hairType = type;
    return update_identity();
}

std::expected<void, StarException> Player::set_hair_directives(String const& directives) {
    identity_.hairDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_hair_group(String const& group) {
    identity_.facialHairGroup = group;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_hair_type(String const& type) {
    identity_.facialHairType = type;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_hair_directives(String const& directives) {
    identity_.facialHairDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_mask_group(String const& group) {
    identity_.facialMaskGroup = group;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_mask_type(String const& type) {
    identity_.facialMaskType = type;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_mask_directives(String const& directives) {
    identity_.facialMaskDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_hair(String const& group, String const& type,
                                                    String const& directives) {
    identity_.hairGroup = group;
    identity_.hairType = type;
    identity_.hairDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_hair(String const& group, String const& type,
                                                           String const& directives) {
    identity_.facialHairGroup = group;
    identity_.facialHairType = type;
    identity_.facialHairDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_facial_mask(String const& group, String const& type,
                                                           String const& directives) {
    identity_.facialMaskGroup = group;
    identity_.facialMaskType = type;
    identity_.facialMaskDirectives = directives;
    return update_identity();
}

std::expected<void, StarException> Player::set_species(String const& species) {
    auto databaseResult = root().content().get<SpeciesDatabase>();
    if (!databaseResult)
        return std::unexpected(std::move(databaseResult.error()));
    auto database = std::move(*databaseResult);
    if (auto result = database->species(species); !result)
        return std::unexpected(std::move(result.error()));
    identity_.species = species;
    return update_identity();
}

Gender Player::gender() const {
    return identity_.gender;
}

std::expected<void, StarException> Player::set_gender(Gender const& gender) {
    identity_.gender = gender;
    return update_identity();
}

String Player::species() const {
    return identity_.species;
}

std::expected<void, StarException> Player::set_personality(Personality const& personality) {
    identity_.personality = personality;
    return update_identity();
}

std::expected<void, StarException> Player::set_image_path(std::optional<String> const& imagePath) {
    identity_.imagePath = imagePath;
    return update_identity();
}

std::shared_ptr<Humanoid> Player::humanoid() {
    return currentNetHumanoid_->humanoid();
}
std::shared_ptr<Humanoid> Player::humanoid() const {
    return currentNetHumanoid_->humanoid();
}

HumanoidIdentity const& Player::identity() const {
    return identity_;
}

std::expected<void, StarException> Player::set_identity(HumanoidIdentity identity) {
    identity_ = std::move(identity);
    return update_identity();
}

List<String> Player::pull_queued_messages() {
    return std::exchange(queuedMessages_, {});
}

List<std::shared_ptr<Item>> Player::pull_queued_item_drops() {
    return std::exchange(queuedItemPickups_, {});
}

std::expected<void, StarException> Player::queue_ui_message(String const& message) {
    if (!is_slave())
        queuedMessages_.push_back(message);
    return {};
}

void Player::queue_item_pickup_message(std::shared_ptr<Item> const& item) {
    if (!is_slave())
        queuedItemPickups_.push_back(item);
}

std::expected<void, StarException> Player::add_chat_message(String const& message,
                                                            Json const& config) {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((!is_slave()));
    }
    auto mouthResult = mouth_position();
    if (!mouthResult)
        return std::unexpected(std::move(mouthResult.error()));
    auto mouth = std::move(*mouthResult);
    pendingChatActions_.push_back(SayChatAction{entity_id(), message, mouth, config});
    chatMessage_ = message;
    chatMessageUpdated_ = true;
    chatMessageChanged_ = true;
    return {};
}

void Player::add_emote(HumanoidEmote const& emote, std::optional<float> emoteCooldown) {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((!is_slave()));
    }
    emoteState_ = emote;
    emoteCooldownTimer_ = GameTimer(emoteCooldown.value_or(config_->emoteCooldown));
}
std::expected<void, StarException> Player::set_dance(std::optional<String> const& danceName) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed(!is_slave());
    assert(!is_slave());
    return dance_.set(root(), danceName);
}

std::pair<HumanoidEmote, float> Player::current_emote() const {
    return std::make_pair(emoteState_, emoteCooldownTimer_.remaining);
}

Player::State Player::current_state() const {
    return state_;
}

List<ChatAction> Player::pull_pending_chat_actions() {
    return std::exchange(pendingChatActions_, {});
}

std::expected<std::optional<String>, StarException> Player::inspection_log_name() const {
    auto identifier = unique_id();
    if (identifier) {
        auto hash = xx_hash3_128(std::span<char const>(identifier->utf8()));
        auto bytes = std::bit_cast<std::array<char, sizeof(hash)>>(hash);
        return String("Player #") + hex_encode(std::span<char const>(bytes));
    }
    return identifier;
}

std::expected<std::optional<String>, StarException>
Player::inspection_description(String const&) const {
    return description_;
}

std::expected<float, StarException> Player::beam_gun_radius() const {
    return tools_->beam_gun_radius();
}

std::expected<bool, StarException> Player::instrument_playing() {
    return songbook_->instrument_playing();
}

std::expected<void, StarException> Player::instrument_equipped(String const& instrumentKind) {
    if (can_use_tool()) {
        auto mouthResult = mouth_position();
        if (!mouthResult)
            return std::unexpected(std::move(mouthResult.error()));
        auto mouth = std::move(*mouthResult);
        songbook_->keep_alive(instrumentKind, mouth);
    }
    return {};
}

std::expected<void, StarException> Player::interact(InteractAction action) {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((!is_slave()));
    }
    queue_interact_action(RpcPromise<InteractAction>::make_fulfilled(std::move(action)));
    return {};
}

std::expected<void, StarException> Player::add_effect_emitters(StringSet const& emitters) {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((!is_slave()));
    }
    effectEmitter_->add_effect_sources("normal", emitters);
    return {};
}

std::expected<void, StarException> Player::request_emote(String const& emote) {
    auto stateResult = enum_value<HUMANOID_EMOTE_NAMES>(emote);
    if (!stateResult)
        return std::unexpected(std::move(stateResult.error()));
    auto state = *stateResult;
    if (state != HumanoidEmote::Idle &&
        (emoteState_ == state || emoteState_ == HumanoidEmote::Idle ||
         emoteState_ == HumanoidEmote::Blink))
        add_emote(state, {});
    return {};
}

ActorMovementController& Player::movement_controller() {
    return *movementController_;
}

StatusController& Player::status_controller() {
    return *statusController_;
}

std::expected<List<PhysicsForceRegion>, StarException> Player::force_regions() const {
    return tools_->force_regions();
}

std::shared_ptr<StatusController> Player::status_controller_ptr() {
    return statusController_;
}

std::shared_ptr<ActorMovementController> Player::movement_controller_ptr() {
    return movementController_;
}

std::shared_ptr<PlayerConfig const> Player::config() const {
    return config_;
}

std::expected<std::shared_ptr<PlayerConfig const>, StarException> Player::live_config_() const {
    auto& content = root().content();
    auto publication = content.publication();
    if (config_->publication == publication)
        return config_;
    // Concurrent readers may be bound to different snapshots. Return our own
    // resolved value even if a reader on another publication replaces the cache.
    auto live = std::atomic_load(&liveConfig_);
    if (live && live->publication == publication)
        return live;
    auto factory = content.get<PlayerFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    live = (*factory)->config();
    std::atomic_store(&liveConfig_, live);
    return live;
}

std::shared_ptr<Songbook> Player::songbook() const {
    return songbook_;
}

std::shared_ptr<QuestManager> Player::quest_manager() const {
    return questManager_;
}

std::expected<Json, StarException> Player::disk_store() {
    JsonObject storage;
    for (auto&& script : genericScriptContexts_) {
        auto entryResult = script.second->get_script_storage();
        if (!entryResult)
            return std::unexpected(std::move(entryResult.error()));
        auto entry = std::move(*entryResult);
        if (!entry.empty())
            storage[script.first] = std::move(entry);
    }
    auto id = unique_id();
    if (!id)
        return std::unexpected(PlayerException("Player has no unique id"));
    auto mode = enum_name<PLAYER_MODE_NAMES>(modeType_);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto universeMapResult = universeMap_->to_json();
    if (!universeMapResult)
        return std::unexpected(std::move(universeMapResult.error()));
    auto universeMap = std::move(*universeMapResult);
    auto techsResult = techs_.to_json();
    if (!techsResult)
        return std::unexpected(std::move(techsResult.error()));
    auto techs = std::move(*techsResult);
    auto identityResult = identity_.to_json();
    if (!identityResult)
        return std::unexpected(std::move(identityResult.error()));
    auto identity = std::move(*identityResult);
    auto teamResult = get_team().to_json();
    if (!teamResult)
        return std::unexpected(std::move(teamResult.error()));
    auto team = std::move(*teamResult);
    auto inventoryResult = inventory_->store();
    if (!inventoryResult)
        return std::unexpected(std::move(inventoryResult.error()));
    auto inventory = std::move(*inventoryResult);
    auto movementResult = movementController_->store_state();
    if (!movementResult)
        return std::unexpected(std::move(movementResult.error()));
    auto movement = std::move(*movementResult);
    auto techControllerResult = techController_->disk_store();
    if (!techControllerResult)
        return std::unexpected(std::move(techControllerResult.error()));
    auto techController = std::move(*techControllerResult);
    auto statusControllerResult = statusController_->disk_store();
    if (!statusControllerResult)
        return std::unexpected(std::move(statusControllerResult.error()));
    auto statusController = std::move(*statusControllerResult);
    auto questsResult = questManager_->disk_store();
    if (!questsResult)
        return std::unexpected(std::move(questsResult.error()));
    auto quests = std::move(*questsResult);
    auto companionsResult = companions_->disk_store();
    if (!companionsResult)
        return std::unexpected(std::move(companionsResult.error()));
    auto companions = std::move(*companionsResult);
    auto deploymentResult = deployment_->disk_store();
    if (!deploymentResult)
        return std::unexpected(std::move(deploymentResult.error()));
    auto deployment = std::move(*deploymentResult);
    return JsonObject{{"uuid", *id},
                      {"description", description_},
                      {"modeType", String(*mode)},
                      {"shipUpgrades", shipUpgrades_.to_json()},
                      {"shipSpecies", !shipSpecies_.empty() ? shipSpecies_ : identity_.species},
                      {"blueprints", blueprints_->to_json()},
                      {"universeMap", std::move(universeMap)},
                      {"codexes", codexes_->to_json()},
                      {"techs", std::move(techs)},
                      {"identity", std::move(identity)},
                      {"team", std::move(team)},
                      {"inventory", std::move(inventory)},
                      {"movementController", std::move(movement)},
                      {"techController", std::move(techController)},
                      {"statusController", std::move(statusController)},
                      {"log", log_.to_json()},
                      {"aiState", aiState_.to_json()},
                      {"quests", std::move(quests)},
                      {"companions", std::move(companions)},
                      {"deployment", std::move(deployment)},
                      {"genericProperties", genericProperties_},
                      {"genericScriptStorage", std::move(storage)},
                      {"humanoidParameters", humanoidParameters_}};
}

std::expected<ByteArray, StarException> Player::net_store(NetCompatibilityRules rules) {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);
    auto id = unique_id();
    if (!id)
        return std::unexpected(PlayerException("Player has no unique id"));
    if (auto result = ds.write(*id); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(description_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(modeType_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(identity_); !result)
        return std::unexpected(std::move(result.error()));
    if (rules.version() >= 10) {
        if (auto result = ds.write(humanoidParameters_); !result)
            return std::unexpected(std::move(result.error()));
    }
    return ds.take_data();
}

std::expected<void, StarException> Player::finalize_creation() {
    blueprints_ = std::make_shared<PlayerBlueprints>();
    techs_ = {};
    auto databaseResult = root().content().get<ItemDatabase>();
    if (!databaseResult)
        return std::unexpected(std::move(databaseResult.error()));
    auto database = std::move(*databaseResult);
    for (auto const& descriptor : config_->defaultItems) {
        auto itemResult = database->item(descriptor);
        if (!itemResult)
            return std::unexpected(std::move(itemResult.error()));
        auto item = std::move(*itemResult);
        if (auto result = inventory_->add_items(item); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto speciesDatabaseResult = root().content().get<SpeciesDatabase>();
    if (!speciesDatabaseResult)
        return std::unexpected(std::move(speciesDatabaseResult.error()));
    auto speciesDatabase = std::move(*speciesDatabaseResult);
    auto speciesDefinitionResult = speciesDatabase->species(identity_.species);
    if (!speciesDefinitionResult)
        return std::unexpected(std::move(speciesDefinitionResult.error()));
    auto speciesDefinition = std::move(*speciesDefinitionResult);
    for (auto const& descriptor : speciesDefinition->default_items()) {
        auto itemResult = database->item(descriptor);
        if (!itemResult)
            return std::unexpected(std::move(itemResult.error()));
        auto item = std::move(*itemResult);
        if (auto result = inventory_->add_items(item); !result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& descriptor : config_->defaultBlueprints)
        blueprints_->add(descriptor);
    for (auto const& descriptor : speciesDefinition->default_blueprints())
        blueprints_->add(descriptor);
    if (auto result = refresh_equipment(); !result)
        return std::unexpected(std::move(result.error()));
    state_ = State::Idle;
    emoteState_ = HumanoidEmote::Idle;
    if (auto result = synchronize_equipment_status_effects(*armor_, *tools_, *statusController_);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = statusController_->reset_all_resources(); !result)
        return std::unexpected(std::move(result.error()));
    effectEmitter_->reset();
    description_ = Star::format("This {} seems to have nothing to say for {}self.",
                                identity_.gender == Gender::Male ? "guy" : "gal",
                                identity_.gender == Gender::Male ? "him" : "her");
    return {};
}

bool Player::invisible() const {
    return statusController_->stat_positive("invisible");
}

std::expected<void, StarException> Player::animate_portrait(float dt) {
    if (auto result = humanoid()->animate(dt, {}); !result)
        return std::unexpected(std::move(result.error()));
    if (emoteCooldownTimer_.tick(dt))
        emoteState_ = HumanoidEmote::Idle;
    return humanoid()->set_emote_state(emoteState_);
}

std::expected<bool, StarException> Player::is_outside() {
    if (!in_world())
        return false;
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    auto undergroundResult = currentWorld.is_underground(position());
    if (!undergroundResult)
        return std::unexpected(std::move(undergroundResult.error()));
    auto underground = std::move(*undergroundResult);
    if (underground)
        return false;
    auto mouthResult = mouth_position();
    if (!mouthResult)
        return std::unexpected(std::move(mouthResult.error()));
    auto mouth = std::move(*mouthResult);
    auto occupiedResult = currentWorld.tile_is_occupied(Vec2I::floor(mouth), TileLayer::Background);
    if (!occupiedResult)
        return std::unexpected(std::move(occupiedResult.error()));
    auto occupied = std::move(*occupiedResult);
    return !occupied;
}

std::expected<void, StarException> Player::drop_selected_items(
    std::function<std::expected<bool, StarException>(std::shared_ptr<Item>)> filter) {
    auto currentWorld = maybe_world();
    if (!currentWorld)
        return {};
    return inventory_->for_each_item(
        [&](InventorySlot const&,
            std::shared_ptr<Item>& item) -> std::expected<void, StarException> {
            if (!item)
                return {};
            if (filter) {
                auto selectedResult = filter(item);
                if (!selectedResult)
                    return std::unexpected(std::move(selectedResult.error()));
                auto selected = std::move(*selectedResult);
                if (!selected)
                    return {};
            }
            auto angleResult = root().random().uniform_float(-std::numbers::pi, std::numbers::pi);
            if (!angleResult)
                return std::unexpected(std::move(angleResult.error()));
            auto angle = std::move(*angleResult);
            auto dropResult = ItemDrop::throw_drop(root(), std::exchange(item, {}), position(),
                                                   velocity(), Vec2F::with_angle(angle), true);
            if (!dropResult)
                return std::unexpected(std::move(dropResult.error()));
            auto drop = std::move(*dropResult);
            return currentWorld->get().add_entity(std::move(drop));
        });
}

std::expected<void, StarException> Player::drop_everything() {
    return drop_selected_items({});
}

bool Player::is_perma_dead() const {
    if (!is_dead())
        return false;
    return modeConfig_.permadeath;
}

bool Player::interrupt_radio_message() {
    return std::exchange(interruptRadioMessage_, false);
}

std::expected<std::optional<RadioMessage>, StarException> Player::pull_pending_radio_message() {
    if (pendingRadioMessages_.empty())
        return std::optional<RadioMessage>{};
    auto& first = pendingRadioMessages_.front();
    if (first.unique)
        log_.add_radio_message(first.messageId);
    std::expected<std::optional<RadioMessage>, StarException> message(std::in_place, std::in_place,
                                                                      std::move(first));
    pendingRadioMessages_.pop_front();
    return message;
}

std::expected<void, StarException> Player::queue_radio_message(Json const& messageConfig,
                                                               float delay) {
    auto checked = process_radio_message_(messageConfig, delay);
    if (!checked)
        return std::unexpected(std::move(checked.error()));
    if (*checked)
        (void)root().logger().warn("Couldn't queue radio message: {}", **checked);
    return {};
}

std::expected<std::optional<String>, StarException>
Player::process_radio_message_(Json const& config, float delay) {
    auto database = root().content().get<RadioMessageDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto resolved = (*database)->resolve_radio_message(config, shipSpecies_, identity_.species);
    if (!resolved)
        return Star::format("invalid radio message: {}", resolved.error().what());
    auto& message = *resolved;
    if (message.type == RadioMessageType::Tutorial) {
        auto configuration = root().configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        auto enabled = (*configuration)->get("tutorialMessages").and_then(&Json::as<bool>);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        if (!*enabled)
            return {};
    }
    if (!message.portraitImage.empty()) {
        auto first = message.portraitImage[0];
        if (!first)
            return std::unexpected(std::move(first.error()));
        if (*first != '/') {
            auto ai = root().content().get<AiDatabase>();
            if (!ai)
                return std::unexpected(std::move(ai.error()));
            auto portrait = (*ai)->portrait_image(shipSpecies_, message.portraitImage);
            if (!portrait)
                return std::unexpected(std::move(portrait.error()));
            message.portraitImage = std::move(*portrait);
        }
    }
    if (log_.has_radio_message(message.messageId))
        return {};
    // A mission accepts one request per world, including when the first is delayed.
    if (message.type == RadioMessageType::Mission && !missionRadioMessages_.add(message.messageId))
        return {};
    for (auto const& pending : pendingRadioMessages_) {
        if (pending.messageId == message.messageId)
            return {};
    }
    for (auto& [timer, delayed] : delayedRadioMessages_) {
        if (delayed.messageId == message.messageId) {
            if (delay == 0)
                timer.set_done();
            return {};
        }
    }
    if (delay > 0)
        delayedRadioMessages_.emplace_back(GameTimer(delay), std::move(message));
    else
        enqueue_radio_message_(std::move(message));
    return {};
}

void Player::enqueue_radio_message_(RadioMessage&& message) {
    if (message.important) {
        interruptRadioMessage_ = true;
        pendingRadioMessages_.push_front(std::move(message));
    } else {
        pendingRadioMessages_.push_back(std::move(message));
    }
}

std::expected<std::optional<Json>, StarException> Player::pull_pending_cinematic() {
    if (pendingCinematic_ && pendingCinematic_->is_type(Json::Type::String)) {
        auto name = pendingCinematic_->string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        log_.add_cinematic(**name);
    }
    return std::exchange(pendingCinematic_, {});
}

std::expected<void, StarException> Player::set_pending_cinematic(Json const& cinematic,
                                                                 bool unique) {
    if (unique && cinematic.is_type(Json::Type::String)) {
        auto name = cinematic.string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (log_.has_cinematic(**name))
            return {};
    }
    pendingCinematic_ = cinematic;
    return {};
}

std::expected<void, StarException> Player::set_in_cinematic(bool inCinematic) {
    if (inCinematic) {
        if (auto result =
                statusController_->set_persistent_effects("cinematic",
                                                          config_->inCinematicStatusEffects);
            !result)
            return std::unexpected(std::move(result.error()));
    } else {
        if (auto result = statusController_->set_persistent_effects("cinematic", {}); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::optional<Player::AltMusicRequest> Player::pull_pending_alt_music() {
    return std::exchange(pendingAltMusic_, {});
}

std::optional<PlayerWarpRequest> Player::pull_pending_warp() {
    return std::exchange(pendingWarp_, {});
}

void Player::set_pending_warp(String const& action, std::optional<String> const& animation,
                              bool deploy) {
    pendingWarp_ = PlayerWarpRequest{action, animation, deploy};
}

std::expected<std::optional<std::pair<Json, RpcPromiseKeeper<Json>>>, StarException>
Player::pull_pending_confirmation() {
    if (pendingConfirmations_.empty())
        return std::optional<std::pair<Json, RpcPromiseKeeper<Json>>>{};
    auto confirmationResult = pendingConfirmations_.take_front();
    if (!confirmationResult)
        return std::unexpected(std::move(confirmationResult.error()));
    auto confirmation = std::move(*confirmationResult);
    return std::optional<std::pair<Json, RpcPromiseKeeper<Json>>>{std::move(confirmation)};
}

void Player::queue_confirmation(Json const& dialogConfig,
                                RpcPromiseKeeper<Json> const& resultPromise) {
    pendingConfirmations_.push_back(std::make_pair(dialogConfig, resultPromise));
}

AiState const& Player::ai_state() const {
    return aiState_;
}

AiState& Player::ai_state() {
    return aiState_;
}

bool Player::inspecting() const {
    return is<InspectionTool>(tools_->primary_hand_item()) ||
           is<InspectionTool>(tools_->alt_hand_item());
}

std::expected<EntityHighlightEffect, StarException>
Player::inspection_highlight(std::shared_ptr<InspectableEntity> const& inspectableEntity) const {
    auto tool = as<InspectionTool>(tools_->primary_hand_item());
    if (!tool)
        tool = as<InspectionTool>(tools_->alt_hand_item());
    EntityHighlightEffect result;
    if (!tool)
        return result;
    auto nameResult = inspectableEntity->inspection_log_name();
    if (!nameResult)
        return std::unexpected(std::move(nameResult.error()));
    auto name = std::move(*nameResult);
    if (!name)
        return result;
    auto levelResult = tool->inspection_highlight_level(inspectableEntity);
    if (!levelResult)
        return std::unexpected(std::move(levelResult.error()));
    auto level = std::move(*levelResult);
    result.level = level;
    if (result.level > 0) {
        if (interestingObjects_.contains(*name))
            result.type = EntityHighlightEffectType::Interesting;
        else if (log_.has_scanned_object(*name))
            result.type = EntityHighlightEffectType::Inspected;
        else
            result.type = EntityHighlightEffectType::Inspectable;
    }
    return result;
}

std::expected<Vec2F, StarException> Player::camera_position() {
    if (auto currentWorld = maybe_world()) {
        if (auto anchor = as<LoungeAnchor>(movementController_->entity_anchor())) {
            if (anchor->cameraFocus) {
                auto state = movementController_->anchor_state();
                if (!state)
                    return std::unexpected(
                        PlayerException("Player lounge anchor has no anchor state"));
                if (auto entity = currentWorld->get().entity(state->entityId))
                    return entity->position();
            }
        }
        if (cameraFocusEntity_) {
            if (auto entity = currentWorld->get().entity(*cameraFocusEntity_))
                return entity->position();
            cameraFocusEntity_ = {};
        }
    }
    return position();
}

std::shared_ptr<NetworkedAnimator> Player::effects_animator() {
    return effectsAnimator_;
}

const String SECRET_PROPERTY_PREFIX =
    std::string("\0JsonProperty\0", sizeof("\0JsonProperty\0") - 1);

std::optional<StringView> Player::get_secret_property_view(String const& name) const {
    if (auto tag = effectsAnimator_->global_tag(SECRET_PROPERTY_PREFIX + name)) {
        auto const& view = tag->get().utf8();
        DataStreamReader buffer{std::span<char const>(view)};
        auto type = buffer.read<std::uint8_t>();
        if (!type || static_cast<Json::Type>(*type - 1) != Json::Type::String)
            return {};
        auto len = buffer.read_vlq_u();
        if (!len)
            return {};
        auto pos = buffer.pos();
        if (!pos)
            return {};
        if (*pos <= buffer.size() && *len == buffer.size() - *pos)
            return StringView(std::string_view(view).substr(*pos, *len));
    }
    return {};
}

std::optional<std::reference_wrapper<String const>>
Player::get_secret_property_ref(String const& name) const {
    return effectsAnimator_->global_tag(SECRET_PROPERTY_PREFIX + name);
}

std::expected<Json, StarException> Player::get_secret_property(String const& name,
                                                               Json defaultValue) const {
    if (auto tag = effectsAnimator_->global_tag(SECRET_PROPERTY_PREFIX + name)) {
        DataStreamReader buffer{std::span<char const>(tag->get().utf8())};
        auto value = buffer.read<Json>();
        if (value)
            return std::move(*value);
        if (auto result =
                root()
                    .logger()
                    .error_exception(Star::format("Exception reading secret player property '{}'",
                                                  name),
                                     ExceptionDiagnostic(value.error()));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    return defaultValue;
}

std::expected<void, StarException> Player::set_secret_property(String const& name,
                                                               Json const& value) {
    if (value) {
        DataStreamBuffer ds;
        if (auto result = ds.write(value); !result)
            return std::unexpected(std::move(result.error()));
        auto const& data = ds.data();
        effectsAnimator_->set_global_tag(SECRET_PROPERTY_PREFIX + name,
                                         String(std::string_view(data.span().data(), data.size())));
    } else {
        effectsAnimator_->remove_global_tag(SECRET_PROPERTY_PREFIX + name);
    }
    return {};
}

std::expected<void, StarException> Player::refresh_humanoid_parameters() {
    auto databaseResult = root().content().get<SpeciesDatabase>();
    if (!databaseResult)
        return std::unexpected(std::move(databaseResult.error()));
    auto database = std::move(*databaseResult);
    auto definitionResult = database->species(identity_.species);
    if (!definitionResult)
        return std::unexpected(std::move(definitionResult.error()));
    auto definition = std::move(*definitionResult);
    if (is_master() || !in_world()) {
        refreshedHumanoidParameters_.trigger();
        if (auto result = install_humanoid_(); !result)
            return std::unexpected(std::move(result.error()));
        effectsAnimator_->set_global_tag("effectDirectives", definition->effect_directives());
        deathParticleBurst_.set(humanoid()->default_death_particles());
        statusController_->set_status_property("ouchNoise",
                                               definition->ouch_noise(identity_.gender));
        scriptedAnimationParameters_.clear();
    } else {
        humanoidParameters_ = currentNetHumanoid_->humanoid_parameters();
    }
    auto armorResult = armor_->disk_store();
    if (!armorResult)
        return std::unexpected(std::move(armorResult.error()));
    auto armor = std::move(*armorResult);
    armor_->reset();
    if (auto result = armor_->disk_load(armor); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = armor_->setup_humanoid(*humanoid(), force_nude()); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = reset_humanoid_movement_parameters_(); !result)
        return std::unexpected(std::move(result.error()));
    if (in_world()) {
        if (is_master()) {
            for (auto&& script : genericScriptContexts_) {
                if (script.second->initialized()) {
                    if (auto result = script.second->remove_callbacks("animator"); !result)
                        return std::unexpected(std::move(result.error()));
                    auto callbacksResult = lua_bindings::make_networked_animator_callbacks(
                        humanoid()->networked_animator()->get());
                    if (!callbacksResult)
                        return std::unexpected(std::move(callbacksResult.error()));
                    auto callbacks = std::move(*callbacksResult);
                    if (auto result =
                            script.second->add_callbacks("animator", std::move(callbacks));
                        !result)
                        return std::unexpected(std::move(result.error()));
                    if (auto result = script.second->invoke("refreshHumanoidParameters"); !result)
                        return std::unexpected(std::move(result.error()));
                }
            }
        }
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto& currentWorld = currentWorldResult->get();
        if (currentWorld.is_client() && scriptedAnimator_.initialized()) {
            if (auto result = recover_lua_script_error(scriptedAnimator_.uninit()); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = scriptedAnimator_.remove_callbacks("animationConfig"); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = scriptedAnimator_.remove_callbacks("entity"); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = scriptedAnimator_.set_scripts(humanoid()->animation_scripts());
                !result)
                return std::unexpected(std::move(result.error()));
            auto animationCallbacksResult = lua_bindings::make_scripted_animator_callbacks(
                humanoid()->networked_animator()->get(),
                [&parameters = scriptedAnimationParameters_](String const& name,
                                                             Json const& defaultValue)
                    -> std::expected<Json, StarException> {
                    return parameters.value(name, defaultValue);
                });
            if (!animationCallbacksResult)
                return std::unexpected(std::move(animationCallbacksResult.error()));
            auto animationCallbacks = std::move(*animationCallbacksResult);
            if (auto result = scriptedAnimator_.add_callbacks("animationConfig",
                                                              std::move(animationCallbacks));
                !result)
                return std::unexpected(std::move(result.error()));
            auto entityCallbacksResult = lua_bindings::make_entity_callbacks(*this);
            if (!entityCallbacksResult)
                return std::unexpected(std::move(entityCallbacksResult.error()));
            auto entityCallbacks = std::move(*entityCallbacksResult);
            if (auto result = scriptedAnimator_.add_callbacks("entity", std::move(entityCallbacks));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = recover_lua_script_error(scriptedAnimator_.init(currentWorld, *this));
                !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    if (auto result = update_humanoid_directives_(); !result)
        return std::unexpected(std::move(result.error()));
    return humanoid()->prepare_animator_pose();
}

std::expected<void, StarException> Player::set_animation_parameter(String name, Json value) {
    scriptedAnimationParameters_.set(std::move(name), std::move(value));
    return {};
}

}  // namespace Star
