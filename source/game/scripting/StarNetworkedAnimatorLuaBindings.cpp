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

std::expected<Vec2F, StarException> animator_scale(LuaEngine& engine, LuaValue const& scale) {
    auto vector = engine.lua_maybe_to<Vec2F>(scale);
    if (!vector)
        return std::unexpected(std::move(vector.error()));
    if (*vector)
        return **vector;
    return engine.lua_to<float>(scale).transform(
        [](float factor) { return Vec2F::filled(factor); });
}
}  // namespace

std::expected<void, StarException> lua_bindings::detail::register_animator_state_callbacks(
    LuaCallbacks& callbacks, NetworkedAnimator& animator, AnimatorStateCallbackOrder order) {
    // These two queries historically sit on opposite sides of their groups.
    auto state = bind_method<&NetworkedAnimator::state>("animationState", animator);
    auto hasState = bind_method<&NetworkedAnimator::has_state>("hasState", animator);
    if (auto result = callbacks.register_all(
            bind_method<&NetworkedAnimator::set_local_state>("setLocalAnimationState", animator));
        !result)
        return result;
    if (order == AnimatorStateCallbackOrder::Networked) {
        if (auto result = callbacks.register_all(std::move(state)); !result)
            return result;
    }
    if (auto result =
            callbacks
                .register_all(bind_method<
                                  &NetworkedAnimator::state_property>("animationStateProperty",
                                                                      animator),
                              bind_method<&NetworkedAnimator::
                                              state_next_property>("animationStateNextProperty",
                                                                   animator));
        !result)
        return result;
    if (order == AnimatorStateCallbackOrder::Scripted) {
        if (auto result = callbacks.register_all(std::move(state)); !result)
            return result;
    }
    if (auto result =
            callbacks
                .register_all(bind_method<&NetworkedAnimator::state_frame>("animationStateFrame",
                                                                           animator),
                              bind_method<
                                  &NetworkedAnimator::state_next_frame>("animationStateNextFrame",
                                                                        animator),
                              bind_method<&NetworkedAnimator::
                                              state_frame_progress>("animationStateFrameProgress",
                                                                    animator),
                              bind_method<&NetworkedAnimator::state_timer>("animationStateTimer",
                                                                           animator),
                              bind_method<
                                  &NetworkedAnimator::state_reverse>("animationStateReverse",
                                                                     animator));
        !result)
        return result;
    if (order == AnimatorStateCallbackOrder::Networked) {
        if (auto result = callbacks.register_all(std::move(hasState)); !result)
            return result;
    }
    if (auto result =
            callbacks.register_all(bind_method<&NetworkedAnimator::state_cycle>("stateCycle",
                                                                                animator),
                                   bind_method<&NetworkedAnimator::state_frames>("stateFrames",
                                                                                 animator));
        !result)
        return result;
    if (order == AnimatorStateCallbackOrder::Scripted)
        return callbacks.register_all(std::move(hasState));
    return {};
}

std::expected<void, StarException>
lua_bindings::detail::register_animator_local_transformation_callbacks(
    LuaCallbacks& callbacks, NetworkedAnimator& animator) {
    return callbacks.register_all(
        bind_method<&NetworkedAnimator::
                        translate_local_transformation_group>("translateLocalTransformationGroup",
                                                              animator),
        bind_callback("rotateLocalTransformationGroup",
                      [&animator](String const& group, float rotation,
                                  std::optional<Vec2F> const& center) {
                          return animator.rotate_local_transformation_group(group, rotation,
                                                                            center.value_or(
                                                                                Vec2F{}));
                      }),
        bind_callback("rotateDegreesLocalTransformationGroup",
                      [&animator](String const& group, float rotation,
                                  std::optional<Vec2F> const& center) {
                          return animator
                              .rotate_local_transformation_group(group,
                                                                 rotation * std::numbers::pi / 180,
                                                                 center.value_or(Vec2F{}));
                      }),
        bind_callback("scaleLocalTransformationGroup",
                      [&animator](LuaEngine& engine, String const& group, LuaValue scale,
                                  std::optional<Vec2F> const& center) {
                          return animator_scale(engine, scale).and_then([&](Vec2F const& factor) {
                              return animator.scale_local_transformation_group(group, factor,
                                                                               center.value_or(
                                                                                   Vec2F{}));
                          });
                      }),
        bind_method<&NetworkedAnimator::
                        transform_local_transformation_group>("transformLocalTransformationGroup",
                                                              animator),
        bind_method<
            &NetworkedAnimator::reset_local_transformation_group>("resetLocalTransformationGroup",
                                                                  animator),
        bind_method<
            &NetworkedAnimator::set_local_transformation_group>("setLocalTransformationGroup",
                                                                animator),
        bind_method<
            &NetworkedAnimator::get_local_transformation_group>("getLocalTransformationGroup",
                                                                animator));
}

std::expected<void, StarException>
lua_bindings::detail::register_animator_part_query_callbacks(LuaCallbacks& callbacks,
                                                             NetworkedAnimator& animator) {
    return callbacks
        .register_all(bind_method<&NetworkedAnimator::part_point>("partPoint", animator),
                      bind_method<&NetworkedAnimator::part_poly>("partPoly", animator),
                      bind_method<&NetworkedAnimator::part_property>("partProperty", animator),
                      bind_method<&NetworkedAnimator::part_next_property>("partNextProperty",
                                                                          animator),
                      bind_callback("transformPoint",
                                    [&animator](Vec2F point, String const& part)
                                        -> std::expected<Vec2F, StarException> {
                                        auto transformation = animator.part_transformation(part);
                                        if (!transformation)
                                            return std::unexpected(
                                                std::move(transformation.error()));
                                        return transformation->transform_point(point);
                                    }),
                      bind_callback("transformPoly",
                                    [&animator](PolyF poly, String const& part)
                                        -> std::expected<PolyF, StarException> {
                                        auto transformation = animator.part_transformation(part);
                                        if (!transformation)
                                            return std::unexpected(
                                                std::move(transformation.error()));
                                        poly.transform(*transformation);
                                        return poly;
                                    }));
}

std::expected<void, StarException>
lua_bindings::detail::register_animator_playback_query_callbacks(LuaCallbacks& callbacks,
                                                                 NetworkedAnimator& animator) {
    return callbacks
        .register_all(bind_method<&NetworkedAnimator::flipped>("flipped", animator),
                      bind_method<&NetworkedAnimator::
                                      flipped_relative_center_line>("flippedRelativeCenterLine",
                                                                    animator),
                      bind_method<&NetworkedAnimator::animation_rate>("animationRate", animator));
}

std::expected<void, StarException>
lua_bindings::detail::register_animator_drawable_callbacks(LuaCallbacks& callbacks,
                                                           NetworkedAnimator& animator) {
    return callbacks
        .register_all(bind_image_method<&NetworkedAnimator::add_part_drawables>("addPartDrawables",
                                                                                animator),
                      bind_image_method<&NetworkedAnimator::set_part_drawables>("setPartDrawables",
                                                                                animator),
                      bind_image_callback("addPartJsonDrawables",
                                          [&animator](LuaEngine& engine, String const& part,
                                                      JsonArray config) {
                                              return apply_animator_json_drawables(
                                                  engine, config, [&](List<Drawable>&& drawables) {
                                                      animator.add_part_drawables(part,
                                                                                  std::move(
                                                                                      drawables));
                                                  });
                                          }),
                      bind_image_callback("setPartJsonDrawables",
                                          [&animator](LuaEngine& engine, String const& part,
                                                      JsonArray config) {
                                              return apply_animator_json_drawables(
                                                  engine, config, [&](List<Drawable>&& drawables) {
                                                      animator.set_part_drawables(part,
                                                                                  std::move(
                                                                                      drawables));
                                                  });
                                          }),
                      bind_method<&NetworkedAnimator::apply_part_tags>("applyPartTags", animator),
                      bind_image_callback("setLocalTag", [&animator](String name,
                                                                     std::optional<String> value) {
                          animator.set_local_tag(std::move(name), std::move(value));
                      }));
}

std::expected<LuaCallbacks, StarException>
lua_bindings::make_networked_animator_callbacks(NetworkedAnimator& animator) {
    LuaCallbacks callbacks;
    if (auto result = callbacks.register_all(
            bind_method<&NetworkedAnimator::set_state>("setAnimationState", animator));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = detail::
            register_animator_state_callbacks(callbacks, animator,
                                              detail::AnimatorStateCallbackOrder::Networked);
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks
                .register_all(bind_image_method<&NetworkedAnimator::set_global_tag>("setGlobalTag",
                                                                                    animator),
                              bind_image_method<&NetworkedAnimator::set_part_tag>("setPartTag",
                                                                                  animator),
                              bind_callback("setFlipped",
                                            [&animator](bool flipped, std::optional<float> center) {
                                                animator.set_flipped(flipped,
                                                                     center.value_or(0.0f));
                                            }));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = detail::register_animator_playback_query_callbacks(callbacks, animator);
        !result)
        return std::unexpected(std::move(result.error()));

    auto transforms =
        callbacks
            .register_all(bind_method<&NetworkedAnimator::set_animation_rate>("setAnimationRate",
                                                                              animator),
                          bind_method<&NetworkedAnimator::rotate_group>("rotateGroup", animator),
                          bind_method<
                              &NetworkedAnimator::current_rotation_angle>("currentRotationAngle",
                                                                          animator),
                          bind_method<&NetworkedAnimator::
                                          has_transformation_group>("hasTransformationGroup",
                                                                    animator),
                          bind_method<
                              &NetworkedAnimator::
                                  translate_transformation_group>("translateTransformationGroup",
                                                                  animator),
                          bind_callback("rotateTransformationGroup",
                                        [&animator](String const& group, float rotation,
                                                    std::optional<Vec2F> const& center) {
                                            return animator
                                                .rotate_transformation_group(group, rotation,
                                                                             center.value_or(
                                                                                 Vec2F{}));
                                        }),
                          bind_callback("rotateDegreesTransformationGroup",
                                        [&animator](String const& group, float rotation,
                                                    std::optional<Vec2F> const& center) {
                                            return animator
                                                .rotate_transformation_group(group,
                                                                             rotation *
                                                                                 std::numbers::pi /
                                                                                 180,
                                                                             center.value_or(
                                                                                 Vec2F{}));
                                        }),
                          bind_callback("scaleTransformationGroup",
                                        [&animator](LuaEngine& engine, String const& group,
                                                    LuaValue scale,
                                                    std::optional<Vec2F> const& center) {
                                            return animator_scale(engine, scale)
                                                .and_then([&](Vec2F const& factor) {
                                                    return animator
                                                        .scale_transformation_group(group, factor,
                                                                                    center.value_or(
                                                                                        Vec2F{}));
                                                });
                                        }),
                          bind_method<
                              &NetworkedAnimator::
                                  transform_transformation_group>("transformTransformationGroup",
                                                                  animator),
                          bind_method<&NetworkedAnimator::
                                          reset_transformation_group>("resetTransformationGroup",
                                                                      animator),
                          bind_method<&NetworkedAnimator::
                                          set_transformation_group>("setTransformationGroup",
                                                                    animator),
                          bind_method<&NetworkedAnimator::
                                          get_transformation_group>("getTransformationGroup",
                                                                    animator));
    if (!transforms)
        return std::unexpected(std::move(transforms.error()));
    if (auto result = detail::register_animator_local_transformation_callbacks(callbacks, animator);
        !result)
        return std::unexpected(std::move(result.error()));

    auto effects =
        callbacks
            .register_all(bind_method<&NetworkedAnimator::
                                          set_particle_emitter_active>("setParticleEmitterActive",
                                                                       animator),
                          bind_method<&NetworkedAnimator::
                                          set_particle_emitter_emission_rate>("setParticleEmitterEm"
                                                                              "issionRate",
                                                                              animator),
                          bind_method<
                              &NetworkedAnimator::
                                  set_particle_emitter_burst_count>("setParticleEmitterBurstCount",
                                                                    animator),
                          bind_method<&NetworkedAnimator::
                                          set_particle_emitter_offset_region>("setParticleEmitterOf"
                                                                              "fsetRegion",
                                                                              animator),
                          bind_method<
                              &NetworkedAnimator::burst_particle_emitter>("burstParticleEmitter",
                                                                          animator),
                          bind_method<&NetworkedAnimator::set_light_active>("setLightActive",
                                                                            animator),
                          bind_method<&NetworkedAnimator::set_light_position>("setLightPosition",
                                                                              animator),
                          bind_method<&NetworkedAnimator::set_light_color>("setLightColor",
                                                                           animator),
                          bind_method<
                              &NetworkedAnimator::set_light_point_angle>("setLightPointAngle",
                                                                         animator),
                          bind_method<&NetworkedAnimator::has_sound>("hasSound", animator),
                          bind_method<&NetworkedAnimator::set_sound_pool>("setSoundPool", animator),
                          bind_method<&NetworkedAnimator::set_sound_position>("setSoundPosition",
                                                                              animator),
                          bind_callback("playSound",
                                        [&animator](String const& sound, std::optional<int> loops) {
                                            return animator.play_sound(sound, loops.value_or(0));
                                        }),
                          bind_callback("setSoundVolume",
                                        [&animator](String const& sound, float volume,
                                                    std::optional<float> rampTime) {
                                            return animator.set_sound_volume(sound, volume,
                                                                             rampTime.value_or(0));
                                        }),
                          bind_callback("setSoundPitch",
                                        [&animator](String const& sound, float pitch,
                                                    std::optional<float> rampTime) {
                                            return animator
                                                .set_sound_pitch_multiplier(sound, pitch,
                                                                            rampTime.value_or(0));
                                        }),
                          bind_callback("stopAllSounds",
                                        [&animator](String const& sound,
                                                    std::optional<float> rampTime) {
                                            return animator.stop_all_sounds(sound,
                                                                            rampTime.value_or(
                                                                                0.0f));
                                        }),
                          bind_method<&NetworkedAnimator::set_effect_enabled>("setEffectActive",
                                                                              animator));
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (auto result = detail::register_animator_part_query_callbacks(callbacks, animator); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = detail::register_animator_drawable_callbacks(callbacks, animator); !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

}  // namespace Star
