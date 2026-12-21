import star.xx_hash;
import star.json;
import star.data_stream_extra;
import star.list;
import star.bi_map;
import std;
import star.game_types;
import star.material_types;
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
import star.format;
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
import star.world_tiles;

namespace Star {

bool WorldTile::is_connectable(TileLayer layer, bool materialOnly) const {
    if (layer == TileLayer::Foreground) {
        if (is_connectable_material(foreground))
            return true;
    } else {
        if (is_connectable_material(background))
            return true;
    }
    if (materialOnly)
        return false;

    if (layer == TileLayer::Foreground)
        return collision == CollisionKind::Block || collision == CollisionKind::Platform;
    else
        return false;
}

bool WorldTile::is_colliding(CollisionSet const& collisionSet) const {
    return Star::is_colliding(collision, collisionSet);
}

VersionNumber const ServerTile::CURRENT_SERIALIZATION_VERSION = 418;

ServerTile::ServerTile() : objectCollision(CollisionKind::None) {}

bool ServerTile::is_colliding(CollisionSet const& collisionSet) const {
    return Star::is_colliding(get_collision(), collisionSet);
}

std::expected<void, StarException> ServerTile::write(DataStream& ds) const {
    return snapshot().write(ds);
}

std::expected<void, StarException> ServerTile::Snapshot::write(DataStream& ds) const {
    auto result = ds << foreground << foregroundHueShift << foregroundColorVariant << foregroundMod
                     << foregroundModHueShift << background << backgroundHueShift
                     << backgroundColorVariant << backgroundMod << backgroundModHueShift << liquid
                     << std::bit_cast<float>(level) << std::bit_cast<float>(pressure) << source
                     << collision << dungeonId << blockBiomeIndex << environmentBiomeIndex
                     << biomeTransition << rootSource;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> ServerTile::read(DataStream& ds,
                                                    VersionNumber serializationVersion) {
    if (serializationVersion < 416 || serializationVersion > CURRENT_SERIALIZATION_VERSION)
        return std::unexpected(
            StarException::format("Cannot read ServerTile - serialization version {} incompatible "
                                  "with current version {}\n",
                                  serializationVersion, CURRENT_SERIALIZATION_VERSION));

    auto result = ds >> foreground >> foregroundHueShift >> foregroundColorVariant >>
                  foregroundMod >> foregroundModHueShift >> background >> backgroundHueShift >>
                  backgroundColorVariant >> backgroundMod >> backgroundModHueShift >>
                  liquid.liquid >> liquid.level >> liquid.pressure >> liquid.source >> collision >>
                  dungeonId >> blockBiomeIndex >> environmentBiomeIndex;
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (serializationVersion < 417) {
        biomeTransition = false;
    } else {
        auto transition = ds.read(biomeTransition);
        if (!transition)
            return std::unexpected(std::move(transition.error()));
    }
    if (serializationVersion < 418) {
        auto legacyRoot = ds.read<std::uint8_t>();
        if (!legacyRoot)
            return std::unexpected(std::move(legacyRoot.error()));
        rootSource = {};
    } else {
        auto source = ds.read(rootSource);
        if (!source)
            return std::unexpected(std::move(source.error()));
    }
    collisionCacheDirty = true;
    return {};
}

bool ServerTile::update_collision(CollisionKind kind) {
    auto before = get_collision();
    collision = kind;
    bool changed = before != get_collision();
    collisionCacheDirty |= changed;
    return changed;
}

bool ServerTile::update_object_collision(CollisionKind kind) {
    auto before = get_collision();
    objectCollision = kind;
    bool changed = before != get_collision();
    collisionCacheDirty |= changed;
    return changed;
}

CollisionKind ServerTile::get_collision() const {
    CollisionKind kind = collision;
    if (objectCollision != CollisionKind::None &&
        (objectCollision != CollisionKind::Platform || kind == CollisionKind::None)) {
        kind = objectCollision;
    }
    return kind;
}

PredictedTile::operator bool() const {
    return background || backgroundHueShift || backgroundPaint || backgroundMod ||
           backgroundModHueShift || foreground || foregroundHueShift || foregroundPaint ||
           foregroundMod || foregroundModHueShift || liquidRemainder || liquidDelta || collision;
}

namespace {
// Continue on success without materializing an intermediate result for an empty layer.
template <typename ReadNext>
[[gnu::always_inline]] inline std::expected<std::reference_wrapper<DataStream>, StarException>
read_net_tile_layer(DataStream& ds, MaterialId& material, MaterialHue& hue,
                    MaterialColorVariant& color, ModId& mod, MaterialHue& modHue,
                    ReadNext&& readNext) {
    if (auto read = ds >> material; !read)
        return read;
    if (material == 0) {
        material = EMPTY_MATERIAL_ID;
        hue = {};
        color = DEFAULT_MATERIAL_COLOR_VARIANT;
        mod = NO_MOD_ID;
        modHue = {};
    } else {
        if (auto appearance = ds >> hue >> color >> mod; !appearance)
            return appearance;
        if (mod == 0) {
            mod = NO_MOD_ID;
            modHue = {};
        } else if (auto hueRead = ds >> modHue; !hueRead) {
            return hueRead;
        }
    }
    return readNext();
}

[[gnu::always_inline]] inline std::expected<std::reference_wrapper<DataStream>, StarException>
write_net_tile_layer(DataStream& ds, MaterialId const& material, MaterialHue const& hue,
                     MaterialColorVariant const& color, ModId const& mod,
                     MaterialHue const& modHue) {
    if (material == EMPTY_MATERIAL_ID)
        return ds << MaterialId{0};

    if (auto appearance = ds << material << hue << color; !appearance)
        return std::unexpected(std::move(appearance.error()));
    if (mod == NO_MOD_ID)
        return ds << ModId{0};
    return ds << mod << modHue;
}
}  // namespace

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            NetTile& tile) {
    auto readState = [&]() -> std::expected<std::reference_wrapper<DataStream>, StarException> {
        auto state = ds >> tile.collision >> tile.blockBiomeIndex >> tile.environmentBiomeIndex >>
                     tile.liquid.liquid;
        if (!state)
            return std::unexpected(std::move(state.error()));
        if (tile.liquid.liquid != EMPTY_LIQUID_ID) {
            auto level = ds.read(tile.liquid.level);
            if (!level)
                return std::unexpected(std::move(level.error()));
        } else {
            tile.liquid.level = 0.0f;
        }
        auto dungeon = ds.vuread(tile.dungeonId);
        if (!dungeon)
            return std::unexpected(std::move(dungeon.error()));
        return std::ref(ds);
    };
    return read_net_tile_layer(ds, tile.background, tile.backgroundHueShift,
                               tile.backgroundColorVariant, tile.backgroundMod,
                               tile.backgroundModHueShift, [&] {
                                   return read_net_tile_layer(ds, tile.foreground,
                                                              tile.foregroundHueShift,
                                                              tile.foregroundColorVariant,
                                                              tile.foregroundMod,
                                                              tile.foregroundModHueShift,
                                                              readState);
                               });
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds,
                                                                            NetTile const& tile) {
    if (auto background = write_net_tile_layer(ds, tile.background, tile.backgroundHueShift,
                                               tile.backgroundColorVariant, tile.backgroundMod,
                                               tile.backgroundModHueShift);
        !background)
        return std::unexpected(std::move(background.error()));
    if (auto foreground = write_net_tile_layer(ds, tile.foreground, tile.foregroundHueShift,
                                               tile.foregroundColorVariant, tile.foregroundMod,
                                               tile.foregroundModHueShift);
        !foreground)
        return std::unexpected(std::move(foreground.error()));
    auto state = ds << tile.collision << tile.blockBiomeIndex << tile.environmentBiomeIndex
                    << tile.liquid.liquid;
    if (!state)
        return std::unexpected(std::move(state.error()));
    if (tile.liquid.liquid != EMPTY_LIQUID_ID) {
        auto level = ds.write(tile.liquid.level);
        if (!level)
            return std::unexpected(std::move(level.error()));
    }
    auto dungeon = ds.vuwrite(tile.dungeonId);
    if (!dungeon)
        return std::unexpected(std::move(dungeon.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            RenderTile& tile) {
    return ds >> tile.foreground >> tile.foregroundHueShift >> tile.foregroundMod >>
           tile.foregroundModHueShift >> tile.foregroundColorVariant >>
           tile.foregroundDamageLevel >> tile.foregroundDamageType >> tile.background >>
           tile.backgroundHueShift >> tile.backgroundMod >> tile.backgroundModHueShift >>
           tile.backgroundColorVariant >> tile.backgroundDamageLevel >> tile.backgroundDamageType >>
           tile.liquidId >> tile.liquidLevel;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RenderTile const& tile) {
    return ds << tile.foreground << tile.foregroundHueShift << tile.foregroundMod
              << tile.foregroundModHueShift << tile.foregroundColorVariant
              << tile.foregroundDamageLevel << tile.foregroundDamageType << tile.background
              << tile.backgroundHueShift << tile.backgroundMod << tile.backgroundModHueShift
              << tile.backgroundColorVariant << tile.backgroundDamageLevel
              << tile.backgroundDamageType << tile.liquidId << tile.liquidLevel;
}

}  // namespace Star
