import std;
import star.asset_path;
import star.bi_map;
import star.color;
import star.directives;
import star.format;
import star.game_types;
import star.image_metadata_database;
import star.json;
import star.json_codec;
import star.json_extra;
import star.json_schema;
import star.list;
import star.map;
import star.material_render_profile;
import star.material_types;
import star.math_common;
import star.rect;
import star.string;
import star.string_view;
import star.tile_damage;
import star.vector;

namespace Star {
namespace {

// Limit generated rectangles per profile to 16 MiB of RectF storage.
constexpr std::size_t MAX_PROFILE_RECTANGLES = 1'048'576;

constexpr auto MATERIAL_JOIN_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<MaterialJoinType, std::string_view>>(
        {{MaterialJoinType::All, "All"}, {MaterialJoinType::Any, "Any"}}));

enum class RuleKind : std::uint8_t { Connects, Shadows, EqualsSelf, EqualsId, PropertyEquals };
constexpr auto RULE_KIND_NAMES = std::to_array<std::pair<RuleKind, std::string_view>>({
    {RuleKind::Connects, "Connects"},
    {RuleKind::Shadows, "Shadows"},
    {RuleKind::EqualsSelf, "EqualsSelf"},
    {RuleKind::EqualsId, "EqualsId"},
    {RuleKind::PropertyEquals, "PropertyEquals"},
});

std::expected<Vec2F, StarException> parse_stride(Json const& config, String const& field) {
    auto value = config.find(field);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return json_decode<Vec2F>((*value)->get());
    return Vec2F(0, 0);
}

using DamageFrame = std::pair<String, Vec2F>;
constexpr std::size_t DAMAGE_FRAME_COUNT = 5;
std::array<DamageFrame, DAMAGE_FRAME_COUNT> const CRACKING_FRAMES{{
    {"/tiles/blockdamage.png:1", Vec2F(0, 0)},
    {"/tiles/blockdamage.png:2", Vec2F(0, 0)},
    {"/tiles/blockdamage.png:3", Vec2F(0, 0)},
    {"/tiles/blockdamage.png:4", Vec2F(0, 0)},
    {"/tiles/blockdamage.png:5", Vec2F(0, 0)},
}};
std::array<DamageFrame, DAMAGE_FRAME_COUNT> const PROTECTED_FRAMES{{
    {"/tiles/blockprotection.png:1", Vec2F(0, 0)},
    {"/tiles/blockprotection.png:2", Vec2F(0, 0)},
    {"/tiles/blockprotection.png:3", Vec2F(0, 0)},
    {"/tiles/blockprotection.png:4", Vec2F(0, 0)},
    {"/tiles/blockprotection.png:5", Vec2F(0, 0)},
}};

template <std::unsigned_integral Value>
std::expected<Value, StarException>
checked_unsigned(std::expected<std::uint64_t, StarException> value, std::string_view field) {
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!std::in_range<Value>(*value))
        return std::unexpected(
            MaterialRenderProfileException::format("{} value {} is out of range [0, {}]", field,
                                                   *value, std::numeric_limits<Value>::max()));
    return static_cast<Value>(*value);
}

std::expected<Vec2I, StarException> parse_match_position(Json const& config) {
    auto components = config.iterate_array();
    if (!components || components->container->size() != 2)
        return std::unexpected(JsonException("Json not an array of size 2 in jsonToVec2I"));

    Vec2I position;
    for (std::size_t axis = 0; axis != 2; ++axis) {
        auto coordinate = (*components->container)[axis].as<std::int64_t>();
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        constexpr auto LIMIT = MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE;
        if (*coordinate < -LIMIT || *coordinate > LIMIT)
            return std::unexpected(
                MaterialRenderProfileException::
                    format("Match position component {} outside of maximum rule distance {}",
                           *coordinate, LIMIT));
        position[axis] = static_cast<int>(*coordinate);
    }
    return position;
}

std::expected<MaterialRule, StarException> parse_rule(Json const& config) {
    auto joinName = config.get<String>("join", "all");
    if (!joinName)
        return std::unexpected(std::move(joinName.error()));
    auto join = enum_value<MATERIAL_JOIN_TYPE_NAMES>(*joinName);
    if (!join)
        return std::unexpected(std::move(join.error()));
    MaterialRule result{*join, {}};

    auto entries = config.find("entries");
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    if (!*entries || (*entries)->get().is_null())
        return result;
    auto entriesArray = (*entries)->get().iterate_array();
    if (!entriesArray)
        return std::unexpected(std::move(entriesArray.error()));
    result.entries.reserve(entriesArray->container->size());
    for (auto const& entryConfig : *entriesArray) {
        auto inverse = entryConfig.get<bool>("inverse", false);
        if (!inverse)
            return std::unexpected(std::move(inverse.error()));
        auto name = entryConfig.get<String>("type");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto kind = maybe_enum_value<RULE_KIND_NAMES>(*name);
        if (!kind)
            return std::unexpected(std::move(kind.error()));
        // Empty and other unrecognized rule spellings have never emitted an entry.
        if (!*kind)
            continue;

        switch (**kind) {
            case RuleKind::Connects:
                result.entries.push_back({MaterialRule::RuleConnects{}, *inverse});
                break;
            case RuleKind::Shadows:
                result.entries.push_back({MaterialRule::RuleShadows{}, *inverse});
                break;
            case RuleKind::EqualsSelf:
                {
                    auto matchHue = entryConfig.get<bool>("matchHue", false);
                    if (!matchHue)
                        return std::unexpected(std::move(matchHue.error()));
                    result.entries.push_back({MaterialRule::RuleEqualsSelf{*matchHue}, *inverse});
                    break;
                }
            case RuleKind::EqualsId:
                {
                    auto id = checked_unsigned<std::uint16_t>(entryConfig.get<std::uint64_t>("id"),
                                                              "EqualsId.id");
                    if (!id)
                        return std::unexpected(std::move(id.error()));
                    result.entries.push_back({MaterialRule::RuleEqualsId{*id}, *inverse});
                    break;
                }
            case RuleKind::PropertyEquals:
                {
                    auto propertyName = entryConfig.get<String>("propertyName");
                    if (!propertyName)
                        return std::unexpected(std::move(propertyName.error()));
                    auto value = entryConfig.get("propertyValue");
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    result.entries.push_back(
                        {MaterialRule::RulePropertyEquals{std::move(*propertyName),
                                                          std::move(*value)},
                         *inverse});
                    break;
                }
        }
    }
    return result;
}

}  // namespace

class MaterialProfileCompiler {
public:
    std::expected<MaterialRenderProfile, StarException>
    compile(ImageMetadataDatabase const& imageMetadata, Json const& spec,
            String const& relativePath);
private:
    using Range = MaterialRenderMatch::Range;

    std::expected<void, StarException> compile_settings_(Json const& spec);
    std::expected<void, StarException> compile_rules_(Json const& spec);
    std::expected<void, StarException> compile_pieces_(ImageMetadataDatabase const& imageMetadata,
                                                       Json const& spec,
                                                       String const& relativePath);
    std::expected<void, StarException> compile_named_matches_(Json const& spec);
    std::expected<Range, StarException> compile_match_list_(Json const& spec);
    std::expected<MaterialRenderMatch, StarException> compile_match_(Json const& config);
    std::expected<Range, StarException> compile_points_(Json const& spec);
    std::expected<Range, StarException> compile_placements_(Json const& spec);

    MaterialRenderProfile profile_;
    StringMap<std::size_t> ruleIndices_;
    StringMap<Range> namedMatches_;
    std::size_t rectangleCount_ = 0;
};

std::expected<void, StarException> MaterialProfileCompiler::compile_settings_(Json const& spec) {
    auto transparent = spec.get<bool>("lightTransparent", false);
    if (!transparent)
        return std::unexpected(std::move(transparent.error()));
    using namespace json_fields;
    constexpr auto TRANSPARENT_DEFAULT = [](MaterialRenderProfile const&, bool value) {
        return value;
    };
    constexpr auto TRANSPARENCY =
        json_read_schema(read_defaulted("foregroundLightTransparent",
                                        &MaterialRenderProfile::foregroundLightTransparent,
                                        TRANSPARENT_DEFAULT),
                         read_defaulted("backgroundLightTransparent",
                                        &MaterialRenderProfile::backgroundLightTransparent,
                                        TRANSPARENT_DEFAULT));
    if (auto read = TRANSPARENCY.read_into(spec, profile_, *transparent); !read)
        return read;

    auto multiColored = spec.get<bool>("multiColored", false);
    if (!multiColored)
        return std::unexpected(std::move(multiColored.error()));
    if (*multiColored) {
        auto count =
            checked_unsigned<std::uint8_t>(spec.get<std::uint64_t>("colorVariants",
                                                                   MAX_MATERIAL_COLOR_VARIANT + 1),
                                           "colorVariants");
        if (!count)
            return std::unexpected(std::move(count.error()));
        profile_.colorVariants = *count;
    }

    auto directives = spec.find("colorDirectives");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    if (*directives && !(*directives)->get().is_null()) {
        auto entries = (*directives)->get().iterate_array();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        profile_.colorDirectives.reserve(entries->container->size());
        for (auto const& entry : *entries) {
            auto text = entry.as<String>();
            if (!text)
                return std::unexpected(std::move(text.error()));
            profile_.colorDirectives.emplace_back(*text);
        }
    }

    // The storage width is independent of the renderer's mod-layer sort bit.
    constexpr auto LAYERS =
        json_read_schema(read_defaulted("occludesBelow", &MaterialRenderProfile::occludesBehind,
                                        true),
                         read_defaulted("zLevel", &MaterialRenderProfile::zLevel, 0u,
                                        [](Json const& value) {
                                            return checked_unsigned<
                                                std::uint32_t>(value.as<std::uint64_t>(), "zLevel");
                                        }));
    if (auto read = LAYERS.read_into(spec, profile_); !read)
        return read;

    auto lightConfig = spec.get("radiantLight", JsonArray{0, 0, 0});
    if (!lightConfig)
        return std::unexpected(std::move(lightConfig.error()));
    auto light = lightConfig->as<Vec3B>();
    if (!light)
        return std::unexpected(std::move(light.error()));
    profile_.radiantLight = Color::rgb(*light).to_rgb_f();

    // Parse optional optical properties
    auto opticalNode = spec.find("opticalProperties");
    if (!opticalNode)
        return std::unexpected(std::move(opticalNode.error()));
    if (*opticalNode && !(*opticalNode)->get().is_null()) {
        auto const& optConfig = (*opticalNode)->get();
        using Optics = MaterialRenderProfile::OpticalProperties;
        constexpr auto ABSORPTION = [](Json const& value) -> std::expected<Vec3F, StarException> {
            auto rgb = value.as<Vec3F>();
            if (!rgb)
                return rgb;
            if (!is_finite((*rgb)[0]) || !is_finite((*rgb)[1]) || !is_finite((*rgb)[2]) ||
                (*rgb)[0] < 0.0f || (*rgb)[1] < 0.0f || (*rgb)[2] < 0.0f)
                return std::unexpected(MaterialRenderProfileException(
                    "opticalProperties absorption must be finite and non-negative"));
            return rgb;
        };
        constexpr auto UNIT = [](std::string_view name) {
            return [name](Json const& value) -> std::expected<float, StarException> {
                auto number = value.as<double>();
                if (!number)
                    return std::unexpected(std::move(number.error()));
                float const narrowed = static_cast<float>(*number);
                if (!is_finite(narrowed) || narrowed < 0.0f || narrowed > 1.0f)
                    return std::unexpected(MaterialRenderProfileException(
                        Star::format("opticalProperties {} must be finite and in [0, 1]", name)));
                return narrowed;
            };
        };
        constexpr auto FIELDS =
            json_read_schema(read_required("absorption", &Optics::absorption, ABSORPTION),
                             read_defaulted("reflectivity", &Optics::reflectivity, 0.5f,
                                            UNIT("reflectivity")),
                             read_defaulted("specularity", &Optics::specularity, 0.25f,
                                            UNIT("specularity")),
                             read_defaulted("chromaticTransmission", &Optics::chromaticTransmission,
                                            false));
        Optics optical;
        if (auto read = FIELDS.read_into(optConfig, optical); !read)
            return read;

        profile_.opticalProperties = optical;
    }

    auto representative = spec.get<String>("representativePiece");
    if (!representative)
        return std::unexpected(std::move(representative.error()));
    profile_.representativePiece = std::move(*representative);
    return {};
}

std::expected<void, StarException> MaterialProfileCompiler::compile_rules_(Json const& spec) {
    auto config = spec.get("rules");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto rules = config->iterate_object();
    if (!rules)
        return std::unexpected(std::move(rules.error()));
    ruleIndices_.reserve(rules->container->size());
    profile_.compiledRules_.reserve(rules->container->size());
    for (auto const& [name, ruleConfig] : *rules) {
        auto rule = parse_rule(ruleConfig);
        if (!rule)
            return std::unexpected(std::move(rule.error()));
        ruleIndices_[name] = profile_.compiledRules_.size();
        profile_.compiledRules_.push_back(std::move(*rule));
    }
    return {};
}

std::expected<void, StarException>
MaterialProfileCompiler::compile_pieces_(ImageMetadataDatabase const& imageMetadata,
                                         Json const& spec, String const& relativePath) {
    auto config = spec.get("pieces");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto pieces = config->iterate_object();
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    if (pieces->container->empty())
        return {};

    auto defaultTexture = spec.get<String>("texture");
    if (!defaultTexture)
        return std::unexpected(std::move(defaultTexture.error()));
    auto defaultVariants = spec.get<std::uint64_t>("variants", 1);
    if (!defaultVariants)
        return std::unexpected(std::move(defaultVariants.error()));
    auto colorRows = std::size_t(profile_.colorVariants) + 1;
    profile_.compiledPieces_.reserve(pieces->container->size());
    profile_.pieceIndices_.reserve(pieces->container->size());

    for (auto const& [name, pieceConfig] : *pieces) {
        MaterialRenderPiece piece;
        piece.pieceId = profile_.compiledPieces_.size();
        piece.lastColor_ = profile_.colorVariants;
        auto texture = pieceConfig.opt<String>("texture");
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        piece.texture = AssetPath::relative_to(relativePath,
                                               texture->has_value() ? **texture : *defaultTexture);

        auto count = pieceConfig.opt<std::uint64_t>("variants");
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto variants = count->value_or(*defaultVariants);
        if (variants > (MAX_PROFILE_RECTANGLES - rectangleCount_) / colorRows)
            return std::unexpected(MaterialRenderProfileException::
                                       format("Piece '{}' has {} variants across {} color rows; "
                                              "material profile exceeds the {} rectangle limit",
                                              name, variants, colorRows, MAX_PROFILE_RECTANGLES));
        piece.variantCount_ = static_cast<unsigned>(variants);
        auto rectangleCount = static_cast<std::size_t>(variants) * colorRows;

        auto size = pieceConfig.get<Vec2F>("textureSize");
        if (!size)
            return std::unexpected(std::move(size.error()));
        auto position = pieceConfig.get<Vec2F>("texturePosition");
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto variantStride = parse_stride(pieceConfig, "variantStride");
        if (!variantStride)
            return std::unexpected(std::move(variantStride.error()));
        auto colorStride = parse_stride(pieceConfig, "colorStride");
        if (!colorStride)
            return std::unexpected(std::move(colorStride.error()));
        auto imageSize = imageMetadata.image_size(piece.texture);
        if (!imageSize)
            return std::unexpected(std::move(imageSize.error()));
        auto imageHeight = static_cast<float>((*imageSize)[1]);

        piece.rectangles_.reserve(rectangleCount);
        if (rectangleCount != 0) {
            for (std::size_t color = 0; color < colorRows; ++color) {
                auto colorOffset =
                    color != 0 ? *colorStride * static_cast<float>(color) : Vec2F(0, 0);
                for (unsigned variant = 0; variant < piece.variantCount_; ++variant) {
                    auto origin = *position + *variantStride * static_cast<float>(variant);
                    if (color != 0)
                        origin += colorOffset;
                    auto rect = RectF::with_size(origin, *size);
                    piece.rectangles_.push_back(
                        RectF::with_size(Vec2F(rect.x_min(), imageHeight - rect.y_max()),
                                         rect.size()));
                }
            }
        }
        rectangleCount_ += rectangleCount;
        profile_.pieceIndices_[name] = piece.pieceId;
        profile_.compiledPieces_.push_back(std::move(piece));
    }
    return {};
}

std::expected<MaterialProfileCompiler::Range, StarException>
MaterialProfileCompiler::compile_points_(Json const& spec) {
    auto points = spec.iterate_array();
    if (!points)
        return std::unexpected(std::move(points.error()));
    Range range{profile_.compiledPoints_.size(), points->container->size()};
    for (auto const& point : *points) {
        auto positionConfig = point.get(0);
        if (!positionConfig)
            return std::unexpected(std::move(positionConfig.error()));
        auto position = parse_match_position(*positionConfig);
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto name = point.get<String>(1);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto rule = ruleIndices_.get(*name);
        if (!rule)
            return std::unexpected(std::move(rule.error()));
        profile_.compiledPoints_.push_back({*position, rule->get()});
    }
    return range;
}

std::expected<MaterialProfileCompiler::Range, StarException>
MaterialProfileCompiler::compile_placements_(Json const& spec) {
    auto placements = spec.iterate_array();
    if (!placements)
        return std::unexpected(std::move(placements.error()));
    Range range{profile_.compiledPlacements_.size(), placements->container->size()};
    for (auto const& placement : *placements) {
        auto name = placement.get<String>(0);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto pieceIndex = profile_.pieceIndices_.get(*name);
        if (!pieceIndex)
            return std::unexpected(std::move(pieceIndex.error()));
        auto position = placement.get(1).and_then(&Json::as<Vec2F>);
        if (!position)
            return std::unexpected(std::move(position.error()));
        profile_.compiledPlacements_.push_back({pieceIndex->get(), *position});
    }
    return range;
}

std::expected<MaterialRenderMatch, StarException>
MaterialProfileCompiler::compile_match_(Json const& config) {
    MaterialRenderMatch match;
    auto points = config.find("matchAllPoints");
    if (!points)
        return std::unexpected(std::move(points.error()));
    if (!*points || (*points)->get().is_null()) {
        points = config.find("matchAnyPoints");
        if (!points)
            return std::unexpected(std::move(points.error()));
        if (*points && !(*points)->get().is_null())
            match.matchJoin = MaterialJoinType::Any;
    }
    if (*points && !(*points)->get().is_null()) {
        auto range = compile_points_((*points)->get());
        if (!range)
            return std::unexpected(std::move(range.error()));
        match.pointRange_ = *range;
    }

    auto pieces = config.find("pieces");
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    if (*pieces && !(*pieces)->get().is_null()) {
        auto range = compile_placements_((*pieces)->get());
        if (!range)
            return std::unexpected(std::move(range.error()));
        match.placementRange_ = *range;
    }

    auto subMatches = config.find("subMatches");
    if (!subMatches)
        return std::unexpected(std::move(subMatches.error()));
    if (*subMatches && !(*subMatches)->get().is_null()) {
        auto const& listConfig = (*subMatches)->get();
        if (listConfig.is_type(Json::Type::String)) {
            auto name = listConfig.as<String>();
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto range = namedMatches_.get(*name);
            if (!range)
                return std::unexpected(std::move(range.error()));
            // Resolve to the current range, not to a name that can be rebound later.
            match.subMatchRange_ = range->get();
        } else {
            auto range = compile_match_list_(listConfig);
            if (!range)
                return std::unexpected(std::move(range.error()));
            match.subMatchRange_ = *range;
        }
    }

    auto layer = config.opt<String>("requiredLayer");
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    if (*layer) {
        auto value = enum_value<TILE_LAYER_NAMES>(**layer);
        if (!value)
            return std::unexpected(std::move(value.error()));
        match.requiredLayer = *value;
    }
    using namespace json_fields;
    constexpr auto FLAGS =
        json_read_schema(read_defaulted("haltOnMatch", &MaterialRenderMatch::haltOnMatch, false),
                         read_defaulted("haltOnSubMatch", &MaterialRenderMatch::haltOnSubMatch,
                                        false),
                         read_optional("occlude", &MaterialRenderMatch::occlude));
    if (auto read = FLAGS.read_into(config, match); !read)
        return std::unexpected(std::move(read.error()));
    return match;
}

std::expected<MaterialProfileCompiler::Range, StarException>
MaterialProfileCompiler::compile_match_list_(Json const& spec) {
    auto configs = spec.iterate_array();
    if (!configs)
        return std::unexpected(std::move(configs.error()));
    // Reserve the entire sibling range before appending any inline children.
    Range range{profile_.compiledMatches_.size(), configs->container->size()};
    profile_.compiledMatches_.resize(range.begin + range.size);
    auto index = range.begin;
    for (auto const& config : *configs) {
        auto match = compile_match_(config);
        if (!match)
            return std::unexpected(std::move(match.error()));
        profile_.compiledMatches_[index++] = *match;
    }
    return range;
}

std::expected<void, StarException>
MaterialProfileCompiler::compile_named_matches_(Json const& spec) {
    auto config = spec.get("matches");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto matches = config->iterate_array();
    if (!matches)
        return std::unexpected(std::move(matches.error()));
    namedMatches_.reserve(matches->container->size());
    for (auto const& entry : *matches) {
        auto name = entry.get<String>(0);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto listConfig = entry.get(1);
        if (!listConfig)
            return std::unexpected(std::move(listConfig.error()));
        auto range = compile_match_list_(*listConfig);
        if (!range)
            return std::unexpected(std::move(range.error()));
        namedMatches_[*name] = *range;
    }
    auto main = namedMatches_.get("main");
    if (!main)
        return std::unexpected(std::move(main.error()));
    profile_.mainMatchRange_ = main->get();
    return {};
}

std::expected<MaterialRenderProfile, StarException>
MaterialProfileCompiler::compile(ImageMetadataDatabase const& imageMetadata, Json const& spec,
                                 String const& relativePath) {
    if (auto settings = compile_settings_(spec); !settings)
        return std::unexpected(std::move(settings.error()));
    if (auto rules = compile_rules_(spec); !rules)
        return std::unexpected(std::move(rules.error()));
    if (auto pieces = compile_pieces_(imageMetadata, spec, relativePath); !pieces)
        return std::unexpected(std::move(pieces.error()));
    if (auto matches = compile_named_matches_(spec); !matches)
        return std::unexpected(std::move(matches.error()));

    auto properties = spec.get("ruleProperties", JsonObject());
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    profile_.ruleProperties = std::move(*properties);
    return std::move(profile_);
}

std::expected<std::reference_wrapper<MaterialRenderPiece const>, StarException>
MaterialRenderProfile::find_piece(String const& name) const {
    auto index = pieceIndices_.get(name);
    if (!index)
        return std::unexpected(std::move(index.error()));
    return std::cref(piece(index->get()));
}

std::expected<String, StarException>
MaterialRenderProfile::piece_image(String const& pieceName, unsigned variant,
                                   MaterialColorVariant colorVariant, MaterialHue hueShift) const {
    auto result = find_piece(pieceName);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto const& piece = result->get();
    auto selected = piece.rectangle_(variant, colorVariant, false);
    if (!selected)
        return std::unexpected(
            MaterialRenderProfileException::
                format("Piece '{}' has no texture variants for color {}", pieceName, colorVariant));
    auto const& rect = selected->get();
    if (hueShift != MaterialHue())
        return Star::format("{}?hueshift={}?crop={};{};{};{}", piece.texture,
                            material_hue_to_degrees(hueShift), rect.x_min(), rect.y_min(),
                            rect.x_max(), rect.y_max());
    return Star::format("{}?crop={};{};{};{}", piece.texture, rect.x_min(), rect.y_min(),
                        rect.x_max(), rect.y_max());
}

std::expected<std::reference_wrapper<DamageFrame const>, StarException>
MaterialRenderProfile::damage_image(float damageLevel, TileDamageType damageType) const {
    if (!is_finite(damageLevel))
        return std::unexpected(MaterialRenderProfileException("Damage level must be finite"));
    auto const& frames =
        damageType == TileDamageType::Protected ? PROTECTED_FRAMES : CRACKING_FRAMES;
    auto scaled = std::clamp(damageLevel, 0.0f, 1.0f) * frames.size();
    auto index = std::min(static_cast<std::size_t>(scaled), frames.size() - 1);
    return std::cref(frames[index]);
}

std::expected<MaterialRenderProfile, StarException>
parse_material_render_profile(ImageMetadataDatabase const& imageMetadata, Json const& spec,
                              String const& relativePath) {
    return MaterialProfileCompiler().compile(imageMetadata, spec, relativePath);
}

}  // namespace Star
