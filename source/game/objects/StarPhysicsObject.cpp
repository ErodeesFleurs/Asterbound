import star.format;
import star.output_proxy;
import star.json;
import star.json_extra;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.interpolation;
import star.lua_converters;
import star.random;
import star.periodic;
import star.periodic_function;
import star.set;
import star.color;
import star.lua;
import star.audio;
import star.thread;
import star.map;
import star.string;
import star.rect;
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
import std;

import star.lua_root;
import star.lua_components;
import star.lua_animation_component;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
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
import star.networked_animator;
import star.entity_rendering_types;
import star.entity_rendering;
import star.object;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.force_regions;
import star.physics_entity;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

import star.physics_object;
import star.object_database;

import star.algorithm;
namespace Star {

PhysicsObject::PhysicsObject(ConstructionKey, Root& root) : Entity(root), Object(root) {}

std::expected<std::shared_ptr<PhysicsObject>, StarException>
PhysicsObject::create(Root& rootContext, std::shared_ptr<ObjectConfig const> config,
                      Json const& parameters) {
    auto object = std::make_shared<PhysicsObject>(ConstructionKey{}, rootContext);
    auto operation1 = object->initialize(std::move(config), parameters);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    auto configForces = object->config_value("physicsForces", JsonObject());
    if (!configForces)
        return std::unexpected(std::move(configForces.error()));
    auto forces = configForces->iterate_object();
    if (!forces)
        return std::unexpected(std::move(forces.error()));
    for (auto const& [name, entry] : *forces) {
        auto& force = object->physicsForces_[name];
        auto region = json_to_physics_force_region(entry);
        if (!region)
            return std::unexpected(std::move(region.error()));
        force.forceRegion = std::move(*region);
        auto enabled = entry.get<bool>("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        force.enabled.set(*enabled);
    }
    auto collisionsConfigResult = object->config_value("physicsCollisions", JsonObject());
    if (!collisionsConfigResult)
        return std::unexpected(std::move(collisionsConfigResult.error()));
    auto collisionsConfig = std::move(*collisionsConfigResult);
    auto collisionsResult = collisionsConfig.as<JsonObject>();
    if (!collisionsResult)
        return std::unexpected(std::move(collisionsResult.error()));
    auto collisions = std::move(*collisionsResult);
    for (auto const& pair : collisions) {
        auto& collision = object->physicsCollisions_[pair.first];
        auto movingCollisionResult = PhysicsMovingCollision::from_json(pair.second);
        if (!movingCollisionResult)
            return std::unexpected(std::move(movingCollisionResult.error()));
        auto movingCollision = std::move(*movingCollisionResult);
        collision.movingCollision = std::move(movingCollision);
        collision.xPosition.set(std::exchange(collision.movingCollision.position[0], 0.0f));
        collision.yPosition.set(std::exchange(collision.movingCollision.position[1], 0.0f));
        auto enabledResult = pair.second.get<bool>("enabled", true);
        if (!enabledResult)
            return std::unexpected(std::move(enabledResult.error()));
        auto enabled = std::move(*enabledResult);
        collision.enabled.set(enabled);
    }
    object->physicsForces_.sort_by_key();
    for (auto& pair : object->physicsForces_) {
        auto operation2 = object->netGroup.add_net_element(pair.second.enabled);
        if (!operation2)
            return std::unexpected(std::move(operation2.error()));
    }
    object->physicsCollisions_.sort_by_key();
    for (auto& pair : object->physicsCollisions_) {
        auto operation3 = object->netGroup.add_net_element(pair.second.xPosition);
        if (!operation3)
            return std::unexpected(std::move(operation3.error()));
        auto operation4 = object->netGroup.add_net_element(pair.second.yPosition);
        if (!operation4)
            return std::unexpected(std::move(operation4.error()));
        pair.second.xPosition.set_interpolator(lerp<float, float>);
        pair.second.yPosition.set_interpolator(lerp<float, float>);
        auto operation5 = object->netGroup.add_net_element(pair.second.enabled);
        if (!operation5)
            return std::unexpected(std::move(operation5.error()));
    }
    return object;
}

std::expected<void, StarException> PhysicsObject::enable_interpolation(float extrapolationHint) {
    return netGroup.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> PhysicsObject::disable_interpolation() {
    return netGroup.disable_net_interpolation();
}

std::expected<void, StarException> PhysicsObject::init(World& world, EntityId entityId,
                                                       EntityMode mode) {
    if (mode == EntityMode::Master) {
        LuaCallbacks callbacks;
        auto operation6 =
            callbacks.register_callback("setForceEnabled",
                                        [this](String const& force,
                                               bool enabled) -> std::expected<void, StarException> {
                                            auto configResult = physicsForces_.get(force);
                                            if (!configResult)
                                                return std::unexpected(
                                                    std::move(configResult.error()));
                                            auto& config = configResult->get();
                                            config.enabled.set(enabled);
                                            return {};
                                        });
        if (!operation6)
            return std::unexpected(std::move(operation6.error()));
        auto operation7 =
            callbacks.register_callback("setCollisionPosition",
                                        [this](String const& collision, Vec2F const& pos)
                                            -> std::expected<void, StarException> {
                                            auto configResult = physicsCollisions_.get(collision);
                                            if (!configResult)
                                                return std::unexpected(
                                                    std::move(configResult.error()));
                                            auto& config = configResult->get();
                                            config.xPosition.set(pos[0]);
                                            config.yPosition.set(pos[1]);
                                            return {};
                                        });
        if (!operation7)
            return std::unexpected(std::move(operation7.error()));
        auto operation8 =
            callbacks.register_callback("setCollisionEnabled",
                                        [this](String const& collision,
                                               bool enabled) -> std::expected<void, StarException> {
                                            auto configResult = physicsCollisions_.get(collision);
                                            if (!configResult)
                                                return std::unexpected(
                                                    std::move(configResult.error()));
                                            auto& config = configResult->get();
                                            config.enabled.set(enabled);
                                            return {};
                                        });
        if (!operation8)
            return std::unexpected(std::move(operation8.error()));
        auto operation9 = scriptComponent.add_callbacks("physics", std::move(callbacks));
        if (!operation9)
            return std::unexpected(std::move(operation9.error()));
    }
    auto initialized = Object::init(world, entityId, mode);
    if (!initialized) {
        auto removed = scriptComponent.remove_callbacks("physics");
        if (!removed)
            return std::unexpected(initialized.error().with_context(
                Star::format("Physics callback cleanup failed: {}",
                             Star::output_exception(removed.error(), false))));
        return std::unexpected(std::move(initialized.error()));
    }
    metaBoundBox_ = Object::meta_bound_box();
    for (auto const& pair : physicsForces_)
        metaBoundBox_.combine(
            std::visit([](physics_force_region auto const& force) { return force.bounding_box(); },
                       pair.second.forceRegion));
    return {};
}

std::expected<void, StarException> PhysicsObject::uninit() {
    auto callbacks = scriptComponent.remove_callbacks("physics");
    auto uninitialized = Object::uninit();
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    return uninitialized;
}

std::expected<void, StarException> PhysicsObject::update(float dt, std::uint64_t currentStep) {
    auto operation10 = Object::update(dt, currentStep);
    if (!operation10)
        return std::unexpected(std::move(operation10.error()));
    if (is_slave())
        return netGroup.tick_net_interpolation(dt);
    return {};
}

RectF PhysicsObject::meta_bound_box() const {
    return metaBoundBox_;
}

std::expected<List<PhysicsForceRegion>, StarException> PhysicsObject::force_regions() const {
    return collect_force_regions(physicsForces_, *this);
}

std::size_t PhysicsObject::moving_collision_count() const {
    return physicsCollisions_.size();
}

std::expected<std::optional<PhysicsMovingCollision>, StarException>
PhysicsObject::moving_collision(std::size_t positionIndex) const {
    auto config = physicsCollisions_.value_at(positionIndex);
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (!config->get().enabled.get())
        return std::nullopt;
    PhysicsMovingCollision collision = config->get().movingCollision;
    collision.translate(position() +
                        Vec2F(config->get().xPosition.get(), config->get().yPosition.get()));
    return collision;
}

}  // namespace Star
