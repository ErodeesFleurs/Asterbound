#include <stddef.h>
import std;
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

std::expected<void, StarException> TilePainter::adjust_lighting(WorldRenderData& renderData) const {
    RectI lightRange =
        RectI::with_size(renderData.lightMinPosition, Vec2I(renderData.lightMap.size()));
    return for_each_render_tile(renderData, lightRange,
                                [&](Vec2I const& pos,
                                    RenderTile const& tile) -> std::expected<void, StarException> {
                                    // Only adjust lighting for tiles with liquid above the draw threshold
                                    float drawLevel =
                                        liquid_draw_level_(byte_to_float(tile.liquidLevel));
                                    if (drawLevel == 0.0f)
                                        return {};

                                    auto lightIndex = Vec2U(pos - renderData.lightMinPosition);
                                    auto lightValue =
                                        renderData.lightMap.get(lightIndex.x(), lightIndex.y());
                                    if (!lightValue)
                                        return std::unexpected(std::move(lightValue.error()));

                                    auto liquid = liquids_.at(tile.liquidId);
                                    if (!liquid)
                                        return std::unexpected(std::move(liquid.error()));
                                    float darknessLevel =
                                        (1.f - (lightValue->sum() / 3.0f)) * drawLevel;
                                    auto adjusted = lightValue->piecewise_multiply(
                                        Vec3F::filled(1.f - darknessLevel) +
                                        liquid->get().bottomLightMix * darknessLevel);

                                    return renderData.lightMap.set(lightIndex.x(), lightIndex.y(),
                                                                   adjusted);
                                });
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

std::expected<void, StarException> TilePainter::render_background(WorldCamera const& camera) {
    return render_terrain_chunks_(camera, TerrainLayer::Background);
}

std::expected<void, StarException> TilePainter::render_midground(WorldCamera const& camera) {
    return render_terrain_chunks_(camera, TerrainLayer::Midground);
}

std::expected<void, StarException> TilePainter::render_liquid(WorldCamera const& camera) {
    Mat3F transformation = Mat3F::identity();
    transformation.translate(-Vec2F(camera.world_tile_rect().min()));
    transformation.scale(TILE_PIXELS * camera.pixel_ratio());
    transformation.translate(camera.tile_min_screen());

    for (auto const& chunk : pendingLiquidChunks_) {
        for (auto const& p : *chunk) {
            auto rendered = renderer_->render_buffer(p.second, transformation);
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
        }
    }

    return renderer_->flush();
}

std::expected<void, StarException> TilePainter::render_foreground(WorldCamera const& camera) {
    return render_terrain_chunks_(camera, TerrainLayer::Foreground);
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
    constexpr std::size_t TERRAIN_BYTES = offsetof(RenderTile, liquidId);
    constexpr std::size_t LIQUID_BYTES =
        sizeof(RenderTile::liquidId) + sizeof(RenderTile::liquidLevel);
    auto terrainBuffer = terrainHashBuffer_.span();
    auto liquidBuffer = liquidHashBuffer_.span();
    std::size_t terrainOffset = 0;
    std::size_t liquidOffset = 0;
    RectI tileRange =
        RectI::with_size(chunkIndex * RENDER_CHUNK_SIZE, Vec2I::filled(RENDER_CHUNK_SIZE))
            .padded(MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE);
    auto traversed =
        for_each_render_tile(renderData, tileRange,
                             [&](Vec2I const&,
                                 RenderTile const& tile) -> std::expected<void, StarException> {
                                 // Preserve terrain bytes and traversal order exactly. Both fixed-capacity
                                 // scratch buffers are sized at construction; no per-tile growth is needed.
                                 std::memcpy(terrainBuffer.subspan(terrainOffset, TERRAIN_BYTES)
                                                 .data(),
                                             &tile, TERRAIN_BYTES);
                                 terrainOffset += TERRAIN_BYTES;
                                 std::memcpy(liquidBuffer.subspan(liquidOffset, LIQUID_BYTES)
                                                 .data(),
                                             &tile.liquidId, LIQUID_BYTES);
                                 liquidOffset += LIQUID_BYTES;
                                 // Liquid geometry depends on whether the tile immediately below is empty.
                                 // Include only that foreground property, not material identity/mod/hue.
                                 liquidBuffer[liquidOffset++] =
                                     tile.foreground == EMPTY_MATERIAL_ID;
                                 return {};
                             });
    if (!traversed)
        return std::unexpected(std::move(traversed.error()));
    return std::pair{xx_hash3(terrainBuffer.first(terrainOffset)),
                     xx_hash3(liquidBuffer.first(liquidOffset))};
}

std::expected<void, StarException> TilePainter::render_terrain_chunks_(WorldCamera const& camera,
                                                                       TerrainLayer terrainLayer) {
    Map<QuadZLevel, List<std::shared_ptr<RenderBuffer>>> zOrderBuffers;
    for (auto const& chunk : pendingTerrainChunks_) {
        if (auto layer = chunk->find_ref(terrainLayer)) {
            for (auto const& pair : layer->get())
                zOrderBuffers[pair.first].push_back(pair.second);
        }
    }

    Mat3F transformation = Mat3F::identity();
    transformation.translate(-Vec2F(camera.world_tile_rect().min()));
    transformation.scale(TILE_PIXELS * camera.pixel_ratio());
    transformation.translate(camera.tile_min_screen());

    for (auto const& pair : zOrderBuffers) {
        for (auto const& buffer : pair.second) {
            auto rendered = renderer_->render_buffer(buffer, transformation);
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
        }
    }

    return renderer_->flush();
}

std::expected<std::shared_ptr<TilePainter::TerrainChunk const>, StarException>
TilePainter::get_terrain_chunk_(WorldRenderData& renderData, Vec2I chunkIndex, ChunkHash hash) {
    std::pair<Vec2I, ChunkHash> chunkKey = {chunkIndex, hash};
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
                     HashMap<TerrainLayer, HashMap<QuadZLevel, List<RenderPrimitive>>>
                         terrainPrimitives;
                     // Matching appends to this per-chunk scratch list. Reuse its capacity
                     // across tiles/layers; the material catalog owns every borrowed piece.
                     MaterialPieceResultList pieces;

                     RectI tileRange = RectI::with_size(chunkIndex * RENDER_CHUNK_SIZE,
                                                        Vec2I::filled(RENDER_CHUNK_SIZE));
                     for (int x = tileRange.x_min(); x < tileRange.x_max(); ++x) {
                         for (int y = tileRange.y_min(); y < tileRange.y_max(); ++y) {
                             auto foreground =
                                 produce_terrain_primitives_(terrainPrimitives
                                                                 [TerrainLayer::Foreground],
                                                             pieces, TerrainLayer::Foreground,
                                                             {x, y}, renderData, *assets,
                                                             **materialDatabase);
                             if (!foreground)
                                 return std::unexpected(std::move(foreground.error()));
                             auto midground =
                                 produce_terrain_primitives_(terrainPrimitives
                                                                 [TerrainLayer::Midground],
                                                             pieces, TerrainLayer::Midground,
                                                             {x, y}, renderData, *assets,
                                                             **materialDatabase);
                             if (!midground)
                                 return std::unexpected(std::move(midground.error()));
                             if (!*foreground && !*midground) {
                                 auto background =
                                     produce_terrain_primitives_(terrainPrimitives
                                                                     [TerrainLayer::Background],
                                                                 pieces, TerrainLayer::Background,
                                                                 {x, y}, renderData, *assets,
                                                                 **materialDatabase);
                                 if (!background)
                                     return std::unexpected(std::move(background.error()));
                             }
                         }
                     }

                     auto chunk = std::make_shared<TerrainChunk>();

                     for (auto&& layerPair : terrainPrimitives) {
                         for (auto&& zLevelPair : layerPair.second) {
                             auto rb = renderer_->create_render_buffer();
                             if (!rb)
                                 return std::unexpected(std::move(rb.error()));
                             auto populated = (*rb)->set(zLevelPair.second);
                             if (!populated)
                                 return std::unexpected(std::move(populated.error()));
                             (*chunk)[layerPair.first][zLevelPair.first] = std::move(*rb);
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
    HashMap<QuadZLevel, List<RenderPrimitive>>& primitives, MaterialPieceResultList& pieces,
    TerrainLayer terrainLayer, Vec2I const& pos, WorldRenderData const& renderData,
    std::shared_ptr<Assets const> const& assets, MaterialDatabase const& materialDatabase) {

    RenderTile const& tile = get_render_tile_(renderData, pos);

    MaterialId material = EMPTY_MATERIAL_ID;
    MaterialHue materialHue = 0;
    MaterialColorVariant colorVariant = 0;
    ModId mod = NO_MOD_ID;
    MaterialHue modHue = 0;
    float damageLevel = 0.0f;
    TileDamageType damageType = TileDamageType::Protected;
    Vec4B color;

    bool occlude = false;

    if (terrainLayer == TerrainLayer::Background) {
        material = tile.background;
        materialHue = tile.backgroundHueShift;
        colorVariant = tile.backgroundColorVariant;
        mod = tile.backgroundMod;
        modHue = tile.backgroundModHueShift;
        damageLevel = byte_to_float(tile.backgroundDamageLevel);
        damageType = tile.backgroundDamageType;
        color = backgroundLayerColor_;
    } else {
        material = tile.foreground;
        materialHue = tile.foregroundHueShift;
        colorVariant = tile.foregroundColorVariant;
        mod = tile.foregroundMod;
        modHue = tile.foregroundModHueShift;
        damageLevel = byte_to_float(tile.foregroundDamageLevel);
        damageType = tile.foregroundDamageType;
        color = foregroundLayerColor_;
    }

    // render non-block colliding things in the midground
    auto collisionKind = materialDatabase.material_collision_kind(material);
    if (!collisionKind)
        return std::unexpected(std::move(collisionKind.error()));
    bool isBlock = BLOCK_COLLISION_SET.contains(*collisionKind);
    if (terrainLayer == (isBlock ? TerrainLayer::Midground : TerrainLayer::Foreground))
        return false;

    auto drawProfile = [&](MaterialRenderProfile const& profile, MaterialId id, MaterialHue hue,
                           std::uint32_t variance,
                           bool isMod) -> std::expected<void, StarException> {
        auto selectedColor = profile.world_color_variant(colorVariant);
        auto& quads = primitives[isMod ? mod_z_level_(profile.zLevel, id, hue, selectedColor)
                                       : material_z_level_(profile.zLevel, id, hue, selectedColor)];
        pieces.clear();
        auto matching = determine_matching_pieces(pieces, std::ref(occlude), materialDatabase,
                                                  profile, renderData, pos,
                                                  terrainLayer == TerrainLayer::Background
                                                      ? TileLayer::Background
                                                      : TileLayer::Foreground,
                                                  isMod);
        if (!matching)
            return std::unexpected(std::move(matching.error()));
        if (pieces.empty())
            return {};

        // Wrapping an 8-bit color index cannot produce a larger slot.
        auto directiveSlot =
            static_cast<MaterialColorVariant>(profile.color_directive_slot(selectedColor));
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
            auto rectangle = piece.world_rectangle(variance, selectedColor);
            if (!rectangle)
                continue;
            auto const& textureCoords = rectangle->get();
            auto worldCoords = RectF::with_size(offset / TILE_PIXELS + Vec2F(pos),
                                                textureCoords.size() / TILE_PIXELS);
            quads.emplace_back(std::in_place_type_t<RenderQuad>(), cached->get(), worldCoords.min(),
                               textureCoords.min(), Vec2F(worldCoords.x_max(), worldCoords.y_min()),
                               Vec2F(textureCoords.x_max(), textureCoords.y_min()),
                               worldCoords.max(), textureCoords.max(),
                               Vec2F(worldCoords.x_min(), worldCoords.y_max()),
                               Vec2F(textureCoords.x_min(), textureCoords.y_max()), color, 1.0f);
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
        auto& quads = primitives[damage_z_level_()];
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
