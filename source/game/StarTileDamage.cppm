module;
import std;
import star.list;
import star.small_vector;
import star.data_stream;
import star.format;
import star.json;

import star.vector;
import star.bi_map;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_group;

namespace Star {

class Assets;

struct TileDamageExceptionTag {
    static constexpr std::string_view name() {
        return "TileDamageException";
    }
};
using TileDamageException = StarError<TileDamageExceptionTag, StarException>;

inline Vec2I square_tile_area_brush_origin(float range, Vec2F const& centerOffset) {
    if (range == 0)
        return {};
    return Vec2I::round(Vec2F::filled(-range / 2.0f) + centerOffset);
}

// Brush positions are ordered by squared distance to the world origin, then lexicographically.
void fill_square_tile_area_brush(List<Vec2I>& result, float range, Vec2I const& origin);
List<Vec2I> tile_area_brush(float range, Vec2F const& centerOffset, bool squareMode);

enum class TileDamageType : std::uint8_t {
    // Damage done that will not actually kill the target
    Protected,
    // Best at chopping down trees, things made of wood, etc.
    Plantish,
    // For digging / drilling through materials
    Blockish,
    // Gravity gun etc
    Beamish,
    // Penetrating damage done passivly by explosions.
    Explosive,
    // Can melt certain block types
    Fire,
    // Can "till" certain materials into others
    Tilling
};
inline constexpr auto TILE_DAMAGE_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<TileDamageType, std::string_view>>({
        {TileDamageType::Protected, "protected"},
        {TileDamageType::Plantish, "plantish"},
        {TileDamageType::Blockish, "blockish"},
        {TileDamageType::Beamish, "beamish"},
        {TileDamageType::Explosive, "explosive"},
        {TileDamageType::Fire, "fire"},
        {TileDamageType::Tilling, "tilling"},
    }));

bool tile_damage_is_penetrating(TileDamageType damageType);

struct TileDamage {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, TileDamage& tileDamage);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, TileDamage const& tileDamage);
    TileDamage();
    TileDamage(TileDamageType type, float amount, unsigned harvestLevel = 1);

    TileDamageType type;
    float amount;
    unsigned harvestLevel;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, TileDamage& tileDamage);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, TileDamage const& tileDamage);

class TileDamageParameters {
public:
    TileDamageParameters();

    // If 'config' is a string type, it is assumed to be a descriptor file,
    // otherwise it should contain map configuration data.
    [[nodiscard]] static std::expected<TileDamageParameters, StarException>
    create(Assets const& assets, Json const& config, std::optional<float> healthOverride = {},
           std::optional<unsigned> harvestLevelOverride = {});

    float damage_fraction(TileDamage const& damage) const;
    float recovery_fraction(float dt) const;
    unsigned required_harvest_level() const;
    float maximum_effect_time() const;
    float total_health() const;

    [[nodiscard]] std::expected<TileDamageParameters, StarException>
    sum(this TileDamageParameters result, TileDamageParameters const& other);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, TileDamageParameters& tileDamage);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, TileDamageParameters const& tileDamage);
private:
    static std::expected<TileDamageParameters, StarException>
    parse_config_(Json const& config, std::optional<float> healthOverride,
                  std::optional<unsigned> harvestLevelOverride);

    // Known damage factors fit inline. Keep sparse, ordered keys: legacy streams
    // can carry any byte, and an omitted factor is not an explicit immunity.
    struct Factors
        : SmallVector<std::pair<TileDamageType, float>, std::size_t(TileDamageType::Tilling) + 1> {
        using key_type = TileDamageType;
        using mapped_type = float;

        std::pair<iterator, bool> insert(value_type entry);
        float value(TileDamageType type) const;
    };
    Factors damages_;
    float damageRecoveryPerSecond_;
    float maximumEffectTime_;
    float totalHealth_;
    unsigned requiredHarvestLevel_;
};

class TileDamageStatus {
public:
    TileDamageStatus();

    float damage_percentage() const;
    float damage_effect_percentage() const;
    Vec2F source_position() const;
    TileDamageType damage_type() const;

    void reset();
    void damage(TileDamageParameters const& damageParameters, Vec2F const& sourcePosition,
                TileDamage const& damage);
    void recover(TileDamageParameters const& damageParameters, float dt);

    bool healthy() const;
    bool damaged() const;
    bool damage_protected() const;
    bool dead() const;
    bool harvested() const;

    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, TileDamageStatus& tileDamageStatus);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, TileDamageStatus const& tileDamageStatus);
private:
    void update_damage_effect_percentage_();

    float damagePercentage_;
    float damageEffectTimeFactor_;
    bool harvested_;
    Vec2F damageSourcePosition_;
    TileDamageType damageType_;
    float damageEffectPercentage_;
};

class EntityTileDamageStatus : public NetElementGroup {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit EntityTileDamageStatus(ConstructionKey);
    [[nodiscard]] static std::expected<std::shared_ptr<EntityTileDamageStatus>, StarException>
    create();

    float damage_percentage() const;
    float damage_effect_percentage() const;
    TileDamageType damage_type() const;

    void reset();
    void damage(TileDamageParameters const& damageParameters, TileDamage const& damage);
    void recover(TileDamageParameters const& damageParameters, float dt);

    bool healthy() const;
    bool damaged() const;
    bool damage_protected() const;
    bool dead() const;
    bool harvested() const;
private:
    NetElementFloat damagePercentage_;
    NetElementFloat damageEffectTimeFactor_;
    NetElementBool damageHarvested_;
    NetElementEnum<TileDamageType> damageType_;
};

inline float TileDamageStatus::damage_percentage() const {
    return damagePercentage_;
}

inline float TileDamageStatus::damage_effect_percentage() const {
    return damageEffectPercentage_;
}

inline Vec2F TileDamageStatus::source_position() const {
    return damageSourcePosition_;
}

inline TileDamageType TileDamageStatus::damage_type() const {
    return damageType_;
}

}  // namespace Star

export module star.tile_damage;

export namespace Star {
using ::Star::TileDamageParameters;
using ::Star::TileDamageStatus;
using ::Star::EntityTileDamageStatus;
using ::Star::TileDamageExceptionTag;
using ::Star::TileDamageException;
using ::Star::square_tile_area_brush_origin;
using ::Star::fill_square_tile_area_brush;
using ::Star::tile_area_brush;
using ::Star::TileDamageType;
using ::Star::TILE_DAMAGE_TYPE_NAMES;
using ::Star::tile_damage_is_penetrating;
using ::Star::TileDamage;
}  // namespace Star
