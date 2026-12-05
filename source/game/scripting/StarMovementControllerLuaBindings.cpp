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

import star.rect;
namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_movement_controller_callbacks(MovementController& movementController) {
    LuaCallbacks callbacks;

    if (auto registration =
            callbacks.register_callback("parameters",
                                        [&movementController]() {
                                            return movementController.parameters().to_json();
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("applyParameters",
                                        [&movementController](Json const& config)
                                            -> std::expected<void, StarException> {
                                            auto parameters = MovementParameters::create(config);
                                            if (!parameters)
                                                return std::unexpected(
                                                    std::move(parameters.error()));
                                            return movementController.apply_parameters(*parameters);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback("resetParameters",
                                        [&movementController](Json const& config)
                                            -> std::expected<void, StarException> {
                                            auto parameters = MovementParameters::create(config);
                                            if (!parameters)
                                                return std::unexpected(
                                                    std::move(parameters.error()));
                                            return movementController.reset_parameters(*parameters);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<float>("mass",
                                                              [&movementController]()
                                                                  -> decltype(auto) {
                                                                  return movementController.mass();
                                                              });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            PolyF>("collisionPoly",
                                   [&movementController]() -> decltype(auto) {
                                       return movementController.collision_poly();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback("boundBox",
                                                        [&movementController]() -> RectF {
                                                            return movementController
                                                                .collision_poly()
                                                                .bounding_box();
                                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback("collisionArea",
                                                        [&movementController]() -> float {
                                                            return movementController
                                                                .collision_poly()
                                                                .signed_area();
                                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));

    if (auto registration =
            callbacks
                .register_callback_with_signature<Vec2F>("position",
                                                         [&movementController]() -> decltype(auto) {
                                                             return movementController.position();
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<float>("xPosition",
                                                         [&movementController]() -> decltype(auto) {
                                                             return movementController.x_position();
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<float>("yPosition",
                                                         [&movementController]() -> decltype(auto) {
                                                             return movementController.y_position();
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<Vec2F>("velocity",
                                                         [&movementController]() -> decltype(auto) {
                                                             return movementController.velocity();
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<float>("xVelocity",
                                                         [&movementController]() -> decltype(auto) {
                                                             return movementController.x_velocity();
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<float>("yVelocity",
                                                         [&movementController]() -> decltype(auto) {
                                                             return movementController.y_velocity();
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<float>("rotation",
                                                         [&movementController]() -> decltype(auto) {
                                                             return movementController.rotation();
                                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            PolyF>("collisionBody",
                                   [&movementController]() -> decltype(auto) {
                                       return movementController.collision_body();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            RectF>("collisionBoundBox",
                                   [&movementController]() -> decltype(auto) {
                                       return movementController.collision_bound_box();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            RectF>("localBoundBox",
                                   [&movementController]() -> decltype(auto) {
                                       return movementController.local_bound_box();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool>("isColliding",
                                  [&movementController]() -> decltype(auto) {
                                      return movementController.is_colliding();
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool>("isNullColliding",
                                  [&movementController]() -> decltype(auto) {
                                      return movementController.is_null_colliding();
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool>("isCollisionStuck",
                                  [&movementController]() -> decltype(auto) {
                                      return movementController.is_collision_stuck();
                                  });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                std::optional<float>>("stickingDirection",
                                      [&movementController]() -> decltype(auto) {
                                          return movementController.sticking_direction();
                                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            float>("liquidPercentage",
                                   [&movementController]() -> decltype(auto) {
                                       return movementController.liquid_percentage();
                                   });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            LiquidId>("liquidId",
                                      [&movementController]() -> decltype(auto) {
                                          return movementController.liquid_id();
                                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<bool>("onGround",
                                                        [&movementController]() -> decltype(auto) {
                                                            return movementController.on_ground();
                                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<bool>("zeroG",
                                                             [&movementController]()
                                                                 -> decltype(auto) {
                                                                 return movementController.zero_g();
                                                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            bool, bool>("atWorldLimit",
                                        [&movementController](bool bottomOnly) {
                                            return movementController.at_world_limit(bottomOnly);
                                        });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void>("resetPresentation",
                                                             [&movementController]() {
                                                                 return movementController
                                                                     .reset_presentation();
                                                             });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void, Vec2F>("setPosition",
                                                                    [&movementController](
                                                                        Vec2F position) {
                                                                        return movementController
                                                                            .set_position(position);
                                                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            void, float>("setXPosition",
                                         [&movementController](float position) {
                                             return movementController.set_x_position(position);
                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            void, float>("setYPosition",
                                         [&movementController](float position) {
                                             return movementController.set_y_position(position);
                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void, Vec2F>("translate",
                                                                    [&movementController](
                                                                        Vec2F offset) {
                                                                        return movementController
                                                                            .translate(offset);
                                                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void, Vec2F>("setVelocity",
                                                                    [&movementController](
                                                                        Vec2F velocity) {
                                                                        return movementController
                                                                            .set_velocity(velocity);
                                                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            void, float>("setXVelocity",
                                         [&movementController](float velocity) {
                                             return movementController.set_x_velocity(velocity);
                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            void, float>("setYVelocity",
                                         [&movementController](float velocity) {
                                             return movementController.set_y_velocity(velocity);
                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void, Vec2F>("addMomentum",
                                                                    [&movementController](
                                                                        Vec2F momentum) {
                                                                        return movementController
                                                                            .add_momentum(momentum);
                                                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void, float>("setRotation",
                                                                    [&movementController](
                                                                        float rotation) {
                                                                        return movementController
                                                                            .set_rotation(rotation);
                                                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<void, float>("rotate",
                                                                    [&movementController](
                                                                        float rotation) {
                                                                        return movementController
                                                                            .rotate(rotation);
                                                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration = callbacks.register_callback_with_signature<
                            void, Vec2F>("accelerate",
                                         [&movementController](Vec2F acceleration) {
                                             return movementController.accelerate(acceleration);
                                         });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks
                .register_callback_with_signature<void, Vec2F>("force",
                                                               [&movementController](Vec2F force) {
                                                                   return movementController.force(
                                                                       force);
                                                               });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void, Vec2F, float>("approachVelocity",
                                    [&movementController](Vec2F velocity, float force) {
                                        return movementController.approach_velocity(velocity,
                                                                                    force);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void, float, float, float,
                bool>("approachVelocityAlongAngle",
                      [&movementController](float angle, float velocity, float force,
                                            bool positiveOnly) {
                          return movementController.approach_velocity_along_angle(angle, velocity,
                                                                                  force,
                                                                                  positiveOnly);
                      });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void, float, float>("approachXVelocity",
                                    [&movementController](float velocity, float force) {
                                        return movementController.approach_x_velocity(velocity,
                                                                                      force);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));
    if (auto registration =
            callbacks.register_callback_with_signature<
                void, float, float>("approachYVelocity",
                                    [&movementController](float velocity, float force) {
                                        return movementController.approach_y_velocity(velocity,
                                                                                      force);
                                    });
        !registration)
        return std::unexpected(std::move(registration.error()));

    return callbacks;
}

}  // namespace Star
