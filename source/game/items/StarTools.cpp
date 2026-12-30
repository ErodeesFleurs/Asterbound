import star.json;
import star.json_codec;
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
import star.animation_timing;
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

namespace {

std::expected<void, StarException> load_brush_radii(Item const& item, float& normal, float& alt) {
    for (auto const& [key, target] :
         {std::pair{std::string_view("blockRadius"), std::ref(normal)},
          std::pair{std::string_view("altBlockRadius"), std::ref(alt)}}) {
        auto value = item.instance_value(key).and_then(&Json::as<float>);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!is_finite(*value) || *value < -0x1p31f || *value >= 0x1p31f)
            return std::unexpected(StarException::format("Tool {} exceeds tile range", key));
        // The square brush historically truncated both radii toward zero.
        target.get() = std::trunc(*value);
    }
    return {};
}

struct ToolTiming {
    int frames;
    float cycle;
};

std::expected<ToolTiming, StarException> tool_timing(Item const& item) {
    auto frames = item.instance_value("frames", 1).and_then(&Json::as<std::int64_t>);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    if (*frames <= 0 || !std::in_range<int>(*frames))
        return std::unexpected(StarException("Tool frames must be a positive int"));
    auto cycle = item.instance_value("animationCycle", 1.0f).and_then(&Json::as<double>);
    if (!cycle)
        return std::unexpected(std::move(cycle.error()));
    auto checked = checked_animation_cycle(*cycle);
    if (!checked || *checked <= 0)
        return std::unexpected(StarException("Tool animationCycle must be finite and positive"));
    return ToolTiming{static_cast<int>(*frames), *checked};
}

#pragma float_control(precise, on, push)
float advance_tool_timer(float elapsed, float dt, float cycle) {
    float next = elapsed + dt;
    if (!is_finite(next))
        return static_cast<float>(std::fmod(static_cast<double>(elapsed) + dt, cycle));
    return std::fmod(next, cycle);
}
#pragma float_control(pop)

unsigned tool_frame(float elapsed, float cycle, unsigned frames) {
    return animation_frame_index(elapsed / cycle * static_cast<float>(frames), frames);
}

}  // namespace

std::expected<std::shared_ptr<MiningTool>, StarException>
MiningTool::create(Root& root, Json const& config, String const& directory,
                   Json const& parameters) {
    auto item = std::shared_ptr<MiningTool>(new MiningTool(root));
    if (auto initialized = item->initialize(config, directory, parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto swingable = item->initialize_swingable(config); !swingable)
        return std::unexpected(std::move(swingable.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto image = item->instance_value("image").and_then(&Json::as<String>);
    if (!image)
        return std::unexpected(std::move(image.error()));
    item->image_ = AssetPath::relative_to(directory, *image);
    auto timing = tool_timing(*item);
    if (!timing)
        return std::unexpected(std::move(timing.error()));
    item->frames_ = timing->frames;
    item->frameCycle_ = timing->cycle;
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
    auto position = item->instance_value("handPosition").and_then(json_decode<Vec2F>);
    if (!position)
        return std::unexpected(std::move(position.error()));
    item->handPosition_ = *position;
    if (auto radii = load_brush_radii(*item, item->blockRadius_, item->altBlockRadius_); !radii)
        return std::unexpected(std::move(radii.error()));
    auto sounds = item->instance_value("strikeSounds").and_then(json_decode<StringList>);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    auto breakSound = item->instance_value("breakSound", "").and_then(&Json::as<String>);
    if (!breakSound)
        return std::unexpected(std::move(breakSound.error()));
    item->breakSound_ = std::move(*breakSound);
    auto pointable = item->instance_value("pointable", false).and_then(&Json::as<bool>);
    if (!pointable)
        return std::unexpected(std::move(pointable.error()));
    item->pointable_ = *pointable;
    for (auto const& [path, target] :
         {std::pair{std::string_view("/sfx.config:miningToolVolume"), std::ref(item->toolVolume_)},
          std::pair{std::string_view("/sfx.config:miningBlockVolume"),
                    std::ref(item->blockVolume_)}}) {
        auto volume = (*assets)->json_as<float>(path);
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
    auto const& image = frameTiming_ == 0
                            ? idleFrame_
                            : animationFrame_[tool_frame(frameTiming_, frameCycle_, frames_)];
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
        if (!itemWorld->get().has_world_permission(WorldPermissionType::Build))
            return {};
        bool used = false;
        float radius = !shifting ? blockRadius_ : altBlockRadius_;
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
                            (*assets)->json_as<String>("/client.config:defaultFootstepSound");
                        if (!defaultSound)
                            return std::unexpected(std::move(defaultSound.error()));
                        if (blockSound != *defaultSound)
                            break;
                    }
                }
            }

            TileDamage damage;
            auto damageTypeName =
                instance_value("tileDamageType", "blockish").and_then(&Json::as<String>);
            if (!damageTypeName)
                return std::unexpected(std::move(damageTypeName.error()));
            auto damageType = enum_value<TILE_DAMAGE_TYPE_NAMES>(*damageTypeName);
            if (!damageType)
                return std::unexpected(std::move(damageType.error()));
            damage.type = *damageType;
            auto status = durability_status();
            if (!status)
                return std::unexpected(std::move(status.error()));
            auto amount = (*status == 0 ? instance_value("tileDamageBlunted", 0.1f)
                                        : instance_value("tileDamage", 1.0f))
                              .and_then(&Json::as<float>);
            if (!amount)
                return std::unexpected(std::move(amount.error()));
            damage.amount = *amount;
            auto harvest = instance_value("harvestLevel", 1).and_then(&Json::as<std::uint64_t>);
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
                        instance_value("durabilityPerUse", 1.0f).and_then(&Json::as<float>);
                    if (!perUse)
                        return std::unexpected(std::move(perUse.error()));
                    if (auto changed = change_durability_(*perUse); !changed)
                        return changed;
                }
            }
            if (*damageResult == TileDamageResult::Protected) {
                auto assets = root().assets();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto ding = (*assets)->json_as<String>("/client.config:defaultDingSound");
                if (!ding)
                    return std::unexpected(std::move(ding.error()));
                blockSound = std::move(*ding);
            }
        }

        if (used) {
            auto selectedSound = root().random().sample_value(strikeSounds_);
            if (!selectedSound)
                return std::unexpected(std::move(selectedSound.error()));
            if (auto strike = itemOwner->get().add_sound(*selectedSound, toolVolume_); !strike)
                return strike;
            if (auto sound = itemOwner->get().add_sound(blockSound, blockVolume_); !sound)
                return sound;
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
            if (auto particles = itemOwner->get().add_particles(miningParticles); !particles)
                return particles;
            return SwingableItem::fire(mode, shifting, edgeTriggered);
        }
    }
    return {};
}

std::expected<void, StarException> MiningTool::update(float dt, FireMode mode, bool shifting,
                                                      HashSet<MoveControlType> const& moves) {
    if (auto updated = SwingableItem::update(dt, mode, shifting, moves); !updated)
        return updated;

    if (!ready() && !cooling_down())
        frameTiming_ = advance_tool_timer(frameTiming_, dt, frameCycle_);
    else
        frameTiming_ = 0;
    return {};
}

std::expected<float, StarException> MiningTool::durability_status() {
    auto hit = instance_value("durabilityHit", 0.0f).and_then(&Json::as<float>);
    if (!hit)
        return hit;
    auto durability = instance_value("durability").and_then(&Json::as<float>);
    if (!durability)
        return durability;
    return std::clamp(1.0f - *hit / *durability, 0.0f, 1.0f);
}

std::expected<float, StarException> MiningTool::get_angle(float aimAngle) {
    if ((!ready() && !cooling_down()) || !pointable_)
        return SwingableItem::get_angle(aimAngle);
    return aimAngle;
}

std::expected<void, StarException> MiningTool::change_durability_(float amount) {
    auto hit = instance_value("durabilityHit", 0.0f).and_then(&Json::as<float>);
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    auto durability = instance_value("durability").and_then(&Json::as<float>);
    if (!durability)
        return std::unexpected(std::move(durability.error()));
    if (auto stored = set_instance_value("durabilityHit", clamp(*hit + amount, 0.0f, *durability));
        !stored)
        return stored;
    auto status = durability_status();
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (*status == 0.0f) {
        auto repairable = instance_value("canBeRepaired", false).and_then(&Json::as<bool>);
        if (!repairable)
            return std::unexpected(std::move(repairable.error()));
        if (!*repairable) {
            auto itemOwner = owner();
            if (!itemOwner)
                return std::unexpected(std::move(itemOwner.error()));
            if (auto sound = itemOwner->get().add_sound(breakSound_); !sound)
                return sound;
            consume(1);
        }
    }
    return {};
}

std::expected<void, StarException> HarvestToolAnimation::initialize(Root& root, Item const& item,
                                                                    String const& directory) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto image = item.instance_value("image").and_then(&Json::as<String>);
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto path = AssetPath::relative_to(directory, *image);
    auto timing = tool_timing(item);
    if (!timing)
        return std::unexpected(std::move(timing.error()));
    cycle_ = timing->cycle;
    auto count = timing->frames;
    for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) {
        auto frame = path.replace("{frame}", Star::to_string(i));
        if (!frame)
            return std::unexpected(std::move(frame.error()));
        frames_.push_back(std::move(*frame));
    }
    auto idle = path.replace("{frame}", "idle");
    if (!idle)
        return std::unexpected(std::move(idle.error()));
    idle_ = std::move(*idle);
    auto position = item.instance_value("handPosition").and_then(json_decode<Vec2F>);
    if (!position)
        return std::unexpected(std::move(position.error()));
    handPosition = *position;
    auto sounds = item.instance_value("strikeSounds").and_then(json_decode<StringList>);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    strikeSounds = std::move(*sounds);
    auto level = (*assets)->json_as<float>("/sfx.config:harvestToolVolume");
    if (!level)
        return std::unexpected(std::move(level.error()));
    volume = *level;
    return {};
}

std::expected<std::shared_ptr<HarvestingTool>, StarException>
HarvestingTool::create(Root& root, Json const& config, String const& directory,
                       Json const& parameters) {
    auto item = std::shared_ptr<HarvestingTool>(new HarvestingTool(root));
    if (auto initialized = item->initialize(config, directory, parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto swingable = item->initialize_swingable(config); !swingable)
        return std::unexpected(std::move(swingable.error()));
    if (auto result = item->animation_.initialize(root, *item, directory); !result)
        return std::unexpected(std::move(result.error()));
    auto power = item->instance_value("harvestPower", 1.0f).and_then(&Json::as<float>);
    if (!power)
        return std::unexpected(std::move(power.error()));
    item->harvestPower_ = *power;
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> HarvestingTool::clone() const {
    return std::make_shared<HarvestingTool>(*this);
}

std::expected<List<Drawable>, StarException> HarvestToolAnimation::drawables(Root& root,
                                                                             Vec2F hand) const {
    auto metadata = root.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto const& image =
        elapsed_ == 0
            ? idle_
            : frames_[tool_frame(elapsed_, cycle_, static_cast<unsigned>(frames_.size()))];
    auto drawable =
        Drawable::make_image(**metadata, image, 1.0f / TILE_PIXELS, true, -hand / TILE_PIXELS);
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    return List<Drawable>{std::move(*drawable)};
}

void HarvestToolAnimation::update(float dt, bool swinging) {
    elapsed_ = swinging ? advance_tool_timer(elapsed_, dt, cycle_) : 0;
}

std::expected<List<Drawable>, StarException> HarvestingTool::drawables() const {
    return animation_.drawables(root(), hand_position());
}

Vec2F HarvestingTool::hand_position() const {
    return animation_.handPosition;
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
        if (!itemWorld->get().has_world_permission(WorldPermissionType::Build))
            return {};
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
        auto selectedSound = root().random().sample_value(animation_.strikeSounds);
        if (!selectedSound)
            return std::unexpected(std::move(selectedSound.error()));
        if (auto sound = itemOwner->get().add_sound(*selectedSound, animation_.volume); !sound)
            return sound;
        return SwingableItem::fire(mode, shifting, edgeTriggered);
    }
    return {};
}

std::expected<void, StarException> HarvestingTool::update(float dt, FireMode fireMode,
                                                          bool shifting,
                                                          HashSet<MoveControlType> const& moves) {
    if (auto updated = SwingableItem::update(dt, fireMode, shifting, moves); !updated)
        return updated;

    animation_.update(dt, !ready() && !cooling_down());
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
    if (auto initialized = item->initialize(config, directory, parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto fireable = item->initialize_fireable(config); !fireable)
        return std::unexpected(std::move(fireable.error()));
    auto overrides = parameters.as<JsonObject>();
    if (!overrides)
        return std::unexpected(std::move(overrides.error()));
    auto merged = config.set_all(*overrides);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    if (auto beam = item->initialize_beam(std::move(*merged)); !beam)
        return std::unexpected(std::move(beam.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto position = item->instance_value("handPosition").and_then(json_decode<Vec2F>);
    if (!position)
        return std::unexpected(std::move(position.error()));
    item->handPosition_ = *position;
    auto sounds = item->instance_value("strikeSounds").and_then(json_decode<StringList>);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    auto volume = (*assets)->json_as<float>("/sfx.config:miningToolVolume");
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
    if (auto fireable = FireableItem::init(owner, hand); !fireable)
        return fireable;
    if (auto beam = BeamItem::init(owner, hand); !beam)
        return beam;
    wireConnector_ = std::nullopt;
    return {};
}

std::expected<void, StarException> WireTool::uninit() {
    wireConnector_.reset();
    return FireableItem::uninit();
}

std::expected<void, StarException> WireTool::update(float dt, FireMode fireMode, bool shifting,
                                                    HashSet<MoveControlType> const& moves) {
    if (auto fireable = FireableItem::update(dt, fireMode, shifting, moves); !fireable)
        return fireable;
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
                if (auto sound = ownerp->get().add_sound(*selectedSound, toolVolume_); !sound)
                    return sound;
                return FireableItem::fire(mode, shifting, edgeTriggered);
            } else if (*swingResult == WireConnector::Mismatch ||
                       *swingResult == WireConnector::Protected) {
                auto assets = root().assets();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto wireErrorSound = (*assets)->json_as<String>("/client.config:wireFailSound");
                if (!wireErrorSound)
                    return std::unexpected(std::move(wireErrorSound.error()));
                if (auto sound = ownerp->get().add_sound(*wireErrorSound, toolVolume_); !sound)
                    return sound;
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
    if (auto initialized = item->initialize(config, directory, directoryParameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto fireable = item->initialize_fireable(config); !fireable)
        return std::unexpected(std::move(fireable.error()));
    auto overrides = directoryParameters.as<JsonObject>();
    if (!overrides)
        return std::unexpected(std::move(overrides.error()));
    auto merged = config.set_all(*overrides);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    if (auto beam = item->initialize_beam(std::move(*merged)); !beam)
        return std::unexpected(std::move(beam.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (auto radii = load_brush_radii(*item, item->blockRadius_, item->altBlockRadius_); !radii)
        return std::unexpected(std::move(radii.error()));
    auto damage = item->instance_value("tileDamage", 1.0f).and_then(&Json::as<float>);
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    item->tileDamage_ = *damage;
    auto harvest = item->instance_value("harvestLevel", 1).and_then(&Json::as<std::uint64_t>);
    if (!harvest)
        return std::unexpected(std::move(harvest.error()));
    item->harvestLevel_ = *harvest;
    auto collect = item->instance_value("canCollectLiquid", false).and_then(&Json::as<bool>);
    if (!collect)
        return std::unexpected(std::move(collect.error()));
    item->canCollectLiquid_ = *collect;
    auto sounds = item->instance_value("strikeSounds").and_then(json_decode<StringList>);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    for (auto const& [path, target] :
         {std::pair{std::string_view("/sfx.config:miningToolVolume"), std::ref(item->toolVolume_)},
          std::pair{std::string_view("/sfx.config:miningBlockVolume"),
                    std::ref(item->blockVolume_)}}) {
        auto volume = (*assets)->json_as<float>(path);
        if (!volume)
            return std::unexpected(std::move(volume.error()));
        target.get() = *volume;
    }
    item->endType = EndType::Object;
    auto rateValue = item->instance_value("scaleRate");
    if (!rateValue)
        return std::unexpected(std::move(rateValue.error()));
    if (*rateValue && rateValue->can_convert(Json::Type::Float)) {
        auto rate = rateValue->as<float>();
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        item->tileDamage_ /= *rate;
        item->cooldownTime /= *rate;
    }
    auto effects =
        item->instance_value("inhandStatusEffects", JsonArray()).and_then(&Json::as<JsonArray>);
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
    if (!worldp->get().has_world_permission(WorldPermissionType::Build))
        return result;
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
        float radius = !shifting ? blockRadius_ : altBlockRadius_;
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
    if (auto fireable = FireableItem::init(owner, hand); !fireable)
        return fireable;
    return BeamItem::init(owner, hand);
}

std::expected<void, StarException> BeamMiningTool::update(float dt, FireMode fireMode,
                                                          bool shifting,
                                                          HashSet<MoveControlType> const& moves) {
    if (auto fireable = FireableItem::update(dt, fireMode, shifting, moves); !fireable)
        return fireable;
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
    if (!worldp.has_world_permission(WorldPermissionType::Build))
        return {};
    auto ownerResult = owner();
    if (!ownerResult)
        return std::unexpected(std::move(ownerResult.error()));
    auto& ownerp = ownerResult->get();
    {
        bool used = false;
        float radius = !shifting ? blockRadius_ : altBlockRadius_;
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
                            (*assets)->json_as<String>("/client.config:defaultFootstepSound");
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
                auto ding = (*assets)->json_as<String>("/client.config:defaultDingSound");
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
                        auto sound = (*assets)->json_as<String>(
                            "/items/defaultParameters.config:liquidBlockSound");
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
            if (auto strike = ownerp.add_sound(*selectedSound, toolVolume_); !strike)
                return strike;
            if (auto sound = ownerp.add_sound(blockSound, blockVolume_); !sound)
                return sound;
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
            if (auto particles = ownerp.add_particles(miningParticles); !particles)
                return particles;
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
    if (auto initialized = item->initialize(config, directory, parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto fireable = item->initialize_fireable(config); !fireable)
        return std::unexpected(std::move(fireable.error()));
    if (auto beam = item->initialize_beam(config); !beam)
        return std::unexpected(std::move(beam.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (auto radii = load_brush_radii(*item, item->blockRadius_, item->altBlockRadius_); !radii)
        return std::unexpected(std::move(radii.error()));
    auto sounds = item->instance_value("strikeSounds").and_then(json_decode<StringList>);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->strikeSounds_ = std::move(*sounds);
    for (auto const& [path, target] :
         {std::pair{std::string_view("/sfx.config:miningToolVolume"), std::ref(item->toolVolume_)},
          std::pair{std::string_view("/sfx.config:miningBlockVolume"),
                    std::ref(item->blockVolume_)}}) {
        auto volume = (*assets)->json_as<float>(path);
        if (!volume)
            return std::unexpected(std::move(volume.error()));
        target.get() = *volume;
    }
    item->endType = EndType::Object;
    auto colors = item->instance_value("colorNumbers").and_then(&Json::as<JsonArray>);
    if (!colors)
        return std::unexpected(std::move(colors.error()));
    for (auto const& color : *colors) {
        auto value = color.as<Color>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        item->colors_.push_back(*value);
    }
    auto keys = item->instance_value("colorKeys").and_then(json_decode<StringList>);
    if (!keys)
        return std::unexpected(std::move(keys.error()));
    item->colorKeys_ = std::move(*keys);
    auto index = item->instance_value("colorIndex", 0).and_then(&Json::as<std::int64_t>);
    if (!index)
        return std::unexpected(std::move(index.error()));
    auto count = item->colors_.size();
    if (!std::in_range<int>(count) || item->colorKeys_.size() < count || *index < 0 ||
        std::cmp_greater_equal(*index, count))
        return std::unexpected(StarException("Invalid painting tool palette or color index"));
    item->colorIndex_ = static_cast<int>(*index);
    item->color = item->colors_[item->colorIndex_];
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> PaintingBeamTool::clone() const {
    return std::make_shared<PaintingBeamTool>(*this);
}

std::expected<List<Drawable>, StarException> PaintingBeamTool::drawables() const {
    auto result = BeamItem::drawables();
    if (!result)
        return result;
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
    if (auto beam = BeamItem::update(dt, fireMode, shifting, moves); !beam)
        return beam;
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
    if (!worldp.has_world_permission(WorldPermissionType::Build))
        return result;
    Vec3B light = Color::PALETTE_WHITE.to_rgb();
    bool inRange = ownerp.is_admin();
    if (!inRange) {
        auto range = ownerp.in_tool_range();
        if (!range)
            return std::unexpected(std::move(range.error()));
        inRange = *range;
    }
    if (inRange) {
        float radius = !shifting ? blockRadius_ : altBlockRadius_;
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
    if (auto fireable = FireableItem::init(owner, hand); !fireable)
        return fireable;
    if (auto beam = BeamItem::init(owner, hand); !beam)
        return beam;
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
        if (++colorIndex_ == static_cast<int>(colors_.size()))
            colorIndex_ = 0;
        color = colors_[colorIndex_];
        return set_instance_value("colorIndex", colorIndex_);
    }

    if (mode == FireMode::Primary) {
        auto worldResult = world();
        if (!worldResult)
            return std::unexpected(std::move(worldResult.error()));
        auto& worldp = worldResult->get();
        if (!worldp.has_world_permission(WorldPermissionType::Build))
            return {};
        auto ownerResult = owner();
        if (!ownerResult)
            return std::unexpected(std::move(ownerResult.error()));
        auto& ownerp = ownerResult->get();
        {
            bool used = false;
            float radius = !shifting ? blockRadius_ : altBlockRadius_;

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
                if (auto sound = ownerp.add_sound(*selectedSound, toolVolume_); !sound)
                    return sound;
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
