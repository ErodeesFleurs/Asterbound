module;
import std;
import star.type_identity;
import star.json;
import star.json_codec;
import star.json_extra;
import star.random;
import star.id_map;
import star.list;
import star.bi_map;
import star.data_stream;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.a_star;
import star.audio;
import star.thread;
import star.map;
import star.set;
import star.vector;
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
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;

import star.collision_block;
import star.item_descriptor;
import star.item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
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
import star.swingable_item;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;

import star.light_source;
import star.entity_rendering;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;

export module star.tilling_tool;
import star.material_database;
import star.tools;

export namespace Star {

class TillingTool : public Item, public SwingableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TillingTool, Item, SwingableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TillingTool>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<TillingTool>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;
    // In pixels, offset from image center
    Vec2F hand_position() const override;
    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;
    [[nodiscard]]
    std::expected<float, StarException> get_angle(float aimAngle) override;
private:
    explicit TillingTool(Root& root) : Item(root) {}
    HarvestToolAnimation animation_;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<TillingTool>, StarException>
TillingTool::create(Root& root, Json const& config, String const& directory,
                    Json const& parameters) {
    auto item = std::shared_ptr<TillingTool>(new TillingTool(root));
    if (auto initialized = item->initialize(config, directory, parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto swingable = item->initialize_swingable(config); !swingable)
        return std::unexpected(std::move(swingable.error()));
    if (auto result = item->animation_.initialize(root, *item, directory); !result)
        return std::unexpected(std::move(result.error()));
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> TillingTool::clone() const {
    return std::make_shared<TillingTool>(*this);
}

std::expected<List<Drawable>, StarException> TillingTool::drawables() const {
    return animation_.drawables(root(), hand_position());
}

Vec2F TillingTool::hand_position() const {
    return animation_.handPosition;
}

std::expected<void, StarException> TillingTool::fire(FireMode mode, bool shifting,
                                                     bool edgeTriggered) {
    if (!ready())
        return {};
    auto strikeSoundResult = root().random().sample_value(animation_.strikeSounds);
    if (!strikeSoundResult)
        return std::unexpected(std::move(strikeSoundResult.error()));
    auto strikeSound = std::move(*strikeSoundResult);
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    if (!itemWorld->get().has_world_permission(WorldPermissionType::Build))
        return {};
    auto database = root().content().get<MaterialDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto aimPosition = itemOwner->get().aim_position();
    if (!aimPosition)
        return std::unexpected(std::move(aimPosition.error()));
    Vec2I pos(aimPosition->floor());
    if (itemWorld->get().material(pos + Vec2I(0, 1), TileLayer::Foreground) != EMPTY_MATERIAL_ID)
        return {};
    bool used = false;
    for (auto layer : {TileLayer::Foreground, TileLayer::Background}) {
        if (itemWorld->get().material(pos, layer) == EMPTY_MATERIAL_ID)
            pos = pos - Vec2I(0, 1);
        if (layer == TileLayer::Background &&
            itemWorld->get().material(pos + Vec2I(0, 1), TileLayer::Background) !=
                EMPTY_MATERIAL_ID)
            continue;
        bool inRange = itemOwner->get().is_admin();
        if (!inRange) {
            auto range = itemOwner->get().in_tool_range();
            if (!range)
                return std::unexpected(std::move(range.error()));
            inRange = *range;
        }
        if (inRange) {
            auto currentMod = itemWorld->get().mod(pos, layer);
            auto material = itemWorld->get().material(pos, layer);
            auto tilledMod = (*database)->tilled_mod_for(material);
            if (!tilledMod)
                return std::unexpected(std::move(tilledMod.error()));
            if (*tilledMod != NO_MOD_ID && currentMod == NO_MOD_ID) {
                auto modified = itemWorld->get().modify_tile(pos,
                                                             PlaceMod{.layer = layer,
                                                                      .mod = *tilledMod,
                                                                      .modHueShift = MaterialHue()},
                                                             true);
                if (!modified)
                    return std::unexpected(std::move(modified.error()));
                if (*modified)
                    used = true;
            } else if (currentMod != *tilledMod) {
                auto damageResult =
                    itemWorld->get().damage_tile(pos, layer, itemOwner->get().position(),
                                                 {TileDamageType::Tilling, 1.0f});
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
                    strikeSound = std::move(*ding);
                }
            }
        }
    }
    if (used) {
        if (auto sound = itemOwner->get().add_sound(strikeSound, animation_.volume); !sound)
            return sound;
        return SwingableItem::fire(mode, shifting, edgeTriggered);
    }
    return {};
}

std::expected<void, StarException> TillingTool::update(float dt, FireMode fireMode, bool shifting,
                                                       HashSet<MoveControlType> const& moves) {
    if (auto updated = SwingableItem::update(dt, fireMode, shifting, moves); !updated)
        return updated;

    animation_.update(dt, !ready() && !cooling_down());
    return {};
}

std::expected<float, StarException> TillingTool::get_angle(float aimAngle) {
    if (!ready() && !cooling_down())
        return SwingableItem::get_angle(aimAngle);
    return aimAngle;
}

}  // namespace Star
