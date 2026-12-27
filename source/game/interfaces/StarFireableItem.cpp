import std;
import star.format;
import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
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
import star.set;
import star.string;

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
import star.drawable;
import star.item;

import star.config_lua_bindings;
import star.fireable_item_lua_bindings;
import star.item_lua_bindings;

namespace Star {

FireableItem::FireableItem()
    : fireTimer(0),
      cooldownTime(10),
      windupTime(0),
      fireWhenReady(false),
      startWhenReady(false),
      cooldown(false),
      alreadyInit(false),
      requireEdgeTrigger(false),
      attemptedFire(false),
      fireOnRelease(false),
      timeFiring(0.0f),
      startTimingFire(false),
      inUse(false),
      walkWhileFiring(false),
      stopWhileFiring(false),
      mode(FireMode::None) {}

std::expected<void, StarException> FireableItem::initialize_fireable(Json const& params) {
    auto initialized = set_params(params);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    fireableParams = params;
    return {};
}

FireableItem::FireableItem(FireableItem const& rhs) : ToolUserItem(rhs), StatusEffectItem(rhs) {
    fireTimer = rhs.fireTimer;
    cooldownTime = rhs.cooldownTime;
    windupTime = rhs.windupTime;
    fireWhenReady = rhs.fireWhenReady;
    startWhenReady = rhs.startWhenReady;
    cooldown = rhs.cooldown;
    alreadyInit = rhs.alreadyInit;
    requireEdgeTrigger = rhs.requireEdgeTrigger;
    attemptedFire = rhs.attemptedFire;
    fireOnRelease = rhs.fireOnRelease;
    timeFiring = rhs.timeFiring;
    startTimingFire = rhs.startTimingFire;
    inUse = rhs.inUse;
    walkWhileFiring = rhs.walkWhileFiring;
    stopWhileFiring = rhs.stopWhileFiring;
    fireableParams = rhs.fireableParams;
    handPosition = rhs.handPosition;
    mode = rhs.mode;
    rejectedUntilPress_ = rhs.rejectedUntilPress_;
}

std::expected<void, StarException> FireableItem::init(ToolUserEntity& owner, ToolHand hand) {
    auto initialized = ToolUserItem::init(owner, hand);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    fireWhenReady = false;
    startWhenReady = false;
    rejectedUntilPress_ = false;
    auto scriptValue = fireableParams.opt("scripts");
    if (!scriptValue)
        return std::unexpected(std::move(scriptValue.error()));
    auto mode = entity_mode();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    if (*mode == EntityMode::Master && *scriptValue) {
        auto scripts = json_decode<StringList>(**scriptValue);
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        if (!scriptComponent) {
            scriptComponent.emplace(owner.root());
            auto setScripts = scriptComponent->set_scripts(std::move(*scripts));
            if (!setScripts)
                return std::unexpected(std::move(setScripts.error()));
        }
        auto item = convert_ref<Item>(*this);
        if (!item)
            return std::unexpected(std::move(item.error()));
        auto configCallbacks = lua_bindings::make_config_callbacks(
            [item = *item](String const& name,
                           Json const& defaultValue) -> std::expected<Json, StarException> {
                return item.get().instance_value(name, defaultValue);
            });
        if (!configCallbacks)
            return std::unexpected(std::move(configCallbacks.error()));
        auto addedConfig = scriptComponent->add_callbacks("config", std::move(*configCallbacks));
        if (!addedConfig)
            return std::unexpected(std::move(addedConfig.error()));
        auto fireableCallbacks = lua_bindings::make_fireable_item_callbacks(*this);
        if (!fireableCallbacks)
            return std::unexpected(std::move(fireableCallbacks.error()));
        auto addedFireable =
            scriptComponent->add_callbacks("fireableItem", std::move(*fireableCallbacks));
        if (!addedFireable)
            return std::unexpected(std::move(addedFireable.error()));
        auto itemCallbacks = lua_bindings::make_item_callbacks(item->get());
        if (!itemCallbacks)
            return std::unexpected(std::move(itemCallbacks.error()));
        auto addedItem = scriptComponent->add_callbacks("item", std::move(*itemCallbacks));
        if (!addedItem)
            return std::unexpected(std::move(addedItem.error()));
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        return recover_lua_script_error(scriptComponent->init(itemWorld->get(), owner));
    }
    return {};
}

std::expected<void, StarException> FireableItem::uninit() {
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (error)
                *error = error->with_context(result.error().what());
            else
                error = std::move(result.error());
        }
    };
    if (scriptComponent) {
        remember(recover_lua_script_error(scriptComponent->uninit()));
        for (auto const& name :
             std::initializer_list<std::string_view>{"config", "fireableItem", "item"})
            remember(scriptComponent->remove_callbacks(name));
    }
    remember(ToolUserItem::uninit());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void FireableItem::cancel_rejected_fire() {
    // A held trigger is dispatched every tick, including after a failed windup.
    rejectedUntilPress_ = true;
    attemptedFire = false;
    fireWhenReady = false;
    startWhenReady = false;
    startTimingFire = false;
    timeFiring = 0;
    inUse = false;
    cooldown = false;
    set_fire_timer(0);
    mode = FireMode::None;
}

std::expected<void, StarException> FireableItem::fire(FireMode fireMode, bool, bool edgeTriggered) {
    if (rejectedUntilPress_) {
        if (!edgeTriggered)
            return {};
        rejectedUntilPress_ = false;
    }
    attemptedFire = true;
    if (ready()) {
        inUse = true;
        startTimingFire = true;
        mode = fireMode;
        if (!requireEdgeTrigger || edgeTriggered) {
            set_fire_timer(windup_time() + cooldown_time());
            if (!fireOnRelease) {
                fireWhenReady = true;
                startWhenReady = true;
            }
        }
    }

    if (scriptComponent) {
        auto invoked = recover_lua_script_error(scriptComponent->invoke("attemptedFire"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    return {};
}

std::expected<void, StarException> FireableItem::end_fire(FireMode fireMode, bool) {
    if (scriptComponent) {
        auto invoked = recover_lua_script_error(scriptComponent->invoke("endFire"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    attemptedFire = false;
    if (fireOnRelease && timeFiring) {
        mode = fireMode;
        auto cooldown = trigger_cooldown();
        if (!cooldown)
            return std::unexpected(std::move(cooldown.error()));
        return fire_triggered();
    }
    return {};
}

FireMode FireableItem::fire_mode() const {
    return mode;
}

float FireableItem::cooldown_time() const {
    return cooldownTime;
}

void FireableItem::set_cooldown_time(float newCooldownTime) {
    cooldownTime = newCooldownTime;
}

float FireableItem::fire_timer() const {
    return fireTimer;
}

void FireableItem::set_fire_timer(float newFireTimer) {
    fireTimer = newFireTimer;
}

bool FireableItem::ready() const {
    return fire_timer() <= 0;
}

bool FireableItem::firing() const {
    return timeFiring > 0;
}

bool FireableItem::in_use() const {
    return inUse;
}

bool FireableItem::walk_while_firing() const {
    return walkWhileFiring;
}

bool FireableItem::stop_while_firing() const {
    return stopWhileFiring;
}

std::expected<bool, StarException> FireableItem::windup() const {
    if (ready())
        return false;

    if (scriptComponent) {
        auto invoked = recover_lua_script_error(scriptComponent->invoke("triggerWindup"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }

    return fire_timer() > cooldown_time();
}

std::expected<void, StarException> FireableItem::update(float dt, FireMode fireMode, bool shifting,
                                                        HashSet<MoveControlType> const&) {
    if (scriptComponent) {
        auto modeName = enum_name<FIRE_MODE_NAMES>(fireMode);
        if (!modeName)
            return std::unexpected(std::move(modeName.error()));
        auto invoked =
            recover_lua_script_error(scriptComponent->invoke("update", dt, *modeName, shifting));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }

    if (attemptedFire) {
        if (startTimingFire) {
            timeFiring += dt;
            if (scriptComponent) {
                auto invoked =
                    recover_lua_script_error(scriptComponent->invoke("continueFire", dt));
                if (!invoked)
                    return std::unexpected(std::move(invoked.error()));
            }
        }
    } else {
        timeFiring = 0.0f;
        startTimingFire = false;
    }
    attemptedFire = false;

    auto mode = entity_mode();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    if (*mode == EntityMode::Master) {
        if (fire_timer() > 0.0f) {
            set_fire_timer(fire_timer() - dt);
            if (fire_timer() < 0.0f) {
                set_fire_timer(0.0f);
                inUse = false;
            }
        }
        if (fire_timer() <= 0) {
            cooldown = false;
        }
        if (startWhenReady) {
            startWhenReady = false;
            auto started = start_triggered();
            if (!started)
                return std::unexpected(std::move(started.error()));
        }
        if (fireWhenReady) {
            if (fire_timer() <= cooldown_time()) {
                fireWhenReady = false;
                auto fired = fire_triggered();
                if (!fired)
                    return std::unexpected(std::move(fired.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> FireableItem::trigger_cooldown() {
    set_fire_timer(cooldown_time());
    cooldown = true;
    if (scriptComponent) {
        auto invoked = recover_lua_script_error(scriptComponent->invoke("triggerCooldown"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    return {};
}

bool FireableItem::cooling_down() const {
    return cooldown;
}

void FireableItem::set_cooling_down(bool coolingdown) {
    cooldown = coolingdown;
}

float FireableItem::time_firing() const {
    return timeFiring;
}

void FireableItem::set_time_firing(float newTimeFiring) {
    timeFiring = newTimeFiring;
}

Vec2F FireableItem::hand_position() const {
    return handPosition;
}

Vec2F FireableItem::fire_position() const {
    return Vec2F();
}

std::expected<Json, StarException> FireableItem::fireable_param(String const& key) const {
    return fireableParams.get(key);
}

std::expected<Json, StarException> FireableItem::fireable_param(String const& key,
                                                                Json const& defaultVal) const {
    return fireableParams.get(key, defaultVal);
}

bool FireableItem::valid_aim_pos(Vec2F const&) {
    return true;
}

std::expected<void, StarException> FireableItem::set_params(Json const& params) {
    if (!alreadyInit) {
        auto windup = params.get<float>("windupTime", 0.0f);
        if (!windup)
            return std::unexpected(std::move(windup.error()));
        windupTime = *windup;
        auto fireTime = params.get<float>("fireTime", 0.15f);
        if (!fireTime)
            return std::unexpected(std::move(fireTime.error()));
        auto cooldown = params.get<float>("cooldown", *fireTime - windupTime);
        if (!cooldown)
            return std::unexpected(std::move(cooldown.error()));
        cooldownTime = *cooldown;
        auto hasPosition = params.contains("handPosition");
        if (!hasPosition)
            return std::unexpected(std::move(hasPosition.error()));
        if (*hasPosition) {
            auto position = params.get<Vec2F>("handPosition");
            if (!position)
                return std::unexpected(std::move(position.error()));
            handPosition = *position;
        }
        auto edge = params.get<bool>("edgeTrigger", false);
        if (!edge)
            return std::unexpected(std::move(edge.error()));
        requireEdgeTrigger = *edge;
        auto release = params.get<bool>("fireOnRelease", false);
        if (!release)
            return std::unexpected(std::move(release.error()));
        fireOnRelease = *release;
        auto walk = params.get<bool>("walkWhileFiring", false);
        if (!walk)
            return std::unexpected(std::move(walk.error()));
        walkWhileFiring = *walk;
        auto stop = params.get<bool>("stopWhileFiring", false);
        if (!stop)
            return std::unexpected(std::move(stop.error()));
        stopWhileFiring = *stop;
        alreadyInit = true;
    }
    return {};
}

std::expected<void, StarException> FireableItem::set_fireable_param(String const& key,
                                                                    Json const& value) {
    auto updated = fireableParams.set(key, value);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    fireableParams = std::move(*updated);
    return {};
}

std::expected<void, StarException> FireableItem::start_triggered() {
    if (scriptComponent) {
        auto invoked = recover_lua_script_error(scriptComponent->invoke("startTriggered"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    return {};
}

std::expected<void, StarException> FireableItem::fire_triggered() {
    if (scriptComponent) {
        auto invoked = recover_lua_script_error(scriptComponent->invoke("fireTriggered"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    return {};
}

std::expected<Vec2F, StarException> FireableItem::owner_fire_position() const {
    if (!initialized())
        return std::unexpected(StarException("FireableItem uninitialized in ownerFirePosition"));
    auto ownerResult = owner();
    if (!ownerResult)
        return std::unexpected(std::move(ownerResult.error()));
    auto handResult = hand();
    if (!handResult)
        return std::unexpected(std::move(handResult.error()));
    return ownerResult->get().hand_position(*handResult, (this->fire_position() - hand_position()) /
                                                             TILE_PIXELS);
}

float FireableItem::windup_time() const {
    return windupTime;
}

void FireableItem::set_windup_time(float time) {
    windupTime = time;
}

std::expected<List<PersistentStatusEffect>, StarException> FireableItem::status_effects() const {
    return List<PersistentStatusEffect>{};
}

}  // namespace Star
