import star.json;
import star.json_schema;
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
import star.image_metadata_database;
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
      primaryHandItem_(root, ToolHand::Primary),
      altHandItem_(root, ToolHand::Alt),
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
    if (auto initialized = user->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return user;
}

[[nodiscard]] std::expected<void, StarException> ToolUser::initialize_() {
    if (auto added = add_net_elements({primaryHandItem_, altHandItem_, primaryFireTimerNetState_,
                                       altFireTimerNetState_, primaryTimeFiringNetState_,
                                       altTimeFiringNetState_, primaryItemActiveNetState_,
                                       altItemActiveNetState_});
        !added)
        return added;
    auto assets = root_.get().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/player.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    struct Preview {
        float radius;
        std::int64_t border;
        float inner;
        float outer;
    };
    using namespace json_fields;
    constexpr auto SPEC =
        json_read_schema(read_required("initialBeamGunRadius", &Preview::radius),
                         read_required("previewGlowBorder", &Preview::border),
                         read_required("objectPreviewInnerAlpha", &Preview::inner),
                         read_required("objectPreviewOuterAlpha", &Preview::outer));
    Preview preview;
    if (auto read = SPEC.read_into(*config, preview); !read)
        return read;
    beamGunRadius_ = preview.radius;
    beamGunGlowBorder_ = preview.border;
    objectPreviewInnerAlpha_ = preview.inner;
    objectPreviewOuterAlpha_ = preview.outer;
    return {};
}

[[nodiscard]] std::expected<Json, StarException> ToolUser::disk_store() const {
    JsonObject data;
    auto versioning = root_.get().content().get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    for (auto const& entry :
         {std::pair{std::string_view("primaryHandItem"), primaryHandItem_.get()},
          {"altHandItem", altHandItem_.get()}}) {
        if (entry.second) {
            auto stored = entry.second->descriptor().disk_store(**versioning);
            if (!stored)
                return stored;
            data[entry.first] = std::move(*stored);
        }
    }
    return data;
}

[[nodiscard]] std::expected<void, StarException> ToolUser::disk_load(Json const& store) {
    auto database = root_.get().content().get<ItemDatabase>();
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
    if (auto primarySet = primaryHandItem_.set(std::move(*primary)); !primarySet)
        return primarySet;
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
    if (auto primary = init_primary_hand_item_(); !primary)
        return primary;
    if (!item_safe_two_handed(primaryHandItem_.get()))
        return init_alt_hand_item_();
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::uninit() {
    user_.reset();
    if (auto primary = uninit_item_(primaryHandItem_.get()); !primary)
        return primary;
    return uninit_item_(altHandItem_.get());
}

std::expected<void, StarException> ToolUser::append_light_sources(
    List<LightSource>& lights,
    std::optional<std::reference_wrapper<RenderCallback>> renderer) const {
    if (suppress_.get() || !user_)
        return {};

    auto firstLight = lights.size();
    auto rollback = make_scope_exit([&] { lights.resize(firstLight); });
    for (auto const& item : {primaryHandItem_.get(), altHandItem_.get()}) {
        auto itemRef = optional_ref(item);
        if (auto active = as_ref<ActiveItem>(itemRef)) {
            auto const begin = lights.size();
            auto const alpha = renderer ? renderer->get().presentation().interpolation() : 1.f;
            if (auto result = active->get().append_light_sources(lights, alpha); !result)
                return result;
            if (renderer && lights.size() != begin)
                renderer->get().track_light_pose(active->get().light_pose_epoch());
        }
        if (auto flashlight = as_ref<Flashlight>(itemRef)) {
            if (auto result = flashlight->get().append_light_sources(lights); !result)
                return result;
        }
        if (auto inspection = as_ref<InspectionTool>(itemRef)) {
            if (auto result = inspection->get().append_light_sources(lights); !result)
                return result;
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
            emitter.add_effect_sources(entry.first, *sources);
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
                    return status;
                if (effects.empty())
                    effects = std::move(*status);
                else
                    effects.append_range(std::move(*status));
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

    auto generate = [&](ObjectItem const& item,
                        AssetRenderPartPtr part) -> std::expected<List<Drawable>, StarException> {
        AssetRenderScope scope(part);
        auto database = root_.get().content().get<ObjectDatabase>();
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

        auto imageMetadata = root_.get().content().get<ImageMetadataDatabase>();
        if (!imageMetadata)
            return std::unexpected(std::move(imageMetadata.error()));
        auto operation = image_operation_to_string(op);
        for (Drawable& drawable : preview->drawables) {
            if (drawable.is_image()) {
                drawable.image_part().image.render.part = part;
                if (auto applied =
                        drawable.image_part().add_directives(**imageMetadata, operation, true);
                    !applied)
                    return std::unexpected(std::move(applied.error()));
            }
            drawable.color = opacityMask;
        }
        return std::move(preview->drawables);
    };

    if (auto primary = as<ObjectItem>(primaryHandItem_.get()))
        return generate(*primary, primaryHandItem_.render_part());
    if (auto alternate = as<ObjectItem>(altHandItem_.get()))
        return generate(*alternate, altHandItem_.render_part());
    return {};
}

void ToolUser::setup_humanoid_hand_item_pose_(Humanoid& humanoid) const {
    humanoid.set_hand_frame_overrides(ToolHand::Primary, "", "");
    humanoid.set_hand_frame_overrides(ToolHand::Alt, "", "");
    if (suppress_.get() || !user_)
        return;
    auto setupHand = [&](bool primary) {
        auto [item, pose] = (primary ? primaryHandItem_ : altHandItem_).presentation();
        auto setFrames = [&](String const& backFrame, String const& frontFrame, bool twoHanded) {
            ToolHand hand = primary || twoHanded ? ToolHand::Primary : ToolHand::Alt;
            humanoid.set_hand_frame_overrides(hand, backFrame, frontFrame);
        };
        if (auto swing = pose.get<SwingableItem>()) {
            setFrames(swing->get().get_arm_frame(), swing->get().get_arm_frame(),
                      item->two_handed());
        } else if (pose.get<PointableItem>()) {
            setFrames("", "", item->two_handed());
        } else if (auto active = pose.get<ActiveItem>()) {
            setFrames(active->get().back_arm_frame().value_or(String{}),
                      active->get().front_arm_frame().value_or(String{}),
                      active->get().two_handed_grip());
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

    auto world = user_->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto const angleSide =
        get_angle_side(world->get().geometry().diff(aimPosition, position).angle());

    auto inner = [&](bool primary) -> std::expected<std::optional<Direction>, StarException> {
        std::optional<Direction> overrideFacingDirection;

        auto setRotation = [&](bool holdingItem, float angle, float itemAngle, bool twoHanded,
                               bool recoil, bool outsideOfHand, bool snapPose = false) {
            ToolHand hand = primary || twoHanded ? ToolHand::Primary : ToolHand::Alt;
            humanoid.set_hand_parameters(hand, holdingItem, angle, itemAngle, twoHanded, recoil,
                                         outsideOfHand, snapPose);
        };

        auto [handItem, pose] = (primary ? primaryHandItem_ : altHandItem_).presentation();

        if (auto swingItem = pose.get<SwingableItem>()) {
            auto angle = swingItem->get().get_angle_dir(angleSide.first, angleSide.second);
            if (!angle)
                return std::unexpected(std::move(angle.error()));
            auto itemAngle = swingItem->get().get_item_angle(angleSide.first);
            if (!itemAngle)
                return std::unexpected(std::move(itemAngle.error()));
            bool handedness = handItem->two_handed();
            setRotation(true, *angle, *itemAngle, handedness, false, false);
            overrideFacingDirection = angleSide.second;

        } else if (auto pointableItem = pose.get<PointableItem>()) {
            auto angle = pointableItem->get().get_angle_dir(angleSide.first, angleSide.second);
            if (!angle)
                return std::unexpected(std::move(angle.error()));
            setRotation(true, *angle, *angle, handItem->two_handed(), false, false);
            overrideFacingDirection = angleSide.second;

        } else if (auto activeItem = pose.get<ActiveItem>()) {
            auto const& active = activeItem->get();
            auto angle = active.arm_angle();
            setRotation(active.holding_item(), angle, angle, active.two_handed_grip(),
                        active.recoil(), active.outside_of_hand(), active.snap_pose());
            if (auto fd = active.facing_direction())
                overrideFacingDirection = *fd;

        } else if (auto beamItem = pose.get<BeamItem>()) {
            auto angle = beamItem->get().get_angle(angleSide.first);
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
        return primaryFacing;
    auto overrideFacingDirection = *primaryFacing;
    if (item_safe_two_handed(primaryHandItem_.get())) {
        humanoid.set_hand_parameters(ToolHand::Alt, false, 0.0f, 0.0f, false, false, false);
    } else {
        auto altFacing = inner(false);
        if (!altFacing)
            return altFacing;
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
        auto const& slot = primary ? primaryHandItem_ : altHandItem_;
        auto [handItem, pose] = slot.presentation();
        auto const part = slot.render_part();
        AssetRenderScope scope(part);
        auto stamp = [&](List<Drawable>& drawables) {
            for (auto& drawable : drawables)
                if (drawable.is_image())
                    drawable.image_part().image.render.part = part;
        };
        auto setRotated = [&](List<Drawable> drawables, bool twoHanded) {
            stamp(drawables);
            if (primary || twoHanded) {
                humanoid.set_hand_drawables(ToolHand::Primary, std::move(drawables));
            } else {
                humanoid.set_hand_drawables(ToolHand::Alt, std::move(drawables));
            }
        };

        auto setNonRotated = [&](List<Drawable> drawables) {
            stamp(drawables);
            if (primary)
                humanoid.set_hand_non_rotated_drawables(ToolHand::Primary, std::move(drawables));
            else
                humanoid.set_hand_non_rotated_drawables(ToolHand::Alt, std::move(drawables));
        };

        if (auto swingItem = pose.get<SwingableItem>()) {
            auto drawables = swingItem->get().drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), handItem->two_handed());

        } else if (auto pointableItem = pose.get<PointableItem>()) {
            auto drawables = pointableItem->get().drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), handItem->two_handed());

        } else if (auto activeItem = pose.get<ActiveItem>()) {
            auto drawables = activeItem->get().hand_drawables(interpolation);
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), activeItem->get().two_handed_grip());

        } else if (auto beamItem = pose.get<BeamItem>()) {
            auto drawables = beamItem->get().drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setRotated(std::move(*drawables), false);

        } else {
            setRotated({}, false);
        }

        if (pose.nonRotated) {
            auto drawables = pose.nonRotated->get().non_rotated_drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            setNonRotated(std::move(*drawables));
        } else
            setNonRotated({});
        return {};
    };

    if (auto primary = inner(true); !primary)
        return primary;
    if (item_safe_two_handed(primaryHandItem_.get())) {
        humanoid.set_hand_drawables(ToolHand::Alt, {});
        humanoid.set_hand_non_rotated_drawables(ToolHand::Alt, {});
    } else {
        if (auto alt = inner(false); !alt)
            return alt;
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
            for (auto& poly : *polygons) {
                poly.translate(user_->get().position());
                auto world = user_->get().world();
                if (!world)
                    return std::unexpected(std::move(world.error()));
                auto hit = source.intersects_with_poly(world->get().geometry(), poly);
                if (!hit)
                    return hit;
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
        if (auto updated = toolUserItem->update(dt, fireMode, shifting, moves); !updated)
            return updated;
    }

    if (!primaryHandItem_.get() || !primaryHandItem_.get()->two_handed()) {
        if (auto toolUserItem = as<ToolUserItem>(altHandItem_.get())) {
            FireMode fireMode = FireMode::None;
            if (!suppress_.get() && fireAlt_)
                fireMode = FireMode::Primary;
            if (auto updated = toolUserItem->update(dt, fireMode, shifting, moves); !updated)
                return updated;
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
        auto fireAndActivate = [shifting](NetItem const& slot, FireMode mode,
                                          bool edge) -> std::expected<void, StarException> {
            auto fireable = as<FireableItem>(slot.get());
            if (fireable) {
                if (auto fired = fireable->fire(mode, shifting, edge); !fired)
                    return fired;
            }
            // Keep the firing item alive, but activate whichever item now occupies the slot.
            auto activatable = as<ActivatableItem>(slot.get());
            if (activatable && activatable->usable())
                return activatable->activate();
            return {};
        };

        bool twoHanded = item_safe_two_handed(primaryHandItem_.get());
        if (twoHanded && (fireMain_ || fireAlt_)) {
            if (auto fired =
                    fireAndActivate(primaryHandItem_, fireMain_ ? FireMode::Primary : FireMode::Alt,
                                    edgeTriggeredMain || edgeTriggeredAlt);
                !fired)
                return fired;
        } else if (edgeSuppressedMain || edgeSuppressedAlt) {
            // A primary release wins when both edges are present. A two-handed item
            // ends in Primary mode even when only the alt button was released.
            bool endPrimary = edgeSuppressedMain || twoHanded;
            auto ending = as<FireableItem>((endPrimary ? primaryHandItem_ : altHandItem_).get());
            if (ending) {
                if (auto ended =
                        ending->end_fire(endPrimary ? FireMode::Primary : FireMode::Alt, shifting);
                    !ended)
                    return ended;
            }

            if (endPrimary ? fireAlt_ : fireMain_) {
                if (auto fired =
                        endPrimary ? fireAndActivate(altHandItem_, FireMode::Alt, edgeTriggeredAlt)
                                   : fireAndActivate(primaryHandItem_, FireMode::Primary,
                                                     edgeTriggeredMain);
                    !fired)
                    return fired;
            }
        } else {
            if (fireMain_) {
                if (auto fired =
                        fireAndActivate(primaryHandItem_, FireMode::Primary, edgeTriggeredMain);
                    !fired)
                    return fired;
            }
            if (fireAlt_) {
                if (auto fired = fireAndActivate(altHandItem_, FireMode::Alt, edgeTriggeredAlt);
                    !fired)
                    return fired;
            }
        }
    }
    if (auto beam = as_ref<BeamItem>(optional_ref(primaryHandItem_.get()))) {
        if (auto updated = beam->get().update_beam_effects(!suppress_.get()); !updated)
            return updated;
    }
    if (auto beam = as_ref<BeamItem>(optional_ref(altHandItem_.get()))) {
        if (auto updated = beam->get().update_beam_effects(
                !suppress_.get() && !item_safe_two_handed(primaryHandItem_.get()));
            !updated)
            return updated;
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

void ToolUser::cancel_firing() {
    fireMain_ = fireAlt_ = false;
    edgeTriggeredMain_ = edgeTriggeredAlt_ = false;
    edgeSuppressedMain_ = edgeSuppressedAlt_ = false;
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
                return sources;
            if (ds.empty())
                ds = std::move(*sources);
            else
                ds.append_range(std::move(*sources));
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
                    return regions;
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
                if (auto audioAdded = renderCallback.add_audios(std::move(*audio)); !audioAdded)
                    return audioAdded;
                if (auto particlesAdded = renderCallback.add_particles(std::move(*particles));
                    !particlesAdded)
                    return particlesAdded;
            }
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::render(RenderCallback& renderCallback, bool shifting, EntityRenderLayer renderLayer) {
    if (suppress_.get())
        return {};
    auto preview = as<PreviewTileTool>(primaryHandItem_.get());
    bool const primaryPreview = bool(preview);
    if (!preview)
        preview = as<PreviewTileTool>(altHandItem_.get());
    if (preview) {
        AssetRenderScope scope((primaryPreview ? primaryHandItem_ : altHandItem_).render_part());
        auto tiles = preview->preview_tiles(shifting);
        if (!tiles)
            return std::unexpected(std::move(tiles.error()));
        if (auto added = renderCallback.add_tile_previews(std::move(*tiles)); !added)
            return added;
    }
    auto snapshot = [](NetItem const& slot) { return std::pair{slot.get(), slot.render_part()}; };
    for (auto const& [item, part] : {snapshot(primaryHandItem_), snapshot(altHandItem_)}) {
        if (auto renderable = as<RenderableItem>(item)) {
            AssetRenderScope scope(part);
            if (auto rendered = renderable->render(renderCallback, renderLayer); !rendered)
                return rendered;
        }
    }
    for (auto const& [item, part] : {snapshot(primaryHandItem_), snapshot(altHandItem_)}) {
        if (auto active = as<ActiveItem>(item)) {
            AssetRenderScope scope(part);
            auto drawables = active->entity_drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            for (auto& drawable : *drawables) {
                if (drawable.first.is_image())
                    drawable.first.image_part().image.render.part = part;
                if (auto added = renderCallback.add_drawable(std::move(drawable.first),
                                                             drawable.second.value_or(renderLayer));
                    !added)
                    return added;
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

    if (auto primaryUninit = uninit_item_(primaryHandItem_.get()); !primaryUninit)
        return primaryUninit;
    if (auto altUninit = uninit_item_(altHandItem_.get()); !altUninit)
        return altUninit;

    // Cancel held fire if we switch primary / alt hand items, to prevent
    // accidentally triggering a switched item without a new edge trigger.

    if (primaryHandItem_.get() != newPrimaryHandItem) {
        fireMain_ = false;
        fireAlt_ = false;
    }

    if (altHandItem_.get() != newAltHandItem)
        fireAlt_ = false;

    if (auto primarySet = primaryHandItem_.set(std::move(newPrimaryHandItem)); !primarySet)
        return primarySet;
    if (auto altSet = altHandItem_.set(std::move(newAltHandItem)); !altSet)
        return altSet;
    if (auto primaryInit = init_primary_hand_item_(); !primaryInit)
        return primaryInit;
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
    if (!user_)
        return std::unexpected(
            ToolUserItemException("Cannot query beam radius without a tool owner"));
    auto bonus =
        user_->get().status_controller().status_property("bonusBeamGunRadius", 0).as<float>();
    if (!bonus)
        return bonus;
    return beamGunRadius_ + *bonus;
}

ToolUser::NetItem::NetItem(Root& root, ToolHand hand) : root_(root), hand_(hand) {}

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
    if (auto descriptor = itemDescriptor_.net_store(ds, rules); !descriptor)
        return descriptor;
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
        return netItem->get().net_store(ds, rules);
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    if (auto descriptor = itemDescriptor_.net_load(ds, rules); !descriptor)
        return descriptor;
    if (auto loaded = load_descriptor_(); !loaded)
        return loaded;
    // Initialization/interpolation are virtual calls and may replace the item.
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt)
        return netItem->get().net_load(ds, rules);
    return {};
}

std::expected<void, StarException> ToolUser::NetItem::load_descriptor_() {
    auto database = root_.get().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto loaded = (*database)->load_item(itemDescriptor_.get(), item_);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    if (*loaded) {
        item_changed_();
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
            netItem->get().init_net_version(netVersion_);
            if (netInterpolationEnabled_) {
                if (auto enabled = netItem->get().enable_net_interpolation(netExtrapolationHint_);
                    !enabled)
                    return enabled;
            }
        }
    }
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
        return descriptor;
    if (*descriptor) {
        deltaWritten = true;
        if (auto code = ds.write<std::uint8_t>(1); !code)
            return std::unexpected(std::move(code.error()));
        if (auto bytes = ds.write_bytes(buffer_.data()); !bytes)
            return std::unexpected(std::move(bytes.error()));
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
            if (auto code = ds.write<std::uint8_t>(2); !code)
                return std::unexpected(std::move(code.error()));
            if (auto stored = netItem->get().net_store(ds, rules); !stored)
                return std::unexpected(std::move(stored.error()));
        }
    }
    // Stream callbacks and virtual net_store may replace the item before its delta.
    if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
        buffer_.clear();
        auto delta = netItem->get().write_net_delta(buffer_, fromVersion, rules);
        if (!delta)
            return delta;
        if (*delta) {
            deltaWritten = true;
            if (auto code = ds.write<std::uint8_t>(3); !code)
                return std::unexpected(std::move(code.error()));
            if (auto bytes = ds.write_bytes(buffer_.data()); !bytes)
                return std::unexpected(std::move(bytes.error()));
        }
    }
    if (deltaWritten) {
        if (auto code = ds.write<std::uint8_t>(0); !code)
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
            if (auto descriptor = itemDescriptor_.read_net_delta(ds, 0.0f, rules); !descriptor)
                return descriptor;
            if (!item_ || !item_->matches(itemDescriptor_.get(), true)) {
                if (auto loaded = load_descriptor_(); !loaded)
                    return loaded;
            }
        } else if (*code == 2 || *code == 3) {
            auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt;
            if (!netItem)
                return std::unexpected(
                    IOException("Server/Client disagreement about whether an Item is a NetElement "
                                "in NetItem::read_net_delta"));
            if (auto loaded = *code == 2
                                  ? netItem->get().net_load(ds, rules)
                                  : netItem->get().read_net_delta(ds, interpolationTime, rules);
                !loaded)
                return loaded;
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

std::pair<std::shared_ptr<Item>, ToolUser::HandPresentation>
ToolUser::NetItem::presentation() const {
    return {item_, presentation_};
}

void ToolUser::NetItem::item_changed_() {
    ++revision_;
    newItem_ = true;
    presentation_ = {};
    if (!item_) {
        renderPart_.reset();
        return;
    }
    renderPart_ = asset_render_part("heldItem", hand_ == ToolHand::Primary ? "primary" : "alt",
                                    item_->name_ref().utf8());
    // Match the original precedence for items implementing several interfaces.
    if (auto swing = as_ref<SwingableItem>(*item_))
        presentation_.grip = *swing;
    else if (auto pointable = as_ref<PointableItem>(*item_))
        presentation_.grip = *pointable;
    else if (auto active = as_ref<ActiveItem>(*item_))
        presentation_.grip = *active;
    else if (auto beam = as_ref<BeamItem>(*item_))
        presentation_.grip = *beam;
    presentation_.nonRotated = as_ref<NonRotatedDrawablesItem>(*item_);
}

[[nodiscard]] std::expected<void, StarException>
ToolUser::NetItem::set(std::shared_ptr<Item> item) {
    if (item_ != item) {
        item_ = std::move(item);
        item_changed_();
        if (auto netItem = item_ ? as_ref<NetElement>(*item_) : std::nullopt) {
            netItem->get().init_net_version(netVersion_);
            if (auto interpolation =
                    netInterpolationEnabled_
                        ? netItem->get().enable_net_interpolation(netExtrapolationHint_)
                        : netItem->get().disable_net_interpolation();
                !interpolation)
                return interpolation;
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
            if (auto initialized = tool->init(user_->get(), ToolHand::Primary); !initialized)
                return initialized;
        }
        if (auto fireable = as<FireableItem>(primaryHandItem_.get()))
            return fireable->trigger_cooldown();
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException> ToolUser::init_alt_hand_item_() {
    if (altHandItem_.get() == primaryHandItem_.get()) {
        if (auto cleared = altHandItem_.set({}); !cleared)
            return cleared;
    }
    if (user_ && altHandItem_.get()) {
        if (auto tool = as<ToolUserItem>(altHandItem_.get())) {
            if (auto initialized = tool->init(user_->get(), ToolHand::Alt); !initialized)
                return initialized;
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
        if (auto initialized = init_primary_hand_item_(); !initialized)
            return initialized;
    }
    if (altHandItem_.pull_new_item()) {
        if (auto initialized = init_alt_hand_item_(); !initialized)
            return initialized;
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
