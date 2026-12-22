module;
import std;
import star.format;
import star.type_identity;
import star.string;
import star.json;
import star.json_schema;
import star.byte_array;

import star.vector;
import star.game_types;
import star.liquid_types;
import star.color;
import star.bi_map;
import star.sky_types;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.animation;
import star.particle;
import star.weather_types;

import star.force_regions;

namespace Star {
class Root;

enum class WorldParametersType : std::uint8_t {
    TerrestrialWorldParameters,
    AsteroidsWorldParameters,
    FloatingDungeonWorldParameters
};
inline constexpr auto WORLD_PARAMETERS_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<WorldParametersType, std::string_view>>({
        {WorldParametersType::TerrestrialWorldParameters, "TerrestrialWorldParameters"},
        {WorldParametersType::AsteroidsWorldParameters, "AsteroidsWorldParameters"},
        {WorldParametersType::FloatingDungeonWorldParameters, "FloatingDungeonWorldParameters"},
    }));

enum class BeamUpRule : std::uint8_t { Nowhere, Surface, Anywhere, AnywhereWithWarning };
inline constexpr auto BEAM_UP_RULE_NAMES =
    sorted_enum_names(std::to_array<std::pair<BeamUpRule, std::string_view>>({
        {BeamUpRule::Nowhere, "Nowhere"},
        {BeamUpRule::Surface, "Surface"},
        {BeamUpRule::Anywhere, "Anywhere"},
        {BeamUpRule::AnywhereWithWarning, "AnywhereWithWarning"},
    }));

enum class WorldEdgeForceRegionType : std::uint8_t { None, Top, Bottom, TopAndBottom };

struct VisitableWorldParameters {
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<VisitableWorldParameters>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<VisitableWorldParameters>();
    }

    VisitableWorldParameters() = default;
    VisitableWorldParameters(VisitableWorldParameters const& visitableWorldParameters) = default;
    [[nodiscard]] std::expected<void, StarException> load(Json const& store);
    [[nodiscard]] std::expected<void, StarException>
    append_edge_force_regions(List<PhysicsForceRegion>& regions, Json const& config,
                              Vec2F const& size, PhysicsCategoryFilter filter) const;

    virtual ~VisitableWorldParameters() = default;

    virtual WorldParametersType type() const = 0;

    [[nodiscard]] virtual std::expected<Json, StarException> store() const;

    [[nodiscard]] virtual std::expected<void, StarException> read(DataStream& ds);
    [[nodiscard]] virtual std::expected<void, StarException> write(DataStream& ds) const;

    String typeName;
    float threatLevel{};
    Vec2U worldSize;
    float gravity{};
    bool airless{false};
    WeatherPool weatherPool;
    StringList environmentStatusEffects;
    std::optional<StringList> overrideTech;
    std::optional<List<Directives>> globalDirectives;
    BeamUpRule beamUpRule;
    bool disableDeathDrops{false};
    bool terraformed{false};
    WorldEdgeForceRegionType worldEdgeForceRegions{WorldEdgeForceRegionType::None};
};

struct TerrestrialWorldParameters : VisitableWorldParameters {
    template <typename Owner>
    static constexpr auto liquid_id_field(std::string_view key, LiquidId Owner::* member) {
        using namespace json_fields;
        auto decode = [key](Json const& encoded) -> std::expected<LiquidId, StarException> {
            auto value = encoded.as<std::uint64_t>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (!std::in_range<LiquidId>(*value))
                return std::unexpected(
                    JsonException::format("{} is out of range for a liquid ID", key));
            return static_cast<LiquidId>(*value);
        };
        return required(key, member, converted(decode, [](LiquidId value) { return Json(value); }));
    }
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TerrestrialWorldParameters, VisitableWorldParameters>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TerrestrialWorldParameters>();
    }

    struct TerrestrialRegion {
        String biome;

        String blockSelector;
        String fgCaveSelector;
        String bgCaveSelector;
        String fgOreSelector;
        String bgOreSelector;
        String subBlockSelector;

        LiquidId caveLiquid{};
        float caveLiquidSeedDensity{};

        LiquidId oceanLiquid{};
        int oceanLiquidLevel{};

        bool encloseLiquids{false};
        bool fillMicrodungeons{false};

        static constexpr auto schema() {
            using namespace json_fields;
            using R = TerrestrialRegion;
            return json_schema(required("biome", &R::biome),
                               required("blockSelector", &R::blockSelector),
                               required("fgCaveSelector", &R::fgCaveSelector),
                               required("bgCaveSelector", &R::bgCaveSelector),
                               required("fgOreSelector", &R::fgOreSelector),
                               required("bgOreSelector", &R::bgOreSelector),
                               required("subBlockSelector", &R::subBlockSelector),
                               liquid_id_field("caveLiquid", &R::caveLiquid),
                               required("caveLiquidSeedDensity", &R::caveLiquidSeedDensity),
                               liquid_id_field("oceanLiquid", &R::oceanLiquid),
                               required("oceanLiquidLevel", &R::oceanLiquidLevel),
                               required("encloseLiquids", &R::encloseLiquids),
                               required("fillMicrodungeons", &R::fillMicrodungeons));
        }
    };

    struct TerrestrialLayer {
        int layerMinHeight;
        int layerBaseHeight;

        StringList dungeons;
        int dungeonXVariance;

        TerrestrialRegion primaryRegion;
        TerrestrialRegion primarySubRegion;

        List<TerrestrialRegion> secondaryRegions;
        List<TerrestrialRegion> secondarySubRegions;

        Vec2F secondaryRegionSizeRange;
        Vec2F subRegionSizeRange;

        [[nodiscard]] std::expected<void, StarException> validate_secondary_regions() const {
            if (secondarySubRegions.size() < secondaryRegions.size())
                return std::unexpected(StarException("Missing subregion for a secondary region"));
            return {};
        }

        static constexpr auto schema() {
            using namespace json_fields;
            using L = TerrestrialLayer;
            return json_schema(required("layerMinHeight", &L::layerMinHeight),
                               required("layerBaseHeight", &L::layerBaseHeight),
                               required("dungeons", &L::dungeons),
                               required("dungeonXVariance", &L::dungeonXVariance),
                               required("primaryRegion", &L::primaryRegion),
                               required("primarySubRegion", &L::primarySubRegion),
                               required("secondaryRegions", &L::secondaryRegions),
                               required("secondarySubRegions", &L::secondarySubRegions),
                               required("secondaryRegionSizeRange", &L::secondaryRegionSizeRange),
                               required("subRegionSizeRange", &L::subRegionSizeRange))
                .validate_on_read(&L::validate_secondary_regions);
        }
    };

    TerrestrialWorldParameters() = default;
    TerrestrialWorldParameters(TerrestrialWorldParameters const& terrestrialWorldParameters) =
        default;
    [[nodiscard]] static std::expected<std::shared_ptr<TerrestrialWorldParameters>, StarException>
    create(Json const& store);

    TerrestrialWorldParameters& operator=(TerrestrialWorldParameters const&) = default;

    WorldParametersType type() const override;

    [[nodiscard]] std::expected<Json, StarException> store() const override;

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String primaryBiome;
    LiquidId primarySurfaceLiquid{};
    String sizeName;
    float hueShift{};

    SkyColoring skyColoring;
    float dayLength{};

    Json blockNoiseConfig;
    Json blendNoiseConfig;
    float blendSize{};

    TerrestrialLayer spaceLayer{};
    TerrestrialLayer atmosphereLayer{};
    TerrestrialLayer surfaceLayer{};
    TerrestrialLayer subsurfaceLayer{};
    List<TerrestrialLayer> undergroundLayers;
    TerrestrialLayer coreLayer{};
};

struct AsteroidsWorldParameters : VisitableWorldParameters {
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<AsteroidsWorldParameters, VisitableWorldParameters>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<AsteroidsWorldParameters>();
    }

    AsteroidsWorldParameters();
    [[nodiscard]] static std::expected<std::shared_ptr<AsteroidsWorldParameters>, StarException>
    create(Json const& store);

    WorldParametersType type() const override;

    [[nodiscard]] std::expected<Json, StarException> store() const override;

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    int asteroidTopLevel{};
    int asteroidBottomLevel{};
    float blendSize{};
    String asteroidBiome;
    Color ambientLightLevel;
};

struct FloatingDungeonWorldParameters : VisitableWorldParameters {
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<FloatingDungeonWorldParameters, VisitableWorldParameters>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<FloatingDungeonWorldParameters>();
    }

    FloatingDungeonWorldParameters() = default;
    [[nodiscard]] static std::expected<std::shared_ptr<FloatingDungeonWorldParameters>,
                                       StarException>
    create(Json const& store);

    WorldParametersType type() const override;

    [[nodiscard]] std::expected<Json, StarException> store() const override;

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    int dungeonBaseHeight;
    int dungeonSurfaceHeight;
    int dungeonUndergroundLevel;
    String primaryDungeon;
    Color ambientLightLevel;
    std::optional<String> biome;
    std::optional<String> dayMusicTrack;
    std::optional<String> nightMusicTrack;
    std::optional<String> dayAmbientNoises;
    std::optional<String> nightAmbientNoises;
};

[[nodiscard]] std::expected<Json, StarException> disk_store_visitable_world_parameters(
    std::shared_ptr<VisitableWorldParameters const> const& parameters);
[[nodiscard]] std::expected<std::shared_ptr<VisitableWorldParameters>, StarException>
disk_load_visitable_world_parameters(Json const& store);

[[nodiscard]] std::expected<ByteArray, StarException> net_store_visitable_world_parameters(
    std::shared_ptr<VisitableWorldParameters const> const& parameters);
[[nodiscard]] std::expected<std::shared_ptr<VisitableWorldParameters>, StarException>
net_load_visitable_world_parameters(std::span<char const> data);

[[nodiscard]] std::expected<std::shared_ptr<TerrestrialWorldParameters>, StarException>
generate_terrestrial_world_parameters(Root& root, String const& typeName, String const& sizeName,
                                      std::uint64_t seed);
[[nodiscard]] std::expected<std::shared_ptr<AsteroidsWorldParameters>, StarException>
generate_asteroids_world_parameters(Root& root, std::uint64_t seed);
[[nodiscard]] std::expected<std::shared_ptr<FloatingDungeonWorldParameters>, StarException>
generate_floating_dungeon_world_parameters(Root& root, String const& dungeonWorldName);

}  // namespace Star

export module star.world_parameters;

export namespace Star {
using ::Star::WorldParametersType;
using ::Star::WORLD_PARAMETERS_TYPE_NAMES;
using ::Star::BeamUpRule;
using ::Star::BEAM_UP_RULE_NAMES;
using ::Star::WorldEdgeForceRegionType;
using ::Star::disk_store_visitable_world_parameters;
using ::Star::disk_load_visitable_world_parameters;
using ::Star::net_store_visitable_world_parameters;
using ::Star::net_load_visitable_world_parameters;
using ::Star::generate_terrestrial_world_parameters;
using ::Star::generate_asteroids_world_parameters;
using ::Star::generate_floating_dungeon_world_parameters;
using ::Star::VisitableWorldParameters;
using ::Star::TerrestrialWorldParameters;
using ::Star::AsteroidsWorldParameters;
using ::Star::FloatingDungeonWorldParameters;
}  // namespace Star
