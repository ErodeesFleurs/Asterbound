module;
import std;
import star.json;
import star.format;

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
import star.particle;

import star.vector;
namespace Star {

class World;
class Root;

struct EntitySplashConfig {
    [[nodiscard]] static std::expected<EntitySplashConfig, StarException>
    create(Root& root, Json const& config);
    float splashSpeedMin = 0;
    Vec2F splashBottomSensor{};
    Vec2F splashTopSensor{};
    float splashMinWaterLevel = 0;
    int numSplashParticles = 0;
    Particle splashParticle;
    Particle splashParticleVariance;
    float splashYVelocityFactor = 0;

    [[nodiscard]] std::expected<List<Particle>, StarException>
    generate_particles(Vec2F position, Vec2F velocity, World& world) const;
};

}  // namespace Star

export module star.entity_splash;

export namespace Star {
using ::Star::World;
using ::Star::EntitySplashConfig;
}  // namespace Star
