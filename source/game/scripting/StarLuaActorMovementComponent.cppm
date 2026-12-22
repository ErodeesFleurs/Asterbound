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

// Buffered actor controls belong to one fixed-address script host. The host
// explicitly clears before updating and applies controls afterwards, even on error.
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
    void before_update(bool updateReady) {
        if (updateReady && autoClearControls_)
            clear_controls_();
    }
    [[nodiscard]] std::expected<void, StarException> perform_controls();
private:
    LuaBaseComponent& host_;
    void clear_controls_();
    std::optional<std::reference_wrapper<ActorMovementController>> movementController_;
    bool autoClearControls_ = true;
    float controlRotation_ = 0.0f;
    Vec2F controlAcceleration_;
    Vec2F controlForce_;
    std::optional<std::tuple<Vec2F, float>> controlApproachVelocity_;
    std::optional<std::tuple<float, float, float, bool>> controlApproachVelocityAlongAngle_;
    std::optional<ActorMovementParameters> controlParameters_;
    std::optional<ActorMovementModifiers> controlModifiers_;
    std::optional<std::tuple<Direction, bool>> controlMove_;
    std::optional<Direction> controlFace_;
    bool controlDown_ = false;
    bool controlCrouch_ = false;
    std::optional<bool> controlJump_;
    bool controlHoldJump_ = false;
    std::optional<Vec2F> controlFly_;
    bool resetPathMove_ = false;
    std::optional<std::pair<Vec2F, bool>> controlPathMove_;
    std::optional<std::pair<Vec2F, bool>> pathMoveResult_;
    std::optional<platformer_a_star::Parameters> pathParameters_;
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
                                            self.resetPathMove_ = true;
                                            self.movementController_->get().set_velocity(velocity);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("setXVelocity");
    if (auto result =
            callbacks.register_callback("setXVelocity",
                                        [&self = *this](float velocity) {
                                            self.resetPathMove_ = true;
                                            self.movementController_->get().set_x_velocity(
                                                velocity);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("setYVelocity");
    if (auto result =
            callbacks.register_callback("setYVelocity",
                                        [&self = *this](float velocity) {
                                            self.resetPathMove_ = true;
                                            self.movementController_->get().set_y_velocity(
                                                velocity);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("addMomentum");
    if (auto result =
            callbacks.register_callback("addMomentum",
                                        [&self = *this](Vec2F const& momentum) {
                                            self.resetPathMove_ = true;
                                            self.movementController_->get().add_momentum(momentum);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    callbacks.remove_callback("setRotation");
    if (auto result =
            callbacks.register_callback("setRotation",
                                        [&self = *this](float rotation) {
                                            self.resetPathMove_ = true;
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
                                                  [&self = *this](float rotation) {
                                                      self.controlRotation_ += rotation;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlAcceleration",
                                                  [&self = *this](Vec2F const& acceleration) {
                                                      self.controlAcceleration_ += acceleration;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlForce",
                                                  [&self = *this](Vec2F const& force) {
                                                      self.controlForce_ += force;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlApproachVelocity",
                                        [&self = *this](Vec2F const& velocity, float force) {
                                            self.controlApproachVelocity_.emplace(velocity, force);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlApproachVelocityAlongAngle",
                                                  [&self = *this](float angle, float velocity,
                                                                  float force, bool positive) {
                                                      self.controlApproachVelocityAlongAngle_
                                                          .emplace(angle, velocity, force,
                                                                   positive);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlApproachXVelocity",
                                                  [&self = *this](float velocity, float force) {
                                                      self.controlApproachVelocityAlongAngle_
                                                          .emplace(0.0f, velocity, force, false);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlApproachYVelocity",
                                                  [&self = *this](float velocity, float force) {
                                                      self.controlApproachVelocityAlongAngle_
                                                          .emplace(std::numbers::pi / 2.0f,
                                                                   velocity, force, false);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlParameters",
                                        [&self = *this](ActorMovementParameters patch) {
                                            if (self.controlParameters_)
                                                self.controlParameters_->merge_from(
                                                    std::move(patch));
                                            else
                                                self.controlParameters_.emplace(std::move(patch));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlModifiers",
                                        [&self = *this](ActorMovementModifiers const& modifiers) {
                                            self.controlModifiers_ =
                                                self.controlModifiers_
                                                    .value_or(ActorMovementModifiers{})
                                                    .combine(modifiers);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlMove",
                                        [&self = *this](std::optional<float> const& direction,
                                                        std::optional<bool> const& run) {
                                            if (auto value =
                                                    direction_of(direction.value_or(float{})))
                                                self.controlMove_.emplace(*value,
                                                                          run.value_or(true));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlFace",
                                        [&self = *this](std::optional<float> const& direction) {
                                            if (auto value =
                                                    direction_of(direction.value_or(float{})))
                                                self.controlFace_ = *value;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlDown",
                                                  [&self = *this]() { self.controlDown_ = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlCrouch",
                                        [&self = *this]() { self.controlCrouch_ = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlJump",
                                        [&self = *this](bool jump) { self.controlJump_ = jump; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("controlHoldJump",
                                        [&self = *this]() { self.controlHoldJump_ = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("controlFly",
                                                  [&self = *this](Vec2F const& velocity) {
                                                      self.controlFly_ = velocity;
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("controlPathMove",
                                   [&self = *this](Vec2F const& position, std::optional<bool> run,
                                                   std::optional<platformer_a_star::Parameters>
                                                       parameters)
                                       -> std::expected<std::optional<bool>, StarException> {
                                       self.controlPathMove_.reset();
                                       if (auto completed = std::exchange(self.pathMoveResult_, {});
                                           completed && completed->first == position &&
                                           (!parameters || parameters == self.pathParameters_))
                                           return completed->second;

                                       // Scripts can observe an immediate terminal result. Only pending requests
                                       // are replayed after the script update (including ticks between updates).
                                       auto result =
                                           self.movementController_->get().path_move(position,
                                                                                     parameters);
                                       if (result && !result->has_value()) {
                                           self.controlPathMove_.emplace(position,
                                                                         run.value_or(false));
                                           self.pathParameters_ = std::move(parameters);
                                       }
                                       return result;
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
    if (auto result = callbacks.register_callback_with_signature<
                      void>("clearControls",
                            std::bind_front(&LuaScriptMovement::clear_controls_, std::ref(*this)));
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

[[nodiscard]] inline std::expected<void, StarException> LuaScriptMovement::perform_controls() {
    if (!movementController_)
        return {};
    movementController_->get().control_rotation(controlRotation_);
    movementController_->get().control_acceleration(controlAcceleration_);
    movementController_->get().control_force(controlForce_);
    if (controlApproachVelocity_)
        std::apply(std::bind_front(&ActorMovementController::control_approach_velocity,
                                   *movementController_),
                   *controlApproachVelocity_);
    if (controlApproachVelocityAlongAngle_)
        std::apply(std::bind_front(&ActorMovementController::control_approach_velocity_along_angle,
                                   *movementController_),
                   *controlApproachVelocityAlongAngle_);
    if (controlParameters_)
        movementController_->get().control_parameters(*controlParameters_);
    if (controlModifiers_)
        movementController_->get().control_modifiers(*controlModifiers_);
    if (controlMove_)
        std::apply(std::bind_front(&ActorMovementController::control_move, *movementController_),
                   *controlMove_);
    if (controlFace_)
        movementController_->get().control_face(*controlFace_);
    if (controlDown_)
        movementController_->get().control_down();
    if (controlCrouch_)
        movementController_->get().control_crouch();
    if (controlJump_)
        movementController_->get().control_jump(*controlJump_);
    if (controlHoldJump_ && !movementController_->get().on_ground())
        movementController_->get().control_jump();
    if (controlFly_)
        movementController_->get().control_fly(*controlFly_);
    if (resetPathMove_)
        controlPathMove_.reset();
    if (controlPathMove_ && !pathMoveResult_) {
        auto const& [position, run] = *controlPathMove_;
        auto result = movementController_->get().control_path_move(position, run, pathParameters_);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            pathMoveResult_.emplace(position, **result);
    }
    return {};
}

inline void LuaScriptMovement::clear_controls_() {
    controlRotation_ = {};
    controlAcceleration_ = {};
    controlForce_ = {};
    controlApproachVelocity_.reset();
    controlApproachVelocityAlongAngle_.reset();
    controlParameters_.reset();
    controlModifiers_.reset();
    controlMove_.reset();
    controlFace_.reset();
    controlDown_ = false;
    controlCrouch_ = false;
    controlJump_.reset();
    controlHoldJump_ = false;
    controlFly_.reset();
    resetPathMove_ = false;
    if (!controlPathMove_)
        pathMoveResult_.reset();
    controlPathMove_.reset();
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
        return update_with_(
            [&] { return update_.template update<ResultType>(std::forward<ArgTypes>(args)...); });
    }
    template <std::invocable MakeArg>
    requires lua_movement_update_call<LuaValue, std::invoke_result_t<MakeArg>>
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    update_with_deferred_arg(MakeArg&& makeArg) {
        return update_with_(
            [&] { return update_.update_with_deferred_arg(std::forward<MakeArg>(makeArg)); });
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
    template <typename Invoke>
    [[nodiscard]] auto update_with_(Invoke&& invoke) -> std::invoke_result_t<Invoke> {
        movement_.before_update(update_.update_ready());
        auto result = std::forward<Invoke>(invoke)();
        auto controls = movement_.perform_controls();
        if (!controls) {
            if (!result)
                return std::unexpected(
                    controls.error().with_related(result.error(),
                                                  "Original Lua movement update failure"));
            return std::unexpected(std::move(controls.error()));
        }
        return result;
    }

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
        movement_.before_update(update_.update_ready());
        auto result = update_.template update<ResultType>(std::forward<ArgTypes>(args)...);
        auto controls = movement_.perform_controls();
        if (!controls) {
            if (!result)
                return std::unexpected(
                    controls.error().with_related(result.error(),
                                                  "Original Lua movement update failure"));
            return std::unexpected(std::move(controls.error()));
        }
        return result;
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
        movement_.before_update(update_.update_ready());
        auto result = update_.template update<ResultType>(std::forward<ArgTypes>(args)...);
        auto controls = movement_.perform_controls();
        if (!controls) {
            if (!result)
                return std::unexpected(
                    controls.error().with_related(result.error(),
                                                  "Original Lua movement update failure"));
            return std::unexpected(std::move(controls.error()));
        }
        return result;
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
