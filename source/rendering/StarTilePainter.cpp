#include <stddef.h>
import std;
import star.algorithm;
import star.json;
import star.json_extra;
import star.xx_hash;
import star.id_map;
import star.list;
import star.map;
import star.bi_map;
import star.data_stream;
import star.casting;
import star.strong_typedef;
import star.lexical_cast;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.image;
import star.game_types;
import star.material_types;
import star.math_common;
import star.vector;
import star.format;
import star.color;
import star.string;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.weighted_pool;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.perlin;

import star.tile_sector_array;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_block;
import star.item_descriptor;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.renderer;
import star.tile_painter;
import star.liquid_types;
import star.tile_damage;
import star.collision_generator;
import star.world_tiles;
import star.drawable;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.animation;
import star.particle;
import star.weather_types;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.material_render_profile;

import star.liquids_database;
import star.material_database;
import star.world_camera;

import star.tile_drawer;

import star.byte_array;
import star.static_random;
import star.matrix3;
namespace Star {

static_assert(std::is_standard_layout_v<RenderTile> &&
              std::has_unique_object_representations_v<RenderTile>);
static_assert(offsetof(RenderTile, liquidLevel) ==
              offsetof(RenderTile, liquidId) + sizeof(RenderTile::liquidId));

TilePainter::TilePainter(Root& root, std::shared_ptr<Renderer> renderer)
    : TileDrawer(root),
      renderer_(std::move(renderer)),
      textureCache_(root.presentation_random()),
      terrainChunkCache_(root.presentation_random()),
      liquidChunkCache_(root.presentation_random()) {
    constexpr std::size_t HASH_WIDTH =
        RENDER_CHUNK_SIZE + 2 * MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE;
    terrainHashBuffer_.resize(HASH_WIDTH * HASH_WIDTH * offsetof(RenderTile, liquidId));
    liquidHashBuffer_.resize(HASH_WIDTH * HASH_WIDTH *
                             (sizeof(RenderTile::liquidId) + sizeof(RenderTile::liquidLevel) + 1));
}

std::expected<std::shared_ptr<TilePainter>, StarException>
TilePainter::create(Root& root, std::shared_ptr<Renderer> renderer) {
    auto painter = std::shared_ptr<TilePainter>(new TilePainter(root, std::move(renderer)));
    auto initialized = painter->initialize_tile_drawer();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto textureGroup = painter->renderer_->create_texture_group(TextureGroupSize::Large);
    if (!textureGroup)
        return std::unexpected(std::move(textureGroup.error()));
    painter->textureGroup_ = std::move(*textureGroup);

    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto chunkTimeoutJson = (*assets)->json("/rendering.config:chunkCacheTimeout");
    if (!chunkTimeoutJson)
        return std::unexpected(std::move(chunkTimeoutJson.error()));
    auto chunkTimeout = chunkTimeoutJson->to_int();
    if (!chunkTimeout)
        return std::unexpected(std::move(chunkTimeout.error()));
    painter->terrainChunkCache_.set_time_to_live(std::chrono::milliseconds(*chunkTimeout));
    painter->terrainChunkCache_.set_time_smear(
        std::chrono::milliseconds(static_cast<int>(*chunkTimeout / 4)));
    painter->liquidChunkCache_.set_time_to_live(std::chrono::milliseconds(*chunkTimeout));
    painter->liquidChunkCache_.set_time_smear(
        std::chrono::milliseconds(static_cast<int>(*chunkTimeout / 4)));

    auto textureTimeoutJson = (*assets)->json("/rendering.config:textureTimeout");
    if (!textureTimeoutJson)
        return std::unexpected(std::move(textureTimeoutJson.error()));
    auto textureTimeout = textureTimeoutJson->to_int();
    if (!textureTimeout)
        return std::unexpected(std::move(textureTimeout.error()));
    painter->textureCache_.set_time_to_live(std::chrono::milliseconds(*textureTimeout));

    auto liquids = root.liquids_database();
    if (!liquids)
        return std::unexpected(std::move(liquids.error()));
    for (auto const& liquid : (*liquids)->all_liquid_settings()) {
        auto texturePath = liquid.config.get_string("texture");
        if (!texturePath)
            return std::unexpected(std::move(texturePath.error()));
        auto image = (*assets)->image(*texturePath);
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto texture = painter->renderer_->create_texture(**image, TextureAddressing::Wrap);
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        auto colorJson = liquid.config.get("color");
        if (!colorJson)
            return std::unexpected(std::move(colorJson.error()));
        auto color = json_to_color(*colorJson);
        if (!color)
            return std::unexpected(std::move(color.error()));
        auto bottomLightJson = liquid.config.get("bottomLightMix");
        if (!bottomLightJson)
            return std::unexpected(std::move(bottomLightJson.error()));
        auto bottomLight = json_to_color(*bottomLightJson);
        if (!bottomLight)
            return std::unexpected(std::move(bottomLight.error()));
        auto movement = liquid.config.get_float("textureMovementFactor");
        if (!movement)
            return std::unexpected(std::move(movement.error()));
        auto stored =
            painter->liquids_.set(liquid.id, LiquidInfo{std::move(*texture), color->to_rgba(),
                                                        bottomLight->to_rgb_f(), *movement});
        if (!stored)
            return std::unexpected(std::move(stored.error()));
    }
    return painter;
}

std::expected<void, StarException> TilePainter::upload_lighting(WorldRenderData& renderData) {
    auto const& origin = renderData.lightMinPosition;
    auto const size = renderData.lightMap.size();
    auto const range = RectI::with_size(origin, Vec2I(size));
    auto pixels = renderData.lightMap.span();
    auto restore = make_scope_exit([&] {
        // Several previews, and then liquid tint, can edit the same texel.
        for (auto const& edit : lightEdits_ | std::views::reverse)
            std::ranges::copy(edit.original, pixels.subspan(edit.channel, 3).begin());
        lightEdits_.clear();
    });
    auto edit = [&](std::size_t channel, Vec3F const& original, Vec3F const& value) {
        if (value != original) {
            lightEdits_.push_back({channel, original});
            std::ranges::copy(value, pixels.subspan(channel, 3).begin());
        }
    };
    auto channel_at = [&](Vec2I const& index) {
        return (std::size_t(index.y()) * size.x() + index.x()) * 3;
    };
    auto color_at = [&](std::size_t channel) {
        return Vec3F(pixels[channel], pixels[channel + 1], pixels[channel + 2]);
    };
    for (auto const& preview : renderData.lightPreviews) {
        if (!preview.color)
            continue;
        Vec2I index(renderData.geometry.pdiff(preview.position.x(), origin.x()),
                    preview.position.y() - origin.y());
        if (index.x() >= 0 && index.x() < static_cast<int>(size.x()) && index.y() >= 0 &&
            index.y() < static_cast<int>(size.y())) {
            auto channel = channel_at(index);
            edit(channel, color_at(channel), Color::rgb_bytes_to_float(*preview.color));
        }
    }

    auto adjusted =
        for_each_render_tile(renderData, range,
                             [&](Vec2I const& pos,
                                 RenderTile const& tile) -> std::expected<void, StarException> {
                                 float drawLevel =
                                     liquid_draw_level_(byte_to_float(tile.liquidLevel));
                                 if (drawLevel == 0.0f)
                                     return {};
                                 auto liquid = liquids_.at(tile.liquidId);
                                 if (!liquid)
                                     return std::unexpected(std::move(liquid.error()));

                                 auto channel = channel_at(pos - origin);
                                 auto value = color_at(channel);
                                 float darkness = (1.f - value.sum() / 3.0f) * drawLevel;
                                 edit(channel, value,
                                      value.piecewise_multiply(Vec3F::filled(1.f - darkness) +
                                                               liquid->get().bottomLightMix *
                                                                   darkness));
                                 return {};
                             });
    if (!adjusted)
        return adjusted;
    // Both native and threaded backends consume the ImageView before returning.
    return renderer_->set_effect_texture("lightMap", renderData.lightMap);
}

std::expected<void, StarException> TilePainter::setup(WorldCamera const& camera,
                                                      WorldRenderData& renderData) {
    auto cameraCenter = camera.center_world_position();
    if (lastCameraCenter_)
        cameraPan_ = renderData.geometry.diff(cameraCenter, *lastCameraCenter_);
    lastCameraCenter_ = cameraCenter;

    //Kae: Padded by one to fix culling issues with certain tile pieces at chunk borders, such as grass.
    RectI chunkRange =
        RectI::integral(RectF(camera.world_tile_rect().padded(1)).scaled(1.0f / RENDER_CHUNK_SIZE));

    std::size_t chunks = chunkRange.volume();
    setupTerrainChunks_.resize(chunks);
    setupLiquidChunks_.resize(chunks);

    // Keep the previous pending frame intact on failure, but retain the staging
    // storage between frames instead of allocating two lists on every cache hit.
    auto prepared = [&]() -> std::expected<void, StarException> {
        std::size_t i = 0;
        for (int x = chunkRange.x_min(); x < chunkRange.x_max(); ++x) {
            for (int y = chunkRange.y_min(); y < chunkRange.y_max(); ++y) {
                std::size_t index = i++;
                auto hashes = chunk_hashes_(renderData, {x, y});
                if (!hashes)
                    return std::unexpected(std::move(hashes.error()));
                auto terrain = get_terrain_chunk_(renderData, {x, y}, hashes->first);
                if (!terrain)
                    return std::unexpected(std::move(terrain.error()));
                auto liquid = get_liquid_chunk_(renderData, {x, y}, hashes->second);
                if (!liquid)
                    return std::unexpected(std::move(liquid.error()));
                setupTerrainChunks_[index] = std::move(*terrain);
                setupLiquidChunks_[index] = std::move(*liquid);
            }
        }
        pendingTerrainChunks_.swap(setupTerrainChunks_);
        pendingLiquidChunks_.swap(setupLiquidChunks_);
        return {};
    }();
    setupTerrainChunks_.clear();
    setupLiquidChunks_.clear();
    setupTextures_.clear();
    return prepared;
}

Mat3F TilePainter::tile_transformation(WorldCamera const& camera) {
    auto const screenMin = camera.world_screen_rect().min();
    auto const tileMin = screenMin.floor();
    float const scale = TILE_PIXELS * camera.pixel_ratio();
    // Translate to the tile origin, scale, then apply the sub-tile screen offset.
    auto const offset = (tileMin - screenMin) * scale;
    auto const translation = -tileMin * scale + offset;
    return Mat3F(scale, 0, translation.x(), 0, scale, translation.y(), 0, 0, 1);
}

std::expected<void, StarException> TilePainter::render_background(Mat3F const& transformation) {
    return render_terrain_chunks_(transformation, TerrainLayer::Background);
}

std::expected<void, StarException> TilePainter::render_midground(Mat3F const& transformation) {
    return render_terrain_chunks_(transformation, TerrainLayer::Midground);
}

std::expected<void, StarException> TilePainter::render_liquid(Mat3F const& transformation) {
    for (auto const& chunk : pendingLiquidChunks_) {
        for (auto const& p : *chunk) {
            auto rendered = renderer_->render_buffer(p.second, transformation);
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
        }
    }

    return renderer_->flush();
}

std::expected<void, StarException> TilePainter::render_foreground(Mat3F const& transformation) {
    return render_terrain_chunks_(transformation, TerrainLayer::Foreground);
}

void TilePainter::cleanup() {
    pendingTerrainChunks_.clear();
    pendingLiquidChunks_.clear();

    textureCache_.cleanup();
    terrainChunkCache_.cleanup();
    liquidChunkCache_.cleanup();
}

std::size_t TilePainter::TextureKeyHash::operator()(TextureKey const& key) const {
    if (std::holds_alternative<MaterialPieceTextureKey>(key))
        return hash_of(static_cast<std::uint8_t>(key.index()),
                       std::get<MaterialPieceTextureKey>(key));
    else
        return hash_of(static_cast<std::uint8_t>(key.index()), std::get<AssetTextureKey>(key));
}

std::expected<std::pair<TilePainter::ChunkHash, TilePainter::ChunkHash>, StarException>
TilePainter::chunk_hashes_(WorldRenderData const& renderData, Vec2I chunkIndex) {
    constexpr int CHUNK_SIZE = RENDER_CHUNK_SIZE;
    constexpr int HALO = MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE;
    constexpr int MIN_CHUNK = (std::numeric_limits<int>::min() + HALO) / CHUNK_SIZE;
    constexpr int MAX_CHUNK = (std::numeric_limits<int>::max() - HALO - CHUNK_SIZE) / CHUNK_SIZE;
    if (chunkIndex.x() < MIN_CHUNK || chunkIndex.x() > MAX_CHUNK || chunkIndex.y() < MIN_CHUNK ||
        chunkIndex.y() > MAX_CHUNK)
        return std::unexpected(StarException("Tile painter chunk halo exceeds coordinate range"));

    constexpr std::size_t TERRAIN_BYTES = offsetof(RenderTile, liquidId);
    constexpr std::size_t LIQUID_BYTES =
        sizeof(RenderTile::liquidId) + sizeof(RenderTile::liquidLevel);
    auto terrainBuffer = terrainHashBuffer_.span();
    auto liquidBuffer = liquidHashBuffer_.span();
    constexpr int WIDTH = CHUNK_SIZE + 2 * HALO;
    auto const origin = chunkIndex * CHUNK_SIZE - Vec2I::filled(HALO);
    auto writeTile = [&](std::size_t slot, RenderTile const& tile) {
        std::memcpy(terrainBuffer.data() + slot * TERRAIN_BYTES, &tile, TERRAIN_BYTES);
        auto liquid = liquidBuffer.subspan(slot * (LIQUID_BYTES + 1), LIQUID_BYTES + 1);
        std::memcpy(liquid.data(), &tile.liquidId, LIQUID_BYTES);
        liquid[LIQUID_BYTES] = tile.foreground == EMPTY_MATERIAL_ID;
    };

    auto const& tiles = renderData.tiles;
    auto const period = renderData.geometry.width();
    auto const x0 =
        std::int64_t{renderData.geometry.pdiff(origin.x(), renderData.tileMinPosition.x())};
    auto const y0 = std::int64_t{origin.y()} - renderData.tileMinPosition.y();
    // Full columns need neither clipping nor wrapping. Keep the fixed-size inner
    // loop visible to the compiler; this is also the all-cache-hit frame path.
    if (x0 >= 0 && y0 >= 0 && std::cmp_less_equal(x0 + WIDTH, tiles.extent(0)) &&
        std::cmp_less_equal(y0 + WIDTH, tiles.extent(1)) && (!period || x0 + WIDTH <= period)) {
        auto storage = tiles.elements();
        for (int x = 0; x < WIDTH; ++x) {
            auto column = storage.subspan(static_cast<std::size_t>(x0 + x) * tiles.extent(1) +
                                              static_cast<std::size_t>(y0),
                                          WIDTH);
            for (int y = 0; y < WIDTH; ++y)
                writeTile(x * WIDTH + y, column[y]);
        }
    } else {
        // A slot always describes the same world coordinate, even across a seam
        // or where the snapshot has no tile. Use the renderer's point sampler.
        for (int x = 0; x < WIDTH; ++x)
            for (int y = 0; y < WIDTH; ++y)
                writeTile(x * WIDTH + y, get_render_tile_(renderData, origin + Vec2I{x, y}));
    }
    return std::pair{xx_hash3(terrainBuffer), xx_hash3(liquidBuffer)};
}

std::expected<void, StarException> TilePainter::render_terrain_chunks_(Mat3F const& transformation,
                                                                       TerrainLayer terrainLayer) {
    auto clear = make_scope_exit([&] { terrainSubmissions_.clear(); });
    for (std::size_t i = 0; i < pendingTerrainChunks_.size(); ++i) {
        auto const& layer = (*pendingTerrainChunks_[i])[static_cast<std::size_t>(terrainLayer)];
        for (auto const& [z, buffer] : layer)
            terrainSubmissions_.push_back({z, i, std::cref(buffer)});
    }
    std::ranges::sort(terrainSubmissions_, [](auto const& a, auto const& b) {
        return std::tie(a.z, a.chunkOrder) < std::tie(b.z, b.chunkOrder);
    });

    for (auto const& entry : terrainSubmissions_) {
        auto rendered = renderer_->render_buffer(entry.buffer.get(), transformation);
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
    }

    return renderer_->flush();
}

std::expected<std::shared_ptr<TilePainter::TerrainChunk const>, StarException>
TilePainter::get_terrain_chunk_(WorldRenderData& renderData, Vec2I chunkIndex, ChunkHash hash) {
    // Material and mod variants use wrapped X, independently of the tile hash.
    TerrainChunkKey const chunkKey{chunkIndex, hash, renderData.geometry.width()};
    auto cached =
        terrainChunkCache_
            .get(chunkKey,
                 [&](auto const&)
                     -> std::expected<std::shared_ptr<TerrainChunk const>, StarException> {
                     auto assets = root_.assets();
                     if (!assets)
                         return std::unexpected(std::move(assets.error()));
                     auto materialDatabase = root_.material_database();
                     if (!materialDatabase)
                         return std::unexpected(std::move(materialDatabase.error()));
                     TerrainPrimitives terrainPrimitives;
                     // Matching appends to this per-chunk scratch list. Reuse its capacity
                     // across tiles/layers; the material catalog owns every borrowed piece.
                     MaterialPieceResultList pieces;

                     RectI tileRange = RectI::with_size(chunkIndex * RENDER_CHUNK_SIZE,
                                                        Vec2I::filled(RENDER_CHUNK_SIZE));
                     for (int x = tileRange.x_min(); x < tileRange.x_max(); ++x) {
                         for (int y = tileRange.y_min(); y < tileRange.y_max(); ++y) {
                             Vec2I pos{x, y};
                             auto const& tile = get_render_tile_(renderData, pos);
                             auto front = produce_terrain_primitives_(terrainPrimitives, pieces,
                                                                      TileLayer::Foreground, tile,
                                                                      pos, renderData, *assets,
                                                                      **materialDatabase);
                             if (!front)
                                 return std::unexpected(std::move(front.error()));
                             if (!*front) {
                                 auto background =
                                     produce_terrain_primitives_(terrainPrimitives, pieces,
                                                                 TileLayer::Background, tile, pos,
                                                                 renderData, *assets,
                                                                 **materialDatabase);
                                 if (!background)
                                     return std::unexpected(std::move(background.error()));
                             }
                         }
                     }

                     auto chunk = std::make_shared<TerrainChunk>();

                     for (std::size_t i = 0; i < terrainPrimitives.size(); ++i) {
                         auto& primitives = terrainPrimitives[i];
                         auto& buffers = (*chunk)[i];
                         buffers.reserve(primitives.size());
                         for (auto&& [zLevel, quads] : primitives) {
                             auto rb = renderer_->create_render_buffer();
                             if (!rb)
                                 return std::unexpected(std::move(rb.error()));
                             auto populated = (*rb)->set(quads);
                             if (!populated)
                                 return std::unexpected(std::move(populated.error()));
                             buffers.emplace_back(zLevel, std::move(*rb));
                         }
                     }

                     return std::shared_ptr<TerrainChunk const>(std::move(chunk));
                 });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    return cached->get();
}

std::expected<std::shared_ptr<TilePainter::LiquidChunk const>, StarException>
TilePainter::get_liquid_chunk_(WorldRenderData& renderData, Vec2I chunkIndex, ChunkHash hash) {
    std::pair<Vec2I, ChunkHash> chunkKey = {chunkIndex, hash};
    auto cached =
        liquidChunkCache_
            .get(chunkKey,
                 [&](auto const&)
                     -> std::expected<std::shared_ptr<LiquidChunk const>, StarException> {
                     HashMap<LiquidId, List<RenderPrimitive>> liquidPrimitives;

                     RectI tileRange = RectI::with_size(chunkIndex * RENDER_CHUNK_SIZE,
                                                        Vec2I::filled(RENDER_CHUNK_SIZE));
                     for (int x = tileRange.x_min(); x < tileRange.x_max(); ++x) {
                         for (int y = tileRange.y_min(); y < tileRange.y_max(); ++y) {
                             auto produced =
                                 produce_liquid_primitives_(liquidPrimitives, {x, y}, renderData);
                             if (!produced)
                                 return std::unexpected(std::move(produced.error()));
                         }
                     }

                     auto chunk = std::make_shared<LiquidChunk>();

                     for (auto&& p : liquidPrimitives) {
                         auto rb = renderer_->create_render_buffer();
                         if (!rb)
                             return std::unexpected(std::move(rb.error()));
                         auto populated = (*rb)->set(p.second);
                         if (!populated)
                             return std::unexpected(std::move(populated.error()));
                         chunk->set(p.first, std::move(*rb));
                     }

                     return std::shared_ptr<LiquidChunk const>(std::move(chunk));
                 });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    return cached->get();
}

std::expected<TexturePtr, StarException>
TilePainter::setup_texture_(std::shared_ptr<Image const> const& image) {
    auto cached = setupTextures_.find(image);
    if (cached != setupTextures_.end())
        return cached->second;
    auto texture = textureGroup_->create(*image);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    setupTextures_.insert(image, *texture);
    return std::move(*texture);
}

std::expected<bool, StarException> TilePainter::produce_terrain_primitives_(
    TerrainPrimitives& layers, MaterialPieceResultList& pieces, TileLayer tileLayer,
    RenderTile const& tile, Vec2I const& pos, WorldRenderData const& renderData,
    std::shared_ptr<Assets const> const& assets, MaterialDatabase const& materialDatabase) {
    bool isBackground = tileLayer == TileLayer::Background;
    auto material = isBackground ? tile.background : tile.foreground;
    auto collisionKind = materialDatabase.material_collision_kind(material);
    if (!collisionKind)
        return std::unexpected(std::move(collisionKind.error()));
    bool isBlock = BLOCK_COLLISION_SET.contains(*collisionKind);
    auto terrainLayer = isBackground
                            ? TerrainLayer::Background
                            : (isBlock ? TerrainLayer::Foreground : TerrainLayer::Midground);
    auto& primitives = layers[static_cast<std::size_t>(terrainLayer)];

    auto materialHue = isBackground ? tile.backgroundHueShift : tile.foregroundHueShift;
    auto colorVariant = isBackground ? tile.backgroundColorVariant : tile.foregroundColorVariant;
    auto mod = isBackground ? tile.backgroundMod : tile.foregroundMod;
    auto modHue = isBackground ? tile.backgroundModHueShift : tile.foregroundModHueShift;
    auto damageLevel =
        byte_to_float(isBackground ? tile.backgroundDamageLevel : tile.foregroundDamageLevel);
    auto damageType = isBackground ? tile.backgroundDamageType : tile.foregroundDamageType;
    auto const& color = isBackground ? backgroundLayerColor_ : foregroundLayerColor_;
    bool occlude = false;

    auto drawProfile = [&](MaterialRenderProfile const& profile, MaterialId id, MaterialHue hue,
                           std::uint32_t variance,
                           bool isMod) -> std::expected<void, StarException> {
        pieces.clear();
        auto matching = determine_matching_pieces(pieces, std::ref(occlude), materialDatabase,
                                                  profile, renderData, pos, tileLayer, isMod);
        if (!matching)
            return std::unexpected(std::move(matching.error()));
        if (pieces.empty())
            return {};

        auto selectedColor = profile.world_color_variant(colorVariant);
        // Wrapping an 8-bit color index cannot produce a larger slot.
        auto directiveSlot =
            static_cast<MaterialColorVariant>(profile.color_directive_slot(selectedColor));
        std::optional<std::reference_wrapper<List<RenderPrimitive>>> quads;
        for (auto const& [pieceRef, offset] : pieces) {
            auto const& piece = pieceRef.get();
            auto cached =
                textureCache_.get(MaterialPieceTextureKey(piece.pieceId, id, hue, directiveSlot,
                                                          isMod),
                                  [&](auto const&) -> std::expected<TexturePtr, StarException> {
                                      AssetPath path =
                                          hue == 0 ? piece.texture
                                                   : Star::format("{}?hueshift={}", piece.texture,
                                                                  material_hue_to_degrees(hue));
                                      if (!profile.colorDirectives.empty())
                                          path.directives += profile.colorDirectives[directiveSlot];
                                      auto image = assets->image(path);
                                      if (!image)
                                          return std::unexpected(std::move(image.error()));
                                      return setup_texture_(*image);
                                  });
            if (!cached)
                return std::unexpected(std::move(cached.error()));
            // The texture lookup can still fail when a piece has no world rectangle.
            auto rectangle = piece.world_rectangle(variance, selectedColor);
            if (!rectangle)
                continue;
            auto const& textureCoords = rectangle->get();
            auto worldCoords = RectF::with_size(offset / TILE_PIXELS + Vec2F(pos),
                                                textureCoords.size() / TILE_PIXELS);
            if (!quads) {
                auto zLevel = isMod ? mod_z_level_(profile.zLevel, id, hue, selectedColor)
                                    : material_z_level_(profile.zLevel, id, hue, selectedColor);
                quads = std::ref(primitives[zLevel]);
            }
            quads->get().emplace_back(std::in_place_type_t<RenderQuad>(), cached->get(),
                                      worldCoords.min(), textureCoords.min(),
                                      Vec2F(worldCoords.x_max(), worldCoords.y_min()),
                                      Vec2F(textureCoords.x_max(), textureCoords.y_min()),
                                      worldCoords.max(), textureCoords.max(),
                                      Vec2F(worldCoords.x_min(), worldCoords.y_max()),
                                      Vec2F(textureCoords.x_min(), textureCoords.y_max()), color,
                                      1.0f);
        }
        return {};
    };

    auto materialProfile = materialDatabase.material_render_profile(material);
    if (materialProfile) {
        auto const& profile = materialProfile->get();
        occlude = profile.occludesBehind;
        auto variance = static_random_u32(renderData.geometry.xwrap(pos[0]), pos[1],
                                          static_cast<int>(terrainLayer), "main");
        auto drawn = drawProfile(profile, material, materialHue, variance, false);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }

    if (auto modProfile = materialDatabase.mod_render_profile(mod)) {
        auto variance = static_random_u32(renderData.geometry.xwrap(pos[0]), pos[1],
                                          static_cast<int>(terrainLayer), "mod");
        auto drawn = drawProfile(modProfile->get(), mod, modHue, variance, true);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }

    if (materialProfile && damageLevel > 0 && isBlock) {
        auto crackingImage = materialProfile->get().damage_image(damageLevel, damageType);
        if (!crackingImage)
            return std::unexpected(std::move(crackingImage.error()));

        auto cached =
            textureCache_.get(AssetTextureKey(crackingImage->get().first),
                              [&](auto const&) -> std::expected<TexturePtr, StarException> {
                                  auto image = assets->image(crackingImage->get().first);
                                  if (!image)
                                      return std::unexpected(std::move(image.error()));
                                  return setup_texture_(*image);
                              });
        if (!cached)
            return std::unexpected(std::move(cached.error()));
        TexturePtr texture = cached->get();

        Vec2F textureSize(texture->size());
        RectF textureCoords = RectF::with_size(Vec2F(), textureSize);
        RectF worldCoords = RectF::with_size(crackingImage->get().second / TILE_PIXELS + Vec2F(pos),
                                             textureCoords.size() / TILE_PIXELS);

        auto& quads = primitives[damage_z_level_()];
        quads.emplace_back(std::in_place_type_t<RenderQuad>(), std::move(texture),
                           worldCoords.min(), textureCoords.min(),
                           Vec2F(worldCoords.x_max(), worldCoords.y_min()),
                           Vec2F(textureCoords.x_max(), textureCoords.y_min()), worldCoords.max(),
                           textureCoords.max(), Vec2F(worldCoords.x_min(), worldCoords.y_max()),
                           Vec2F(textureCoords.x_min(), textureCoords.y_max()), color, 1.0f);
    }

    return occlude;
}

std::expected<void, StarException>
TilePainter::produce_liquid_primitives_(HashMap<LiquidId, List<RenderPrimitive>>& primitives,
                                        Vec2I const& pos, WorldRenderData const& renderData) {
    RenderTile const& tile = get_render_tile_(renderData, pos);

    float drawLevel = liquid_draw_level_(byte_to_float(tile.liquidLevel));
    if (drawLevel <= 0.0f)
        return {};

    RenderTile const& tileBottom = get_render_tile_(renderData, pos - Vec2I(0, 1));
    float bottomDrawLevel = liquid_draw_level_(byte_to_float(tileBottom.liquidLevel));

    RectF worldRect;
    if (tileBottom.foreground == EMPTY_MATERIAL_ID && bottomDrawLevel < 1.0f)
        worldRect = RectF::with_size(Vec2F(pos), Vec2F::filled(1.0f)).expanded(drawLevel);
    else
        worldRect = RectF::with_size(Vec2F(pos), Vec2F(1.0f, drawLevel));

    auto texRect = worldRect.scaled(TILE_PIXELS);

    auto liquid = liquids_.at(tile.liquidId);
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    primitives[tile.liquidId].emplace_back(std::in_place_type_t<RenderQuad>(),
                                           liquid->get().texture, worldRect.min(), texRect.min(),
                                           Vec2F(worldRect.x_max(), worldRect.y_min()),
                                           Vec2F(texRect.x_max(), texRect.y_min()), worldRect.max(),
                                           texRect.max(),
                                           Vec2F(worldRect.x_min(), worldRect.y_max()),
                                           Vec2F(texRect.x_min(), texRect.y_max()),
                                           liquid->get().color, 1.0f);
    return {};
}

float TilePainter::liquid_draw_level_(float liquidLevel) const {
    return std::clamp((liquidLevel - liquidDrawLevels_[0]) /
                          (liquidDrawLevels_[1] - liquidDrawLevels_[0]),
                      0.0f, 1.0f);
}

}  // namespace Star
