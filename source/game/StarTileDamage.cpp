import star.format;
import star.json;
import star.json_extra;
import star.interpolation;
import star.vector;
import star.bi_map;
import star.data_stream_extra;
import star.ordered_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.string;
import star.small_vector;

import star.asset_source;
import star.assets;
import star.tile_damage;

import star.math_common;
import star.algorithm;
namespace Star {

namespace {

void fill_tile_area_brush(List<Vec2I>& result, float range, float width, Vec2I const& origin,
                          std::optional<Vec2F> circleOffset) {
    result.clear();
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < width; ++y) {
            if (!circleOffset ||
                (Vec2F(x, y) + Vec2F(0.5f, 0.5f) + *circleOffset).magnitude() <= range) {
                result.push_back(origin + Vec2I(x, y));
            }
        }
    }

    auto distanceSquared = [](Vec2I const& position) {
        auto x = std::int64_t(position[0]);
        auto y = std::int64_t(position[1]);
        // Each square fits in int64_t, but (INT_MIN, INT_MIN) needs an unsigned sum.
        return std::uint64_t(x * x) + std::uint64_t(y * y);
    };
    std::sort(result.begin(), result.end(), [&](Vec2I const& a, Vec2I const& b) {
        auto ams = distanceSquared(a);
        auto bms = distanceSquared(b);
        return std::tie(ams, a) < std::tie(bms, b);
    });
}

}  // namespace

void fill_square_tile_area_brush(List<Vec2I>& result, float range, Vec2I const& origin) {
    fill_tile_area_brush(result, range, range, origin, std::nullopt);
}

List<Vec2I> tile_area_brush(float range, Vec2F const& centerOffset, bool squareMode) {
    List<Vec2I> result;
    if (squareMode) {
        fill_square_tile_area_brush(result, range,
                                    square_tile_area_brush_origin(range, centerOffset));
    } else if (range != 0) {
        float width = range * 2 + 1;
        Vec2F offset = Vec2F::filled(-width / 2.0f);
        fill_tile_area_brush(result, range, width, Vec2I::round(offset + centerOffset), offset);
    }
    return result;
}

extern std::expected<EnumMap<TileDamageType>, StarException> const TILE_DAMAGE_TYPE_NAMES =
    EnumMap<TileDamageType>::create({{TileDamageType::Protected, "protected"},
                                     {TileDamageType::Plantish, "plantish"},
                                     {TileDamageType::Blockish, "blockish"},
                                     {TileDamageType::Beamish, "beamish"},
                                     {TileDamageType::Explosive, "explosive"},
                                     {TileDamageType::Fire, "fire"},
                                     {TileDamageType::Tilling, "tilling"}});

bool tile_damage_is_penetrating(TileDamageType damageType) {
    return damageType == TileDamageType::Explosive;
}

TileDamage::TileDamage() : type(), amount(), harvestLevel() {}

TileDamage::TileDamage(TileDamageType type, float amount, unsigned harvestLevel)
    : type(type),
      amount(amount),
      harvestLevel(harvestLevel) {}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, TileDamage& tileDamage) {
    if (auto r = ds.read(tileDamage.type); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamage.amount); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamage.harvestLevel); !r)
        return std::unexpected(std::move(r.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, TileDamage const& tileDamage) {
    if (auto r = ds.write(tileDamage.type); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamage.amount); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamage.harvestLevel); !r)
        return std::unexpected(std::move(r.error()));
    return std::ref(ds);
}

TileDamageParameters::TileDamageParameters()
    : damageRecoveryPerSecond_(0.0f),
      maximumEffectTime_(0.0f),
      totalHealth_(0),
      requiredHarvestLevel_(0) {}

std::expected<TileDamageParameters, StarException>
TileDamageParameters::create(Assets const& assets, Json const& config,
                             std::optional<float> healthOverride,
                             std::optional<unsigned> harvestLevelOverride) {
    if (config.type() != Json::Type::String)
        return parse_config_(config, healthOverride, harvestLevelOverride);

    auto path = config.string_ptr();
    if (!path)
        return std::unexpected(std::move(path.error()));
    auto parsed = assets.json(**path).and_then([&](Json const& loaded) {
        return parse_config_(loaded, healthOverride, harvestLevelOverride);
    });
    if (!parsed)
        return std::unexpected(assets.with_asset_context(std::move(parsed.error()), **path,
                                                         "Loading tile damage parameters"));
    return parsed;
}

std::pair<TileDamageParameters::Factors::iterator, bool>
TileDamageParameters::Factors::insert(value_type entry) {
    auto it = std::ranges::lower_bound(*this, entry.first, {}, &value_type::first);
    if (it != end() && it->first == entry.first)
        return {it, false};
    return {SmallVector::insert(it, entry), true};
}

float TileDamageParameters::Factors::value(TileDamageType type) const {
    auto it = std::ranges::find(*this, type, &value_type::first);
    return it == end() ? 0.0f : it->second;
}

std::expected<TileDamageParameters, StarException>
TileDamageParameters::parse_config_(Json const& config, std::optional<float> healthOverride,
                                    std::optional<unsigned> harvestLevelOverride) {
    TileDamageParameters result;
    if (!TILE_DAMAGE_TYPE_NAMES)
        return std::unexpected(TILE_DAMAGE_TYPE_NAMES.error());
    auto factors = config.get("damageFactors").and_then([](Json const& value) {
        return value.iterate_object();
    });
    if (!factors)
        return std::unexpected(std::move(factors.error()));
    for (auto const& pair : *factors) {
        auto type = TILE_DAMAGE_TYPE_NAMES->get_left(pair.first);
        if (!type)
            return std::unexpected(std::move(type.error()));
        auto amount = pair.second.to_float();
        if (!amount)
            return std::unexpected(std::move(amount.error()));
        result.damages_.insert({type->get(), *amount}).first->second = *amount;
    }
    auto recovery = config.get_float("damageRecovery");
    if (!recovery)
        return std::unexpected(std::move(recovery.error()));
    result.damageRecoveryPerSecond_ = *recovery;
    // Configs use harvestLevel; persisted plant variants use requiredHarvestLevel.
    auto configKey = config.contains("harvestLevel");
    if (!configKey)
        return std::unexpected(std::move(configKey.error()));
    auto harvest = *configKey ? config.get_uint("harvestLevel", 1)
                              : config.get_uint("requiredHarvestLevel", 1);
    if (!harvest)
        return std::unexpected(std::move(harvest.error()));
    result.requiredHarvestLevel_ = *harvest;
    auto maximum = config.get_float("maximumEffectTime", 1.5);
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    result.maximumEffectTime_ = *maximum;
    auto health = config.get_float("totalHealth", 1.0f);
    if (!health)
        return std::unexpected(std::move(health.error()));
    result.totalHealth_ = healthOverride.value_or(*health);
    if (!is_finite(result.totalHealth_) || result.totalHealth_ < 0)
        return std::unexpected(
            TileDamageException("Tile totalHealth must be finite and nonnegative"));
    if (harvestLevelOverride)
        result.requiredHarvestLevel_ = *harvestLevelOverride;
    return result;
}

namespace {
float health_fraction(float amount, float health) {
    // A zero-health tile breaks immediately from positive effective damage, not from an immune hit.
    return health != 0 ? amount / health : float((amount > 0) - (amount < 0));
}
}  // namespace

float TileDamageParameters::damage_fraction(TileDamage const& damage) const {
    return health_fraction(damages_.value(damage.type) * damage.amount, totalHealth_);
}

float TileDamageParameters::recovery_fraction(float dt) const {
    return health_fraction(damageRecoveryPerSecond_ * dt, totalHealth_);
}

unsigned TileDamageParameters::required_harvest_level() const {
    return requiredHarvestLevel_;
}

float TileDamageParameters::maximum_effect_time() const {
    return maximumEffectTime_;
}

float TileDamageParameters::total_health() const {
    return totalHealth_;
}

std::expected<TileDamageParameters, StarException>
TileDamageParameters::sum(this TileDamageParameters result, TileDamageParameters const& other) {
    auto leftHealth = result.totalHealth_;
    double combinedHealth = double(leftHealth) + other.totalHealth_;
    if (combinedHealth > std::numeric_limits<float>::max())
        return std::unexpected(
            TileDamageException("Combined tile totalHealth exceeds the float range"));

    result.damageRecoveryPerSecond_ += other.damageRecoveryPerSecond_;
    result.totalHealth_ = static_cast<float>(combinedHealth);

    result.requiredHarvestLevel_ =
        std::max(result.requiredHarvestLevel_, other.requiredHarvestLevel_);
    result.maximumEffectTime_ = std::max(result.maximumEffectTime_, other.maximumEffectTime_);

    for (auto const& [type, right] : other.damages_) {
        auto [entry, inserted] = result.damages_.insert({type, right});
        if (inserted)
            continue;
        float& left = entry->second;
        if (left == 0 || right == 0)
            left = 0;  // An explicit immunity is not a missing factor.
        else if (leftHealth == 0 && other.totalHealth_ == 0)
            left = std::min(left, right);  // No health weights; keep the less susceptible factor.
        else if (leftHealth == 0)
            left = right;
        else if (other.totalHealth_ != 0)
            left =
                combinedHealth / (double(leftHealth) / left + double(other.totalHealth_) / right);
    }

    return result;
}

std::expected<Json, StarException> TileDamageParameters::to_json() const {
    if (!TILE_DAMAGE_TYPE_NAMES)
        return std::unexpected(TILE_DAMAGE_TYPE_NAMES.error());
    JsonObject factors;
    for (auto const& pair : damages_) {
        auto name = TILE_DAMAGE_TYPE_NAMES->get_right(pair.first);
        if (!name)
            return std::unexpected(std::move(name.error()));
        factors.emplace(name->get(), pair.second);
    }
    return JsonObject{{"damageFactors", std::move(factors)},
                      {"damageRecovery", damageRecoveryPerSecond_},
                      {"requiredHarvestLevel", requiredHarvestLevel_},
                      {"maximumEffectTime", maximumEffectTime_},
                      {"totalHealth", totalHealth_}};
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, TileDamageParameters& tileDamage) {
    if (auto r = ds.read_map_container(tileDamage.damages_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamage.damageRecoveryPerSecond_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamage.requiredHarvestLevel_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamage.maximumEffectTime_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamage.totalHealth_); !r)
        return std::unexpected(std::move(r.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, TileDamageParameters const& tileDamage) {
    if (auto r = ds.write_map_container(tileDamage.damages_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamage.damageRecoveryPerSecond_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamage.requiredHarvestLevel_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamage.maximumEffectTime_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamage.totalHealth_); !r)
        return std::unexpected(std::move(r.error()));
    return std::ref(ds);
}

TileDamageStatus::TileDamageStatus() {
    reset();
}

void TileDamageStatus::reset() {
    damagePercentage_ = 0.0f;
    damageEffectTimeFactor_ = 0.0f;
    harvested_ = false;
    damageSourcePosition_ = Vec2F();
    damageType_ = TileDamageType::Protected;
    damageEffectPercentage_ = 0.0f;
}

void TileDamageStatus::damage(TileDamageParameters const& damageParameters,
                              Vec2F const& sourcePosition, TileDamage const& damage) {
    auto percentageDelta = damageParameters.damage_fraction(damage);
    damagePercentage_ = std::min(1.0f, damagePercentage_ + percentageDelta);
    harvested_ = damage.harvestLevel >= damageParameters.required_harvest_level();
    damageSourcePosition_ = sourcePosition;
    damageType_ = damage.type;

    if (percentageDelta > 0)
        damageEffectTimeFactor_ = damageParameters.maximum_effect_time();

    update_damage_effect_percentage_();
}

void TileDamageStatus::recover(TileDamageParameters const& damageParameters, float dt) {
    // Once the tile becomes dead, it should not recover from it
    if (healthy() || dead())
        return;

    damagePercentage_ -= damageParameters.recovery_fraction(dt);
    damageEffectTimeFactor_ -= dt;

    if (damagePercentage_ <= 0.0f) {
        damagePercentage_ = 0.0f;
        damageEffectTimeFactor_ = 0.0f;
        damageType_ = TileDamageType::Protected;
    }

    update_damage_effect_percentage_();
}

bool TileDamageStatus::healthy() const {
    return damagePercentage_ <= 0.0f;
}

bool TileDamageStatus::damaged() const {
    return damagePercentage_ > 0.0f;
}

bool TileDamageStatus::damage_protected() const {
    return damageType_ == TileDamageType::Protected;
}

bool TileDamageStatus::dead() const {
    return damagePercentage_ >= 1.0f && damageType_ != TileDamageType::Protected;
}

bool TileDamageStatus::harvested() const {
    return harvested_;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, TileDamageStatus& tileDamageStatus) {
    if (auto r = ds.read(tileDamageStatus.damagePercentage_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamageStatus.damageEffectTimeFactor_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamageStatus.harvested_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamageStatus.damageSourcePosition_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.read(tileDamageStatus.damageType_); !r)
        return std::unexpected(std::move(r.error()));

    tileDamageStatus.update_damage_effect_percentage_();

    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, TileDamageStatus const& tileDamageStatus) {
    if (auto r = ds.write(tileDamageStatus.damagePercentage_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamageStatus.damageEffectTimeFactor_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamageStatus.harvested_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamageStatus.damageSourcePosition_); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ds.write(tileDamageStatus.damageType_); !r)
        return std::unexpected(std::move(r.error()));

    return std::ref(ds);
}

void TileDamageStatus::update_damage_effect_percentage_() {
    damageEffectPercentage_ = std::clamp(damageEffectTimeFactor_, 0.0f, 1.0f) * damagePercentage_;
}

EntityTileDamageStatus::EntityTileDamageStatus(ConstructionKey) {
    damagePercentage_.set_fixed_point_base(0.001f);
    damageEffectTimeFactor_.set_fixed_point_base(0.001f);
    damagePercentage_.set_interpolator(lerp<float, float>);
    damageEffectTimeFactor_.set_interpolator(lerp<float, float>);
}

std::expected<std::shared_ptr<EntityTileDamageStatus>, StarException>
EntityTileDamageStatus::create() {
    auto status = std::make_shared<EntityTileDamageStatus>(ConstructionKey{});
    if (auto result = status->add_net_element(status->damagePercentage_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = status->add_net_element(status->damageEffectTimeFactor_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = status->add_net_element(status->damageHarvested_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = status->add_net_element(status->damageType_); !result)
        return std::unexpected(std::move(result.error()));
    return status;
}

float EntityTileDamageStatus::damage_percentage() const {
    return damagePercentage_.get();
}

float EntityTileDamageStatus::damage_effect_percentage() const {
    return std::clamp(damageEffectTimeFactor_.get(), 0.0f, 1.0f) * damagePercentage_.get();
}

TileDamageType EntityTileDamageStatus::damage_type() const {
    return damageType_.get();
}

void EntityTileDamageStatus::reset() {
    damagePercentage_.set(0.0f);
    damageEffectTimeFactor_.set(0.0f);
    damageHarvested_.set(false);
}

void EntityTileDamageStatus::damage(TileDamageParameters const& damageParameters,
                                    TileDamage const& damage) {
    auto percentageDelta = damageParameters.damage_fraction(damage);
    damagePercentage_.set(std::min(1.0f, damagePercentage_.get() + percentageDelta));
    damageHarvested_.set(damage.harvestLevel >= damageParameters.required_harvest_level());
    damageType_.set(damage.type);

    if (percentageDelta > 0)
        damageEffectTimeFactor_.set(damageParameters.maximum_effect_time());
}

void EntityTileDamageStatus::recover(TileDamageParameters const& damageParameters, float dt) {
    // Once the tile becomes dead, it should not recover from it
    if (healthy() || dead())
        return;

    damagePercentage_.set(damagePercentage_.get() - damageParameters.recovery_fraction(dt));
    damageEffectTimeFactor_.set(damageEffectTimeFactor_.get() - dt);

    if (damagePercentage_.get() <= 0.0f) {
        damagePercentage_.set(0.0f);
        damageEffectTimeFactor_.set(0.0f);
        damageType_.set(TileDamageType::Protected);
    }
}

bool EntityTileDamageStatus::healthy() const {
    return damagePercentage_.get() <= 0.0f;
}

bool EntityTileDamageStatus::damaged() const {
    return damagePercentage_.get() > 0.0f;
}

bool EntityTileDamageStatus::damage_protected() const {
    return damageType_.get() == TileDamageType::Protected;
}

bool EntityTileDamageStatus::dead() const {
    return damagePercentage_.get() >= 1.0f && damageType_.get() != TileDamageType::Protected;
}

bool EntityTileDamageStatus::harvested() const {
    return damageHarvested_.get();
}

}  // namespace Star
