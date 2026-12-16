import star.format;
import star.json;
import star.json_extra;
import star.id_map;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.data_stream_extra;
import star.casting;
import star.vector;
import star.game_types;
import star.message_types;
import star.strong_typedef;
import star.bi_map;
import star.lua;
import star.string;
import star.color;
import star.asset_path;
import star.rpc_promise;
import star.logging;
import star.interpolation;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.audio;
import star.map;
import star.set;
import star.a_star;
import star.ordered_set;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;

import star.animated_part_set;
import star.animation;
import star.particle;
import star.mixer;
import star.networked_animator;
import star.lua_components;
import star.lua_actor_movement_component;

import star.tech_database;

import star.tech_controller;
import star.stat_collection;
import star.status_effect_database;
import star.status_controller;
import star.lua_game_converters;
import star.uuid;
import star.humanoid;
import star.physics_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.ai_types;
import star.entity_rendering;
import star.player_types;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.scripted_entity;
import star.drawable;
import star.anchorable_entity;
import star.entity_rendering_types;
import star.lounging_entities;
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

import star.player_lua_bindings;
import star.entity_lua_bindings;
import star.networked_animator_lua_bindings;
import star.config_lua_bindings;
import star.status_controller_lua_bindings;

import star.net_element;

import star.net_compatibility;
import star.algorithm;
namespace Star {

namespace {

StarException tech_switch_in_progress() {
    return StarException("Cannot change tech modules during another tech lifecycle operation");
}

}  // namespace

std::expected<EnumMap<TechController::ParentState>, StarException> const
    TechController::PARENT_STATE_NAMES = EnumMap<TechController::ParentState>::create(
        {{TechController::ParentState::Stand, "Stand"},
         {TechController::ParentState::Fly, "Fly"},
         {TechController::ParentState::Fall, "Fall"},
         {TechController::ParentState::Sit, "Sit"},
         {TechController::ParentState::Lay, "Lay"},
         {TechController::ParentState::Duck, "Duck"},
         {TechController::ParentState::Walk, "Walk"},
         {TechController::ParentState::Run, "Run"},
         {TechController::ParentState::Swim, "Swim"},
         {TechController::ParentState::SwimIdle, "SwimIdle"}});

TechController::TechController(Root& root)
    : root_(root),
      techAnimators_([&root] { return TechAnimator::create(root); }) {
    xParentOffset_.set_fixed_point_base(0.003125);
    yParentOffset_.set_fixed_point_base(0.003125);
    xParentOffset_.set_interpolator(lerp<float, float>);
    yParentOffset_.set_interpolator(lerp<float, float>);
}

std::expected<std::shared_ptr<TechController>, StarException> TechController::create(Root& root) {
    auto controller = std::shared_ptr<TechController>(new TechController(root));
    for (std::reference_wrapper<NetElement> element :
         {std::ref<NetElement>(controller->techAnimators_),
          std::ref<NetElement>(controller->parentState_),
          std::ref<NetElement>(controller->parentDirectives_),
          std::ref<NetElement>(controller->xParentOffset_),
          std::ref<NetElement>(controller->yParentOffset_),
          std::ref<NetElement>(controller->parentHidden_),
          std::ref<NetElement>(controller->toolUsageSuppressed_)}) {
        auto added = controller->add_net_element(element.get());
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return controller;
}

std::expected<Json, StarException> TechController::disk_store() {
    JsonArray modules;
    if (overriddenTech_) {
        for (auto const& name : *overriddenTech_)
            modules.push_back(JsonObject{{"module", name}, {"scriptData", JsonObject()}});
    } else {
        for (auto const& module : techModules_) {
            auto storage = module.scriptComponent.get_script_storage();
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            modules.push_back(
                JsonObject{{"module", module.name}, {"scriptData", std::move(*storage)}});
        }
    }
    return JsonObject{{"techModules", std::move(modules)}};
}

std::expected<void, StarException> TechController::disk_load(Json const& store) {
    if (switchingTech_)
        return std::unexpected(tech_switch_in_progress());
    switchingTech_ = true;
    auto finish = make_scope_exit([this] { switchingTech_ = false; });

    auto modules = store.get_array("techModules", {});
    if (!modules)
        return std::unexpected(std::move(modules.error()));
    List<std::tuple<String, JsonObject>> moduleInits;
    for (auto const& module : *modules) {
        auto name = module.get_string("module");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto data = module.get_object("scriptData", {});
        if (!data)
            return std::unexpected(std::move(data.error()));
        moduleInits.push_back(std::make_tuple(std::move(*name), std::move(*data)));
    }
    auto database = root_.content().get<TechDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    PreparedTechModules prepared;
    for (auto& [name, storage] : moduleInits) {
        if (auto result = prepare_tech_module_(prepared, **database, name, std::move(storage));
            !result)
            return result;
    }
    return install_tech_modules_(std::move(prepared), false);
}

std::expected<void, StarException> TechController::init(Entity& parentEntity,
                                                        ActorMovementController& movementController,
                                                        StatusController& statusController) {
    if (switchingTech_)
        return std::unexpected(tech_switch_in_progress());
    switchingTech_ = true;
    auto finish = make_scope_exit([this] { switchingTech_ = false; });

    parentEntity_ = std::ref(parentEntity);
    movementController_ = std::ref(movementController);
    statusController_ = std::ref(statusController);

    heldFire_ = 0;
    reset_moves();

    if (parentEntity_->get().is_master()) {
        auto initialized = initialize_modules_();
        techSyncPending_ = !initialized;
        if (!initialized)
            overriddenTech_.reset();
        return initialized;
    }
    return {};
}

std::expected<void, StarException> TechController::uninit() {
    if (switchingTech_)
        return std::unexpected(tech_switch_in_progress());
    switchingTech_ = true;
    auto finish = make_scope_exit([this] { switchingTech_ = false; });

    auto unloaded = unload_modules_();
    parentEntity_.reset();
    movementController_.reset();
    statusController_.reset();
    return unloaded;
}

std::expected<void, StarException>
TechController::sync_equipped_tech(HashMap<TechType, String> const& equipped) {
    if (overriddenTech_)
        return {};
    auto names = equipped.value_view();
    if (!techSyncPending_ &&
        std::ranges::equal(names, techModules_, {}, std::identity{},
                           [](TechModule const& module) -> String const& { return module.name; }))
        return {};
    return load_tech_names_(names);
}

template <std::ranges::input_range Names>
requires std::convertible_to<std::ranges::range_reference_t<Names>, String const&>
std::expected<void, StarException> TechController::load_tech_names_(Names&& names) {
    if (switchingTech_)
        return std::unexpected(tech_switch_in_progress());
    switchingTech_ = true;
    auto finish = make_scope_exit([this] { switchingTech_ = false; });

    auto database = root_.content().get<TechDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    PreparedTechModules prepared;
    if constexpr (std::ranges::sized_range<Names>)
        prepared.animators.reserve(std::ranges::size(names));
    for (String const& name : names) {
        if (auto result = prepare_tech_module_(prepared, **database, name, {}); !result)
            return result;
    }
    return install_tech_modules_(std::move(prepared), parentEntity_.has_value());
}

std::expected<void, StarException> TechController::reload_tech() {
    return load_tech_names_(std::as_const(techModules_) |
                            std::views::transform([](TechModule const& module) -> String const& {
                                return module.name;
                            }));
}

bool TechController::tech_overridden() const {
    return static_cast<bool>(overriddenTech_);
}

std::expected<void, StarException>
TechController::set_override_tech(StringList const& techModules) {
    if (switchingTech_)
        return std::unexpected(tech_switch_in_progress());
    std::optional<StringList> original;
    if (!overriddenTech_)
        original = transform<StringList>(techModules_,
                                         [](TechModule const& module) { return module.name; });
    if (auto loaded = load_tech_names_(techModules); !loaded)
        return loaded;
    if (original)
        overriddenTech_ = std::move(original);
    return {};
}

std::expected<void, StarException> TechController::clear_override_tech() {
    if (switchingTech_)
        return std::unexpected(tech_switch_in_progress());
    if (overriddenTech_) {
        auto loaded = load_tech_names_(*overriddenTech_);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        overriddenTech_.reset();
    }
    return {};
}

void TechController::set_should_run(bool shouldRun) {
    if (shouldRun)
        transientMoves_ |= MOVE_RUN;
    else
        transientMoves_ &= ~MOVE_RUN;
}

void TechController::begin_primary_fire() {
    heldFire_ |= MOVE_PRIMARY_FIRE;
}

void TechController::begin_alt_fire() {
    heldFire_ |= MOVE_ALT_FIRE;
}

void TechController::end_primary_fire() {
    heldFire_ &= ~MOVE_PRIMARY_FIRE;
}

void TechController::end_alt_fire() {
    heldFire_ &= ~MOVE_ALT_FIRE;
}

void TechController::move_up() {
    transientMoves_ |= MOVE_UP;
}

void TechController::move_down() {
    transientMoves_ |= MOVE_DOWN;
}

void TechController::move_left() {
    transientMoves_ |= MOVE_LEFT;
}

void TechController::move_right() {
    transientMoves_ |= MOVE_RIGHT;
}

void TechController::jump() {
    transientMoves_ |= MOVE_JUMP;
}

void TechController::special(int specialKey) {
    if (specialKey == 1)
        transientMoves_ |= MOVE_SPECIAL_1;
    else if (specialKey == 2)
        transientMoves_ |= MOVE_SPECIAL_2;
    else if (specialKey == 3)
        transientMoves_ |= MOVE_SPECIAL_3;
}

void TechController::set_aim_position(Vec2F const& aimPosition) {
    aimPosition_ = aimPosition;
}

std::expected<void, StarException> TechController::tick_master(float dt) {
    // if there's no gravity, fly instead of walking
    if (movementController_->get().zero_g()) {
        if (transientMoves_ & (MOVE_RIGHT | MOVE_LEFT | MOVE_UP | MOVE_DOWN)) {
            Vec2F flightControl = {0, 0};

            if (transientMoves_ & MOVE_RIGHT)
                flightControl[0]++;
            if (transientMoves_ & MOVE_LEFT)
                flightControl[0]--;
            if (transientMoves_ & MOVE_UP)
                flightControl[1]++;
            if (transientMoves_ & MOVE_DOWN)
                flightControl[1]--;

            movementController_->get().control_fly(flightControl);
        }
    } else {
        auto const horizontal = transientMoves_ & (MOVE_LEFT | MOVE_RIGHT);
        if (horizontal == MOVE_LEFT || horizontal == MOVE_RIGHT)
            movementController_->get().control_move(horizontal == MOVE_LEFT ? Direction::Left
                                                                            : Direction::Right,
                                                    (transientMoves_ & MOVE_RUN) != 0);

        if ((transientMoves_ & (MOVE_JUMP | MOVE_DOWN)) == MOVE_JUMP)
            movementController_->get().control_jump();

        if (movementController_->get().on_ground() &&
            (transientMoves_ & (MOVE_DOWN | MOVE_JUMP)) == MOVE_DOWN)
            movementController_->get().control_crouch();
        else if (transientMoves_ & MOVE_DOWN)
            movementController_->get().control_down();
    }

    struct CachedMoves {
        unsigned flags;
        Json json;
    };
    std::optional<CachedMoves> cachedMoves;
    for (auto& module : techModules_) {
        // A queued message can re-enter native code or change the update period.
        // Capture this module's arguments before dispatch, not in the deferred builder.
        auto const moveFlags = transientMoves_ | heldFire_;
        auto const updateDt = module.scriptComponent.update_dt(dt);
        auto updated = recover_lua_script_error(
            module.scriptComponent.update_with_deferred_arg([&cachedMoves, moveFlags, updateDt] {
                if (!cachedMoves || cachedMoves->flags != moveFlags) {
                    cachedMoves
                        .emplace(moveFlags,
                                 JsonObject{{"run", (moveFlags & MOVE_RUN) != 0},
                                            {"up", (moveFlags & MOVE_UP) != 0},
                                            {"down", (moveFlags & MOVE_DOWN) != 0},
                                            {"left", (moveFlags & MOVE_LEFT) != 0},
                                            {"right", (moveFlags & MOVE_RIGHT) != 0},
                                            {"jump", (moveFlags & MOVE_JUMP) != 0},
                                            {"primaryFire", (moveFlags & MOVE_PRIMARY_FIRE) != 0},
                                            {"altFire", (moveFlags & MOVE_ALT_FIRE) != 0},
                                            {"special1", (moveFlags & MOVE_SPECIAL_1) != 0},
                                            {"special2", (moveFlags & MOVE_SPECIAL_2) != 0},
                                            {"special3", (moveFlags & MOVE_SPECIAL_3) != 0}});
                }
                return JsonObject{{"moves", cachedMoves->json}, {"dt", updateDt}};
            }));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    reset_moves();
    return update_animators_(dt);
}

std::expected<void, StarException> TechController::tick_slave(float dt) {
    reset_moves();
    return update_animators_(dt);
}

std::optional<TechController::ParentState> TechController::parent_state() const {
    return parentState_.get();
}

DirectivesGroup const& TechController::parent_directives() const {
    return parentDirectives_.get();
}

Vec2F TechController::parent_offset() const {
    return {xParentOffset_.get(), yParentOffset_.get()};
}

bool TechController::tool_usage_suppressed() const {
    return toolUsageSuppressed_.get();
}

bool TechController::parent_hidden() const {
    return parentHidden_.get();
}

std::expected<TechController::LayeredDrawables, StarException>
TechController::layered_drawables(float interpolation) const {
    LayeredDrawables drawables;
    auto visited = techAnimators_.try_for_each_net_element(
        [&](TechAnimator const& animator) -> std::expected<void, StarException> {
            if (!animator.is_visible())
                return {};
            auto sample = animator.animator->sample(interpolation);
            auto pieces = sample.drawables_with_z_level(movementController_->get().position());
            if (!pieces)
                return std::unexpected(std::move(pieces.error()));
            for (auto& [drawable, z] : *pieces) {
                // Compare the IEEE representation: NaNs belong in neither layer, and
                // both signed zeros belong in front, even under release fast-math.
                static_assert(std::numeric_limits<float>::is_iec559);
                constexpr auto SIGN = std::uint32_t{1} << 31;
                constexpr auto INFINITY_BITS =
                    std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity());
                auto bits = std::bit_cast<std::uint32_t>(z);
                auto magnitude = bits & ~SIGN;
                if (magnitude > INFINITY_BITS)
                    continue;
                auto& layer = (bits & SIGN) && magnitude != 0 ? drawables.back : drawables.front;
                layer.push_back(std::move(drawable));
            }
            return {};
        });
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    return drawables;
}

std::expected<void, StarException> TechController::append_light_sources(List<LightSource>& lights,
                                                                        float interpolation) const {
    auto firstLight = lights.size();
    auto rollback = make_scope_exit([&] { lights.resize(firstLight); });
    auto appended = techAnimators_.try_for_each_net_element(
        [&](TechAnimator const& animator) -> std::expected<void, StarException> {
            if (!animator.is_visible())
                return {};
            auto sample = animator.animator->sample(interpolation);
            return sample.append_light_sources(lights, movementController_->get().position());
        });
    if (!appended)
        return appended;
    rollback.release();
    return {};
}

List<std::shared_ptr<AudioInstance>> TechController::pull_new_audios() {
    List<std::shared_ptr<AudioInstance>> newAudios;

    techAnimators_.for_each_net_element([&](TechAnimator& animator) {
        if (animator.is_visible())
            newAudios.append_range(animator.dynamicTarget.pull_new_audios());
        else
            animator.dynamicTarget.pull_new_audios();
    });

    return newAudios;
}

List<Particle> TechController::pull_new_particles() {
    List<Particle> newParticles;

    techAnimators_.for_each_net_element([&](TechAnimator& animator) {
        if (animator.is_visible())
            newParticles.append_range(animator.dynamicTarget.pull_new_particles());
        else
            animator.dynamicTarget.pull_new_particles();
    });

    return newParticles;
}

MessageResponseResult TechController::receive_message(String const& message, bool localMessage,
                                                      JsonArray const& args) {
    for (auto& module : techModules_) {
        auto response = recover_lua_script_error(
            module.scriptComponent.handle_message(message, localMessage, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}

TechController::TechAnimator::TechAnimator(Root& root) : root(root) {}

std::expected<std::shared_ptr<TechController::TechAnimator>, StarException>
TechController::TechAnimator::create(Root& root, std::optional<String> config) {
    auto result = std::make_shared<TechAnimator>(root);
    auto animator =
        config ? NetworkedAnimator::create(root, *config) : NetworkedAnimator::create(root);
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    result->animationConfig = std::move(config);
    result->animator = std::move(*animator);
    if (auto added = result->netGroup.add_net_element(*result->animator); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = result->netGroup.add_net_element(result->visible); !added)
        return std::unexpected(std::move(added.error()));
    return result;
}

void TechController::TechAnimator::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    netGroup.init_net_version(version);
}

std::expected<void, StarException>
TechController::TechAnimator::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    auto written = ds << animationConfig;
    if (!written)
        return std::unexpected(std::move(written.error()));
    return netGroup.net_store(ds, rules);
}

std::expected<void, StarException>
TechController::TechAnimator::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    std::optional<String> config;
    auto read = ds >> config;
    if (!read)
        return std::unexpected(std::move(read.error()));
    auto created =
        config ? NetworkedAnimator::create(root, *config) : NetworkedAnimator::create(root);
    if (!created)
        return std::unexpected(std::move(created.error()));
    netGroup.clear_net_elements();
    animationConfig = std::move(config);
    animator = std::move(*created);
    if (auto added = netGroup.add_net_element(*animator); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = netGroup.add_net_element(visible); !added)
        return std::unexpected(std::move(added.error()));
    return netGroup.net_load(ds, rules);
}

std::expected<void, StarException>
TechController::TechAnimator::enable_net_interpolation(float extrapolationHint) {
    return netGroup.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> TechController::TechAnimator::disable_net_interpolation() {
    return netGroup.disable_net_interpolation();
}

std::expected<void, StarException> TechController::TechAnimator::tick_net_interpolation(float dt) {
    return netGroup.tick_net_interpolation(dt);
}

std::expected<bool, StarException>
TechController::TechAnimator::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                              NetCompatibilityRules rules) const {
    return netGroup.write_net_delta(ds, fromVersion, rules);
}

std::expected<void, StarException>
TechController::TechAnimator::read_net_delta(DataStream& ds, float interpolationTime,
                                             NetCompatibilityRules rules) {
    return netGroup.read_net_delta(ds, interpolationTime, rules);
}

std::expected<void, StarException>
TechController::TechAnimator::blank_net_delta(float interpolationTime) {
    return netGroup.blank_net_delta(interpolationTime);
}

void TechController::TechAnimator::set_visible(bool visible) {
    this->visible.set(visible);
    if (!visible)
        dynamicTarget.stop_audio();
}

bool TechController::TechAnimator::is_visible() const {
    return visible.get();
}

std::expected<void, StarException>
TechController::prepare_tech_module_(PreparedTechModules& prepared, TechDatabase const& database,
                                     String const& name, JsonObject storage) {
    auto found = database.find_tech(name);
    if (!found)
        return root_.logger().warn("Tech module '{}' not found in tech database", name);

    auto const& config = found->get();
    auto visible = config.parameters.get_bool("visible", true);
    if (!visible)
        return std::unexpected(std::move(visible.error()));
    auto animator = TechAnimator::create(root_, config.animationConfig);
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    auto parts = config.parameters.opt("animationParts");
    if (!parts)
        return std::unexpected(std::move(parts.error()));
    if (*parts) {
        auto entries = (**parts).iterate_object();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [part, value] : *entries) {
            auto image = value.to_string();
            if (!image)
                return std::unexpected(std::move(image.error()));
            (*animator)->animator->set_part_tag(part, "partImage", std::move(*image));
        }
    }

    // Retain only the config fields used by a live script, not the whole catalog generation.
    auto& module = prepared.modules.emplace_back(root_, name, config.parameters);
    module.visible = *visible;
    if (auto installed = module.scriptComponent.set_scripts(config.scripts); !installed)
        return installed;
    if (auto stored = module.scriptComponent.set_script_storage(std::move(storage)); !stored)
        return stored;
    prepared.animators.push_back(std::move(*animator));
    return {};
}

std::expected<void, StarException>
TechController::install_tech_modules_(PreparedTechModules&& prepared, bool initializeScripts) {
    // After a lifecycle hook runs, even an error cannot restore its external effects.
    // Drop the override gate on this path so the next equipment sync can rebuild.
    techSyncPending_ = true;
    auto cancelOverride = make_scope_exit([this] { overriddenTech_.reset(); });
    if (auto unloaded = unload_modules_(); !unloaded)
        return unloaded;
    techModules_.clear();
    techAnimators_.clear_net_elements();

    auto animator = prepared.animators.begin();
    for (auto& module : prepared.modules) {
        auto added = techAnimators_.add_net_element(std::move(*animator++));
        if (!added) {
            techAnimators_.clear_net_elements();
            return std::unexpected(std::move(added.error()));
        }
        module.animatorId = *added;
    }
    techModules_ = std::move(prepared.modules);
    if (initializeScripts) {
        if (auto initialized = initialize_modules_(); !initialized)
            return initialized;
    }
    techSyncPending_ = false;
    cancelOverride.release();
    return {};
}

std::expected<void, StarException> TechController::unload_modules_() {
    std::optional<StarException> error;
    for (auto& module : techModules_) {
        if (auto unloaded = unload_module_(module); !unloaded) {
            if (error)
                *error = error->with_context(unloaded.error().what());
            else
                error = std::move(unloaded.error());
        }
    }

    // Uninit hooks can publish effects, so clear them only after all hooks have run.
    // On a slave, the aggregate values belong to the remote master.
    if (parentEntity_ && parentEntity_->get().is_master()) {
        for (auto& module : techModules_) {
            module.toolUsageSuppressed = false;
            module.parentDirectives = Directives{};
        }
        parentDirectives_.set({});
        toolUsageSuppressed_.set(false);
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> TechController::unload_module_(TechModule& module) {
    std::optional<StarException> error;
    auto remember = [&](StarException next) {
        if (error)
            *error = error->with_context(next.what());
        else
            error = std::move(next);
    };
    if (auto unloaded = recover_lua_script_error(module.scriptComponent.uninit()); !unloaded)
        remember(std::move(unloaded.error()));
    for (auto name : std::initializer_list<std::string_view>{"tech", "config", "entity", "animator",
                                                             "status", "player"}) {
        if (auto removed = module.scriptComponent.remove_callbacks(name); !removed)
            remember(std::move(removed.error()));
    }
    if (auto removed = module.scriptComponent.remove_actor_movement_callbacks(); !removed)
        remember(std::move(removed.error()));
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> TechController::initialize_modules_() {
    auto initialized = [&]() -> std::expected<void, StarException> {
        for (auto& module : techModules_) {
            auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
                -> std::expected<void, StarException> {
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                return module.scriptComponent.add_callbacks(std::move(name), std::move(*callbacks));
            };
            if (auto result = add("tech", make_tech_callbacks_(module)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = add("config", lua_bindings::make_config_callbacks(
                                                [&module](String const& name, Json const& def) {
                                                    return module.parameters.query(name, def);
                                                }));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result =
                    add("entity", lua_bindings::make_entity_callbacks(parentEntity_->get()));
                !result)
                return std::unexpected(std::move(result.error()));
            auto animator = techAnimators_.get_net_element(module.animatorId);
            if (!animator)
                return std::unexpected(std::move(animator.error()));
            if (auto result = add("animator", lua_bindings::make_networked_animator_callbacks(
                                                  *(*animator)->animator));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = add("status", lua_bindings::make_status_controller_callbacks(
                                                statusController_->get()));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto player = as_ref<Player>(parentEntity_->get())) {
                if (auto result =
                        add("player", lua_bindings::make_player_callbacks(root_, player->get()));
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            if (auto added =
                    module.scriptComponent.add_actor_movement_callbacks(movementController_->get());
                !added)
                return std::unexpected(std::move(added.error()));
            auto world = parentEntity_->get().world();
            if (!world)
                return std::unexpected(std::move(world.error()));
            if (auto result = recover_lua_script_error(module.scriptComponent.init(world->get()));
                !result)
                return std::unexpected(std::move(result.error()));
        }
        return {};
    }();
    if (!initialized) {
        auto error = std::move(initialized.error());
        if (auto unloaded = unload_modules_(); !unloaded)
            error = error.with_context(unloaded.error().what());
        return std::unexpected(std::move(error));
    }
    return {};
}

void TechController::reset_moves() {
    transientMoves_ = 0;
}

std::expected<void, StarException> TechController::update_animators_(float dt) {
    for (auto const& module : techModules_) {
        auto animator = techAnimators_.get_net_element_ref(module.animatorId);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        animator->get().set_visible(module.visible);
    }
    auto world = parentEntity_->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    return techAnimators_.try_for_each_net_element(
        [&](TechAnimator& animator) -> std::expected<void, StarException> {
            std::optional<std::reference_wrapper<NetworkedAnimator::DynamicTarget>> target;
            if (!world->get().is_server() && animator.is_visible())
                target = std::ref(animator.dynamicTarget);
            if (auto updated = animator.animator->update(dt, target); !updated)
                return updated;
            if (target)
                target->get().update_position(movementController_->get().position());
            return {};
        });
}

std::expected<LuaCallbacks, StarException>
TechController::make_tech_callbacks_(TechModule& techModule) {
    LuaCallbacks callbacks;
    if (auto result = callbacks.register_callback("aimPosition", [this]() { return aimPosition_; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setVisible",
                                                  [&techModule](bool visible) {
                                                      techModule.visible = visible;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setParentState",
                                                  [this](std::optional<String> const& state)
                                                      -> std::expected<void, StarException> {
                                                      if (state) {
                                                          if (!PARENT_STATE_NAMES)
                                                              return std::unexpected(
                                                                  PARENT_STATE_NAMES.error());
                                                          auto value =
                                                              PARENT_STATE_NAMES->get_left(*state);
                                                          if (!value)
                                                              return std::unexpected(
                                                                  std::move(value.error()));
                                                          parentState_.set(value->get());
                                                      } else {
                                                          parentState_.set({});
                                                      }
                                                      return {};
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setParentDirectives",
                                                  [this, &techModule](
                                                      std::optional<String> const& directives) {
                                                      techModule.parentDirectives =
                                                          directives.value_or(String{});
                                                      DirectivesGroup combined;
                                                      for (auto const& module : techModules_)
                                                          combined.append(module.parentDirectives);
                                                      parentDirectives_.set(std::move(combined));
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setParentHidden",
                                        [this](bool hidden) { parentHidden_.set(hidden); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setParentOffset",
                                                  [this](Vec2F const& offset) {
                                                      xParentOffset_.set(offset[0]);
                                                      yParentOffset_.set(offset[1]);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("parentLounging",
                                        [this]() {
                                            if (auto entity =
                                                    as_ref<LoungingEntity>(parentEntity_->get()))
                                                return entity->get().lounging_in().has_value();
                                            return false;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setToolUsageSuppressed",
                                        [this, &techModule](bool suppressed) {
                                            if (techModule.toolUsageSuppressed == suppressed)
                                                return;
                                            techModule.toolUsageSuppressed = suppressed;
                                            bool anySuppressed = false;
                                            for (auto const& module : techModules_)
                                                anySuppressed |= module.toolUsageSuppressed;
                                            toolUsageSuppressed_.set(anySuppressed);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
