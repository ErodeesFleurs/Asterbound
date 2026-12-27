module;
import std;
import star.format;
import star.fault_isolation;
import star.type_identity;
import star.json;
import star.json_codec;
import star.json_extra;
import star.math_common;
import star.id_map;
import star.game_types;
import star.casting;
import star.data_stream;
import star.strong_typedef;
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
import star.random;
import star.set;
import star.string;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.periodic_function;
import star.audio;
import star.map;

import star.drawable;
import star.item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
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
import star.status_effect_item;
import star.lua_components;
import star.fireable_item;
import star.swingable_item;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.lua_actor_movement_component;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.entity_rendering_types;
import star.stat_collection;
import star.status_effect_database;
import star.status_controller;

export module star.consumable_item;

export namespace Star {

class ConsumableItem : public Item, public SwingableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ConsumableItem, Item, SwingableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ConsumableItem>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<ConsumableItem>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& data);

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;

    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;
    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;
    [[nodiscard]]
    std::expected<void, StarException> fire_triggered() override;
    [[nodiscard]]
    std::expected<void, StarException> uninit() override;
private:
    explicit ConsumableItem(Root& root) : Item(root) {}
    [[nodiscard]]
    std::expected<bool, StarException> can_use_() const;

    [[nodiscard]]
    std::expected<void, StarException> trigger_effects_();
    [[nodiscard]]
    std::expected<void, StarException> maybe_consume_();

    StringSet blockingEffects_;
    std::optional<float> foodValue_;
    StringSet emitters_;
    String emote_;
    bool consuming_;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<ConsumableItem>, StarException>
ConsumableItem::create(Root& root, Json const& config, String const& directory, Json const& data) {
    auto item = std::shared_ptr<ConsumableItem>(new ConsumableItem(root));
    auto initialized = item->initialize(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto swingable = item->initialize_swingable(config);
    if (!swingable)
        return std::unexpected(std::move(swingable.error()));
    item->set_windup_time(0);
    item->set_cooldown_time(0.25f);
    item->requireEdgeTrigger = true;
    auto start = config.get<float>("swingStart", -60);
    if (!start)
        return std::unexpected(std::move(start.error()));
    item->swingStart = *start * std::numbers::pi / 180;
    auto finish = config.get<float>("swingFinish", 40);
    if (!finish)
        return std::unexpected(std::move(finish.error()));
    item->swingFinish = *finish * std::numbers::pi / 180;
    auto aim = config.get<float>("swingAimFactor", 0.2f);
    if (!aim)
        return std::unexpected(std::move(aim.error()));
    item->swingAimFactor = *aim;
    auto blocking =
        item->instance_value("blockingEffects", JsonArray()).and_then(json_decode<StringSet>);
    if (!blocking)
        return std::unexpected(std::move(blocking.error()));
    item->blockingEffects_ = std::move(*blocking);
    auto food = item->instance_value("foodValue");
    if (!food)
        return std::unexpected(std::move(food.error()));
    if (*food) {
        auto foodValue = food->as<float>();
        if (!foodValue)
            return std::unexpected(std::move(foodValue.error()));
        item->foodValue_ = *foodValue;
        item->blockingEffects_.add("wellfed");
    }
    auto emitters =
        item->instance_value("emitters", JsonArray{"eating"}).and_then(json_decode<StringSet>);
    if (!emitters)
        return std::unexpected(std::move(emitters.error()));
    item->emitters_ = std::move(*emitters);
    auto emote = item->instance_value("emote", "eat").and_then(&Json::as<String>);
    if (!emote)
        return std::unexpected(std::move(emote.error()));
    item->emote_ = std::move(*emote);
    item->consuming_ = false;
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> ConsumableItem::clone() const {
    return std::make_shared<ConsumableItem>(*this);
}

std::expected<List<Drawable>, StarException> ConsumableItem::drawables() const {
    auto drawables = icon_drawables();
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    Drawable::scale_all(*drawables, 1.0f / TILE_PIXELS);
    Drawable::translate_all(*drawables, -hand_position() / TILE_PIXELS);
    return drawables;
}

std::expected<void, StarException> ConsumableItem::update(float dt, FireMode fireMode,
                                                          bool shifting,
                                                          HashSet<MoveControlType> const& moves) {
    auto updated = SwingableItem::update(dt, fireMode, shifting, moves);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    auto mode = entity_mode();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    if (*mode == EntityMode::Master) {
        if (consuming_) {
            auto itemOwner = owner();
            if (!itemOwner)
                return std::unexpected(std::move(itemOwner.error()));
            auto emitted = itemOwner->get().add_effect_emitters(emitters_);
            if (!emitted)
                return std::unexpected(std::move(emitted.error()));
        }
        if (ready())
            return maybe_consume_();
    }
    return {};
}

std::expected<void, StarException> ConsumableItem::fire(FireMode mode, bool shifting,
                                                        bool edgeTriggered) {
    auto usable = can_use_();
    if (!usable)
        return std::unexpected(std::move(usable.error()));
    if (*usable)
        return FireableItem::fire(mode, shifting, edgeTriggered);
    return {};
}

std::expected<void, StarException> ConsumableItem::fire_triggered() {
    auto usable = can_use_();
    if (!usable)
        return std::unexpected(std::move(usable.error()));
    if (*usable) {
        auto triggered = trigger_effects_();
        if (!triggered)
            return std::unexpected(std::move(triggered.error()));
        if (consuming_)
            return FireableItem::fire_triggered();
    }
    return {};
}

std::expected<void, StarException> ConsumableItem::uninit() {
    auto consumed = maybe_consume_();
    if (!consumed)
        return std::unexpected(std::move(consumed.error()));
    return FireableItem::uninit();
}

std::expected<bool, StarException> ConsumableItem::can_use_() const {
    if (!count() || consuming_)
        return false;
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    return !itemOwner->get().status_controller().any_unique_status_effect_active(blockingEffects_);
}

std::expected<void, StarException> ConsumableItem::trigger_effects_() {
    // Only decoding is reversible. Applying even one effect can run scripts.
    auto reject = [&](StarException error) -> std::expected<void, StarException> {
        if (!recoverable_content_error(error))
            return std::unexpected(std::move(error));
        return root().logger().warn_exception(Star::format("Rejected effects for '{}'", name()),
                                              ExceptionDiagnostic(error));
    };
    auto options = instance_value("effects", JsonArray()).and_then(&Json::as<JsonArray>);
    if (!options)
        return reject(std::move(options.error()));
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    if (options->size()) {
        auto selected = root().random().sample_ref(*options);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        auto option = selected->get().as<JsonArray>();
        if (!option)
            return reject(std::move(option.error()));
        List<EphemeralStatusEffect> effects;
        for (auto const& value : *option) {
            auto effect = json_to_ephemeral_status_effect(value);
            if (!effect)
                return reject(std::move(effect.error()));
            effects.push_back(std::move(*effect));
        }
        auto added = itemOwner->get().status_controller().add_ephemeral_effects(effects);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    if (foodValue_) {
        itemOwner->get().status_controller().give_resource("food", *foodValue_);
        auto percentage = itemOwner->get().status_controller().resource_percentage("food");
        if (!percentage)
            return std::unexpected(std::move(percentage.error()));
        if (*percentage == 1.0f) {
            auto added = itemOwner->get().status_controller().add_ephemeral_effect(
                EphemeralStatusEffect{.uniqueEffect = UniqueStatusEffect("wellfed"),
                                      .duration = {}});
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }
    if (!emote_.empty()) {
        auto emote = itemOwner->get().request_emote(emote_);
        if (!emote)
            return std::unexpected(std::move(emote.error()));
    }
    consuming_ = true;
    return {};
}

std::expected<void, StarException> ConsumableItem::maybe_consume_() {
    if (consuming_) {
        consuming_ = false;
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto sent =
            itemWorld->get().send_entity_message(itemOwner->get().entity_id(), "recordEvent",
                                                 {"useItem", JsonObject{{"itemType", name()}}});
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        if (count())
            set_count(count() - 1);
        else
            set_count(0);
    }
    return {};
}

}  // namespace Star
