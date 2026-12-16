module;
import star.lua_root;
import star.content_runtime;
import star.image_metadata_database;
import std;
import star.format;
import star.json;
import star.json_extra;
import star.lua;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.matrix3;
import star.string;
import star.data_stream;
import star.poly;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.vector;
import star.audio;
import star.map;
import star.set;

// Match client include order for SIMD intrinsics used by xxhash.
import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.lua_game_converters;

module star.networked_animator_lua_bindings;

import star.math_common;
namespace Star {

namespace {
std::expected<void, StarException>
apply_animator_json_drawables(LuaEngine& engine, JsonArray const& drawablesConfig,
                              std::invocable<List<Drawable>&&> auto apply) {
    // Keep this execution scope alive through the mutation, including empty lists.
    auto content = lua_execution_content(engine);
    if (!content)
        return std::unexpected(std::move(content.error()));
    auto metadata = content->get().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    List<Drawable> drawables;
    for (auto const& config : drawablesConfig) {
        auto drawable = Drawable::create(**metadata, config);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        drawables.push_back(std::move(*drawable));
    }
    apply(std::move(drawables));
    return {};
}
}  // namespace

std::expected<void, StarException>
lua_bindings::detail::register_animator_state_callbacks(LuaCallbacks& callbacks,
                                                        NetworkedAnimator& networkedAnimator,
                                                        AnimatorStateCallbackOrder order) {
    // Preserve each table's historical order for these shared callbacks.
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, String, String, bool,
                bool>("setLocalAnimationState", std::bind_front(&NetworkedAnimator::set_local_state,
                                                                std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (order == AnimatorStateCallbackOrder::Networked) {
        if (auto result =
                callbacks.register_callback_with_signature<
                    String, String>("animationState", std::bind_front(&NetworkedAnimator::state,
                                                                      std::ref(networkedAnimator)));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = callbacks.register_callback_with_signature<
                      Json, String, String, std::optional<String>,
                      std::optional<int>>("animationStateProperty",
                                          std::bind_front(&NetworkedAnimator::state_property,
                                                          std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, String, String>("animationStateNextProperty",
                                            std::bind_front(&NetworkedAnimator::state_next_property,
                                                            std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (order == AnimatorStateCallbackOrder::Scripted) {
        if (auto result =
                callbacks.register_callback_with_signature<
                    String, String>("animationState", std::bind_front(&NetworkedAnimator::state,
                                                                      std::ref(networkedAnimator)));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result =
            callbacks.register_callback_with_signature<
                int, String>("animationStateFrame", std::bind_front(&NetworkedAnimator::state_frame,
                                                                    std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      int, String>("animationStateNextFrame",
                                   std::bind_front(&NetworkedAnimator::state_next_frame,
                                                   std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String>("animationStateFrameProgress",
                                     std::bind_front(&NetworkedAnimator::state_frame_progress,
                                                     std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String>("animationStateTimer",
                                     std::bind_front(&NetworkedAnimator::state_timer,
                                                     std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, String>("animationStateReverse",
                                    std::bind_front(&NetworkedAnimator::state_reverse,
                                                    std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (order == AnimatorStateCallbackOrder::Networked) {
        if (auto result = callbacks.register_callback_with_signature<
                          bool, String,
                          std::optional<String>>("hasState",
                                                 std::bind_front(&NetworkedAnimator::has_state,
                                                                 std::ref(networkedAnimator)));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = callbacks.register_callback_with_signature<
                      float, String,
                      std::optional<String>>("stateCycle",
                                             std::bind_front(&NetworkedAnimator::state_cycle,
                                                             std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      int, String,
                      std::optional<String>>("stateFrames",
                                             std::bind_front(&NetworkedAnimator::state_frames,
                                                             std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (order == AnimatorStateCallbackOrder::Scripted) {
        if (auto result = callbacks.register_callback_with_signature<
                          bool, String,
                          std::optional<String>>("hasState",
                                                 std::bind_front(&NetworkedAnimator::has_state,
                                                                 std::ref(networkedAnimator)));
            !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException>
lua_bindings::detail::register_animator_local_transformation_callbacks(
    LuaCallbacks& callbacks, NetworkedAnimator& networkedAnimator) {
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                Vec2F>("translateLocalTransformationGroup",
                       std::bind_front(&NetworkedAnimator::translate_local_transformation_group,
                                       std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("rotateLocalTransformationGroup",
                                   [&networkedAnimator](String const& transformationGroup,
                                                        float rotation,
                                                        std::optional<Vec2F> const
                                                            & rotationCenter) {
                                       return networkedAnimator
                                           .rotate_local_transformation_group(transformationGroup,
                                                                              rotation,
                                                                              rotationCenter
                                                                                  .value_or(
                                                                                      Vec2F{}));
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("rotateDegreesLocalTransformationGroup",
                                   [&networkedAnimator](String const& transformationGroup,
                                                        float rotation,
                                                        std::optional<Vec2F> const
                                                            & rotationCenter) {
                                       return networkedAnimator
                                           .rotate_local_transformation_group(transformationGroup,
                                                                              rotation *
                                                                                  std::numbers::pi /
                                                                                  180,
                                                                              rotationCenter
                                                                                  .value_or(
                                                                                      Vec2F{}));
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback(
            "scaleLocalTransformationGroup",
            [&networkedAnimator](LuaEngine& engine, String const& transformationGroup,
                                 LuaValue scale, std::optional<Vec2F> const& scaleCenter)
                -> std::expected<void, StarException> {
                auto cs = engine.lua_maybe_to<Vec2F>(scale);
                if (!cs)
                    return std::unexpected(std::move(cs.error()));
                if (*cs)
                    return networkedAnimator.scale_local_transformation_group(transformationGroup,
                                                                              **cs,
                                                                              scaleCenter.value_or(
                                                                                  Vec2F{}));
                auto scalar = engine.lua_to<float>(scale);
                if (!scalar)
                    return std::unexpected(std::move(scalar.error()));
                return networkedAnimator.scale_local_transformation_group(transformationGroup,
                                                                          *scalar,
                                                                          scaleCenter.value_or(
                                                                              Vec2F{}));
            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String, float, float, float, float, float,
                float>("transformLocalTransformationGroup",
                       std::bind_front(&NetworkedAnimator::transform_local_transformation_group,
                                       std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String>("resetLocalTransformationGroup",
                              std::bind_front(&NetworkedAnimator::reset_local_transformation_group,
                                              std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      Mat3F>("setLocalTransformationGroup",
                             std::bind_front(&NetworkedAnimator::set_local_transformation_group,
                                             std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Mat3F, String>("getLocalTransformationGroup",
                               std::bind_front(&NetworkedAnimator::get_local_transformation_group,
                                               std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException>
lua_bindings::detail::register_animator_part_query_callbacks(LuaCallbacks& callbacks,
                                                             NetworkedAnimator& networkedAnimator) {
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<Vec2F>, String,
                      String>("partPoint", std::bind_front(&NetworkedAnimator::part_point,
                                                           std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<PolyF>, String, String>("partPoly",
                                                      std::bind_front(&NetworkedAnimator::part_poly,
                                                                      std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, String, String, std::optional<String>, std::optional<String>,
                      std::optional<int>>("partProperty",
                                          std::bind_front(&NetworkedAnimator::part_property,
                                                          std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, String, String>("partNextProperty",
                                            std::bind_front(&NetworkedAnimator::part_next_property,
                                                            std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("transformPoint",
                                        [&networkedAnimator](Vec2F point, String const& part)
                                            -> std::expected<Vec2F, StarException> {
                                            auto transformation =
                                                networkedAnimator.part_transformation(part);
                                            if (!transformation)
                                                return std::unexpected(
                                                    std::move(transformation.error()));
                                            return transformation->transform_point(point);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("transformPoly",
                                        [&networkedAnimator](PolyF poly, String const& part)
                                            -> std::expected<PolyF, StarException> {
                                            auto transformation =
                                                networkedAnimator.part_transformation(part);
                                            if (!transformation)
                                                return std::unexpected(
                                                    std::move(transformation.error()));
                                            poly.transform(*transformation);
                                            return poly;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> lua_bindings::detail::register_animator_playback_query_callbacks(
    LuaCallbacks& callbacks, NetworkedAnimator& networkedAnimator) {
    if (auto result = callbacks.register_callback("flipped",
                                                  [&networkedAnimator]() -> bool {
                                                      return networkedAnimator.flipped();
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("flippedRelativeCenterLine",
                                        [&networkedAnimator]() -> float {
                                            return networkedAnimator.flipped_relative_center_line();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("animationRate",
                                                  [&networkedAnimator]() -> float {
                                                      return networkedAnimator.animation_rate();
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException>
lua_bindings::detail::register_animator_drawable_callbacks(LuaCallbacks& callbacks,
                                                           NetworkedAnimator& networkedAnimator) {
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      List<Drawable>>("addPartDrawables",
                                      std::bind_front(&NetworkedAnimator::add_part_drawables,
                                                      std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      List<Drawable>>("setPartDrawables",
                                      std::bind_front(&NetworkedAnimator::set_part_drawables,
                                                      std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback(
            "addPartJsonDrawables",
            [&networkedAnimator](LuaEngine& engine, String const& part,
                                 JsonArray drawablesConfig) -> std::expected<void, StarException> {
                return apply_animator_json_drawables(engine, drawablesConfig,
                                                     [&](List<Drawable>&& drawables) {
                                                         networkedAnimator
                                                             .add_part_drawables(part,
                                                                                 std::move(
                                                                                     drawables));
                                                     });
            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback(
            "setPartJsonDrawables",
            [&networkedAnimator](LuaEngine& engine, String const& part,
                                 JsonArray drawablesConfig) -> std::expected<void, StarException> {
                return apply_animator_json_drawables(engine, drawablesConfig,
                                                     [&](List<Drawable>&& drawables) {
                                                         networkedAnimator
                                                             .set_part_drawables(part,
                                                                                 std::move(
                                                                                     drawables));
                                                     });
            });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      String, String, String>("applyPartTags",
                                              std::bind_front(&NetworkedAnimator::apply_part_tags,
                                                              std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String,
                      std::optional<String>>("setLocalTag",
                                             std::bind_front(&NetworkedAnimator::set_local_tag,
                                                             std::ref(networkedAnimator)));
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<LuaCallbacks, StarException>
lua_bindings::make_networked_animator_callbacks(NetworkedAnimator& networkedAnimator) {
    LuaCallbacks callbacks;

    if (auto result = callbacks.register_callback_with_signature<
                      bool, String, String, bool,
                      bool>("setAnimationState",
                            [&networkedAnimator](String const& type, String const& state,
                                                 bool startNew, bool reverse) {
                                return networkedAnimator.set_state(type, state, startNew, reverse);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = detail::
            register_animator_state_callbacks(callbacks, networkedAnimator,
                                              detail::AnimatorStateCallbackOrder::Networked);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<
                void, String,
                std::optional<String>>("setGlobalTag",
                                       [&networkedAnimator](String&& name,
                                                            std::optional<String>&& value) {
                                           return networkedAnimator.set_global_tag(std::move(name),
                                                                                   std::move(
                                                                                       value));
                                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String, String,
                std::optional<String>>("setPartTag",
                                       [&networkedAnimator](String const& part, String&& name,
                                                            std::optional<String>&& value) {
                                           return networkedAnimator.set_part_tag(part,
                                                                                 std::move(name),
                                                                                 std::move(value));
                                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("setFlipped",
                                   [&networkedAnimator](bool flipped,
                                                        std::optional<float> relativeCenterLine) {
                                       networkedAnimator.set_flipped(flipped,
                                                                     relativeCenterLine.value_or(
                                                                         0.0f));
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            detail::register_animator_playback_query_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      void, float>("setAnimationRate",
                                   [&networkedAnimator](float rate) {
                                       return networkedAnimator.set_animation_rate(rate);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String, float, bool>("rotateGroup",
                                           [&networkedAnimator](String const& group, float angle,
                                                                bool immediate) {
                                               return networkedAnimator.rotate_group(group, angle,
                                                                                     immediate);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, String>("currentRotationAngle",
                                     [&networkedAnimator](String const& group) {
                                         return networkedAnimator.current_rotation_angle(group);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, String>("hasTransformationGroup",
                                    [&networkedAnimator](String const& group) {
                                        return networkedAnimator.has_transformation_group(group);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      void, String, Vec2F>("translateTransformationGroup",
                                           [&networkedAnimator](String const& group,
                                                                Vec2F const& translation) {
                                               return networkedAnimator
                                                   .translate_transformation_group(group,
                                                                                   translation);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("rotateTransformationGroup",
                                        [&networkedAnimator](String const& transformationGroup,
                                                             float rotation,
                                                             std::optional<Vec2F> const
                                                                 & rotationCenter) {
                                            return networkedAnimator
                                                .rotate_transformation_group(transformationGroup,
                                                                             rotation,
                                                                             rotationCenter
                                                                                 .value_or(
                                                                                     Vec2F{}));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("rotateDegreesTransformationGroup",
                                   [&networkedAnimator](String const& transformationGroup,
                                                        float rotation,
                                                        std::optional<Vec2F> const
                                                            & rotationCenter) {
                                       return networkedAnimator
                                           .rotate_transformation_group(transformationGroup,
                                                                        rotation *
                                                                            std::numbers::pi / 180,
                                                                        rotationCenter.value_or(
                                                                            Vec2F{}));
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("scaleTransformationGroup",
                                   [&networkedAnimator](LuaEngine& engine,
                                                        String const& transformationGroup,
                                                        LuaValue scale,
                                                        std::optional<Vec2F> const& scaleCenter)
                                       -> std::expected<void, StarException> {
                                       auto cs = engine.lua_maybe_to<Vec2F>(scale);
                                       if (!cs)
                                           return std::unexpected(std::move(cs.error()));
                                       if (*cs)
                                           return networkedAnimator
                                               .scale_transformation_group(transformationGroup,
                                                                           **cs,
                                                                           scaleCenter.value_or(
                                                                               Vec2F{}));
                                       auto scalar = engine.lua_to<float>(scale);
                                       if (!scalar)
                                           return std::unexpected(std::move(scalar.error()));
                                       return networkedAnimator
                                           .scale_transformation_group(transformationGroup, *scalar,
                                                                       scaleCenter.value_or(
                                                                           Vec2F{}));
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, float, float, float, float, float,
                      float>("transformTransformationGroup",
                             [&networkedAnimator](String const& group, float a, float b, float c,
                                                  float d, float tx, float ty) {
                                 return networkedAnimator.transform_transformation_group(group, a,
                                                                                         b, c, d,
                                                                                         tx, ty);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String>("resetTransformationGroup",
                                    [&networkedAnimator](String const& group) {
                                        return networkedAnimator.reset_transformation_group(group);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String, Mat3F>("setTransformationGroup",
                                     [&networkedAnimator](String const& group, Mat3F transform) {
                                         return networkedAnimator
                                             .set_transformation_group(group, transform);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Mat3F, String>("getTransformationGroup",
                                     [&networkedAnimator](String const& group) {
                                         return networkedAnimator.get_transformation_group(group);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            detail::register_animator_local_transformation_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      void, String, bool>("setParticleEmitterActive",
                                          [&networkedAnimator](String const& emitter, bool active) {
                                              return networkedAnimator
                                                  .set_particle_emitter_active(emitter, active);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, float>("setParticleEmitterEmissionRate",
                                           [&networkedAnimator](String const& emitter, float rate) {
                                               return networkedAnimator
                                                   .set_particle_emitter_emission_rate(emitter,
                                                                                       rate);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, unsigned>("setParticleEmitterBurstCount",
                                              [&networkedAnimator](String const& emitter,
                                                                   unsigned count) {
                                                  return networkedAnimator
                                                      .set_particle_emitter_burst_count(emitter,
                                                                                        count);
                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, RectF>("setParticleEmitterOffsetRegion",
                                           [&networkedAnimator](String const& emitter,
                                                                RectF const& region) {
                                               return networkedAnimator
                                                   .set_particle_emitter_offset_region(emitter,
                                                                                       region);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String>("burstParticleEmitter",
                                    [&networkedAnimator](String const& emitter) {
                                        return networkedAnimator.burst_particle_emitter(emitter);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, bool>("setLightActive",
                                          [&networkedAnimator](String const& light, bool active) {
                                              return networkedAnimator.set_light_active(light,
                                                                                        active);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String, Vec2F>("setLightPosition",
                                     [&networkedAnimator](String const& light, Vec2F position) {
                                         return networkedAnimator.set_light_position(light,
                                                                                     position);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, Color>("setLightColor",
                                           [&networkedAnimator](String const& light, Color color) {
                                               return networkedAnimator.set_light_color(light,
                                                                                        color);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String, float>("setLightPointAngle",
                                     [&networkedAnimator](String const& light, float angle) {
                                         return networkedAnimator.set_light_point_angle(light,
                                                                                        angle);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<bool, String>("hasSound",
                                                                     [&networkedAnimator](
                                                                         String const& sound) {
                                                                         return networkedAnimator
                                                                             .has_sound(sound);
                                                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, StringList>("setSoundPool",
                                                [&networkedAnimator](String const& sound,
                                                                     StringList&& pool) {
                                                    return networkedAnimator
                                                        .set_sound_pool(sound, std::move(pool));
                                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, String, Vec2F>("setSoundPosition",
                                     [&networkedAnimator](String const& sound, Vec2F position) {
                                         return networkedAnimator.set_sound_position(sound,
                                                                                     position);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("playSound",
                                        [&networkedAnimator](String const& sound,
                                                             std::optional<int> loops) {
                                            return networkedAnimator.play_sound(sound,
                                                                                loops.value_or(0));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("setSoundVolume",
                                        [&networkedAnimator](String const& sound,
                                                             float targetVolume,
                                                             std::optional<float> rampTime) {
                                            return networkedAnimator
                                                .set_sound_volume(sound, targetVolume,
                                                                  rampTime.value_or(0));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setSoundPitch",
                                        [&networkedAnimator](String const& sound, float targetPitch,
                                                             std::optional<float> rampTime) {
                                            return networkedAnimator
                                                .set_sound_pitch_multiplier(sound, targetPitch,
                                                                            rampTime.value_or(0));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("stopAllSounds",
                                        [&networkedAnimator](String const& sound,
                                                             std::optional<float> rampTime) {
                                            return networkedAnimator
                                                .stop_all_sounds(sound, rampTime.value_or(0.0f));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      void, String, bool>("setEffectActive",
                                          [&networkedAnimator](String const& effect, bool active) {
                                              return networkedAnimator.set_effect_enabled(effect,
                                                                                          active);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = detail::register_animator_part_query_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = detail::register_animator_drawable_callbacks(callbacks, networkedAnimator);
        !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

}  // namespace Star
