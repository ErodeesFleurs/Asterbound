import star.output_proxy;
import star.json;
import star.json_codec;
import star.xx_hash;
import star.json_extra;
import star.list;
import star.bi_map;
import star.data_stream;
import star.id_map;
import star.math_common;
import star.random;
import star.periodic;
import star.periodic_function;
import star.casting;
import star.strong_typedef;
import star.set;
import star.color;
import star.lua;
import star.vector;
import star.audio;
import star.thread;
import star.map;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ordered_map;
import star.lexical_cast;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.format;
import star.image;
import star.rpc_promise;
import star.worker_pool;

import std;
import star.sector_array_2d;
import star.net_compatibility;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.game_types;
import star.material_types;
import star.weighted_pool;
import star.parametric_function;
import star.logging;

import star.collision_block;
import star.item_descriptor;
import star.lua_components;
import star.lua_animation_component;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.damage_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.object;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.plant;
import star.lua_root;
import star.tile_sector_array;
import star.tile_modification;
import star.force_regions;
import star.world;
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
import star.physics_entity;
import star.movement_controller;
import star.mobile_entity;
import star.game_timers;
import star.item_drop;
import star.treasure;

import star.farmable_object;
import star.plant_database;
import star.object_database;
import star.material_database;

namespace Star {

FarmableObject::FarmableObject(ConstructionKey, Root& root)
    : Entity(root),
      Object(root),
      stage_(0),
      stageAlt_(-1),
      stageEnterTime_(0),
      nextStageTime_(0),
      minImmersion_(0),
      maxImmersion_(2),
      consumeSoilMoisture_(true),
      finalStage_(false) {}

std::expected<std::shared_ptr<FarmableObject>, StarException>
FarmableObject::create(Root& rootContext, std::shared_ptr<ObjectConfig const> config,
                       Json const& parameters) {
    auto object = std::make_shared<FarmableObject>(ConstructionKey{}, rootContext);
    auto operation1 = object->initialize(std::move(config), parameters);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    auto stagesConfigResult = object->config_value("stages", JsonArray{JsonObject()});
    if (!stagesConfigResult)
        return std::unexpected(std::move(stagesConfigResult.error()));
    auto stagesConfig = std::move(*stagesConfigResult);
    auto stagesResult = stagesConfig.as<JsonArray>();
    if (!stagesResult)
        return std::unexpected(std::move(stagesResult.error()));
    auto stages = std::move(*stagesResult);
    object->stages_ = std::move(stages);
    auto startingStageConfigResult = object->config_value("startingStage", 0);
    if (!startingStageConfigResult)
        return std::unexpected(std::move(startingStageConfigResult.error()));
    auto startingStageConfig = std::move(*startingStageConfigResult);
    auto startingStageResult = startingStageConfig.as<std::int64_t>();
    if (!startingStageResult)
        return std::unexpected(std::move(startingStageResult.error()));
    auto startingStage = std::move(*startingStageResult);
    object->stage_ = std::move(startingStage);
    auto minImmersion = object->config_value("minImmersion", 0).and_then(&Json::as<float>);
    if (!minImmersion)
        return std::unexpected(std::move(minImmersion.error()));
    auto maxImmersion = object->config_value("maxImmersion", 2).and_then(&Json::as<float>);
    if (!maxImmersion)
        return std::unexpected(std::move(maxImmersion.error()));
    if (!is_finite(*minImmersion) || !is_finite(*maxImmersion) || *minImmersion > *maxImmersion)
        return std::unexpected(ObjectException("Expected finite minImmersion <= maxImmersion"));
    object->minImmersion_ = *minImmersion;
    object->maxImmersion_ = *maxImmersion;
    auto consumeSoilMoistureConfigResult = object->config_value("consumeSoilMoisture", true);
    if (!consumeSoilMoistureConfigResult)
        return std::unexpected(std::move(consumeSoilMoistureConfigResult.error()));
    auto consumeSoilMoistureConfig = std::move(*consumeSoilMoistureConfigResult);
    auto consumeSoilMoistureResult = consumeSoilMoistureConfig.as<bool>();
    if (!consumeSoilMoistureResult)
        return std::unexpected(std::move(consumeSoilMoistureResult.error()));
    auto consumeSoilMoisture = std::move(*consumeSoilMoistureResult);
    object->consumeSoilMoisture_ = std::move(consumeSoilMoisture);
    auto assets = rootContext.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto farming = (*assets)->json("/farming.config");
    if (!farming)
        return std::unexpected(std::move(farming.error()));
    auto windowSize = farming->get<float>("immersionWindow");
    if (!windowSize)
        return std::unexpected(std::move(windowSize.error()));
    auto count = farming->get<double>("immersionResolution");
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!is_finite(*count) || *count < 1 ||
        *count >= std::ldexp(1.0, std::numeric_limits<std::size_t>::digits) ||
        *count != std::trunc(*count))
        return std::unexpected(ObjectException(
            "Invalid immersionResolution: expected a positive integer sample count"));
    auto immersion = SlidingWindow::create(*windowSize, static_cast<std::size_t>(*count),
                                           std::midpoint(*minImmersion, *maxImmersion));
    if (!immersion)
        return std::unexpected(std::move(immersion.error()));
    object->immersion_.emplace(std::move(*immersion));
    return object;
}

std::expected<void, StarException> FarmableObject::update(float dt, std::uint64_t currentStep) {
    auto operation2 = Object::update(dt, currentStep);
    if (!operation2)
        return std::unexpected(std::move(operation2.error()));
    if (is_master()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        if (nextStageTime_ == 0) {
            nextStageTime_ = currentWorld.get().epoch_time();
            auto operation3 = enter_stage_(stage_);
            if (!operation3)
                return std::unexpected(std::move(operation3.error()));
        }
        while (!finalStage_ && currentWorld.get().epoch_time() >= nextStageTime_) {
            int lastStage = stage_;
            auto operation4 = enter_stage_(stage_ + 1);
            if (!operation4)
                return std::unexpected(std::move(operation4.error()));
            if (stage_ == lastStage)
                break;
        }
        auto sampled = immersion_->update(dt, [this] { return liquid_fill_level(); });
        if (!sampled)
            return std::unexpected(std::move(sampled.error()));
        auto average = immersion_->average();
        if (average > maxImmersion_ || average < minImmersion_) {
            auto operation6 = break_object(false);
            if (!operation6)
                return std::unexpected(std::move(operation6.error()));
        }
    }
    return {};
}

std::expected<bool, StarException> FarmableObject::damage_tiles(List<Vec2I> const& position,
                                                                Vec2F const& sourcePosition,
                                                                TileDamage const& tileDamage) {
    if (tileDamage.type != TileDamageType::Beamish && tileDamage.type != TileDamageType::Blockish &&
        tileDamage.type != TileDamageType::Plantish)
        return Object::damage_tiles(position, sourcePosition, tileDamage);
    auto harvestedResult = harvest();
    if (!harvestedResult)
        return std::unexpected(std::move(harvestedResult.error()));
    auto harvested = std::move(*harvestedResult);
    if (!harvested)
        return Object::damage_tiles(position, sourcePosition, tileDamage);
    return false;
}

std::expected<InteractAction, StarException> FarmableObject::interact(InteractRequest const&) {
    auto operation7 = harvest();
    if (!operation7)
        return std::unexpected(std::move(operation7.error()));
    return InteractAction();
}

std::expected<bool, StarException> FarmableObject::harvest() {
    if (!is_master())
        return false;
    auto stage = stages_.get(stage_);
    auto harvestableResult = stage.contains("harvestPool");
    if (!harvestableResult)
        return std::unexpected(std::move(harvestableResult.error()));
    auto harvestable = std::move(*harvestableResult);
    if (!harvestable)
        return false;
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto currentWorld = std::move(*currentWorldResult);
    // Interaction can harvest without a tile damage request. Check before
    // granting any loot, consuming the crop or resetting its growth stage.
    if (!currentWorld.get().has_world_permission(WorldPermissionType::Build))
        return false;
    auto dropped = [&]() -> std::expected<void, StarException> {
        auto treasureResult = root().content().get<TreasureDatabase>();
        if (!treasureResult)
            return std::unexpected(std::move(treasureResult.error()));
        auto treasure = std::move(*treasureResult);
        auto poolResult = stage.get<String>("harvestPool");
        if (!poolResult)
            return std::unexpected(std::move(poolResult.error()));
        auto pool = std::move(*poolResult);
        auto levelResult = currentWorld.get().threat_level();
        if (!levelResult)
            return std::unexpected(std::move(levelResult.error()));
        auto level = std::move(*levelResult);
        auto itemsResult = treasure->create_treasure(pool, level);
        if (!itemsResult)
            return std::unexpected(std::move(itemsResult.error()));
        auto items = std::move(*itemsResult);
        for (auto const& item : items) {
            auto dropResult = ItemDrop::create_randomized_drop(root(), item, position());
            if (!dropResult)
                return std::unexpected(std::move(dropResult.error()));
            auto drop = std::move(*dropResult);
            auto operation8 = currentWorld.get().add_entity(drop);
            if (!operation8)
                return std::unexpected(std::move(operation8.error()));
        }
        return {};
    }();
    if (!dropped) {
        auto objectNameResult = name();
        if (!objectNameResult)
            return std::unexpected(std::move(objectNameResult.error()));
        auto objectName = std::move(*objectNameResult);
        auto operation9 =
            root()
                .logger()
                .warn_exception(Star::format("Failed to create treasure for farmable object '{}'",
                                             objectName),
                                ExceptionDiagnostic(dropped.error()));
        if (!operation9)
            return std::unexpected(std::move(operation9.error()));
    }
    auto resetResult = stage.contains("resetToStage");
    if (!resetResult)
        return std::unexpected(std::move(resetResult.error()));
    auto reset = std::move(*resetResult);
    if (reset) {
        nextStageTime_ = currentWorld.get().epoch_time();
        auto resetStageResult = stage.get<std::int64_t>("resetToStage");
        if (!resetStageResult)
            return std::unexpected(std::move(resetStageResult.error()));
        auto resetStage = std::move(*resetStageResult);
        auto operation10 = enter_stage_(resetStage);
        if (!operation10)
            return std::unexpected(std::move(operation10.error()));
    } else {
        auto operation11 = break_object(true);
        if (!operation11)
            return std::unexpected(std::move(operation11.error()));
    }
    return true;
}

int FarmableObject::stage() const {
    return stage_;
}

std::expected<void, StarException> FarmableObject::enter_stage_(int newStage) {
    if (stages_.empty())
        return std::unexpected(ObjectException("Farmable object has no stages"));
    newStage = clamp<int>(newStage, 0, stages_.size() - 1);
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto currentWorld = std::move(*currentWorldResult);
    if (consumeSoilMoisture_ && newStage > stage_) {
        if (auto orientation = current_orientation()) {
            auto assetsResult = root().assets();
            if (!assetsResult)
                return std::unexpected(std::move(assetsResult.error()));
            auto assets = std::move(*assetsResult);
            auto materialsResult = root().content().get<MaterialDatabase>();
            if (!materialsResult)
                return std::unexpected(std::move(materialsResult.error()));
            auto const& materials = **materialsResult;
            auto wetToDryModsResult = assets->json("/farming.config:wetToDryMods");
            if (!wetToDryModsResult)
                return std::unexpected(std::move(wetToDryModsResult.error()));
            auto wetToDryMods = std::move(*wetToDryModsResult);
            for (auto const& anchor : orientation->anchors) {
                auto pos = tile_position() + anchor.position;
                auto modName = materials.mod_name(currentWorld.get().mod(pos, anchor.layer));
                if (!modName)
                    return std::unexpected(std::move(modName.error()));
                auto newMod = wetToDryMods.opt<String>(modName->get());
                if (!newMod)
                    return std::unexpected(std::move(newMod.error()));
                if (*newMod) {
                    auto mod = materials.mod_id(**newMod);
                    if (!mod)
                        return std::unexpected(std::move(mod.error()));
                    auto operation12 =
                        currentWorld.get().modify_tile(pos,
                                                       PlaceMod{.layer = anchor.layer,
                                                                .mod = *mod,
                                                                .modHueShift = MaterialHue()},
                                                       true);
                    if (!operation12)
                        return std::unexpected(std::move(operation12.error()));
                } else {
                    auto stage = stages_.get(stage_);
                    auto durationConfigResult = stage.get("duration", JsonArray{0, 0});
                    if (!durationConfigResult)
                        return std::unexpected(std::move(durationConfigResult.error()));
                    auto durationConfig = std::move(*durationConfigResult);
                    auto durationResult = durationConfig.as<Vec2F>();
                    if (!durationResult)
                        return std::unexpected(std::move(durationResult.error()));
                    auto duration = std::move(*durationResult);
                    auto intervalResult = root().random().uniform_float(duration[0], duration[1]);
                    if (!intervalResult)
                        return std::unexpected(std::move(intervalResult.error()));
                    auto interval = std::move(*intervalResult);
                    nextStageTime_ = currentWorld.get().epoch_time() + interval;
                    return {};
                }
            }
        }
    }
    auto nextStage = stages_.get(newStage);
    auto treeResult = nextStage.get<bool>("tree", false);
    if (!treeResult)
        return std::unexpected(std::move(treeResult.error()));
    auto tree = std::move(*treeResult);
    if (tree) {
        auto stemName = config_value("stemName").and_then(&Json::as<String>);
        if (!stemName)
            return std::unexpected(std::move(stemName.error()));
        auto stemHueShift = config_value("stemHueShift", 0).and_then(&Json::as<float>);
        if (!stemHueShift)
            return std::unexpected(std::move(stemHueShift.error()));
        auto foliageName = config_value("foliageName", "").and_then(&Json::as<String>);
        if (!foliageName)
            return std::unexpected(std::move(foliageName.error()));
        auto foliageHueShift = config_value("foliageHueShift", 0).and_then(&Json::as<float>);
        if (!foliageHueShift)
            return std::unexpected(std::move(foliageHueShift.error()));
        auto plantPosition = tile_position();
        auto plants = root().content().get<PlantDatabase>();
        if (!plants)
            return std::unexpected(std::move(plants.error()));
        auto variant = foliageName->empty()
                           ? (*plants)->build_tree_variant(*stemName, *stemHueShift)
                           : (*plants)->build_tree_variant(*stemName, *stemHueShift, *foliageName,
                                                           *foliageHueShift);
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        auto created = (*plants)->create_plant(*variant, root().random().next_i64());
        if (!created)
            return std::unexpected(std::move(created.error()));
        auto plant = std::move(*created);
        if (auto positioned = plant->set_tile_position(plantPosition); !positioned)
            return std::unexpected(std::move(positioned.error()));
        auto occupiedResult = any_spaces_occupied(plant->spaces());
        if (!occupiedResult)
            return std::unexpected(std::move(occupiedResult.error()));
        auto occupied = std::move(*occupiedResult);
        bool rooted = false;
        if (!occupied) {
            auto rootsOccupiedResult = all_spaces_occupied(plant->roots());
            if (!rootsOccupiedResult)
                return std::unexpected(std::move(rootsOccupiedResult.error()));
            auto rootsOccupied = std::move(*rootsOccupiedResult);
            rooted = rootsOccupied;
        }
        if (occupied || !rooted) {
            newStage = 0;
        } else {
            currentWorld.get().timer(2.f / 60.f,
                                     [plant](World& world) -> std::expected<void, StarException> {
                                         return world.add_entity(plant);
                                     });
            finalStage_ = true;
            return break_object(true);
        }
    }
    auto stage = stages_.get(newStage);
    if (newStage == static_cast<int>(stages_.size()) - 1) {
        finalStage_ = true;
    } else {
        finalStage_ = false;
        stageEnterTime_ = nextStageTime_;
        auto durationConfigResult = stage.get("duration", JsonArray{0, 0});
        if (!durationConfigResult)
            return std::unexpected(std::move(durationConfigResult.error()));
        auto durationConfig = std::move(*durationConfigResult);
        auto durationResult = durationConfig.as<Vec2F>();
        if (!durationResult)
            return std::unexpected(std::move(durationResult.error()));
        auto duration = std::move(*durationResult);
        auto intervalResult = root().random().uniform_float(duration[0], duration[1]);
        if (!intervalResult)
            return std::unexpected(std::move(intervalResult.error()));
        auto interval = std::move(*intervalResult);
        nextStageTime_ += interval;
    }
    auto harvestableResult = stage.contains("harvestPool");
    if (!harvestableResult)
        return std::unexpected(std::move(harvestableResult.error()));
    auto harvestable = std::move(*harvestableResult);
    interactive.set(harvestable);
    // Keep the variant when adjacent stages have equal alternative counts.
    bool chooseAlt = stageAlt_ == -1;
    if (!chooseAlt) {
        auto nextAltsResult = stage.get<std::int64_t>("alts", 1);
        if (!nextAltsResult)
            return std::unexpected(std::move(nextAltsResult.error()));
        auto nextAlts = std::move(*nextAltsResult);
        auto previousStage = stages_.get(stage_);
        auto previousAltsResult = previousStage.get<std::int64_t>("alts", 1);
        if (!previousAltsResult)
            return std::unexpected(std::move(previousAltsResult.error()));
        auto previousAlts = std::move(*previousAltsResult);
        chooseAlt = nextAlts != previousAlts;
    }
    if (chooseAlt) {
        auto altsResult = stage.get<std::int64_t>("alts", 1);
        if (!altsResult)
            return std::unexpected(std::move(altsResult.error()));
        auto alts = std::move(*altsResult);
        auto alt = root().random().uniform_int(alts - 1);
        if (!alt)
            return std::unexpected(std::move(alt.error()));
        stageAlt_ = *alt;
    }
    stage_ = newStage;
    set_image_key("stage", Star::to_string(stage_));
    set_image_key("alt", Star::to_string(stageAlt_));
    return {};
}

std::expected<void, StarException> FarmableObject::read_stored_data(Json const& diskStore) {
    auto operation14 = Object::read_stored_data(diskStore);
    if (!operation14)
        return std::unexpected(std::move(operation14.error()));
    auto stageResult = diskStore.get<std::int64_t>("stage");
    if (!stageResult)
        return std::unexpected(std::move(stageResult.error()));
    auto stage = std::move(*stageResult);
    stage_ = stage;
    auto stageAltResult = diskStore.get<std::int64_t>("stageAlt");
    if (!stageAltResult)
        return std::unexpected(std::move(stageAltResult.error()));
    auto stageAlt = std::move(*stageAltResult);
    stageAlt_ = stageAlt;
    auto stageEnterTimeResult = diskStore.get<double>("stageEnterTime");
    if (!stageEnterTimeResult)
        return std::unexpected(std::move(stageEnterTimeResult.error()));
    auto stageEnterTime = std::move(*stageEnterTimeResult);
    stageEnterTime_ = stageEnterTime;
    auto nextStageTimeResult = diskStore.get<double>("nextStageTime");
    if (!nextStageTimeResult)
        return std::unexpected(std::move(nextStageTimeResult.error()));
    auto nextStageTime = std::move(*nextStageTimeResult);
    nextStageTime_ = nextStageTime;
    finalStage_ = (stage_ == static_cast<int>(stages_.size()) - 1);
    set_image_key("stage", Star::to_string(stage_));
    set_image_key("alt", Star::to_string(stageAlt_));
    return {};
}

std::expected<Json, StarException> FarmableObject::write_stored_data() const {
    auto storedResult = Object::write_stored_data();
    if (!storedResult)
        return std::unexpected(std::move(storedResult.error()));
    auto stored = std::move(*storedResult);
    return stored.set_all({{"stage", stage_},
                           {"stageAlt", stageAlt_},
                           {"stageEnterTime", stageEnterTime_},
                           {"nextStageTime", nextStageTime_}});
}

}  // namespace Star
