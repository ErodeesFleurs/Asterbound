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

import star.static_random;
import star.algorithm;
namespace Star {

// Only failed cells retain this state between calls. References into a spawn
// type or its profile remain valid because the corresponding owners are pinned.
struct Spawner::SpawnCellProgress {
    std::optional<SpawnParameters> parameters;
    std::shared_ptr<SpawnTypeDatabase const> types;
    std::shared_ptr<SpawnProfile const> profile;
    StringSet::const_iterator next_type{};
    std::optional<std::uint64_t> group_seed;
    std::optional<int> members_remaining;
    std::optional<std::reference_wrapper<String const>> monster_type;
    std::optional<MonsterVariant> variant;
    bool variant_has_landing_parameters = false;
    bool placement_started = false;
    List<Vec2F> try_positions;
    std::size_t try_position_index = 0;
    std::optional<Vec2F> position;
    std::optional<float> level;
    std::optional<std::shared_ptr<SpawnProfile const>> landing_profile;
};

Spawner::Spawner(ConstructionKey, Root& root, SpawnerSettings settings, bool active)
    : m_root(root),
      m_settings(settings),
      m_active(active) {}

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
             Count>{{"spawnCellSize", settings.spawn_cell_size},
                    {"spawnCellMinimumEmptyTiles", settings.spawn_cell_minimum_empty_tiles},
                    {"spawnCellMinimumLiquidTiles", settings.spawn_cell_minimum_liquid_tiles},
                    {"spawnCellMinimumNearSurfaceTiles",
                     settings.spawn_cell_minimum_near_surface_tiles},
                    {"spawnCellMinimumNearCeilingTiles",
                     settings.spawn_cell_minimum_near_ceiling_tiles},
                    {"spawnCellMinimumAirTiles", settings.spawn_cell_minimum_air_tiles},
                    {"spawnCellMinimumExposedTiles", settings.spawn_cell_minimum_exposed_tiles},
                    {"spawnCellNearSurfaceDistance", settings.spawn_cell_near_surface_distance},
                    {"spawnCellNearCeilingDistance", settings.spawn_cell_near_ceiling_distance},
                    {"windowActivationBorder", settings.window_activation_border}}) {
        auto value = config->get_uint(String(key));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!std::in_range<unsigned>(*value))
            return std::unexpected(
                StarException::format("/spawning.config: {} exceeds unsigned range", key));
        target.get() = static_cast<unsigned>(*value);
    }
    if (!settings.spawn_cell_size || !std::in_range<int>(settings.spawn_cell_size))
        return std::unexpected(
            StarException("/spawning.config: spawnCellSize must be a positive tile distance"));

    using Distance = std::pair<std::string_view, std::reference_wrapper<int>>;
    for (auto const& [key, target] :
         std::initializer_list<Distance>{{"spawnSurfaceCheckDistance",
                                          settings.spawn_surface_check_distance},
                                         {"spawnCeilingCheckDistance",
                                          settings.spawn_ceiling_check_distance}}) {
        auto value = config->get_int(String(key));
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
         std::initializer_list<Scalar>{{"minimumDayLevel", settings.minimum_day_level},
                                       {"minimumLiquidLevel", settings.minimum_liquid_level},
                                       {"spawnCheckResolution", settings.spawn_check_resolution},
                                       {"spawnProhibitedCheckPadding",
                                        settings.spawn_prohibited_check_padding},
                                       {"spawnCellLifetime", settings.spawn_cell_lifetime}}) {
        auto value = config->get_double(String(key));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!is_finite(*value) || std::abs(*value) > std::numeric_limits<float>::max())
            return std::unexpected(
                StarException::format("/spawning.config: {} is not a finite float", key));
        target.get() = static_cast<float>(*value);
    }
    if (settings.spawn_check_resolution <= 0)
        return std::unexpected(
            StarException("/spawning.config: spawnCheckResolution must be positive"));
    if (settings.spawn_prohibited_check_padding < 0)
        return std::unexpected(
            StarException("/spawning.config: spawnProhibitedCheckPadding must be nonnegative"));
    if (settings.spawn_cell_lifetime < 0)
        return std::unexpected(
            StarException("/spawning.config: spawnCellLifetime must be nonnegative"));
    auto active = config->get_bool("defaultActive", true);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto debug = config->get_bool("debug", false);
    if (!debug)
        return std::unexpected(std::move(debug.error()));
    settings.debug = *debug;
    return std::make_shared<Spawner>(ConstructionKey{}, root, settings, *active);
}

void Spawner::init(std::shared_ptr<SpawnerFacade> facade) {
    m_facade = std::move(facade);
}

std::expected<void, StarException> Spawner::uninit() {
    for (auto it = m_spawned_entities.begin(); it != m_spawned_entities.end();) {
        if (auto entity = it->second.lock(); entity && entity == m_facade->get_entity(it->first)) {
            auto despawned = m_facade->despawn_entity(it->first);
            if (!despawned)
                return std::unexpected(std::move(despawned.error()));
        }
        it = m_spawned_entities.erase(it);
    }
    m_active_spawn_cells.clear();
    m_pending_spawn_cells.clear();
    m_spawn_candidates = {};
    m_debug_spawn_info.clear();
    m_facade.reset();
    return {};
}

bool Spawner::active() const {
    return m_active;
}

void Spawner::set_active(bool active) {
    m_active = active;
}

std::expected<void, StarException> Spawner::activate_region(RectF region) {
    return visit_region(region, false);
}

std::expected<void, StarException> Spawner::activate_empty_region(RectF region) {
    return visit_region(region, true);
}

std::expected<void, StarException> Spawner::visit_region(RectF const& region, bool empty) {
    if (!m_facade || region.is_null())
        return {};
    auto ranges = m_facade->geometry().split_rect(region);
    if (!ranges)
        return std::unexpected(std::move(ranges.error()));
    auto const size = m_settings.spawn_cell_size;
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
                    m_active_spawn_cells[cell] = m_settings.spawn_cell_lifetime;
                    if (!m_pending_spawn_cells.empty())
                        m_pending_spawn_cells.erase(cell);
                    continue;
                }
                auto ready = m_facade->signal_region(cell_region(cell));
                if (!ready)
                    return std::unexpected(std::move(ready.error()));
                if (!*ready)
                    continue;
                auto [lease, fresh] =
                    m_active_spawn_cells.try_emplace(cell, m_settings.spawn_cell_lifetime);
                lease->second = m_settings.spawn_cell_lifetime;
                if (m_active && (fresh || (!m_pending_spawn_cells.empty() &&
                                           m_pending_spawn_cells.contains(cell)))) {
                    auto spawned = spawn_in_cell(cell);
                    if (!spawned)
                        return std::unexpected(std::move(spawned.error()));
                }
            }
        }
    }
    return {};
}

std::expected<void, StarException> Spawner::update(float dt) {
    if (!m_facade)
        return {};
    auto windows = m_facade->client_windows();
    for (auto const& window : windows) {
        if (window != RectF()) {
            auto activated = activate_region(window.padded(m_settings.window_activation_border));
            if (!activated)
                return std::unexpected(std::move(activated.error()));
        }
    }
    for (auto it = m_active_spawn_cells.begin(); it != m_active_spawn_cells.end();) {
        if ((it->second -= dt) < 0.0f) {
            if (!m_pending_spawn_cells.empty())
                m_pending_spawn_cells.erase(it->first);
            if (m_settings.debug)
                m_debug_spawn_info.erase(it->first);
            it = m_active_spawn_cells.erase(it);
        } else
            ++it;
    }
    for (auto it = m_spawned_entities.begin(); it != m_spawned_entities.end();) {
        auto entity = it->second.lock();
        if (entity && entity == m_facade->get_entity(it->first)) {
            if (m_active_spawn_cells.contains(
                    Vec2I::floor(entity->position() / m_settings.spawn_cell_size))) {
                ++it;
                continue;
            }
            auto despawned = m_facade->despawn_entity(it->first);
            if (!despawned)
                return std::unexpected(std::move(despawned.error()));
        }
        it = m_spawned_entities.erase(it);
    }
    if (m_active && m_settings.debug)
        return debug_show_spawn_cells(windows);
    return {};
}

RectF Spawner::cell_region(Vec2I const& cell_index) const {
    auto size = m_settings.spawn_cell_size;
    return RectF::with_size(Vec2F(cell_index) * size, Vec2F::filled(size));
}

std::expected<std::optional<SpawnParameters>, StarException>
Spawner::spawn_parameters_for_cell(Vec2I const& cell_index) const {
    std::uint64_t empty_count = 0;
    std::uint64_t near_surface_count = 0;
    std::uint64_t near_ceiling_count = 0;
    std::uint64_t air_count = 0;
    std::uint64_t liquid_count = 0;
    std::uint64_t exposed_count = 0;

    std::int64_t const cell_size = m_settings.spawn_cell_size;
    std::int64_t const x_min = cell_index[0] * cell_size;
    std::int64_t const y_min = cell_index[1] * cell_size;
    std::int64_t const x_max = x_min + cell_size;
    std::int64_t const y_max = y_min + cell_size;
    constexpr auto tile_min = std::numeric_limits<int>::min();
    constexpr auto tile_max = std::numeric_limits<int>::max();
    if (x_min < tile_min || y_min < tile_min || x_max > tile_max || y_max > tile_max)
        return std::unexpected(
            StarException("spawnCellSize places a spawn cell outside the tile coordinate range"));

    SmallVector<CollisionKind, 16> from_cell_bottom;
    SmallVector<CollisionKind, 16> below_cell;
    for (int x = static_cast<int>(x_min); x < x_max; ++x) {
        from_cell_bottom.clear();
        below_cell.clear();
        auto collision_at = [&](std::int64_t y) -> std::expected<CollisionKind, StarException> {
            // The scan extends by one row at a time in each direction from y_min.
            // Cache only rows actually reached; a short-circuited probe must not read tiles.
            bool const below = y < y_min;
            auto& column = below ? below_cell : from_cell_bottom;
            auto const offset = below ? y_min - y - 1 : y - y_min;
            if (offset < static_cast<std::int64_t>(column.size()))
                return column[static_cast<std::size_t>(offset)];

            // SpawnerFacade's world adapter applies its existing y + 1 offset.
            if (y < tile_min)
                return std::unexpected(StarException(
                    "spawnCellNearSurfaceDistance probes outside the tile coordinate range"));
            if (y >= tile_max)
                return std::unexpected(StarException(
                    "spawnCellNearCeilingDistance probes outside the tile coordinate range"));
            auto collision = m_facade->collision({x, static_cast<int>(y)});
            if (collision)
                column.push_back(*collision);
            return collision;
        };
        for (int y = static_cast<int>(y_min); y < y_max; ++y) {
            auto collision = collision_at(y);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (*collision != CollisionKind::None)
                continue;

            ++empty_count;
            if (m_facade->liquid_level({x, y}).level > m_settings.minimum_liquid_level)
                ++liquid_count;
            auto background_empty = m_facade->is_background_empty({x, y});
            if (!background_empty)
                return std::unexpected(std::move(background_empty.error()));
            if (*background_empty)
                ++exposed_count;

            // Ground wins over ceilings, and platforms count only as ground.
            bool near_surface = false;
            for (std::int64_t distance = 1; distance <= m_settings.spawn_cell_near_surface_distance;
                 ++distance) {
                auto ground = collision_at(y - distance);
                if (!ground)
                    return std::unexpected(std::move(ground.error()));
                if (BlockCollisionSet.contains(*ground) || *ground == CollisionKind::Platform) {
                    near_surface = true;
                    break;
                }
            }
            if (near_surface) {
                ++near_surface_count;
                continue;
            }

            bool near_ceiling = false;
            for (std::int64_t distance = 1; distance <= m_settings.spawn_cell_near_ceiling_distance;
                 ++distance) {
                auto ceiling = collision_at(y + distance);
                if (!ceiling)
                    return std::unexpected(std::move(ceiling.error()));
                if (BlockCollisionSet.contains(*ceiling)) {
                    near_ceiling = true;
                    break;
                }
            }
            if (near_ceiling)
                ++near_ceiling_count;
            else
                ++air_count;
        }
    }

    using Area = SpawnParameters::Area;
    SpawnParameters::AreaMask spawn_areas;
    if (liquid_count > m_settings.spawn_cell_minimum_liquid_tiles)
        spawn_areas.insert(Area::Liquid);
    if (near_surface_count > m_settings.spawn_cell_minimum_near_surface_tiles)
        spawn_areas.insert(Area::Surface);
    if (near_ceiling_count > m_settings.spawn_cell_minimum_near_ceiling_tiles)
        spawn_areas.insert(Area::Ceiling);
    if (air_count > m_settings.spawn_cell_minimum_air_tiles)
        spawn_areas.insert(Area::Air);
    if (empty_count < m_settings.spawn_cell_minimum_empty_tiles)
        spawn_areas.insert(Area::Solid);

    if (spawn_areas.empty())
        return std::nullopt;

    auto const spawn_region = exposed_count >= m_settings.spawn_cell_minimum_exposed_tiles
                                  ? SpawnParameters::Region::Exposed
                                  : SpawnParameters::Region::Enclosed;
    auto const spawn_time = m_facade->day_level() >= m_settings.minimum_day_level
                                ? SpawnParameters::Time::Day
                                : SpawnParameters::Time::Night;
    return SpawnParameters(spawn_areas, spawn_region, spawn_time);
}

namespace {

bool spawn_tile_coordinate(float coordinate, int lower_bound, int upper_bound) {
    return static_cast<double>(coordinate) >= lower_bound &&
           static_cast<double>(coordinate) <= upper_bound;
}

bool spawn_tile_bounds(RectF const& bounds, int margin = 0) {
    int const lower_bound = std::numeric_limits<int>::min() + margin;
    int const upper_bound = std::numeric_limits<int>::max() - margin;
    return spawn_tile_coordinate(bounds.x_min(), lower_bound, upper_bound) &&
           spawn_tile_coordinate(bounds.y_min(), lower_bound, upper_bound) &&
           spawn_tile_coordinate(bounds.x_max(), lower_bound, upper_bound) &&
           spawn_tile_coordinate(bounds.y_max(), lower_bound, upper_bound);
}

// Bound the position scratch (~8 MiB) before allocating it or shuffling.
constexpr std::size_t max_spawn_candidates = 1'048'576;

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
Spawner::adjust_spawn_region(RectF const& spawn_region, RectF const& bound_box,
                             SpawnParameters const& spawn_parameters, List<Vec2F>& try_positions,
                             std::size_t& try_position_index) const {
    if (try_positions.empty()) {
        auto const finite =
            classify_finite(spawn_region.x_min(), spawn_region.y_min(), spawn_region.x_max(),
                            spawn_region.y_max(), bound_box.x_min(), bound_box.y_min(),
                            bound_box.x_max(), bound_box.y_max());
        if (!std::ranges::all_of(finite, std::identity{}) || !spawn_tile_bounds(spawn_region) ||
            spawn_region.x_min() >= spawn_region.x_max() ||
            spawn_region.y_min() >= spawn_region.y_max())
            return std::unexpected(
                StarException("Spawn region or monster bounding box is not representable"));

        float const step = m_settings.spawn_check_resolution;
        auto const limit = std::min(max_spawn_candidates, try_positions.max_size());
        auto width = spawn_axis_size(spawn_region.x_min(), spawn_region.x_max(), step, limit);
        if (!width)
            return std::unexpected(std::move(width.error()));
        auto height =
            spawn_axis_size(spawn_region.y_min(), spawn_region.y_max(), step, limit / *width);
        if (!height)
            return std::unexpected(std::move(height.error()));

        try_positions.reserve(*width * *height);
        // Preserve inclusive, repeated float steps and x-major order before shuffling.
        float x = spawn_region.x_min();
        float y = spawn_region.y_min();
        for (std::size_t row = 0; row < *height; ++row, y += step)
            try_positions.emplace_back(x, y);
        for (std::size_t column = 1; column < *width; ++column) {
            x += step;
            for (std::size_t row = 0; row < *height; ++row)
                try_positions.emplace_back(x, try_positions[row][1]);
        }
        m_root.random().shuffle(try_positions);
    }

    using Area = SpawnParameters::Area;
    auto check_position = [&](Vec2F const& position) -> std::expected<bool, StarException> {
        RectF const region = bound_box.translated(position);
        // The world collision scan pads the integral bounds by another tile.
        if (!spawn_tile_bounds(region, 1))
            return std::unexpected(
                StarException("Monster spawn bounds are outside the tile coordinate range"));

        auto free = m_facade->is_free_space(region);
        if (!free)
            return std::unexpected(std::move(free.error()));
        if (!*free && !spawn_parameters.areas.contains(Area::Solid))
            return false;

        Vec2F center;
        bool liquid = false;
        if (*free) {
            center = region.center();
            liquid = m_facade->liquid_level(Vec2I::floor(center)).level >=
                     m_settings.minimum_liquid_level;
            if (liquid && !spawn_parameters.areas.contains(Area::Liquid))
                return false;
        }

        // Solid and liquid matches must pass the same padded prohibition as dry ones.
        auto const padded = region.padded(m_settings.spawn_prohibited_check_padding);
        if (!spawn_tile_bounds(padded))
            return std::unexpected(StarException(
                "spawnProhibitedCheckPadding puts spawn bounds outside the tile coordinate range"));
        auto prohibited = m_facade->spawning_prohibited(padded);
        if (!prohibited)
            return std::unexpected(std::move(prohibited.error()));
        if (*prohibited)
            return false;
        if (!*free || liquid || spawn_parameters.areas.contains(Area::Air))
            return true;

        auto boundary_matches = [&](float start_y, int limit,
                                    bool surface) -> std::expected<bool, StarException> {
            int const x = static_cast<int>(std::floor(center[0]));
            for (std::int64_t distance = 0; distance <= limit; ++distance) {
                float const shift = static_cast<float>(distance);
                float const y = surface ? start_y - shift : start_y + shift;
                if (!spawn_tile_coordinate(y, std::numeric_limits<int>::min(),
                                           std::numeric_limits<int>::max() - 1))
                    return std::unexpected(StarException(
                        surface
                            ? "spawnSurfaceCheckDistance probes outside the tile coordinate range"
                            : "spawnCeilingCheckDistance probes outside the tile coordinate "
                              "range"));
                auto collision = m_facade->collision({x, static_cast<int>(std::floor(y))});
                if (!collision)
                    return std::unexpected(std::move(collision.error()));
                if (BlockCollisionSet.contains(*collision) ||
                    (surface && *collision == CollisionKind::Platform))
                    return true;
            }
            return false;
        };
        if (spawn_parameters.areas.contains(Area::Surface)) {
            auto surface =
                boundary_matches(region.y_min(), m_settings.spawn_surface_check_distance, true);
            if (!surface || *surface)
                return surface;
        }
        if (spawn_parameters.areas.contains(Area::Ceiling))
            return boundary_matches(region.y_max(), m_settings.spawn_ceiling_check_distance, false);
        return false;
    };

    for (; try_position_index < try_positions.size(); ++try_position_index) {
        auto const& position = try_positions[try_position_index];
        auto valid = check_position(position);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (*valid)
            return position;
    }

    return std::nullopt;
}

std::expected<void, StarException> Spawner::spawn_in_cell(Vec2I const& cell) {
    // Keep progress local during callbacks, and allocate a checkpoint only on failure.
    auto pending = m_pending_spawn_cells.try_extract_value(cell);
    SpawnCellProgress initial_progress;
    auto& progress = pending ? **pending : initial_progress;
    auto resumed = resume_spawn_in_cell(cell, progress);
    if (!resumed) {
        if (!pending)
            pending.emplace(std::make_unique<SpawnCellProgress>(std::move(initial_progress)));
        m_pending_spawn_cells.try_emplace(cell, std::move(*pending));
    }
    return resumed;
}

std::expected<void, StarException> Spawner::resume_spawn_in_cell(Vec2I const& cell,
                                                                 SpawnCellProgress& progress) {
    if (!progress.parameters) {
        auto parameters = spawn_parameters_for_cell(cell);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        if (!*parameters)
            return {};
        progress.parameters = std::move(**parameters);
        if (m_settings.debug)
            m_debug_spawn_info[cell] = SpawnCellDebugInfo{*progress.parameters, 0, 0};
    }
    auto monsters = m_root.monster_database();
    if (!monsters)
        return std::unexpected(std::move(monsters.error()));
    if (!progress.types) {
        auto types = m_root.spawn_type_database();
        if (!types)
            return std::unexpected(std::move(types.error()));
        progress.types = std::move(*types);
    }

    RectF region = cell_region(cell);
    if (!progress.profile) {
        auto profile = m_facade->spawn_profile(region.center());
        if (!profile)
            return std::unexpected(std::move(profile.error()));
        if (!*profile)
            return {};
        progress.profile = std::move(*profile);
        progress.next_type = progress.profile->spawn_types.begin();
    }

    auto complete_member = [&progress] {
        progress.monster_type.reset();
        progress.variant.reset();
        progress.position.reset();
        progress.level.reset();
        progress.landing_profile.reset();
        progress.placement_started = false;
        --*progress.members_remaining;
    };

    auto& random = m_root.random();
    auto end_type = progress.profile->spawn_types.end();
    while (progress.next_type != end_type) {
        auto result = progress.types->spawn_type(*progress.next_type);
        if (!result)
            return std::unexpected(std::move(result.error()));
        auto const& type = result->get();
        if (!progress.group_seed) {
            if (!type.spawn_parameters.compatible(*progress.parameters) ||
                !(random.uniform_float() < type.spawn_chance)) {
                ++progress.next_type;
                continue;
            }
            progress.group_seed = static_random_u64(type.seed_mix, m_facade->spawn_seed());
        }
        if (!progress.members_remaining) {
            auto group_size = random.uniform_int(type.group_size[0], type.group_size[1]);
            if (!group_size)
                return std::unexpected(std::move(group_size.error()));
            progress.members_remaining = static_cast<int>(*group_size);
        }

        while (*progress.members_remaining > 0) {
            if (!progress.monster_type) {
                if (std::holds_alternative<WeightedPool<String>>(type.monster_type)) {
                    auto const& pool = std::get<WeightedPool<String>>(type.monster_type);
                    progress.monster_type =
                        std::cref(pool.items()[pool.select_index(random)].second);
                } else {
                    progress.monster_type = std::cref(std::get<String>(type.monster_type));
                }
            }
            if (!progress.variant) {
                auto variant =
                    (*monsters)->monster_variant(progress.monster_type->get(), *progress.group_seed,
                                                 type.monster_parameters);
                if (!variant)
                    return std::unexpected(std::move(variant.error()));
                progress.variant.emplace(std::move(*variant));
            }
            if (!progress.position) {
                auto const& standing_poly = progress.variant->movement_settings.standing_poly;
                if (!standing_poly)
                    return std::unexpected(MonsterException("Monster has no standing polygon"));
                if (!progress.placement_started) {
                    if (m_settings.debug)
                        ++m_debug_spawn_info[cell].spawn_attempts;
                    progress.placement_started = true;
                }

                bool resuming_placement = !progress.try_positions.empty();
                auto& candidates = resuming_placement ? progress.try_positions : m_spawn_candidates;
                auto position = adjust_spawn_region(region, standing_poly->bounding_box(),
                                                    type.spawn_parameters, candidates,
                                                    progress.try_position_index);
                if (!position) {
                    if (!resuming_placement && !candidates.empty())
                        std::swap(progress.try_positions, m_spawn_candidates);
                    return std::unexpected(std::move(position.error()));
                }
                candidates.clear();
                if (resuming_placement && candidates.capacity() > m_spawn_candidates.capacity())
                    std::swap(progress.try_positions, m_spawn_candidates);
                progress.try_position_index = 0;
                if (!*position) {
                    complete_member();
                    continue;
                }
                progress.position = **position;
            }
            if (!progress.level) {
                auto threat = m_facade->threat_level();
                if (!threat)
                    return std::unexpected(std::move(threat.error()));
                auto const& adjustment_range = m_facade->day_level() >= m_settings.minimum_day_level
                                                   ? type.day_level_adjustment
                                                   : type.night_level_adjustment;
                auto adjustment = random.uniform_float(adjustment_range[0], adjustment_range[1]);
                if (!adjustment)
                    return std::unexpected(std::move(adjustment.error()));
                progress.level = *threat + *adjustment;
            }
            if (!progress.landing_profile) {
                auto profile = m_facade->spawn_profile(*progress.position);
                if (!profile)
                    return std::unexpected(std::move(profile.error()));
                progress.landing_profile.emplace(std::move(*profile));
            }

            auto const& landing_profile = *progress.landing_profile;
            auto entity =
                (*monsters)->create_monster(std::move(*progress.variant), *progress.level,
                                            landing_profile &&
                                                    !progress.variant_has_landing_parameters
                                                ? landing_profile->monster_parameters
                                                : Json{});
            progress.variant.reset();
            progress.variant_has_landing_parameters = false;
            if (!entity)
                return std::unexpected(std::move(entity.error()));
            (*entity)->setPosition(*progress.position);
            (*entity)->setKeepAlive(true);

            auto published = m_facade->spawn_entity(*entity);
            auto id = published ? *published : (*entity)->entityId();
            if (!published && (id == null_entity_id || m_facade->get_entity(id) != *entity)) {
                // Registration may have run init and rollback callbacks. Rebuild rather than
                // re-init that object, but retain its finalized variant without another cache draw.
                progress.variant.emplace((*entity)->monster_variant());
                progress.variant_has_landing_parameters = true;
                return std::unexpected(std::move(published.error()));
            }
            if (id != null_entity_id) {
                m_spawned_entities[id] = *entity;
                if (m_settings.debug)
                    ++m_debug_spawn_info[cell].spawns;
            }
            complete_member();
            if (!published)
                return std::unexpected(std::move(published.error()));
        }
        progress.group_seed.reset();
        progress.members_remaining.reset();
        ++progress.next_type;
    }
    return {};
}

std::expected<void, StarException> Spawner::debug_show_spawn_cells(List<RectF> const& windows) {
    auto geometry = m_facade->geometry();
    auto visible = [&](RectF const& region) -> std::expected<bool, StarException> {
        for (auto const& window : windows) {
            auto intersects = geometry.rect_intersects_rect(window, region);
            if (!intersects)
                return std::unexpected(std::move(intersects.error()));
            if (*intersects)
                return true;
        }
        return false;
    };
    for (auto const& [cell, info] : m_debug_spawn_info) {
        RectF region = cell_region(cell);
        auto is_visible = visible(region);
        if (!is_visible)
            return std::unexpected(std::move(is_visible.error()));
        if (*is_visible) {
            auto& logger = m_root.spatialLogger();
            logger.log_poly("world", PolyF(region), {128, 0, 0, 255});
            String areas("Areas: ");
            bool first_area = true;
            for (auto const& [area, name] : SpawnParameters::area_names) {
                if (!info.spawn_parameters.areas.contains(area))
                    continue;
                if (!first_area)
                    areas += ", ";
                areas += name.substr(0, 3);
                first_area = false;
            }
            logger.log_text("world", std::move(areas), region.min() + Vec2F(0.5, 2.5),
                            {255, 255, 255, 255});
            auto region_name =
                enum_name<SpawnParameters::region_names>(info.spawn_parameters.region);
            if (!region_name)
                return std::unexpected(std::move(region_name.error()));
            logger.log_text("world", Star::format("Region: {}", *region_name),
                            region.min() + Vec2F(0.5, 1.5), {255, 255, 255, 255});
            auto time_name = enum_name<SpawnParameters::time_names>(info.spawn_parameters.time);
            if (!time_name)
                return std::unexpected(std::move(time_name.error()));
            logger.log_text("world", Star::format("Time: {}", *time_name),
                            region.min() + Vec2F(0.5, 0.5), {255, 255, 255, 255});
            if (info.spawn_attempts > 0)
                logger.log_text("world",
                                Star::format("Spawns: {} / {}", info.spawns, info.spawn_attempts),
                                region.min() + Vec2F(0.5, 3.5),
                                (info.spawn_attempts > info.spawns)
                                    ? Color::PALETTE_RED.to_rgba()
                                    : Color::PALETTE_GREEN.to_rgba());
        }
    }
    return {};
}

}  // namespace Star
