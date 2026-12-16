import star.inventory_types;
import star.json_extra;
import star.json;
import star.data_stream_extra;
import star.string;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.audio;
import star.list;
import star.map;
import star.set;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.id_map;
import star.color;
import star.bi_map;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.data_stream_devices;
import star.byte_array;
import star.encode;
import star.casting;
import star.rpc_promise;
import star.a_star;
import star.lua;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;

import star.drawable;
import star.animated_part_set;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.status_types;
import star.animation;
import star.particle;
import star.item_descriptor;
import star.world_geometry;
import star.damage;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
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
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.effect_emitter;
import star.npc;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.resource_graph;
import star.item;
import star.status_effect_item;
import star.effect_source_item;
import star.previewable_item;
import star.tool_user_item;
import star.fireable_item;
import star.swingable_item;
import star.armors;
import star.utility_lua_bindings;
import star.name_generator;
import star.stored_functions;
import star.rebuilder;

import star.npc_database;
import star.item_database;
import star.species_database;
import star.versioning_database;

import star.armor_wearer;
import star.entity_splash;

import star.net_compatibility;
namespace Star {

namespace {

std::expected<void, StarException> read_script_config(NpcVariant& variant, Json const& config,
                                                      bool generating = false) {
    auto scripts = config.get("scripts").and_then(json_to_string_list);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    if (generating) {
        auto initialScriptDelta = config.get_uint("initialScriptDelta", 5);
        if (!initialScriptDelta)
            return std::unexpected(std::move(initialScriptDelta.error()));
        variant.initialScriptDelta = *initialScriptDelta;
    }
    auto scriptConfig = config.get("scriptConfig");
    if (!scriptConfig)
        return std::unexpected(std::move(scriptConfig.error()));
    variant.scripts = std::move(*scripts);
    variant.scriptConfig = std::move(*scriptConfig);
    return {};
}

std::expected<void, StarException> read_movement_and_status(ContentSnapshot const& content,
                                                            NpcVariant& variant, Json const& config,
                                                            bool disk = false) {
    auto movement = config.get("movementParameters", {});
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    auto status =
        disk ? config.get("statusControllerSettings", {}) : config.get("statusControllerSettings");
    if (!status)
        return std::unexpected(std::move(status.error()));
    auto functions = content.get<FunctionDatabase>();
    if (!functions)
        return std::unexpected(std::move(functions.error()));
    auto multiplier = [&](String const& name) -> std::expected<float, StarException> {
        return (*functions)->evaluate(name, variant.level);
    };
    auto power = multiplier("npcLevelPowerMultiplierModifier");
    if (!power)
        return std::unexpected(std::move(power.error()));
    auto protection = multiplier("npcLevelProtectionMultiplier");
    if (!protection)
        return std::unexpected(std::move(protection.error()));
    auto health = multiplier("npcLevelHealthMultiplier");
    if (!health)
        return std::unexpected(std::move(health.error()));
    auto energy = multiplier("npcLevelEnergyMultiplier");
    if (!energy)
        return std::unexpected(std::move(energy.error()));
    auto effects = config.get("innateStatusEffects", JsonArray()).and_then([](Json const& effects) {
        return json_to_list<PersistentStatusEffect>(effects, json_to_persistent_status_effect);
    });
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    auto touchDamage = config.get("touchDamage", {});
    if (!touchDamage)
        return std::unexpected(std::move(touchDamage.error()));

    effects->push_back(StatModifier(StatValueModifier{"powerMultiplier", *power}));
    effects->push_back(StatModifier(StatBaseMultiplier{"protection", *protection}));
    effects->push_back(StatModifier(StatBaseMultiplier{"maxHealth", *health}));
    effects->push_back(StatModifier(StatBaseMultiplier{"maxEnergy", *energy}));
    variant.movementParameters = std::move(*movement);
    variant.statusControllerSettings = std::move(*status);
    variant.innateStatusEffects = std::move(*effects);
    variant.touchDamageConfig = std::move(*touchDamage);
    return {};
}

std::expected<void, StarException> read_appearance(NpcVariant& variant, Json const& config) {
    auto disableWornArmor = config.get_bool("disableWornArmor", true);
    if (!disableWornArmor)
        return std::unexpected(std::move(disableWornArmor.error()));
    auto dropPools = config.get("dropPools", JsonArray{}).and_then(json_to_string_list);
    if (!dropPools)
        return std::unexpected(std::move(dropPools.error()));
    variant.disableWornArmor = *disableWornArmor;
    variant.dropPools = std::move(*dropPools);
    return {};
}

std::expected<void, StarException> read_display(Root& root, NpcVariant& variant,
                                                Json const& config) {
    auto color = config.get("nametagColor", JsonArray{255, 255, 255}).and_then(json_to_vec3b);
    if (!color)
        return std::unexpected(std::move(color.error()));
    auto splashConfig = config.get("splashConfig");
    if (!splashConfig)
        return std::unexpected(std::move(splashConfig.error()));
    auto splash = EntitySplashConfig::create(root, std::move(*splashConfig));
    if (!splash)
        return std::unexpected(std::move(splash.error()));
    variant.nametagColor = *color;
    variant.splashConfig = std::move(*splash);
    return {};
}

std::expected<void, StarException> read_humanoid_config(ContentSnapshot const& content,
                                                        Assets const& assets, NpcVariant& variant,
                                                        Json const& config) {
    auto speciesDatabase = content.get<SpeciesDatabase>();
    if (!speciesDatabase)
        return std::unexpected(std::move(speciesDatabase.error()));
    auto species = (*speciesDatabase)->species(variant.species);
    if (!species)
        return std::unexpected(std::move(species.error()));
    auto unique = config.contains("humanoidConfig");
    if (!unique)
        return std::unexpected(std::move(unique.error()));
    auto humanoidConfig = [&]() -> std::expected<Json, StarException> {
        if (!*unique)
            return (*species)->humanoid_config();
        auto path = config.get_string("humanoidConfig");
        if (!path)
            return std::unexpected(std::move(path.error()));
        auto value = assets.json(*path);
        if (!value)
            return std::unexpected(assets.with_asset_context(std::move(value.error()), *path,
                                                             "Loading NPC humanoid configuration"));
        return value;
    }();
    if (!humanoidConfig)
        return std::unexpected(std::move(humanoidConfig.error()));
    variant.uniqueHumanoidConfig = *unique;
    variant.humanoidConfig = std::move(*humanoidConfig);
    return {};
}

}  // namespace

NpcDatabase::NpcDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, Root& root)
    : assets_(std::move(assets)),
      root_(root) {}

std::expected<std::shared_ptr<NpcDatabase>, StarException>
NpcDatabase::create(ResourceInputs<NpcDatabase> const& inputs, Root& root) {
    auto const& assets = inputs.get<Assets>();
    auto database = std::make_shared<NpcDatabase>(ConstructionKey{}, inputs.owner<Assets>(), root);
    auto rebuilder = Rebuilder::create(assets, root, "npc");
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    database->rebuilder_ = std::move(*rebuilder);
    auto initialized = database->initialize_(assets);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return database;
}

std::expected<void, StarException> NpcDatabase::initialize_(Assets const& assets) {
    auto result2 = assets.scan_extension("npctype");
    if (!result2)
        return std::unexpected(std::move(result2.error()));
    auto& files = result2->get();
    auto result3 = assets.queue_jsons(files);
    if (!result3)
        return std::unexpected(std::move(result3.error()));
    for (auto const& assetFile : files) {
        auto const& file = assetFile.string();
        auto loaded = [&, &types = npcTypes_]() -> std::expected<void, StarException> {
            auto result4 = assets.json(file);
            if (!result4)
                return std::unexpected(std::move(result4.error()));
            auto config = std::move(*result4);
            auto result5 = config.get_string("type");
            if (!result5)
                return std::unexpected(std::move(result5.error()));
            String typeName = std::move(*result5);

            if (types.contains(typeName))
                return std::unexpected(
                    NpcException(Star::format("Repeat npc type name '{}'", typeName)));

            auto baseType = config.get_string("baseType", "");
            types.emplace(std::move(typeName), TypeConfig{std::move(config), std::move(baseType)});

            return {};
        }();
        if (!loaded)
            return std::unexpected(
                NpcException(Star::format("Error loading npc type '{}'", file),
                             assets.with_asset_context(std::move(loaded.error()), file,
                                                       "Loading NPC type")));
    }
    return {};
}

std::expected<NpcVariant, StarException> NpcDatabase::generate_npc_variant(
    String const& species, String const& typeName, float level,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    return generate_npc_variant(species, typeName, level, root_.random().next_u64(), {},
                                itemCatalog);
}

std::expected<NpcVariant, StarException> NpcDatabase::generate_npc_variant(
    String const& species, String const& typeName, float level, std::uint64_t seed,
    Json const& overrides,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    NpcVariant variant;
    variant.species = species;
    variant.typeName = typeName;
    variant.seed = seed;
    variant.overrides = overrides;

    RandomSource randSource(seed);

    auto result6 = build_config(typeName, overrides);
    if (!result6)
        return std::unexpected(std::move(result6.error()));
    auto config = std::move(*result6);

    auto result7 = config.opt_string("description");
    if (!result7)
        return std::unexpected(std::move(result7.error()));
    variant.description = std::move(*result7);

    auto result8 = config.get_array("levelVariance", {0, 0});
    if (!result8)
        return std::unexpected(std::move(result8.error()));
    auto result9 = json_to_vec2f(std::move(*result8));
    if (!result9)
        return std::unexpected(std::move(result9.error()));
    auto levelVariance = std::move(*result9);
    auto result10 = randSource.uniform_float(level + levelVariance[0], level + levelVariance[1]);
    if (!result10)
        return std::unexpected(std::move(result10.error()));
    variant.level = std::max(std::move(*result10), 0.0f);

    auto scripts = read_script_config(variant, config, true);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));

    auto binding = root_.content().pin();
    auto const& content = binding.snapshot();
    auto database = content.get<SpeciesDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto const& speciesDatabase = **database;
    auto generated = speciesDatabase.generate_humanoid(species, seed, {}, itemCatalog);
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    auto identity = std::move(generated->identity);

    auto result18 = config.get_object("humanoidParameters", JsonObject());
    if (!result18)
        return std::unexpected(std::move(result18.error()));
    auto result19 = json_merge_object(generated->humanoidParameters, *result18);
    if (!result19)
        return std::unexpected(std::move(result19.error()));
    variant.humanoidParameters = std::move(*result19);

    auto hasExplicitName = config.contains("npcname");
    if (!hasExplicitName)
        return std::unexpected(std::move(hasExplicitName.error()));
    if (*hasExplicitName) {
        auto name = config.get_string("npcname");
        if (!name)
            return std::unexpected(std::move(name.error()));
        identity.name = std::move(*name);
    } else {
        auto hasNameGen = config.contains("nameGen");
        if (!hasNameGen)
            return std::unexpected(std::move(hasNameGen.error()));
        if (*hasNameGen) {
            auto generator = content.get<PatternedNameGenerator>();
            if (!generator)
                return std::unexpected(std::move(generator.error()));
            auto rules = config.get("nameGen");
            if (!rules)
                return std::unexpected(std::move(rules.error()));
            auto rulesByGender = json_to_string_list(*rules);
            if (!rulesByGender)
                return std::unexpected(std::move(rulesByGender.error()));
            auto genderIndex = static_cast<std::size_t>(identity.gender);
            if (genderIndex >= rulesByGender->size())
                return std::unexpected(
                    NpcException::format("NPC type '{}' nameGen has no entry for gender index {}",
                                         typeName, genderIndex));
            auto name = (*generator)->generate_name((*rulesByGender)[genderIndex], randSource);
            if (!name)
                return std::unexpected(std::move(name.error()));
            identity.name = std::move(*name);
        }
    }
    // we're going to kinda end up doing this twice just to make sure it ends up generating with the right personality array
    // its dumb that personality is the only identity value that isn't in the customization screen but comes from the humanoid config
    // therefore we have to do this little dance here for the npcs that get unique humanoid configs, which is silly since if they
    // got a unique humanoid config they probably would have had a predefined personality anyway, but whatever
    {
        auto result27 = config.contains("identity");
        if (!result27)
            return std::unexpected(std::move(result27.error()));
        if (std::move(*result27)) {
            auto result28 = identity.to_json();
            if (!result28)
                return std::unexpected(std::move(result28.error()));
            auto result29 = config.get("identity");
            if (!result29)
                return std::unexpected(std::move(result29.error()));
            auto result30 =
                HumanoidIdentity::create(json_merge(std::move(*result28), std::move(*result29)));
            if (!result30)
                return std::unexpected(std::move(result30.error()));
            identity = std::move(*result30);
        }
    }

    auto result31 = config.contains("humanoidConfig");
    if (!result31)
        return std::unexpected(std::move(result31.error()));
    variant.uniqueHumanoidConfig = std::move(*result31);
    if (variant.uniqueHumanoidConfig) {
        auto result33 = config.get_string("humanoidConfig");
        if (!result33)
            return std::unexpected(std::move(result33.error()));
        auto humanoidLoaded = [&]() -> std::expected<void, StarException> {
            auto result34 = assets_->json(*result33);
            if (!result34)
                return std::unexpected(std::move(result34.error()));
            variant.humanoidConfig = std::move(*result34);
            auto result35 = speciesDatabase.humanoid_config(identity, variant.humanoidParameters,
                                                            variant.humanoidConfig, itemCatalog);
            if (!result35)
                return std::unexpected(std::move(result35.error()));
            auto usedHumanoidConfig = std::move(*result35);
            // this only needs to be done if the npc has a unique humanoid config, otherwise the output from generateHumanoid should be fine
            auto result36 = usedHumanoidConfig.get_array("personalities");
            if (!result36)
                return std::unexpected(std::move(result36.error()));
            auto result37 = randSource.sample_ref(*result36);
            if (!result37)
                return std::unexpected(std::move(result37.error()));
            auto result38 = parse_personality_array(result37->get());
            if (!result38)
                return std::unexpected(std::move(result38.error()));
            identity.personality = std::move(*result38);
            return {};
        }();
        if (!humanoidLoaded)
            return std::unexpected(
                assets_->with_asset_context(std::move(humanoidLoaded.error()), *result33,
                                            "Loading NPC humanoid configuration"));
    } else {
        auto definition = speciesDatabase.species(species);
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        auto humanoidConfig = (*definition)->humanoid_config();
        if (!humanoidConfig)
            return std::unexpected(std::move(humanoidConfig.error()));
        variant.humanoidConfig = std::move(*humanoidConfig);
    }

    // and where it ususally merges the identity
    {
        auto result40 = config.contains("identity");
        if (!result40)
            return std::unexpected(std::move(result40.error()));
        if (std::move(*result40)) {
            auto result41 = identity.to_json();
            if (!result41)
                return std::unexpected(std::move(result41.error()));
            auto result42 = config.get("identity");
            if (!result42)
                return std::unexpected(std::move(result42.error()));
            auto result43 =
                HumanoidIdentity::create(json_merge(std::move(*result41), std::move(*result42)));
            if (!result43)
                return std::unexpected(std::move(result43.error()));
            identity = std::move(*result43);
        }
    }

    variant.humanoidIdentity = std::move(identity);

    auto movementAndStatus = read_movement_and_status(content, variant, config);
    if (!movementAndStatus)
        return std::unexpected(std::move(movementAndStatus.error()));

    auto result58 = config.get("items", {});
    if (!result58)
        return std::unexpected(std::move(result58.error()));
    auto itemsConfig = std::move(*result58);
    if (!itemsConfig.is_null()) {
        auto result59 = itemsConfig.get("override", {});
        if (!result59)
            return std::unexpected(std::move(result59.error()));
        auto speciesItemsConfig = std::move(*result59);
        if (speciesItemsConfig.is_null()) {
            auto result60 = itemsConfig.get(species, {});
            if (!result60)
                return std::unexpected(std::move(result60.error()));
            speciesItemsConfig = std::move(*result60);
        }
        if (speciesItemsConfig.is_null()) {
            auto result61 = itemsConfig.get("default", {});
            if (!result61)
                return std::unexpected(std::move(result61.error()));
            speciesItemsConfig = std::move(*result61);
        }

        if (!speciesItemsConfig.is_null()) {
            Json highestLevelItemsConfig;
            {
                auto result62 = speciesItemsConfig.iterate_array();
                if (!result62)
                    return std::unexpected(std::move(result62.error()));
                for (auto const& levelItemsConfig : *result62) {
                    {
                        auto result63 = levelItemsConfig.get_float(0);
                        if (!result63)
                            return std::unexpected(std::move(result63.error()));
                        if (variant.level >= std::move(*result63)) {
                            auto result64 = levelItemsConfig.get(1);
                            if (!result64)
                                return std::unexpected(std::move(result64.error()));
                            highestLevelItemsConfig = std::move(*result64);
                        }
                    }
                }
            }

            if (!highestLevelItemsConfig.is_null()) {
                int randomColorIndex = -1;
                auto result65 = config.get_bool("matchColorIndices", false);
                if (!result65)
                    return std::unexpected(std::move(result65.error()));
                bool matchColorIndices = std::move(*result65);

                {
                    auto result66 = highestLevelItemsConfig.array_ptr();
                    if (!result66)
                        return std::unexpected(std::move(result66.error()));
                    auto result67 = randSource.sample_ref(**result66);
                    if (!result67)
                        return std::unexpected(std::move(result67.error()));
                    auto result68 = result67->get().iterate_object();
                    if (!result68)
                        return std::unexpected(std::move(result68.error()));
                    for (auto const& itemSlotConfig : *result68) {
                        auto result69 = itemSlotConfig.second.array_ptr();
                        if (!result69)
                            return std::unexpected(std::move(result69.error()));
                        auto result70 = randSource.sample_ref(**result69);
                        if (!result70)
                            return std::unexpected(std::move(result70.error()));
                        auto result71 = ItemDescriptor::create(result70->get());
                        if (!result71)
                            return std::unexpected(std::move(result71.error()));
                        ItemDescriptor item = std::move(*result71);

                        // Randomize color index if colorIndex is an array
                        {
                            auto result72 = item.parameters().contains("colorIndex");
                            if (!result72)
                                return std::unexpected(std::move(result72.error()));
                            if (std::move(*result72)) {
                                auto result73 = item.parameters().get("colorIndex");
                                if (!result73)
                                    return std::unexpected(std::move(result73.error()));
                                auto colorIndex = std::move(*result73);
                                if (colorIndex.is_type(Json::Type::Array)) {
                                    if (!matchColorIndices || randomColorIndex == -1) {
                                        auto result74 = colorIndex.array_ptr();
                                        if (!result74)
                                            return std::unexpected(std::move(result74.error()));
                                        auto result75 = randSource.sample_ref(**result74);
                                        if (!result75)
                                            return std::unexpected(std::move(result75.error()));
                                        auto result76 = result75->get().to_int();
                                        if (!result76)
                                            return std::unexpected(std::move(result76.error()));
                                        randomColorIndex = std::move(*result76);
                                    }

                                    auto result77 =
                                        item.apply_parameters({{"colorIndex", randomColorIndex}});
                                    if (!result77)
                                        return std::unexpected(std::move(result77.error()));
                                    item = std::move(*result77);
                                }
                            }
                        }

                        variant.items[itemSlotConfig.first] = std::move(item);
                    }
                }
            }
        }
    }

    auto appearance = read_appearance(variant, config);
    if (!appearance)
        return std::unexpected(std::move(appearance.error()));

    auto result81 = config.get_bool("persistent", false);
    if (!result81)
        return std::unexpected(std::move(result81.error()));
    variant.persistent = std::move(*result81);
    auto result82 = config.get_bool("keepAlive", false);
    if (!result82)
        return std::unexpected(std::move(result82.error()));
    variant.keepAlive = std::move(*result82);

    auto result83 = config.get_uint("damageTeam", 0);
    if (!result83)
        return std::unexpected(std::move(result83.error()));
    variant.damageTeam = std::move(*result83);
    auto result84 = config.get_string("damageTeamType", "enemy");
    if (!result84)
        return std::unexpected(std::move(result84.error()));
    auto damageTeamType = enum_value<TEAM_TYPE_NAMES>(*result84);
    if (!damageTeamType)
        return std::unexpected(std::move(damageTeamType.error()));
    variant.damageTeamType = *damageTeamType;

    auto display = read_display(root_, variant, config);
    if (!display)
        return std::unexpected(std::move(display.error()));

    return variant;
}

std::expected<ByteArray, StarException>
NpcDatabase::write_npc_variant(NpcVariant const& variant, NetCompatibilityRules rules) const {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);

    auto result90 = ds.write(variant.species);
    if (!result90)
        return std::unexpected(std::move(result90.error()));

    auto result91 = ds.write(variant.typeName);
    if (!result91)
        return std::unexpected(std::move(result91.error()));

    auto result92 = ds.write(variant.level);
    if (!result92)
        return std::unexpected(std::move(result92.error()));

    auto result93 = ds.write(variant.seed);
    if (!result93)
        return std::unexpected(std::move(result93.error()));

    auto result94 = ds.write(variant.overrides);
    if (!result94)
        return std::unexpected(std::move(result94.error()));

    auto result95 = ds.write(variant.initialScriptDelta);
    if (!result95)
        return std::unexpected(std::move(result95.error()));

    auto result96 = ds.write(variant.humanoidIdentity);
    if (!result96)
        return std::unexpected(std::move(result96.error()));

    if (rules.version() >= 11) {
        auto result97 = ds.write(variant.humanoidParameters);
        if (!result97)
            return std::unexpected(std::move(result97.error()));

        auto result98 = ds.write(variant.description);
        if (!result98)
            return std::unexpected(std::move(result98.error()));
    }

    auto result99 = ds.write_map_container(variant.items);
    if (!result99)
        return std::unexpected(std::move(result99.error()));

    auto result100 = ds.write(variant.persistent);
    if (!result100)
        return std::unexpected(std::move(result100.error()));

    auto result101 = ds.write(variant.keepAlive);
    if (!result101)
        return std::unexpected(std::move(result101.error()));

    auto result102 = ds.write(variant.damageTeam);
    if (!result102)
        return std::unexpected(std::move(result102.error()));

    auto result103 = ds.write(variant.damageTeamType);
    if (!result103)
        return std::unexpected(std::move(result103.error()));

    return ds.take_data();
}

std::expected<NpcVariant, StarException>
NpcDatabase::read_npc_variant(ByteArray const& data, NetCompatibilityRules rules) const {
    DataStreamReader ds(data.span());
    ds.set_stream_compatibility_version(rules);

    NpcVariant variant;

    auto result104 = ds.read(variant.species);
    if (!result104)
        return std::unexpected(std::move(result104.error()));

    auto result105 = ds.read(variant.typeName);
    if (!result105)
        return std::unexpected(std::move(result105.error()));

    auto result106 = ds.read(variant.level);
    if (!result106)
        return std::unexpected(std::move(result106.error()));

    auto result107 = ds.read(variant.seed);
    if (!result107)
        return std::unexpected(std::move(result107.error()));

    auto result108 = ds.read(variant.overrides);
    if (!result108)
        return std::unexpected(std::move(result108.error()));

    auto result109 = build_config(variant.typeName, variant.overrides);
    if (!result109)
        return std::unexpected(std::move(result109.error()));
    auto config = std::move(*result109);

    auto scripts = read_script_config(variant, config);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));

    auto result113 = ds.read(variant.initialScriptDelta);
    if (!result113)
        return std::unexpected(std::move(result113.error()));

    auto result114 = ds.read(variant.humanoidIdentity);
    if (!result114)
        return std::unexpected(std::move(result114.error()));

    if (rules.version() >= 11) {
        auto result115 = ds.read(variant.humanoidParameters);
        if (!result115)
            return std::unexpected(std::move(result115.error()));

        auto result116 = ds.read(variant.description);
        if (!result116)
            return std::unexpected(std::move(result116.error()));

    } else {
        auto result117 = config.get_object("humanoidParameters", JsonObject());
        if (!result117)
            return std::unexpected(std::move(result117.error()));
        variant.humanoidParameters = std::move(*result117);
        auto result118 = config.opt_string("description");
        if (!result118)
            return std::unexpected(std::move(result118.error()));
        variant.description = std::move(*result118);
    }

    auto binding = root_.content().pin();
    auto const& content = binding.snapshot();
    auto humanoidConfig = read_humanoid_config(content, *assets_, variant, config);
    if (!humanoidConfig)
        return std::unexpected(std::move(humanoidConfig.error()));

    auto movementAndStatus = read_movement_and_status(content, variant, config);
    if (!movementAndStatus)
        return std::unexpected(std::move(movementAndStatus.error()));

    auto result140 = ds.read_map_container(variant.items);
    if (!result140)
        return std::unexpected(std::move(result140.error()));

    auto appearance = read_appearance(variant, config);
    if (!appearance)
        return std::unexpected(std::move(appearance.error()));

    auto result144 = ds.read(variant.persistent);
    if (!result144)
        return std::unexpected(std::move(result144.error()));

    auto result145 = ds.read(variant.keepAlive);
    if (!result145)
        return std::unexpected(std::move(result145.error()));

    auto result146 = ds.read(variant.damageTeam);
    if (!result146)
        return std::unexpected(std::move(result146.error()));

    auto result147 = ds.read(variant.damageTeamType);
    if (!result147)
        return std::unexpected(std::move(result147.error()));

    auto display = read_display(root_, variant, config);
    if (!display)
        return std::unexpected(std::move(display.error()));

    return variant;
}

std::expected<Json, StarException>
NpcDatabase::write_npc_variant_to_json(NpcVariant const& variant) const {
    auto result152 = root_.content().get<VersioningDatabase>();
    if (!result152)
        return std::unexpected(std::move(result152.error()));
    auto versioningDatabase = std::move(*result152);
    auto result153 = variant.humanoidIdentity.to_json();
    if (!result153)
        return std::unexpected(std::move(result153.error()));
    auto result154 =
        json_from_map_v<StringMap<ItemDescriptor>>(variant.items,
                                                   [&versioningDatabase](
                                                       ItemDescriptor const& descriptor) {
                                                       return descriptor.disk_store(
                                                           *versioningDatabase);
                                                   });
    if (!result154)
        return std::unexpected(std::move(result154.error()));
    auto damageTeamName = enum_name<TEAM_TYPE_NAMES>(variant.damageTeamType);
    if (!damageTeamName)
        return std::unexpected(std::move(damageTeamName.error()));
    JsonObject store{{"species", variant.species},
                     {"typeName", variant.typeName},
                     {"level", variant.level},
                     {"seed", variant.seed},
                     {"overrides", variant.overrides},
                     {"initialScriptDelta", variant.initialScriptDelta},
                     {"humanoidIdentity", std::move(*result153)},
                     {"items", std::move(*result154)},
                     {"persistent", variant.persistent},
                     {"keepAlive", variant.keepAlive},
                     {"damageTeam", variant.damageTeam},
                     {"damageTeamType", String(*damageTeamName)},
                     {"humanoidParameters", variant.humanoidParameters}};
    if (variant.description.has_value())
        store.set("description", variant.description.value_or(String{}));
    return store;
}

std::expected<NpcVariant, StarException>
NpcDatabase::read_npc_variant_from_json(Json const& data) const {
    NpcVariant variant;

    auto result156 = data.get_string("species");
    if (!result156)
        return std::unexpected(std::move(result156.error()));
    variant.species = std::move(*result156);
    auto result157 = data.get_string("typeName");
    if (!result157)
        return std::unexpected(std::move(result157.error()));
    variant.typeName = std::move(*result157);
    auto result158 = data.get_float("level");
    if (!result158)
        return std::unexpected(std::move(result158.error()));
    variant.level = std::move(*result158);
    auto result159 = data.get_uint("seed");
    if (!result159)
        return std::unexpected(std::move(result159.error()));
    variant.seed = std::move(*result159);
    auto result160 = data.get("overrides");
    if (!result160)
        return std::unexpected(std::move(result160.error()));
    variant.overrides = std::move(*result160);

    auto result161 = build_config(variant.typeName, variant.overrides);
    if (!result161)
        return std::unexpected(std::move(result161.error()));
    auto config = std::move(*result161);

    auto result162 = data.opt_string("description");
    if (!result162)
        return std::unexpected(std::move(result162.error()));
    variant.description = std::move(*result162);

    auto scripts = read_script_config(variant, config);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));

    auto result166 = data.get_int("initialScriptDelta");
    if (!result166)
        return std::unexpected(std::move(result166.error()));
    variant.initialScriptDelta = std::move(*result166);
    auto result167 = data.get("humanoidIdentity");
    if (!result167)
        return std::unexpected(std::move(result167.error()));
    auto result168 = HumanoidIdentity::create(std::move(*result167));
    if (!result168)
        return std::unexpected(std::move(result168.error()));
    variant.humanoidIdentity = std::move(*result168);
    auto result169 = data.get_object("humanoidParameters", JsonObject());
    if (!result169)
        return std::unexpected(std::move(result169.error()));
    variant.humanoidParameters = std::move(*result169);

    auto binding = root_.content().pin();
    auto const& content = binding.snapshot();
    auto humanoidConfig = read_humanoid_config(content, *assets_, variant, config);
    if (!humanoidConfig)
        return std::unexpected(std::move(humanoidConfig.error()));

    auto movementAndStatus = read_movement_and_status(content, variant, config, true);
    if (!movementAndStatus)
        return std::unexpected(std::move(movementAndStatus.error()));

    auto result191 = content.get<VersioningDatabase>();
    if (!result191)
        return std::unexpected(std::move(result191.error()));
    auto versioningDatabase = std::move(*result191);
    auto result192 = data.get("items");
    if (!result192)
        return std::unexpected(std::move(result192.error()));
    auto result193 =
        json_to_map_v<StringMap<ItemDescriptor>>(std::move(*result192), [&versioningDatabase](
                                                                            Json const&
                                                                                descriptor) {
            return ItemDescriptor::load_store(*versioningDatabase, descriptor);
        });
    if (!result193)
        return std::unexpected(std::move(result193.error()));
    variant.items = std::move(*result193);

    auto appearance = read_appearance(variant, config);
    if (!appearance)
        return std::unexpected(std::move(appearance.error()));

    auto result197 = data.get_bool("persistent");
    if (!result197)
        return std::unexpected(std::move(result197.error()));
    variant.persistent = std::move(*result197);
    auto result198 = data.get_bool("keepAlive");
    if (!result198)
        return std::unexpected(std::move(result198.error()));
    variant.keepAlive = std::move(*result198);
    auto result199 = data.get_uint("damageTeam");
    if (!result199)
        return std::unexpected(std::move(result199.error()));
    variant.damageTeam = std::move(*result199);
    auto result200 = data.get_string("damageTeamType");
    if (!result200)
        return std::unexpected(std::move(result200.error()));
    auto damageTeamType = enum_value<TEAM_TYPE_NAMES>(*result200);
    if (!damageTeamType)
        return std::unexpected(std::move(damageTeamType.error()));
    variant.damageTeamType = *damageTeamType;

    auto display = read_display(root_, variant, config);
    if (!display)
        return std::unexpected(std::move(display.error()));

    return variant;
}

std::expected<std::shared_ptr<Npc>, StarException>
NpcDatabase::create_npc(NpcVariant variant) const {
    return Npc::create(root_, std::move(variant));
}

std::expected<std::shared_ptr<Npc>, StarException>
NpcDatabase::disk_load_npc(Json const& diskStore) const {
    return rebuilder_->load_with_repair(diskStore,
                                        [&database = *this](Json const& store)
                                            -> std::expected<std::shared_ptr<Npc>, StarException> {
                                            auto encoded = store.get("npcVariant");
                                            if (!encoded)
                                                return std::unexpected(std::move(encoded.error()));
                                            auto variant =
                                                database.read_npc_variant_from_json(*encoded);
                                            if (!variant)
                                                return std::unexpected(std::move(variant.error()));
                                            return Npc::create(database.root_, std::move(*variant),
                                                               store);
                                        });
}

std::expected<std::shared_ptr<Npc>, StarException>
NpcDatabase::net_load_npc(ByteArray const& netStore, NetCompatibilityRules rules) const {
    auto result206 = read_npc_variant(netStore, rules);
    if (!result206)
        return std::unexpected(std::move(result206.error()));
    return Npc::create(root_, std::move(*result206));
}

std::expected<List<Drawable>, StarException> NpcDatabase::npc_portrait(
    NpcVariant const& npcVariant, PortraitMode mode,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto binding = root_.content().pin();
    auto result207 =
        Humanoid::create(root_, npcVariant.humanoidIdentity, npcVariant.humanoidParameters,
                         npcVariant.uniqueHumanoidConfig ? npcVariant.humanoidConfig : Json(),
                         itemCatalog);
    if (!result207)
        return std::unexpected(std::move(result207.error()));
    auto humanoid = std::move(*result207);

    std::shared_ptr<ItemDatabase const> itemDatabase;
    if (!itemCatalog) {
        auto result208 = binding.snapshot().get<ItemDatabase>();
        if (!result208)
            return std::unexpected(std::move(result208.error()));
        itemDatabase = std::move(*result208);
        itemCatalog = std::cref(*itemDatabase);
    }

    auto makeItem =
        [&npcVariant, itemCatalog](
            ItemDescriptor itemDescriptor) -> std::expected<std::shared_ptr<Item>, StarException> {
        return itemCatalog->get().item(std::move(itemDescriptor), npcVariant.level,
                                       npcVariant.seed);
    };

    auto result209 = ArmorWearer::create(root_);
    if (!result209)
        return std::unexpected(std::move(result209.error()));
    auto armor = std::move(*result209);
    for (auto const& item : npcVariant.items) {
        {
            auto result210 = maybe_enum_value<EQUIPMENT_SLOT_NAMES>(item.first);
            if (!result210)
                return std::unexpected(std::move(result210.error()));
            if (auto equipmentSlot = std::move(*result210)) {
                auto result211 = makeItem(item.second);
                if (!result211)
                    return std::unexpected(std::move(result211.error()));
                armor->set_item(static_cast<std::uint8_t>(*equipmentSlot),
                                as<ArmorItem>(std::move(*result211)));
            }
        }
    }

    auto result212 = armor->setup_humanoid(*humanoid, false);
    if (!result212)
        return std::unexpected(std::move(result212.error()));

    return humanoid->render_portrait(mode);
}

std::expected<Json, StarException> NpcDatabase::build_config(String const& typeName,
                                                             Json const& overrides) const {
    // Inheritance is right-associated: each parent receives the already merged
    // child as its override. Flattening first changes object/scalar transitions.
    Json config = overrides;
    auto current = std::cref(typeName);
    auto checkpoint = current;
    std::size_t stride = 1;
    std::size_t distance = 0;
    for (;;) {
        auto type = npcTypes_.get(current.get());
        if (!type)
            return std::unexpected(std::move(type.error()));
        auto const& [base, parent] = type->get();
        config = json_merge(base, config);
        if (!parent)
            return std::unexpected(parent.error());
        if (parent->empty())
            return config;

        // Brent's cycle detection avoids a visited allocation on every lookup.
        current = std::cref(*parent);
        if (current.get() == checkpoint.get())
            return std::unexpected(
                NpcException::format("NPC type '{}' has a baseType inheritance cycle at '{}'",
                                     typeName, current.get()));
        if (++distance == stride) {
            checkpoint = current;
            stride *= 2;
            distance = 0;
        }
    }
}

}  // namespace Star
