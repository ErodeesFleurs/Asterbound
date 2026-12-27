module;
import std;
import star.format;
import star.lua;
import star.lua_components;
import star.world;
import star.string;
import star.rpc_promise;
import star.json;
import star.game_types;
import star.message_types;
import star.list;
import star.vector;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.actor_intent;
import star.lua_converters;
import star.lua_game_converters;
import star.movement_controller_lua_bindings;
import star.math_common;
import star.algorithm;
import star.output_proxy;

namespace Star {

class Root;

template <typename ResultType, typename... ArgTypes>
concept lua_movement_update_call = requires(LuaContext const& context, ArgTypes&&... args) {
    context.invoke_path_if_present<ResultType>("update", std::forward<ArgTypes>(args)...);
};

// Callbacks borrow a fixed-address host. The native intent, not the Lua
// session, owns command merging, path receipts and between-update replay.
class LuaScriptMovement {
public:
    explicit LuaScriptMovement(LuaBaseComponent& host) : host_(host) {}
    LuaScriptMovement(LuaScriptMovement const&) = delete;
    LuaScriptMovement& operator=(LuaScriptMovement const&) = delete;
    [[nodiscard]] std::expected<void, StarException>
    add_actor_movement_callbacks(ActorMovementController& controller);
    [[nodiscard]] std::expected<void, StarException> remove_actor_movement_callbacks();
    bool auto_clear_controls() const;
    void set_auto_clear_controls(bool enabled);
    void context_shutdown() {
        intent_.clear();
        autoClearControls_ = true;
    }
    [[nodiscard]] std::expected<void, StarException> replay() {
        if (movementController_)
            return intent_.apply(movementController_->get());
        return {};
    }
    // Sample readiness before dispatch. Thread messages can change the
    // current period; they must still drain on a non-decision frame.
    template <typename Invoke>
    [[nodiscard]] auto update(bool ready, Invoke&& invoke) -> std::invoke_result_t<Invoke> {
        if (ready && autoClearControls_)
            intent_.clear();
        auto result = std::forward<Invoke>(invoke)();
        // Reentry can replace the binding or retire the session and its intent.
        if (auto applied = replay(); !applied) {
            if (!result)
                return std::unexpected(
                    applied.error().with_related(result.error(),
                                                 "Original Lua movement update failure"));
            return std::unexpected(std::move(applied.error()));
        }
        return result;
    }
private:
    LuaBaseComponent& host_;
    std::optional<std::reference_wrapper<ActorMovementController>> movementController_;
    bool autoClearControls_ = true;
    ActorIntent intent_;
};

[[nodiscard]] inline std::expected<void, StarException>
LuaScriptMovement::add_actor_movement_callbacks(ActorMovementController& controller) {
    auto built = lua_bindings::make_movement_controller_callbacks(controller);
    if (!built)
        return std::unexpected(std::move(built.error()));
    auto callbacks = std::move(*built);
    callbacks.remove_callback("setVelocity");
    if (auto result =
            callbacks.register_callback("setVelocity",
                                        [&self = *this](Vec2F const& velocity) {
                                            self.intent_.cancelPath = true;
                                            self.movementController_->get().set_velocity(velocity);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("setXVelocity");
    if (auto result =
            callbacks.register_callback("setXVelocity",
                                        [&self = *this](float velocity) {
                                            self.intent_.cancelPath = true;
                                            self.movementController_->get().set_x_velocity(
                                                velocity);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("setYVelocity");
    if (auto result =
            callbacks.register_callback("setYVelocity",
                                        [&self = *this](float velocity) {
                                            self.intent_.cancelPath = true;
                                            self.movementController_->get().set_y_velocity(
                                                velocity);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("addMomentum");
    if (auto result =
            callbacks.register_callback("addMomentum",
                                        [&self = *this](Vec2F const& momentum) {
                                            self.intent_.cancelPath = true;
                                            self.movementController_->get().add_momentum(momentum);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("setRotation");
    if (auto result =
            callbacks.register_callback("setRotation",
                                        [&self = *this](float rotation) {
                                            self.intent_.cancelPath = true;
                                            self.movementController_->get().set_rotation(rotation);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setAnchorState",
                                        [&self = *this](EntityId entity, std::size_t position) {
                                            return self.movementController_->get().set_anchor_state(
                                                {.entityId = entity, .positionIndex = position});
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("resetAnchorState",
                                                  [&self = *this]() {
                                                      return self.movementController_->get()
                                                          .reset_anchor_state();
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("anchorState",
                                   [&self = *this]() {
                                       if (auto state =
                                               self.movementController_->get().anchor_state())
                                           return LuaVariadic<LuaValue>{LuaInt(state->entityId),
                                                                        LuaInt(
                                                                            state->positionIndex)};
                                       return LuaVariadic<LuaValue>{};
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("baseParameters",
                                                  [&self = *this]() {
                                                      return self.movementController_->get()
                                                          .base_parameters();
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("walking",
                                        [&self = *this]() {
                                            return self.movementController_->get().walking();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("running",
                                        [&self = *this]() {
                                            return self.movementController_->get().running();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("movingDirection",
                                        [&self = *this]() {
                                            return numerical_direction(
                                                self.movementController_->get().moving_direction());
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("facingDirection",
                                        [&self = *this]() {
                                            return numerical_direction(
                                                self.movementController_->get().facing_direction());
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("crouching",
                                        [&self = *this]() {
                                            return self.movementController_->get().crouching();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("flying",
                                        [&self = *this]() {
                                            return self.movementController_->get().flying();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("falling",
                                        [&self = *this]() {
                                            return self.movementController_->get().falling();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("canJump",
                                        [&self = *this]() {
                                            return self.movementController_->get().can_jump();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("jumping",
                                        [&self = *this]() {
                                            return self.movementController_->get().jumping();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("groundMovement",
                                                  [&self = *this]() {
                                                      return self.movementController_->get()
                                                          .ground_movement();
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("liquidMovement",
                                                  [&self = *this]() {
                                                      return self.movementController_->get()
                                                          .liquid_movement();
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlRotation",
                                                  [&intent = intent_](float rotation) {
                                                      intent.rotation += rotation;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlAcceleration",
                                                  [&intent = intent_](Vec2F const& acceleration) {
                                                      intent.acceleration += acceleration;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlForce",
                                                  [&intent = intent_](Vec2F const& force) {
                                                      intent.force += force;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlApproachVelocity",
                                        [&intent = intent_](Vec2F const& velocity, float force) {
                                            intent.approach.emplace(velocity, force);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlApproachVelocityAlongAngle",
                                        [&intent = intent_](float angle, float velocity,
                                                            float force, bool positive) {
                                            intent.approachAlongAngle.emplace(angle, velocity,
                                                                              force, positive);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlApproachXVelocity",
                                        [&intent = intent_](float velocity, float force) {
                                            intent.approachAlongAngle.emplace(0.0f, velocity, force,
                                                                              false);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlApproachYVelocity",
                                        [&intent = intent_](float velocity, float force) {
                                            intent.approachAlongAngle.emplace(std::numbers::pi /
                                                                                  2.0f,
                                                                              velocity, force,
                                                                              false);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlParameters",
                                        [&intent = intent_](ActorMovementParameters patch) {
                                            intent.patch(std::move(patch));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlModifiers",
                                                  [&intent = intent_](
                                                      ActorMovementModifiers const& modifiers) {
                                                      intent.modify(modifiers);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlMove",
                                        [&self = *this](std::optional<float> const& direction,
                                                        std::optional<bool> const& run) {
                                            if (auto value =
                                                    direction_of(direction.value_or(float{})))
                                                self.intent_.move.emplace(*value,
                                                                          run.value_or(true));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlFace",
                                        [&self = *this](std::optional<float> const& direction) {
                                            if (auto value =
                                                    direction_of(direction.value_or(float{})))
                                                self.intent_.face = *value;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlDown",
                                                  [&intent = intent_]() { intent.down = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlCrouch",
                                                  [&intent = intent_]() { intent.crouch = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlJump",
                                        [&intent = intent_](bool jump) { intent.jump = jump; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlHoldJump",
                                        [&intent = intent_]() { intent.holdJump = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlFly",
                                                  [&intent = intent_](Vec2F const& velocity) {
                                                      intent.fly = velocity;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlPathMove",
                                        [&self = *this](Vec2F const& position,
                                                        std::optional<bool> run,
                                                        std::optional<platformer_a_star::Parameters>
                                                            parameters)
                                            -> std::expected<std::optional<bool>, StarException> {
                                            return self.intent_
                                                .request_path(self.movementController_->get(),
                                                              position, run.value_or(false),
                                                              std::move(parameters));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("pathfinding",
                                        [&self = *this]() {
                                            return self.movementController_->get().pathfinding();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool>("autoClearControls",
                      std::bind_front(&LuaScriptMovement::auto_clear_controls, std::ref(*this)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, bool>("setAutoClearControls",
                                  std::bind_front(&LuaScriptMovement::set_auto_clear_controls,
                                                  std::ref(*this)));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<void>("clearControls",
                                                             std::bind_front(&ActorIntent::clear,
                                                                             std::ref(intent_)));
        !result)
        return std::unexpected(std::move(result.error()));
    auto previous = movementController_;
    movementController_ = std::ref(controller);
    if (auto added = host_.add_callbacks("mcontroller", std::move(callbacks)); !added) {
        movementController_ = previous;
        return std::unexpected(std::move(added.error()));
    }
    return {};
}

[[nodiscard]] inline std::expected<void, StarException>
LuaScriptMovement::remove_actor_movement_callbacks() {
    auto removed = host_.remove_callbacks("mcontroller");
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    movementController_.reset();
    return {};
}

inline bool LuaScriptMovement::auto_clear_controls() const {
    return autoClearControls_;
}

inline void LuaScriptMovement::set_auto_clear_controls(bool enabled) {
    autoClearControls_ = enabled;
}

// Persistent entity scripts snapshot storage before stopping child threads.
class LuaActorScript final : public LuaBaseComponent {
public:
    explicit LuaActorScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this),
          storage_(*this),
          messages_(*this),
          movement_(*this) {}
    ~LuaActorScript() override {
        update_.destroy();
    }
    // Sample the same clock used by script.setUpdateDelta and setUpdatePhase.
    // Do not infer sleep from an empty initial script list or a previous turn.
    template <typename OnTurn>
    [[nodiscard]] std::expected<void, StarException> advance(float dt, OnTurn&& onTurn) {
        auto elapsed = update_.update_dt(dt);
        auto turn = update_.begin_turn_();
        onTurn(turn);
        if (turn == LuaScriptUpdate::Turn::Sleep)
            return movement_.replay();
        auto result =
            recover_lua_script_error(movement_.update(turn == LuaScriptUpdate::Turn::Decision, [&] {
                return update_.dispatch_<LuaValue, false>(elapsed);
            }));
        if (!result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename ResultType = LuaValue, typename... ArgTypes>
    requires lua_movement_update_call<ResultType, ArgTypes...>
    [[nodiscard]] std::expected<std::optional<ResultType>, StarException>
    update(ArgTypes&&... args) {
        return movement_.update(update_.update_ready(), [&] {
            return update_.template update<ResultType>(std::forward<ArgTypes>(args)...);
        });
    }
    template <std::invocable MakeArg>
    requires lua_movement_update_call<LuaValue, std::invoke_result_t<MakeArg>>
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    update_with_deferred_arg(MakeArg&& makeArg) {
        return movement_.update(update_.update_ready(), [&] {
            return update_.update_with_deferred_arg(std::forward<MakeArg>(makeArg));
        });
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] std::expected<JsonObject, StarException> get_script_storage() const {
        return storage_.get_script_storage();
    }
    [[nodiscard]] std::expected<void, StarException> set_script_storage(JsonObject storage) {
        return storage_.set_script_storage(std::move(storage));
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {}) {
        return messages_.handle_message(message, localMessage, args);
    }
    [[nodiscard]] std::expected<void, StarException>
    add_actor_movement_callbacks(ActorMovementController& controller) {
        return movement_.add_actor_movement_callbacks(controller);
    }
    [[nodiscard]] std::expected<void, StarException> remove_actor_movement_callbacks() {
        return movement_.remove_actor_movement_callbacks();
    }
    bool auto_clear_controls() const {
        return movement_.auto_clear_controls();
    }
    void set_auto_clear_controls(bool enabled) {
        movement_.set_auto_clear_controls(enabled);
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = storage_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = messages_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        messages_.context_shutdown();
        movement_.context_shutdown();
        auto storage = storage_.read_storage();
        auto stopped = update_.context_shutdown();
        auto shutdown = LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                         LuaBaseComponent::context_shutdown());
        return storage_.finish_shutdown(std::move(storage), std::move(shutdown));
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptWorld world_;
    LuaScriptUpdate update_;
    LuaScriptStorage storage_;
    LuaScriptMessages messages_;
    LuaScriptMovement movement_;
};

// Active-item / quest scripts install storage before update callbacks, and read
// it back after stopping child threads. This differs intentionally from actors.
class LuaActionScript final : public LuaBaseComponent {
public:
    explicit LuaActionScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this),
          storage_(*this),
          messages_(*this),
          movement_(*this) {}
    ~LuaActionScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<void, StarException>
    init(World& world, EntityOwner owner = {},
         std::optional<std::reference_wrapper<std::uint64_t>> projectileRevision = {}) {
        return world_.init(world, owner, projectileRevision);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename ResultType = LuaValue, typename... ArgTypes>
    requires lua_movement_update_call<ResultType, ArgTypes...>
    [[nodiscard]] std::expected<std::optional<ResultType>, StarException>
    update(ArgTypes&&... args) {
        return movement_.update(update_.update_ready(), [&] {
            return update_.template update<ResultType>(std::forward<ArgTypes>(args)...);
        });
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] std::expected<JsonObject, StarException> get_script_storage() const {
        return storage_.get_script_storage();
    }
    [[nodiscard]] std::expected<void, StarException> set_script_storage(JsonObject storage) {
        return storage_.set_script_storage(std::move(storage));
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {}) {
        return messages_.handle_message(message, localMessage, args);
    }
    [[nodiscard]] std::expected<void, StarException>
    add_actor_movement_callbacks(ActorMovementController& controller) {
        return movement_.add_actor_movement_callbacks(controller);
    }
    [[nodiscard]] std::expected<void, StarException> remove_actor_movement_callbacks() {
        return movement_.remove_actor_movement_callbacks();
    }
    bool auto_clear_controls() const {
        return movement_.auto_clear_controls();
    }
    void set_auto_clear_controls(bool enabled) {
        movement_.set_auto_clear_controls(enabled);
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = storage_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = messages_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        messages_.context_shutdown();
        movement_.context_shutdown();
        auto stopped = update_.context_shutdown();
        auto storage = storage_.read_storage();
        auto shutdown =
            storage_.finish_shutdown(std::move(storage), LuaBaseComponent::context_shutdown());
        return LuaScriptUpdate::finish_shutdown(std::move(stopped), std::move(shutdown));
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptWorld world_;
    LuaScriptUpdate update_;
    LuaScriptStorage storage_;
    LuaScriptMessages messages_;
    LuaScriptMovement movement_;
};

// Status-effect scripts retain actor controls without allocating script storage.
class LuaStatusScript final : public LuaBaseComponent {
public:
    explicit LuaStatusScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this),
          messages_(*this),
          movement_(*this) {}
    ~LuaStatusScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename ResultType = LuaValue, typename... ArgTypes>
    requires lua_movement_update_call<ResultType, ArgTypes...>
    [[nodiscard]] std::expected<std::optional<ResultType>, StarException>
    update(ArgTypes&&... args) {
        return movement_.update(update_.update_ready(), [&] {
            return update_.template update<ResultType>(std::forward<ArgTypes>(args)...);
        });
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {}) {
        return messages_.handle_message(message, localMessage, args);
    }
    [[nodiscard]] std::expected<void, StarException>
    add_actor_movement_callbacks(ActorMovementController& controller) {
        return movement_.add_actor_movement_callbacks(controller);
    }
    [[nodiscard]] std::expected<void, StarException> remove_actor_movement_callbacks() {
        return movement_.remove_actor_movement_callbacks();
    }
    bool auto_clear_controls() const {
        return movement_.auto_clear_controls();
    }
    void set_auto_clear_controls(bool enabled) {
        movement_.set_auto_clear_controls(enabled);
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = update_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = messages_.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        messages_.context_shutdown();
        movement_.context_shutdown();
        auto stopped = update_.context_shutdown();
        return LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                LuaBaseComponent::context_shutdown());
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptWorld world_;
    LuaScriptUpdate update_;
    LuaScriptMessages messages_;
    LuaScriptMovement movement_;
};

}  // namespace Star

export module star.lua_actor_movement_component;

export namespace Star {
using ::Star::LuaScriptMovement;
using ::Star::LuaActorScript;
using ::Star::LuaActionScript;
using ::Star::LuaStatusScript;
}  // namespace Star
