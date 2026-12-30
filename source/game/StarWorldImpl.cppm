module;
import star.format;
import star.json;
import star.xx_hash;
import star.json_extra;
import star.id_map;
import star.rect;
import star.map;
import star.set;
import star.spatial_hash_2d;
import star.casting;
import star.list;
import star.bi_map;
import star.game_types;
import star.material_types;
import star.math_common;
import star.vector;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.image;
import star.color;
import star.thread;
import star.data_stream;
import std;
import star.worker_pool;

import star.sector_array_2d;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ordered_map;
import star.lru_cache;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.blocks_along_line;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.celestial_types;
import star.sky_parameters;
import star.world_template;
import star.cellular_light_array;
import star.cellular_lighting;
import star.asset_source;
import star.assets;
import star.configuration;
import star.content_runtime;
import star.tile_modification;
import star.liquids_database;
import star.material_database;
import star.sky;
import star.entity_map;
import star.world;

import star.line;
namespace Star { namespace world_impl {
[[nodiscard]] inline std::expected<Vec2I, StarException> environment_tile(Vec2F const& pos) {
    // The positive end of the int range rounds up to 2^31 in binary32.
    constexpr auto LIMIT = -static_cast<float>(std::numeric_limits<int>::min());
    for (auto const& component : pos)
        if (!is_finite(component) || component < -LIMIT || component >= LIMIT)
            return std::unexpected(StarException("Environment position exceeds tile range"));
    return Vec2I::floor(pos);
}

[[nodiscard]] inline std::expected<RectI, StarException> padded_tile_region(RectI const& region,
                                                                            std::int64_t padding) {
    auto validAxis = [padding](std::int64_t min, std::int64_t max) {
        return std::in_range<int>(min - padding) && std::in_range<int>(max + padding) &&
               std::in_range<int>(max - min + 2 * padding);
    };
    if (!std::in_range<int>(padding) || !validAxis(region.x_min(), region.x_max()) ||
        !validAxis(region.y_min(), region.y_max()))
        return std::unexpected(StarException("Padded region exceeds tile range"));
    return region.padded(static_cast<int>(padding));
}

template <typename TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
tile_is_occupied(std::shared_ptr<TileSectorArray> const& tileSectorArray,
                 std::shared_ptr<EntityMap> const& entityMap, Vec2I const& pos, TileLayer layer,
                 bool includeEphemeral, bool checkCollision = false);

template <typename TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
rect_tile_collision(std::shared_ptr<TileSectorArray> const& tileSectorArray, RectI const& region,
                    CollisionSet const& collisionSet);

template <typename Tiles>
concept collision_tile_source =
    requires(Tiles const& tiles, Vec2I const& position, CollisionSet const& kinds) {
        { tiles.tile(position).is_colliding(kinds) } -> std::same_as<bool>;
    };

template <typename Tiles>
concept world_tile_array =
    std::derived_from<typename Tiles::Tile, WorldTile> &&
    std::same_as<Tiles, TileSectorArray<typename Tiles::Tile, Tiles::SECTOR_SIZE>>;

template <world_tile_array Tiles>
void invalidate_collision_cache(Tiles& tiles, RectI const& changed) {
    auto size = tiles.size();
    if (changed.is_empty() || !size[0] || !size[1])
        return;
    constexpr std::int64_t RADIUS = CollisionGenerator::BLOCK_INFLUENCE_RADIUS;
    auto width = static_cast<std::int64_t>(size[0]);
    auto span = std::min(width, std::int64_t(changed.x_max()) - changed.x_min() + 2 * RADIUS);
    auto first = std::int64_t(changed.x_min()) - RADIUS;
    if (span == width) {
        first = 0;
    } else if (!std::in_range<int>(first) || !std::in_range<int>(first + span)) {
        first %= width;
        if (first + span > width)
            first -= width;
    }
    auto yMin = std::clamp<std::int64_t>(std::int64_t(changed.y_min()) - RADIUS, 0, size[1]);
    auto yMax = std::clamp<std::int64_t>(std::int64_t(changed.y_max()) + RADIUS, 0, size[1]);
    RectI const affected(static_cast<int>(first), static_cast<int>(yMin),
                         static_cast<int>(first + span), static_cast<int>(yMax));
    tiles.visit_loaded_sectors(affected, [](typename Tiles::Array& sector, RectI const& window,
                                            Vec2I const&) {
        for (int x = window.x_min(); x < window.x_max(); ++x)
            for (int y = window.y_min(); y < window.y_max(); ++y)
                sector(x, y).collisionCacheDirty = true;
    });
}

// Split only across gaps wide enough to keep the input halos disjoint.
// Dense windows retain a single generation batch; no tile is sampled just
// to bridge distant edits in the same sector.
template <world_tile_array Tiles, typename Rebuild>
[[nodiscard]] std::expected<void, StarException>
rebuild_dirty_windows(typename Tiles::Array const& sector, RectI const& window, Rebuild&& rebuild) {
    constexpr int GAP = 2 * CollisionGenerator::BLOCK_INFLUENCE_RADIUS;
    struct Row {
        int first;
        int end;
    };
    std::array<Row, Tiles::SECTOR_SIZE> rows;
    std::bitset<Tiles::SECTOR_SIZE> occupied;
    int columnEnd = 0;
    auto flush = [&]() -> std::expected<void, StarException> {
        RectI dirty = RectI::null();
        for (int y = window.y_min(); y < window.y_max(); ++y) {
            if (!occupied[y])
                continue;
            if (!dirty.is_null() && y - dirty.y_max() >= GAP) {
                if (auto result = rebuild(dirty); !result)
                    return result;
                dirty = RectI::null();
            }
            dirty.combine(RectI(rows[y].first, y, rows[y].end, y + 1));
        }
        return rebuild(dirty);
    };

    for (int x = window.x_min(); x < window.x_max(); ++x) {
        if (columnEnd && x - columnEnd >= GAP) {
            if (auto result = flush(); !result)
                return result;
            occupied.reset();
            columnEnd = 0;
        }
        for (int y = window.y_min(); y < window.y_max(); ++y) {
            if (!sector(x, y).collisionCacheDirty)
                continue;
            if (!occupied[y]) {
                occupied.set(y);
                rows[y].first = x;
            }
            rows[y].end = x + 1;
            columnEnd = x + 1;
        }
    }
    if (columnEnd)
        return flush();
    return {};
}

template <world_tile_array Tiles>
[[nodiscard]] std::expected<void, StarException>
refresh_collision_cache(Tiles& tiles, RectI const& region, CollisionGenerator const& generator) {
    return tiles.visit_loaded_sectors(region, [&](typename Tiles::Array& sector,
                                                  RectI const& window, Vec2I const& sourceMin) {
        auto rebuild = [&](RectI const& dirty) -> std::expected<void, StarException> {
            auto blocks = generator.get_blocks(
                RectI::with_size(sourceMin + (dirty.min() - window.min()), dirty.size()));
            if (!blocks)
                return std::unexpected(std::move(blocks.error()));

            // No callbacks during publication. Only a failed refill needs
            // another pass to mark the entire output window for retry.
            for (int x = dirty.x_min(); x < dirty.x_max(); ++x) {
                for (int y = dirty.y_min(); y < dirty.y_max(); ++y) {
                    auto& tile = sector(x, y);
                    tile.collisionCache.clear();
                    tile.collisionCacheDirty = false;
                }
            }
            for (auto& block : *blocks) {
                auto local = (block.space - sourceMin) + window.min();
                auto appended =
                    sector(local[0], local[1]).collisionCache.push_back(std::move(block));
                if (!appended) {
                    for (int x = dirty.x_min(); x < dirty.x_max(); ++x)
                        for (int y = dirty.y_min(); y < dirty.y_max(); ++y)
                            sector(x, y).collisionCacheDirty = true;
                    return std::unexpected(std::move(appended.error()));
                }
            }
            return {};
        };
        return rebuild_dirty_windows<Tiles>(sector, window, rebuild);
    });
}

template <world_tile_array Tiles, typename KindFor>
requires std::invocable<KindFor&, Vec2I const&, typename Tiles::Tile const&> &&
         std::same_as<std::invoke_result_t<KindFor&, Vec2I const&, typename Tiles::Tile const&>,
                      CollisionKind>
[[nodiscard]] std::expected<bool, StarException> collision_blocks_satisfy(
    Tiles& tiles, RectI const& region, CollisionGenerator const& generator, KindFor&& kindFor,
    std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate) {
    if (!predicate)
        return std::unexpected(StarException("Empty collision block predicate"));
    if (auto refreshed = refresh_collision_cache(tiles, region, generator); !refreshed)
        return std::unexpected(std::move(refreshed.error()));
    // A physical tile may have been warmed in another image of the world.
    // Keep the cached block stable across nested queries from the predicate.
    CollisionBlock projected;
    auto visit = [&](Vec2I const& pos, CollisionBlock const& block) {
        if (block.space == pos)
            return predicate(block);
        Vec2F const offset = Vec2F(pos) - Vec2F(block.space);
        projected = block;
        projected.space = pos;
        projected.poly.translate(offset);
        projected.polyBounds.translate(offset);
        return predicate(projected);
    };
    return tiles.tile_satisfies(region,
                                [&](Vec2I const& pos, typename Tiles::Tile const& tile)
                                    -> std::expected<bool, StarException> {
                                    if (std::invoke(kindFor, pos, tile) == CollisionKind::Null)
                                        return predicate(CollisionBlock::null_block(pos));
                                    if constexpr (Star::DEBUG_ENABLED)
                                        Star::star_assert_failed(!tile.collisionCacheDirty);
                                    for (auto const& block : tile.collisionCache) {
                                        auto matched = visit(pos, block);
                                        if (!matched || *matched)
                                            return matched;
                                    }
                                    return false;
                                });
}

// The result borrows either the catalog or the caller's combined storage.
[[nodiscard]]
inline std::expected<std::reference_wrapper<TileDamageParameters const>, StarException>
tile_damage_parameters(MaterialDatabase const& materials, MaterialId target, ModId mod,
                       TileDamageType damageType, std::optional<TileDamageParameters>& combined);
template <typename Tiles>
concept damage_tile_source =
    std::derived_from<typename Tiles::Tile, WorldTile> && requires(Tiles& tiles, Vec2I const& pos) {
        {
            tiles.modify_tile(pos)
        } -> std::same_as<std::optional<std::reference_wrapper<typename Tiles::Tile>>>;
    };
template <damage_tile_source TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
damage_would_destroy(ContentSnapshot const& content, TileSectorArray& tileSectorArray, Vec2I pos,
                     TileLayer layer, TileDamage const& tileDamage);

enum class TileModificationValidity { Rejected, Deferred, Valid };

template <typename GetTileFunction>
[[nodiscard]]
std::expected<bool, StarException>
can_place_material(ContentSnapshot const& content, std::shared_ptr<EntityMap> const& entityMap,
                   Vec2I const& pos, TileLayer layer, MaterialId material, bool allowEntityOverlap,
                   bool allowTileOverlap, GetTileFunction& getTile, bool replacingMaterial = false);
template <typename GetTileFunction>
[[nodiscard]]
std::expected<bool, StarException>
can_place_material_color_variant(ContentSnapshot const& content, Vec2I const& pos, TileLayer layer,
                                 MaterialColorVariant color, GetTileFunction& getTile);
template <typename GetTileFunction>
[[nodiscard]]
std::expected<bool, StarException> can_place_mod(ContentSnapshot const& content, Vec2I const& pos,
                                                 TileLayer layer, ModId mod,
                                                 GetTileFunction& getTile);
template <typename GetTileFunction>
[[nodiscard]]
std::expected<TileModificationValidity, StarException> validate_tile_modification(
    ContentSnapshot const& content, std::shared_ptr<EntityMap> const& entityMap, Vec2I const& pos,
    TileModification const& modification, bool allowEntityOverlap, GetTileFunction& getTile);
[[nodiscard]]
std::expected<bool, StarException> validate_tile_replacement(ContentSnapshot const& content,
                                                             TileModification const& modification);
template <typename GetTileFunction, typename IsProtected>
[[nodiscard]]
std::expected<TileModificationList, StarException>
filter_tile_modifications(ContentSnapshot const& content,
                          std::shared_ptr<EntityMap> const& entityMap,
                          TileModificationList const& modificationList, bool allowEntityOverlap,
                          GetTileFunction& getTile, IsProtected&& isProtected);

template <typename TileSectorArray>
float wind_level(std::shared_ptr<TileSectorArray> const& tileSectorArray, Vec2F const& position,
                 float weatherWindLevel);

template <typename TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
breathable(World const& world, std::shared_ptr<TileSectorArray> const& tileSectorArray,
           HashMap<DungeonId, bool> const& breathableMap,
           std::shared_ptr<WorldTemplate const> const& worldTemplate, Vec2F const& pos);

template <world_tile_array Tiles>
[[nodiscard]]
std::expected<float, StarException>
light_level(ContentSnapshot const& content, std::shared_ptr<Tiles> const& tiles,
            std::shared_ptr<EntityMap> const& entityMap, WorldGeometry const& worldGeometry,
            std::shared_ptr<WorldTemplate const> const& worldTemplate,
            std::shared_ptr<Sky const> const& sky, CellularLightIntensityCalculator& lighting,
            Vec2F pos);

[[nodiscard]]
std::expected<std::shared_ptr<InteractiveEntity>, StarException>
get_interactive_in_range(WorldGeometry const& geometry, std::shared_ptr<EntityMap> const& entityMap,
                         Vec2F const& targetPosition, Vec2F const& sourcePosition, float maxRange);

template <typename TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
tile_is_occupied(std::shared_ptr<TileSectorArray> const& tileSectorArray,
                 std::shared_ptr<EntityMap> const& entityMap, Vec2I const& pos, TileLayer layer,
                 bool includeEphemeral, bool checkCollision) {
    auto& tile = tileSectorArray->tile(pos);
    if (layer == TileLayer::Foreground) {
        if (checkCollision ? tile.get_collision() >= CollisionKind::Dynamic
                           : tile.foreground != EMPTY_MATERIAL_ID)
            return true;
        return entityMap->tile_is_occupied(pos, includeEphemeral);
    }
    return tile.background != EMPTY_MATERIAL_ID;
}

// Small actor probes usually fit in one resident sector. Borrow the block
// once, without allocating a traversal or rounding a partial edge sector up.
// Only pure predicates may use this path: no mutations or nested callbacks.
template <world_tile_array Tiles, typename Predicate>
std::optional<bool> local_tile_match(Tiles const& tiles, RectI const& region, Predicate matches) {
    constexpr auto SIDE = Tiles::SECTOR_SIZE;
    auto size = tiles.size();
    if (region.is_empty() || region.x_min() < 0 || region.y_min() < 0 ||
        unsigned(region.x_max()) > size[0] || unsigned(region.y_max()) > size[1])
        return {};
    auto x = unsigned(region.x_min()), y = unsigned(region.y_min());
    auto width = unsigned(region.width()), height = unsigned(region.height());
    auto left = x % SIDE, bottom = y % SIDE;
    if (width > 4 || height > 6 || left + width > SIDE || bottom + height > SIDE)
        return {};
    auto block = tiles.sector_array({x / SIDE, y / SIDE});
    if (!block)
        return {};
    for (auto i = left; i < left + width; ++i)
        for (auto j = bottom; j < bottom + height; ++j)
            if (matches(block->get()(i, j)))
                return true;
    return false;
}

template <typename TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
rect_tile_collision(std::shared_ptr<TileSectorArray> const& tileSectorArray, RectI const& region,
                    CollisionSet const& collisionSet) {
    if constexpr (world_tile_array<TileSectorArray>) {
        if (auto hit = local_tile_match(*tileSectorArray, region, [&](auto const& tile) {
                return is_colliding(tile.get_collision(), collisionSet);
            }))
            return *hit;
    }
    return tileSectorArray
        ->tile_satisfies(region,
                         [&collisionSet](Vec2I const&, typename TileSectorArray::Tile const& tile)
                             -> std::expected<bool, StarException> {
                             return is_colliding(tile.get_collision(), collisionSet);
                         });
}

// Borrow only during synchronous grid walks, never across an entity callback.
// Cache the sector, not its collision values. Clip partial sectors to the world:
// unwrapped coordinates and missing rows must still use the normal tile rules.
template <collision_tile_source Tiles>
auto ray_blocker(Tiles const& tiles, CollisionSet const& kinds) {
    if constexpr (world_tile_array<Tiles>) {
        using Block = std::optional<std::reference_wrapper<typename Tiles::Array const>>;
        return [&tiles, &kinds, block = Block{}, left = 0u, bottom = 0u, width = 0u,
                height = 0u](int x, int y) mutable {
            constexpr auto SIDE = Tiles::SECTOR_SIZE;
            auto ux = unsigned(x), uy = unsigned(y);
            if (ux - left >= width || uy - bottom >= height) {
                auto size = tiles.size();
                if (ux >= size[0] || uy >= size[1])
                    return tiles.tile({x, y}).is_colliding(kinds);
                auto sector = tiles.sector_array({ux / SIDE, uy / SIDE});
                if (!sector)
                    return tiles.tile({x, y}).is_colliding(kinds);
                block = sector;
                left = ux - ux % SIDE;
                bottom = uy - uy % SIDE;
                width = std::min(SIDE, size[0] - left);
                height = std::min(SIDE, size[1] - bottom);
            }
            return block->get()(ux - left, uy - bottom).is_colliding(kinds);
        };
    } else {
        return [&tiles, &kinds](int x, int y) { return tiles.tile({x, y}).is_colliding(kinds); };
    }
}

template <typename Blocker>
[[nodiscard]] std::expected<bool, StarException> ray_blocked(Vec2F const& begin, Vec2F const& delta,
                                                             Blocker& blocked) {
    auto clear = for_each_block_along_line(begin, delta,
                                           [&](int x, int y) -> std::expected<bool, StarException> {
                                               return !blocked(x, y);
                                           });
    if (!clear)
        return std::unexpected(std::move(clear.error()));
    return !*clear;
}

template <collision_tile_source Tiles>
[[nodiscard]]
std::expected<bool, StarException>
line_tile_collision(WorldGeometry const& geometry, Tiles const& tiles, Vec2F const& begin,
                    Vec2F const& end, CollisionSet const& collisionSet) {
    auto blocked = ray_blocker(tiles, collisionSet);
    return ray_blocked(begin, geometry.diff(end, begin), blocked);
}

template <collision_tile_source Tiles>
[[nodiscard]]
std::expected<bool, StarException>
line_tile_collision_excluding(WorldGeometry const& geometry, Tiles const& tiles, Vec2F const& begin,
                              Vec2F const& end, Vec2I const& excludedPosition,
                              Set<Vec2I> const& excludedSpaces, CollisionSet const& collisionSet) {
    auto blocked = ray_blocker(tiles, collisionSet);
    return for_each_block_along_line(begin, geometry.diff(end, begin),
                                     [&](int x, int y) -> std::expected<bool, StarException> {
                                         Vec2I const block(x, y);
                                         return !blocked(x, y) || block == excludedPosition ||
                                                excludedSpaces.contains(block);
                                     })
        .transform(std::logical_not<>{});
}

template <collision_tile_source Tiles>
[[nodiscard]]
std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
line_tile_collision_point(WorldGeometry const& geometry, Tiles const& tiles, Vec2F const& begin,
                          Vec2F const& end, CollisionSet const& collisionSet) {
    Vec2I collidingBlock;
    auto delta = geometry.diff(end, begin);
    auto blocked = ray_blocker(tiles, collisionSet);
    auto clear = for_each_block_along_line(begin, delta,
                                           [&blocked, &collidingBlock](int x, int y)
                                               -> std::expected<bool, StarException> {
                                               if (!blocked(x, y))
                                                   return true;
                                               collidingBlock = Vec2I(x, y);
                                               return false;
                                           });

    if (!clear)
        return std::unexpected(std::move(clear.error()));
    if (*clear)
        return std::optional<std::pair<Vec2F, Vec2I>>{};

    Vec2F direction = delta.normalized();
    Vec2F blockPosition(collidingBlock);

    // find the position of intersecting sides
    if (direction[0] < 0)
        ++blockPosition[0];
    if (direction[1] < 0)
        ++blockPosition[1];
    Vec2F blockDistance = geometry.diff(blockPosition, begin);

    // exclude edges which are in the opposite direction of the line
    if (direction[0] * blockDistance[0] < 0)
        blockDistance[0] = 0.0f;
    if (direction[1] * blockDistance[1] < 0)
        blockDistance[1] = 0.0f;

    // line length per block in each axis, don't divide by 0
    float deltaDistX = direction[0] == 0 ? 0.0f : 1.0f / std::abs(direction[0]);
    float deltaDistY = direction[1] == 0 ? 0.0f : 1.0f / std::abs(direction[1]);

    // distance to each edge of the intersect
    Vec2F intersectDist(std::abs(blockDistance[0]) * deltaDistX,
                        std::abs(blockDistance[1]) * deltaDistY);

    Vec2I normal(0, 0);
    if (intersectDist[0] > intersectDist[1])
        normal[0] = std::signbit(direction[0]) ? -1 : 1;
    else if (intersectDist[1] > intersectDist[0])
        normal[1] = std::signbit(direction[1]) ? -1 : 1;
    Vec2F position = begin + direction * std::max(intersectDist[0], intersectDist[1]);
    // HACK: Keeps the end position from being right on a tile border, making line check
    // *from* this end position from colliding with the first tile
    if (intersectDist[0] > intersectDist[1])
        position[0] = blockPosition[0] + (static_cast<float>(normal[0]) * -0.0001f);
    else
        position[1] = blockPosition[1] + (static_cast<float>(normal[1]) * -0.0001f);
    return std::pair<Vec2F, Vec2I>(position, normal);
}

template <world_tile_array Tiles>
requires requires(typename Tiles::Tile const& tile) {
    requires std::derived_from<decltype(tile.liquid), LiquidLevel>;
}
[[nodiscard]]
std::expected<LiquidLevel, StarException> liquid_level(Tiles const& tiles, RectF const& region) {
#pragma clang fp reassociate(off)
    if (region.is_empty())
        return LiquidLevel();

    auto cells = RectI::integral(region);
    // Wet footprints must retain the sector traversal's exact summation order.
    if (auto wet = local_tile_match(tiles, cells,
                                    [](auto const& tile) {
                                        return tile.liquid.liquid != EMPTY_LIQUID_ID;
                                    });
        wet && !*wet)
        return LiquidLevel();

    float totalSpace = 0.0f;
    LiquidId firstId = EMPTY_LIQUID_ID;
    float firstTotal = 0.0f;
    unsigned minId = 0;
    unsigned maxId = 0;
    // The usual empty and single-liquid samples do not initialize the table.
    std::optional<std::array<float, std::numeric_limits<LiquidId>::max() + 1>> mixedTotals;
    auto sampled = tiles.tile_each(
        cells,
        [&](Vec2I const& pos,
            typename Tiles::Tile const& tile) -> std::expected<void, StarException> {
            auto const cell = RectI::with_size(pos, Vec2I(1, 1));
            float incidence = RectF(cell).overlap(region).volume();
            totalSpace += incidence;
            LiquidLevel const& liquid = tile.liquid;
            if (liquid.liquid == EMPTY_LIQUID_ID)
                return {};

            if (!mixedTotals) {
                if (firstId == EMPTY_LIQUID_ID)
                    firstId = liquid.liquid;
                if (liquid.liquid == firstId) {
                    firstTotal += std::min(1.0f, liquid.level) * incidence;
                    return {};
                }

                mixedTotals.emplace();
                (*mixedTotals)[firstId] = firstTotal;
                minId = maxId = firstId;
            }
            unsigned id = liquid.liquid;
            (*mixedTotals)[id] += std::min(1.0f, liquid.level) * incidence;
            minId = std::min(minId, id);
            maxId = std::max(maxId, id);
            return {};
        },
        Tiles::WrapMode::Repeat);
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));
    if (totalSpace == 0.0f || firstId == EMPTY_LIQUID_ID)
        return LiquidLevel();
    if (!mixedTotals)
        return LiquidLevel(firstTotal > 0.0f ? firstId : EMPTY_LIQUID_ID, firstTotal / totalSpace);

    // All liquids contribute to the level. Reduce by ascending ID to keep the
    // summation order and let the lowest ID win equal positive volumes.
    float totalLevel = 0.0f;
    float maxLevel = 0.0f;
    LiquidId dominantId = EMPTY_LIQUID_ID;
    for (unsigned id = minId; id <= maxId; ++id) {
        float volume = (*mixedTotals)[id];
        totalLevel += volume;
        if (volume > maxLevel) {
            maxLevel = volume;
            dominantId = static_cast<LiquidId>(id);
        }
    }
    return LiquidLevel(dominantId, totalLevel / totalSpace);
}

template <collision_tile_source Tiles>
[[nodiscard]]
std::expected<List<Vec2I>, StarException>
colliding_tiles_along_line(WorldGeometry const& geometry, Tiles const& tiles, Vec2F const& begin,
                           Vec2F const& end, CollisionSet const& collisionSet, std::size_t maxSize,
                           bool includeEdges) {
    List<Vec2I> candidates;
    auto blocked = ray_blocker(tiles, collisionSet);
    auto traversed =
        for_each_block_along_line(begin, geometry.diff(end, begin),
                                  [&](int x, int y) -> std::expected<bool, StarException> {
                                      if (candidates.size() < maxSize && blocked(x, y))
                                          candidates.emplace_back(x, y);
                                      return candidates.size() < maxSize;
                                  });
    if (!traversed)
        return std::unexpected(std::move(traversed.error()));
    if (includeEdges || candidates.empty())
        return candidates;

    // The limit applies to candidates, not to the surviving non-glancing hits.
    auto segments = geometry.split_line(Line2F{geometry.xwrap(begin), geometry.xwrap(end)});
    if (!segments)
        return std::unexpected(std::move(segments.error()));
    auto tail = std::ranges::remove_if(candidates, [&geometry, &segments](Vec2I const& tile) {
        auto bounds = RectF::with_size(Vec2F(geometry.xwrap(tile)), Vec2F::filled(1.0f));
        return std::ranges::any_of(*segments, [&bounds](Line2F const& segment) {
            return bounds.edge_intersection(segment).glances;
        });
    });
    candidates.erase(tail.begin(), tail.end());
    return candidates;
}

inline std::expected<std::reference_wrapper<TileDamageParameters const>, StarException>
tile_damage_parameters(MaterialDatabase const& materials, MaterialId target, ModId mod,
                       TileDamageType damageType, std::optional<TileDamageParameters>& combined) {
    if (!is_real_mod(mod) || tile_damage_is_penetrating(damageType))
        return materials.material_damage_parameters(target);
    auto breaksWithTile = materials.mod_breaks_with_tile(mod);
    if (!breaksWithTile)
        return std::unexpected(std::move(breaksWithTile.error()));
    auto modDamage = materials.mod_damage_parameters(mod);
    if (!modDamage)
        return modDamage;
    if (!*breaksWithTile)
        return *modDamage;
    auto materialDamage = materials.material_damage_parameters(target);
    if (!materialDamage)
        return materialDamage;
    auto sum = modDamage->get().sum(materialDamage->get());
    if (!sum)
        return std::unexpected(std::move(sum.error()));
    return std::cref(combined.emplace(std::move(*sum)));
}

template <damage_tile_source TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
damage_would_destroy(ContentSnapshot const& content, TileSectorArray& tileSectorArray, Vec2I pos,
                     TileLayer layer, TileDamage const& tileDamage) {
    if (auto tile = tileSectorArray.modify_tile(pos)) {
        auto materials = content.get<MaterialDatabase>();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        std::optional<TileDamageParameters> combined;
        auto damageParameters =
            tile_damage_parameters(**materials, tile->get().material(layer), tile->get().mod(layer),
                                   tileDamage.type, combined);
        if (!damageParameters)
            return std::unexpected(std::move(damageParameters.error()));
        auto const& damage = layer == TileLayer::Foreground ? tile->get().foregroundDamage
                                                            : tile->get().backgroundDamage;
        return damageParameters->get().damage_fraction(tileDamage) + damage.damage_percentage() >=
               1.0f;
    }

    return false;
}

template <typename GetTileFunction>
[[nodiscard]]
std::expected<TileModificationValidity, StarException> classify_material_placement(
    ContentSnapshot const& content, std::shared_ptr<EntityMap> const& entityMap, Vec2I const& pos,
    TileLayer layer, MaterialId material, bool allowEntityOverlap, bool allowTileOverlap,
    GetTileFunction& getTile, bool replacingMaterial) {
    using enum TileModificationValidity;
    auto materialDatabase = content.get<MaterialDatabase>();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));
    if (!is_real_material(material))
        return Rejected;
    auto canPlace = (*materialDatabase)->can_place_in_layer(material, layer);
    if (!canPlace)
        return std::unexpected(std::move(canPlace.error()));
    if (!*canPlace)
        return Rejected;

    bool foreground = layer != TileLayer::Background;
    MaterialId oppositeMaterial;
    {
        auto tile = getTile(pos);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        auto centerMaterial = foreground ? tile->get().foreground : tile->get().background;
        if (!replacingMaterial && centerMaterial != EMPTY_MATERIAL_ID &&
            centerMaterial != OBJECT_PLATFORM_MATERIAL_ID)
            return Rejected;
        // The client getter may reuse the same predicted tile for subsequent reads.
        oppositeMaterial = foreground ? tile->get().background : tile->get().foreground;
    }

    if (foreground && !allowTileOverlap) {
        auto occupied = entityMap->tile_is_occupied(pos);
        if (!occupied)
            return std::unexpected(std::move(occupied.error()));
        if (*occupied)
            return Rejected;
    }
    if (foreground && !allowEntityOverlap) {
        auto occupied =
            entityMap->space_is_occupied(RectF::with_size(Vec2F(pos), Vec2F(0.999f, 0.999f)));
        if (!occupied)
            return std::unexpected(std::move(occupied.error()));
        if (*occupied)
            return Rejected;
    }

    // Check same-layer neighbors first, retaining their read and error order even if
    // the opposite layer already provides support.
    if (pos.y() < 1)
        return Valid;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0)
                continue;
            auto neighbor = getTile(pos + Vec2I(dx, dy));
            if (!neighbor)
                return std::unexpected(std::move(neighbor.error()));
            auto neighborMaterial =
                foreground ? neighbor->get().foreground : neighbor->get().background;
            if (is_connectable_material(neighborMaterial))
                return Valid;
        }
    }
    return is_connectable_material(oppositeMaterial) ? Valid : Deferred;
}

template <typename GetTileFunction>
[[nodiscard]]
std::expected<bool, StarException>
can_place_material(ContentSnapshot const& content, std::shared_ptr<EntityMap> const& entityMap,
                   Vec2I const& pos, TileLayer layer, MaterialId material, bool allowEntityOverlap,
                   bool allowTileOverlap, GetTileFunction& getTile, bool replacingMaterial) {
    return classify_material_placement(content, entityMap, pos, layer, material, allowEntityOverlap,
                                       allowTileOverlap, getTile, replacingMaterial)
        .transform([](auto validity) { return validity == TileModificationValidity::Valid; });
}

template <typename GetTileFunction>
[[nodiscard]]
std::expected<bool, StarException>
can_place_material_color_variant(ContentSnapshot const& content, Vec2I const& pos, TileLayer layer,
                                 MaterialColorVariant color, GetTileFunction& getTile) {
    auto materialDatabase = content.get<MaterialDatabase>();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));
    auto tile = getTile(pos);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    auto existingColor = tile->get().material_color(layer);
    auto existingHue = layer == TileLayer::Foreground ? tile->get().foregroundHueShift
                                                      : tile->get().backgroundHueShift;
    if (existingHue != 0)
        return true;
    if (existingColor == color)
        return false;
    return (*materialDatabase)->is_multi_color(tile->get().material(layer));
}

template <typename GetTileFunction>
[[nodiscard]]
std::expected<bool, StarException> can_place_mod(ContentSnapshot const& content, Vec2I const& pos,
                                                 TileLayer layer, ModId mod,
                                                 GetTileFunction& getTile) {
    if (!is_real_mod(mod))
        return false;
    auto materialDatabase = content.get<MaterialDatabase>();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));
    auto tile = getTile(pos);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (tile->get().mod(layer) == mod)
        return false;
    return (*materialDatabase)->supports_mod(tile->get().material(layer), mod);
}

template <typename GetTileFunction>
[[nodiscard]]
std::expected<TileModificationValidity, StarException> validate_tile_modification(
    ContentSnapshot const& content, std::shared_ptr<EntityMap> const& entityMap, Vec2I const& pos,
    TileModification const& modification, bool allowEntityOverlap, GetTileFunction& getTile) {
    using enum TileModificationValidity;
    if (auto const* placeMaterial = std::get_if<PlaceMaterial>(&modification)) {
        bool allowTileOverlap =
            placeMaterial->collisionOverride != TileCollisionOverride::None &&
            collision_kind_from_override(placeMaterial->collisionOverride) < CollisionKind::Dynamic;
        return classify_material_placement(content, entityMap, pos, placeMaterial->layer,
                                           placeMaterial->material, allowEntityOverlap,
                                           allowTileOverlap, getTile, false);
    }

    auto fromBool = [](bool valid) { return valid ? Valid : Rejected; };
    if (auto const* placeMod = std::get_if<PlaceMod>(&modification))
        return can_place_mod(content, pos, placeMod->layer, placeMod->mod, getTile)
            .transform(fromBool);
    if (auto const* placeColor = std::get_if<PlaceMaterialColor>(&modification))
        return can_place_material_color_variant(content, pos, placeColor->layer, placeColor->color,
                                                getTile)
            .transform(fromBool);
    if (std::holds_alternative<PlaceLiquid>(modification)) {
        auto tile = getTile(pos);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        return fromBool(tile->get().collision == CollisionKind::None);
    }
    return Rejected;
}

inline std::expected<bool, StarException>
validate_tile_replacement(ContentSnapshot const& content, TileModification const& modification) {
    if (std::holds_alternative<PlaceMaterial>(modification)) {
        auto const& placeMaterial = std::get<PlaceMaterial>(modification);
        if (!is_real_material(placeMaterial.material))
            return false;
        auto materialDatabase = content.get<MaterialDatabase>();
        if (!materialDatabase)
            return std::unexpected(std::move(materialDatabase.error()));
        return (*materialDatabase)->can_place_in_layer(placeMaterial.material, placeMaterial.layer);
    }
    return false;
}

template <typename GetTileFunction, typename IsProtected>
[[nodiscard]]
std::expected<TileModificationList, StarException>
filter_tile_modifications(ContentSnapshot const& content,
                          std::shared_ptr<EntityMap> const& entityMap,
                          TileModificationList const& modificationList, bool allowEntityOverlap,
                          GetTileFunction& getTile, IsProtected&& isProtected) {
    TileModificationList valid;
    List<std::reference_wrapper<TileModificationList::value_type const>> deferred;
    bool allowDeferred = modificationList.size() > 1;

    for (auto const& edit : modificationList) {
        auto const& [position, modification] = edit;
        if (isProtected(position))
            continue;
        auto result = validate_tile_modification(content, entityMap, position, modification,
                                                 allowEntityOverlap, getTile);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result == TileModificationValidity::Valid)
            valid.push_back(edit);
        else if (allowDeferred && *result == TileModificationValidity::Deferred)
            deferred.push_back(std::cref(edit));
    }

    // A definite placement makes deferred candidates worth trying. Keep both groups stable.
    if (!valid.empty() && !deferred.empty()) {
        valid.reserve(valid.size() + deferred.size());
        for (auto edit : deferred)
            valid.push_back(edit.get());
    }
    return valid;
}

template <typename TileSectorArray>
float wind_level(std::shared_ptr<TileSectorArray> const& tileSectorArray, Vec2F const& position,
                 float weatherWindLevel) {
    auto const& tile = tileSectorArray->tile(Vec2I::floor(position));
    if (tile.material(TileLayer::Background) != EMPTY_MATERIAL_ID)
        return 0.0f;
    if (tile.material(TileLayer::Foreground) != EMPTY_MATERIAL_ID)
        return 0.0f;
    return weatherWindLevel;
}

template <typename TileSectorArray>
[[nodiscard]]
std::expected<bool, StarException>
breathable(World const& world, std::shared_ptr<TileSectorArray> const& tileSectorArray,
           HashMap<DungeonId, bool> const& breathableMap,
           std::shared_ptr<WorldTemplate const> const& worldTemplate, Vec2F const& pos) {
    auto position = environment_tile(pos);
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto const& ipos = *position;
    float remainder = pos[1] - static_cast<float>(ipos[1]);
    auto const& tile = tileSectorArray->tile(ipos);
    bool environmentBreathable =
        breathableMap.maybe(tile.dungeonId).value_or(worldTemplate->breathable(ipos[0], ipos[1]));
    bool liquidBreathable = remainder >= tile.liquid.level;
    bool foregroundBreathable = true;
    if (tile.get_collision() == CollisionKind::Block) {
        auto collision = world.point_collision(pos);
        if (!collision)
            return collision;
        foregroundBreathable = !*collision;
    }
    return environmentBreathable && foregroundBreathable && liquidBreathable;
}

template <world_tile_array Tiles>
[[nodiscard]]
std::expected<float, StarException>
light_level(ContentSnapshot const& content, std::shared_ptr<Tiles> const& tiles,
            std::shared_ptr<EntityMap> const& entityMap, WorldGeometry const& worldGeometry,
            std::shared_ptr<WorldTemplate const> const& worldTemplate,
            std::shared_ptr<Sky const> const& sky, CellularLightIntensityCalculator& lighting,
            Vec2F pos) {
    if (pos[1] < 0 || pos[1] >= static_cast<float>(worldGeometry.height()))
        return 0;

    // Normalize the floating-point input before constructing integer lighting bounds.
    pos = worldGeometry.xwrap(pos);

    float const environmentIntensity = sky->environment_light().to_rgb_f().sum() / 3.0f;
    float const undergroundLevel = worldTemplate->underground_level();
    auto materials = content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto liquids = content.get<LiquidsDatabase>();
    if (!liquids)
        return std::unexpected(std::move(liquids.error()));

    if (auto begun = lighting.begin(pos); !begun)
        return std::unexpected(std::move(begun.error()));

    auto const region = lighting.calculation_region();
    std::array<CellularLightIntensityCalculator::Cell, Tiles::SECTOR_SIZE> lightingColumn;
    auto gatherColumn =
        [&](Vec2I const& origin,
            std::span<typename Tiles::Tile const> column) -> std::expected<void, StarException> {
        for (std::size_t y = 0; y < column.size(); ++y) {
            auto const& tile = column[y];
            auto backgroundTransparent =
                (*materials)->background_light_transparent(tile.background);
            if (!backgroundTransparent)
                return std::unexpected(std::move(backgroundTransparent.error()));
            auto foregroundTransparent =
                (*materials)->foreground_light_transparent(tile.foreground);
            if (!foregroundTransparent)
                return std::unexpected(std::move(foregroundTransparent.error()));
            bool const obstacle =
                !*foregroundTransparent || tile.get_collision() == CollisionKind::Dynamic;

            float light =
                (*materials)->radiant_light(tile.foreground, tile.foregroundMod).sum() / 3.0f;
            light += (*liquids)->radiant_light(tile.liquid).sum() / 3.0f;
            if (!obstacle) {
                light +=
                    (*materials)->radiant_light(tile.background, tile.backgroundMod).sum() / 3.0f;
                if (*backgroundTransparent &&
                    static_cast<float>(origin[1] + static_cast<int>(y)) > undergroundLevel)
                    light += environmentIntensity;
            }
            lightingColumn[y] = {light, obstacle};
        }
        lighting.set_cell_column(origin, std::span(lightingColumn).first(column.size()));
        return {};
    };
    auto evaluated = tiles->tile_each_columns(region, gatherColumn, Tiles::WrapMode::Repeat);

    if (!evaluated)
        return std::unexpected(std::move(evaluated.error()));
    auto entities = entityMap->entity_query(RectF(region));
    if (!entities)
        return std::unexpected(std::move(entities.error()));
    for (auto const& entity : *entities) {
        auto lights = entity->light_sources();
        if (!lights)
            return std::unexpected(
                with_entity_context(std::move(lights.error()), *entity, "lightSources"));
        for (auto const& light : *lights) {
            Vec2F position = worldGeometry.nearest_to(Vec2F(region.min()), light.position);
            if (light.type == LightType::Spread)
                lighting.add_spread_light(position, light.color.sum() / 3.0f);
            else
                lighting.add_point_light(position, light.color.sum() / 3.0f, light.pointBeam,
                                         light.beamAngle, light.beamAmbience);
        }
    }

    return lighting.calculate();
}

inline std::expected<std::shared_ptr<InteractiveEntity>, StarException>
get_interactive_in_range(WorldGeometry const& geometry, std::shared_ptr<EntityMap> const& entityMap,
                         Vec2F const& targetPosition, Vec2F const& sourcePosition, float maxRange) {
    auto entity = entityMap->interactive_entity_near(targetPosition, maxRange);
    if (!entity)
        return entity;
    if (!*entity)
        return {};
    if (auto tile = as_ref<TileEntity>(**entity)) {
        auto const origin = tile->get().position();
        for (auto const& space : tile->get().spaces()) {
            if (geometry.diff(origin + center_of_tile(space), sourcePosition).magnitude() <=
                maxRange)
                return std::move(*entity);
        }
    } else {
        auto const bounds = (*entity)->interactive_bound_box().translated((*entity)->position());
        if (geometry.diff_to_nearest_coord_in_box(bounds, sourcePosition).magnitude() <= maxRange)
            return std::move(*entity);
    }
    return {};
}

template <collision_tile_source Tiles>
[[nodiscard]]
std::expected<bool, StarException>
can_reach_entity(WorldGeometry const& geometry, Tiles const& tiles, EntityMap const& entityMap,
                 Vec2F const& sourcePosition, float maxRange, EntityId targetEntity,
                 bool preferInteractive = true) {
    auto entity = entityMap.entity(targetEntity);
    if (!entity)
        return false;

    // Exclude the final tile: the target itself can be a collidable tile entity (e.g. a door).
    auto canReachTile = [&geometry, &tiles, &sourcePosition](Vec2F const& end, Vec2F const& delta)
        -> std::expected<bool, StarException> {
        auto endTile = Vec2I::floor(end);
        auto blocked = ray_blocker(tiles, DEFAULT_COLLISION_SET);
        return for_each_block_along_line(sourcePosition, delta,
                                         [&geometry, &blocked, &endTile](int x, int y)
                                             -> std::expected<bool, StarException> {
                                             if (geometry.diff(endTile, Vec2I(x, y)) == Vec2I(0, 0))
                                                 return true;
                                             return !blocked(x, y);
                                         });
    };

    if (auto tileEntity = as_ref<TileEntity>(*entity)) {
        for (auto space : preferInteractive ? tileEntity->get().interactive_spaces()
                                            : tileEntity->get().spaces()) {
            auto spacePosition = entity->position() + center_of_tile(space);
            auto delta = geometry.diff(spacePosition, sourcePosition);
            if (delta.magnitude() <= maxRange) {
                auto reachable = canReachTile(spacePosition, delta);
                if (!reachable)
                    return std::unexpected(std::move(reachable.error()));
                if (*reachable)
                    return true;
            }
        }
    } else if (auto interactiveEntity =
                   preferInteractive ? as_ref<InteractiveEntity>(*entity) : std::nullopt) {
        auto entityBounds =
            interactiveEntity->get().interactive_bound_box().translated(entity->position());
        auto contains = geometry.rect_contains(entityBounds, sourcePosition);
        if (!contains)
            return contains;
        if (*contains)
            return true;
        auto intersects = geometry.rect_intersects_circle(entityBounds, sourcePosition, maxRange);
        if (!intersects)
            return intersects;
        if (!*intersects)
            return false;

        auto blocked = ray_blocker(tiles, DEFAULT_COLLISION_SET);
        for (auto const& target :
             {geometry.nearest_coord_in_box(entityBounds, sourcePosition), entityBounds.min(),
              Vec2F(entityBounds.x_min(), entityBounds.y_max()), entityBounds.max(),
              Vec2F(entityBounds.x_max(), entityBounds.y_min())}) {
            auto collision =
                ray_blocked(sourcePosition, geometry.diff(target, sourcePosition), blocked);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (!*collision)
                return true;
        }
        return false;
    } else {
        auto delta = geometry.diff(entity->position(), sourcePosition);
        if (delta.magnitude() <= maxRange) {
            auto blocked = ray_blocker(tiles, DEFAULT_COLLISION_SET);
            auto collision = ray_blocked(sourcePosition, delta, blocked);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            return !*collision;
        }
    }

    return false;
}
}}  // namespace Star::world_impl

export module star.world_impl;

export namespace Star::world_impl {
using ::Star::world_impl::environment_tile;
using ::Star::world_impl::padded_tile_region;
using ::Star::world_impl::invalidate_collision_cache;
using ::Star::world_impl::refresh_collision_cache;
using ::Star::world_impl::collision_blocks_satisfy;
using ::Star::world_impl::tile_is_occupied;
using ::Star::world_impl::rect_tile_collision;
using ::Star::world_impl::collision_tile_source;
using ::Star::world_impl::line_tile_collision;
using ::Star::world_impl::line_tile_collision_excluding;
using ::Star::world_impl::line_tile_collision_point;
using ::Star::world_impl::colliding_tiles_along_line;
using ::Star::world_impl::tile_damage_parameters;
using ::Star::world_impl::damage_would_destroy;
using ::Star::world_impl::can_place_material;
using ::Star::world_impl::can_place_material_color_variant;
using ::Star::world_impl::can_place_mod;
using ::Star::world_impl::TileModificationValidity;
using ::Star::world_impl::validate_tile_modification;
using ::Star::world_impl::validate_tile_replacement;
using ::Star::world_impl::filter_tile_modifications;
using ::Star::world_impl::wind_level;
using ::Star::world_impl::breathable;
using ::Star::world_impl::light_level;
using ::Star::world_impl::get_interactive_in_range;
using ::Star::world_impl::can_reach_entity;
using ::Star::world_impl::liquid_level;
}  // namespace Star::world_impl
