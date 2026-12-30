import star.inventory_types;
import star.json_extra;
import star.json;
import star.json_fields;
import star.json_schema;
import star.vector;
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
constexpr auto NPC_DISK_HEADER =
    json_schema(json_fields::required("species", &NpcVariant::species),
                json_fields::required("typeName", &NpcVariant::typeName),
                json_fields::required("level", &NpcVariant::level),
                json_fields::required("seed", &NpcVariant::seed),
                json_fields::required("overrides", &NpcVariant::overrides));

constexpr auto NPC_DISK_FLAGS =
    json_schema(json_fields::required("persistent", &NpcVariant::persistent),
                json_fields::required("keepAlive", &NpcVariant::keepAlive),
                json_fields::required("damageTeam", &NpcVariant::damageTeam,
                                      json_fields::converted(json_decode<std::uint64_t>,
                                                             [](std::uint8_t team) {
                                                                 return Json(team);
                                                             })));

std::expected<void, StarException> read_script_config(NpcVariant& variant, Json const& config,
                                                      bool generating = false) {
    using namespace json_fields;
    constexpr auto SCRIPTS = read_required("scripts", &NpcVariant::scripts);
    constexpr auto SETTINGS = read_required("scriptConfig", &NpcVariant::scriptConfig);
    constexpr auto GENERATION =
        json_read_schema(SCRIPTS,
                         read_defaulted("initialScriptDelta", &NpcVariant::initialScriptDelta, 5u,
                                        json_decode<std::uint64_t>),
                         SETTINGS);
    constexpr auto RESTORED = json_read_schema(SCRIPTS, SETTINGS);
    return generating ? GENERATION.read_into(config, variant) : RESTORED.read_into(config, variant);
}

std::expected<void, StarException> read_movement_and_status(ContentSnapshot const& content,
                                                            NpcVariant& variant, Json const& config,
                                                            bool disk = false) {
    using namespace json_fields;
    struct Settings {
        Json movement;
        Json status;
        List<PersistentStatusEffect> effects;
        Json touchDamage;
    } data;
    constexpr auto MOVEMENT = read_if_present("movementParameters", &Settings::movement);
    constexpr auto RESTORED =
        json_read_schema(MOVEMENT, read_if_present("statusControllerSettings", &Settings::status));
    constexpr auto GENERATION =
        json_read_schema(MOVEMENT, read_required("statusControllerSettings", &Settings::status));
    if (auto settings =
            disk ? RESTORED.read_into(config, data) : GENERATION.read_into(config, data);
        !settings)
        return settings;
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
    constexpr auto COMBAT =
        json_read_schema(read_if_present("innateStatusEffects", &Settings::effects,
                                         [](Json const& value) {
                                             return json_to_list<PersistentStatusEffect>(
                                                 value, json_to_persistent_status_effect);
                                         }),
                         read_if_present("touchDamage", &Settings::touchDamage));
    if (auto fields = COMBAT.read_into(config, data); !fields)
        return fields;

    auto& effects = data.effects;
    effects.reserve(effects.size() + 4);
    effects.push_back(StatModifier(StatValueModifier{"powerMultiplier", *power}));
    effects.push_back(StatModifier(StatBaseMultiplier{"protection", *protection}));
    effects.push_back(StatModifier(StatBaseMultiplier{"maxHealth", *health}));
    effects.push_back(StatModifier(StatBaseMultiplier{"maxEnergy", *energy}));
    variant.movementParameters = std::move(data.movement);
    variant.statusControllerSettings = std::move(data.status);
    variant.innateStatusEffects = std::move(effects);
    variant.touchDamageConfig = std::move(data.touchDamage);
    return {};
}

std::expected<void, StarException> read_appearance(NpcVariant& variant, Json const& config) {
    using namespace json_fields;
    constexpr auto APPEARANCE =
        json_read_schema(read_defaulted("disableWornArmor", &NpcVariant::disableWornArmor, true),
                         read_default_if_missing("dropPools", &NpcVariant::dropPools, {}));
    return APPEARANCE.read_into(config, variant);
}

std::expected<void, StarException> read_display(Root& root, NpcVariant& variant,
                                                Json const& config) {
    using namespace json_fields;
    constexpr auto DISPLAY =
        json_read_schema(read_default_if_missing("nametagColor", &NpcVariant::nametagColor,
                                                 [](NpcVariant const&) {
                                                     return Vec3B{255, 255, 255};
                                                 }),
                         read_required("splashConfig", &NpcVariant::splashConfig,
                                       [](Json const& value, Root& owner) {
                                           return EntitySplashConfig::create(owner, value);
                                       }));
    return DISPLAY.read_into(config, variant, root);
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
    using namespace json_fields;
    std::optional<String> path;
    if (auto field = read_fields(config, if_present("humanoidConfig", path, json_decode<String>));
        !field)
        return field;
    auto humanoidConfig = [&]() -> std::expected<Json, StarException> {
        if (!path)
            return (*species)->humanoid_config();
        auto value = assets.json(*path);
        if (!value)
            return std::unexpected(assets.with_asset_context(std::move(value.error()), *path,
                                                             "Loading NPC humanoid configuration"));
        return value;
    }();
    if (!humanoidConfig)
        return std::unexpected(std::move(humanoidConfig.error()));
    variant.uniqueHumanoidConfig = path.has_value();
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
    if (auto initialized = database->initialize_(assets); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return database;
}

std::expected<void, StarException> NpcDatabase::initialize_(Assets const& assets) {
    auto filesResult = assets.scan_extension("npctype");
    if (!filesResult)
        return std::unexpected(std::move(filesResult.error()));
    auto& files = filesResult->get();
    if (auto queued = assets.queue_jsons(files); !queued)
        return queued;
    for (auto const& assetFile : files) {
        auto const& file = assetFile.string();
        auto loaded = [&, &types = npcTypes_]() -> std::expected<void, StarException> {
            auto document = assets.json(file);
            if (!document)
                return std::unexpected(std::move(document.error()));
            auto config = std::move(*document);
            auto typeNameResult = config.get<String>("type");
            if (!typeNameResult)
                return std::unexpected(std::move(typeNameResult.error()));
            String typeName = std::move(*typeNameResult);

            if (types.contains(typeName))
                return std::unexpected(
                    NpcException(Star::format("Repeat npc type name '{}'", typeName)));

            auto baseType = config.get<String>("baseType", "");
            types.emplace(std::move(typeName),
                          TypeConfig{std::move(config), std::move(baseType), assets.origin(file)});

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

    auto configResult = build_config_(typeName, overrides, variant);
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);

    using namespace json_fields;
    struct Metadata {
        std::optional<String> description;
        Vec2F levelVariance;
    } metadata;
    constexpr auto HEADER =
        json_read_schema(read_optional("description", &Metadata::description),
                         read_defaulted("levelVariance", &Metadata::levelVariance,
                                        [](Metadata const&) { return Vec2F{0, 0}; }));
    if (auto fields = HEADER.read_into(config, metadata); !fields)
        return std::unexpected(std::move(fields.error()));
    variant.description = std::move(metadata.description);
    auto const& levelVariance = metadata.levelVariance;
    auto rolledLevel = randSource.uniform_float(level + levelVariance[0], level + levelVariance[1]);
    if (!rolledLevel)
        return std::unexpected(std::move(rolledLevel.error()));
    variant.level = std::max(*rolledLevel, 0.0f);

    if (auto scripts = read_script_config(variant, config, true); !scripts)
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

    Json parameters;
    auto humanoid =
        read_fields(config, defaulted("humanoidParameters", parameters, JsonObject{},
                                      [](Json const& value) -> std::expected<Json, StarException> {
                                          auto object = value.object_ref();
                                          if (!object)
                                              return std::unexpected(std::move(object.error()));
                                          return value;
                                      }));
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    auto merged = json_merge_object(generated->humanoidParameters, parameters);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    variant.humanoidParameters = std::move(*merged);

    std::optional<String> explicitName;
    if (auto nameField =
            read_fields(config, if_present("npcname", explicitName, json_decode<String>));
        !nameField)
        return std::unexpected(std::move(nameField.error()));
    if (explicitName) {
        identity.name = std::move(*explicitName);
    } else {
        auto rules = config.find("nameGen");
        if (!rules)
            return std::unexpected(std::move(rules.error()));
        if (*rules) {
            auto generator = content.get<PatternedNameGenerator>();
            if (!generator)
                return std::unexpected(std::move(generator.error()));
            auto rulesByGender = (*rules)->get().as<StringList>();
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
    // The overridden identity selects the personality pool. Reapply it after
    // sampling so an explicit personality still wins without skipping the draw.
    auto identityOverride = config.find("identity");
    if (!identityOverride)
        return std::unexpected(std::move(identityOverride.error()));
    auto applyIdentity = [&]() -> std::expected<void, StarException> {
        if (!*identityOverride)
            return {};
        auto encoded = identity.to_json();
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        auto updated = HumanoidIdentity::create(json_merge(*encoded, (*identityOverride)->get()));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        identity = std::move(*updated);
        return {};
    };
    if (auto applied = applyIdentity(); !applied)
        return std::unexpected(std::move(applied.error()));

    std::optional<String> path;
    if (auto pathField =
            read_fields(config, if_present("humanoidConfig", path, json_decode<String>));
        !pathField)
        return std::unexpected(std::move(pathField.error()));
    variant.uniqueHumanoidConfig = path.has_value();
    if (path) {
        auto humanoidLoaded = [&]() -> std::expected<void, StarException> {
            auto humanoidData = assets_->json(*path);
            if (!humanoidData)
                return std::unexpected(std::move(humanoidData.error()));
            variant.humanoidConfig = std::move(*humanoidData);
            auto humanoidConfig =
                speciesDatabase.humanoid_config(identity, variant.humanoidParameters,
                                                variant.humanoidConfig, itemCatalog);
            if (!humanoidConfig)
                return std::unexpected(std::move(humanoidConfig.error()));
            std::shared_ptr<JsonArray const> personalities;
            if (auto fields =
                    read_fields(std::move(*humanoidConfig),
                                required("personalities", personalities, &Json::array_ptr));
                !fields)
                return fields;
            auto selected = randSource.sample_ref(*personalities);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            auto personality = parse_personality_array(selected->get());
            if (!personality)
                return std::unexpected(std::move(personality.error()));
            identity.personality = std::move(*personality);
            return {};
        }();
        if (!humanoidLoaded)
            return std::unexpected(
                assets_->with_asset_context(std::move(humanoidLoaded.error()), *path,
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

    if (auto applied = applyIdentity(); !applied)
        return std::unexpected(std::move(applied.error()));
    variant.humanoidIdentity = std::move(identity);

    if (auto movementAndStatus = read_movement_and_status(content, variant, config);
        !movementAndStatus)
        return std::unexpected(std::move(movementAndStatus.error()));

    auto itemSettings = config.get("items", {});
    if (!itemSettings)
        return std::unexpected(std::move(itemSettings.error()));
    auto itemsConfig = std::move(*itemSettings);
    if (!itemsConfig.is_null()) {
        auto overrides = itemsConfig.get("override", {});
        if (!overrides)
            return std::unexpected(std::move(overrides.error()));
        auto speciesItemsConfig = std::move(*overrides);
        if (speciesItemsConfig.is_null()) {
            auto speciesItems = itemsConfig.get(species, {});
            if (!speciesItems)
                return std::unexpected(std::move(speciesItems.error()));
            speciesItemsConfig = std::move(*speciesItems);
        }
        if (speciesItemsConfig.is_null()) {
            auto defaultItems = itemsConfig.get("default", {});
            if (!defaultItems)
                return std::unexpected(std::move(defaultItems.error()));
            speciesItemsConfig = std::move(*defaultItems);
        }

        if (!speciesItemsConfig.is_null()) {
            Json highestLevelItemsConfig;
            {
                auto levelEntries = speciesItemsConfig.iterate_array();
                if (!levelEntries)
                    return std::unexpected(std::move(levelEntries.error()));
                for (auto const& levelItemsConfig : *levelEntries) {
                    {
                        auto minimumLevel = levelItemsConfig.get<float>(0);
                        if (!minimumLevel)
                            return std::unexpected(std::move(minimumLevel.error()));
                        if (variant.level >= *minimumLevel) {
                            auto levelItems = levelItemsConfig.get(1);
                            if (!levelItems)
                                return std::unexpected(std::move(levelItems.error()));
                            highestLevelItemsConfig = std::move(*levelItems);
                        }
                    }
                }
            }

            if (!highestLevelItemsConfig.is_null()) {
                int randomColorIndex = -1;
                auto matchColors = config.get<bool>("matchColorIndices", false);
                if (!matchColors)
                    return std::unexpected(std::move(matchColors.error()));
                bool matchColorIndices = *matchColors;

                {
                    auto choicesResult = highestLevelItemsConfig.array_ptr();
                    if (!choicesResult)
                        return std::unexpected(std::move(choicesResult.error()));
                    auto chosenSet = randSource.sample_ref(**choicesResult);
                    if (!chosenSet)
                        return std::unexpected(std::move(chosenSet.error()));
                    auto slots = chosenSet->get().iterate_object();
                    if (!slots)
                        return std::unexpected(std::move(slots.error()));
                    for (auto const& itemSlotConfig : *slots) {
                        auto alternatives = itemSlotConfig.second.array_ptr();
                        if (!alternatives)
                            return std::unexpected(std::move(alternatives.error()));
                        auto choice = randSource.sample_ref(**alternatives);
                        if (!choice)
                            return std::unexpected(std::move(choice.error()));
                        auto descriptor = ItemDescriptor::create(choice->get());
                        if (!descriptor)
                            return std::unexpected(std::move(descriptor.error()));
                        ItemDescriptor item = std::move(*descriptor);

                        auto colorIndex = item.parameters().opt("colorIndex");
                        if (!colorIndex)
                            return std::unexpected(std::move(colorIndex.error()));
                        if (*colorIndex && (*colorIndex)->is_type(Json::Type::Array)) {
                            if (!matchColorIndices || randomColorIndex == -1) {
                                auto choices = (*colorIndex)->array_ref();
                                if (!choices)
                                    return std::unexpected(std::move(choices.error()));
                                auto selected = randSource.sample_ref(choices->get());
                                if (!selected)
                                    return std::unexpected(std::move(selected.error()));
                                auto index = selected->get().as<std::int64_t>();
                                if (!index)
                                    return std::unexpected(std::move(index.error()));
                                randomColorIndex = *index;
                            }

                            auto colored =
                                item.apply_parameters({{"colorIndex", randomColorIndex}});
                            if (!colored)
                                return std::unexpected(std::move(colored.error()));
                            item = std::move(*colored);
                        }

                        variant.items[itemSlotConfig.first] = std::move(item);
                    }
                }
            }
        }
    }

    if (auto appearance = read_appearance(variant, config); !appearance)
        return std::unexpected(std::move(appearance.error()));

    constexpr auto TEAM =
        json_read_schema(read_defaulted("persistent", &NpcVariant::persistent, false),
                         read_defaulted("keepAlive", &NpcVariant::keepAlive, false),
                         read_defaulted("damageTeam", &NpcVariant::damageTeam, 0,
                                        json_decode<std::uint64_t>),
                         read_defaulted("damageTeamType", &NpcVariant::damageTeamType,
                                        TeamType::Enemy, [](Json const& value) {
                                            return value.as<String>().and_then(
                                                [](String const& name) {
                                                    return enum_value<TEAM_TYPE_NAMES>(name);
                                                });
                                        }));
    if (auto fields = TEAM.read_into(config, variant); !fields)
        return std::unexpected(std::move(fields.error()));

    if (auto display = read_display(root_, variant, config); !display)
        return std::unexpected(std::move(display.error()));

    return variant;
}

std::expected<ByteArray, StarException>
NpcDatabase::write_npc_variant(NpcVariant const& variant, NetCompatibilityRules rules) const {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);

    if (auto encoded = ds << variant.species << variant.typeName << variant.level << variant.seed
                          << variant.overrides << variant.initialScriptDelta
                          << variant.humanoidIdentity;
        !encoded)
        return std::unexpected(std::move(encoded.error()));

    if (rules.version() >= 11) {
        if (auto encoded = ds << variant.humanoidParameters << variant.description; !encoded)
            return std::unexpected(std::move(encoded.error()));
    }

    if (auto written = ds.write_map_container(variant.items); !written)
        return std::unexpected(std::move(written.error()));

    if (auto encoded = ds << variant.persistent << variant.keepAlive << variant.damageTeam
                          << variant.damageTeamType;
        !encoded)
        return std::unexpected(std::move(encoded.error()));

    return ds.take_data();
}

std::expected<NpcVariant, StarException>
NpcDatabase::read_npc_variant(ByteArray const& data, NetCompatibilityRules rules) const {
    DataStreamReader ds(data.span());
    ds.set_stream_compatibility_version(rules);

    NpcVariant variant;

    if (auto decoded = ds >> variant.species >> variant.typeName >> variant.level >> variant.seed >>
                       variant.overrides;
        !decoded)
        return std::unexpected(std::move(decoded.error()));

    auto configResult = build_config_(variant.typeName, variant.overrides, variant);
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);

    if (auto scripts = read_script_config(variant, config); !scripts)
        return std::unexpected(std::move(scripts.error()));

    if (auto decoded = ds >> variant.initialScriptDelta >> variant.humanoidIdentity; !decoded)
        return std::unexpected(std::move(decoded.error()));

    if (rules.version() >= 11) {
        if (auto decoded = ds >> variant.humanoidParameters >> variant.description; !decoded)
            return std::unexpected(std::move(decoded.error()));

    } else {
        using namespace json_fields;
        constexpr auto LEGACY =
            json_read_schema(read_defaulted("humanoidParameters", &NpcVariant::humanoidParameters,
                                            {}),
                             read_optional("description", &NpcVariant::description));
        if (auto fields = LEGACY.read_into(config, variant); !fields)
            return std::unexpected(std::move(fields.error()));
    }

    auto binding = root_.content().pin();
    auto const& content = binding.snapshot();
    if (auto humanoidConfig = read_humanoid_config(content, *assets_, variant, config);
        !humanoidConfig)
        return std::unexpected(std::move(humanoidConfig.error()));

    if (auto movementAndStatus = read_movement_and_status(content, variant, config);
        !movementAndStatus)
        return std::unexpected(std::move(movementAndStatus.error()));

    if (auto read = ds.read_map_container(variant.items); !read)
        return std::unexpected(std::move(read.error()));

    if (auto appearance = read_appearance(variant, config); !appearance)
        return std::unexpected(std::move(appearance.error()));

    if (auto decoded = ds >> variant.persistent >> variant.keepAlive >> variant.damageTeam >>
                       variant.damageTeamType;
        !decoded)
        return std::unexpected(std::move(decoded.error()));

    if (auto display = read_display(root_, variant, config); !display)
        return std::unexpected(std::move(display.error()));

    return variant;
}

std::expected<Json, StarException>
NpcDatabase::write_npc_variant_to_json(NpcVariant const& variant) const {
    auto versioning = root_.content().get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    auto versioningDatabase = std::move(*versioning);
    auto identityData = variant.humanoidIdentity.to_json();
    if (!identityData)
        return identityData;
    auto itemData =
        json_from_map_v<StringMap<ItemDescriptor>>(variant.items,
                                                   [&versioningDatabase](
                                                       ItemDescriptor const& descriptor) {
                                                       return descriptor.disk_store(
                                                           *versioningDatabase);
                                                   });
    if (!itemData)
        return itemData;
    auto damageTeamName = enum_name<TEAM_TYPE_NAMES>(variant.damageTeamType);
    if (!damageTeamName)
        return std::unexpected(std::move(damageTeamName.error()));
    JsonObject store;
    store.reserve(14);
    if (auto header = NPC_DISK_HEADER.encode_into(store, variant); !header)
        return std::unexpected(std::move(header.error()));
    store.set("initialScriptDelta", variant.initialScriptDelta);
    store.set("humanoidIdentity", std::move(*identityData));
    store.set("items", std::move(*itemData));
    if (auto flags = NPC_DISK_FLAGS.encode_into(store, variant); !flags)
        return std::unexpected(std::move(flags.error()));
    store.set("damageTeamType", String(*damageTeamName));
    store.set("humanoidParameters", variant.humanoidParameters);
    if (variant.description.has_value())
        store.set("description", variant.description.value_or(String{}));
    return store;
}

std::expected<NpcVariant, StarException>
NpcDatabase::read_npc_variant_from_json(Json const& data) const {
    NpcVariant variant;

    using namespace json_fields;
    if (auto header = NPC_DISK_HEADER.read_into(data, variant); !header)
        return std::unexpected(std::move(header.error()));

    auto configResult = build_config_(variant.typeName, variant.overrides, variant);
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);

    auto descriptionResult = data.opt<String>("description");
    if (!descriptionResult)
        return std::unexpected(std::move(descriptionResult.error()));
    variant.description = std::move(*descriptionResult);

    if (auto scripts = read_script_config(variant, config); !scripts)
        return std::unexpected(std::move(scripts.error()));

    constexpr auto IDENTITY_FIELDS =
        json_read_schema(read_required("initialScriptDelta", &NpcVariant::initialScriptDelta,
                                       json_decode<std::int64_t>),
                         read_required("humanoidIdentity", &NpcVariant::humanoidIdentity,
                                       [](Json const& value) {
                                           return HumanoidIdentity::create(value);
                                       }),
                         read_defaulted("humanoidParameters", &NpcVariant::humanoidParameters));
    if (auto identity = IDENTITY_FIELDS.read_into(data, variant); !identity)
        return std::unexpected(std::move(identity.error()));

    auto binding = root_.content().pin();
    auto const& content = binding.snapshot();
    if (auto humanoidConfig = read_humanoid_config(content, *assets_, variant, config);
        !humanoidConfig)
        return std::unexpected(std::move(humanoidConfig.error()));

    if (auto movementAndStatus = read_movement_and_status(content, variant, config, true);
        !movementAndStatus)
        return std::unexpected(std::move(movementAndStatus.error()));

    auto versioning = content.get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    auto versioningDatabase = std::move(*versioning);
    auto itemData = data.get("items");
    if (!itemData)
        return std::unexpected(std::move(itemData.error()));
    auto decodedItems =
        json_to_map_v<StringMap<ItemDescriptor>>(*itemData, [&versioningDatabase](
                                                                Json const& descriptor) {
            return ItemDescriptor::load_store(*versioningDatabase, descriptor);
        });
    if (!decodedItems)
        return std::unexpected(std::move(decodedItems.error()));
    variant.items = std::move(*decodedItems);

    if (auto appearance = read_appearance(variant, config); !appearance)
        return std::unexpected(std::move(appearance.error()));

    if (auto team = NPC_DISK_FLAGS.read_into(data, variant); !team)
        return std::unexpected(std::move(team.error()));
    auto teamName = data.get<String>("damageTeamType");
    if (!teamName)
        return std::unexpected(std::move(teamName.error()));
    auto damageTeamType = enum_value<TEAM_TYPE_NAMES>(*teamName);
    if (!damageTeamType)
        return std::unexpected(std::move(damageTeamType.error()));
    variant.damageTeamType = *damageTeamType;

    if (auto display = read_display(root_, variant, config); !display)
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
    auto variant = read_npc_variant(netStore, rules);
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    return Npc::create(root_, std::move(*variant));
}

std::expected<List<Drawable>, StarException> NpcDatabase::npc_portrait(
    NpcVariant const& npcVariant, PortraitMode mode,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto binding = root_.content().pin();
    auto humanoidResult =
        Humanoid::create(root_, npcVariant.humanoidIdentity, npcVariant.humanoidParameters,
                         npcVariant.uniqueHumanoidConfig ? npcVariant.humanoidConfig : Json(),
                         itemCatalog);
    if (!humanoidResult)
        return std::unexpected(std::move(humanoidResult.error()));
    auto humanoid = std::move(*humanoidResult);

    std::shared_ptr<ItemDatabase const> itemDatabase;
    if (!itemCatalog) {
        auto itemDatabaseResult = binding.snapshot().get<ItemDatabase>();
        if (!itemDatabaseResult)
            return std::unexpected(std::move(itemDatabaseResult.error()));
        itemDatabase = std::move(*itemDatabaseResult);
        itemCatalog = std::cref(*itemDatabase);
    }

    auto makeItem =
        [&npcVariant, itemCatalog](
            ItemDescriptor itemDescriptor) -> std::expected<std::shared_ptr<Item>, StarException> {
        return itemCatalog->get().item(std::move(itemDescriptor), npcVariant.level,
                                       npcVariant.seed);
    };

    auto armorResult = ArmorWearer::create(root_);
    if (!armorResult)
        return std::unexpected(std::move(armorResult.error()));
    auto armor = std::move(*armorResult);
    for (auto const& item : npcVariant.items) {
        {
            auto slot = maybe_enum_value<EQUIPMENT_SLOT_NAMES>(item.first);
            if (!slot)
                return std::unexpected(std::move(slot.error()));
            if (auto equipmentSlot = *slot) {
                auto equipment = makeItem(item.second);
                if (!equipment)
                    return std::unexpected(std::move(equipment.error()));
                armor->set_item(static_cast<std::uint8_t>(*equipmentSlot),
                                as<ArmorItem>(std::move(*equipment)));
            }
        }
    }

    if (auto prepared = armor->setup_humanoid(*humanoid, false); !prepared)
        return std::unexpected(std::move(prepared.error()));

    return humanoid->render_portrait(mode);
}

std::expected<Json, StarException> NpcDatabase::build_config(String const& typeName,
                                                             Json const& overrides) const {
    return build_config_(typeName, overrides, std::nullopt);
}

std::expected<Json, StarException>
NpcDatabase::build_config_(String const& typeName, Json const& overrides,
                           std::optional<std::reference_wrapper<NpcVariant>> variant) const {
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
        auto const& [base, parent, origin] = type->get();
        if (variant) {
            variant->get().origin = origin;
            variant.reset();  // Attribute the concrete type, not an inherited base.
        }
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
