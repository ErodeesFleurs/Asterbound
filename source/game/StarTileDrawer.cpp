import std;
import star.asset_path;
import star.assets;
import star.collision_block;
import star.color;
import star.content_runtime;
import star.directives;
import star.drawable;
import star.format;
import star.game_types;
import star.json;
import star.json_codec;
import star.json_extra;
import star.liquid_types;
import star.list;
import star.material_database;
import star.material_render_profile;
import star.material_types;
import star.math_common;
import star.rect;
import star.root;
import star.image_metadata_database;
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
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (auto settings = layer_settings(**assets); !settings)
        return std::unexpected(std::move(settings.error()));
    return std::make_shared<ConstructedDrawer>(root);
}

static std::expected<Color, StarException> foreground_layer_color(Assets const& assets) {
    auto config = assets.json("/rendering.config:foregroundLayerColor");
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->as<Color>();
}

std::expected<TileDrawer::LayerSettings, StarException>
TileDrawer::layer_settings(Assets const& assets) {
    auto backgroundConfig = assets.json("/rendering.config:backgroundLayerColor");
    if (!backgroundConfig)
        return std::unexpected(std::move(backgroundConfig.error()));
    auto background = backgroundConfig->as<Color>();
    if (!background)
        return std::unexpected(std::move(background.error()));
    auto foreground = foreground_layer_color(assets);
    if (!foreground)
        return std::unexpected(std::move(foreground.error()));
    auto liquidConfig = assets.json("/rendering.config:liquidDrawLevels");
    if (!liquidConfig)
        return std::unexpected(std::move(liquidConfig.error()));
    auto liquid = liquidConfig->as<Vec2F>();
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    auto const range = liquid->y() - liquid->x();
    if (!is_finite(liquid->x()) || !is_finite(liquid->y()) || !is_finite(range) || range <= 0.0f)
        return std::unexpected(StarException(
            "/rendering.config:liquidDrawLevels must be finite and strictly increasing "
            "with a finite positive range"));
    return LayerSettings{background->to_rgba(), foreground->to_rgba(), *liquid};
}

RenderTile const& TileDrawer::get_render_tile_(WorldRenderData const& renderData,
                                               Vec2I const& worldPos) {
    auto const& tileMin = renderData.tileMinPosition;
    int x = renderData.geometry.pdiff(worldPos[0], tileMin[0]);
    auto y = std::int64_t{worldPos[1]} - tileMin[1];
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

template <typename TileAt>
struct TileDrawer::MatchEvaluator {
    struct LayerTile {
        std::uint16_t id;
        MaterialHue hue;
    };

    MaterialPieceResultList& resultList;
    std::optional<std::reference_wrapper<bool>> occlude;
    MaterialDatabase const& materialDatabase;
    MaterialRenderProfile const& profile;
    TileAt tileAt;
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
                auto const& neighbor = tileAt(point.position);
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
    if (profile.main_matches().empty())
        return false;
    return match_tile_pieces_(resultList, occlude, materialDatabase, profile, renderData,
                              get_render_tile_(renderData, basePos), basePos, layer, isMod);
}

std::expected<bool, StarException> TileDrawer::match_tile_pieces_(
    MaterialPieceResultList& resultList, std::optional<std::reference_wrapper<bool>> occlude,
    MaterialDatabase const& materialDatabase, MaterialRenderProfile const& profile,
    WorldRenderData const& renderData, RenderTile const& tile, Vec2I const& basePos,
    TileLayer layer, bool isMod) {
    auto tileAt = [&](Vec2I const& offset) -> RenderTile const& {
        if (offset == Vec2I{})
            return tile;
        return get_render_tile_(renderData, basePos + offset);
    };
    MatchEvaluator<decltype(tileAt)> evaluator{resultList, occlude, materialDatabase,
                                               profile,    tileAt,  layer,
                                               isMod,      {}};
    evaluator.baseLayer =
        evaluator.select_layer_tile(tile, layer == TileLayer::Foreground ? tile.foreground
                                                                         : tile.background);
    return evaluator.append_matches(profile.main_matches());
}

std::expected<List<Drawable>, StarException>
TileDrawer::material_preview(MaterialId material, MaterialHue hue, bool isBlock,
                             Vec2I const& position) const {
    auto binding = root_.content().pin();
    auto database = root_.content().get<MaterialDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto metadata = root_.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));

    // The item and drawer may use different roots. Preserve the drawer's layer
    // check after loading its metadata, even when there is no render profile.
    auto const& materials = **database;
    auto collision = materials.material_collision_kind(material);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    if (BLOCK_COLLISION_SET.contains(*collision) != isBlock)
        return List<Drawable>{};
    auto materialProfile = materials.material_render_profile(material);
    if (!materialProfile)
        return List<Drawable>{};
    auto const& profile = materialProfile->get();

    auto center = DEFAULT_RENDER_TILE;
    center.foreground = material;
    center.foregroundHueShift = hue;
    // Only the center is occupied in the logical 3-by-3 preview. Coordinates
    // repeat horizontally, but an offset in Y never reaches the center.
    auto tileAt = [&](Vec2I const& offset) -> RenderTile const& {
        return offset[0] % 3 == 0 && offset[1] == 0 ? center : DEFAULT_RENDER_TILE;
    };
    MaterialPieceResultList pieces;
    MatchEvaluator<decltype(tileAt)> evaluator{pieces,    {},
                                               materials, profile,
                                               tileAt,    TileLayer::Foreground,
                                               false,     {material, hue}};
    auto matched = evaluator.append_matches(profile.main_matches());
    if (!matched)
        return std::unexpected(std::move(matched.error()));

    List<Drawable> drawables;
    if (pieces.empty())
        return drawables;
    constexpr float SCALE = 1.0f / TILE_PIXELS;
    Vec2F const origin{1.0f, 1.0f};
    // A preview may be requested before the painter prepares this frame.
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto foreground = foreground_layer_color(**assets);
    if (!foreground)
        return std::unexpected(std::move(foreground.error()));
    auto const color = Color::rgba(foreground->to_rgba());
    auto const layer = isBlock ? TerrainLayer::Foreground : TerrainLayer::Midground;
    auto const variance =
        static_random_u32(position[0], position[1], static_cast<int>(layer), "main");
    auto const selectedColor = profile.world_color_variant(DEFAULT_MATERIAL_COLOR_VARIANT);
    auto const directives = profile.color_directive(selectedColor);
    for (auto const& [piece, offset] : pieces) {
        auto const& renderPiece = piece.get();
        auto rect = renderPiece.world_rectangle(variance, selectedColor);
        if (!rect)
            continue;
        auto const& box = rect->get();
        auto path = hue == 0 ? Star::format("{}?crop={};{};{};{}", renderPiece.texture, box.x_min(),
                                            box.y_min(), box.x_max(), box.y_max())
                             : Star::format("{}?crop={};{};{};{}?hueshift={}", renderPiece.texture,
                                            box.x_min(), box.y_min(), box.x_max(), box.y_max(),
                                            material_hue_to_degrees(hue));
        AssetPath image{std::string_view(path)};
        if (directives)
            image.directives += directives->get();
        auto drawable = Drawable::make_image(**metadata, std::move(image), SCALE, false,
                                             offset * SCALE + origin, color);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        drawables.emplace_back(std::move(*drawable));
    }
    return drawables;
}

}  // namespace Star
