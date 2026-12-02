import star.memory;
import star.json;
import star.data_stream_extra;
import star.ordered_map;
import star.rect;
import star.thread;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.string;
import star.time;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.list;
import star.rpc_promise;
import star.lua;
import star.random;
import star.weighted_pool;
import star.color;
import star.bi_map;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;

import star.asset_source;
import star.assets;
import star.configuration;
import star.root;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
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
import star.physics_entity;
import star.mobile_entity;
import star.scripted_entity;
import star.status_effect_entity;
import star.movement_controller;
import star.lua_components;
import star.effect_emitter;
import star.projectile;
import star.animation;
import star.particle;
import star.weather_types;
import star.world_geometry;

import star.weather;

import star.projectile_database;
import star.biome_database;

import star.data_stream_devices;

import star.net_compatibility;
import star.byte_array;
import star.math_common;
import star.algorithm;
namespace Star {

ServerWeather::ServerWeather(Root& root) : root_(root) {
    undergroundLevel_ = 0.0f;
    currentWeatherIndex_ = npos;
    currentWeatherIntensity_ = 0.0f;
    currentWind_ = 0.0f;
    forceWeather_ = false;

    currentTime_ = 0.0;
    lastWeatherChangeTime_ = 0.0;
    nextWeatherChangeTime_ = 0.0;
}

std::expected<std::shared_ptr<ServerWeather>, StarException> ServerWeather::create(Root& root) {
    auto result = std::shared_ptr<ServerWeather>(new ServerWeather(root));
    {
        auto added = result->netGroup_.add_net_element(result->weatherPoolNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->undergroundLevelNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->currentWeatherIndexNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->currentWeatherIntensityNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->currentWindNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return result;
}

void ServerWeather::setup(WeatherPool weatherPool, float undergroundLevel,
                          WorldGeometry worldGeometry,
                          WeatherEffectsActiveQuery weatherEffectsActiveQuery) {
    weatherPool_ = std::move(weatherPool);
    undergroundLevel_ = undergroundLevel;

    worldGeometry_ = worldGeometry;
    weatherEffectsActiveQuery_ = std::move(weatherEffectsActiveQuery);

    currentWeatherIndex_ = npos;
    currentWeatherType_ = {};

    currentTime_ = 0.0;
    lastWeatherChangeTime_ = 0.0;
    nextWeatherChangeTime_ = 0.0;
}

void ServerWeather::set_reference_clock(std::shared_ptr<Clock const> referenceClock) {
    referenceClock_ = std::move(referenceClock);
    if (referenceClock_)
        clockTrackingTime_ = referenceClock_->time();
    else
        clockTrackingTime_ = {};
}

void ServerWeather::set_client_visible_regions(List<RectI> regions) {
    clientVisibleRegions_ = std::move(regions);
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
ServerWeather::write_update(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    auto states = set_net_states_();
    if (!states)
        return std::unexpected(std::move(states.error()));
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> ServerWeather::update(double dt) {
    auto spawned = spawn_weather_projectiles_(dt);
    if (!spawned)
        return std::unexpected(std::move(spawned.error()));
    if (referenceClock_) {
        double clockTime = referenceClock_->time();
        if (!clockTrackingTime_)
            clockTrackingTime_ = clockTime;
        else {
            dt = clockTime - *clockTrackingTime_;
            clockTrackingTime_ = clockTime;
        }
    }
    currentTime_ += dt;
    if (forceWeather_) {
        currentWeatherIntensity_ = currentWeatherType_ ? 1.0f : 0.0f;
    } else if (!weatherPool_.empty()) {
        auto assets = root_.get().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto cooldownConfig = (*assets)->json("/weather.config:weatherCooldownTime");
        if (!cooldownConfig)
            return std::unexpected(std::move(cooldownConfig.error()));
        auto cooldown = cooldownConfig->to_double();
        if (!cooldown)
            return std::unexpected(std::move(cooldown.error()));
        auto warmupConfig = (*assets)->json("/weather.config:weatherWarmupTime");
        if (!warmupConfig)
            return std::unexpected(std::move(warmupConfig.error()));
        auto warmup = warmupConfig->to_double();
        if (!warmup)
            return std::unexpected(std::move(warmup.error()));
        if (currentTime_ >= nextWeatherChangeTime_) {
            currentWeatherIndex_ = weatherPool_.select_index(root_.get().random());
            if (currentWeatherIndex_ == npos)
                currentWeatherType_ = {};
            else {
                auto biomes = root_.get().biome_database();
                if (!biomes)
                    return std::unexpected(std::move(biomes.error()));
                auto name = weatherPool_.item(currentWeatherIndex_);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                {
                    auto value = (*biomes)->weather_type(name->get());
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    currentWeatherType_ = std::move(*value);
                }
            }
            lastWeatherChangeTime_ = nextWeatherChangeTime_;
            if (!currentWeatherType_)
                return std::unexpected(
                    StarException("No selected weather type in a nonempty weather pool"));
            auto duration = root_.get().random().uniform_double(currentWeatherType_->duration[0],
                                                                currentWeatherType_->duration[1]);
            if (!duration)
                return std::unexpected(std::move(duration.error()));
            nextWeatherChangeTime_ = currentTime_ + *duration;
            currentWind_ =
                currentWeatherType_->maximumWind * (root_.get().random().next_bool() ? 1 : -1);
        }
        currentWeatherIntensity_ =
            std::min(std::clamp((currentTime_ - lastWeatherChangeTime_) / *warmup, 0.0, 1.0),
                     std::clamp((nextWeatherChangeTime_ - currentTime_) / *cooldown, 0.0, 1.0));
    } else {
        currentWeatherIndex_ = npos;
        currentWeatherType_ = {};
    }
    return {};
}

float ServerWeather::wind() const {
    return currentWind_ * currentWeatherIntensity_;
}

float ServerWeather::weather_intensity() const {
    return currentWeatherIntensity_;
}

StringList ServerWeather::status_effects() const {
    if (currentWeatherType_ && currentWeatherIntensity_ == 1.0)
        return currentWeatherType_->statusEffects;
    return {};
}

List<std::shared_ptr<Projectile>> ServerWeather::pull_new_projectiles() {
    return std::exchange(newProjectiles_, {});
}

std::expected<std::optional<String>, StarException> ServerWeather::active_weather() const {
    if (currentWeatherIndex_ == npos)
        return std::optional<String>();
    auto name = weatherPool_.item(currentWeatherIndex_);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return name->get();
}

StringList ServerWeather::weather_list() const {
    StringList weatherList;
    for (std::size_t i = 0; i < weatherPool_.size(); ++i)
        weatherList.push_back(weatherPool_.items()[i].second);
    return weatherList;
}

std::expected<void, StarException> ServerWeather::set_weather(String const& weatherName,
                                                              bool force) {
    std::size_t index = npos;
    for (std::size_t i = 0; i < weatherPool_.size(); ++i) {
        if (weatherPool_.items()[i].second == weatherName) {
            index = i;
            break;
        }
    }
    return set_weather_index(index, force);
}

std::expected<void, StarException> ServerWeather::set_weather_index(std::size_t weatherIndex,
                                                                    bool force) {
    forceWeather_ = force;
    if (weatherIndex == npos || weatherIndex >= weatherPool_.size()) {
        currentWeatherIndex_ = npos;
        currentWeatherType_ = {};
        currentWeatherIntensity_ = 0.0f;
        currentWind_ = 0.0f;
    } else {
        currentWeatherIndex_ = weatherIndex;
        auto biomes = root_.get().biome_database();
        if (!biomes)
            return std::unexpected(std::move(biomes.error()));
        auto name = weatherPool_.item(currentWeatherIndex_);
        if (!name)
            return std::unexpected(std::move(name.error()));
        {
            auto value = (*biomes)->weather_type(name->get());
            if (!value)
                return std::unexpected(std::move(value.error()));
            currentWeatherType_ = std::move(*value);
        }
        currentWeatherIntensity_ = 1.0f;
        currentWind_ =
            currentWeatherType_->maximumWind * (root_.get().random().next_bool() ? 1 : -1);
    }
    lastWeatherChangeTime_ = currentTime_;
    if (forceWeather_)
        nextWeatherChangeTime_ = std::numeric_limits<float>::infinity();
    else if (currentWeatherType_) {
        auto duration = root_.get().random().uniform_double(currentWeatherType_->duration[0],
                                                            currentWeatherType_->duration[1]);
        if (!duration)
            return std::unexpected(std::move(duration.error()));
        nextWeatherChangeTime_ = currentTime_ + *duration;
    } else
        nextWeatherChangeTime_ = currentTime_;
    return set_net_states_();
}

void ServerWeather::force_weather(bool force) {
    forceWeather_ = force;
    if (force)
        nextWeatherChangeTime_ = std::numeric_limits<float>::infinity();
}

std::expected<void, StarException> ServerWeather::set_net_states_() {
    auto serialized = DataStreamBuffer::serialize_container(weatherPool_.items());
    if (!serialized)
        return std::unexpected(std::move(serialized.error()));
    weatherPoolNetState_.set(std::move(*serialized));
    undergroundLevelNetState_.set(undergroundLevel_);
    currentWeatherIndexNetState_.set(currentWeatherIndex_);
    currentWeatherIntensityNetState_.set(currentWeatherIntensity_);
    currentWindNetState_.set(currentWind_);
    return {};
}

std::expected<void, StarException> ServerWeather::spawn_weather_projectiles_(float dt) {
    if (!currentWeatherType_ || clientVisibleRegions_.empty())
        return {};
    auto projectileDatabase = root_.get().projectile_database();
    if (!projectileDatabase)
        return std::unexpected(std::move(projectileDatabase.error()));

    // TODO: The complexity of this method is TERRIBLE, if this becomes a problem
    // for any reason there are large numbers of ways to make this much better,
    // but this was the lazy, simple-ish, and clear (hah) way.

    for (auto const& projectileConfig : currentWeatherType_->projectiles) {
        // Gather all the tops of the client regions together with the proper
        // padding, splitting at the world wrap boundary.
        List<std::pair<Vec2I, int>> baseSpawnRegions;
        for (auto const& clientRegion : clientVisibleRegions_) {
            Vec2I baseRegion = {clientRegion.x_min() - projectileConfig.spawnHorizontalPad,
                                clientRegion.x_max() + projectileConfig.spawnHorizontalPad};
            int height = clientRegion.y_max();
            auto regions = worldGeometry_.split_x_region(baseRegion);
            if (!regions)
                return std::unexpected(std::move(regions.error()));
            for (auto const& region : *regions)
                baseSpawnRegions.push_back({region, height});
        }

        // We are going to have to eliminate vertically redundant sections of
        // spawning regions, so gather up every left and right edge of a spawn
        // region is a "split point"
        List<int> splitPoints;
        for (auto const& baseSpawnRegion : baseSpawnRegions) {
            splitPoints.push_back(baseSpawnRegion.first[0]);
            splitPoints.push_back(baseSpawnRegion.first[1]);
        }

        // Split every spawn region on every split point.
        List<std::pair<Vec2I, int>> splitSpawnRegions;
        for (auto const& baseSpawnRegion : baseSpawnRegions) {
            List<Vec2I> regions = {baseSpawnRegion.first};
            for (auto splitPoint : splitPoints) {
                auto prevRegions = std::exchange(regions, {});
                for (auto const& region : prevRegions) {
                    if (splitPoint > region[0] && splitPoint < region[1]) {
                        regions.push_back({region[0], splitPoint});
                        regions.push_back({splitPoint, region[1]});
                    } else {
                        regions.push_back(region);
                    }
                }
            }
            for (auto const& region : regions)
                splitSpawnRegions.push_back({region, baseSpawnRegion.second});
        }

        // Sort the split spawn regions by leftmost point then height, preparing to
        // remove the lower overlapping sections.
        std::sort(splitSpawnRegions.begin(), splitSpawnRegions.end(),
                  [](std::pair<Vec2I, int> const& lhs, std::pair<Vec2I, int> rhs) {
                      return std::tie(lhs.first[0], lhs.second) <
                             std::tie(rhs.first[0], rhs.second);
                  });

        // For each region, at this point, if the region to the right shares the
        // same starting X, because we've split up each region on each possible
        // overlapping point, then they totally overlap.  The lower region (which
        // should come before in the list) is totally redundant and should be
        // removed.
        for (auto sit = splitSpawnRegions.begin(); sit != splitSpawnRegions.end();) {
            auto right = std::next(sit);
            if (right != splitSpawnRegions.end() && sit->first[0] == right->first[0])
                sit = splitSpawnRegions.erase(sit);
            else
                ++sit;
        }

        for (auto const& spawnRegion : splitSpawnRegions) {
            RectF spawnRect = RectF(spawnRegion.first[0], spawnRegion.second, spawnRegion.first[1],
                                    spawnRegion.second + projectileConfig.spawnAboveRegion);

            // Figure out a good target value based on the rate per x tile, making
            // sure to handle very low count values appropriately on average.
            float count =
                projectileConfig.ratePerX * spawnRect.width() * dt * currentWeatherIntensity_;
            if (root_.get().random().uniform_float() > fractional_part(count))
                count = std::floor(count);
            else
                count = std::ceil(count);

            for (int i = 0; i < count; ++i) {
                Vec2F position = {root_.get().random().uniform_float() * spawnRect.width() +
                                      spawnRect.x_min(),
                                  root_.get().random().uniform_float() * spawnRect.height() +
                                      spawnRect.y_min()};

                if (position[1] > undergroundLevel_) {
                    if (weatherEffectsActiveQuery_) {
                        auto active = weatherEffectsActiveQuery_(Vec2I::floor(position));
                        if (!active)
                            return std::unexpected(std::move(active.error()));
                        if (!*active)
                            continue;
                    }
                    // Make sure not to spawn projectiles if they intersect any client
                    // visible region.
                    bool intersectsVisibleRegion = false;
                    for (auto const& visibleRegion : clientVisibleRegions_) {
                        if (RectF(visibleRegion).contains(position)) {
                            intersectsVisibleRegion = true;
                            break;
                        }
                    }

                    if (!intersectsVisibleRegion) {
                        auto newProjectile = (*projectileDatabase)
                                                 ->create_projectile(projectileConfig.projectile,
                                                                     projectileConfig.parameters);
                        if (!newProjectile)
                            return std::unexpected(std::move(newProjectile.error()));
                        (*newProjectile)->set_initial_position(position);
                        (*newProjectile)
                            ->set_initial_velocity(
                                projectileConfig.velocity +
                                Vec2F(projectileConfig.windAffectAmount * wind(), 0));
                        (*newProjectile)->set_damage_team(EntityDamageTeam(TeamType::Environment));
                        newProjectiles_.push_back(std::move(*newProjectile));
                    }
                }
            }
        }
    }
    return {};
}

ClientWeather::ClientWeather(Root& root) : root_(root) {
    undergroundLevel_ = 0.0f;
    currentWeatherIndex_ = npos;
    currentWeatherIntensity_ = 0.0f;
    currentWind_ = 0.0f;
    currentTime_ = 0.0;
}

std::expected<std::shared_ptr<ClientWeather>, StarException> ClientWeather::create(Root& root) {
    auto result = std::shared_ptr<ClientWeather>(new ClientWeather(root));
    {
        auto added = result->netGroup_.add_net_element(result->weatherPoolNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->undergroundLevelNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->currentWeatherIndexNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->currentWeatherIntensityNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    {
        auto added = result->netGroup_.add_net_element(result->currentWindNetState_);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return result;
}

void ClientWeather::setup(WorldGeometry worldGeometry,
                          WeatherEffectsActiveQuery weatherEffectsActiveQuery) {
    worldGeometry_ = worldGeometry;
    weatherEffectsActiveQuery_ = std::move(weatherEffectsActiveQuery);
    currentTime_ = 0.0;
}

std::expected<void, StarException> ClientWeather::read_update(ByteArray const& data,
                                                              NetCompatibilityRules rules) {
    if (!data.empty()) {
        auto read = netGroup_.read_net_state(data, 0.0f, rules);
        if (!read)
            return std::unexpected(std::move(read.error()));
        return get_net_states_();
    }
    return {};
}

std::expected<void, StarException> ClientWeather::clear() {
    currentWeatherIndex_ = npos;
    currentWeatherType_.reset();
    currentWeatherIntensity_ = 0.0f;
    currentWind_ = 0.0f;
    visibleRegion_ = {};
    particles_.clear();
    lastParticleVisibleRegion_ = {};
    return {};
}

void ClientWeather::set_visible_region(RectI visibleRegion) {
    visibleRegion_ = visibleRegion;
}

std::expected<void, StarException> ClientWeather::update(double dt) {
    currentTime_ += dt;
    if (currentWeatherIndex_ == npos)
        currentWeatherType_ = {};
    else if (visibleRegion_ == RectI() || visibleRegion_.y_max() > undergroundLevel_) {
        auto biomes = root_.get().biome_database();
        if (!biomes)
            return std::unexpected(std::move(biomes.error()));
        auto name = weatherPool_.item(currentWeatherIndex_);
        if (!name)
            return std::unexpected(std::move(name.error()));
        {
            auto value = (*biomes)->weather_type(name->get());
            if (!value)
                return std::unexpected(std::move(value.error()));
            currentWeatherType_ = std::move(*value);
        }
    } else
        currentWeatherType_ = {};
    if (currentWeatherType_ && visibleRegion_ != RectI())
        return spawn_weather_particles_(RectF(visibleRegion_), dt);
    return {};
}

float ClientWeather::wind() const {
    return currentWind_ * currentWeatherIntensity_;
}

float ClientWeather::weather_intensity() const {
    return currentWeatherIntensity_;
}

StringList ClientWeather::status_effects() const {
    if (currentWeatherIntensity_ == 1.0 && currentWeatherType_)
        return currentWeatherType_->statusEffects;
    return {};
}

List<Particle> ClientWeather::pull_new_particles() {
    return std::exchange(particles_, {});
}

std::expected<std::optional<String>, StarException> ClientWeather::active_weather() const {
    if (currentWeatherIndex_ == npos)
        return std::optional<String>();
    auto name = weatherPool_.item(currentWeatherIndex_);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return name->get();
}

std::span<String const> ClientWeather::weather_track_options() const {
    if (currentWeatherType_)
        return currentWeatherType_->weatherNoises;
    return {};
}

std::optional<std::reference_wrapper<String const>> ClientWeather::weather_parallax() const {
    if (currentWeatherType_ && currentWeatherType_->parallax)
        return std::cref(*currentWeatherType_->parallax);
    return {};
}

std::expected<void, StarException> ClientWeather::get_net_states_() {
    if (weatherPoolNetState_.pull_updated()) {
        auto items = DataStreamBuffer::deserialize_container<WeatherPool::container_type>(
            weatherPoolNetState_.get().span());
        if (!items)
            return std::unexpected(std::move(items.error()));
        auto pool = WeatherPool::from_range(std::move(*items));
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        weatherPool_ = std::move(*pool);
    }
    undergroundLevel_ = undergroundLevelNetState_.get();
    currentWeatherIndex_ = currentWeatherIndexNetState_.get();
    currentWeatherIntensity_ = currentWeatherIntensityNetState_.get();
    currentWind_ = currentWindNetState_.get();
    return {};
}

std::expected<void, StarException> ClientWeather::spawn_weather_particles_(RectF newClientRegion,
                                                                           float dt) {
    if (!currentWeatherType_)
        return {};

    for (auto const& particleConfig : currentWeatherType_->particles) {
        // Move client region to same wrap region as newClientRegion
        RectF visibleRegion(worldGeometry_.nearest_to(newClientRegion.min(),
                                                      lastParticleVisibleRegion_.min()),
                            worldGeometry_.nearest_to(newClientRegion.max(),
                                                      lastParticleVisibleRegion_.max()));

        Vec2F targetVelocity = particleConfig.particle.velocity + Vec2F(wind(), 0);
        float angleChange = Vec2F::angle_between_2(Vec2F(0, 1), targetVelocity);
        visibleRegion.translate(targetVelocity * dt);

        for (auto const& renderZone : newClientRegion.subtract(visibleRegion)) {
            float count = particleConfig.density * renderZone.width() * renderZone.height() *
                          currentWeatherIntensity_;
            if (root_.get().random().uniform_float() > fractional_part(count))
                count = std::floor(count);
            else
                count = std::ceil(count);

            for (int i = 0; i < count; ++i) {
                auto newParticle = particleConfig.particle;
                float x =
                    root_.get().random().uniform_float() * renderZone.width() + renderZone.x_min();
                float y =
                    root_.get().random().uniform_float() * renderZone.height() + renderZone.y_min();
                newParticle.position += worldGeometry_.xwrap(Vec2F(x, y));
                newParticle.velocity = targetVelocity;
                if (y > undergroundLevel_) {
                    if (weatherEffectsActiveQuery_) {
                        auto active =
                            weatherEffectsActiveQuery_(Vec2I::floor(newParticle.position));
                        if (!active)
                            return std::unexpected(std::move(active.error()));
                        if (!*active)
                            continue;
                    }
                    if (particleConfig.autoRotate)
                        newParticle.rotation += angleChange;
                    particles_.push_back(std::move(newParticle));
                }
            }
        }
    }

    lastParticleVisibleRegion_ = newClientRegion;
    return {};
}

}  // namespace Star
