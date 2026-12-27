import star.json;
import star.random;
import star.poly;
import star.game_types;
import star.list;
import star.bi_map;
import star.vector;
import star.rect;
import star.map;
import star.color;
import star.string;
import star.math_common;
import star.small_vector;
import std;
import star.format;
import star.weighted_pool;
import star.logging;

import star.world_geometry;
import star.collision_block;
import star.liquid_types;
import star.entity;
import star.assets;

import star.root;
import star.monster;

import star.spawn_type_database;
import star.spawner;
import star.monster_database;
import star.actor_content;
import star.fault_isolation;

import star.static_random;
import star.algorithm;
namespace Star {

// Only failed cells retain this state between calls. References into a spawn
// type or its profile remain valid because the corresponding owners are pinned.
struct Spawner::SpawnCellProgress {
    std::optional<SpawnParameters> parameters;
    std::shared_ptr<SpawnTypeDatabase const> types;
    std::shared_ptr<SpawnProfile const> profile;
    StringSet::const_iterator nextType{};
    std::optional<std::uint64_t> groupSeed;
    std::optional<int> membersRemaining;
    std::optional<std::reference_wrapper<String const>> monsterType;
    SmallVector<std::reference_wrapper<String const>, 2> invalidVariants;
    std::optional<MonsterVariant> variant;
    bool variantHasLandingParameters = false;
    bool placementStarted = false;
    List<Vec2F> tryPositions;
    std::size_t tryPositionIndex = 0;
    std::optional<Vec2F> position;
    std::optional<float> level;
    std::optional<std::shared_ptr<SpawnProfile const>> landingProfile;
};

Spawner::Spawner(ConstructionKey, Root& root, SpawnerSettings settings, bool active)
    : root_(root),
      settings_(settings),
      active_(active) {}

Spawner::~Spawner() = default;

std::expected<std::shared_ptr<Spawner>, StarException> Spawner::create(Root& root) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/spawning.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    SpawnerSettings settings{};
    using Count = std::pair<std::string_view, std::reference_wrapper<unsigned>>;
    for (auto const& [key, target] : std::initializer_list<
             Count>{{"spawnCellSize", settings.spawnCellSize},
                    {"spawnCellMinimumEmptyTiles", settings.spawnCellMinimumEmptyTiles},
                    {"spawnCellMinimumLiquidTiles", settings.spawnCellMinimumLiquidTiles},
                    {"spawnCellMinimumNearSurfaceTiles", settings.spawnCellMinimumNearSurfaceTiles},
                    {"spawnCellMinimumNearCeilingTiles", settings.spawnCellMinimumNearCeilingTiles},
                    {"spawnCellMinimumAirTiles", settings.spawnCellMinimumAirTiles},
                    {"spawnCellMinimumExposedTiles", settings.spawnCellMinimumExposedTiles},
                    {"spawnCellNearSurfaceDistance", settings.spawnCellNearSurfaceDistance},
                    {"spawnCellNearCeilingDistance", settings.spawnCellNearCeilingDistance},
                    {"windowActivationBorder", settings.windowActivationBorder}}) {
        auto value = config->get<std::uint64_t>(String(key));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!std::in_range<unsigned>(*value))
            return std::unexpected(
                StarException::format("/spawning.config: {} exceeds unsigned range", key));
        target.get() = static_cast<unsigned>(*value);
    }
    if (!settings.spawnCellSize || !std::in_range<int>(settings.spawnCellSize))
        return std::unexpected(
            StarException("/spawning.config: spawnCellSize must be a positive tile distance"));

    using Distance = std::pair<std::string_view, std::reference_wrapper<int>>;
    for (auto const& [key, target] :
         std::initializer_list<Distance>{{"spawnSurfaceCheckDistance",
                                          settings.spawnSurfaceCheckDistance},
                                         {"spawnCeilingCheckDistance",
                                          settings.spawnCeilingCheckDistance}}) {
        auto value = config->get<std::int64_t>(String(key));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (*value < 0 || !std::in_range<int>(*value))
            return std::unexpected(
                StarException::format("/spawning.config: {} is not a nonnegative tile distance",
                                      key));
        target.get() = static_cast<int>(*value);
    }
    using Scalar = std::pair<std::string_view, std::reference_wrapper<float>>;
    for (auto const& [key, target] :
         std::initializer_list<Scalar>{{"minimumDayLevel", settings.minimumDayLevel},
                                       {"minimumLiquidLevel", settings.minimumLiquidLevel},
                                       {"spawnCheckResolution", settings.spawnCheckResolution},
                                       {"spawnProhibitedCheckPadding",
                                        settings.spawnProhibitedCheckPadding},
                                       {"spawnCellLifetime", settings.spawnCellLifetime}}) {
        auto value = config->get<double>(String(key));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!is_finite(*value) || std::abs(*value) > std::numeric_limits<float>::max())
            return std::unexpected(
                StarException::format("/spawning.config: {} is not a finite float", key));
        target.get() = static_cast<float>(*value);
    }
    if (settings.spawnCheckResolution <= 0)
        return std::unexpected(
            StarException("/spawning.config: spawnCheckResolution must be positive"));
    if (settings.spawnProhibitedCheckPadding < 0)
        return std::unexpected(
            StarException("/spawning.config: spawnProhibitedCheckPadding must be nonnegative"));
    if (settings.spawnCellLifetime < 0)
        return std::unexpected(
            StarException("/spawning.config: spawnCellLifetime must be nonnegative"));
    auto active = config->get<bool>("defaultActive", true);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto debug = config->get<bool>("debug", false);
    if (!debug)
        return std::unexpected(std::move(debug.error()));
    settings.debug = *debug;
    return std::make_shared<Spawner>(ConstructionKey{}, root, settings, *active);
}

void Spawner::init(std::shared_ptr<SpawnerFacade> facade) {
    facade_ = std::move(facade);
}

std::expected<void, StarException> Spawner::uninit() {
    for (auto it = spawnedEntities_.begin(); it != spawnedEntities_.end();) {
        if (auto entity = it->second.lock(); entity && entity == facade_->get_entity(it->first)) {
            if (auto despawned = facade_->despawn_entity(it->first); !despawned)
                return despawned;
        }
        it = spawnedEntities_.erase(it);
    }
    activeSpawnCells_.clear();
    pendingSpawnCells_.clear();
    spawnCandidates_ = {};
    debugSpawnInfo_.clear();
    facade_.reset();
    return {};
}

bool Spawner::active() const {
    return active_;
}

void Spawner::set_active(bool active) {
    active_ = active;
}

std::expected<void, StarException> Spawner::activate_region(RectF region) {
    return visit_region_(region, false);
}

std::expected<void, StarException> Spawner::activate_empty_region(RectF region) {
    return visit_region_(region, true);
}

std::expected<void, StarException> Spawner::visit_region_(RectF const& region, bool empty) {
    if (!facade_ || region.is_null())
        return {};
    auto geometry = facade_->geometry();
    auto width = static_cast<float>(geometry.width());
    if (!is_finite(region.x_min()) || !is_finite(region.x_max()))
        return std::unexpected(StarException("Spawn cell range exceeds tile coordinates"));
    // Spawn padding can span multiple laps of a small world. Visit each
    // column once, including when a full lap starts inside a spawn cell.
    auto ranges = geometry.split_rect(width > 0 && region.width() >= width
                                          ? RectF(0, region.y_min(), width, region.y_max())
                                          : region);
    if (!ranges)
        return std::unexpected(std::move(ranges.error()));
    auto const size = settings_.spawnCellSize;
    auto const scale = 1.0f / size;
    for (auto const& range : *ranges) {
        auto scaled = range.scaled(scale);
        for (unsigned axis = 0; axis < 2; ++axis) {
            auto lo = scaled.min()[axis];
            auto hi = scaled.max()[axis];
            if (!is_finite(lo) || !is_finite(hi) || lo < -0x1p31f || hi >= 0x1p31f)
                return std::unexpected(StarException("Spawn cell range exceeds tile coordinates"));
        }
        auto indexes = RectI::integral(scaled);
        for (unsigned axis = 0; axis < 2; ++axis) {
            if (!std::in_range<int>(std::int64_t(indexes.min()[axis]) * size) ||
                !std::in_range<int>(std::int64_t(indexes.max()[axis]) * size))
                return std::unexpected(StarException("Spawn cell extent exceeds tile coordinates"));
        }
        for (int x = indexes.x_min(); x < indexes.x_max(); ++x) {
            for (int y = indexes.y_min(); y < indexes.y_max(); ++y) {
                Vec2I const cell{x, y};
                if (empty) {
                    activeSpawnCells_[cell] = settings_.spawnCellLifetime;
                    if (!pendingSpawnCells_.empty())
                        pendingSpawnCells_.erase(cell);
                    continue;
                }
                auto ready = facade_->signal_region(cell_region_(cell));
                if (!ready)
                    return std::unexpected(std::move(ready.error()));
                if (!*ready)
                    continue;
                auto [lease, fresh] =
                    activeSpawnCells_.try_emplace(cell, settings_.spawnCellLifetime);
                lease->second = settings_.spawnCellLifetime;
                if (active_ &&
                    (fresh || (!pendingSpawnCells_.empty() && pendingSpawnCells_.contains(cell)))) {
                    if (auto spawned = spawn_in_cell_(cell); !spawned)
                        return spawned;
                }
            }
        }
    }
    return {};
}

std::expected<void, StarException> Spawner::update(float dt, std::span<Window const> windows) {
    if (!facade_)
        return {};
    float const border = settings_.windowActivationBorder;
    for (auto const& [window, velocity] : windows) {
        if (window == RectF())
            continue;

        // Once half a second of travel exceeds the spawn border, taper the
        // sides and rear. Keep the whole view and the projected leading edge.
        auto region = window.padded(border);
        // Disabled spawning still marks the full border as visited. Narrowing
        // it would let monsters appear there when spawning is switched back on.
        auto const speed = active_ ? vmag(velocity) : 0.f;
        if (border > 0 && std::isfinite(speed) && speed * 0.5f > border) {
            auto const margin = std::max(0.f, 2 * border - speed * 0.5f);
            auto const lead = velocity * (border / speed);
            for (unsigned axis = 0; axis < 2; ++axis) {
                region.min()[axis] = window.min()[axis] - std::max(margin, -lead[axis]);
                region.max()[axis] = window.max()[axis] + std::max(margin, lead[axis]);
            }
        }
        if (auto activated = activate_region(region); !activated)
            return activated;
    }
    for (auto it = activeSpawnCells_.begin(); it != activeSpawnCells_.end();) {
        if ((it->second -= dt) < 0.0f) {
            if (!pendingSpawnCells_.empty())
                pendingSpawnCells_.erase(it->first);
            if (settings_.debug)
                debugSpawnInfo_.erase(it->first);
            it = activeSpawnCells_.erase(it);
        } else
            ++it;
    }
    for (auto it = spawnedEntities_.begin(); it != spawnedEntities_.end();) {
        auto entity = it->second.lock();
        if (entity && entity == facade_->get_entity(it->first)) {
            if (activeSpawnCells_.contains(
                    Vec2I::floor(entity->position() / settings_.spawnCellSize))) {
                ++it;
                continue;
            }
            if (auto despawned = facade_->despawn_entity(it->first); !despawned)
                return despawned;
        }
        it = spawnedEntities_.erase(it);
    }
    if (active_ && settings_.debug)
        return debug_show_spawn_cells_(windows);
    return {};
}

RectF Spawner::cell_region_(Vec2I const& cellIndex) const {
    auto size = settings_.spawnCellSize;
    return RectF::with_size(Vec2F(cellIndex) * size, Vec2F::filled(size));
}

std::expected<std::optional<SpawnParameters>, StarException>
Spawner::spawn_parameters_for_cell_(Vec2I const& cellIndex) const {
    std::uint64_t emptyCount = 0;
    std::uint64_t nearSurfaceCount = 0;
    std::uint64_t nearCeilingCount = 0;
    std::uint64_t airCount = 0;
    std::uint64_t liquidCount = 0;
    std::uint64_t exposedCount = 0;

    std::int64_t const cellSize = settings_.spawnCellSize;
    std::int64_t const xMin = cellIndex[0] * cellSize;
    std::int64_t const yMin = cellIndex[1] * cellSize;
    std::int64_t const xMax = xMin + cellSize;
    std::int64_t const yMax = yMin + cellSize;
    constexpr auto TILE_MIN = std::numeric_limits<int>::min();
    constexpr auto TILE_MAX = std::numeric_limits<int>::max();
    if (xMin < TILE_MIN || yMin < TILE_MIN || xMax > TILE_MAX || yMax > TILE_MAX)
        return std::unexpected(
            StarException("spawnCellSize places a spawn cell outside the tile coordinate range"));

    SmallVector<CollisionKind, 16> fromCellBottom;
    SmallVector<CollisionKind, 16> belowCell;
    for (int x = static_cast<int>(xMin); x < xMax; ++x) {
        fromCellBottom.clear();
        belowCell.clear();
        auto collisionAt = [&](std::int64_t y) -> std::expected<CollisionKind, StarException> {
            // The scan extends by one row at a time in each direction from y_min.
            // Cache only rows actually reached; a short-circuited probe must not read tiles.
            bool const below = y < yMin;
            auto& column = below ? belowCell : fromCellBottom;
            auto const offset = below ? yMin - y - 1 : y - yMin;
            if (offset < static_cast<std::int64_t>(column.size()))
                return column[static_cast<std::size_t>(offset)];

            // SpawnerFacade's world adapter applies its existing y + 1 offset.
            if (y < TILE_MIN)
                return std::unexpected(StarException(
                    "spawnCellNearSurfaceDistance probes outside the tile coordinate range"));
            if (y >= TILE_MAX)
                return std::unexpected(StarException(
                    "spawnCellNearCeilingDistance probes outside the tile coordinate range"));
            auto collision = facade_->collision({x, static_cast<int>(y)});
            if (collision)
                column.push_back(*collision);
            return collision;
        };
        for (int y = static_cast<int>(yMin); y < yMax; ++y) {
            auto collision = collisionAt(y);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (*collision != CollisionKind::None)
                continue;

            ++emptyCount;
            if (facade_->liquid_level({x, y}).level > settings_.minimumLiquidLevel)
                ++liquidCount;
            auto backgroundEmpty = facade_->is_background_empty({x, y});
            if (!backgroundEmpty)
                return std::unexpected(std::move(backgroundEmpty.error()));
            if (*backgroundEmpty)
                ++exposedCount;

            // Ground wins over ceilings, and platforms count only as ground.
            bool nearSurface = false;
            for (std::int64_t distance = 1; distance <= settings_.spawnCellNearSurfaceDistance;
                 ++distance) {
                auto ground = collisionAt(y - distance);
                if (!ground)
                    return std::unexpected(std::move(ground.error()));
                if (BLOCK_COLLISION_SET.contains(*ground) || *ground == CollisionKind::Platform) {
                    nearSurface = true;
                    break;
                }
            }
            if (nearSurface) {
                ++nearSurfaceCount;
                continue;
            }

            bool nearCeiling = false;
            for (std::int64_t distance = 1; distance <= settings_.spawnCellNearCeilingDistance;
                 ++distance) {
                auto ceiling = collisionAt(y + distance);
                if (!ceiling)
                    return std::unexpected(std::move(ceiling.error()));
                if (BLOCK_COLLISION_SET.contains(*ceiling)) {
                    nearCeiling = true;
                    break;
                }
            }
            if (nearCeiling)
                ++nearCeilingCount;
            else
                ++airCount;
        }
    }

    using Area = SpawnParameters::Area;
    SpawnParameters::AreaMask spawnAreas;
    if (liquidCount > settings_.spawnCellMinimumLiquidTiles)
        spawnAreas.insert(Area::Liquid);
    if (nearSurfaceCount > settings_.spawnCellMinimumNearSurfaceTiles)
        spawnAreas.insert(Area::Surface);
    if (nearCeilingCount > settings_.spawnCellMinimumNearCeilingTiles)
        spawnAreas.insert(Area::Ceiling);
    if (airCount > settings_.spawnCellMinimumAirTiles)
        spawnAreas.insert(Area::Air);
    if (emptyCount < settings_.spawnCellMinimumEmptyTiles)
        spawnAreas.insert(Area::Solid);

    if (spawnAreas.empty())
        return std::nullopt;

    auto const spawnRegion = exposedCount >= settings_.spawnCellMinimumExposedTiles
                                 ? SpawnParameters::Region::Exposed
                                 : SpawnParameters::Region::Enclosed;
    auto const spawnTime = facade_->day_level() >= settings_.minimumDayLevel
                               ? SpawnParameters::Time::Day
                               : SpawnParameters::Time::Night;
    return SpawnParameters(spawnAreas, spawnRegion, spawnTime);
}

namespace {

bool spawn_tile_coordinate(float coordinate, int lowerBound, int upperBound) {
    return static_cast<double>(coordinate) >= lowerBound &&
           static_cast<double>(coordinate) <= upperBound;
}

bool spawn_tile_bounds(RectF const& bounds, int margin = 0) {
    int const lowerBound = std::numeric_limits<int>::min() + margin;
    int const upperBound = std::numeric_limits<int>::max() - margin;
    return spawn_tile_coordinate(bounds.x_min(), lowerBound, upperBound) &&
           spawn_tile_coordinate(bounds.y_min(), lowerBound, upperBound) &&
           spawn_tile_coordinate(bounds.x_max(), lowerBound, upperBound) &&
           spawn_tile_coordinate(bounds.y_max(), lowerBound, upperBound);
}

// Bound the position scratch (~8 MiB) before allocating it or shuffling.
constexpr std::size_t MAX_SPAWN_CANDIDATES = 1'048'576;

std::expected<std::size_t, StarException> spawn_axis_size(float first, float last, float step,
                                                          std::size_t limit) {
    std::size_t count = 0;
    for (float coordinate = first; coordinate <= last; ++count) {
        if (count == limit)
            return std::unexpected(
                StarException("spawnCheckResolution produces too many candidates in a spawn cell"));
        float const next = coordinate + step;
        if (!(next > coordinate))
            return std::unexpected(StarException(
                "spawnCheckResolution is too small to advance across the spawn cell"));
        coordinate = next;
    }
    return count;
}

}  // namespace

std::expected<std::optional<Vec2F>, StarException>
Spawner::adjust_spawn_region_(RectF const& spawnRegion, RectF const& boundBox,
                              SpawnParameters const& spawnParameters, List<Vec2F>& tryPositions,
                              std::size_t& tryPositionIndex) const {
    if (tryPositions.empty()) {
        auto const finite =
            classify_finite(spawnRegion.x_min(), spawnRegion.y_min(), spawnRegion.x_max(),
                            spawnRegion.y_max(), boundBox.x_min(), boundBox.y_min(),
                            boundBox.x_max(), boundBox.y_max());
        if (!std::ranges::all_of(finite, std::identity{}) || !spawn_tile_bounds(spawnRegion) ||
            spawnRegion.x_min() >= spawnRegion.x_max() ||
            spawnRegion.y_min() >= spawnRegion.y_max())
            return std::unexpected(
                StarException("Spawn region or monster bounding box is not representable"));

        float const step = settings_.spawnCheckResolution;
        auto const limit = std::min(MAX_SPAWN_CANDIDATES, tryPositions.max_size());
        auto width = spawn_axis_size(spawnRegion.x_min(), spawnRegion.x_max(), step, limit);
        if (!width)
            return std::unexpected(std::move(width.error()));
        auto height =
            spawn_axis_size(spawnRegion.y_min(), spawnRegion.y_max(), step, limit / *width);
        if (!height)
            return std::unexpected(std::move(height.error()));

        tryPositions.reserve(*width * *height);
        // Preserve inclusive, repeated float steps and x-major order before shuffling.
        float x = spawnRegion.x_min();
        float y = spawnRegion.y_min();
        for (std::size_t row = 0; row < *height; ++row, y += step)
            tryPositions.emplace_back(x, y);
        for (std::size_t column = 1; column < *width; ++column) {
            x += step;
            for (std::size_t row = 0; row < *height; ++row)
                tryPositions.emplace_back(x, tryPositions[row][1]);
        }
        root_.random().shuffle(tryPositions);
    }

    using Area = SpawnParameters::Area;
    auto checkPosition = [&](Vec2F const& position) -> std::expected<bool, StarException> {
        RectF const region = boundBox.translated(position);
        // The world collision scan pads the integral bounds by another tile.
        if (!spawn_tile_bounds(region, 1))
            return std::unexpected(
                StarException("Monster spawn bounds are outside the tile coordinate range"));

        auto free = facade_->is_free_space(region);
        if (!free)
            return free;
        if (!*free && !spawnParameters.areas.contains(Area::Solid))
            return false;

        Vec2F center;
        bool liquid = false;
        if (*free) {
            center = region.center();
            liquid =
                facade_->liquid_level(Vec2I::floor(center)).level >= settings_.minimumLiquidLevel;
            if (liquid && !spawnParameters.areas.contains(Area::Liquid))
                return false;
        }

        // Solid and liquid matches must pass the same padded prohibition as dry ones.
        auto const padded = region.padded(settings_.spawnProhibitedCheckPadding);
        if (!spawn_tile_bounds(padded))
            return std::unexpected(StarException(
                "spawnProhibitedCheckPadding puts spawn bounds outside the tile coordinate range"));
        auto prohibited = facade_->spawning_prohibited(padded);
        if (!prohibited)
            return prohibited;
        if (*prohibited)
            return false;
        if (!*free || liquid || spawnParameters.areas.contains(Area::Air))
            return true;

        auto boundaryMatches = [&](float startY, int limit,
                                   bool surface) -> std::expected<bool, StarException> {
            int const x = static_cast<int>(std::floor(center[0]));
            for (std::int64_t distance = 0; distance <= limit; ++distance) {
                float const shift = static_cast<float>(distance);
                float const y = surface ? startY - shift : startY + shift;
                if (!spawn_tile_coordinate(y, std::numeric_limits<int>::min(),
                                           std::numeric_limits<int>::max() - 1))
                    return std::unexpected(StarException(
                        surface
                            ? "spawnSurfaceCheckDistance probes outside the tile coordinate range"
                            : "spawnCeilingCheckDistance probes outside the tile coordinate "
                              "range"));
                auto collision = facade_->collision({x, static_cast<int>(std::floor(y))});
                if (!collision)
                    return std::unexpected(std::move(collision.error()));
                if (BLOCK_COLLISION_SET.contains(*collision) ||
                    (surface && *collision == CollisionKind::Platform))
                    return true;
            }
            return false;
        };
        if (spawnParameters.areas.contains(Area::Surface)) {
            auto surface =
                boundaryMatches(region.y_min(), settings_.spawnSurfaceCheckDistance, true);
            if (!surface || *surface)
                return surface;
        }
        if (spawnParameters.areas.contains(Area::Ceiling))
            return boundaryMatches(region.y_max(), settings_.spawnCeilingCheckDistance, false);
        return false;
    };

    for (; tryPositionIndex < tryPositions.size(); ++tryPositionIndex) {
        auto const& position = tryPositions[tryPositionIndex];
        auto valid = checkPosition(position);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (*valid)
            return position;
    }

    return std::nullopt;
}

std::expected<void, StarException> Spawner::spawn_in_cell_(Vec2I const& cell) {
    // Keep progress local during callbacks, and allocate a checkpoint only on failure.
    auto pending = pendingSpawnCells_.try_extract_value(cell);
    SpawnCellProgress initialProgress;
    auto& progress = pending ? **pending : initialProgress;
    auto resumed = resume_spawn_in_cell_(cell, progress);
    if (!resumed) {
        if (!pending)
            pending.emplace(std::make_unique<SpawnCellProgress>(std::move(initialProgress)));
        pendingSpawnCells_.try_emplace(cell, std::move(*pending));
    }
    return resumed;
}

std::expected<void, StarException> Spawner::resume_spawn_in_cell_(Vec2I const& cell,
                                                                  SpawnCellProgress& progress) {
    if (!progress.parameters) {
        auto parameters = spawn_parameters_for_cell_(cell);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        if (!*parameters)
            return {};
        progress.parameters = std::move(**parameters);
        if (settings_.debug)
            debugSpawnInfo_[cell] = SpawnCellDebugInfo{*progress.parameters, 0, 0};
    }
    auto monsters = root_.content().get<MonsterDatabase>();
    if (!monsters)
        return std::unexpected(std::move(monsters.error()));
    if (!progress.types) {
        auto types = root_.content().get<SpawnTypeDatabase>();
        if (!types)
            return std::unexpected(std::move(types.error()));
        progress.types = std::move(*types);
    }

    RectF region = cell_region_(cell);
    if (!progress.profile) {
        auto profile = facade_->spawn_profile(region.center());
        if (!profile)
            return std::unexpected(std::move(profile.error()));
        if (!*profile)
            return {};
        progress.profile = std::move(*profile);
        progress.nextType = progress.profile->spawnTypes.begin();
    }

    auto completeMember = [&progress] {
        progress.monsterType.reset();
        progress.variant.reset();
        progress.position.reset();
        progress.level.reset();
        progress.landingProfile.reset();
        progress.placementStarted = false;
        --*progress.membersRemaining;
    };

    auto report = [&](std::string_view context,
                      StarException const& error) -> std::expected<void, StarException> {
        auto logged = root_.logger().warn_exception(context, ExceptionDiagnostic(error));
        if (!logged)
            return std::unexpected(error.with_related(logged.error(), "Logging spawn failure"));
        return {};
    };
    auto& random = root_.random();
    auto endType = progress.profile->spawnTypes.end();
    while (progress.nextType != endType) {
        auto result = progress.types->spawn_type(*progress.nextType);
        if (!result) {
            if (!recoverable_content_error<SpawnTypeDatabaseException>(result.error()))
                return std::unexpected(std::move(result.error()));
            if (auto logged =
                    report(Star::format("Spawner: skipping spawn type '{}' in cell ({}, {})",
                                        *progress.nextType, cell[0], cell[1]),
                           result.error());
                !logged)
                return logged;
            ++progress.nextType;
            continue;
        }
        auto const& type = result->get();
        if (!progress.groupSeed) {
            if (!type.spawnParameters.compatible(*progress.parameters) ||
                !(random.uniform_float() < type.spawnChance)) {
                ++progress.nextType;
                continue;
            }
            progress.groupSeed = static_random_u64(type.seedMix, facade_->spawn_seed());
        }
        if (!progress.membersRemaining) {
            auto groupSize = random.uniform_int(type.groupSize[0], type.groupSize[1]);
            if (!groupSize)
                return std::unexpected(std::move(groupSize.error()));
            progress.membersRemaining = static_cast<int>(*groupSize);
        }

        enum class Stage { Variant, Creation };
        auto skipMonster = [&](StarException error,
                               Stage stage) -> std::expected<void, StarException> {
            if (!recoverable_actor_content_error(error))
                return std::unexpected(std::move(error));
            if (auto logged =
                    report(Star::format("Spawner: skipping monster '{}' for spawn type '{}' in "
                                        "cell ({}, {}) "
                                        "({})",
                                        progress.monsterType->get(), *progress.nextType, cell[0],
                                        cell[1], stage == Stage::Variant ? "variant" : "creation"),
                           error);
                !logged)
                return logged;

            // Only the variant has identical inputs throughout the group. Creation merges
            // the landing biome's parameters, which may be valid at the very next position.
            auto name = *progress.monsterType;
            completeMember();
            if (stage == Stage::Variant) {
                if (std::holds_alternative<String>(type.monsterType))
                    progress.membersRemaining = 0;
                else
                    progress.invalidVariants.push_back(name);
            }
            return {};
        };

        while (*progress.membersRemaining > 0) {
            if (!progress.monsterType) {
                if (std::holds_alternative<WeightedPool<String>>(type.monsterType)) {
                    auto const& pool = std::get<WeightedPool<String>>(type.monsterType);
                    progress.monsterType =
                        std::cref(pool.items()[pool.select_index(random)].second);
                    // Consume the original weighted draw; never reroll a rejected member.
                    if (std::ranges::any_of(progress.invalidVariants, [&](String const& name) {
                            return name == progress.monsterType->get();
                        })) {
                        completeMember();
                        continue;
                    }
                } else {
                    progress.monsterType = std::cref(std::get<String>(type.monsterType));
                }
            }
            if (!progress.variant) {
                auto variant =
                    (*monsters)->monster_variant(progress.monsterType->get(), *progress.groupSeed,
                                                 type.monsterParameters);
                if (!variant) {
                    if (auto skipped = skipMonster(std::move(variant.error()), Stage::Variant);
                        !skipped)
                        return skipped;
                    continue;
                }
                progress.variant.emplace(std::move(*variant));
            }
            if (!progress.position) {
                auto const& standingPoly = progress.variant->movementSettings.standingPoly;
                if (!standingPoly || standingPoly->empty()) {
                    if (auto skipped =
                            skipMonster(MonsterException("Monster has no standing polygon"),
                                        Stage::Variant);
                        !skipped)
                        return skipped;
                    continue;
                }
                if (!progress.placementStarted) {
                    if (settings_.debug)
                        ++debugSpawnInfo_[cell].spawnAttempts;
                    progress.placementStarted = true;
                }

                bool resumingPlacement = !progress.tryPositions.empty();
                auto& candidates = resumingPlacement ? progress.tryPositions : spawnCandidates_;
                auto position =
                    adjust_spawn_region_(region, standingPoly->bounding_box(), type.spawnParameters,
                                         candidates, progress.tryPositionIndex);
                if (!position) {
                    if (!resumingPlacement && !candidates.empty())
                        std::swap(progress.tryPositions, spawnCandidates_);
                    return std::unexpected(std::move(position.error()));
                }
                candidates.clear();
                if (resumingPlacement && candidates.capacity() > spawnCandidates_.capacity())
                    std::swap(progress.tryPositions, spawnCandidates_);
                progress.tryPositionIndex = 0;
                if (!*position) {
                    completeMember();
                    continue;
                }
                progress.position = **position;
            }
            if (!progress.level) {
                auto threat = facade_->threat_level();
                if (!threat)
                    return std::unexpected(std::move(threat.error()));
                auto const& adjustmentRange = facade_->day_level() >= settings_.minimumDayLevel
                                                  ? type.dayLevelAdjustment
                                                  : type.nightLevelAdjustment;
                auto adjustment = random.uniform_float(adjustmentRange[0], adjustmentRange[1]);
                if (!adjustment)
                    return std::unexpected(std::move(adjustment.error()));
                progress.level = *threat + *adjustment;
            }
            if (!progress.landingProfile) {
                auto profile = facade_->spawn_profile(*progress.position);
                if (!profile)
                    return std::unexpected(std::move(profile.error()));
                progress.landingProfile.emplace(std::move(*profile));
            }

            auto const& landingProfile = *progress.landingProfile;
            auto entity =
                (*monsters)->create_monster(std::move(*progress.variant), *progress.level,
                                            landingProfile && !progress.variantHasLandingParameters
                                                ? landingProfile->monsterParameters
                                                : Json{});
            progress.variant.reset();
            progress.variantHasLandingParameters = false;
            if (!entity) {
                if (auto skipped = skipMonster(std::move(entity.error()), Stage::Creation);
                    !skipped)
                    return skipped;
                continue;
            }
            (*entity)->set_position(*progress.position);
            (*entity)->set_keep_alive(true);

            auto published = facade_->spawn_entity(*entity);
            auto id = published ? *published : (*entity)->entity_id();
            if (!published && (id == NULL_ENTITY_ID || facade_->get_entity(id) != *entity)) {
                // Registration may have run init and rollback callbacks. Rebuild rather than
                // re-init that object, but retain its finalized variant without another cache draw.
                progress.variant.emplace((*entity)->monster_variant());
                progress.variantHasLandingParameters = true;
                return std::unexpected(std::move(published.error()));
            }
            if (id != NULL_ENTITY_ID) {
                spawnedEntities_[id] = *entity;
                if (settings_.debug)
                    ++debugSpawnInfo_[cell].spawns;
            }
            completeMember();
            if (!published)
                return std::unexpected(std::move(published.error()));
        }
        progress.groupSeed.reset();
        progress.membersRemaining.reset();
        progress.invalidVariants.clear();
        ++progress.nextType;
    }
    return {};
}

std::expected<void, StarException>
Spawner::debug_show_spawn_cells_(std::span<Window const> windows) {
    auto geometry = facade_->geometry();
    auto visible = [&](RectF const& region) -> std::expected<bool, StarException> {
        for (auto const& window : windows) {
            auto intersects = geometry.rect_intersects_rect(window.bounds, region);
            if (!intersects)
                return intersects;
            if (*intersects)
                return true;
        }
        return false;
    };
    for (auto const& [cell, info] : debugSpawnInfo_) {
        RectF region = cell_region_(cell);
        auto isVisible = visible(region);
        if (!isVisible)
            return std::unexpected(std::move(isVisible.error()));
        if (*isVisible) {
            auto& logger = root_.spatial_logger();
            logger.log_poly("world", PolyF(region), {128, 0, 0, 255});
            String areas("Areas: ");
            bool firstArea = true;
            for (auto const& [area, name] : SpawnParameters::AREA_NAMES) {
                if (!info.spawnParameters.areas.contains(area))
                    continue;
                if (!firstArea)
                    areas += ", ";
                areas += name.substr(0, 3);
                firstArea = false;
            }
            logger.log_text("world", std::move(areas), region.min() + Vec2F(0.5, 2.5),
                            {255, 255, 255, 255});
            auto regionName = enum_name<SpawnParameters::REGION_NAMES>(info.spawnParameters.region);
            if (!regionName)
                return std::unexpected(std::move(regionName.error()));
            logger.log_text("world", Star::format("Region: {}", *regionName),
                            region.min() + Vec2F(0.5, 1.5), {255, 255, 255, 255});
            auto timeName = enum_name<SpawnParameters::TIME_NAMES>(info.spawnParameters.time);
            if (!timeName)
                return std::unexpected(std::move(timeName.error()));
            logger.log_text("world", Star::format("Time: {}", *timeName),
                            region.min() + Vec2F(0.5, 0.5), {255, 255, 255, 255});
            if (info.spawnAttempts > 0)
                logger.log_text("world",
                                Star::format("Spawns: {} / {}", info.spawns, info.spawnAttempts),
                                region.min() + Vec2F(0.5, 3.5),
                                (info.spawnAttempts > info.spawns)
                                    ? Color::PALETTE_RED.to_rgba()
                                    : Color::PALETTE_GREEN.to_rgba());
        }
    }
    return {};
}

}  // namespace Star
