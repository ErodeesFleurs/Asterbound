module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.json_schema;
import star.id_map;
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
import star.bi_map;
import star.color;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.game_types;
import star.liquid_types;
import star.material_types;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;

import star.item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.item_descriptor;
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
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.status_effect_item;
import star.lua_components;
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
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

export module star.liquid_item;
import star.liquids_database;
import star.world_client;

export namespace Star {

class LiquidItem : public Item, public FireableItem, public PreviewTileTool, public BeamItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LiquidItem, Item, FireableItem, PreviewTileTool, BeamItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LiquidItem>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<LiquidItem>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& settings);
    ~LiquidItem() override = default;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    [[nodiscard]]
    std::expected<bool, StarException> beam_can_place() const override;

    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;

    LiquidId liquid_id() const;
    float liquid_quantity() const;

    [[nodiscard]]
    std::expected<List<PreviewTile>, StarException> preview_tiles(bool shifting) const override;

    [[nodiscard]]
    std::expected<bool, StarException> can_place(bool shifting) const;
    [[nodiscard]]
    std::expected<bool, StarException> can_place_at_tile(Vec2I pos) const;
    bool multiplace_enabled() const;
private:
    explicit LiquidItem(Root& root) : Item(root), BeamItem(root) {}
    LiquidId liquidId_;
    float quantity_;

    float blockRadius_;
    float altBlockRadius_;
    bool shifting_;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<LiquidItem>, StarException>
LiquidItem::create(Root& root, Json const& config, String const& directory, Json const& settings) {
    auto item = std::shared_ptr<LiquidItem>(new LiquidItem(root));
    if (auto initialized = item->initialize(config, directory, settings); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto fireable = item->initialize_fireable(config); !fireable)
        return std::unexpected(std::move(fireable.error()));
    if (auto beam = item->initialize_beam(config); !beam)
        return std::unexpected(std::move(beam.error()));
    auto database = root.content().get<LiquidsDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    struct Placement {
        LiquidId id;
        bool twoHanded;
    };
    using namespace json_fields;
    constexpr auto SPEC =
        json_read_schema(read_required("liquid", &Placement::id,
                                       [](Json const& value, LiquidsDatabase const& liquids) {
                                           return value.as<String>().and_then(
                                               [&](String const& name) {
                                                   return liquids.liquid_id(name);
                                               });
                                       }),
                         read_defaulted("twoHanded", &Placement::twoHanded, true));
    Placement placement;
    if (auto read = SPEC.read_into(config, placement, **database); !read)
        return std::unexpected(std::move(read.error()));
    item->liquidId_ = placement.id;
    item->set_two_handed(placement.twoHanded);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto quantity = load_liquid_bucket_size(**assets);
    if (!quantity)
        return std::unexpected(std::move(quantity.error()));
    item->quantity_ = *quantity;
    auto cooldown =
        (*assets)->json_as<float>("/items/defaultParameters.config:liquidItems.cooldown");
    if (!cooldown)
        return std::unexpected(std::move(cooldown.error()));
    item->set_cooldown_time(*cooldown);
    auto radius = (*assets)->json_as<float>("/items/defaultParameters.config:blockRadius");
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    item->blockRadius_ = *radius;
    auto altRadius = (*assets)->json_as<float>("/items/defaultParameters.config:altBlockRadius");
    if (!altRadius)
        return std::unexpected(std::move(altRadius.error()));
    item->altBlockRadius_ = *altRadius;
    item->shifting_ = false;
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> LiquidItem::clone() const {
    return std::make_shared<LiquidItem>(*this);
}

std::expected<void, StarException> LiquidItem::init(ToolUserEntity& owner, ToolHand hand) {
    if (auto initialized = FireableItem::init(owner, hand); !initialized)
        return initialized;
    return BeamItem::init(owner, hand);
}

std::expected<void, StarException> LiquidItem::update(float dt, FireMode fireMode, bool shifting,
                                                      HashSet<MoveControlType> const& moves) {
    if (auto fireable = FireableItem::update(dt, fireMode, shifting, moves); !fireable)
        return fireable;
    if (shifting || !multiplace_enabled())
        set_end(BeamItem::EndType::Tile);
    else
        set_end(BeamItem::EndType::TileGroup);
    shifting_ = shifting;
    return BeamItem::update(dt, fireMode, shifting, moves);
}

std::expected<bool, StarException> LiquidItem::beam_can_place() const {
    return can_place(shifting_);
}

std::expected<void, StarException> LiquidItem::fire(FireMode mode, bool shifting,
                                                    bool edgeTriggered) {
    if (!initialized() || !ready())
        return {};
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    if (!itemWorld->get().has_world_permission(WorldPermissionType::Build))
        return {};
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto range = itemOwner->get().in_tool_range();
    if (!range)
        return std::unexpected(std::move(range.error()));
    if (!*range)
        return {};
    PlaceLiquid placeLiquid{.liquid = liquid_id(), .liquidLevel = liquid_quantity()};
    TileModificationList modifications;
    float radius = shifting ? altBlockRadius_ : blockRadius_;
    if (!multiplace_enabled())
        radius = 1;
    auto aimPosition = itemOwner->get().aim_position();
    if (!aimPosition)
        return std::unexpected(std::move(aimPosition.error()));
    for (auto pos : tile_area_brush(radius, *aimPosition, true)) {
        auto placeable = can_place_at_tile(pos);
        if (!placeable)
            return std::unexpected(std::move(placeable.error()));
        if (*placeable)
            modifications.push_back({pos, placeLiquid});
    }
    // Cap the batch before submitting or consuming.
    if (modifications.size() > count())
        modifications.resize(count());
    auto clientWorld = as_ref<WorldClient>(itemWorld->get());
    auto failed =
        clientWorld
            ? clientWorld->get().apply_tile_modifications(modifications, false,
                                                          itemOwner->get().entity_id(), *this)
            : itemWorld->get().apply_tile_modifications(modifications, false);
    if (!failed)
        return std::unexpected(std::move(failed.error()));
    if (failed->size() < modifications.size()) {
        consume(modifications.size() - failed->size());
        if (auto fired = FireableItem::fire(mode, shifting, edgeTriggered); !fired)
            return fired;
    }
    return {};
}

LiquidId LiquidItem::liquid_id() const {
    return liquidId_;
}

float LiquidItem::liquid_quantity() const {
    return quantity_;
}

std::expected<List<PreviewTile>, StarException> LiquidItem::preview_tiles(bool shifting) const {
    List<PreviewTile> result;
    if (initialized()) {
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        if (!itemWorld->get().has_world_permission(WorldPermissionType::Build))
            return result;
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto liquid = liquid_id();
        float radius = shifting ? altBlockRadius_ : blockRadius_;
        if (!multiplace_enabled())
            radius = 1;
        std::size_t c = 0;
        auto aimPosition = itemOwner->get().aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        for (auto pos : tile_area_brush(radius, *aimPosition, true)) {
            if (c >= count())
                break;
            auto placeable = can_place_at_tile(pos);
            if (!placeable)
                return std::unexpected(std::move(placeable.error()));
            if (*placeable)
                c++;
            result.push_back({pos, liquid});
        }
    }
    return result;
}

std::expected<bool, StarException> LiquidItem::can_place(bool shifting) const {
    if (initialized()) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        float radius = shifting ? altBlockRadius_ : blockRadius_;
        if (!multiplace_enabled())
            radius = 1;
        auto aimPosition = itemOwner->get().aim_position();
        if (!aimPosition)
            return std::unexpected(std::move(aimPosition.error()));
        for (auto pos : tile_area_brush(radius, *aimPosition, true)) {
            auto placeable = can_place_at_tile(pos);
            if (!placeable)
                return placeable;
            if (*placeable)
                return true;
        }
    }
    return false;
}

std::expected<bool, StarException> LiquidItem::can_place_at_tile(Vec2I pos) const {
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    if (itemWorld->get().is_tile_protected(pos))
        return false;
    auto bgTileMaterial = itemWorld->get().material(pos, TileLayer::Background);
    if (bgTileMaterial != EMPTY_MATERIAL_ID) {
        auto fgTileMaterial = itemWorld->get().material(pos, TileLayer::Foreground);
        if (fgTileMaterial == EMPTY_MATERIAL_ID) {
            auto tileLiquid = itemWorld->get().liquid_level(pos).liquid;
            if (tileLiquid == EMPTY_LIQUID_ID || tileLiquid == liquid_id())
                return true;
        }
    }
    return false;
}

bool LiquidItem::multiplace_enabled() const {
    return (count() > 1);
}

}  // namespace Star
