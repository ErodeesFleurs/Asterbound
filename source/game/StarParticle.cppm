module;
import star.format;
import std;
import star.string;
import star.json;

import star.color;
import star.bi_map;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.animation;
import star.world_geometry;

import star.vector;
namespace Star {

class Root;
class ParticleManager;

struct Particle;

// Assets and draw parameters stay out of the motion and lifetime columns.
struct ParticlePayload {
    enum class Type {
        // Variance is basically a null type, used only for varying other particles
        // by amounts.
        Variance,

        Ember,
        Textured,
        Animated,
        Streak,
        Text
    };
    inline static constexpr auto TYPE_NAMES = sorted_enum_names(
        std::to_array<std::pair<Type, std::string_view>>({{Type::Variance, "variance"},
                                                          {Type::Ember, "ember"},
                                                          {Type::Textured, "textured"},
                                                          {Type::Animated, "animated"},
                                                          {Type::Streak, "streak"},
                                                          {Type::Text, "text"}}));

    enum class DestructionAction { None, Image, Fade, Shrink };
    inline static constexpr auto DESTRUCTION_ACTION_NAMES =
        sorted_enum_names(std::to_array<std::pair<DestructionAction, std::string_view>>(
            {{DestructionAction::None, "none"},
             {DestructionAction::Image, "image"},
             {DestructionAction::Fade, "fade"},
             {DestructionAction::Shrink, "shrink"}}));

    enum class Layer { Back, Middle, Front };
    inline static constexpr auto LAYER_NAMES =
        sorted_enum_names(std::to_array<std::pair<Layer, std::string_view>>(
            {{Layer::Back, "back"}, {Layer::Middle, "middle"}, {Layer::Front, "front"}}));

    String string;
    AssetPath image;
    DirectivesGroup directives;
    std::optional<Animation> animation;
    Layer layer = Layer::Middle;
    float length = 0.0f;
    bool fullbright = false;
    bool flippable = true;
    bool flip = false;
};

struct ParticleDisplayFields : ParticlePayload {
    Vec2F position;
    Vec2F velocity;
    float rotation = 0.0f;
    float size = 0.0f;
    Color color = Color::PALETTE_WHITE;
    Color light = Color::PALETTE_CLEAR;
    float timeToLive = 0.0f;
    Type type = Type::Variance;
    bool destructionSet = false;
};

// An owned display value, with no simulation parameters or live world borrows.
struct ParticleSample : ParticleDisplayFields {
    ParticleSample() = default;
    ParticleSample(ParticleSample const&) = default;
    ParticleSample& operator=(ParticleSample const&) = default;
    ParticleSample(ParticleSample&& other) noexcept(
        std::is_nothrow_move_constructible_v<ParticleDisplayFields>);
    ParticleSample& operator=(ParticleSample&& other) noexcept(
        std::is_nothrow_move_assignable_v<ParticleDisplayFields>);

    struct PresentationState {
        Vec2F position;
        Vec2F velocity;
        float rotation;
        float size;
        Color color;
        Color light;
        float timeToLive;
        Type type;
        bool destructionSet;
        std::optional<Animation::PlaybackState> animation;
    };

    PresentationState presentation_state() const;
    // Writes only display state. Payload is copied once per particle identity,
    // not once per display frame; simulation and animation events are untouched.
    void sample_presentation(Particle const& current, PresentationState const& previous,
                             WorldGeometry const& geometry, float interpolation, float timestep,
                             std::uint64_t identity);
private:
    friend class ParticleManager;
    struct Destruction {
        DestructionAction action;
        float time;
        float baseSize;
    };
    friend struct Particle;
    void sample_(ParticlePayload const& payload, PresentationState const& current,
                 PresentationState const& previous, Destruction destruction,
                 WorldGeometry const& geometry, float alpha, float timestep,
                 std::uint64_t identity);
    bool matches_payload_(Type currentType, bool destroyed, std::uint64_t identity) const {
        return presentationIdentity_ == identity && type == currentType &&
               destructionSet == destroyed;
    }
    void sample_payload_(ParticlePayload const& payload, Type currentType, bool destroyed,
                         PresentationState const& previous, float elapsed, std::uint64_t identity);
    void sample_pose_(PresentationState const& current, PresentationState const& previous,
                      Destruction destruction, WorldGeometry const& geometry, float alpha);
    std::uint64_t presentationIdentity_ = 0;
};

struct ParticleFields : ParticleSample {
    float baseSize = 0.0f;
    float fade = 0.0f;
    Vec2F finalVelocity;
    Vec2F approach;
    float angularVelocity = 0.0f;
    DestructionAction destructionAction = DestructionAction::None;
    AssetPath destructionImage;
    float destructionTime = 0.0f;
    bool collidesForeground = true;
    bool collidesLiquid = true;
    bool underwaterOnly = false;
    bool ignoreWind = true;
    bool trail = false;
};

// Spawn, wire and standalone simulation value. The manager splits it on entry.
struct Particle : ParticleFields {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, Particle const& particle);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, Particle& particle);

    Particle() = default;
    Particle(Particle const&) = default;
    Particle& operator=(Particle const&) = default;
    Particle(Particle&&) = default;
    Particle&
    operator=(Particle&& other) noexcept(std::is_nothrow_move_assignable_v<ParticleFields>) {
        if (this != std::addressof(other))
            ParticleFields::operator=(std::move(other));
        return *this;
    }

    // Textured and animated asset names are relative to the source path.
    [[nodiscard]] static std::expected<Particle, StarException>
    create(Root& root, Json const& config, String const& assetsPath = "/");
    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    void translate(Vec2F const& pos);

    // Advances the simulation only after any needed animation is available.
    [[nodiscard]] std::expected<void, StarException> update(Root& root, float dt,
                                                            Vec2F const& wind = Vec2F());
    bool dead() const;

    // Apply random variance to this particle based on a "variance" particle that
    // contains the maximum amount of variance for each field.
    void apply_variance(Root& root, Particle const& variance);

    // Stops particle and sets time to live to 0.0 (triggering destruction)
    void collide(Vec2F const& collisionPosition);
    // Immediately triggers destruction of particle with / without destruction
    // action
    void destroy(bool withDestruction);
private:
    friend class ParticleManager;

    struct Motion {
        Vec2F velocity;
        Vec2F position;
        float timeToLive;
    };
    using Payload = ParticlePayload;
    using PreparedAnimation = Animation::Preparation;

    static Motion next_motion_(Motion const& current, Vec2F const& target, Vec2F const& approach,
                               float dt);
    static bool will_use_destruction_image_(Destruction destruction, bool alreadySet,
                                            float lifetime, bool foregroundCollision);
    [[nodiscard]] static std::expected<PreparedAnimation, StarException>
    prepare_animation_(Root& root, ParticlePayload const& payload);
    static void activate_animation_(ParticlePayload& payload, PreparedAnimation&& prepared);
    [[nodiscard]] std::expected<void, StarException> initialize_animation_(Root& root);

    struct Visual {
        float& size;
        Color& color;
        Type& type;
        float& angularVelocity;
        float& rotation;
        bool& destructionSet;
        ParticlePayload& payload;
        void destroy(Destruction destruction, float lifetime, AssetPath const& image);
    };
    void destruction_update_();
    void rebuild_payload_();
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Particle const& particle);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, Particle& particle);

using ParticleVariantCreator = std::function<Particle()>;
ParticleVariantCreator make_particle_variant_creator(Root& root, Particle particle,
                                                     Particle variance);

}  // namespace Star

export module star.particle;

export namespace Star {
using ::Star::Particle;
using ::Star::ParticleSample;
using ::Star::ParticleVariantCreator;
using ::Star::make_particle_variant_creator;
}  // namespace Star
