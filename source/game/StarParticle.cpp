import star.format;
import star.memory;
import std;
import star.optional;
import star.json;
import star.json_codec;
import star.json_extra;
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
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.string;
import star.data_stream_extra;
import star.random;

import star.animation;
import star.particle;
import star.asset_source;
import star.assets;
import star.drawable;
import star.animation;
import star.root;

import star.vector;
import star.math_common;
import star.world_geometry;
namespace Star {

namespace {

std::expected<Vec2F, StarException> read_vec2f(Json const& config, String const& key,
                                               Vec2F fallback = {}) {
    auto value = config.find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return json_decode<Vec2F>((*value)->get());
    return fallback;
}

}  // namespace

std::expected<Particle, StarException> Particle::create(Root& root, Json const& config,
                                                        String const& path) {
    Particle particle;
    auto typeName = config.get<String>("type", "variance");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto type = enum_value<TYPE_NAMES>(*typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    particle.type = *type;
    particle.color = particle.type == Type::Variance ? Color::PALETTE_CLEAR : Color::PALETTE_WHITE;
    auto size = config.get<float>("size", particle.type == Type::Variance ? 0.0f : 1.0f);
    if (!size)
        return std::unexpected(std::move(size.error()));
    particle.size = particle.baseSize = *size;
    auto string = config.get<String>("string", "");
    if (!string)
        return std::unexpected(std::move(string.error()));
    auto animation = config.get<String>("animation", std::move(*string));
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    auto text = config.get<String>("text", std::move(*animation));
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto image = config.get<String>("image", std::move(*text));
    if (!image)
        return std::unexpected(std::move(image.error()));
    particle.string = std::move(*image);
    if ((particle.type == Type::Textured || particle.type == Type::Animated) &&
        !particle.string.utf8().starts_with('/'))
        particle.string = AssetPath::relative_to(path, particle.string);
    if (particle.type == Type::Animated) {
        auto length = particle.string.size();
        if (!length)
            return std::unexpected(std::move(length.error()));
    }
    particle.rebuild_payload_();
    if (particle.type == Type::Animated) {
        auto initialized = particle.initialize_animation_(root);
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
    }
    auto colorConfig = config.find("color");
    if (!colorConfig)
        return std::unexpected(std::move(colorConfig.error()));
    if (*colorConfig) {
        auto color = json_decode<Color>((*colorConfig)->get());
        if (!color)
            return std::unexpected(std::move(color.error()));
        particle.color = *color;
    }
    auto lightConfig = config.find("light");
    if (!lightConfig)
        return std::unexpected(std::move(lightConfig.error()));
    if (*lightConfig) {
        auto light = json_decode<Color>((*lightConfig)->get());
        if (!light)
            return std::unexpected(std::move(light.error()));
        particle.light = *light;
    }
    auto fade = config.get<float>("fade", 0.0f);
    if (!fade)
        return std::unexpected(std::move(fade.error()));
    particle.fade = *fade;
    auto fullbright = config.get<bool>("fullbright", false);
    if (!fullbright)
        return std::unexpected(std::move(fullbright.error()));
    particle.fullbright = *fullbright;
    auto position = read_vec2f(config, "position");
    if (!position)
        return std::unexpected(std::move(position.error()));
    particle.position = *position;
    auto initialVelocity = config.find("initialVelocity");
    if (!initialVelocity)
        return std::unexpected(std::move(initialVelocity.error()));
    auto velocity = *initialVelocity ? json_decode<Vec2F>((*initialVelocity)->get())
                                     : read_vec2f(config, "velocity");
    if (!velocity)
        return std::unexpected(std::move(velocity.error()));
    particle.velocity = *velocity;
    auto finalVelocity = read_vec2f(config, "finalVelocity",
                                    particle.type == Type::Variance ? Vec2F() : particle.velocity);
    if (!finalVelocity)
        return std::unexpected(std::move(finalVelocity.error()));
    particle.finalVelocity = *finalVelocity;
    auto approach = read_vec2f(config, "approach");
    if (!approach)
        return std::unexpected(std::move(approach.error()));
    particle.approach = *approach;
    auto flip = config.get<bool>("flip", false);
    if (!flip)
        return std::unexpected(std::move(flip.error()));
    particle.flip = *flip;
    auto flippable = config.get<bool>("flippable", true);
    if (!flippable)
        return std::unexpected(std::move(flippable.error()));
    particle.flippable = *flippable;
    auto rotation = config.get<float>("rotation", 0.0f);
    if (!rotation)
        return std::unexpected(std::move(rotation.error()));
    particle.rotation = *rotation * std::numbers::pi / 180.0f;
    auto angularVelocity = config.get<float>("angularVelocity", 0.0f);
    if (!angularVelocity)
        return std::unexpected(std::move(angularVelocity.error()));
    particle.angularVelocity = *angularVelocity * std::numbers::pi / 180.0f;
    auto length = config.get<float>("length", 10.0f);
    if (!length)
        return std::unexpected(std::move(length.error()));
    particle.length = *length;
    auto actionName = config.get<String>("destructionAction", "None");
    if (!actionName)
        return std::unexpected(std::move(actionName.error()));
    auto action = enum_value<DESTRUCTION_ACTION_NAMES>(*actionName);
    if (!action)
        return std::unexpected(std::move(action.error()));
    particle.destructionAction = *action;
    auto destructionImage = config.get<String>("destructionImage", "");
    if (!destructionImage)
        return std::unexpected(std::move(destructionImage.error()));
    if (particle.destructionAction == DestructionAction::Image &&
        !destructionImage->utf8().starts_with('/'))
        *destructionImage = AssetPath::relative_to(path, *destructionImage);
    particle.destructionImage = std::move(*destructionImage);
    bool const hasImage = particle.type == Type::Textured || particle.type == Type::Animated;
    bool const hasDestructionImage = particle.destructionAction == DestructionAction::Image;
    if (hasImage || hasDestructionImage) {
        auto origin = AssetReferenceScope::current();
        if (!path.empty() && !path.utf8().ends_with('/') && (!origin || origin->path != path)) {
            auto assets = root.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            if (auto file = (*assets)->origin(path))
                origin = std::move(file);
        }
        if (hasImage) {
            particle.image.referrer = std::move(origin);
            if (hasDestructionImage)
                particle.destructionImage.referrer = particle.image.referrer;
        } else {
            particle.destructionImage.referrer = std::move(origin);
        }
    }
    auto destructionTime = config.get<float>("destructionTime", 0.0f);
    if (!destructionTime)
        return std::unexpected(std::move(destructionTime.error()));
    particle.destructionTime = *destructionTime;
    auto timeToLive = config.get<float>("timeToLive", 0.0f);
    if (!timeToLive)
        return std::unexpected(std::move(timeToLive.error()));
    particle.timeToLive = *timeToLive;
    auto layerName = config.get<String>("layer", "middle");
    if (!layerName)
        return std::unexpected(std::move(layerName.error()));
    auto layer = enum_value<LAYER_NAMES>(*layerName);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    particle.layer = *layer;
    auto underwaterOnly = config.get<bool>("underwaterOnly", false);
    if (!underwaterOnly)
        return std::unexpected(std::move(underwaterOnly.error()));
    particle.underwaterOnly = *underwaterOnly;
    auto collidesForeground =
        config.get<bool>("collidesForeground",
                         particle.layer != Layer::Front || particle.underwaterOnly);
    if (!collidesForeground)
        return std::unexpected(std::move(collidesForeground.error()));
    particle.collidesForeground = *collidesForeground;
    auto collidesLiquid = config.get<bool>("collidesLiquid", particle.type == Type::Ember);
    if (!collidesLiquid)
        return std::unexpected(std::move(collidesLiquid.error()));
    particle.collidesLiquid = *collidesLiquid;
    auto ignoreWind = config.get<bool>("ignoreWind", true);
    if (!ignoreWind)
        return std::unexpected(std::move(ignoreWind.error()));
    particle.ignoreWind = *ignoreWind;
    auto trail = config.get<bool>("trail", false);
    if (!trail)
        return std::unexpected(std::move(trail.error()));
    particle.trail = *trail;
    return particle;
}

ParticleSample::ParticleSample(ParticleSample&& other) noexcept(
    std::is_nothrow_move_constructible_v<ParticleDisplayFields>)
    : ParticleDisplayFields(std::move(other)),
      presentationIdentity_(std::exchange(other.presentationIdentity_, 0)) {
    other.animation.reset();
}

ParticleSample& ParticleSample::operator=(ParticleSample&& other) noexcept(
    std::is_nothrow_move_assignable_v<ParticleDisplayFields>) {
    if (this != std::addressof(other)) {
        ParticleDisplayFields::operator=(std::move(other));
        presentationIdentity_ = std::exchange(other.presentationIdentity_, 0);
        other.animation.reset();
    }
    return *this;
}

void Particle::rebuild_payload_() {
    image = AssetPath::split(string);
    if (type == Type::Animated)
        directives = image.directives;
}

std::expected<Json, StarException> Particle::to_json() const {
    auto typeName = enum_name<TYPE_NAMES>(type);
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto actionName = enum_name<DESTRUCTION_ACTION_NAMES>(destructionAction);
    if (!actionName)
        return std::unexpected(std::move(actionName.error()));
    auto layerName = enum_name<LAYER_NAMES>(layer);
    if (!layerName)
        return std::unexpected(std::move(layerName.error()));
    return JsonObject{{"type", *typeName},
                      {"size", size},
                      {"string", string},
                      {"color", json_from_color(color)},
                      {"light", json_from_color(light)},
                      {"fade", fade},
                      {"fullbright", fullbright},
                      {"position", json_from_vec2f(position)},
                      {"velocity", json_from_vec2f(velocity)},
                      {"finalVelocity", json_from_vec2f(finalVelocity)},
                      {"approach", json_from_vec2f(approach)},
                      {"flip", flip},
                      {"flippable", flippable},
                      {"rotation", rotation * 180.0f / std::numbers::pi},
                      {"angularVelocity", angularVelocity * 180.0f / std::numbers::pi},
                      {"length", length},
                      {"destructionAction", *actionName},
                      {"destructionImage", AssetPath::join(destructionImage)},
                      {"destructionTime", destructionTime},
                      {"timeToLive", timeToLive},
                      {"layer", *layerName},
                      {"collidesForeground", collidesForeground},
                      {"collidesLiquid", collidesLiquid},
                      {"underwaterOnly", underwaterOnly},
                      {"ignoreWind", ignoreWind},
                      {"trail", trail}};
}

void Particle::translate(Vec2F const& pos) {
    position += pos;
}

std::expected<void, StarException> Particle::update(Root& root, float dt, Vec2F const& wind) {
    auto motion = next_motion_({velocity, position, timeToLive},
                               ignoreWind ? finalVelocity : finalVelocity + wind, approach, dt);
    if (type == Type::Animated && !animation && !(motion.timeToLive < -destructionTime) &&
        !will_use_destruction_image_({destructionAction, destructionTime, baseSize}, destructionSet,
                                     motion.timeToLive, false)) {
        auto initialized = initialize_animation_(root);
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
    }
    velocity = motion.velocity;
    position = motion.position;
    rotation += angularVelocity * dt;

    if (light != Color::PALETTE_CLEAR)
        light.fade(fade * dt);

    timeToLive = motion.timeToLive;
    if (timeToLive < 0.0f)
        destruction_update_();

    if (type == Type::Animated && animation)
        animation->update(dt);
    return {};
}

Particle::Motion Particle::next_motion_(Motion const& current, Vec2F const& target,
                                        Vec2F const& approach, float dt) {
    Vec2F nextVelocity(Star::approach<float>(target[0], current.velocity[0], approach[0] * dt),
                       Star::approach<float>(target[1], current.velocity[1], approach[1] * dt));
    return {nextVelocity, current.position + (current.velocity + nextVelocity) * 0.5f * dt,
            current.timeToLive - dt};
}

bool Particle::will_use_destruction_image_(Destruction destruction, bool alreadySet, float lifetime,
                                           bool foregroundCollision) {
    return (lifetime < 0.0f || (foregroundCollision && lifetime >= 0.0f)) &&
           destruction.time > 0.0f && destruction.action == DestructionAction::Image && !alreadySet;
}

bool Particle::dead() const {
    return timeToLive < -destructionTime;
}

ParticleSample::PresentationState ParticleSample::presentation_state() const {
    return {position,       velocity,
            rotation,       size,
            color,          light,
            timeToLive,     type,
            destructionSet, animation ? std::optional(animation->playback_state()) : std::nullopt};
}

void ParticleSample::sample_presentation(Particle const& current, PresentationState const& previous,
                                         WorldGeometry const& geometry, float interpolation,
                                         float timestep, std::uint64_t identity) {
    sample_(current, current.presentation_state(), previous,
            {current.destructionAction, current.destructionTime, current.baseSize}, geometry,
            std::clamp(interpolation, 0.0f, 1.0f), timestep, identity);
}

void ParticleSample::sample_(ParticlePayload const& payload, PresentationState const& current,
                             PresentationState const& previous, Destruction destruction,
                             WorldGeometry const& geometry, float alpha, float timestep,
                             std::uint64_t identity) {
    sample_payload_(payload, current.type, current.destructionSet, previous, timestep * alpha,
                    identity);
    sample_pose_(current, previous, destruction, geometry, alpha);
}

void ParticleSample::sample_payload_(ParticlePayload const& payload, Type currentType,
                                     bool destroyed, PresentationState const& previous,
                                     float elapsed, std::uint64_t identity) {
    if (!matches_payload_(currentType, destroyed, identity) ||
        (type == Type::Animated && animation.has_value() != payload.animation.has_value())) {
        type = currentType;
        string = type == Type::Text ? payload.string : String();
        image = type == Type::Textured ? payload.image : AssetPath();
        directives = type == Type::Textured ? payload.directives : DirectivesGroup();
        animation = type == Type::Animated ? payload.animation : std::nullopt;
        fullbright = payload.fullbright;
        flip = payload.flip;
        flippable = payload.flippable;
        layer = payload.layer;
        length = payload.length;
        presentationIdentity_ = identity;
        destructionSet = destroyed;
    }
    if (animation && previous.animation && previous.type == currentType &&
        previous.destructionSet == destroyed)
        animation->sample_playback(*previous.animation, elapsed);
}

void ParticleSample::sample_pose_(PresentationState const& current,
                                  PresentationState const& previous, Destruction destruction,
                                  WorldGeometry const& geometry, float alpha) {
    bool sameState =
        previous.type == current.type && previous.destructionSet == current.destructionSet;
    position = previous.position + geometry.diff(current.position, previous.position) * alpha;
    velocity = previous.velocity + (current.velocity - previous.velocity) * alpha;
    // Rotation is deliberately unwrapped: a particle can turn more than half a
    // revolution in one tick, and its angular velocity defines that motion.
    rotation = sameState ? previous.rotation + (current.rotation - previous.rotation) * alpha
                         : current.rotation;
    size = sameState ? previous.size + (current.size - previous.size) * alpha : current.size;
    color = sameState ? previous.color.mix(current.color, alpha) : current.color;
    light = previous.light.mix(current.light, alpha);
    timeToLive = previous.timeToLive + (current.timeToLive - previous.timeToLive) * alpha;

    // Destruction begins at the sampled lifetime boundary, not at the beginning
    // of the tick that crosses it. Image changes remain discrete tick events.
    if (sameState && destruction.time > 0) {
        float factor = (timeToLive + destruction.time) / destruction.time;
        if (destruction.action == DestructionAction::Shrink)
            size = timeToLive < 0 ? destruction.baseSize * factor : previous.size;
        else if (destruction.action == DestructionAction::Fade) {
            color = previous.color;
            if (timeToLive < 0)
                color.set_alpha_f(factor);
        }
    }
}

void Particle::apply_variance(Root& root, Particle const& variance) {
    std::array<float, 11> draws;
    root.random().fill_uniform(draws);
    size += variance.size * (draws[0] * 2.0f - 1.0f);
    position += {variance.position[0] * (draws[1] * 2.0f - 1.0f),
                 variance.position[1] * (draws[2] * 2.0f - 1.0f)};
    velocity += {variance.velocity[0] * (draws[3] * 2.0f - 1.0f),
                 variance.velocity[1] * (draws[4] * 2.0f - 1.0f)};
    finalVelocity += {variance.finalVelocity[0] * (draws[5] * 2.0f - 1.0f),
                      variance.finalVelocity[1] * (draws[6] * 2.0f - 1.0f)};
    rotation += variance.rotation * (draws[7] * 2.0f - 1.0f);
    angularVelocity += variance.angularVelocity * (draws[8] * 2.0f - 1.0f);
    length += variance.length * (draws[9] * 2.0f - 1.0f);
    timeToLive += variance.timeToLive * (draws[10] * 2.0f - 1.0f);
}

void Particle::collide(Vec2F const& collisionPosition) {
    position = collisionPosition;
    approach = Vec2F();
    velocity = finalVelocity = Vec2F();
    destroy(true);
}

void Particle::destroy(bool withDestruction) {
    if (withDestruction) {
        if (timeToLive >= 0.0f) {
            timeToLive = 0.0f;
            destruction_update_();
        }
    } else {
        timeToLive = -destructionTime - 1.0f;
    }
}

void Particle::destruction_update_() {
    Visual{size, color, type, angularVelocity, rotation, destructionSet, *this}
        .destroy({destructionAction, destructionTime, baseSize}, timeToLive, destructionImage);
}

void Particle::Visual::destroy(Destruction destruction, float lifetime, AssetPath const& image) {
    if (!(destruction.time > 0))
        return;
    if (destruction.action == DestructionAction::Shrink)
        size = destruction.baseSize * ((lifetime + destruction.time) / destruction.time);
    else if (destruction.action == DestructionAction::Fade)
        color.set_alpha_f((lifetime + destruction.time) / destruction.time);
    else if (destruction.action == DestructionAction::Image && !destructionSet) {
        size = 1.0f;
        color = Color::PALETTE_WHITE;
        type = Type::Textured;
        payload.image = image;
        angularVelocity = 0.0f;
        payload.length = 0.0f;
        rotation = 0.0f;
        destructionSet = true;
    }
}

std::expected<void, StarException> Particle::initialize_animation_(Root& root) {
    if (animation)
        return {};
    auto prepared = prepare_animation_(root, *this);
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    activate_animation_(*this, std::move(*prepared));
    return {};
}

std::expected<Particle::PreparedAnimation, StarException>
Particle::prepare_animation_(Root& root, ParticlePayload const& payload) {
    return Animation::prepare_(root, AssetPath::remove_directives(payload.string));
}

void Particle::activate_animation_(ParticlePayload& payload, PreparedAnimation&& prepared) {
    prepared.initialize_variant();
    prepared.animation.set_processing(payload.directives);
    payload.animation.emplace(std::move(prepared.animation));
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Particle const& particle) {
    auto type = ds.viwrite(particle.type);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto fields = ds << particle.size << particle.string << particle.color << particle.light
                     << particle.fade << particle.position << particle.velocity
                     << particle.finalVelocity << particle.approach << particle.rotation
                     << particle.flippable << particle.flip << particle.angularVelocity
                     << particle.length;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    auto action = ds.viwrite(particle.destructionAction);
    if (!action)
        return std::unexpected(std::move(action.error()));
    return ds << particle.destructionImage << particle.destructionTime << particle.timeToLive
              << particle.layer << particle.collidesForeground << particle.collidesLiquid
              << particle.underwaterOnly << particle.ignoreWind;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            Particle& particle) {
    Particle decoded;
    auto type = ds.viread(decoded.type);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto fields = ds >> decoded.size >> decoded.string >> decoded.color >> decoded.light >>
                  decoded.fade >> decoded.position >> decoded.velocity >> decoded.finalVelocity >>
                  decoded.approach >> decoded.rotation >> decoded.flippable >> decoded.flip >>
                  decoded.angularVelocity >> decoded.length;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    auto action = ds.viread(decoded.destructionAction);
    if (!action)
        return std::unexpected(std::move(action.error()));
    fields = ds >> decoded.destructionImage >> decoded.destructionTime >> decoded.timeToLive >>
             decoded.layer >> decoded.collidesForeground >> decoded.collidesLiquid >>
             decoded.underwaterOnly >> decoded.ignoreWind;
    if (!fields)
        return fields;

    // The old record stores neither original shrink size nor live animation or
    // destruction state. Start from the transmitted size and rebuild the payload;
    // animation is loaded on demand, and other omitted fields keep fresh defaults.
    decoded.baseSize = decoded.size;
    decoded.rebuild_payload_();
    particle = std::move(decoded);
    return fields;
}

ParticleVariantCreator make_particle_variant_creator(Root& root, Particle particle,
                                                     Particle variance) {
    return [&root, particle = std::move(particle), variance = std::move(variance)] {
        auto result = particle;
        result.apply_variance(root, variance);
        return result;
    };
}

}  // namespace Star
