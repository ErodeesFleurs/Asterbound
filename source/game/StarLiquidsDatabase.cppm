module;
import std;
import star.string;
import star.format;
import star.json;
import star.either;
import star.vector;
import star.liquid_types;
import star.material_types;
import star.map;
import star.cellular_liquid;
import star.item_descriptor;

namespace Star {
class Assets;
class MaterialDatabase;

struct LiquidExceptionTag {
    static constexpr std::string_view name() {
        return "LiquidException";
    }
};
using LiquidException = StarError<LiquidExceptionTag, StarException>;

[[nodiscard]] std::expected<float, StarException> load_liquid_bucket_size(Assets const& assets);

using LiquidInteractionResult = Either<MaterialId, LiquidId>;

struct LiquidSettings {
    String name;
    LiquidId id = EMPTY_LIQUID_ID;
    String path;
    Json config;
    String description;

    unsigned tickDelta = 0;
    Vec4B liquidColor;
    Vec3F radiantLightLevel;
    ItemDescriptor itemDrop;
    JsonArray statusEffects;

    HashMap<LiquidId, LiquidInteractionResult> interactions;
};

class LiquidsDatabase {
public:
    [[nodiscard]]
    static std::expected<std::shared_ptr<LiquidsDatabase>, StarException>
    create(Assets const& assets, MaterialDatabase const& materialDatabase);

    LiquidCellEngineParameters liquid_engine_parameters() const;
    float background_drain() const;

    StringList liquid_names() const;

    // Borrows this database's settings in ascending ID order, excluding "empty".
    [[nodiscard]] std::span<LiquidSettings const> all_liquid_settings() const&;
    std::span<LiquidSettings const> all_liquid_settings() const&& = delete;

    bool is_liquid_name(String const& name) const;
    bool is_valid_liquid_id(LiquidId liquidId) const;

    [[nodiscard]]
    std::expected<LiquidId, StarException> liquid_id(String const& name) const;
    [[nodiscard]]
    std::expected<String, StarException> liquid_name(LiquidId liquidId) const;
    [[nodiscard]]
    std::expected<String, StarException> liquid_description(LiquidId liquidId,
                                                            String const& species) const;
    [[nodiscard]]
    std::expected<String, StarException> liquid_description(LiquidId liquidId) const;

    // Borrows from this database; absent for empty_liquid_id and unregistered IDs.
    [[nodiscard]] std::optional<std::reference_wrapper<LiquidSettings const>>
    liquid_settings(LiquidId liquidId) const&;
    std::optional<std::reference_wrapper<LiquidSettings const>>
    liquid_settings(LiquidId liquidId) const&& = delete;

    Vec3F radiant_light(LiquidLevel level) const;

    std::optional<LiquidInteractionResult> interact(LiquidId target, LiquidId other) const;
private:
    LiquidsDatabase() = default;
    LiquidsDatabase(LiquidsDatabase const&) = delete;
    LiquidsDatabase& operator=(LiquidsDatabase const&) = delete;

    LiquidCellEngineParameters liquidEngineParameters_;
    float backgroundDrain_ = 0;
    std::vector<LiquidSettings> settings_;
    // Dense slots are numbered from 1; zero means the ID has no settings.
    std::array<LiquidId, std::size_t{1} + std::numeric_limits<LiquidId>::max()> settingSlots_{};
    StringMap<LiquidId> liquidNames_;
};

inline float LiquidsDatabase::background_drain() const {
    return backgroundDrain_;
}

inline std::span<LiquidSettings const> LiquidsDatabase::all_liquid_settings() const& {
    return settings_;
}

inline bool LiquidsDatabase::is_liquid_name(String const& name) const {
    return liquidNames_.contains(name);
}

inline bool LiquidsDatabase::is_valid_liquid_id(LiquidId liquidId) const {
    return liquidId == EMPTY_LIQUID_ID || settingSlots_[liquidId] != 0;
}

inline std::optional<std::reference_wrapper<LiquidSettings const>>
LiquidsDatabase::liquid_settings(LiquidId liquidId) const& {
    if (auto slot = settingSlots_[liquidId])
        return std::cref(settings_[slot - 1]);
    return std::nullopt;
}

inline Vec3F LiquidsDatabase::radiant_light(LiquidLevel level) const {
    if (auto settings = liquid_settings(level.liquid))
        return settings->get().radiantLightLevel * level.level;
    return {};
}

}  // namespace Star

export module star.liquids_database;

export namespace Star {
using ::Star::LiquidExceptionTag;
using ::Star::LiquidException;
using ::Star::load_liquid_bucket_size;
using ::Star::LiquidInteractionResult;
using ::Star::LiquidSettings;
using ::Star::LiquidsDatabase;
}  // namespace Star
