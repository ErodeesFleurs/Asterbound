import std;
import star.asset_path;
import star.assets;
import star.collision_block;
import star.color;
import star.directives;
import star.drawable;
import star.format;
import star.game_types;
import star.json;
import star.json_extra;
import star.liquid_types;
import star.material_database;
import star.material_render_profile;
import star.material_types;
import star.math_common;
import star.rect;
import star.root;
import star.static_random;
import star.string;
import star.tile_damage;
import star.tile_drawer;
import star.vector;
import star.world_geometry;
import star.world_render_data;
import star.world_tiles;

namespace Star {

RenderTile const TileDrawer::DEFAULT_RENDER_TILE{NULL_MATERIAL_ID,
                                                 NO_MOD_ID,
                                                 NULL_MATERIAL_ID,
                                                 NO_MOD_ID,
                                                 0,
                                                 0,
                                                 DEFAULT_MATERIAL_COLOR_VARIANT,
                                                 TileDamageType::Protected,
                                                 0,
                                                 0,
                                                 0,
                                                 DEFAULT_MATERIAL_COLOR_VARIANT,
                                                 TileDamageType::Protected,
                                                 0,
                                                 EMPTY_LIQUID_ID,
                                                 0};

std::expected<std::shared_ptr<TileDrawer>, StarException> TileDrawer::create(Root& root) {
    struct ConstructedDrawer final : TileDrawer {
        explicit ConstructedDrawer(Root& root) : TileDrawer(root) {}
    };
    auto drawer = std::make_shared<ConstructedDrawer>(root);
    auto initialized = drawer->initialize_tile_drawer();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return drawer;
}

std::expected<void, StarException> TileDrawer::initialize_tile_drawer() {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto backgroundConfig = (*assets)->json("/rendering.config:backgroundLayerColor");
    if (!backgroundConfig)
        return std::unexpected(std::move(backgroundConfig.error()));
    auto background = json_to_color(*backgroundConfig);
    if (!background)
        return std::unexpected(std::move(background.error()));
    backgroundLayerColor_ = background->to_rgba();
    auto foregroundConfig = (*assets)->json("/rendering.config:foregroundLayerColor");
    if (!foregroundConfig)
        return std::unexpected(std::move(foregroundConfig.error()));
    auto foreground = json_to_color(*foregroundConfig);
    if (!foreground)
        return std::unexpected(std::move(foreground.error()));
    foregroundLayerColor_ = foreground->to_rgba();
    auto liquidConfig = (*assets)->json("/rendering.config:liquidDrawLevels");
    if (!liquidConfig)
        return std::unexpected(std::move(liquidConfig.error()));
    auto liquid = json_to_vec2f(*liquidConfig);
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    liquidDrawLevels_ = *liquid;
    return {};
}

std::expected<bool, StarException>
TileDrawer::produce_terrain_drawables(Drawables& drawables, TerrainLayer terrainLayer,
                                      Vec2I const& pos, WorldRenderData const& renderData,
                                      float scale, Vec2I variantOffset,
                                      std::optional<TerrainLayer> variantLayer) {
    auto materialDatabaseResult = root_.material_database();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto const& materialDatabase = **materialDatabaseResult;
    auto imageMetadataResult = root_.image_metadata_database();
    if (!imageMetadataResult)
        return std::unexpected(std::move(imageMetadataResult.error()));
    auto const& imageMetadata = *imageMetadataResult;

    RenderTile const& tile = get_render_tile_(renderData, pos);
    bool const isBackground = terrainLayer == TerrainLayer::Background;
    auto material = isBackground ? tile.background : tile.foreground;

    // render non-block colliding things in the midground
    auto collision = materialDatabase.material_collision_kind(material);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    bool const isBlock = BLOCK_COLLISION_SET.contains(*collision);
    if ((isBlock && terrainLayer == TerrainLayer::Midground) ||
        (!isBlock && terrainLayer == TerrainLayer::Foreground))
        return false;

    auto layer = isBackground ? TileLayer::Background : TileLayer::Foreground;
    auto materialHue = isBackground ? tile.backgroundHueShift : tile.foregroundHueShift;
    auto colorVariant = isBackground ? tile.backgroundColorVariant : tile.foregroundColorVariant;
    auto mod = isBackground ? tile.backgroundMod : tile.foregroundMod;
    auto modHue = isBackground ? tile.backgroundModHueShift : tile.foregroundModHueShift;
    auto damageLevel =
        byte_to_float(isBackground ? tile.backgroundDamageLevel : tile.foregroundDamageLevel);
    auto damageType = isBackground ? tile.backgroundDamageType : tile.foregroundDamageType;
    auto color = Color::rgba(isBackground ? backgroundLayerColor_ : foregroundLayerColor_);

    bool occlude = false;
    MaterialPieceResultList pieces;
    auto addPieces = [&](MaterialRenderProfile const& profile,
                         bool isMod) -> std::expected<void, StarException> {
        pieces.clear();
        auto matched = determine_matching_pieces(pieces, std::ref(occlude), materialDatabase,
                                                 profile, renderData, pos, layer, isMod);
        if (!matched)
            return std::unexpected(std::move(matched.error()));
        if (pieces.empty())
            return {};

        auto selectedColor = profile.world_color_variant(colorVariant);
        auto hue = isMod ? modHue : materialHue;
        auto zLevel = isMod ? mod_z_level_(profile.zLevel, mod, hue, selectedColor)
                            : material_z_level_(profile.zLevel, material, hue, selectedColor);
        auto& drawList = drawables[zLevel];
        auto variantIndex = static_cast<int>(variantLayer.value_or(terrainLayer));
        auto wrappedX = renderData.geometry.xwrap(pos[0]);
        auto variance = isMod ? static_random_u32(wrappedX, pos[1], variantIndex, "mod")
                              : static_random_u32(wrappedX + variantOffset[0],
                                                  pos[1] + variantOffset[1], variantIndex, "main");
        auto directives = profile.color_directive(selectedColor);
        auto origin = Vec2F(pos);
        for (auto const& [piece, offset] : pieces) {
            auto rect = piece.get().world_rectangle(variance, selectedColor);
            if (!rect)
                continue;
            auto const& box = rect->get();
            auto path = hue == 0
                            ? Star::format("{}?crop={};{};{};{}", piece.get().texture, box.x_min(),
                                           box.y_min(), box.x_max(), box.y_max())
                            : Star::format("{}?crop={};{};{};{}?hueshift={}", piece.get().texture,
                                           box.x_min(), box.y_min(), box.x_max(), box.y_max(),
                                           material_hue_to_degrees(hue));
            AssetPath image{std::string_view(path)};
            if (directives)
                image.directives += directives->get();
            auto drawable = Drawable::make_image(*imageMetadata, std::move(image), scale, false,
                                                 offset * scale + origin, color);
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            drawList.emplace_back(std::move(*drawable));
        }
        return {};
    };

    auto materialProfile = materialDatabase.material_render_profile(material);
    if (materialProfile) {
        occlude = materialProfile->get().occludesBehind;
        auto added = addPieces(materialProfile->get(), false);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    if (auto modProfile = materialDatabase.mod_render_profile(mod)) {
        auto added = addPieces(modProfile->get(), true);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }

    if (materialProfile && damageLevel > 0 && isBlock) {
        auto& drawList = drawables[damage_z_level_()];
        auto crackingImage = materialProfile->get().damage_image(damageLevel, damageType);
        if (!crackingImage)
            return std::unexpected(std::move(crackingImage.error()));
        auto const& [image, offset] = crackingImage->get();
        auto drawable = Drawable::make_image(*imageMetadata, image, scale, false,
                                             offset * scale + Vec2F(pos), color);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        drawList.emplace_back(std::move(*drawable));
    }

    return occlude;
}

WorldRenderData& TileDrawer::render_data() {
    return tempRenderData_;
}

std::unique_lock<std::mutex> TileDrawer::lock_render_data() {
    return std::unique_lock(tempRenderDataMutex_);
}

RenderTile const& TileDrawer::get_render_tile_(WorldRenderData const& renderData,
                                               Vec2I const& worldPos) {
    auto const& tileMin = renderData.tileMinPosition;
    int x = renderData.geometry.pdiff(worldPos[0], tileMin[0]);
    int y = worldPos[1] - tileMin[1];
    auto const& size = renderData.tiles.extents();
    if (x >= 0 && y >= 0 && std::cmp_less(x, size[0]) && std::cmp_less(y, size[1]))
        return renderData.tiles(Vec2S(x, y));

    return DEFAULT_RENDER_TILE;
}

TileDrawer::QuadZLevel TileDrawer::material_z_level_(std::uint32_t zLevel, MaterialId material,
                                                     MaterialHue hue,
                                                     MaterialColorVariant colorVariant) {
    return QuadZLevel(colorVariant) | (QuadZLevel(hue) << 8) | (QuadZLevel(material) << 16) |
           (QuadZLevel(zLevel) << 32);
}

TileDrawer::QuadZLevel TileDrawer::mod_z_level_(std::uint32_t zLevel, ModId mod, MaterialHue hue,
                                                MaterialColorVariant colorVariant) {
    return material_z_level_(zLevel, mod, hue, colorVariant) | (QuadZLevel(1) << 63);
}

TileDrawer::QuadZLevel TileDrawer::damage_z_level_() {
    return std::numeric_limits<QuadZLevel>::max();
}

struct TileDrawer::MatchEvaluator {
    struct LayerTile {
        std::uint16_t id;
        MaterialHue hue;
    };

    MaterialPieceResultList& resultList;
    std::optional<std::reference_wrapper<bool>> occlude;
    MaterialDatabase const& materialDatabase;
    MaterialRenderProfile const& profile;
    WorldRenderData const& renderData;
    Vec2I const& basePos;
    TileLayer layer;
    bool isMod;
    LayerTile baseLayer;

    LayerTile select_layer_tile(RenderTile const& tile, MaterialId material) const {
        if (layer == TileLayer::Foreground)
            return isMod ? LayerTile{tile.foregroundMod, tile.foregroundModHueShift}
                         : LayerTile{material, tile.foregroundHueShift};
        return isMod ? LayerTile{tile.backgroundMod, tile.backgroundModHueShift}
                     : LayerTile{material, tile.backgroundHueShift};
    }

    std::expected<bool, StarException>
    property_matches(MaterialRule::RulePropertyEquals const& rule, std::uint16_t neighborId) const {
        auto neighborProfile = isMod ? materialDatabase.mod_render_profile(neighborId)
                                     : materialDatabase.material_render_profile(neighborId);
        if (!neighborProfile)
            return false;

        auto const& properties = neighborProfile->get().ruleProperties;
        auto property = properties.find(rule.propertyName);
        if (!property)
            return std::unexpected(std::move(property.error()));
        if (*property)
            return (*property)->get() == rule.compare;
        if (isMod)
            return rule.compare.is_null();
        // Use the ordinary strict keyed lookup diagnostic for a missing material property.
        return std::unexpected(properties.get(rule.propertyName).error());
    }

    std::expected<bool, StarException> matches_set(MaterialRenderMatch const& match) const {
        if (match.requiredLayer && *match.requiredLayer != layer)
            return false;
        auto points = profile.match_points(match);
        if (points.empty())
            return true;

        bool const all = match.matchJoin == MaterialJoinType::All;
        bool valid = all;
        for (auto const& point : points) {
            auto const& rule = profile.rule(point.ruleIndex);
            bool const allRules = rule.join == MaterialJoinType::All;
            bool rulesValid = allRules;
            if (!rule.entries.empty()) {
                auto const& neighbor = get_render_tile_(renderData, basePos + point.position);
                auto neighborMaterial =
                    layer == TileLayer::Foreground ? neighbor.foreground : neighbor.background;
                auto neighborLayer = select_layer_tile(neighbor, neighborMaterial);
                std::optional<bool> shadows;
                for (auto const& entry : rule.entries) {
                    bool matches;
                    if (std::holds_alternative<MaterialRule::RuleEqualsSelf>(entry.rule)) {
                        auto const& equals = std::get<MaterialRule::RuleEqualsSelf>(entry.rule);
                        matches = neighborLayer.id == baseLayer.id &&
                                  (!equals.matchHue || neighborLayer.hue == baseLayer.hue);
                    } else if (std::holds_alternative<MaterialRule::RuleConnects>(entry.rule)) {
                        // A mod connects based on its supporting material, not the neighbor mod.
                        matches = is_connectable_material(neighborMaterial);
                    } else if (std::holds_alternative<MaterialRule::RuleEqualsId>(entry.rule)) {
                        matches =
                            neighborLayer.id == std::get<MaterialRule::RuleEqualsId>(entry.rule).id;
                    } else if (std::holds_alternative<MaterialRule::RuleShadows>(entry.rule)) {
                        if (layer == TileLayer::Background && !shadows) {
                            auto foregroundProfile =
                                materialDatabase.material_render_profile(neighbor.foreground);
                            shadows = foregroundProfile &&
                                      !foregroundProfile->get().foregroundLightTransparent;
                        }
                        matches = shadows.value_or(false);
                    } else {
                        auto const& property =
                            std::get<MaterialRule::RulePropertyEquals>(entry.rule);
                        auto result = property_matches(property, neighborLayer.id);
                        if (!result)
                            return std::unexpected(std::move(result.error()));
                        matches = *result;
                    }

                    bool const accepted = matches != entry.inverse;
                    if (allRules && !accepted) {
                        rulesValid = false;
                        break;
                    }
                    // An Any join must keep evaluating rules even after an entry succeeds.
                    rulesValid = rulesValid || accepted;
                }
            }
            if (all && !rulesValid)
                return false;
            // Likewise, a later point can fail even after an Any join is already true.
            valid = valid || rulesValid;
        }
        return valid;
    }

    std::expected<bool, StarException>
    append_matches(std::span<MaterialRenderMatch const> matches) const {
        bool matched = false;
        for (auto const& match : matches) {
            auto accepted = matches_set(match);
            if (!accepted)
                return std::unexpected(std::move(accepted.error()));
            if (!*accepted)
                continue;

            matched = true;
            if (occlude && match.occlude)
                occlude->get() = *match.occlude;
            for (auto const& placement : profile.placements(match))
                resultList.emplace_back(std::cref(profile.piece(placement.pieceIndex)),
                                        placement.position);

            auto children = profile.sub_matches(match);
            if (!children.empty()) {
                auto childMatched = append_matches(children);
                if (!childMatched)
                    return std::unexpected(std::move(childMatched.error()));
                if (*childMatched && match.haltOnSubMatch)
                    break;
            }
            if (match.haltOnMatch)
                break;
        }
        return matched;
    }
};

std::expected<bool, StarException> TileDrawer::determine_matching_pieces(
    MaterialPieceResultList& resultList, std::optional<std::reference_wrapper<bool>> occlude,
    MaterialDatabase const& materialDatabase, MaterialRenderProfile const& profile,
    WorldRenderData const& renderData, Vec2I const& basePos, TileLayer layer, bool isMod) {
    auto matches = profile.main_matches();
    if (matches.empty())
        return false;

    auto const& tile = get_render_tile_(renderData, basePos);
    MatchEvaluator evaluator{resultList, occlude,    materialDatabase,
                             profile,    renderData, basePos,
                             layer,      isMod,      {}};
    evaluator.baseLayer =
        evaluator.select_layer_tile(tile, layer == TileLayer::Foreground ? tile.foreground
                                                                         : tile.background);
    return evaluator.append_matches(matches);
}

}  // namespace Star
