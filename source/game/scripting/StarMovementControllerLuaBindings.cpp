module;
import std;
import star.format;
import star.json;
import star.id_map;
import star.lua;
import star.poly;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.liquid_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.rpc_promise;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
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
import star.lua_game_converters;

module star.movement_controller_lua_bindings;
import star.world_lua_bindings;

import star.rect;
namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_movement_controller_callbacks(MovementController& controller) {
    LuaCallbacks callbacks;
    auto queries =
        callbacks
            .register_all(bind_callback("parameters",
                                        [&controller] {
                                            return controller.parameters().to_json();
                                        }),
                          bind_callback("applyParameters",
                                        [&controller](Json const& config) {
                                            return MovementParameters::create(config).and_then(
                                                [&](MovementParameters const& parameters) {
                                                    return controller.apply_parameters(parameters);
                                                });
                                        }),
                          bind_callback("resetParameters",
                                        [&controller](Json const& config) {
                                            return MovementParameters::create(config).and_then(
                                                [&](MovementParameters const& parameters) {
                                                    return controller.reset_parameters(parameters);
                                                });
                                        }),
                          bind_method<&MovementController::mass>("mass", controller),
                          bind_method<&MovementController::collision_poly>("collisionPoly",
                                                                           controller),
                          bind_callback("boundBox",
                                        [&controller] {
                                            return controller.collision_poly().bounding_box();
                                        }),
                          bind_callback("collisionArea",
                                        [&controller] {
                                            return controller.collision_poly().signed_area();
                                        }),
                          bind_callback("position",
                                        [&controller] {
                                            return RenderFrameScope::position(controller);
                                        }),
                          bind_method<&MovementController::x_position>("xPosition", controller),
                          bind_method<&MovementController::y_position>("yPosition", controller),
                          bind_method<&MovementController::velocity>("velocity", controller),
                          bind_method<&MovementController::x_velocity>("xVelocity", controller),
                          bind_method<&MovementController::y_velocity>("yVelocity", controller),
                          bind_method<&MovementController::rotation>("rotation", controller),
                          bind_method<&MovementController::collision_body>("collisionBody",
                                                                           controller),
                          bind_method<&MovementController::collision_bound_box>("collisionBoundBox",
                                                                                controller),
                          bind_method<&MovementController::local_bound_box>("localBoundBox",
                                                                            controller),
                          bind_method<&MovementController::is_colliding>("isColliding", controller),
                          bind_method<&MovementController::is_null_colliding>("isNullColliding",
                                                                              controller),
                          bind_method<&MovementController::is_collision_stuck>("isCollisionStuck",
                                                                               controller),
                          bind_method<&MovementController::sticking_direction>("stickingDirection",
                                                                               controller),
                          bind_method<&MovementController::liquid_percentage>("liquidPercentage",
                                                                              controller),
                          bind_method<&MovementController::liquid_id>("liquidId", controller),
                          bind_method<&MovementController::on_ground>("onGround", controller),
                          bind_method<&MovementController::zero_g>("zeroG", controller),
                          bind_method<&MovementController::at_world_limit>("atWorldLimit",
                                                                           controller));
    if (!queries)
        return std::unexpected(std::move(queries.error()));

    auto actions =
        callbacks
            .register_all(bind_method<&MovementController::reset_presentation>("resetPresentation",
                                                                               controller),
                          bind_method<&MovementController::set_position>("setPosition", controller),
                          bind_method<&MovementController::set_x_position>("setXPosition",
                                                                           controller),
                          bind_method<&MovementController::set_y_position>("setYPosition",
                                                                           controller),
                          bind_method<&MovementController::translate>("translate", controller),
                          bind_method<&MovementController::set_velocity>("setVelocity", controller),
                          bind_method<&MovementController::set_x_velocity>("setXVelocity",
                                                                           controller),
                          bind_method<&MovementController::set_y_velocity>("setYVelocity",
                                                                           controller),
                          bind_method<&MovementController::add_momentum>("addMomentum", controller),
                          bind_method<&MovementController::set_rotation>("setRotation", controller),
                          bind_method<&MovementController::rotate>("rotate", controller),
                          bind_method<&MovementController::accelerate>("accelerate", controller),
                          bind_method<&MovementController::force>("force", controller),
                          bind_method<&MovementController::approach_velocity>("approachVelocity",
                                                                              controller),
                          bind_method<
                              &MovementController::
                                  approach_velocity_along_angle>("approachVelocityAlongAngle",
                                                                 controller),
                          bind_method<&MovementController::approach_x_velocity>("approachXVelocity",
                                                                                controller),
                          bind_method<&MovementController::approach_y_velocity>("approachYVelocity",
                                                                                controller));
    if (!actions)
        return std::unexpected(std::move(actions.error()));

    return callbacks;
}

}  // namespace Star
