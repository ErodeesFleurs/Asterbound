module;
import star.format;
import star.json;
import star.list;
import star.bi_map;
import star.multi_array;
import std;
import star.game_types;
import star.material_types;
import star.vector;
import star.set;
import star.thread;
import star.worker_pool;

import star.sector_array_2d;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.color;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.version;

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

namespace Star {

struct WorldTile {
    WorldTile();

    // Copy constructor and operator= do not preserve collision cache.
    WorldTile(WorldTile const& worldTile);
    WorldTile& operator=(WorldTile const& worldTile);

    MaterialId material(TileLayer layer) const;
    ModId mod(TileLayer layer) const;
    MaterialColorVariant material_color(TileLayer layer) const;
    CollisionKind get_collision() const;
    std::tuple<MaterialId, MaterialHue, MaterialColorVariant>
    material_and_color(TileLayer layer) const;
    bool is_connectable(TileLayer layer, bool materialOnly) const;
    bool is_colliding(CollisionSet const& collisionSet) const;

    MaterialId foreground;
    MaterialHue foregroundHueShift;
    ModId foregroundMod;
    MaterialHue foregroundModHueShift;
    MaterialColorVariant foregroundColorVariant;

    MaterialId background;
    MaterialHue backgroundHueShift;
    ModId backgroundMod;
    MaterialHue backgroundModHueShift;
    MaterialColorVariant backgroundColorVariant;

    // Same values as WorldTile::WorldTile(), for the paths that do not construct
    // a tile through it (the members used to be indeterminate there).
    CollisionKind collision = CollisionKind::Null;

    bool collisionCacheDirty = true;
    StaticList<CollisionBlock, CollisionGenerator::MAXIMUM_COLLISIONS_PER_SPACE> collisionCache;

    BiomeIndex blockBiomeIndex;
    BiomeIndex environmentBiomeIndex;

    bool biomeTransition = false;

    TileDamageStatus foregroundDamage;
    TileDamageStatus backgroundDamage;

    // If block is part of a dungeon then that affects spawns/drops,
    // as well as governing block protection
    DungeonId dungeonId;
};

struct ServerTile : public WorldTile {
    static VersionNumber const CURRENT_SERIALIZATION_VERSION;

    ServerTile();

    ServerTile(ServerTile const&) = default;
    ServerTile& operator=(ServerTile const&) = default;

    // Exactly the persisted fields, without collision geometry or runtime damage.
    // Float bits distinguish signed zero and preserve NaN payloads on comparison.
    struct Snapshot {
        MaterialId foreground;
        MaterialHue foregroundHueShift;
        MaterialColorVariant foregroundColorVariant;
        ModId foregroundMod;
        MaterialHue foregroundModHueShift;
        MaterialId background;
        MaterialHue backgroundHueShift;
        MaterialColorVariant backgroundColorVariant;
        ModId backgroundMod;
        MaterialHue backgroundModHueShift;
        LiquidId liquid;
        std::uint32_t level;
        std::uint32_t pressure;
        bool source;
        CollisionKind collision;
        DungeonId dungeonId;
        BiomeIndex blockBiomeIndex;
        BiomeIndex environmentBiomeIndex;
        bool biomeTransition;
        std::optional<Vec2I> rootSource;

        bool operator==(Snapshot const&) const = default;
        [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const;
    };

    Snapshot snapshot() const {
        return {foreground,
                foregroundHueShift,
                foregroundColorVariant,
                foregroundMod,
                foregroundModHueShift,
                background,
                backgroundHueShift,
                backgroundColorVariant,
                backgroundMod,
                backgroundModHueShift,
                liquid.liquid,
                std::bit_cast<std::uint32_t>(liquid.level),
                std::bit_cast<std::uint32_t>(liquid.pressure),
                liquid.source,
                collision,
                dungeonId,
                blockBiomeIndex,
                environmentBiomeIndex,
                biomeTransition,
                rootSource};
    }

    bool is_colliding(CollisionSet const& collisionSet) const;

    [[nodiscard]]
    std::expected<void, StarException> write(DataStream& ds) const;
    [[nodiscard]]
    std::expected<void, StarException> read(DataStream& ds, VersionNumber serializationVersion);

    // Update the stored input, returning whether the effective geometry changed.
    bool update_collision(CollisionKind kind);
    bool update_object_collision(CollisionKind kind);

    // Calculates the actually-used collision kind based on the tile and object collision kinds.
    CollisionKind get_collision() const;

    LiquidStore liquid;

    // If set, a plant or object is rooted to the tile and tile damage
    // should be redirected to this position
    std::optional<Vec2I> rootSource;

    // Do not serialize - calculated at runtime
    CollisionKind objectCollision;
};
using ServerTileSectorArray = TileSectorArray<ServerTile, WORLD_SECTOR_SIZE>;

struct ClientTile : public WorldTile {
    ClientTile();

    ClientTile(ClientTile const&) = default;
    ClientTile& operator=(ClientTile const&) = default;

    bool backgroundLightTransparent;
    bool foregroundLightTransparent;

    LiquidLevel liquid;

    float gravity;
};
using ClientTileSectorArray = TileSectorArray<ClientTile, WORLD_SECTOR_SIZE>;

// Tile structure to transfer all data from client to server
struct NetTile {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, NetTile& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, NetTile const& value);
    NetTile();

    MaterialId background;
    MaterialHue backgroundHueShift;
    MaterialColorVariant backgroundColorVariant;
    ModId backgroundMod;
    MaterialHue backgroundModHueShift;
    MaterialId foreground;
    MaterialHue foregroundHueShift;
    MaterialColorVariant foregroundColorVariant;
    ModId foregroundMod;
    MaterialHue foregroundModHueShift;
    CollisionKind collision = CollisionKind::Null;
    BiomeIndex blockBiomeIndex;
    BiomeIndex environmentBiomeIndex;
    LiquidNetUpdate liquid;
    DungeonId dungeonId;
};
[[nodiscard]]
std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            NetTile& tile);
[[nodiscard]]
std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds,
                                                                            NetTile const& tile);

// For storing predicted tile state.
struct PredictedTile {
    using Time = std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>;

    struct Paint {
        Time time;
        MaterialId material;
        MaterialColorVariant color;
        bool multiColor;

        void apply(MaterialId target, MaterialHue& hue, MaterialColorVariant& variant) const {
            if (target != material)
                return;
            hue = 0;
            if (multiColor)
                variant = color;
        }
    };

    Time time;
    std::optional<MaterialId> background;
    std::optional<MaterialHue> backgroundHueShift;
    std::optional<Paint> backgroundPaint;
    std::optional<ModId> backgroundMod;
    std::optional<MaterialHue> backgroundModHueShift;
    std::optional<MaterialId> foreground;
    std::optional<MaterialHue> foregroundHueShift;
    std::optional<Paint> foregroundPaint;
    std::optional<ModId> foregroundMod;
    std::optional<MaterialHue> foregroundModHueShift;
    std::optional<LiquidLevel> liquidRemainder;
    std::optional<LiquidLevel> liquidDelta;
    std::optional<CollisionKind> collision;

    operator bool() const;

    LiquidLevel effective_liquid(LiquidLevel authoritative) const {
        if (liquidRemainder)
            authoritative = *liquidRemainder;
        if (liquidDelta) {
            if (authoritative.liquid != liquidDelta->liquid)
                return *liquidDelta;
            authoritative.level += liquidDelta->level;
        }
        return authoritative;
    }

    template <typename Tile>
    void apply(Tile& tile) const {
        if (foreground) {
            tile.foreground = *foreground;
            tile.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        }
        if (foregroundMod)
            tile.foregroundMod = *foregroundMod;
        if (foregroundHueShift)
            tile.foregroundHueShift = *foregroundHueShift;
        if (foregroundModHueShift)
            tile.foregroundModHueShift = *foregroundModHueShift;

        if (foregroundPaint)
            foregroundPaint->apply(tile.foreground, tile.foregroundHueShift,
                                   tile.foregroundColorVariant);

        if (background) {
            tile.background = *background;
            tile.backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        }
        if (backgroundMod)
            tile.backgroundMod = *backgroundMod;
        if (backgroundHueShift)
            tile.backgroundHueShift = *backgroundHueShift;
        if (backgroundModHueShift)
            tile.backgroundModHueShift = *backgroundModHueShift;
        if (backgroundPaint)
            backgroundPaint->apply(tile.background, tile.backgroundHueShift,
                                   tile.backgroundColorVariant);
    }
};

// Just the parts of a tile that are used to render.  The members here are laid
// out specifically to avoid padding bytes so that a fast path can be taken
// when hashing for chunk render caching.
struct RenderTile {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, RenderTile& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, RenderTile const& value);
    MaterialId foreground;
    ModId foregroundMod;

    MaterialId background;
    ModId backgroundMod;

    MaterialHue foregroundHueShift;
    MaterialHue foregroundModHueShift;
    MaterialColorVariant foregroundColorVariant;
    TileDamageType foregroundDamageType;
    std::uint8_t foregroundDamageLevel;

    MaterialHue backgroundHueShift;
    MaterialHue backgroundModHueShift;
    MaterialColorVariant backgroundColorVariant;
    TileDamageType backgroundDamageType;
    std::uint8_t backgroundDamageLevel;

    LiquidId liquidId;
    std::uint8_t liquidLevel;
};
[[nodiscard]]
std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            RenderTile& tile);
[[nodiscard]]
std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds,
                                                                            RenderTile const& tile);

using RenderTileArray = MultiArray<RenderTile, 2>;

inline WorldTile::WorldTile()
    : foreground(NULL_MATERIAL_ID),
      foregroundHueShift(),
      foregroundMod(NO_MOD_ID),
      foregroundModHueShift(),
      foregroundColorVariant(DEFAULT_MATERIAL_COLOR_VARIANT),
      background(NULL_MATERIAL_ID),
      backgroundHueShift(),
      backgroundMod(NO_MOD_ID),
      backgroundModHueShift(),
      backgroundColorVariant(DEFAULT_MATERIAL_COLOR_VARIANT),
      blockBiomeIndex(),
      environmentBiomeIndex(),
      dungeonId(NO_DUNGEON_ID) {}

inline WorldTile::WorldTile(WorldTile const& worldTile) {
    *this = worldTile;
}

inline WorldTile& WorldTile::operator=(WorldTile const& worldTile) {
    foreground = worldTile.foreground;
    foregroundHueShift = worldTile.foregroundHueShift;
    foregroundMod = worldTile.foregroundMod;
    foregroundModHueShift = worldTile.foregroundModHueShift;
    foregroundColorVariant = worldTile.foregroundColorVariant;

    background = worldTile.background;
    backgroundHueShift = worldTile.backgroundHueShift;
    backgroundMod = worldTile.backgroundMod;
    backgroundModHueShift = worldTile.backgroundModHueShift;
    backgroundColorVariant = worldTile.backgroundColorVariant;

    // Don't bother copying collision cache
    collisionCacheDirty = true;

    collision = worldTile.collision;
    blockBiomeIndex = worldTile.blockBiomeIndex;
    environmentBiomeIndex = worldTile.environmentBiomeIndex;
    biomeTransition = worldTile.biomeTransition;

    foregroundDamage = worldTile.foregroundDamage;
    backgroundDamage = worldTile.backgroundDamage;

    dungeonId = worldTile.dungeonId;

    return *this;
}

inline MaterialId WorldTile::material(TileLayer layer) const {
    if (layer == TileLayer::Foreground)
        return foreground;
    else
        return background;
}

inline ModId WorldTile::mod(TileLayer layer) const {
    if (layer == TileLayer::Foreground)
        return foregroundMod;
    else
        return backgroundMod;
}

inline MaterialColorVariant WorldTile::material_color(TileLayer layer) const {
    if (layer == TileLayer::Foreground)
        return foregroundColorVariant;
    else
        return backgroundColorVariant;
}

inline CollisionKind WorldTile::get_collision() const {
    return collision;
}

inline std::tuple<MaterialId, MaterialHue, MaterialColorVariant>
WorldTile::material_and_color(TileLayer layer) const {
    if (layer == TileLayer::Foreground)
        return std::tuple<MaterialId, MaterialHue, MaterialColorVariant>{foreground,
                                                                         foregroundHueShift,
                                                                         foregroundColorVariant};
    else
        return std::tuple<MaterialId, MaterialHue, MaterialColorVariant>{background,
                                                                         backgroundHueShift,
                                                                         backgroundColorVariant};
}

inline ClientTile::ClientTile()
    : backgroundLightTransparent(true),
      foregroundLightTransparent(true),
      gravity() {}

inline NetTile::NetTile()
    : background(NULL_MATERIAL_ID),
      backgroundHueShift(),
      backgroundColorVariant(),
      backgroundMod(NO_MOD_ID),
      backgroundModHueShift(),
      foreground(NULL_MATERIAL_ID),
      foregroundHueShift(),
      foregroundColorVariant(),
      foregroundMod(NO_MOD_ID),
      foregroundModHueShift(),
      collision(),
      blockBiomeIndex(),
      environmentBiomeIndex(),
      dungeonId(NO_DUNGEON_ID) {}

}  // namespace Star

export module star.world_tiles;

export namespace Star {
using ::Star::WorldTile;
using ::Star::ServerTile;
using ::Star::ServerTileSectorArray;
using ::Star::ClientTile;
using ::Star::ClientTileSectorArray;
using ::Star::NetTile;
using ::Star::PredictedTile;
using ::Star::RenderTile;
using ::Star::RenderTileArray;
}  // namespace Star
