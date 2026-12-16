import star.json;
import star.xx_hash;
import star.json_extra;
import star.id_map;
import star.list;
import star.bi_map;
import star.data_stream;
import star.game_types;
import star.material_types;
import star.casting;
import star.vector;
import star.strong_typedef;
import star.rpc_promise;
import star.spline;
import star.a_star;
import std;
import star.memory;
import star.format;
import star.audio;
import star.thread;
import star.map;
import star.set;
import star.color;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.image;
import star.math_common;
import star.random;
import star.weighted_pool;
import star.net_compatibility;
import std;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.lua_root;
import star.lua_components;

import star.collision_block;
import star.item_descriptor;
import star.drawable;
import star.item;
import star.non_rotated_drawables_item;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.beam_item;
import star.status_effect_item;
import star.fireable_item;
import star.swingable_item;
import star.durability_item;
import star.pointable_item;
import star.mixer;
import star.entity_rendering_types;
import star.animation;
import star.particle;
import star.entity_rendering;
struct PreviewTile;
import star.preview_tile_tool;
import star.tools;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.world_geometry;
import star.wiring;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.liquid_types;
import star.liquids_database;
import star.tile_sector_array;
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
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;

import star.particle_database;
import star.material_database;

namespace Star {

std::expected<std::shared_ptr<MiningTool>, StarException>
MiningTool::create(Root& root, Json const& config, String const& directory,
                   Json const& parameters) {
    auto item = std::shared_ptr<MiningTool>(new MiningTool(root));
    auto initialized = item->initialize(config, directory, parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto swingable = item->initialize_swingable(config);
    if (!swingable)
        return std::unexpected(std::move(swingable.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto image =
        item->instance_value("image").and_then([](Json const& value) { return value.to_string(); });
    if (!image)
        return std::unexpected(std::move(image.error()));
    item->image_ = AssetPath::relative_to(directory, *image);
    auto frames = item->instance_value("frames", 1).and_then([](Json const& value) {
        return value.to_int();
    });
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    item->frames_ = *frames;
    auto cycle = item->instance_value("animationCycle", 1.0f).and_then([](Json const& value) {
        return value.to_float();
    });
    if (!cycle)
        return std::unexpected(std::move(cycle.error()));
    item->frameCycle_ = *cycle;
    item->frameTiming_ = 0;
    for (std::size_t i = 0; i < static_cast<std::size_t>(item->frames_); i++) {
        auto frame = item->image_.replace("{frame}", Star::to_string(i));
        if (!frame)
            return std::unexpected(std::move(frame.error()));
        item->animationFrame_.push_back(std::move(*frame));
    }
    auto idle = item->image_.replace("{frame}", "idle");
    if (!idle)
        return std::unexpected(std::move(idle.error()));
    item->idleFrame_ = std::move(*idle);
    auto position = item->instance_value("handPosition").and_then(json_to_vec2f);
    if (!position)
        return std::unexpected(std::move(position.error()));
    item->handPosition_ = *position;
    for (auto const& [key, target] :
         {std::pair{std::string_view("blockRadius"), std::ref(item->blockRadius_)},
          std::pair{std::string_view("altBlockRadius"), std::ref(item->altBlockRadius_)}}) {
        auto value =
            item->instance_value(key).and_then([](Json const& value) { return value.to_float(); });
        if (!value)
            return std::unexpected(std::move(value.error()));
        target.get() = *value;
    }
    auto sounds = item->instance_value("strikeSounds").and_then(json_to_string_list);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    auto breakSound = item->instance_value("breakSound", "").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!breakSound)
        return std::unexpected(std::move(breakSound.error()));
    item->breakSound_ = std::move(*breakSound);
    auto pointable = item->instance_value("pointable", false).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!pointable)
        return std::unexpected(std::move(pointable.error()));
    item->pointable_ = *pointable;
    for (auto const& [path, target] :
         {std::pair{std::string_view("/sfx.config:miningToolVolume"), std::ref(item->toolVolume_)},
          std::pair{std::string_view("/sfx.config:miningBlockVolume"),
                    std::ref(item->blockVolume_)}}) {
        auto volume =
            (*assets)->json(path).and_then([](Json const& value) { return value.to_float(); });
        if (!volume)
            return std::unexpected(std::move(volume.error()));
        target.get() = *volume;
    }
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> MiningTool::clone() const {
    return std::make_shared<MiningTool>(*this);
}

std::expected<List<Drawable>, StarException> MiningTool::drawables() const {
    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto const& image =
        frameTiming_ == 0
            ? idleFrame_
            : animationFrame_[std::max(0, std::min(frames_ - 1,
                                                   static_cast<int>(std::floor(
                                                       (frameTiming_ / frameCycle_) * frames_))))];
    auto drawable = Drawable::make_image(**metadata, image, 1.0f / TILE_PIXELS, true,
                                         -hand_position() / TILE_PIXELS);
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    return List<Drawable>{std::move(*drawable)};
}

Vec2F MiningTool::hand_position() const {
    return handPosition_;
}

std::expected<void, StarException> MiningTool::fire(FireMode mode, bool shifting,
                                                    bool edgeTriggered) {
    if (!ready())
        return {};

    auto materialDatabase = root().content().get<MaterialDatabase>();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));

    if (initialized()) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        bool used = false;
        int radius = !shifting ? blockRadius_ : altBlockRadius_;
        String blockSound;
        List<Vec2I> brushArea;

        auto layer = (mode == FireMode::Primary ? TileLayer::Foreground : TileLayer::Background);
        bool inRange = itemOwner->get().is_admin();
        if (!inRange) {
            auto range = itemOwner->get().in_tool_range();
            if (!range)
                return std::unexpected(std::move(range.error()));
            inRange = *range;
        }
        if (inRange) {
            auto aimPosition = itemOwner->get().aim_position();
            if (!aimPosition)
                return std::unexpected(std::move(aimPosition.error()));
            brushArea = tile_area_brush(radius, *aimPosition, true);
            for (auto pos : brushArea) {
                auto sound = (*materialDatabase)
                                 ->mining_sound(itemWorld->get().material(pos, layer),
                                                itemWorld->get().mod(pos, layer));
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
                blockSound = std::move(*sound);
                if (!blockSound.empty())
                    break;
            }
            if (blockSound.empty()) {
                for (auto pos : brushArea) {
                    auto sound = (*materialDatabase)
                                     ->footstep_sound(itemWorld->get().material(pos, layer),
                                                      itemWorld->get().mod(pos, layer));
                    if (!sound)
                        return std::unexpected(std::move(sound.error()));
                    blockSound = std::move(*sound);
                    if (!blockSound.empty()) {
                        auto assets = root().assets();
                        if (!assets)
                            return std::unexpected(std::move(assets.error()));
                        auto defaultSound =
                            (*assets)
                                ->json("/client.config:defaultFootstepSound")
                                .and_then([](Json const& value) { return value.to_string(); });
                        if (!defaultSound)
                            return std::unexpected(std::move(defaultSound.error()));
                        if (blockSound != *defaultSound)
                            break;
                    }
                }
            }

            TileDamage damage;
            auto damageTypeName =
                instance_value("tileDamageType", "blockish").and_then([](Json const& value) {
                    return value.to_string();
                });
            if (!damageTypeName)
                return std::unexpected(std::move(damageTypeName.error()));
            if (!TILE_DAMAGE_TYPE_NAMES)
                return std::unexpected(TILE_DAMAGE_TYPE_NAMES.error());
            auto damageType = TILE_DAMAGE_TYPE_NAMES->get_left(*damageTypeName);
            if (!damageType)
                return std::unexpected(std::move(damageType.error()));
            damage.type = damageType->get();
            auto status = durability_status();
            if (!status)
                return std::unexpected(std::move(status.error()));
            auto amount = (*status == 0 ? instance_value("tileDamageBlunted", 0.1f)
                                        : instance_value("tileDamage", 1.0f))
                              .and_then([](Json const& value) { return value.to_float(); });
            if (!amount)
                return std::unexpected(std::move(amount.error()));
            damage.amount = *amount;
            auto harvest = instance_value("harvestLevel", 1).and_then([](Json const& value) {
                return value.to_uint();
            });
            if (!harvest)
                return std::unexpected(std::move(harvest.error()));
            damage.harvestLevel = *harvest;
            auto damageResult =
                itemWorld->get().damage_tiles(brushArea, layer, itemOwner->get().position(), damage,
                                              itemOwner->get().entity_id());
            if (!damageResult)
                return std::unexpected(std::move(damageResult.error()));
            if (*damageResult != TileDamageResult::None) {
                used = true;
                if (!itemOwner->get().is_admin()) {
                    auto perUse =
                        instance_value("durabilityPerUse", 1.0f).and_then([](Json const& value) {
                            return value.to_float();
                        });
                    if (!perUse)
                        return std::unexpected(std::move(perUse.error()));
                    auto changed = change_durability_(*perUse);
                    if (!changed)
                        return std::unexpected(std::move(changed.error()));
                }
            }
            if (*damageResult == TileDamageResult::Protected) {
                auto assets = root().assets();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto ding = (*assets)
                                ->json("/client.config:defaultDingSound")
                                .and_then([](Json const& value) { return value.to_string(); });
                if (!ding)
                    return std::unexpected(std::move(ding.error()));
                blockSound = std::move(*ding);
            }
        }

        if (used) {
            auto selectedSound = root().random().sample_value(strikeSounds_);
            if (!selectedSound)
                return std::unexpected(std::move(selectedSound.error()));
            auto strike = itemOwner->get().add_sound(*selectedSound, toolVolume_);
            if (!strike)
                return std::unexpected(std::move(strike.error()));
            auto sound = itemOwner->get().add_sound(blockSound, blockVolume_);
            if (!sound)
                return std::unexpected(std::move(sound.error()));
            List<Particle> miningParticles;
            for (auto pos : brushArea) {
                auto miningParticleConfig =
                    (*materialDatabase)
                        ->mining_particle(itemWorld->get().material(pos, layer),
                                          itemWorld->get().mod(pos, layer));
                if (!miningParticleConfig)
                    return std::unexpected(std::move(miningParticleConfig.error()));
                if (*miningParticleConfig) {
                    auto miningParticle = (*miningParticleConfig)->instance();
                    miningParticle.position += Vec2F(pos);
                    miningParticles.push_back(std::move(miningParticle));
                }
            }
            auto particles = itemOwner->get().add_particles(miningParticles);
            if (!particles)
                return std::unexpected(std::move(particles.error()));
            return SwingableItem::fire(mode, shifting, edgeTriggered);
        }
    }
    return {};
}

std::expected<void, StarException> MiningTool::update(float dt, FireMode mode, bool shifting,
                                                      HashSet<MoveControlType> const& moves) {
    auto updated = SwingableItem::update(dt, mode, shifting, moves);
    if (!updated)
        return std::unexpected(std::move(updated.error()));

    if (!ready() && !cooling_down())
        frameTiming_ = std::fmod((frameTiming_ + dt), frameCycle_);
    else
        frameTiming_ = 0;
    return {};
}

std::expected<float, StarException> MiningTool::durability_status() {
    auto hit = instance_value("durabilityHit", 0.0f).and_then([](Json const& value) {
        return value.to_float();
    });
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    auto durability =
        instance_value("durability").and_then([](Json const& value) { return value.to_float(); });
    if (!durability)
        return std::unexpected(std::move(durability.error()));
    return std::clamp(1.0f - *hit / *durability, 0.0f, 1.0f);
}

std::expected<float, StarException> MiningTool::get_angle(float aimAngle) {
    if ((!ready() && !cooling_down()) || !pointable_)
        return SwingableItem::get_angle(aimAngle);
    return aimAngle;
}

std::expected<void, StarException> MiningTool::change_durability_(float amount) {
    auto hit = instance_value("durabilityHit", 0.0f).and_then([](Json const& value) {
        return value.to_float();
    });
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    auto durability =
        instance_value("durability").and_then([](Json const& value) { return value.to_float(); });
    if (!durability)
        return std::unexpected(std::move(durability.error()));
    auto stored = set_instance_value("durabilityHit", clamp(*hit + amount, 0.0f, *durability));
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    auto status = durability_status();
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (*status == 0.0f) {
        auto repairable = instance_value("canBeRepaired", false).and_then([](Json const& value) {
            return value.to_bool();
        });
        if (!repairable)
            return std::unexpected(std::move(repairable.error()));
        if (!*repairable) {
            auto itemOwner = owner();
            if (!itemOwner)
                return std::unexpected(std::move(itemOwner.error()));
            auto sound = itemOwner->get().add_sound(breakSound_);
            if (!sound)
                return std::unexpected(std::move(sound.error()));
            consume(1);
        }
    }
    return {};
}

std::expected<std::shared_ptr<HarvestingTool>, StarException>
HarvestingTool::create(Root& root, Json const& config, String const& directory,
                       Json const& parameters) {
    auto item = std::shared_ptr<HarvestingTool>(new HarvestingTool(root));
    auto initialized = item->initialize(config, directory, parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto swingable = item->initialize_swingable(config);
    if (!swingable)
        return std::unexpected(std::move(swingable.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto image =
        item->instance_value("image").and_then([](Json const& value) { return value.to_string(); });
    if (!image)
        return std::unexpected(std::move(image.error()));
    item->image_ = AssetPath::relative_to(directory, *image);
    auto frames = item->instance_value("frames", 1).and_then([](Json const& value) {
        return value.to_int();
    });
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    item->frames_ = *frames;
    auto cycle = item->instance_value("animationCycle", 1.0f).and_then([](Json const& value) {
        return value.to_float();
    });
    if (!cycle)
        return std::unexpected(std::move(cycle.error()));
    item->frameCycle_ = *cycle;
    for (std::size_t i = 0; i < static_cast<std::size_t>(item->frames_); i++) {
        auto frame = item->image_.replace("{frame}", Star::to_string(i));
        if (!frame)
            return std::unexpected(std::move(frame.error()));
        item->animationFrame_.push_back(std::move(*frame));
    }
    auto idle = item->image_.replace("{frame}", "idle");
    if (!idle)
        return std::unexpected(std::move(idle.error()));
    item->idleFrame_ = std::move(*idle);
    auto position = item->instance_value("handPosition").and_then(json_to_vec2f);
    if (!position)
        return std::unexpected(std::move(position.error()));
    item->handPosition_ = *position;
    auto sounds = item->instance_value("strikeSounds").and_then(json_to_string_list);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    auto volume = (*assets)->json("/sfx.config:harvestToolVolume").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!volume)
        return std::unexpected(std::move(volume.error()));
    item->toolVolume_ = *volume;
    auto power = item->instance_value("harvestPower", 1.0f).and_then([](Json const& value) {
        return value.to_float();
    });
    if (!power)
        return std::unexpected(std::move(power.error()));
    item->harvestPower_ = *power;
    item->frameTiming_ = 0;
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> HarvestingTool::clone() const {
    return std::make_shared<HarvestingTool>(*this);
}

std::expected<List<Drawable>, StarException> HarvestingTool::drawables() const {
    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto const& image =
        frameTiming_ == 0
            ? idleFrame_
            : animationFrame_[std::max(0, std::min(frames_ - 1,
                                                   static_cast<int>(std::floor(
                                                       (frameTiming_ / frameCycle_) * frames_))))];
    auto drawable = Drawable::make_image(**metadata, image, 1.0f / TILE_PIXELS, true,
                                         -hand_position() / TILE_PIXELS);
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    return List<Drawable>{std::move(*drawable)};
}

Vec2F HarvestingTool::hand_position() const {
    return handPosition_;
}

std::expected<void, StarException> HarvestingTool::fire(FireMode mode, bool shifting,
                                                        bool edgeTriggered) {
    if (!ready())
        return {};
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    bool inRange = itemOwner->get().is_admin();
    if (!inRange) {
        auto range = itemOwner->get().in_tool_range();
        if (!range)
            return std::unexpected(std::move(range.error()));
        inRange = *range;
    }
    bool used = false;
    if (inRange) {
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        auto layer = mode == FireMode::Primary ? TileLayer::Foreground : TileLayer::Background;
        auto aimPosition = itemOwner->get().aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        auto damaged = itemWorld->get().damage_tile(Vec2I::floor(*aimPosition), layer,
                                                    itemOwner->get().position(),
                                                    {TileDamageType::Plantish, harvestPower_});
        if (!damaged)
            return std::unexpected(std::move(damaged.error()));
        used = *damaged != TileDamageResult::None;
    }
    if (used) {
        auto selectedSound = root().random().sample_value(strikeSounds_);
        if (!selectedSound)
            return std::unexpected(std::move(selectedSound.error()));
        auto sound = itemOwner->get().add_sound(*selectedSound, toolVolume_);
        if (!sound)
            return std::unexpected(std::move(sound.error()));
        return SwingableItem::fire(mode, shifting, edgeTriggered);
    }
    return {};
}

std::expected<void, StarException> HarvestingTool::update(float dt, FireMode fireMode,
                                                          bool shifting,
                                                          HashSet<MoveControlType> const& moves) {
    auto updated = SwingableItem::update(dt, fireMode, shifting, moves);
    if (!updated)
        return std::unexpected(std::move(updated.error()));

    if (!ready() && !cooling_down())
        frameTiming_ = std::fmod((frameTiming_ + dt), frameCycle_);
    else
        frameTiming_ = 0;
    return {};
}

std::expected<float, StarException> HarvestingTool::get_angle(float aimAngle) {
    if (!ready() && !cooling_down())
        return SwingableItem::get_angle(aimAngle);
    return aimAngle;
}

std::expected<std::shared_ptr<WireTool>, StarException>
WireTool::create(Root& root, Json const& config, String const& directory, Json const& parameters) {
    auto item = std::shared_ptr<WireTool>(new WireTool(root));
    auto initialized = item->initialize(config, directory, parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto fireable = item->initialize_fireable(config);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    auto overrides = parameters.to_object();
    if (!overrides)
        return std::unexpected(std::move(overrides.error()));
    auto merged = config.set_all(*overrides);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    auto beam = item->initialize_beam(std::move(*merged));
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto position = item->instance_value("handPosition").and_then(json_to_vec2f);
    if (!position)
        return std::unexpected(std::move(position.error()));
    item->handPosition_ = *position;
    auto sounds = item->instance_value("strikeSounds").and_then(json_to_string_list);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    auto volume = (*assets)->json("/sfx.config:miningToolVolume").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!volume)
        return std::unexpected(std::move(volume.error()));
    item->toolVolume_ = *volume;
    item->wireConnector_ = std::nullopt;
    item->endType = EndType::Wire;
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> WireTool::clone() const {
    return std::make_shared<WireTool>(*this);
}

std::expected<void, StarException> WireTool::init(ToolUserEntity& owner, ToolHand hand) {
    auto fireable = FireableItem::init(owner, hand);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    auto beam = BeamItem::init(owner, hand);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    wireConnector_ = std::nullopt;
    return {};
}

std::expected<void, StarException> WireTool::uninit() {
    wireConnector_.reset();
    return FireableItem::uninit();
}

std::expected<void, StarException> WireTool::update(float dt, FireMode fireMode, bool shifting,
                                                    HashSet<MoveControlType> const& moves) {
    auto fireable = FireableItem::update(dt, fireMode, shifting, moves);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    return BeamItem::update(dt, fireMode, shifting, moves);
}

std::expected<List<Drawable>, StarException> WireTool::drawables() const {
    return BeamItem::drawables();
}

bool WireTool::beam_active() const {
    return wireConnector_ && wireConnector_->get().connecting();
}

void WireTool::set_end(EndType) {
    endType = EndType::Wire;
}

Vec2F WireTool::hand_position() const {
    return handPosition_;
}

std::expected<void, StarException> WireTool::fire(FireMode mode, bool shifting,
                                                  bool edgeTriggered) {
    if (!ready())
        return {};
    auto ownerp = owner();
    if (!ownerp)
        return std::unexpected(std::move(ownerp.error()));
    auto worldp = world();
    if (!worldp)
        return std::unexpected(std::move(worldp.error()));
    if (wireConnector_) {
        auto aimPosition = ownerp->get().aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        Vec2F pos(*aimPosition);
        bool inRange = ownerp->get().is_admin();
        if (!inRange) {
            auto range = ownerp->get().in_tool_range();
            if (!range)
                return std::unexpected(std::move(range.error()));
            inRange = *range;
        }
        if (inRange) {
            auto swingResult = wireConnector_->get().swing(worldp->get().geometry(), pos, mode);
            if (!swingResult)
                return std::unexpected(std::move(swingResult.error()));
            if (*swingResult == WireConnector::Connect) {
                auto selectedSound = root().random().sample_value(strikeSounds_);
                if (!selectedSound)
                    return std::unexpected(std::move(selectedSound.error()));
                auto sound = ownerp->get().add_sound(*selectedSound, toolVolume_);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
                return FireableItem::fire(mode, shifting, edgeTriggered);
            } else if (*swingResult == WireConnector::Mismatch ||
                       *swingResult == WireConnector::Protected) {
                auto assets = root().assets();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto wireErrorSound =
                    (*assets)->json("/client.config:wireFailSound").and_then([](Json const& value) {
                        return value.to_string();
                    });
                if (!wireErrorSound)
                    return std::unexpected(std::move(wireErrorSound.error()));
                auto sound = ownerp->get().add_sound(*wireErrorSound, toolVolume_);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
                return FireableItem::fire(mode, shifting, edgeTriggered);
            }
        }
    }
    return {};
}

std::expected<float, StarException> WireTool::get_angle(float aimAngle) {
    return BeamItem::get_angle(aimAngle);
}

void WireTool::set_connector(std::optional<std::reference_wrapper<WireConnector>> connector) {
    wireConnector_ = connector;
}

std::expected<std::shared_ptr<BeamMiningTool>, StarException>
BeamMiningTool::create(Root& root, Json const& config, String const& directory,
                       Json const& directoryParameters) {
    auto item = std::shared_ptr<BeamMiningTool>(new BeamMiningTool(root));
    auto initialized = item->initialize(config, directory, directoryParameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto fireable = item->initialize_fireable(config);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    auto overrides = directoryParameters.to_object();
    if (!overrides)
        return std::unexpected(std::move(overrides.error()));
    auto merged = config.set_all(*overrides);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    auto beam = item->initialize_beam(std::move(*merged));
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    for (auto const& [key, target] :
         {std::pair{std::string_view("blockRadius"), std::ref(item->blockRadius_)},
          std::pair{std::string_view("altBlockRadius"), std::ref(item->altBlockRadius_)}}) {
        auto value =
            item->instance_value(key).and_then([](Json const& value) { return value.to_float(); });
        if (!value)
            return std::unexpected(std::move(value.error()));
        target.get() = *value;
    }
    auto damage = item->instance_value("tileDamage", 1.0f).and_then([](Json const& value) {
        return value.to_float();
    });
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    item->tileDamage_ = *damage;
    auto harvest = item->instance_value("harvestLevel", 1).and_then([](Json const& value) {
        return value.to_uint();
    });
    if (!harvest)
        return std::unexpected(std::move(harvest.error()));
    item->harvestLevel_ = *harvest;
    auto collect = item->instance_value("canCollectLiquid", false).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!collect)
        return std::unexpected(std::move(collect.error()));
    item->canCollectLiquid_ = *collect;
    auto sounds = item->instance_value("strikeSounds").and_then(json_to_string_list);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    for (auto const& [path, target] :
         {std::pair{std::string_view("/sfx.config:miningToolVolume"), std::ref(item->toolVolume_)},
          std::pair{std::string_view("/sfx.config:miningBlockVolume"),
                    std::ref(item->blockVolume_)}}) {
        auto volume =
            (*assets)->json(path).and_then([](Json const& value) { return value.to_float(); });
        if (!volume)
            return std::unexpected(std::move(volume.error()));
        target.get() = *volume;
    }
    item->endType = EndType::Object;
    auto rateValue = item->instance_value("scaleRate");
    if (!rateValue)
        return std::unexpected(std::move(rateValue.error()));
    if (*rateValue && rateValue->can_convert(Json::Type::Float)) {
        auto rate = rateValue->to_float();
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        item->tileDamage_ /= *rate;
        item->cooldownTime /= *rate;
    }
    auto effects =
        item->instance_value("inhandStatusEffects", JsonArray()).and_then([](Json const& value) {
            return value.to_array();
        });
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    for (auto const& value : *effects) {
        auto effect = json_to_persistent_status_effect(value);
        if (!effect)
            return std::unexpected(std::move(effect.error()));
        item->inhandStatusEffects_.push_back(std::move(*effect));
    }
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> BeamMiningTool::clone() const {
    return std::make_shared<BeamMiningTool>(*this);
}

std::expected<List<Drawable>, StarException> BeamMiningTool::drawables() const {
    return BeamItem::drawables();
}

void BeamMiningTool::set_end(EndType) {
    endType = EndType::Object;
}

std::expected<List<PreviewTile>, StarException> BeamMiningTool::preview_tiles(bool shifting) const {
    List<PreviewTile> result;
    auto ownerp = owner();
    if (!ownerp)
        return std::unexpected(std::move(ownerp.error()));
    auto worldp = world();
    if (!worldp)
        return std::unexpected(std::move(worldp.error()));
    bool inRange = ownerp->get().is_admin();
    if (!inRange) {
        auto range = ownerp->get().in_tool_range();
        if (!range)
            return std::unexpected(std::move(range.error()));
        inRange = *range;
    }
    if (inRange) {
        Color lightColor = ownerp->get().favorite_color();
        if (!ready())
            lightColor *= Color::rgba_f(0.75f, 0.75f, 0.75f, 1.0f);
        Vec3B light = lightColor.to_rgb();
        int radius = !shifting ? blockRadius_ : altBlockRadius_;
        auto aimPosition = ownerp->get().aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        for (auto pos : tile_area_brush(radius, *aimPosition, true)) {
            auto foreground = worldp->get().tile_is_occupied(pos, TileLayer::Foreground, true);
            if (!foreground)
                return std::unexpected(std::move(foreground.error()));
            if (*foreground) {
                result.push_back({pos, true, light, true});
            } else {
                auto background = worldp->get().tile_is_occupied(pos, TileLayer::Background, true);
                if (!background)
                    return std::unexpected(std::move(background.error()));
                if (*background)
                    result.push_back({pos, false, light, true});
            }
        }
    }
    return result;
}

std::expected<void, StarException> BeamMiningTool::init(ToolUserEntity& owner, ToolHand hand) {
    auto fireable = FireableItem::init(owner, hand);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    return BeamItem::init(owner, hand);
}

std::expected<void, StarException> BeamMiningTool::update(float dt, FireMode fireMode,
                                                          bool shifting,
                                                          HashSet<MoveControlType> const& moves) {
    auto fireable = FireableItem::update(dt, fireMode, shifting, moves);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    return BeamItem::update(dt, fireMode, shifting, moves);
}

std::expected<List<PersistentStatusEffect>, StarException> BeamMiningTool::status_effects() const {
    return inhandStatusEffects_;
}

bool BeamMiningTool::beam_active() const {
    return !ready() && !cooling_down();
}

std::expected<void, StarException> BeamMiningTool::fire(FireMode mode, bool shifting,
                                                        bool edgeTriggered) {
    if (!ready())
        return {};

    auto database = root().content().get<MaterialDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto const& materialDatabase = **database;
    auto worldResult = world();
    if (!worldResult)
        return std::unexpected(std::move(worldResult.error()));
    auto& worldp = worldResult->get();
    auto ownerResult = owner();
    if (!ownerResult)
        return std::unexpected(std::move(ownerResult.error()));
    auto& ownerp = ownerResult->get();
    {
        bool used = false;
        int radius = !shifting ? blockRadius_ : altBlockRadius_;
        String blockSound;
        List<Vec2I> brushArea;

        auto layer = (mode == FireMode::Primary ? TileLayer::Foreground : TileLayer::Background);
        bool inRange = ownerp.is_admin();
        if (!inRange) {
            auto range = ownerp.in_tool_range();
            if (!range)
                return std::unexpected(std::move(range.error()));
            inRange = *range;
        }
        if (inRange) {
            auto brushAimPosition = ownerp.aim_position();
            if (!brushAimPosition)
                return std::unexpected(std::move(brushAimPosition.error()));
            brushArea = tile_area_brush(radius, *brushAimPosition, true);
            auto tileAimPosition = ownerp.aim_position();
            if (!tileAimPosition)
                return std::unexpected(std::move(tileAimPosition.error()));
            auto aimPosition = Vec2I(*tileAimPosition);

            for (auto pos : brushArea) {
                auto sound = materialDatabase.mining_sound(worldp.material(pos, layer),
                                                           worldp.mod(pos, layer));
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
                blockSound = std::move(*sound);
                if (!blockSound.empty())
                    break;
            }
            if (blockSound.empty()) {
                for (auto pos : brushArea) {
                    auto sound = materialDatabase.footstep_sound(worldp.material(pos, layer),
                                                                 worldp.mod(pos, layer));
                    if (!sound)
                        return std::unexpected(std::move(sound.error()));
                    blockSound = std::move(*sound);
                    if (!blockSound.empty()) {
                        auto assets = root().assets();
                        if (!assets)
                            return std::unexpected(std::move(assets.error()));
                        auto defaultSound =
                            (*assets)
                                ->json("/client.config:defaultFootstepSound")
                                .and_then([](Json const& value) { return value.to_string(); });
                        if (!defaultSound)
                            return std::unexpected(std::move(defaultSound.error()));
                        if (blockSound != *defaultSound)
                            break;
                    }
                }
            }

            auto damageResult =
                worldp.damage_tiles(List<Vec2I>{brushArea}, layer, ownerp.position(),
                                    {TileDamageType::Beamish, tileDamage_, harvestLevel_},
                                    ownerp.entity_id());
            if (!damageResult)
                return std::unexpected(std::move(damageResult.error()));
            used = *damageResult != TileDamageResult::None;

            if (*damageResult == TileDamageResult::Protected) {
                auto assets = root().assets();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto ding = (*assets)
                                ->json("/client.config:defaultDingSound")
                                .and_then([](Json const& value) { return value.to_string(); });
                if (!ding)
                    return std::unexpected(std::move(ding.error()));
                blockSound = std::move(*ding);
            }

            if (!used && canCollectLiquid_ && layer == TileLayer::Foreground &&
                worldp.material(aimPosition, TileLayer::Foreground) == EMPTY_MATERIAL_ID) {
                auto targetLiquid = worldp.liquid_level(aimPosition).liquid;
                List<Vec2I> drainTiles;
                float totalLiquid = 0;
                for (auto pos : brushArea) {
                    if (worldp.is_tile_protected(pos))
                        continue;

                    auto liquid = worldp.liquid_level(pos);
                    if (liquid.liquid != EMPTY_LIQUID_ID) {
                        if (targetLiquid == EMPTY_LIQUID_ID)
                            targetLiquid = liquid.liquid;

                        if (liquid.liquid == targetLiquid) {
                            totalLiquid += liquid.level;
                            drainTiles.push_back(pos);
                        }
                    }
                }

                auto assets = root().assets();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto bucketSize = load_liquid_bucket_size(**assets);
                if (!bucketSize)
                    return std::unexpected(std::move(bucketSize.error()));
                if (totalLiquid >= *bucketSize) {
                    auto clientWorld = as_ref<WorldClient>(worldp);
                    if (clientWorld) {
                        auto collected = clientWorld->get().collect_liquid(drainTiles, targetLiquid,
                                                                           ownerp.entity_id());
                        if (!collected)
                            return std::unexpected(std::move(collected.error()));
                        used = *collected;
                    }
                    if (used) {
                        auto sound =
                            (*assets)
                                ->json("/items/defaultParameters.config:liquidBlockSound")
                                .and_then([](Json const& value) { return value.to_string(); });
                        if (!sound)
                            return std::unexpected(std::move(sound.error()));
                        blockSound = std::move(*sound);
                    }
                }
            }
        }

        if (used) {
            auto selectedSound = root().random().sample_value(strikeSounds_);
            if (!selectedSound)
                return std::unexpected(std::move(selectedSound.error()));
            auto strike = ownerp.add_sound(*selectedSound, toolVolume_);
            if (!strike)
                return std::unexpected(std::move(strike.error()));
            auto sound = ownerp.add_sound(blockSound, blockVolume_);
            if (!sound)
                return std::unexpected(std::move(sound.error()));
            List<Particle> miningParticles;
            for (auto pos : brushArea) {
                auto miningParticleConfig =
                    materialDatabase.mining_particle(worldp.material(pos, layer),
                                                     worldp.mod(pos, layer));
                if (!miningParticleConfig)
                    return std::unexpected(std::move(miningParticleConfig.error()));
                if (*miningParticleConfig) {
                    auto miningParticle = (*miningParticleConfig)->instance();
                    miningParticle.position += Vec2F(pos);
                    miningParticles.push_back(std::move(miningParticle));
                }
            }
            auto particles = ownerp.add_particles(miningParticles);
            if (!particles)
                return std::unexpected(std::move(particles.error()));
            return FireableItem::fire(mode, shifting, edgeTriggered);
        }
    }
    return {};
}

std::expected<float, StarException> BeamMiningTool::get_angle(float angle) {
    return BeamItem::get_angle(angle);
}

std::expected<std::shared_ptr<PaintingBeamTool>, StarException>
PaintingBeamTool::create(Root& root, Json const& config, String const& directory,
                         Json const& parameters) {
    auto item = std::shared_ptr<PaintingBeamTool>(new PaintingBeamTool(root));
    auto initialized = item->initialize(config, directory, parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto fireable = item->initialize_fireable(config);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    auto beam = item->initialize_beam(config);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    for (auto const& [key, target] :
         {std::pair{std::string_view("blockRadius"), std::ref(item->blockRadius_)},
          std::pair{std::string_view("altBlockRadius"), std::ref(item->altBlockRadius_)}}) {
        auto value =
            item->instance_value(key).and_then([](Json const& value) { return value.to_float(); });
        if (!value)
            return std::unexpected(std::move(value.error()));
        target.get() = *value;
    }
    auto sounds = item->instance_value("strikeSounds").and_then(json_to_string_list);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    for (auto const& [path, target] :
         {std::pair{std::string_view("/sfx.config:miningToolVolume"), std::ref(item->toolVolume_)},
          std::pair{std::string_view("/sfx.config:miningBlockVolume"),
                    std::ref(item->blockVolume_)}}) {
        auto volume =
            (*assets)->json(path).and_then([](Json const& value) { return value.to_float(); });
        if (!volume)
            return std::unexpected(std::move(volume.error()));
        target.get() = *volume;
    }
    item->endType = EndType::Object;
    auto colors = item->instance_value("colorNumbers").and_then([](Json const& value) {
        return value.to_array();
    });
    if (!colors)
        return std::unexpected(std::move(colors.error()));
    for (auto const& color : *colors) {
        auto value = json_to_color(color);
        if (!value)
            return std::unexpected(std::move(value.error()));
        item->colors_.push_back(*value);
    }
    auto keys = item->instance_value("colorKeys").and_then(json_to_string_list);
    if (!keys)
        return std::unexpected(std::move(keys.error()));
    item->colorKeys_ = std::move(*keys);
    auto index = item->instance_value("colorIndex", 0).and_then([](Json const& value) {
        return value.to_int();
    });
    if (!index)
        return std::unexpected(std::move(index.error()));
    item->colorIndex_ = *index;
    item->color = item->colors_[item->colorIndex_];
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> PaintingBeamTool::clone() const {
    return std::make_shared<PaintingBeamTool>(*this);
}

std::expected<List<Drawable>, StarException> PaintingBeamTool::drawables() const {
    auto result = BeamItem::drawables();
    if (!result)
        return std::unexpected(std::move(result.error()));
    for (auto& entry : *result) {
        if (entry.is_image()) {
            auto& image = entry.image_part().image;
            auto& color = colorKeys_[colorIndex_];
            auto directivesStart = color.find('?');
            if (!directivesStart)
                return std::unexpected(std::move(directivesStart.error()));
            if (*directivesStart != npos) {
                auto index = color.substr(0, *directivesStart);
                if (!index)
                    return std::unexpected(std::move(index.error()));
                auto directives = color.substr(*directivesStart);
                if (!directives)
                    return std::unexpected(std::move(directives.error()));
                image.subPath = image.subPath.value_or("0") + *index;
                image.directives += *directives;
            } else {
                image.subPath = image.subPath.value_or("0") + color;
            }
        }
    }
    return result;
}

void PaintingBeamTool::set_end(EndType type) {
    ((void)(type));
    endType = EndType::Object;
}

std::expected<void, StarException> PaintingBeamTool::update(float dt, FireMode fireMode,
                                                            bool shifting,
                                                            HashSet<MoveControlType> const& moves) {
    auto beam = BeamItem::update(dt, fireMode, shifting, moves);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    return FireableItem::update(dt, fireMode, shifting, moves);
}

std::expected<List<PreviewTile>, StarException>
PaintingBeamTool::preview_tiles(bool shifting) const {
    List<PreviewTile> result;
    auto ownerResult = owner();
    if (!ownerResult)
        return std::unexpected(std::move(ownerResult.error()));
    auto& ownerp = ownerResult->get();
    auto worldResult = world();
    if (!worldResult)
        return std::unexpected(std::move(worldResult.error()));
    auto& worldp = worldResult->get();
    Vec3B light = Color::PALETTE_WHITE.to_rgb();
    bool inRange = ownerp.is_admin();
    if (!inRange) {
        auto range = ownerp.in_tool_range();
        if (!range)
            return std::unexpected(std::move(range.error()));
        inRange = *range;
    }
    if (inRange) {
        int radius = !shifting ? blockRadius_ : altBlockRadius_;
        auto aimPosition = ownerp.aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        for (auto pos : tile_area_brush(radius, *aimPosition, true)) {
            for (auto const& [layer, color] :
                 {std::pair{TileLayer::Foreground, static_cast<MaterialColorVariant>(colorIndex_)},
                  std::pair{TileLayer::Background, static_cast<MaterialColorVariant>(colorIndex_)},
                  std::pair{TileLayer::Foreground, DEFAULT_MATERIAL_COLOR_VARIANT},
                  std::pair{TileLayer::Background, DEFAULT_MATERIAL_COLOR_VARIANT}}) {
                auto placeable =
                    worldp.can_modify_tile(pos, PlaceMaterialColor{.layer = layer, .color = color},
                                           true);
                if (!placeable)
                    return std::unexpected(std::move(placeable.error()));
                if (*placeable) {
                    result.push_back({pos, layer == TileLayer::Foreground, NULL_MATERIAL_ID,
                                      MaterialHue(), false, light, true, color});
                    break;
                }
            }
        }
    }
    return result;
}

std::expected<void, StarException> PaintingBeamTool::init(ToolUserEntity& owner, ToolHand hand) {
    auto fireable = FireableItem::init(owner, hand);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    auto beam = BeamItem::init(owner, hand);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    color = colors_[colorIndex_];
    return {};
}

bool PaintingBeamTool::beam_active() const {
    return !cooling_down();
}

std::expected<void, StarException> PaintingBeamTool::fire(FireMode mode, bool shifting,
                                                          bool edgeTriggered) {
    if (!ready())
        return {};

    if (mode == FireMode::Alt && edgeTriggered) {
        colorIndex_ = (colorIndex_ + 1) % colors_.size();
        color = colors_[colorIndex_];
        return set_instance_value("colorIndex", colorIndex_);
    }

    if (mode == FireMode::Primary) {
        auto worldResult = world();
        if (!worldResult)
            return std::unexpected(std::move(worldResult.error()));
        auto& worldp = worldResult->get();
        auto ownerResult = owner();
        if (!ownerResult)
            return std::unexpected(std::move(ownerResult.error()));
        auto& ownerp = ownerResult->get();
        {
            bool used = false;
            int radius = !shifting ? blockRadius_ : altBlockRadius_;

            bool inRange = ownerp.is_admin();
            if (!inRange) {
                auto range = ownerp.in_tool_range();
                if (!range)
                    return std::unexpected(std::move(range.error()));
                inRange = *range;
            }
            if (inRange) {
                auto aimPosition = ownerp.aim_position();
                if (!aimPosition)
                    return std::unexpected(std::move(aimPosition.error()));
                for (auto pos : tile_area_brush(radius, *aimPosition, true)) {
                    TileModificationList modifications =
                        {{pos, PlaceMaterialColor{.layer = TileLayer::Foreground,
                                                  .color = static_cast<MaterialColorVariant>(
                                                      colorIndex_)}},
                         {pos, PlaceMaterialColor{.layer = TileLayer::Background,
                                                  .color = static_cast<MaterialColorVariant>(
                                                      colorIndex_)}}};
                    auto failed = worldp.apply_tile_modifications(modifications, true);
                    if (!failed)
                        return std::unexpected(std::move(failed.error()));
                    if (failed->size() < 2)
                        used = true;
                }
            }

            if (used) {
                auto selectedSound = root().random().sample_value(strikeSounds_);
                if (!selectedSound)
                    return std::unexpected(std::move(selectedSound.error()));
                auto sound = ownerp.add_sound(*selectedSound, toolVolume_);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
                return FireableItem::fire(mode, shifting, edgeTriggered);
            }
        }
    }
    return {};
}

std::expected<float, StarException> PaintingBeamTool::get_angle(float angle) {
    return BeamItem::get_angle(angle);
}

}  // namespace Star
