module;
import std;
import star.actor_movement_controller;
import star.format;
import star.game_types;
import star.platformer_astar_types;
import star.vector;

namespace Star {

// One producer's commands. Multiple scripts on an actor replay independently
// into the same controller, including on ticks between their decision frames.
struct ActorIntent {
    float rotation = 0;
    Vec2F acceleration;
    Vec2F force;
    std::optional<std::pair<Vec2F, float>> approach;
    std::optional<std::tuple<float, float, float, bool>> approachAlongAngle;
    std::optional<std::pair<Direction, bool>> move;
    std::optional<Direction> face;
    bool down = false;
    bool crouch = false;
    std::optional<bool> jump;
    bool holdJump = false;
    std::optional<Vec2F> fly;
    bool cancelPath = false;

    void patch(ActorMovementParameters&& value) {
        auto& parameters = overrides_().parameters;
        if (parameters)
            parameters->merge_from(std::move(value));
        else
            parameters.emplace(std::move(value));
    }

    void modify(ActorMovementModifiers const& value) {
        modifiers_ = modifiers_.value_or(ActorMovementModifiers{}).combine(value);
    }

    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    request_path(ActorMovementController& controller, Vec2F const& position, bool run,
                 std::optional<platformer_a_star::Parameters>&& policy) {
        auto& path = overrides_().path;
        path.request.reset();
        if (auto completed = std::exchange(path.result, {});
            completed && completed->first == position && (!policy || policy == path.policy))
            return completed->second;
        // Immediate terminal results belong to the caller, not the next replay.
        auto result = controller.path_move(position, policy);
        if (result && !result->has_value()) {
            path.request.emplace(position, run);
            path.policy = std::move(policy);
        }
        return result;
    }

    void clear() {
        rotation = 0;
        acceleration = {};
        force = {};
        approach.reset();
        approachAlongAngle.reset();
        modifiers_.reset();
        move.reset();
        face.reset();
        down = crouch = holdJump = cancelPath = false;
        jump.reset();
        fly.reset();
        if (extra_) {
            extra_->parameters.reset();
            auto& path = extra_->path;
            // Give the next decision one chance to consume a completed request.
            if (!path.request)
                path.result.reset();
            path.request.reset();
        }
    }

    [[nodiscard]] std::expected<void, StarException> apply(ActorMovementController& controller) {
        controller.control_rotation(rotation);
        controller.control_acceleration(acceleration);
        controller.control_force(force);
        if (approach)
            controller.control_approach_velocity(approach->first, approach->second);
        if (approachAlongAngle) {
            auto const& [angle, velocity, limit, positive] = *approachAlongAngle;
            controller.control_approach_velocity_along_angle(angle, velocity, limit, positive);
        }
        if (extra_ && extra_->parameters)
            controller.control_parameters(*extra_->parameters);
        if (modifiers_)
            controller.control_modifiers(*modifiers_);
        if (move)
            controller.control_move(move->first, move->second);
        if (face)
            controller.control_face(*face);
        if (down)
            controller.control_down();
        if (crouch)
            controller.control_crouch();
        if (jump)
            controller.control_jump(*jump);
        if (holdJump && !controller.on_ground())
            controller.control_jump();
        if (fly)
            controller.control_fly(*fly);
        if (!extra_)
            return {};
        auto& path = extra_->path;
        if (cancelPath)
            path.request.reset();
        if (path.request && !path.result) {
            auto const& [position, run] = *path.request;
            auto result = controller.control_path_move(position, run, path.policy);
            if (!result)
                return std::unexpected(std::move(result.error()));
            if (*result)
                path.result.emplace(position, **result);
        }
        return {};
    }
private:
    struct Path {
        std::optional<std::pair<Vec2F, bool>> request;
        std::optional<std::pair<Vec2F, bool>> result;
        std::optional<platformer_a_star::Parameters> policy;
    };
    // Most producers never submit a physics override or request a path. Keep
    // this storage across clears, but don't embed it in every script host.
    struct Overrides {
        std::optional<ActorMovementParameters> parameters;
        Path path;
    };
    Overrides& overrides_() {
        if (!extra_)
            extra_ = std::make_unique<Overrides>();
        return *extra_;
    }
    std::optional<ActorMovementModifiers> modifiers_;
    std::unique_ptr<Overrides> extra_;
};

}  // namespace Star

export module star.actor_intent;
export namespace Star {
using ::Star::ActorIntent;
}
