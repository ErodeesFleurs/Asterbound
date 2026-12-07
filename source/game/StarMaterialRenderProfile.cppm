module;
import std;
import star.string;
import star.map;
import star.format;
import star.json;

import star.rect;
import star.game_types;
import star.material_types;
import star.vector;
import star.tile_damage;
import star.directives;

namespace Star {
class ImageMetadataDatabase;
class MaterialProfileCompiler;

struct MaterialRenderProfileExceptionTag {
    static constexpr std::string_view name() {
        return "MaterialRenderProfileException";
    }
};
using MaterialRenderProfileException = StarError<MaterialRenderProfileExceptionTag, StarException>;

enum class MaterialJoinType : std::uint8_t { All, Any };

struct MaterialRule {
    struct RuleConnects {};
    struct RuleShadows {};
    struct RuleEqualsSelf {
        bool matchHue;
    };

    struct RuleEqualsId {
        std::uint16_t id;
    };

    struct RulePropertyEquals {
        String propertyName;
        Json compare;
    };

    struct RuleEntry {
        std::variant<RuleConnects, RuleShadows, RuleEqualsSelf, RuleEqualsId, RulePropertyEquals>
            rule;
        bool inverse;
    };

    MaterialJoinType join;
    std::vector<RuleEntry> entries;
};

struct MaterialMatchPoint {
    Vec2I position;
    std::size_t ruleIndex;
};

struct MaterialPiecePlacement {
    std::size_t pieceIndex;
    // In tile pixels, relative to the matched tile.
    Vec2F position;
};

struct MaterialRenderPiece {
    std::size_t pieceId;
    String texture;

    // World rendering falls back to color zero, but an empty piece is skipped.
    [[nodiscard]] std::optional<std::reference_wrapper<RectF const>>
    world_rectangle(unsigned variant, MaterialColorVariant colorVariant) const {
        return rectangle_(variant, colorVariant, true);
    }
private:
    friend class MaterialProfileCompiler;
    friend struct MaterialRenderProfile;

    [[nodiscard]] std::optional<std::reference_wrapper<RectF const>>
    rectangle_(unsigned variant, MaterialColorVariant colorVariant, bool fallback) const {
        if (variantCount_ == 0)
            return {};
        if (colorVariant > lastColor_) {
            if (!fallback)
                return {};
            colorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        }
        return std::cref(
            rectangles_[std::size_t(colorVariant) * variantCount_ + variant % variantCount_]);
    }

    // Dense color rows; every row has the same number of random variants.
    std::vector<RectF> rectangles_;
    unsigned variantCount_ = 0;
    MaterialColorVariant lastColor_ = DEFAULT_MATERIAL_COLOR_VARIANT;
};

struct MaterialRenderMatch {
    MaterialJoinType matchJoin = MaterialJoinType::All;
    std::optional<TileLayer> requiredLayer;
    std::optional<bool> occlude;
    bool haltOnMatch = false;
    bool haltOnSubMatch = false;
private:
    friend class MaterialProfileCompiler;
    friend struct MaterialRenderProfile;

    struct Range {
        std::size_t begin = 0;
        std::size_t size = 0;
    };

    Range pointRange_;
    Range placementRange_;
    Range subMatchRange_;
};

// Neighbor rules can influence rendered tiles within this many tiles on each axis.
inline constexpr int MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE = 2;

struct MaterialRenderProfile {
    String representativePiece;
    std::vector<Directives> colorDirectives;
    Json ruleProperties;

    bool foregroundLightTransparent = false;
    bool backgroundLightTransparent = false;
    std::uint8_t colorVariants = 0;
    bool occludesBehind = true;
    std::uint32_t zLevel = 0;
    Vec3F radiantLight;

    // Optional optical properties for enhanced lighting effects.
    // When absent, materials use legacy lighting behavior.
    struct OpticalProperties {
        Vec3F absorption;                    // Beer-Lambert attenuation per tile [R,G,B]
        float reflectivity = 0.5f;           // Diffuse bounce intensity [0..1]
        float specularity = 0.25f;           // Specular highlight strength [0..1]
        bool chromaticTransmission = false;  // Hue/paint filters transmitted light
    };
    std::optional<OpticalProperties> opticalProperties;

    // These views borrow the profile; indices are local to this compiled graph.
    [[nodiscard]] std::span<MaterialRenderMatch const> main_matches() const {
        return std::span(compiledMatches_).subspan(mainMatchRange_.begin, mainMatchRange_.size);
    }
    [[nodiscard]] std::span<MaterialRenderMatch const>
    sub_matches(MaterialRenderMatch const& match) const {
        return std::span(compiledMatches_)
            .subspan(match.subMatchRange_.begin, match.subMatchRange_.size);
    }
    [[nodiscard]] std::span<MaterialMatchPoint const>
    match_points(MaterialRenderMatch const& match) const {
        return std::span(compiledPoints_).subspan(match.pointRange_.begin, match.pointRange_.size);
    }
    [[nodiscard]] std::span<MaterialPiecePlacement const>
    placements(MaterialRenderMatch const& match) const {
        return std::span(compiledPlacements_)
            .subspan(match.placementRange_.begin, match.placementRange_.size);
    }
    [[nodiscard]] MaterialRule const& rule(std::size_t index) const {
        return compiledRules_[index];
    }
    [[nodiscard]] MaterialRenderPiece const& piece(std::size_t index) const {
        return compiledPieces_[index];
    }
    [[nodiscard]] std::expected<std::reference_wrapper<MaterialRenderPiece const>, StarException>
    find_piece(String const& name) const;

    [[nodiscard]] MaterialColorVariant
    world_color_variant(MaterialColorVariant colorVariant) const {
        return colorVariants > 0 ? colorVariant % colorVariants : DEFAULT_MATERIAL_COLOR_VARIANT;
    }
    [[nodiscard]] std::size_t color_directive_slot(MaterialColorVariant selectedColor) const {
        return colorDirectives.empty() ? 0 : selectedColor % colorDirectives.size();
    }
    [[nodiscard]] std::optional<std::reference_wrapper<Directives const>>
    color_directive(MaterialColorVariant selectedColor) const {
        if (colorDirectives.empty())
            return {};
        return std::cref(colorDirectives[color_directive_slot(selectedColor)]);
    }

    // Crop a single piece; explicit color selection never falls back.
    [[nodiscard]]
    std::expected<String, StarException>
    piece_image(String const& pieceName, unsigned variant,
                MaterialColorVariant colorVariant = DEFAULT_MATERIAL_COLOR_VARIANT,
                MaterialHue hueShift = MaterialHue()) const;

    // Get a damage overlay and its offset in world coordinates.
    [[nodiscard]]
    std::expected<std::reference_wrapper<std::pair<String, Vec2F> const>, StarException>
    damage_image(float damageLevel, TileDamageType damageType) const;
private:
    friend class MaterialProfileCompiler;

    StringMap<std::size_t> pieceIndices_;
    std::vector<MaterialRule> compiledRules_;
    std::vector<MaterialRenderPiece> compiledPieces_;
    std::vector<MaterialRenderMatch> compiledMatches_;
    std::vector<MaterialMatchPoint> compiledPoints_;
    std::vector<MaterialPiecePlacement> compiledPlacements_;
    MaterialRenderMatch::Range mainMatchRange_;
};

[[nodiscard]]
std::expected<MaterialRenderProfile, StarException>
parse_material_render_profile(ImageMetadataDatabase const& imageMetadata, Json const& spec,
                              String const& relativePath = "");

}  // namespace Star

export module star.material_render_profile;

export namespace Star {
using ::Star::MaterialRenderProfileExceptionTag;
using ::Star::MaterialRenderProfileException;
using ::Star::MaterialJoinType;
using ::Star::MaterialRule;
using ::Star::MaterialMatchPoint;
using ::Star::MaterialPiecePlacement;
using ::Star::MaterialRenderPiece;
using ::Star::MaterialRenderMatch;
using ::Star::MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE;
using ::Star::MaterialRenderProfile;
using ::Star::parse_material_render_profile;
}  // namespace Star
