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
    TechController::ParentStateNames = EnumMap<TechController::ParentState>::create(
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
    : m_root(root),
      m_tech_animators([&root] { return TechAnimator::create(root); }) {

    m_moveRun = false;
    m_movePrimaryFire = false;
    m_moveAltFire = false;
    m_moveUp = false;
    m_moveDown = false;
    m_moveLeft = false;
    m_moveRight = false;
    m_moveJump = false;
    m_moveSpecial1 = false;
    m_moveSpecial2 = false;
    m_moveSpecial3 = false;

    m_xParentOffset.set_fixed_point_base(0.003125);
    m_yParentOffset.set_fixed_point_base(0.003125);
    m_xParentOffset.set_interpolator(lerp<float, float>);
    m_yParentOffset.set_interpolator(lerp<float, float>);
}

std::expected<std::shared_ptr<TechController>, StarException> TechController::create(Root& root) {
    auto controller = std::shared_ptr<TechController>(new TechController(root));
    for (std::reference_wrapper<NetElement> element :
         {std::ref<NetElement>(controller->m_tech_animators),
          std::ref<NetElement>(controller->m_parentState),
          std::ref<NetElement>(controller->m_parentDirectives),
          std::ref<NetElement>(controller->m_xParentOffset),
          std::ref<NetElement>(controller->m_yParentOffset),
          std::ref<NetElement>(controller->m_parentHidden),
          std::ref<NetElement>(controller->m_toolUsageSuppressed)}) {
        auto added = controller->add_net_element(element.get());
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return controller;
}

std::expected<Json, StarException> TechController::disk_store() {
    JsonArray modules;
    if (m_overridden_tech) {
        for (auto const& name : *m_overridden_tech)
            modules.push_back(JsonObject{{"module", name}, {"scriptData", JsonObject()}});
    } else {
        for (auto const& module : m_tech_modules) {
            auto storage = module.script_component.get_script_storage();
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            modules.push_back(
                JsonObject{{"module", module.name}, {"scriptData", std::move(*storage)}});
        }
    }
    return JsonObject{{"techModules", std::move(modules)}};
}

std::expected<void, StarException> TechController::disk_load(Json const& store) {
    if (m_switching_tech)
        return std::unexpected(tech_switch_in_progress());
    m_switching_tech = true;
    auto finish = make_scope_exit([this] { m_switching_tech = false; });

    auto modules = store.get_array("techModules", {});
    if (!modules)
        return std::unexpected(std::move(modules.error()));
    List<std::tuple<String, JsonObject>> module_inits;
    for (auto const& module : *modules) {
        auto name = module.get_string("module");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto data = module.get_object("scriptData", {});
        if (!data)
            return std::unexpected(std::move(data.error()));
        module_inits.push_back(std::make_tuple(std::move(*name), std::move(*data)));
    }
    auto database = m_root.tech_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    PreparedTechModules prepared;
    for (auto& [name, storage] : module_inits) {
        if (auto result = prepare_tech_module(prepared, **database, name, std::move(storage));
            !result)
            return result;
    }
    return install_tech_modules(std::move(prepared), false);
}

std::expected<void, StarException>
TechController::init(Entity& parent_entity, ActorMovementController& movement_controller,
                     StatusController& status_controller) {
    if (m_switching_tech)
        return std::unexpected(tech_switch_in_progress());
    m_switching_tech = true;
    auto finish = make_scope_exit([this] { m_switching_tech = false; });

    m_parent_entity = std::ref(parent_entity);
    m_movement_controller = std::ref(movement_controller);
    m_status_controller = std::ref(status_controller);

    m_moveRun = false;
    m_movePrimaryFire = false;
    m_moveAltFire = false;
    resetMoves();

    if (m_parent_entity->get().isMaster()) {
        auto initialized = initialize_modules();
        m_tech_sync_pending = !initialized;
        if (!initialized)
            m_overridden_tech.reset();
        return initialized;
    }
    return {};
}

std::expected<void, StarException> TechController::uninit() {
    if (m_switching_tech)
        return std::unexpected(tech_switch_in_progress());
    m_switching_tech = true;
    auto finish = make_scope_exit([this] { m_switching_tech = false; });

    auto unloaded = unload_modules();
    m_parent_entity.reset();
    m_movement_controller.reset();
    m_status_controller.reset();
    return unloaded;
}

std::expected<void, StarException>
TechController::sync_equipped_tech(HashMap<TechType, String> const& equipped) {
    if (m_overridden_tech)
        return {};
    auto names = equipped.value_view();
    if (!m_tech_sync_pending &&
        std::ranges::equal(names, m_tech_modules, {}, std::identity{},
                           [](TechModule const& module) -> String const& { return module.name; }))
        return {};
    return load_tech_names(names);
}

template <std::ranges::input_range Names>
requires std::convertible_to<std::ranges::range_reference_t<Names>, String const&>
std::expected<void, StarException> TechController::load_tech_names(Names&& names) {
    if (m_switching_tech)
        return std::unexpected(tech_switch_in_progress());
    m_switching_tech = true;
    auto finish = make_scope_exit([this] { m_switching_tech = false; });

    auto database = m_root.tech_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    PreparedTechModules prepared;
    if constexpr (std::ranges::sized_range<Names>)
        prepared.animators.reserve(std::ranges::size(names));
    for (String const& name : names) {
        if (auto result = prepare_tech_module(prepared, **database, name, {}); !result)
            return result;
    }
    return install_tech_modules(std::move(prepared), m_parent_entity.has_value());
}

std::expected<void, StarException> TechController::reload_tech() {
    return load_tech_names(std::as_const(m_tech_modules) |
                           std::views::transform([](TechModule const& module) -> String const& {
                               return module.name;
                           }));
}

bool TechController::tech_overridden() const {
    return static_cast<bool>(m_overridden_tech);
}

std::expected<void, StarException>
TechController::set_override_tech(StringList const& tech_modules) {
    if (m_switching_tech)
        return std::unexpected(tech_switch_in_progress());
    std::optional<StringList> original;
    if (!m_overridden_tech)
        original = transform<StringList>(m_tech_modules,
                                         [](TechModule const& module) { return module.name; });
    if (auto loaded = load_tech_names(tech_modules); !loaded)
        return loaded;
    if (original)
        m_overridden_tech = std::move(original);
    return {};
}

std::expected<void, StarException> TechController::clear_override_tech() {
    if (m_switching_tech)
        return std::unexpected(tech_switch_in_progress());
    if (m_overridden_tech) {
        auto loaded = load_tech_names(*m_overridden_tech);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        m_overridden_tech.reset();
    }
    return {};
}

void TechController::setShouldRun(bool shouldRun) {
    m_moveRun = shouldRun;
}

void TechController::beginPrimaryFire() {
    m_movePrimaryFire = true;
}

void TechController::beginAltFire() {
    m_moveAltFire = true;
}

void TechController::endPrimaryFire() {
    m_movePrimaryFire = false;
}

void TechController::endAltFire() {
    m_moveAltFire = false;
}

void TechController::moveUp() {
    m_moveUp = true;
}

void TechController::moveDown() {
    m_moveDown = true;
}

void TechController::moveLeft() {
    m_moveLeft = true;
}

void TechController::moveRight() {
    m_moveRight = true;
}

void TechController::jump() {
    m_moveJump = true;
}

void TechController::special(int specialKey) {
    if (specialKey == 1)
        m_moveSpecial1 = true;
    if (specialKey == 2)
        m_moveSpecial2 = true;
    if (specialKey == 3)
        m_moveSpecial3 = true;
}

void TechController::setAimPosition(Vec2F const& aimPosition) {
    m_aimPosition = aimPosition;
}

std::expected<void, StarException> TechController::tickMaster(float dt) {
    // if there's no gravity, fly instead of walking
    if (m_movement_controller->get().zero_g()) {
        if (m_moveRight || m_moveLeft || m_moveUp || m_moveDown) {
            Vec2F flightControl = {0, 0};

            if (m_moveRight)
                flightControl[0]++;
            if (m_moveLeft)
                flightControl[0]--;
            if (m_moveUp)
                flightControl[1]++;
            if (m_moveDown)
                flightControl[1]--;

            m_movement_controller->get().control_fly(flightControl);
        }
    } else {
        if (m_moveLeft != m_moveRight)
            m_movement_controller->get().control_move(m_moveLeft ? Direction::Left
                                                                 : Direction::Right,
                                                      m_moveRun);

        if (m_moveJump && !m_moveDown)
            m_movement_controller->get().control_jump();

        if (m_movement_controller->get().on_ground() && m_moveDown && !m_moveJump)
            m_movement_controller->get().control_crouch();
        else if (m_moveDown)
            m_movement_controller->get().control_down();
    }

    for (auto& module : m_tech_modules) {
        JsonObject moves = {{"run", m_moveRun},
                            {"up", m_moveUp},
                            {"down", m_moveDown},
                            {"left", m_moveLeft},
                            {"right", m_moveRight},
                            {"jump", m_moveJump},
                            {"primaryFire", m_movePrimaryFire},
                            {"altFire", m_moveAltFire},
                            {"special1", m_moveSpecial1},
                            {"special2", m_moveSpecial2},
                            {"special3", m_moveSpecial3}};

        auto updated = recover_lua_script_error(module.script_component.update(
            JsonObject{{"moves", moves}, {"dt", module.script_component.update_dt(dt)}}));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    resetMoves();
    return updateAnimators(dt);
}

std::expected<void, StarException> TechController::tickSlave(float dt) {
    resetMoves();
    return updateAnimators(dt);
}

std::optional<TechController::ParentState> TechController::parentState() const {
    return m_parentState.get();
}

DirectivesGroup const& TechController::parentDirectives() const {
    return m_parentDirectives.get();
}

Vec2F TechController::parentOffset() const {
    return {m_xParentOffset.get(), m_yParentOffset.get()};
}

bool TechController::toolUsageSuppressed() const {
    return m_toolUsageSuppressed.get();
}

bool TechController::parentHidden() const {
    return m_parentHidden.get();
}

std::expected<List<Drawable>, StarException> TechController::backDrawables(float interpolation) {
    List<Drawable> drawables;

    for (auto const& animator : m_tech_animators.net_elements()) {
        if (animator->isVisible()) {
            auto sample = animator->animator->sample(interpolation);
            auto pieces = sample.drawables_with_z_level(m_movement_controller->get().position());
            if (!pieces)
                return std::unexpected(std::move(pieces.error()));
            for (auto& piece : *pieces) {
                if (piece.second < 0.0f)
                    drawables.push_back(std::move(piece.first));
            }
        }
    }

    return drawables;
}

std::expected<List<Drawable>, StarException> TechController::frontDrawables(float interpolation) {
    List<Drawable> drawables;

    for (auto const& animator : m_tech_animators.net_elements()) {
        if (animator->isVisible()) {
            auto sample = animator->animator->sample(interpolation);
            auto pieces = sample.drawables_with_z_level(m_movement_controller->get().position());
            if (!pieces)
                return std::unexpected(std::move(pieces.error()));
            for (auto& piece : *pieces) {
                if (piece.second >= 0.0f)
                    drawables.push_back(std::move(piece.first));
            }
        }
    }

    return drawables;
}

std::expected<void, StarException> TechController::append_light_sources(List<LightSource>& lights,
                                                                        float interpolation) const {
    auto first_light = lights.size();
    auto rollback = make_scope_exit([&] { lights.resize(first_light); });
    for (auto const& animator : m_tech_animators.net_elements()) {
        if (!animator->isVisible())
            continue;
        auto sample = animator->animator->sample(interpolation);
        if (auto result =
                sample.append_light_sources(lights, m_movement_controller->get().position());
            !result)
            return std::unexpected(std::move(result.error()));
    }
    rollback.release();
    return {};
}

List<std::shared_ptr<AudioInstance>> TechController::pullNewAudios() {
    List<std::shared_ptr<AudioInstance>> newAudios;

    m_tech_animators.for_each_net_element([&](TechAnimator& animator) {
        if (animator.isVisible())
            newAudios.append_range(animator.dynamicTarget.pull_new_audios());
        else
            animator.dynamicTarget.pull_new_audios();
    });

    return newAudios;
}

List<Particle> TechController::pullNewParticles() {
    List<Particle> newParticles;

    m_tech_animators.for_each_net_element([&](TechAnimator& animator) {
        if (animator.isVisible())
            newParticles.append_range(animator.dynamicTarget.pull_new_particles());
        else
            animator.dynamicTarget.pull_new_particles();
    });

    return newParticles;
}

MessageResponseResult TechController::receive_message(String const& message, bool local_message,
                                                      JsonArray const& args) {
    for (auto& module : m_tech_modules) {
        auto response = recover_lua_script_error(
            module.script_component.handle_message(message, local_message, args));
        if (!response || *response)
            return response;
    }
    return std::nullopt;
}

TechController::TechAnimator::TechAnimator(Root& root) : m_root(root) {}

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
        config ? NetworkedAnimator::create(m_root, *config) : NetworkedAnimator::create(m_root);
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
TechController::TechAnimator::enable_net_interpolation(float extrapolation_hint) {
    return netGroup.enable_net_interpolation(extrapolation_hint);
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

void TechController::TechAnimator::setVisible(bool visible) {
    this->visible.set(visible);
    if (!visible)
        dynamicTarget.stop_audio();
}

bool TechController::TechAnimator::isVisible() const {
    return visible.get();
}

std::expected<void, StarException>
TechController::prepare_tech_module(PreparedTechModules& prepared, TechDatabase const& database,
                                    String const& name, JsonObject storage) {
    auto found = database.find_tech(name);
    if (!found)
        return m_root.logger().warn("Tech module '{}' not found in tech database", name);

    auto const& config = found->get();
    auto visible = config.parameters.get_bool("visible", true);
    if (!visible)
        return std::unexpected(std::move(visible.error()));
    auto animator = TechAnimator::create(m_root, config.animation_config);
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
    auto& module = prepared.modules.emplace_back(m_root, config.name, config.parameters);
    module.visible = *visible;
    if (auto installed = module.script_component.set_scripts(config.scripts); !installed)
        return installed;
    if (auto stored = module.script_component.set_script_storage(std::move(storage)); !stored)
        return stored;
    prepared.animators.push_back(std::move(*animator));
    return {};
}

std::expected<void, StarException>
TechController::install_tech_modules(PreparedTechModules&& prepared, bool initialize_scripts) {
    // After a lifecycle hook runs, even an error cannot restore its external effects.
    // Drop the override gate on this path so the next equipment sync can rebuild.
    m_tech_sync_pending = true;
    auto cancel_override = make_scope_exit([this] { m_overridden_tech.reset(); });
    if (auto unloaded = unload_modules(); !unloaded)
        return unloaded;
    m_tech_modules.clear();
    m_tech_animators.clear_net_elements();

    auto animator = prepared.animators.begin();
    for (auto& module : prepared.modules) {
        auto added = m_tech_animators.add_net_element(std::move(*animator++));
        if (!added) {
            m_tech_animators.clear_net_elements();
            return std::unexpected(std::move(added.error()));
        }
        module.animator_id = *added;
    }
    m_tech_modules = std::move(prepared.modules);
    if (initialize_scripts) {
        if (auto initialized = initialize_modules(); !initialized)
            return initialized;
    }
    m_tech_sync_pending = false;
    cancel_override.release();
    return {};
}

std::expected<void, StarException> TechController::unload_modules() {
    std::optional<StarException> error;
    for (auto& module : m_tech_modules) {
        if (auto unloaded = unload_module(module); !unloaded) {
            if (error)
                *error = error->with_context(unloaded.error().what());
            else
                error = std::move(unloaded.error());
        }
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> TechController::unload_module(TechModule& module) {
    std::optional<StarException> error;
    auto remember = [&](StarException next) {
        if (error)
            *error = error->with_context(next.what());
        else
            error = std::move(next);
    };
    if (auto unloaded = recover_lua_script_error(module.script_component.uninit()); !unloaded)
        remember(std::move(unloaded.error()));
    for (auto name : std::initializer_list<std::string_view>{"tech", "config", "entity", "animator",
                                                             "status", "player"}) {
        if (auto removed = module.script_component.remove_callbacks(name); !removed)
            remember(std::move(removed.error()));
    }
    if (auto removed = module.script_component.remove_actor_movement_callbacks(); !removed)
        remember(std::move(removed.error()));
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> TechController::initialize_modules() {
    auto initialized = [&]() -> std::expected<void, StarException> {
        for (auto& module : m_tech_modules) {
            auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
                -> std::expected<void, StarException> {
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                return module.script_component.add_callbacks(std::move(name),
                                                             std::move(*callbacks));
            };
            if (auto result = add("tech", make_tech_callbacks(module)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = add("config", lua_bindings::makeConfigCallbacks(
                                                [&module](String const& name, Json const& def) {
                                                    return module.parameters.query(name, def);
                                                }));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result =
                    add("entity", lua_bindings::makeEntityCallbacks(m_parent_entity->get()));
                !result)
                return std::unexpected(std::move(result.error()));
            auto animator = m_tech_animators.get_net_element(module.animator_id);
            if (!animator)
                return std::unexpected(std::move(animator.error()));
            if (auto result = add("animator", lua_bindings::make_networked_animator_callbacks(
                                                  *(*animator)->animator));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = add("status", lua_bindings::make_status_controller_callbacks(
                                                m_status_controller->get()));
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto player = as_ref<Player>(m_parent_entity->get())) {
                if (auto result =
                        add("player", lua_bindings::make_player_callbacks(m_root, player->get()));
                    !result)
                    return std::unexpected(std::move(result.error()));
            }
            if (auto added = module.script_component.add_actor_movement_callbacks(
                    m_movement_controller->get());
                !added)
                return std::unexpected(std::move(added.error()));
            auto world = m_parent_entity->get().world();
            if (!world)
                return std::unexpected(std::move(world.error()));
            if (auto result = recover_lua_script_error(module.script_component.init(world->get()));
                !result)
                return std::unexpected(std::move(result.error()));
        }
        return {};
    }();
    if (!initialized) {
        auto error = std::move(initialized.error());
        if (auto unloaded = unload_modules(); !unloaded)
            error = error.with_context(unloaded.error().what());
        return std::unexpected(std::move(error));
    }
    return {};
}

void TechController::resetMoves() {
    m_moveRun = false;
    m_moveUp = false;
    m_moveDown = false;
    m_moveLeft = false;
    m_moveRight = false;
    m_moveJump = false;
    m_moveSpecial1 = false;
    m_moveSpecial2 = false;
    m_moveSpecial3 = false;
}

std::expected<void, StarException> TechController::updateAnimators(float dt) {
    for (auto const& module : m_tech_modules) {
        auto animator = m_tech_animators.get_net_element_ref(module.animator_id);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        animator->get().setVisible(module.visible);
    }
    auto world = m_parent_entity->get().world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    for (auto const& animator : m_tech_animators.net_elements()) {
        auto dynamicTarget =
            world->get().isServer() || !animator->isVisible()
                ? std::optional<std::reference_wrapper<NetworkedAnimator::DynamicTarget>>{}
                : std::optional{std::ref(animator->dynamicTarget)};
        auto updated = animator->animator->update(dt, dynamicTarget);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        if (dynamicTarget)
            dynamicTarget->get().update_position(m_movement_controller->get().position());
    }
    return {};
}

std::expected<LuaCallbacks, StarException>
TechController::make_tech_callbacks(TechModule& tech_module) {
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("aimPosition", [this]() { return m_aimPosition; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setVisible",
                                                  [&tech_module](bool visible) {
                                                      tech_module.visible = visible;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setParentState",
                                                  [this](std::optional<String> const& state)
                                                      -> std::expected<void, StarException> {
                                                      if (state) {
                                                          if (!ParentStateNames)
                                                              return std::unexpected(
                                                                  ParentStateNames.error());
                                                          auto value =
                                                              ParentStateNames->get_left(*state);
                                                          if (!value)
                                                              return std::unexpected(
                                                                  std::move(value.error()));
                                                          m_parentState.set(value->get());
                                                      } else {
                                                          m_parentState.set({});
                                                      }
                                                      return {};
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setParentDirectives",
                                                  [this, &tech_module](
                                                      std::optional<String> const& directives) {
                                                      tech_module.parentDirectives =
                                                          directives.value_or(String{});
                                                      DirectivesGroup combined;
                                                      for (auto const& module : m_tech_modules)
                                                          combined.append(module.parentDirectives);
                                                      m_parentDirectives.set(std::move(combined));
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setParentHidden",
                                        [this](bool hidden) { m_parentHidden.set(hidden); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setParentOffset",
                                                  [this](Vec2F const& offset) {
                                                      m_xParentOffset.set(offset[0]);
                                                      m_yParentOffset.set(offset[1]);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("parentLounging",
                                        [this]() {
                                            if (auto entity =
                                                    as_ref<LoungingEntity>(m_parent_entity->get()))
                                                return entity->get().lounging_in().has_value();
                                            return false;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setToolUsageSuppressed",
                                        [this, &tech_module](bool suppressed) {
                                            if (tech_module.tool_usage_suppressed == suppressed)
                                                return;
                                            tech_module.tool_usage_suppressed = suppressed;
                                            bool anySuppressed = false;
                                            for (auto const& module : m_tech_modules)
                                                anySuppressed |= module.tool_usage_suppressed;
                                            m_toolUsageSuppressed.set(anySuppressed);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
