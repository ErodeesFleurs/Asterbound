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
import star.particle_manager;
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
    if (auto registered = result->net_.register_fields(); !registered)
        return std::unexpected(std::move(registered.error()));
    return result;
}

void ServerWeather::setup(WeatherPool weatherPool, float undergroundLevel,
                          WorldGeometry worldGeometry,
                          WeatherEffectsActiveQuery weatherEffectsActiveQuery) {
    weatherPool_ = std::move(weatherPool);
    poolNeedsSync_ = true;
    undergroundLevel_ = undergroundLevel;

    worldGeometry_ = worldGeometry;
    ++regionRevision_;
    weatherEffectsActiveQuery_ = std::move(weatherEffectsActiveQuery);

    currentWeatherIndex_ = npos;
    currentWeatherType_ = {};
    currentWeatherIntensity_ = 0.0f;
    currentWind_ = 0.0f;
    forceWeather_ = false;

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
    if (clientVisibleRegions_ == regions)
        return;
    clientVisibleRegions_ = std::move(regions);
    ++regionRevision_;
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
ServerWeather::write_update(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    if (poolNeedsSync_) {
        auto bytes = DataStreamBuffer::serialize_container(weatherPool_.items());
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        net_.pool.set(*bytes);
        poolNeedsSync_ = false;
    }
    sync_scalar_states_();
    return net_.group.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> ServerWeather::update(double dt) {
    if (!is_finite(dt) || std::abs(dt) > std::numeric_limits<float>::max())
        return std::unexpected(StarException("Weather update duration is out of range"));
    if (auto spawned = spawn_weather_projectiles_(static_cast<float>(dt)); !spawned)
        return spawned;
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
        auto const epoch = (*assets)->reload_epoch();
        if (!timing_ || timing_->epoch != epoch || timing_->assets.owner_before(*assets) ||
            (*assets).owner_before(timing_->assets)) {
            auto cooldown = (*assets)->json_as<double>("/weather.config:weatherCooldownTime");
            if (!cooldown)
                return std::unexpected(std::move(cooldown.error()));
            auto warmup = (*assets)->json_as<double>("/weather.config:weatherWarmupTime");
            if (!warmup)
                return std::unexpected(std::move(warmup.error()));
            timing_.emplace(*assets, epoch, *cooldown, *warmup);
        }
        if (currentTime_ >= nextWeatherChangeTime_) {
            auto& random = root_.get().random();
            auto index = weatherPool_.select_index(random);
            if (index == npos)
                return std::unexpected(
                    StarException("No selected weather type in a nonempty weather pool"));
            auto type = load_weather_type_(index);
            if (!type)
                return std::unexpected(std::move(type.error()));
            auto duration = sample_weather_duration_(*type);
            if (!duration)
                return std::unexpected(std::move(duration.error()));
            auto wind = type->maximumWind * (random.next_bool() ? 1 : -1);

            currentWeatherIndex_ = index;
            currentWeatherType_ = std::move(*type);
            currentWind_ = wind;
            lastWeatherChangeTime_ = nextWeatherChangeTime_;
            nextWeatherChangeTime_ = currentTime_ + *duration;
        }
        double const warmup = (currentTime_ - lastWeatherChangeTime_) / timing_->warmup;
        double const cooldown = (nextWeatherChangeTime_ - currentTime_) / timing_->cooldown;
        currentWeatherIntensity_ = static_cast<float>(
            std::min(std::clamp(warmup, 0.0, 1.0), std::clamp(cooldown, 0.0, 1.0)));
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
    double nextChange = currentTime_;
    if (weatherIndex >= weatherPool_.size()) {
        currentWeatherIndex_ = npos;
        currentWeatherType_.reset();
        currentWeatherIntensity_ = 0.0f;
        currentWind_ = 0.0f;
    } else {
        auto type = load_weather_type_(weatherIndex);
        if (!type)
            return std::unexpected(std::move(type.error()));
        // Manual selection draws wind before duration; automatic selection does the reverse.
        auto wind = type->maximumWind * (root_.get().random().next_bool() ? 1 : -1);
        if (!force) {
            auto duration = sample_weather_duration_(*type);
            if (!duration)
                return std::unexpected(std::move(duration.error()));
            nextChange += *duration;
        }

        currentWeatherIndex_ = weatherIndex;
        currentWeatherType_ = std::move(*type);
        currentWeatherIntensity_ = 1.0f;
        currentWind_ = wind;
    }
    forceWeather_ = force;
    lastWeatherChangeTime_ = currentTime_;
    nextWeatherChangeTime_ = nextChange;
    sync_scalar_states_();
    return {};
}

std::expected<void, StarException> ServerWeather::force_weather(bool force) {
    if (force == forceWeather_)
        return {};
    if (!force) {
        double nextChange = currentTime_;
        if (currentWeatherType_) {
            auto duration = sample_weather_duration_(*currentWeatherType_);
            if (!duration)
                return std::unexpected(std::move(duration.error()));
            nextChange += *duration;
        }
        nextWeatherChangeTime_ = nextChange;
    }
    forceWeather_ = force;
    return {};
}

std::expected<WeatherType, StarException>
ServerWeather::load_weather_type_(std::size_t index) const {
    auto biomes = root_.get().content().get<BiomeDatabase>();
    if (!biomes)
        return std::unexpected(std::move(biomes.error()));
    auto name = weatherPool_.item(index);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return (*biomes)->weather_type(name->get());
}

std::expected<double, StarException>
ServerWeather::sample_weather_duration_(WeatherType const& type) const {
    return root_.get().random().uniform_double(type.duration[0], type.duration[1]);
}

void ServerWeather::sync_scalar_states_() {
    net_.undergroundLevel.set(undergroundLevel_);
    net_.index.set(currentWeatherIndex_);
    net_.intensity.set(currentWeatherIntensity_);
    net_.wind.set(currentWind_);
}

void ServerWeather::SpawnCoverage::split_degenerate(BaseRegions const& baseRegions,
                                                    SmallList<int, 32> const& edges) {
    // A point or reversed interval still competed at its left edge, and could
    // replace a positive-width section there. Preserve the old sort's input
    // order and key when different widths can tie at both X and height.
    for (auto const& base : baseRegions) {
        int left = base.left;
        for (auto edge = std::upper_bound(edges.begin(), edges.end(), left);
             edge != edges.end() && *edge < base.right; ++edge) {
            regions.emplace_back(left, *edge, base.height);
            left = *edge;
        }
        regions.emplace_back(left, base.right, base.height);
    }
    std::sort(regions.begin(), regions.end(), [](auto const& lhs, auto const& rhs) {
        return std::tie(lhs.left, lhs.height) < std::tie(rhs.left, rhs.height);
    });
    auto output = regions.begin();
    for (auto it = regions.begin(); it != regions.end(); ++it) {
        auto next = std::next(it);
        if (next == regions.end() || it->left != next->left)
            *output++ = *it;
    }
    regions.erase(output, regions.end());
}

std::expected<void, StarException>
ServerWeather::SpawnCoverage::gather(WorldGeometry const& geometry,
                                     List<RectI> const& clientRegions, int pad) {
    regions.clear();
    BaseRegions baseRegions;
    bool hasDegenerateRegion = false;
    for (auto const& client : clientRegions) {
        auto pieces = geometry.split_x_region(Vec2I(client.x_min() - pad, client.x_max() + pad));
        if (!pieces)
            return std::unexpected(std::move(pieces.error()));
        for (auto const& piece : *pieces) {
            baseRegions.emplace_back(piece[0], piece[1], client.y_max());
            hasDegenerateRegion |= piece[0] >= piece[1];
        }
    }
    if (baseRegions.empty())
        return {};
    if (baseRegions.size() == 1) {
        regions.emplace_back(baseRegions.front());
        return {};
    }

    SmallList<int, 32> edges;
    edges.reserve(baseRegions.size() * 2);
    for (auto const& base : baseRegions) {
        edges.emplace_back(base.left);
        edges.emplace_back(base.right);
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    if (hasDegenerateRegion) {
        split_degenerate(baseRegions, edges);
        return {};
    }

    std::ranges::sort(baseRegions, {}, &Region::left);
    // Max-heap of (height, right edge). Expired intervals below the top
    // do not affect the result and are removed only when they reach it.
    SmallList<std::pair<int, int>, 16> active;
    active.reserve(baseRegions.size());
    regions.reserve(edges.size() - 1);
    auto start = baseRegions.begin();
    for (std::size_t i = 0; i + 1 < edges.size(); ++i) {
        int left = edges[i];
        while (start != baseRegions.end() && start->left == left) {
            active.emplace_back(start->height, start->right);
            std::push_heap(active.begin(), active.end());
            ++start;
        }
        while (!active.empty() && active.front().second <= left) {
            std::pop_heap(active.begin(), active.end());
            active.pop_back();
        }
        // Do not merge equal-height neighbors: each section owns a rounding draw.
        if (!active.empty())
            regions.emplace_back(left, edges[i + 1], active.front().first);
    }
    return {};
}

std::expected<void, StarException> ServerWeather::spawn_weather_projectiles_(float dt) {
    if (!currentWeatherType_ || clientVisibleRegions_.empty())
        return {};
    auto projectileDatabase = root_.get().content().get<ProjectileDatabase>();
    if (!projectileDatabase)
        return std::unexpected(std::move(projectileDatabase.error()));

    if (currentWeatherType_->projectiles.empty())
        return {};

    // Keep the current sections stable across callbacks, including nested
    // updates. A region change takes effect for the next projectile config.
    auto coverage = std::exchange(spawnCoverage_, {});
    for (auto const& projectileConfig : currentWeatherType_->projectiles) {
        if (coverage.revision != regionRevision_ ||
            coverage.coveredPad != projectileConfig.spawnHorizontalPad) {
            if (auto gathered = coverage.gather(worldGeometry_, clientVisibleRegions_,
                                                projectileConfig.spawnHorizontalPad);
                !gathered)
                return gathered;
            coverage.revision = regionRevision_;
            coverage.coveredPad = projectileConfig.spawnHorizontalPad;
        }

        for (auto const& spawnRegion : coverage.regions) {
            RectF spawnRect(spawnRegion.left, spawnRegion.height, spawnRegion.right,
                            spawnRegion.height + projectileConfig.spawnAboveRegion);

            // Figure out a good target value based on the rate per x tile, making
            // sure to handle very low count values appropriately on average.
            float count =
                projectileConfig.ratePerX * spawnRect.width() * dt * currentWeatherIntensity_;
            if (!is_finite(count) || double(count) > std::numeric_limits<int>::max())
                return std::unexpected(StarException("Weather projectile count is out of range"));
            if (root_.get().random().uniform_float() > fractional_part(count))
                count = std::floor(count);
            else
                count = std::ceil(count);

            for (int i = 0, total = static_cast<int>(std::max(count, 0.0f)); i < total; ++i) {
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
    spawnCoverage_ = std::move(coverage);
    return {};
}

ClientWeather::ClientWeather(Root& root) : root_(root) {
    undergroundLevel_ = 0.0f;
    currentWeatherIndex_ = npos;
    currentWeatherIntensity_ = 0.0f;
    currentWind_ = 0.0f;
}

std::expected<std::shared_ptr<ClientWeather>, StarException> ClientWeather::create(Root& root) {
    auto result = std::shared_ptr<ClientWeather>(new ClientWeather(root));
    if (auto registered = result->net_.register_fields(); !registered)
        return std::unexpected(std::move(registered.error()));
    return result;
}

void ClientWeather::setup(WorldGeometry worldGeometry,
                          WeatherEffectsActiveQuery weatherEffectsActiveQuery) {
    worldGeometry_ = worldGeometry;
    weatherEffectsActiveQuery_ = std::move(weatherEffectsActiveQuery);
}

std::expected<void, StarException> ClientWeather::read_update(ByteArray const& data,
                                                              NetCompatibilityRules rules) {
    if (!data.empty()) {
        if (auto read = net_.group.read_net_state(data, 0.0f, rules); !read)
            return read;
        return get_net_states_();
    }
    return {};
}

std::expected<void, StarException> ClientWeather::clear() {
    currentWeatherIndex_ = npos;
    currentWeatherType_.reset();
    resolvedWeatherBiomes_.reset();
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
    bool const hasVisibleRegion = visibleRegion_ != RectI();
    if (currentWeatherIndex_ != npos &&
        (!hasVisibleRegion || visibleRegion_.y_max() > undergroundLevel_)) {
        auto biomes = root_.get().content().get<BiomeDatabase>();
        if (!biomes)
            return std::unexpected(std::move(biomes.error()));
        if (resolvedWeatherBiomes_.owner_before(*biomes) ||
            (*biomes).owner_before(resolvedWeatherBiomes_)) {
            auto name = weatherPool_.item(currentWeatherIndex_);
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto value = (*biomes)->weather_type(name->get());
            if (!value)
                return std::unexpected(std::move(value.error()));
            // Nonanimated weather only depends on the immutable biome catalog. Animated weather
            // reads live animation assets and draws a new variant from Root RNG on every resolution.
            if (std::ranges::none_of(value->particles, [](auto const& config) {
                    return config.particle.type == Particle::Type::Animated;
                }))
                resolvedWeatherBiomes_ = *biomes;
            else
                resolvedWeatherBiomes_.reset();
            currentWeatherType_ = std::move(*value);
        }
        if (hasVisibleRegion) {
            if (!is_finite(dt) || std::abs(dt) > std::numeric_limits<float>::max())
                return std::unexpected(StarException("Weather update duration is out of range"));
            return spawn_weather_particles_(RectF(visibleRegion_), static_cast<float>(dt));
        }
    } else {
        currentWeatherType_.reset();
        resolvedWeatherBiomes_.reset();
    }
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

void ClientWeather::transfer_particles(ParticleManager& destination) {
    // Consume in place so the next swept strip can reuse the spawn buffer.
    destination.add_particles(std::move(particles_));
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
    if (net_.pool.pull_updated()) {
        auto items = DataStreamBuffer::deserialize_container<WeatherPool::container_type>(
            net_.pool.get().span());
        if (!items)
            return std::unexpected(std::move(items.error()));
        auto pool = WeatherPool::from_range(std::move(*items));
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        weatherPool_ = std::move(*pool);
        resolvedWeatherBiomes_.reset();
    }
    undergroundLevel_ = net_.undergroundLevel.get();
    if (currentWeatherIndex_ != net_.index.get()) {
        currentWeatherIndex_ = net_.index.get();
        resolvedWeatherBiomes_.reset();
    }
    currentWeatherIntensity_ = net_.intensity.get();
    currentWind_ = net_.wind.get();
    return {};
}

std::expected<void, StarException> ClientWeather::spawn_weather_particles_(RectF newClientRegion,
                                                                           float dt) {
    if (!currentWeatherType_)
        return {};

    if (currentWeatherType_->particles.empty()) {
        lastParticleVisibleRegion_ = newClientRegion;
        return {};
    }

    // Align the previous viewport once; each particle prototype then sweeps
    // it according to its own velocity.
    RectF visibleRegion(worldGeometry_.nearest_to(newClientRegion.min(),
                                                  lastParticleVisibleRegion_.min()),
                        worldGeometry_.nearest_to(newClientRegion.max(),
                                                  lastParticleVisibleRegion_.max()));
    for (auto const& particleConfig : currentWeatherType_->particles) {
        Vec2F targetVelocity = particleConfig.particle.velocity + Vec2F(wind(), 0);
        float angleChange =
            particleConfig.autoRotate ? Vec2F::angle_between_2(Vec2F(0, 1), targetVelocity) : 0.0f;
        auto sweptRegion = visibleRegion;
        sweptRegion.translate(targetVelocity * dt);

        for (auto const& renderZone : newClientRegion.subtract(sweptRegion)) {
            float width = renderZone.width();
            float height = renderZone.height();
            float count = particleConfig.density * width * height * currentWeatherIntensity_;
            if (!is_finite(count) || double(count) > std::numeric_limits<int>::max())
                return std::unexpected(StarException("Weather particle count is out of range"));
            if (root_.get().random().uniform_float() > fractional_part(count))
                count = std::floor(count);
            else
                count = std::ceil(count);

            for (int i = 0, total = static_cast<int>(std::max(count, 0.0f)); i < total; ++i) {
                float x = root_.get().random().uniform_float() * width + renderZone.x_min();
                float y = root_.get().random().uniform_float() * height + renderZone.y_min();
                if (!(y > undergroundLevel_))
                    continue;

                Vec2F position =
                    particleConfig.particle.position + worldGeometry_.xwrap(Vec2F(x, y));
                if (weatherEffectsActiveQuery_) {
                    auto active = weatherEffectsActiveQuery_(Vec2I::floor(position));
                    if (!active)
                        return std::unexpected(std::move(active.error()));
                    if (!*active)
                        continue;
                }
                auto& newParticle = particles_.emplace_back(particleConfig.particle);
                newParticle.position = position;
                newParticle.velocity = targetVelocity;
                if (particleConfig.autoRotate)
                    newParticle.rotation += angleChange;
            }
        }
    }

    lastParticleVisibleRegion_ = newClientRegion;
    return {};
}

}  // namespace Star
