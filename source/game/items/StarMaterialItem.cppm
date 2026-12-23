module;
import std;
import star.type_identity;
import star.xx_hash;
import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.data_stream;
import star.bi_map;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.a_star;
import star.vector;
import star.spline;
import star.audio;
import star.thread;
import star.list;
import star.map;
import star.set;
import star.color;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.game_types;
import star.material_types;
import star.ordered_map;
import star.lru_cache;
import star.random;
import star.ttl_cache;
import star.image;
import star.math_common;
import std;
import star.format;
import star.weighted_pool;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.net_compatibility;
import star.worker_pool;

import std;
import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.input_event;
import star.periodic_function;

import star.lua_root;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.item_descriptor;
import star.item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.quest_descriptor;
import star.interactive_entity;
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
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.status_effect_item;
import star.fireable_item;
import star.non_rotated_drawables_item;
import star.beam_item;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;

import star.light_source;
import star.entity_rendering;
struct PreviewTile;
import star.preview_tile_tool;
import star.renderable_item;
import star.previewable_item;
import star.collision_block;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.content_runtime;
import star.tile_sector_array;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.warping;
import star.wiring;
import star.inspectable_entity;
import star.plant;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.world_structure;
import star.chat_action;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.world_template;
import star.input;
import star.liquid_types;
import star.tile_damage;
import star.collision_generator;
import star.world_tiles;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.weather_types;
import star.cellular_light_array;
import star.cellular_lighting;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.lounging_entities;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.ai_types;
import star.radio_message_database;
import star.player;

namespace Star {
struct MaterialItemTestAccess;
}

export module star.material_item;
import star.material_database;
import star.tile_drawer;

export namespace Star {

class MaterialItem : public Item,
                     public FireableItem,
                     public PreviewTileTool,
                     public RenderableItem,
                     public PreviewableItem,
                     public BeamItem {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    MaterialItem(ConstructionKey, Root& root) : Item(root), BeamItem(root) {}

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<MaterialItem, Item, FireableItem, PreviewTileTool, RenderableItem,
                      PreviewableItem, BeamItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<MaterialItem>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<MaterialItem>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& settings);
    ~MaterialItem() override = default;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    [[nodiscard]]
    std::expected<void, StarException> uninit() override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;
    [[nodiscard]]
    std::expected<void, StarException> render(RenderCallback& renderCallback,
                                              EntityRenderLayer renderLayer) override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException>
    preview(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
            std::shared_ptr<Player> const& viewer = {}) const override;
    [[nodiscard]]
    std::expected<List<Drawable>, StarException>
    drop_drawables(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer) const override;
    [[nodiscard]]
    std::expected<bool, StarException> beam_can_place() const override;

    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;
    [[nodiscard]]
    std::expected<void, StarException> end_fire(FireMode mode, bool shifting) override;

    MaterialId material_id() const;
    MaterialHue material_hue_shift() const;

    [[nodiscard]]
    std::expected<bool, StarException> can_place(bool shifting) const;
    bool multiplace_enabled() const;

    float& block_radius();
    float& alt_block_radius();
    TileCollisionOverride& collision_override();

    [[nodiscard]]
    std::expected<List<PreviewTile>, StarException> preview_tiles(bool shifting) const override;

    // A successful cache miss invalidates the previously returned borrow.
    [[nodiscard]]
    std::expected<std::reference_wrapper<List<Drawable> const>, StarException>
    generated_preview(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
                      Vec2I position = {}) const;
private:
    friend struct ::Star::MaterialItemTestAccess;

    using PlacementHue = std::variant<MaterialHue, std::shared_ptr<WorldTemplate const>>;

    [[nodiscard]]
    std::expected<std::size_t, StarException>
    block_swap_(float radius, TileLayer layer, std::optional<PlacementHue>& placementHue);
    [[nodiscard]]
    std::expected<void, StarException> update_properties_from_player_(Player& player);
    float calc_radius_(bool shifting) const;
    List<Vec2I> const& tile_area_(float radius, Vec2F const& position) const;
    [[nodiscard]]
    std::expected<void, StarException>
    prepare_placement_hue_(std::optional<PlacementHue>& placementHue, World const& world) const;
    [[nodiscard]]
    std::expected<MaterialHue, StarException> placement_hue_at_(PlacementHue const& placementHue,
                                                                Vec2I const& position) const;

    MaterialId material_;
    MaterialHue materialHueShift_;

    float blockRadius_;
    float altBlockRadius_;
    bool blockSwap_;
    bool shifting_;
    bool multiplace_;
    StringList placeSounds_;
    std::optional<Vec2F> lastAimPosition_;
    TileCollisionOverride collisionOverride_;

    mutable Vec2I lastTileAreaOriginCache_{};
    mutable float lastTileAreaRadiusCache_ = 0.0f;
    mutable List<Vec2I> tileAreasCache_;

    struct GeneratedPreview {
        // A seed position is only meaningful when drawing a material, not its icon.
        std::optional<Vec2I> position;
        List<Drawable> drawables;
        std::optional<std::uint64_t> publication;
    };
    mutable std::optional<GeneratedPreview> generatedPreviewCache_;
};

}  // namespace Star

namespace Star {

constexpr int BLOCK_RADIUS_LIMIT = 16;
const String BLOCK_RADIUS_PROPERTY_KEY = "building.blockRadius";
const String ALT_BLOCK_RADIUS_PROPERTY_KEY = "building.altBlockRadius";
const String COLLISION_OVERRIDE_PROPERTY_KEY = "building.collisionOverride";
const String BLOCK_SWAP_PROPERTY_KEY = "building.blockSwap";

std::expected<std::shared_ptr<MaterialItem>, StarException>
MaterialItem::create(Root& root, Json const& config, String const& directory,
                     Json const& settings) {
    auto item = std::make_shared<MaterialItem>(ConstructionKey{}, root);
    auto initialized = item->initialize(config, directory, settings);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto fireable = item->initialize_fireable(config);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    auto beam = item->initialize_beam(config);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    auto material =
        config.get("materialId")
            .and_then([](Json const& value) -> std::expected<MaterialId, StarException> {
                return checked_material_value<MaterialId>(value, "materialId");
            });
    if (!material)
        return std::unexpected(std::move(material.error()));
    item->material_ = *material;
    auto hue = item->instance_value("materialHueShift", 0)
                   .and_then(&Json::as<float>)
                   .and_then(material_hue_from_degrees);
    if (!hue)
        return std::unexpected(std::move(hue.error()));
    item->materialHueShift_ = *hue;
    auto database = root.content().get<MaterialDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    if (item->material_hue_shift() != MaterialHue()) {
        auto drawables = item->icon_drawables();
        if (!drawables)
            return std::unexpected(std::move(drawables.error()));
        for (auto& drawable : *drawables) {
            if (drawable.is_image()) {
                auto metadata = root.content().get<ImageMetadataDatabase>();
                if (!metadata)
                    return std::unexpected(std::move(metadata.error()));
                auto added = drawable.image_part()
                                 .add_directives(**metadata,
                                                 Directives(String(
                                                     Star::format("?hueshift={}",
                                                                  material_hue_to_degrees(
                                                                      item->materialHueShift_)))),
                                                 false);
                if (!added)
                    return std::unexpected(std::move(added.error()));
            }
        }
        auto icons = item->set_icon_drawables(std::move(*drawables));
        if (!icons)
            return std::unexpected(std::move(icons.error()));
    }
    auto twoHanded = config.get<bool>("twoHanded", true);
    if (!twoHanded)
        return std::unexpected(std::move(twoHanded.error()));
    item->set_two_handed(*twoHanded);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto defaults = (*assets)->json("/items/defaultParameters.config");
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    auto defaultCooldown = defaults->query<float>("materialItems.cooldown");
    if (!defaultCooldown)
        return std::unexpected(std::move(defaultCooldown.error()));
    auto cooldown = config.query<float>("materialItems.cooldown", *defaultCooldown);
    if (!cooldown)
        return std::unexpected(std::move(cooldown.error()));
    item->set_cooldown_time(*cooldown);
    auto defaultRadius = defaults->get<float>("blockRadius");
    if (!defaultRadius)
        return std::unexpected(std::move(defaultRadius.error()));
    auto radius = config.get<float>("blockRadius", *defaultRadius);
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    item->blockRadius_ = *radius;
    auto defaultAlt = defaults->get<float>("altBlockRadius");
    if (!defaultAlt)
        return std::unexpected(std::move(defaultAlt.error()));
    auto alt = config.get<float>("altBlockRadius", *defaultAlt);
    if (!alt)
        return std::unexpected(std::move(alt.error()));
    item->altBlockRadius_ = *alt;
    auto overrideName = config.get<String>("collisionOverride", "None");
    if (!overrideName)
        return std::unexpected(std::move(overrideName.error()));
    auto collisionOverride = maybe_enum_value<TILE_COLLISION_OVERRIDE_NAMES>(*overrideName);
    if (!collisionOverride)
        return std::unexpected(std::move(collisionOverride.error()));
    item->collisionOverride_ = collisionOverride->value_or(TileCollisionOverride::None);
    item->blockSwap_ = false;
    auto collision = (*database)->material_collision_kind(item->material_);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    auto multiplace = config.get<bool>("allowMultiplace", BLOCK_COLLISION_SET.contains(*collision));
    if (!multiplace)
        return std::unexpected(std::move(multiplace.error()));
    item->multiplace_ = *multiplace;
    auto sounds = config.get("placeSounds", JsonArray()).and_then(json_decode<StringList>);
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    item->placeSounds_ = std::move(*sounds);
    if (item->placeSounds_.empty()) {
        auto mining = (*database)->mining_sound(item->material_);
        if (!mining)
            return std::unexpected(std::move(mining.error()));
        if (!mining->empty())
            item->placeSounds_.push_back(std::move(*mining));
        auto step = (*database)->footstep_sound(item->material_);
        if (!step)
            return std::unexpected(std::move(step.error()));
        if (!step->empty())
            item->placeSounds_.push_back(std::move(*step));
        else if (item->placeSounds_.empty())
            item->placeSounds_.push_back((*database)->default_footstep_sound());
    }
    item->shifting_ = false;
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> MaterialItem::clone() const {
    return std::make_shared<MaterialItem>(*this);
}

std::expected<void, StarException> MaterialItem::init(ToolUserEntity& owner, ToolHand hand) {
    auto fireable = FireableItem::init(owner, hand);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    auto beam = BeamItem::init(owner, hand);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    auto selectedSound = root().random().sample_value(placeSounds_);
    if (!selectedSound)
        return std::unexpected(std::move(selectedSound.error()));
    auto sound = owner.add_sound(*selectedSound, 1.0f, 2.0f);
    if (!sound)
        return std::unexpected(std::move(sound.error()));
    if (auto player = as_ref<Player>(owner))
        return update_properties_from_player_(player->get());
    return {};
}

std::expected<void, StarException> MaterialItem::uninit() {
    auto uninitialized = FireableItem::uninit();
    if (!uninitialized)
        return std::unexpected(std::move(uninitialized.error()));
    lastAimPosition_.reset();
    return {};
}

std::expected<void, StarException> MaterialItem::update(float dt, FireMode fireMode, bool shifting,
                                                        HashSet<MoveControlType> const& moves) {
    auto fireable = FireableItem::update(dt, fireMode, shifting, moves);
    if (!fireable)
        return std::unexpected(std::move(fireable.error()));
    float radius = calc_radius_(shifting);
    if (radius == 1)
        set_end(BeamItem::EndType::Tile);
    else
        set_end(BeamItem::EndType::TileGroup);
    shifting_ = shifting;
    auto beam = BeamItem::update(dt, fireMode, shifting, moves);
    if (!beam)
        return std::unexpected(std::move(beam.error()));

    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    if (auto player = as_ref<Player>(itemOwner->get())) {
        if (auto input = itemOwner->get().is_master() ? player->get().input() : std::nullopt) {
            if (auto presses = input->get().bind_down("opensb", "materialCollisionCycle")) {
                auto database = root().content().get<MaterialDatabase>();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto baseKind = (*database)->material_collision_kind(material_);
                if (!baseKind)
                    return std::unexpected(std::move(baseKind.error()));
                for (std::size_t i = 0; i != *presses; ++i) {
                    constexpr auto LIMIT =
                        static_cast<std::uint8_t>(TileCollisionOverride::Block) + 1;
                    while (true) {
                        collisionOverride_ = TileCollisionOverride(
                            (static_cast<std::uint8_t>(collisionOverride_) + 1) % LIMIT);
                        if (collision_kind_from_override(collisionOverride_) != *baseKind)
                            break;
                    }
                    auto name = enum_name<TILE_COLLISION_OVERRIDE_NAMES>(collisionOverride_);
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    auto stored =
                        player->get().set_secret_property(COLLISION_OVERRIDE_PROPERTY_KEY, *name);
                    if (!stored)
                        return std::unexpected(std::move(stored.error()));
                }
                auto pitch = root().random().uniform_float(0.9f, 1.1f);
                if (!pitch)
                    return std::unexpected(std::move(pitch.error()));
                auto sound =
                    itemOwner->get().add_sound("/sfx/tools/cyclematcollision.ogg", 1.0f, *pitch);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
            }

            if (auto presses = input->get().bind_down("opensb", "buildingRadiusGrow")) {
                blockRadius_ = std::min(BLOCK_RADIUS_LIMIT, int(blockRadius_ + *presses));
                auto stored =
                    player->get().set_secret_property(BLOCK_RADIUS_PROPERTY_KEY, blockRadius_);
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
                auto sound = itemOwner->get().add_sound("/sfx/tools/buildradiusgrow.wav", 1.0f,
                                                        1.0f + blockRadius_ / BLOCK_RADIUS_LIMIT);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
            }

            if (auto presses = input->get().bind_down("opensb", "buildingRadiusShrink")) {
                blockRadius_ = std::max(1, int(blockRadius_ - *presses));
                auto stored =
                    player->get().set_secret_property(BLOCK_RADIUS_PROPERTY_KEY, blockRadius_);
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
                auto sound = itemOwner->get().add_sound("/sfx/tools/buildradiusshrink.wav", 1.0f,
                                                        1.0f + blockRadius_ / BLOCK_RADIUS_LIMIT);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
            }

            if (auto presses = input->get().bind_down("opensb", "blockSwapToggle")) {
                if (*presses % 2 != 0)
                    blockSwap_ = !blockSwap_;
                auto stored =
                    player->get().set_secret_property(BLOCK_SWAP_PROPERTY_KEY, blockSwap_);
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
                auto pitch = root().random().uniform_float(0.9f, 1.1f);
                if (!pitch)
                    return std::unexpected(std::move(pitch.error()));
                auto sound =
                    itemOwner->get()
                        .add_sound(blockSwap_
                                       ? std::string_view("/sfx/interface/button/click.wav")
                                       : std::string_view("/sfx/interface/button/release.wav"),
                                   1.0f, *pitch);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
            }
        } else
            return update_properties_from_player_(player->get());
    }
    return {};
}

std::expected<void, StarException> MaterialItem::render(RenderCallback& renderCallback,
                                                        EntityRenderLayer) {
    if (blockSwap_ || collisionOverride_ != TileCollisionOverride::None) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        float pulse =
            static_cast<float>(std::sin(2 * std::numbers::pi * 4.0 *
                                        std::chrono::time_point_cast<std::chrono::duration<double>>(
                                            std::chrono::steady_clock::now())
                                            .time_since_epoch()
                                            .count()));
        float pulseA = 0.85 - pulse * 0.15f;
        float pulseB = 0.85 + pulse * 0.15f;
        Color color = itemOwner->get().favorite_color().mix(Color::PALETTE_WHITE);
        float alpha = color.alpha_f();
        color.set_alpha_f(alpha * pulseA * 0.95f);
        auto addIndicator = [&](String const& path) -> std::expected<void, StarException> {
            Vec2F basePosition = Vec2F(0.5f, 0.5f);
            auto metadata = root().content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto indicator =
                Drawable::make_image(**metadata, path, 1.0f / TILE_PIXELS, true, basePosition);
            if (!indicator)
                return std::unexpected(std::move(indicator.error()));
            indicator->fullbright = true;
            indicator->color = color;
            auto aimPosition = itemOwner->get().aim_position();
            if (!aimPosition)
                return std::unexpected(std::move(aimPosition.error()));
            for (auto const& tilePos : tile_area_(calc_radius_(shifting_), *aimPosition)) {
                indicator->position = basePosition + Vec2F(tilePos);
                auto added = renderCallback.add_drawable(*indicator, RENDER_LAYER_FOREGROUND_TILE);
                if (!added)
                    return std::unexpected(std::move(added.error()));
            }
            return {};
        };

        if (blockSwap_) {
            auto prev = color;
            color.hue_shift(0.167f);
            color.set_alpha_f(alpha * pulseB * 0.95f);
            auto added = addIndicator("/interface/building/blockswap.png");
            if (!added)
                return std::unexpected(std::move(added.error()));
            color = prev;
        }

        if (collisionOverride_ == TileCollisionOverride::Empty)
            return addIndicator("/interface/building/collisionempty.png");
        else if (collisionOverride_ == TileCollisionOverride::Platform)
            return addIndicator("/interface/building/collisionplatform.png");
        else if (collisionOverride_ == TileCollisionOverride::Block)
            return addIndicator("/interface/building/collisionblock.png");
    }
    return {};
}

std::expected<List<Drawable>, StarException>
MaterialItem::preview(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
                      std::shared_ptr<Player> const&) const {
    return generated_preview(tileDrawer)
        .transform(
            [](std::reference_wrapper<List<Drawable> const> drawables) { return drawables.get(); });
}

std::expected<List<Drawable>, StarException>
MaterialItem::drop_drawables(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer) const {
    return generated_preview(tileDrawer)
        .transform(
            [](std::reference_wrapper<List<Drawable> const> drawables) { return drawables.get(); });
}

std::expected<bool, StarException> MaterialItem::beam_can_place() const {
    return can_place(shifting_);
}

std::expected<void, StarException> MaterialItem::fire(FireMode mode, bool shifting,
                                                      bool edgeTriggered) {
    if (!initialized() || !ready())
        return {};

    auto layer = (mode == FireMode::Primary || !two_handed() ? TileLayer::Foreground
                                                             : TileLayer::Background);
    TileModificationList modifications;

    float radius = calc_radius_(shifting);

    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    if (!itemWorld->get().has_world_permission(WorldPermissionType::Build)) {
        lastAimPosition_.reset();
        return {};
    }
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto clientWorld = as_ref<WorldClient>(itemWorld->get());
    auto geo = itemWorld->get().geometry();
    auto aim = itemOwner->get().aim_position();
    if (!aim)
        return std::unexpected(std::move(aim.error()));
    auto aimPosition = *aim;

    if (!lastAimPosition_)
        lastAimPosition_ = aimPosition;

    unsigned steps = 1;
    Vec2F diff = {};
    if (*lastAimPosition_ != aimPosition) {
        diff = geo.diff(*lastAimPosition_, aimPosition);
        float magnitude = diff.magnitude();
        float limit = std::max(4.f, 64.f / radius);
        if (magnitude > limit) {
            diff = diff.normalized() * limit;
            magnitude = limit;
        }

        steps = static_cast<unsigned>(std::ceil(magnitude * (std::numbers::pi / 2)));
    }

    CollisionKind collisionKind;
    if (collisionOverride_ != TileCollisionOverride::None) {
        collisionKind = collision_kind_from_override(collisionOverride_);
    } else {
        auto database = root().content().get<MaterialDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto kind = (*database)->material_collision_kind(material_);
        if (!kind)
            return std::unexpected(std::move(kind.error()));
        collisionKind = *kind;
    }

    std::size_t total = 0;
    std::optional<PlacementHue> placementHue;

    if (blockSwap_) {
        auto range = itemOwner->get().in_tool_range(aimPosition);
        if (!range)
            return std::unexpected(std::move(range.error()));
        if (*range) {
            auto swapped = block_swap_(radius, layer, placementHue);
            if (!swapped)
                return std::unexpected(std::move(swapped.error()));
            total += *swapped;
        }
    }

    for (unsigned i = 0; i != steps; ++i) {
        auto placementOrigin = aimPosition + diff * (1.0f - (static_cast<float>(i) / steps));
        auto range = itemOwner->get().in_tool_range(placementOrigin);
        if (!range)
            return std::unexpected(std::move(range.error()));
        if (!*range)
            continue;

        auto const& positions = tile_area_(radius, placementOrigin);
        if (!placementHue && !positions.empty()) {
            auto prepared = prepare_placement_hue_(placementHue, itemWorld->get());
            if (!prepared)
                return std::unexpected(std::move(prepared.error()));
        }
        for (auto const& pos : positions) {
            auto hue = placement_hue_at_(*placementHue, pos);
            if (!hue)
                return std::unexpected(std::move(hue.error()));
            modifications.emplace_back(pos, PlaceMaterial{.layer = layer,
                                                          .material = material_id(),
                                                          .materialHueShift = *hue,
                                                          .collisionOverride = collisionOverride_});
        }

        // Make sure not to make any more modifications than we have consumables.
        if (modifications.size() > count())
            modifications.resize(count());
        auto failed =
            clientWorld
                ? clientWorld->get().apply_tile_modifications(modifications,
                                                              collisionKind <=
                                                                  CollisionKind::Platform,
                                                              itemOwner->get().entity_id(), *this)
                : itemWorld->get().apply_tile_modifications(modifications,
                                                            collisionKind <=
                                                                CollisionKind::Platform);
        if (!failed)
            return std::unexpected(std::move(failed.error()));
        if (failed->size() < modifications.size()) {
            std::size_t placed = modifications.size() - failed->size();
            consume(placed);
            total += placed;
        }
    }

    if (total) {
        float intensity = std::clamp(std::sqrt(static_cast<float>(total)) / 16, 0.0f, 1.0f);
        auto soundResult = root().random().sample_value(placeSounds_);
        if (!soundResult)
            return std::unexpected(std::move(soundResult.error()));
        auto sound = std::move(*soundResult);
        auto pitch = root().random().uniform_float(0.9f, 1.1f);
        if (!pitch)
            return std::unexpected(std::move(pitch.error()));
        auto played = itemOwner->get().add_sound(sound, 1.0f + intensity,
                                                 (1.125f - intensity * 0.75f) * *pitch);
        if (!played)
            return std::unexpected(std::move(played.error()));
        auto fired = FireableItem::fire(mode, shifting, edgeTriggered);
        if (!fired)
            return std::unexpected(std::move(fired.error()));
    }

    lastAimPosition_ = aimPosition;
    return {};
}

std::expected<void, StarException> MaterialItem::end_fire(FireMode, bool) {
    lastAimPosition_.reset();
    return {};
}

std::expected<std::size_t, StarException>
MaterialItem::block_swap_(float radius, TileLayer layer,
                          std::optional<PlacementHue>& placementHue) {
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto player = as_ref<Player>(itemOwner->get());
    if (!player)
        return 0;

    std::shared_ptr<Item> beamAxePtr = player->get().essential_item(EssentialItem::BeamAxe);
    if (!beamAxePtr)
        return 0;

    Item& beamAxe = *beamAxePtr;
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));

    List<Vec2I> swapPositions;
    auto aimPosition = itemOwner->get().aim_position();
    if (!aimPosition)
        return std::unexpected(std::move(aimPosition.error()));
    for (auto const& pos : tile_area_(radius, *aimPosition)) {
        auto connectable = itemWorld->get().is_tile_connectable(pos, layer, true);
        if (!connectable)
            return std::unexpected(std::move(connectable.error()));
        if (!*connectable)
            continue;
        if (itemWorld->get().is_tile_protected(pos))
            continue;
        if (itemWorld->get().material(pos, layer) == material_id())
            continue;
        swapPositions.push_back(pos);
    }

    if (swapPositions.empty())
        return 0;
    if (swapPositions.size() > count())
        swapPositions.resize(count());

    TileDamage damage;
    damage.type = TileDamageType::Beamish;
    auto defaultDamage = beamAxe.instance_value("primaryAbility.tileDamage", 1.0f);
    if (!defaultDamage)
        return std::unexpected(std::move(defaultDamage.error()));
    auto amount = beamAxe.instance_value("tileDamage", *defaultDamage).and_then(&Json::as<float>);
    if (!amount)
        return std::unexpected(std::move(amount.error()));
    damage.amount = *amount;
    auto defaultHarvest = beamAxe.instance_value("primaryAbility.harvestLevel", 1);
    if (!defaultHarvest)
        return std::unexpected(std::move(defaultHarvest.error()));
    auto harvest =
        beamAxe.instance_value("harvestLevel", *defaultHarvest).and_then(&Json::as<std::uint64_t>);
    if (!harvest)
        return std::unexpected(std::move(harvest.error()));
    damage.harvestLevel = *harvest;

    auto materialDatabase = root().content().get<MaterialDatabase>();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));
    auto canPlaceInLayer = (*materialDatabase)->can_place_in_layer(material_id(), layer);
    if (!canPlaceInLayer)
        return std::unexpected(std::move(canPlaceInLayer.error()));
    if (!*canPlaceInLayer)
        return 0;

    auto clientWorld = as_ref<WorldClient>(itemWorld->get());
    auto rules =
        clientWorld ? clientWorld->get().net_compatibility_rules() : NetCompatibilityRules{};
    bool const canReplace = rules.supports_tile_replacement();
    bool const serverAppliesDamage = rules.supports_tile_replacement_damage();

    TileModificationList toSwap;
    List<Vec2I> willDamage;
    for (auto const& pos : swapPositions) {
        bool damageOnly = !canReplace;
        if (canReplace) {
            auto destroys = itemWorld->get().damage_would_destroy(pos, layer, damage);
            if (!destroys)
                return std::unexpected(std::move(destroys.error()));
            damageOnly = !*destroys;
            if (!damageOnly) {
                auto const mod = itemWorld->get().mod(pos, layer);
                if (is_real_mod(mod)) {
                    auto breaksWithTile = (*materialDatabase)->mod_breaks_with_tile(mod);
                    if (!breaksWithTile)
                        return std::unexpected(std::move(breaksWithTile.error()));
                    damageOnly = !*breaksWithTile;
                }
            }
        }
        if (damageOnly)
            willDamage.push_back(pos);
        if (!canReplace || (!serverAppliesDamage && damageOnly))
            continue;

        if (!placementHue) {
            auto prepared = prepare_placement_hue_(placementHue, itemWorld->get());
            if (!prepared)
                return std::unexpected(std::move(prepared.error()));
        }
        auto hue = placement_hue_at_(*placementHue, pos);
        if (!hue)
            return std::unexpected(std::move(hue.error()));
        toSwap.emplace_back(pos, PlaceMaterial{.layer = layer,
                                               .material = material_id(),
                                               .materialHueShift = *hue,
                                               .collisionOverride = collisionOverride_});
    }

    std::size_t success = 0;
    if (!toSwap.empty()) {
        auto failed = clientWorld
                          ? clientWorld->get().replace_tiles(toSwap, damage, serverAppliesDamage,
                                                             player->get().entity_id(), *this)
                          : itemWorld->get().replace_tiles(toSwap, damage, serverAppliesDamage);
        if (!failed)
            return std::unexpected(std::move(failed.error()));
        success = toSwap.size() - failed->size();
        if (success)
            consume(success);
    }

    // Before v4 there is no swap request; v4–6 can swap but cannot apply damage.
    // Neither an explicit rejection nor an unplaced damage-only edit warrants a second hit.
    if (!serverAppliesDamage && !willDamage.empty()) {
        auto damaged = itemWorld->get().damage_tiles(willDamage, layer, itemOwner->get().position(),
                                                     damage, itemOwner->get().entity_id());
        if (!damaged)
            return std::unexpected(std::move(damaged.error()));
    }

    if (willDamage.empty())
        return success;

    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    String blockSound;

    for (auto pos : willDamage) {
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
        for (auto pos : willDamage) {
            auto sound = (*materialDatabase)
                             ->footstep_sound(itemWorld->get().material(pos, layer),
                                              itemWorld->get().mod(pos, layer));
            if (!sound)
                return std::unexpected(std::move(sound.error()));
            blockSound = std::move(*sound);
            if (!blockSound.empty()) {
                auto defaultSound = (*assets)
                                        ->json("/client.config:defaultFootstepSound")
                                        .and_then(&Json::as<String>);
                if (!defaultSound)
                    return std::unexpected(std::move(defaultSound.error()));
                if (blockSound != *defaultSound)
                    break;
            }
        }
    }

    auto blockVolume = (*assets)->json("/sfx.config:miningBlockVolume").and_then(&Json::as<float>);
    if (!blockVolume)
        return std::unexpected(std::move(blockVolume.error()));
    auto played = itemOwner->get().add_sound(blockSound, *blockVolume);
    if (!played)
        return std::unexpected(std::move(played.error()));
    auto strikeSounds = beamAxe.instance_value("strikeSounds");
    if (!strikeSounds)
        return std::unexpected(std::move(strikeSounds.error()));
    if (!strikeSounds->is_null()) {
        auto sounds = strikeSounds->as<StringList>();
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        auto soundResult = root().random().sample_value(*sounds);
        if (!soundResult)
            return std::unexpected(std::move(soundResult.error()));
        auto sound = std::move(*soundResult);
        auto toolVolume =
            (*assets)->json("/sfx.config:miningToolVolume").and_then(&Json::as<float>);
        if (!toolVolume)
            return std::unexpected(std::move(toolVolume.error()));
        auto played = itemOwner->get().add_sound(sound, *toolVolume);
        if (!played)
            return std::unexpected(std::move(played.error()));
    }

    if (auto item = as_ref<FireableItem>(beamAxe))
        set_fire_timer(item->get().windup_time() + item->get().cooldown_time());

    return success;
}

MaterialId MaterialItem::material_id() const {
    return material_;
}

std::expected<std::reference_wrapper<List<Drawable> const>, StarException>
MaterialItem::generated_preview(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
                                Vec2I position) const {
    auto binding = root().content().pin();
    auto const previewPosition = tileDrawer ? std::optional(position) : std::nullopt;
    // Publication numbers are local to a Root. A foreign drawer's result can
    // still be borrowed, but the item's publication cannot validate its inputs.
    auto const publication = root().assets_generation();
    bool const local = !tileDrawer || tileDrawer->get().uses_root(root());
    if (!generatedPreviewCache_ || !local || generatedPreviewCache_->publication != publication ||
        generatedPreviewCache_->position != previewPosition) {
        if (tileDrawer) {
            auto database = root().content().get<MaterialDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto collision = (*database)->material_collision_kind(material_);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            bool const isBlock = BLOCK_COLLISION_SET.contains(*collision);
            auto drawables =
                tileDrawer->get().material_preview(material_, materialHueShift_, isBlock, position);
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            auto metadata = root().content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto boundBox = Drawable::bound_box_all(**metadata, *drawables, true);
            if (!boundBox)
                return std::unexpected(std::move(boundBox.error()));
            if (!boundBox->is_empty())
                Drawable::translate_all(*drawables, -boundBox->center());

            generatedPreviewCache_.emplace(previewPosition, std::move(*drawables),
                                           local ? std::optional(publication) : std::nullopt);
        } else {
            auto icons = icon_drawables();
            if (!icons)
                return std::unexpected(std::move(icons.error()));
            generatedPreviewCache_.emplace(previewPosition, std::move(*icons), publication);
        }
    }
    return std::cref(generatedPreviewCache_->drawables);
}

std::expected<void, StarException> MaterialItem::update_properties_from_player_(Player& player) {
    auto blockRadius = player.get_secret_property(BLOCK_RADIUS_PROPERTY_KEY);
    if (!blockRadius)
        return std::unexpected(std::move(blockRadius.error()));
    if (blockRadius->is_type(Json::Type::Float)) {
        auto value = blockRadius->as<float>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        blockRadius_ = *value;
    }
    auto altRadius = player.get_secret_property(ALT_BLOCK_RADIUS_PROPERTY_KEY);
    if (!altRadius)
        return std::unexpected(std::move(altRadius.error()));
    if (altRadius->is_type(Json::Type::Float)) {
        auto value = altRadius->as<float>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        altBlockRadius_ = *value;
    }
    auto collision = player.get_secret_property(COLLISION_OVERRIDE_PROPERTY_KEY);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    if (collision->is_type(Json::Type::String)) {
        auto name = collision->as<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto value = maybe_enum_value<TILE_COLLISION_OVERRIDE_NAMES>(*name);
        if (!value)
            return std::unexpected(std::move(value.error()));
        collisionOverride_ = value->value_or(TileCollisionOverride::None);
    }
    auto blockSwap = player.get_secret_property(BLOCK_SWAP_PROPERTY_KEY);
    if (!blockSwap)
        return std::unexpected(std::move(blockSwap.error()));
    if (blockSwap->is_type(Json::Type::Bool)) {
        auto value = blockSwap->as<bool>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        blockSwap_ = *value;
    }
    return {};
}

float MaterialItem::calc_radius_(bool shifting) const {
    if (!multiplace_enabled())
        return 1;
    else
        return !shifting ? blockRadius_ : altBlockRadius_;
}

List<Vec2I> const& MaterialItem::tile_area_(float radius, Vec2F const& position) const {
    auto origin = square_tile_area_brush_origin(radius, position);
    if (lastTileAreaOriginCache_ != origin || lastTileAreaRadiusCache_ != radius) {
        fill_square_tile_area_brush(tileAreasCache_, radius, origin);
        lastTileAreaOriginCache_ = origin;
        lastTileAreaRadiusCache_ = radius;
    }
    return tileAreasCache_;
}

MaterialHue MaterialItem::material_hue_shift() const {
    return materialHueShift_;
}

std::expected<bool, StarException> MaterialItem::can_place(bool shifting) const {
    if (initialized()) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        if (!itemWorld->get().has_world_permission(WorldPermissionType::Build))
            return false;
        MaterialId material = material_id();
        float radius = calc_radius_(shifting);
        auto aimPosition = itemOwner->get().aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        auto const& positions = tile_area_(radius, *aimPosition);
        if (positions.empty())
            return false;
        std::optional<PlacementHue> placementHue;
        auto prepared = prepare_placement_hue_(placementHue, itemWorld->get());
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        for (auto const& pos : positions) {
            auto hue = placement_hue_at_(*placementHue, pos);
            if (!hue)
                return std::unexpected(std::move(hue.error()));
            auto foreground =
                itemWorld->get().can_modify_tile(pos,
                                                 PlaceMaterial{.layer = TileLayer::Foreground,
                                                               .material = material,
                                                               .materialHueShift = *hue},
                                                 false);
            if (!foreground)
                return std::unexpected(std::move(foreground.error()));
            if (*foreground)
                return true;
            auto background =
                itemWorld->get().can_modify_tile(pos,
                                                 PlaceMaterial{.layer = TileLayer::Background,
                                                               .material = material,
                                                               .materialHueShift = *hue},
                                                 false);
            if (!background)
                return std::unexpected(std::move(background.error()));
            if (*background)
                return true;
        }
    }
    return false;
}

bool MaterialItem::multiplace_enabled() const {
    return multiplace_ && count() > 1;
}

float& MaterialItem::block_radius() {
    return blockRadius_;
}

float& MaterialItem::alt_block_radius() {
    return altBlockRadius_;
}

TileCollisionOverride& MaterialItem::collision_override() {
    return collisionOverride_;
}

std::expected<List<PreviewTile>, StarException> MaterialItem::preview_tiles(bool shifting) const {
    List<PreviewTile> result;
    if (initialized()) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        if (!itemWorld->get().has_world_permission(WorldPermissionType::Build))
            return result;
        Vec3B light = itemOwner->get().favorite_color().to_rgb();
        auto material = material_id();
        auto color = DEFAULT_MATERIAL_COLOR_VARIANT;
        std::size_t placeableCount = 0;
        auto aimPosition = itemOwner->get().aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        auto const& positions = tile_area_(calc_radius_(shifting), *aimPosition);
        if (positions.empty())
            return result;
        std::optional<PlacementHue> placementHue;
        auto prepared = prepare_placement_hue_(placementHue, itemWorld->get());
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        for (auto const& pos : positions) {
            auto hue = placement_hue_at_(*placementHue, pos);
            if (!hue)
                return std::unexpected(std::move(hue.error()));
            if (placeableCount >= count())
                break;
            auto foreground =
                itemWorld->get().can_modify_tile(pos,
                                                 PlaceMaterial{.layer = TileLayer::Foreground,
                                                               .material = material,
                                                               .materialHueShift = *hue},
                                                 false);
            if (!foreground)
                return std::unexpected(std::move(foreground.error()));
            if (*foreground) {
                result.push_back({pos, true, material, *hue, true});
                ++placeableCount;
            } else {
                bool backPlaceable = false;
                if (two_handed()) {
                    auto background =
                        itemWorld->get().can_modify_tile(pos,
                                                         PlaceMaterial{.layer =
                                                                           TileLayer::Background,
                                                                       .material = material,
                                                                       .materialHueShift = *hue},
                                                         false);
                    if (!background)
                        return std::unexpected(std::move(background.error()));
                    backPlaceable = *background;
                }
                if (backPlaceable) {
                    result.push_back({pos, true, material, *hue, true, light, true, color});
                    ++placeableCount;
                } else {
                    result.push_back({pos, true, material, *hue, true});
                }
            }
        }
    }
    return result;
}

std::expected<void, StarException>
MaterialItem::prepare_placement_hue_(std::optional<PlacementHue>& placementHue,
                                     World const& world) const {
    auto hue = instance_value("materialHueShift");
    if (!hue)
        return std::unexpected(std::move(hue.error()));
    if (!hue->is_null()) {
        auto explicitHue = hue->as<float>().and_then(material_hue_from_degrees);
        if (!explicitHue)
            return std::unexpected(std::move(explicitHue.error()));
        placementHue.emplace(*explicitHue);
    } else if (auto worldClient = as_ref<WorldClient>(world)) {
        placementHue.emplace(worldClient->get().current_template());
    } else {
        placementHue.emplace(material_hue_shift());
    }
    return {};
}

std::expected<MaterialHue, StarException>
MaterialItem::placement_hue_at_(PlacementHue const& placementHue, Vec2I const& position) const {
    if (std::holds_alternative<MaterialHue>(placementHue))
        return std::get<MaterialHue>(placementHue);
    auto const& worldTemplate = *std::get<std::shared_ptr<WorldTemplate const>>(placementHue);
    auto biomeIndex = worldTemplate.block_biome_index(position[0], position[1]);
    if (!biomeIndex)
        return std::unexpected(std::move(biomeIndex.error()));
    return worldTemplate.biome_material_hue_shift(*biomeIndex, material_);
}

}  // namespace Star
