module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.json_extra;
import star.math_common;
import star.id_map;
import star.strong_typedef;
import star.data_stream;
import star.string;
import star.casting;
import star.vector;
import star.game_types;
import star.bi_map;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.rpc_promise;
import star.a_star;
import std;
import star.set;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;

import star.item;
import star.status_types;
import star.status_effect_item;
import star.effect_source_item;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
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
import star.activatable_item;
import star.drawable;
import star.pointable_item;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;

export module star.instrument_item;

export namespace Star {

class InstrumentItem : public Item,
                       public StatusEffectItem,
                       public EffectSourceItem,
                       public ToolUserItem,
                       public ActivatableItem,
                       public PointableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<InstrumentItem, Item, StatusEffectItem, EffectSourceItem, ToolUserItem,
                      ActivatableItem, PointableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<InstrumentItem>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<InstrumentItem>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& data);

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<PersistentStatusEffect>, StarException> status_effects() const override;
    [[nodiscard]]
    std::expected<StringSet, StarException> effect_sources() const override;

    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    [[nodiscard]]
    std::expected<bool, StarException> active() const override;
    void set_active(bool active) override;
    bool usable() const override;
    [[nodiscard]]
    std::expected<void, StarException> activate() override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;
    [[nodiscard]]
    std::expected<float, StarException> get_angle(float angle) override;
private:
    explicit InstrumentItem(Root& root) : Item(root) {}
    List<PersistentStatusEffect> activeStatusEffects_;
    List<PersistentStatusEffect> inactiveStatusEffects_;
    StringSet activeEffectSources_;
    StringSet inactiveEffectSources_;
    List<Drawable> drawables_;
    List<Drawable> activeDrawables_;
    int activeCooldown_;

    float activeAngle_;
    String kind_;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<InstrumentItem>, StarException>
InstrumentItem::create(Root& root, Json const& config, String const& directory, Json const& data) {
    auto item = std::shared_ptr<InstrumentItem>(new InstrumentItem(root));
    auto initialized = item->initialize(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    item->activeCooldown_ = 0;
    auto metadata = root.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto image =
        item->instance_value("image").and_then([](Json const& value) { return value.to_string(); });
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto position = item->instance_value("handPosition", JsonArray{0, 0}).and_then(json_to_vec2f);
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto drawable = Drawable::make_image(**metadata, AssetPath::relative_to(directory, *image),
                                         1.0f / TILE_PIXELS, true, *position);
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    item->drawables_.push_back(std::move(*drawable));
    auto activeImage = item->instance_value("activeImage").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!activeImage)
        return std::unexpected(std::move(activeImage.error()));
    auto activePosition =
        item->instance_value("activeHandPosition", JsonArray{0, 0}).and_then(json_to_vec2f);
    if (!activePosition)
        return std::unexpected(std::move(activePosition.error()));
    auto activeDrawable =
        Drawable::make_image(**metadata, AssetPath::relative_to(directory, *activeImage),
                             1.0f / TILE_PIXELS, true, *activePosition);
    if (!activeDrawable)
        return std::unexpected(std::move(activeDrawable.error()));
    item->activeDrawables_.push_back(std::move(*activeDrawable));
    auto angle = item->instance_value("activeAngle").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!angle)
        return std::unexpected(std::move(angle.error()));
    item->activeAngle_ = (*angle / 180.0f) * std::numbers::pi;
    for (auto const& [key, target] :
         {std::pair{std::string_view("activeStatusEffects"), std::ref(item->activeStatusEffects_)},
          std::pair{std::string_view("inactiveStatusEffects"),
                    std::ref(item->inactiveStatusEffects_)}}) {
        auto effects = item->instance_value(key, JsonArray()).and_then([](Json const& value) {
            return value.to_array();
        });
        if (!effects)
            return std::unexpected(std::move(effects.error()));
        for (auto const& value : *effects) {
            auto effect = json_to_persistent_status_effect(value);
            if (!effect)
                return std::unexpected(std::move(effect.error()));
            target.get().push_back(std::move(*effect));
        }
    }
    auto activeSources =
        item->instance_value("activeEffectSources", JsonArray()).and_then(json_to_string_set);
    if (!activeSources)
        return std::unexpected(std::move(activeSources.error()));
    item->activeEffectSources_ = std::move(*activeSources);
    auto inactiveSources =
        item->instance_value("inactiveEffectSources", JsonArray()).and_then(json_to_string_set);
    if (!inactiveSources)
        return std::unexpected(std::move(inactiveSources.error()));
    item->inactiveEffectSources_ = std::move(*inactiveSources);
    auto kind =
        item->instance_value("kind").and_then([](Json const& value) { return value.to_string(); });
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    item->kind_ = std::move(*kind);
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> InstrumentItem::clone() const {
    return std::make_shared<InstrumentItem>(*this);
}

std::expected<List<PersistentStatusEffect>, StarException> InstrumentItem::status_effects() const {
    auto isActive = active();
    if (!isActive)
        return std::unexpected(std::move(isActive.error()));
    return *isActive ? activeStatusEffects_ : inactiveStatusEffects_;
}

std::expected<StringSet, StarException> InstrumentItem::effect_sources() const {
    auto isActive = active();
    if (!isActive)
        return std::unexpected(std::move(isActive.error()));
    return *isActive ? activeEffectSources_ : inactiveEffectSources_;
}

std::expected<void, StarException> InstrumentItem::update(float, FireMode, bool,
                                                          HashSet<MoveControlType> const&) {
    auto mode = entity_mode();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    if (*mode == EntityMode::Master) {
        auto isActive = active();
        if (!isActive)
            return std::unexpected(std::move(isActive.error()));
        if (*isActive) {
            activeCooldown_--;
            auto emitted = itemOwner->get().add_effect_emitters({"music"});
            if (!emitted)
                return std::unexpected(std::move(emitted.error()));
        }
    }
    return itemOwner->get().instrument_equipped(kind_);
}

std::expected<bool, StarException> InstrumentItem::active() const {
    if (!initialized())
        return false;
    if (activeCooldown_ > 0)
        return true;
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    return itemOwner->get().instrument_playing();
}

void InstrumentItem::set_active(bool active) {
    if (active)
        activeCooldown_ = 3;
    else
        activeCooldown_ = 0;
}

bool InstrumentItem::usable() const {
    return true;
}

std::expected<void, StarException> InstrumentItem::activate() {
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    return itemOwner->get().interact(InteractAction{InteractActionType::OpenSongbookInterface,
                                                    itemOwner->get().entity_id(),
                                                    {}});
}

std::expected<List<Drawable>, StarException> InstrumentItem::drawables() const {
    auto isActive = active();
    if (!isActive)
        return std::unexpected(std::move(isActive.error()));
    return *isActive ? activeDrawables_ : drawables_;
}

std::expected<float, StarException> InstrumentItem::get_angle(float angle) {
    auto isActive = active();
    if (!isActive)
        return std::unexpected(std::move(isActive.error()));
    return *isActive ? activeAngle_ : angle;
}

}  // namespace Star
