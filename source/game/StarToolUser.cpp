import star.json;
import star.id_map;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.message_types;
import star.strong_typedef;
import star.vector;
import star.color;
import star.string;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.optional;
import star.audio;
import star.map;
import star.set;
import std;
import star.format;
import star.rpc_promise;
import star.math_common;
import star.random;
import star.periodic;
import star.periodic_function;
import star.lua;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.a_star;
import star.spline;

import star.lua_root;
import star.lua_components;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.networked_animator;
import star.object;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.humanoid;
import star.status_types;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.drawable;
import star.entity_rendering_types;
import star.entity;
import star.collision_block;
import star.force_regions;
import star.physics_entity;

import star.tool_user;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;
import star.status_effect_item;
import star.effect_source_item;
import star.previewable_item;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.fireable_item;
import star.swingable_item;
import star.armors;
import star.mixer;
import star.animation;
import star.particle;
import star.entity_rendering;
import star.renderable_item;
import star.non_rotated_drawables_item;
import star.beam_item;
import star.durability_item;
import star.pointable_item;
import star.net_compatibility;
struct PreviewTile;
import star.preview_tile_tool;
import star.tools;
import star.activatable_item;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.world;
import star.lua_actor_movement_component;
import star.stat_collection;
import star.status_effect_database;
import star.status_controller;

import star.inspection_tool;
import star.active_item;
import star.flashlight;
import star.object_item;
import star.item_database;
import star.object_database;
import star.versioning_database;

import star.effect_emitter;

import star.light_source;

import star.net_element;

import star.algorithm;
namespace Star {

ToolUser::ToolUser(Root& root)
    : root_(root),
      beamGunRadius_(),
      beamGunGlowBorder_(),
      objectPreviewInnerAlpha_(),
      objectPreviewOuterAlpha_(),
      user_(),
      primaryHandItem_(root),
      altHandItem_(root),
      fireMain_(),
      fireAlt_(),
      edgeTriggeredMain_(),
      edgeTriggeredAlt_(),
      edgeSuppressedMain_(),
      edgeSuppressedAlt_(),
      suppress_() {
    // Resource loading is performed by initialize(), after non-failing state setup.

    float fixedPointBase = 1.f / 60.f;
    primaryFireTimerNetState_.set_fixed_point_base(fixedPointBase);
    altFireTimerNetState_.set_fixed_point_base(fixedPointBase);
    primaryTimeFiringNetState_.set_fixed_point_base(fixedPointBase);
    altTimeFiringNetState_.set_fixed_point_base(fixedPointBase);

    auto interpolateTimer = [](double offset, double min, double max) -> double {
        if (max > min)
            return min + offset * (max - min);
        else
            return max;
    };

    primaryFireTimerNetState_.set_interpolator(interpolateTimer);
    altFireTimerNetState_.set_interpolator(interpolateTimer);
    primaryTimeFiringNetState_.set_interpolator(interpolateTimer);
    altTimeFiringNetState_.set_interpolator(interpolateTimer);
}

[[nodiscard]] std::expected<std::shared_ptr<ToolUser>, StarException> ToolUser::create(Root& root) {
    auto user = std::shared_ptr<ToolUser>(new ToolUser(root));
    auto initialized = user->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return user;
}

[[nodiscard]] std::expected<void, StarException> ToolUser::initialize_() {
    for (auto element :
         std::initializer_list<std::reference_wrapper<NetElement>>{primaryHandItem_, altHandItem_,
                                                                   primaryFireTimerNetState_,
                                                                   altFireTimerNetState_,
                                                                   primaryTimeFiringNetState_,
                                                                   altTimeFiringNetState_,
                                                                   primaryItemActiveNetState_,
                                                                   altItemActiveNetState_}) {
        auto added = add_net_element(element);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    auto assets = root_.get().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/player.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto radius = config->get_float("initialBeamGunRadius");
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    auto border = config->get_int("previewGlowBorder");
    if (!border)
        return std::unexpected(std::move(border.error()));
    auto inner = config->get_float("objectPreviewInnerAlpha");
    if (!inner)
        return std::unexpected(std::move(inner.error()));
    auto outer = config->get_float("objectPreviewOuterAlpha");
    if (!outer)
        return std::unexpected(std::move(outer.error()));
    beamGunRadius_ = *radius;
    beamGunGlowBorder_ = *border;
    objectPreviewInnerAlpha_ = *inner;
    objectPreviewOuterAlpha_ = *outer;
    return {};
}

[[nodiscard]] std::expected<Json, StarException> ToolUser::disk_store() const {
    JsonObject data;
    auto versioning = root_.get().versioning_database();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    for (auto const& entry :
         {std::pair{std::string_view("primaryHandItem"), primaryHandItem_.get()},
          {"altHandItem", altHandItem_.get()}}) {
        if (entry.second) {
            auto stored = entry.second->descriptor().disk_store(**versioning);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            data[entry.first] = std::move(*stored);
        }
    }
    return data;
}

[[nodiscard]] std::expected<void, StarException> ToolUser::disk_load(Json const& store) {
    auto database = root_.get().item_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto primaryJson = store.get("primaryHandItem", {});
    if (!primaryJson)
        return std::unexpected(std::move(primaryJson.error()));
    auto primary = (*database)->disk_load(*primaryJson);
    if (!primary)
        return std::unexpected(std::move(primary.error()));
    auto altJson = store.get("altHandItem", {});
    if (!altJson)
        return std::unexpected(std::move(altJson.error()));
    auto alt = (*database)->disk_load(*altJson);
    if (!alt)
        return std::unexpected(std::move(alt.error()));
    auto primarySet = primaryHandItem_.set(std::move(*primary));
    if (!primarySet)
        return std::unexpected(std::move(primarySet.error()));
    return altHandItem_.set(std::move(*alt));
}

std::shared_ptr<Item> ToolUser::primary_hand_item() const {
    return primaryHandItem_.get();
}

std::shared_ptr<Item> ToolUser::alt_hand_item() const {
    return altHandItem_.get();
}

ItemDescriptor ToolUser::primary_hand_item_descriptor() const {
    if (primaryHandItem_.get())
        return primaryHandItem_.get()->descriptor();
    return {};
}

ItemDescriptor ToolUser::alt_hand_item_descriptor() const {
    if (altHandItem_.get())
        return altHandItem_.get()->descriptor();
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::init(ToolUserEntity& user) {
    user_ = std::ref(user);
    auto primary = init_primary_hand_item_();
    if (!primary)
        return std::unexpected(std::move(primary.error()));
    if (!item_safe_two_handed(primaryHandItem_.get()))
        return init_alt_hand_item_();
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::uninit() {
    user_.reset();
    auto primary = uninit_item_(primaryHandItem_.get());
    if (!primary)
        return std::unexpected(std::move(primary.error()));
    return uninit_item_(altHandItem_.get());
}

std::expected<void, StarException> ToolUser::append_light_sources(List<LightSource>& lights,
                                                                  float interpolation) const {
    if (suppress_.get() || !user_)
        return {};

    auto firstLight = lights.size();
    auto rollback = make_scope_exit([&] { lights.resize(firstLight); });
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        auto itemRef = optional_ref(item);
        if (auto active = as_ref<ActiveItem>(itemRef)) {
            if (auto result = active->get().append_light_sources(lights, interpolation); !result)
                return std::unexpected(std::move(result.error()));
        }
        if (auto flashlight = as_ref<Flashlight>(itemRef)) {
            if (auto result = flashlight->get().append_light_sources(lights); !result)
                return std::unexpected(std::move(result.error()));
        }
        if (auto inspection = as_ref<InspectionTool>(itemRef)) {
            if (auto result = inspection->get().append_light_sources(lights); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    rollback.release();
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::effects(EffectEmitter& emitter) const {
    if (suppress_.get())
        return {};

    for (auto const& entry : {std::pair{std::string_view("primary"), primaryHandItem_.get()},
                              {"alt", altHandItem_.get()}}) {
        if (auto item = as<EffectSourceItem>(entry.second)) {
            auto sources = item->effect_sources();
            if (!sources)
                return std::unexpected(std::move(sources.error()));
            emitter.add_effect_sources(entry.first, std::move(*sources));
        }
    }
    return {};
}

[[nodiscard]] std::expected<List<PersistentStatusEffect>, StarException>
ToolUser::status_effects() const {
    if (suppress_.get())
        return List<PersistentStatusEffect>();
    List<PersistentStatusEffect> effects;
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        if (!is<ArmorItem>(item)) {
            if (auto source = as<StatusEffectItem>(item)) {
                auto status = source->status_effects();
                if (!status)
                    return std::unexpected(std::move(status.error()));
                effects.append_range(*status);
            }
        }
    }
    return effects;
}

[[nodiscard]] std::expected<std::optional<float>, StarException> ToolUser::tool_radius() const {
    if (suppress_.get())
        return std::optional<float>();
    if (is<BeamItem>(primaryHandItem_.get()) || is<BeamItem>(altHandItem_.get()) ||
        is<WireTool>(primaryHandItem_.get()) || is<WireTool>(altHandItem_.get())) {
        auto radius = beam_gun_radius();
        if (!radius)
            return std::unexpected(std::move(radius.error()));
        return std::optional<float>(*radius);
    }
    return std::optional<float>();
}

[[nodiscard]] std::expected<List<Drawable>, StarException>
ToolUser::render_object_previews(Vec2F aimPosition, Direction walkingDirection, bool inToolRange,
                                 Color favoriteColor) {
    if (suppress_.get() || !user_)
        return {};

    auto generate = [&](ObjectItem const& item) -> std::expected<List<Drawable>, StarException> {
        auto database = root_.get().object_database();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto world = user_->get().world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        auto name = item.object_name();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parameters = item.object_parameters();
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto preview =
            (*database)->cursor_hint_drawables(world->get(), *name, Vec2I(aimPosition.floor()),
                                               walkingDirection, *parameters, inToolRange);
        if (!preview)
            return std::unexpected(std::move(preview.error()));

        Color opacityMask = Color::PALETTE_WHITE;
        auto opacity = item.get_appropriate_opacity();
        if (!opacity)
            return std::unexpected(std::move(opacity.error()));
        opacityMask.set_alpha_f(*opacity);
        if (!inToolRange || !preview->placeable)
            favoriteColor.set_hue(0.0f);
        favoriteColor.set_alpha_f(objectPreviewOuterAlpha_);
        Color nearWhite = favoriteColor;
        nearWhite.set_value(1 - (1 - nearWhite.value()) / 5);
        nearWhite.set_saturation(nearWhite.saturation() / 5);
        nearWhite.set_alpha_f(objectPreviewInnerAlpha_);
        ImageOperation op = BorderImageOperation{beamGunGlowBorder_, nearWhite.to_rgba(),
                                                 favoriteColor.to_rgba(), false, false};

        auto imageMetadata = root_.get().image_metadata_database();
        if (!imageMetadata)
            return std::unexpected(std::move(imageMetadata.error()));
        auto operation = image_operation_to_string(op);
        for (Drawable& drawable : preview->drawables) {
            if (drawable.is_image()) {
                auto applied =
                    drawable.image_part().add_directives(**imageMetadata, operation, true);
                if (!applied)
                    return std::unexpected(std::move(applied.error()));
            }
            drawable.color = opacityMask;
        }
        return std::move(preview->drawables);
    };

    if (auto primary = as<ObjectItem>(primaryHandItem_.get()))
        return generate(*primary);
    if (auto alternate = as<ObjectItem>(altHandItem_.get()))
        return generate(*alternate);
    return {};
}

void ToolUser::setup_humanoid_hand_item_pose_(Humanoid& humanoid) const {
    humanoid.set_hand_frame_overrides(ToolHand::Primary, "", "");
    humanoid.set_hand_frame_overrides(ToolHand::Alt, "", "");
    if (suppress_.get() || !user_)
        return;
    auto setupHand = [&](bool primary) {
        auto const& item = primary ? primaryHandItem_.get() : altHandItem_.get();
        auto setFrames = [&](String const& backFrame, String const& frontFrame, bool twoHanded) {
            ToolHand hand = primary || twoHanded ? ToolHand::Primary : ToolHand::Alt;
            humanoid.set_hand_frame_overrides(hand, backFrame, frontFrame);
        };
        if (auto swing = as<SwingableItem>(item)) {
            setFrames(swing->get_arm_frame(), swing->get_arm_frame(), item->two_handed());
        } else if (as<PointableItem>(item)) {
            setFrames("", "", item->two_handed());
        } else if (auto active = as<ActiveItem>(item)) {
            setFrames(active->back_arm_frame().value_or(String{}),
                      active->front_arm_frame().value_or(String{}), active->two_handed_grip());
        } else {
            setFrames("", "", false);
        }
    };
    setupHand(true);
    if (!item_safe_two_handed(primaryHandItem_.get()))
        setupHand(false);
}

[[nodiscard]] std::expected<std::optional<Direction>, StarException>
ToolUser::setup_humanoid_hand_items(Humanoid& humanoid, Vec2F position, Vec2F aimPosition) const {
    setup_humanoid_hand_item_pose_(humanoid);
    if (suppress_.get() || !user_) {
        humanoid.set_hand_parameters(ToolHand::Primary, false, 0.0f, 0.0f, false, false, false);
        humanoid.set_hand_parameters(ToolHand::Alt, false, 0.0f, 0.0f, false, false, false);
        return {};
    }

    auto inner = [&](bool primary) -> std::expected<std::optional<Direction>, StarException> {
        std::optional<Direction> overrideFacingDirection;

        auto setRotation = [&](bool holdingItem, float angle, float itemAngle, bool twoHanded,
                               bool recoil, bool outsideOfHand) {
            ToolHand hand = primary || twoHanded ? ToolHand::Primary : ToolHand::Alt;
            humanoid.set_hand_parameters(hand, holdingItem, angle, itemAngle, twoHanded, recoil,
                                         outsideOfHand);
        };

        std::shared_ptr<Item> handItem = primary ? primaryHandItem_.get() : altHandItem_.get();

        auto world = user_->get().world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        auto angleSide =
            get_angle_side(world->get().geometry().diff(aimPosition, position).angle());

        if (auto swingItem = as<SwingableItem>(handItem)) {
            auto angle = swingItem->get_angle_dir(angleSide.first, angleSide.second);
            if (!angle)
                return std::unexpected(std::move(angle.error()));
            auto itemAngle = swingItem->get_item_angle(angleSide.first);
            if (!itemAngle)
                return std::unexpected(std::move(itemAngle.error()));
            bool handedness = handItem->two_handed();
            setRotation(true, *angle, *itemAngle, handedness, false, false);
            overrideFacingDirection = angleSide.second;

        } else if (auto pointableItem = as<PointableItem>(handItem)) {
            auto angle = pointableItem->get_angle_dir(angleSide.first, angleSide.second);
            if (!angle)
                return std::unexpected(std::move(angle.error()));
            setRotation(true, *angle, *angle, handItem->two_handed(), false, false);
            overrideFacingDirection = angleSide.second;

        } else if (auto activeItem = as<ActiveItem>(handItem)) {
            setRotation(activeItem->holding_item(), activeItem->arm_angle(),
                        activeItem->arm_angle(), activeItem->two_handed_grip(),
                        activeItem->recoil(), activeItem->outside_of_hand());
            if (auto fd = activeItem->facing_direction())
                overrideFacingDirection = *fd;

        } else if (auto beamItem = as<BeamItem>(handItem)) {
            auto angle = beamItem->get_angle(angleSide.first);
            if (!angle)
                return std::unexpected(std::move(angle.error()));
            setRotation(true, *angle, *angle, false, false, false);
            overrideFacingDirection = angleSide.second;

        } else {
            setRotation(false, 0.0f, 0.0f, false, false, false);
        }

        return overrideFacingDirection;
    };

    auto primaryFacing = inner(true);
    if (!primaryFacing)
        return std::unexpected(std::move(primaryFacing.error()));
    auto overrideFacingDirection = *primaryFacing;
    if (item_safe_two_handed(primaryHandItem_.get())) {
        humanoid.set_hand_parameters(ToolHand::Alt, false, 0.0f, 0.0f, false, false, false);
    } else {
        auto altFacing = inner(false);
        if (!altFacing)
            return std::unexpected(std::move(altFacing.error()));
        if (!overrideFacingDirection)
            overrideFacingDirection = *altFacing;
    }
    return overrideFacingDirection;
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::setup_humanoid_hand_item_drawables(Humanoid& humanoid, float interpolation) const {
    if (suppress_.get() || !user_) {
        humanoid.set_hand_drawables(ToolHand::Primary, {});
        humanoid.set_hand_drawables(ToolHand::Alt, {});
        humanoid.set_hand_non_rotated_drawables(ToolHand::Primary, {});
        humanoid.set_hand_non_rotated_drawables(ToolHand::Alt, {});
        return {};
    }

    auto inner = [&](bool primary) -> std::expected<void, StarException> {
        auto setRotated = [&](List<Drawable> drawables, bool twoHanded) {
            if (primary || twoHanded) {
                humanoid.set_hand_drawables(ToolHand::Primary, std::move(drawables));
            } else {
                humanoid.set_hand_drawables(ToolHand::Alt, std::move(drawables));
            }
        };

        auto setNonRotated = [&](List<Drawable> drawables) {
            if (primary)
                humanoid.set_hand_non_rotated_drawables(ToolHand::Primary, std::move(drawables));
            else
                humanoid.set_hand_non_rotated_drawables(ToolHand::Alt, std::move(drawables));
        };

        std::shared_ptr<Item> handItem = primary ? primaryHandItem_.get() : altHandItem_.get();

        if (auto swingItem = as<SwingableItem>(handItem)) {
            auto drawables = swingItem->drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), handItem->two_handed());

        } else if (auto pointableItem = as<PointableItem>(handItem)) {
            auto drawables = pointableItem->drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), handItem->two_handed());

        } else if (auto activeItem = as<ActiveItem>(handItem)) {
            auto drawables = activeItem->hand_drawables(interpolation);
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), activeItem->two_handed_grip());

        } else if (auto beamItem = as<BeamItem>(handItem)) {
            auto drawables = beamItem->drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), false);

        } else {
            setRotated({}, false);
        }

        if (auto drawItem = as<NonRotatedDrawablesItem>(handItem)) {
            auto drawables = drawItem->non_rotated_drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setNonRotated(std::move(*drawables));
        } else
            setNonRotated({});
        return {};
    };

    auto primary = inner(true);
    if (!primary)
        return std::unexpected(std::move(primary.error()));
    if (item_safe_two_handed(primaryHandItem_.get())) {
        humanoid.set_hand_drawables(ToolHand::Alt, {});
        humanoid.set_hand_non_rotated_drawables(ToolHand::Alt, {});
    } else {
        auto alt = inner(false);
        if (!alt)
            return std::unexpected(std::move(alt.error()));
    }
    return {};
}

[[nodiscard]] std::expected<bool, StarException>
ToolUser::query_shield_hit(DamageSource const& source) const {
    if (suppress_.get() || !user_)
        return false;
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        if (auto tool = as<ToolUserItem>(item)) {
            auto polygons = tool->shield_polys();
            if (!polygons)
                return std::unexpected(std::move(polygons.error()));
            for (auto poly : *polygons) {
                poly.translate(user_->get().position());
                auto world = user_->get().world();
                if (!world)
                    return std::unexpected(std::move(world.error()));
                auto hit = source.intersects_with_poly(world->get().geometry(), poly);
                if (!hit)
                    return std::unexpected(std::move(hit.error()));
                if (*hit)
                    return true;
            }
        }
    }
    return false;
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::tick(float dt, bool shifting, HashSet<MoveControlType> const& moves) {
    if (auto toolUserItem = as<ToolUserItem>(primaryHandItem_.get())) {
        FireMode fireMode = FireMode::None;
        if (!suppress_.get()) {
            if (fireMain_)
                fireMode = FireMode::Primary;
            else if (fireAlt_ && primaryHandItem_.get()->two_handed())
                fireMode = FireMode::Alt;
        }
        auto updated = toolUserItem->update(dt, fireMode, shifting, moves);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    if (!primaryHandItem_.get() || !primaryHandItem_.get()->two_handed()) {
        if (auto toolUserItem = as<ToolUserItem>(altHandItem_.get())) {
            FireMode fireMode = FireMode::None;
            if (!suppress_.get() && fireAlt_)
                fireMode = FireMode::Primary;
            auto updated = toolUserItem->update(dt, fireMode, shifting, moves);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
        }
    }

    bool edgeTriggeredMain = edgeTriggeredMain_;
    edgeTriggeredMain_ = false;
    bool edgeTriggeredAlt = edgeTriggeredAlt_;
    edgeTriggeredAlt_ = false;

    bool edgeSuppressedMain = edgeSuppressedMain_;
    edgeSuppressedMain_ = false;
    bool edgeSuppressedAlt = edgeSuppressedAlt_;
    edgeSuppressedAlt_ = false;

    if (!suppress_.get()) {
        if (item_safe_two_handed(primaryHandItem_.get()) && (fireMain_ || fireAlt_)) {
            std::shared_ptr<FireableItem> fireableItem = as<FireableItem>(primaryHandItem_.get());
            if (fireableItem) {
                FireMode mode;
                if (fireMain_)
                    mode = FireMode::Primary;
                else
                    mode = FireMode::Alt;
                auto fired =
                    fireableItem->fire(mode, shifting, edgeTriggeredMain || edgeTriggeredAlt);
                if (!fired)
                    return std::unexpected(std::move(fired.error()));
            }
            std::shared_ptr<ActivatableItem> activatableItem =
                as<ActivatableItem>(primaryHandItem_.get());
            if (activatableItem && activatableItem->usable()) {
                auto activated = activatableItem->activate();
                if (!activated)
                    return std::unexpected(std::move(activated.error()));
            }
        } else if (edgeSuppressedMain ||
                   (item_safe_two_handed(primaryHandItem_.get()) && edgeSuppressedAlt)) {
            std::shared_ptr<FireableItem> fireableItem = as<FireableItem>(primaryHandItem_.get());
            if (fireableItem) {
                FireMode mode = FireMode::Primary;
                auto ended = fireableItem->end_fire(mode, shifting);
                if (!ended)
                    return std::unexpected(std::move(ended.error()));
            }

            if (fireAlt_) {
                std::shared_ptr<FireableItem> fireableItem = as<FireableItem>(altHandItem_.get());
                if (fireableItem) {
                    auto fired = fireableItem->fire(FireMode::Alt, shifting, edgeTriggeredAlt);
                    if (!fired)
                        return std::unexpected(std::move(fired.error()));
                }
                std::shared_ptr<ActivatableItem> activatableItem =
                    as<ActivatableItem>(altHandItem_.get());
                if (activatableItem && activatableItem->usable()) {
                    auto activated = activatableItem->activate();
                    if (!activated)
                        return std::unexpected(std::move(activated.error()));
                }
            }

        } else if (edgeSuppressedAlt) {
            std::shared_ptr<FireableItem> fireableItem = as<FireableItem>(altHandItem_.get());
            if (fireableItem) {
                FireMode mode = FireMode::Alt;
                auto ended = fireableItem->end_fire(mode, shifting);
                if (!ended)
                    return std::unexpected(std::move(ended.error()));
            }

            if (fireMain_) {
                std::shared_ptr<FireableItem> fireableItem =
                    as<FireableItem>(primaryHandItem_.get());
                if (fireableItem) {
                    auto fired = fireableItem->fire(FireMode::Primary, shifting, edgeTriggeredMain);
                    if (!fired)
                        return std::unexpected(std::move(fired.error()));
                }
                std::shared_ptr<ActivatableItem> activatableItem =
                    as<ActivatableItem>(primaryHandItem_.get());
                if (activatableItem && activatableItem->usable()) {
                    auto activated = activatableItem->activate();
                    if (!activated)
                        return std::unexpected(std::move(activated.error()));
                }
            }

        } else {
            if (fireMain_) {
                std::shared_ptr<FireableItem> fireableItem =
                    as<FireableItem>(primaryHandItem_.get());
                if (fireableItem) {
                    auto fired = fireableItem->fire(FireMode::Primary, shifting, edgeTriggeredMain);
                    if (!fired)
                        return std::unexpected(std::move(fired.error()));
                }
                std::shared_ptr<ActivatableItem> activatableItem =
                    as<ActivatableItem>(primaryHandItem_.get());
                if (activatableItem && activatableItem->usable()) {
                    auto activated = activatableItem->activate();
                    if (!activated)
                        return std::unexpected(std::move(activated.error()));
                }
            }
            if (fireAlt_) {
                std::shared_ptr<FireableItem> fireableItem = as<FireableItem>(altHandItem_.get());
                if (fireableItem) {
                    auto fired = fireableItem->fire(FireMode::Alt, shifting, edgeTriggeredAlt);
                    if (!fired)
                        return std::unexpected(std::move(fired.error()));
                }
                std::shared_ptr<ActivatableItem> activatableItem =
                    as<ActivatableItem>(altHandItem_.get());
                if (activatableItem && activatableItem->usable()) {
                    auto activated = activatableItem->activate();
                    if (!activated)
                        return std::unexpected(std::move(activated.error()));
                }
            }
        }
    }
    if (auto beam = as_ref<BeamItem>(optional_ref(primaryHandItem_.get()))) {
        auto updated = beam->get().update_beam_effects(!suppress_.get());
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    if (auto beam = as_ref<BeamItem>(optional_ref(altHandItem_.get()))) {
        auto updated = beam->get().update_beam_effects(
            !suppress_.get() && !item_safe_two_handed(primaryHandItem_.get()));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    return {};
}

void ToolUser::begin_primary_fire() {
    if (!fireMain_)
        edgeTriggeredMain_ = true;
    fireMain_ = true;
}

void ToolUser::begin_alt_fire() {
    if (!fireAlt_)
        edgeTriggeredAlt_ = true;
    fireAlt_ = true;
}

void ToolUser::end_primary_fire() {
    if (fireMain_)
        edgeSuppressedMain_ = true;
    fireMain_ = false;
}

void ToolUser::end_alt_fire() {
    if (fireAlt_)
        edgeSuppressedAlt_ = true;
    fireAlt_ = false;
}

bool ToolUser::firing_primary() const {
    return fireMain_;
}

bool ToolUser::firing_alt() const {
    return fireAlt_;
}

[[nodiscard]] std::expected<List<DamageSource>, StarException> ToolUser::damage_sources() const {
    if (suppress_.get())
        return {};

    List<DamageSource> ds;
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        if (auto toolItem = as<ToolUserItem>(item)) {
            auto sources = toolItem->damage_sources();
            if (!sources)
                return std::unexpected(std::move(sources.error()));
            ds.append_range(*sources);
        }
    }
    return ds;
}

[[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException>
ToolUser::force_regions() const {
    List<PhysicsForceRegion> forces;
    if (!suppress_.get()) {
        for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
            if (auto tool = as<ToolUserItem>(item)) {
                auto regions = tool->force_regions();
                if (!regions)
                    return std::unexpected(std::move(regions.error()));
                if (forces.empty())
                    forces = std::move(*regions);
                else
                    forces.append_range(std::move(*regions));
            }
        }
    }
    return forces;
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::collect_render_events(RenderCallback& renderCallback) {
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        if (auto active = as<ActiveItem>(item)) {
            auto audio = active->pull_new_audios();
            if (!audio)
                return std::unexpected(std::move(audio.error()));
            auto particles = active->pull_new_particles();
            if (!particles)
                return std::unexpected(std::move(particles.error()));
            if (!suppress_.get()) {
                auto audioAdded = renderCallback.add_audios(std::move(*audio));
                if (!audioAdded)
                    return std::unexpected(std::move(audioAdded.error()));
                auto particlesAdded = renderCallback.add_particles(std::move(*particles));
                if (!particlesAdded)
                    return std::unexpected(std::move(particlesAdded.error()));
            }
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::render(RenderCallback& renderCallback,
                                                                  bool, bool shifting,
                                                                  EntityRenderLayer renderLayer) {
    if (suppress_.get())
        return {};
    auto preview = as<PreviewTileTool>(primaryHandItem_.get());
    if (!preview)
        preview = as<PreviewTileTool>(altHandItem_.get());
    if (preview) {
        auto tiles = preview->preview_tiles(shifting);
        if (!tiles)
            return std::unexpected(std::move(tiles.error()));
        auto added = renderCallback.add_tile_previews(std::move(*tiles));
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        if (auto renderable = as<RenderableItem>(item)) {
            auto rendered = renderable->render(renderCallback, renderLayer);
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
        }
    }
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        if (auto active = as<ActiveItem>(item)) {
            auto drawables = active->entity_drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            for (auto& drawable : *drawables) {
                auto added = renderCallback.add_drawable(std::move(drawable.first),
                                                         drawable.second.value_or(renderLayer));
                if (!added)
                    return std::unexpected(std::move(added.error()));
            }
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::set_items(std::shared_ptr<Item> newPrimaryHandItem,
                    std::shared_ptr<Item> newAltHandItem) {
    if (item_safe_two_handed(newPrimaryHandItem))
        newAltHandItem = {};

    if (suppress_.get()) {
        newPrimaryHandItem = {};
        newAltHandItem = {};
    }

    // Only skip if BOTH items match, to easily handle the edge cases where the
    // primary and alt hands are swapped or share a pointer, to make sure both
    // items end up initialized at the end.
    if (newPrimaryHandItem == primaryHandItem_.get() && newAltHandItem == altHandItem_.get())
        return {};

    auto primaryUninit = uninit_item_(primaryHandItem_.get());
    if (!primaryUninit)
        return std::unexpected(std::move(primaryUninit.error()));
    auto altUninit = uninit_item_(altHandItem_.get());
    if (!altUninit)
        return std::unexpected(std::move(altUninit.error()));

    // Cancel held fire if we switch primary / alt hand items, to prevent
    // accidentally triggering a switched item without a new edge trigger.

    if (primaryHandItem_.get() != newPrimaryHandItem) {
        fireMain_ = false;
        fireAlt_ = false;
    }

    if (altHandItem_.get() != newAltHandItem)
        fireAlt_ = false;

    auto primarySet = primaryHandItem_.set(std::move(newPrimaryHandItem));
    if (!primarySet)
        return std::unexpected(std::move(primarySet.error()));
    auto altSet = altHandItem_.set(std::move(newAltHandItem));
    if (!altSet)
        return std::unexpected(std::move(altSet.error()));
    auto primaryInit = init_primary_hand_item_();
    if (!primaryInit)
        return std::unexpected(std::move(primaryInit.error()));
    return init_alt_hand_item_();
}

void ToolUser::suppress_items(bool suppress) {
    suppress_.set(suppress);
}

[[nodiscard]] MessageResponseResult
ToolUser::receive_message(String const& message, bool localMessage, JsonArray const& args) {
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        if (auto active = as<ActiveItem>(item)) {
            auto result = active->receive_message(message, localMessage, args);
            if (!result || *result)
                return result;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::expected<float, StarException> ToolUser::beam_gun_radius() const {
    auto bonus =
        user_->get().status_controller().status_property("bonusBeamGunRadius", 0).to_float();
    if (!bonus)
        return std::unexpected(std::move(bonus.error()));
    return beamGunRadius_ + *bonus;
}

ToolUser::NetItem::NetItem(Root& root) : root_(root) {}

void ToolUser::NetItem::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    netVersion_ = version;
    itemDescriptor_.init_net_version(netVersion_);
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
        netItem->get().init_net_version(netVersion_);
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    const_cast<NetItem&>(*this).update_item_descriptor_();
    auto descriptor = itemDescriptor_.net_store(ds, rules);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
        return netItem->get().net_store(ds, rules);
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    auto descriptor = itemDescriptor_.net_load(ds, rules);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    auto database = root_.get().item_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto loaded = (*database)->load_item(itemDescriptor_.get(), item_);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    if (*loaded) {
        newItem_ = true;
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
            netItem->get().init_net_version(netVersion_);
            if (netInterpolationEnabled_) {
                auto enabled = netItem->get().enable_net_interpolation(netExtrapolationHint_);
                if (!enabled)
                    return std::unexpected(std::move(enabled.error()));
            }
        }
    }
    // Initialization/interpolation are virtual calls and may replace the item.
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
        return netItem->get().net_load(ds, rules);
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::enable_net_interpolation(float hint) {
    netInterpolationEnabled_ = true;
    netExtrapolationHint_ = hint;
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
        return netItem->get().enable_net_interpolation(hint);
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::NetItem::disable_net_interpolation() {
    netInterpolationEnabled_ = false;
    netExtrapolationHint_ = 0;
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
        return netItem->get().disable_net_interpolation();
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::tick_net_interpolation(float dt) {
    if (netInterpolationEnabled_)
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
            return netItem->get().tick_net_interpolation(dt);
    return {};
}

[[nodiscard]] std::expected<bool, StarException>
ToolUser::NetItem::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                   NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return false;
    bool deltaWritten = false;
    const_cast<NetItem&>(*this).update_item_descriptor_();
    buffer_.clear();
    auto descriptor = itemDescriptor_.write_net_delta(buffer_, fromVersion, rules);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    if (*descriptor) {
        deltaWritten = true;
        auto code = ds.write<std::uint8_t>(1);
        if (!code)
            return std::unexpected(std::move(code.error()));
        auto bytes = ds.write_bytes(buffer_.data());
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
            auto code = ds.write<std::uint8_t>(2);
            if (!code)
                return std::unexpected(std::move(code.error()));
            auto stored = netItem->get().net_store(ds, rules);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
        }
    }
    // Stream callbacks and virtual net_store may replace the item before its delta.
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
        buffer_.clear();
        auto delta = netItem->get().write_net_delta(buffer_, fromVersion, rules);
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        if (*delta) {
            deltaWritten = true;
            auto code = ds.write<std::uint8_t>(3);
            if (!code)
                return std::unexpected(std::move(code.error()));
            auto bytes = ds.write_bytes(buffer_.data());
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
        }
    }
    if (deltaWritten) {
        auto code = ds.write<std::uint8_t>(0);
        if (!code)
            return std::unexpected(std::move(code.error()));
    }
    return deltaWritten;
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::read_net_delta(DataStream& ds, float interpolationTime,
                                  NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    while (true) {
        auto code = ds.read<std::uint8_t>();
        if (!code)
            return std::unexpected(std::move(code.error()));
        if (*code == 0)
            break;
        else if (*code == 1) {
            auto descriptor = itemDescriptor_.read_net_delta(ds, 0.0f, rules);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            if (!item_ || !item_->matches(itemDescriptor_.get(), true)) {
                auto database = root_.get().item_database();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto loaded = (*database)->load_item(itemDescriptor_.get(), item_);
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                if (*loaded) {
                    newItem_ = true;
                    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
                        netItem->get().init_net_version(netVersion_);
                        if (netInterpolationEnabled_) {
                            auto enabled =
                                netItem->get().enable_net_interpolation(netExtrapolationHint_);
                            if (!enabled)
                                return std::unexpected(std::move(enabled.error()));
                        }
                    }
                }
            }
        } else if (*code == 2 || *code == 3) {
            auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt;
            if (!netItem)
                return std::unexpected(
                    IOException("Server/Client disagreement about whether an Item is a NetElement "
                                "in NetItem::read_net_delta"));
            auto loaded = *code == 2 ? netItem->get().net_load(ds, rules)
                                     : netItem->get().read_net_delta(ds, interpolationTime, rules);
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
        } else
            return std::unexpected(IOException("Improper code received in NetItem::readDelta"));
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::NetItem::blank_net_delta(float time) {
    if (netInterpolationEnabled_)
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
            return netItem->get().blank_net_delta(time);
    return {};
}

std::shared_ptr<Item> const& ToolUser::NetItem::get() const {
    return item_;
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::set(std::shared_ptr<Item> item) {
    if (item_ != item) {
        item_ = std::move(item);
        newItem_ = true;
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
            netItem->get().init_net_version(netVersion_);
            auto interpolation =
                netInterpolationEnabled_
                    ? netItem->get().enable_net_interpolation(netExtrapolationHint_)
                    : netItem->get().disable_net_interpolation();
            if (!interpolation)
                return std::unexpected(std::move(interpolation.error()));
        }
        update_item_descriptor_();
    }
    return {};
}

bool ToolUser::NetItem::pull_new_item() {
    return std::exchange(newItem_, false);
}

void ToolUser::NetItem::update_item_descriptor_() {
    if (item_)
        itemDescriptor_.set(item_->descriptor());
    else
        itemDescriptor_.set(ItemDescriptor());
}

[[nodiscard]] std::expected<void, StarException> ToolUser::init_primary_hand_item_() {
    if (user_ && primaryHandItem_.get()) {
        if (auto tool = as<ToolUserItem>(primaryHandItem_.get())) {
            auto initialized = tool->init(user_->get(), ToolHand::Primary);
            if (!initialized)
                return std::unexpected(std::move(initialized.error()));
        }
        if (auto fireable = as<FireableItem>(primaryHandItem_.get()))
            return fireable->trigger_cooldown();
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::init_alt_hand_item_() {
    if (altHandItem_.get() == primaryHandItem_.get()) {
        auto cleared = altHandItem_.set({});
        if (!cleared)
            return std::unexpected(std::move(cleared.error()));
    }
    if (user_ && altHandItem_.get()) {
        if (auto tool = as<ToolUserItem>(altHandItem_.get())) {
            auto initialized = tool->init(user_->get(), ToolHand::Alt);
            if (!initialized)
                return std::unexpected(std::move(initialized.error()));
        }
        if (auto fireable = as<FireableItem>(altHandItem_.get()))
            return fireable->trigger_cooldown();
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::uninit_item_(std::shared_ptr<Item> const& item) {
    if (auto tool = as<ToolUserItem>(item))
        return tool->uninit();
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::net_elements_need_load(bool) {
    if (primaryHandItem_.pull_new_item()) {
        auto initialized = init_primary_hand_item_();
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
    }
    if (altHandItem_.pull_new_item()) {
        auto initialized = init_alt_hand_item_();
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
    }

    if (auto fireableItem = as<FireableItem>(primaryHandItem_.get())) {
        auto fireTime = primaryFireTimerNetState_.get();
        fireableItem->set_cooling_down(fireTime < 0);
        fireableItem->set_fire_timer(std::abs(fireTime));

        auto timeFiring = primaryTimeFiringNetState_.get();
        fireableItem->set_time_firing(timeFiring);
    }
    if (auto fireableItem = as<FireableItem>(altHandItem_.get())) {
        auto fireTime = altFireTimerNetState_.get();
        fireableItem->set_cooling_down(fireTime < 0);
        fireableItem->set_fire_timer(std::abs(fireTime));

        auto timeFiring = altTimeFiringNetState_.get();
        fireableItem->set_time_firing(timeFiring);
    }

    if (auto activatableItem = as<ActivatableItem>(primaryHandItem_.get()))
        activatableItem->set_active(primaryItemActiveNetState_.get());
    if (auto activatableItem = as<ActivatableItem>(altHandItem_.get()))
        activatableItem->set_active(altItemActiveNetState_.get());
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::net_elements_need_store() {
    if (auto fireableItem = as<FireableItem>(primaryHandItem_.get())) {
        auto t = std::max(0.0f, fireableItem->fire_timer());
        if (fireableItem->cooling_down())
            t *= -1;
        primaryFireTimerNetState_.set(t);
        primaryTimeFiringNetState_.set(fireableItem->time_firing());
    } else {
        primaryFireTimerNetState_.set(0.0);
        primaryTimeFiringNetState_.set(0.0);
    }
    if (auto fireableItem = as<FireableItem>(altHandItem_.get())) {
        auto t = std::max(0.0f, fireableItem->fire_timer());
        if (fireableItem->cooling_down())
            t *= -1;
        altFireTimerNetState_.set(t);
        altTimeFiringNetState_.set(fireableItem->time_firing());
    } else {
        altFireTimerNetState_.set(0.0);
        altTimeFiringNetState_.set(0.0);
    }

    if (auto activatableItem = as<ActivatableItem>(primaryHandItem_.get())) {
        auto active = activatableItem->active();
        if (!active)
            return std::unexpected(std::move(active.error()));
        primaryItemActiveNetState_.set(*active);
    } else
        primaryItemActiveNetState_.set(false);
    if (auto activatableItem = as<ActivatableItem>(altHandItem_.get())) {
        auto active = activatableItem->active();
        if (!active)
            return std::unexpected(std::move(active.error()));
        altItemActiveNetState_.set(*active);
    } else
        altItemActiveNetState_.set(false);
    return {};
}

}  // namespace Star
