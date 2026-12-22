module;

import std;

import star.format;
import star.json;
import star.math_common;
namespace Star {

using MaterialId = std::uint16_t;
using MaterialHue = std::uint8_t;
enum class FallingBehavior : std::uint8_t { Stationary, Falling, Cascading };

// Empty and non-colliding.
inline constexpr MaterialId EMPTY_MATERIAL_ID = 65535;

// Empty and colliding. Also used as a placeholder in world generation, and to
// signal a block which has not yet been loaded
inline constexpr MaterialId NULL_MATERIAL_ID = 65534;

// Invisible colliding material used for pre-drawn world structures.
inline constexpr MaterialId STRUCTURE_MATERIAL_ID = 65533;

// Placeholder material used in dungeon generation for biome native ground
// material.
inline constexpr MaterialId BIOME5_MATERIAL_ID = 65532;
inline constexpr MaterialId BIOME4_MATERIAL_ID = 65531;
inline constexpr MaterialId BIOME3_MATERIAL_ID = 65530;
inline constexpr MaterialId BIOME2_MATERIAL_ID = 65529;
inline constexpr MaterialId BIOME1_MATERIAL_ID = 65528;
inline constexpr MaterialId BIOME_MATERIAL_ID = 65527;

// invisible walls that can't be connected to or grappled
inline constexpr MaterialId BOUNDARY_MATERIAL_ID = 65526;

// default generic object metamaterials
inline constexpr MaterialId OBJECT_SOLID_MATERIAL_ID = 65500;
inline constexpr MaterialId OBJECT_PLATFORM_MATERIAL_ID = 65501;

// Material IDs 65500 and above are reserved for engine-specified metamaterials
inline constexpr MaterialId FIRST_ENGINE_META_MATERIAL_ID = 65500;

// Material IDs 65000 - 65499 are reserved for configurable metamaterials
// to be used by tile entities or scripts
inline constexpr MaterialId FIRST_META_MATERIAL_ID = 65000;

using MaterialColorVariant = std::uint8_t;
inline constexpr MaterialColorVariant DEFAULT_MATERIAL_COLOR_VARIANT = 0;
inline constexpr MaterialColorVariant MAX_MATERIAL_COLOR_VARIANT = 8;

using ModId = std::uint16_t;

// Tile has no tilemod
inline constexpr ModId NO_MOD_ID = 65535;

// Placeholder mod used in dungeon generation for biome native ground mod.
inline constexpr ModId BIOME_MOD_ID = 65534;
inline constexpr ModId UNDERGROUND_BIOME_MOD_ID = 65533;

// The first mod id that is reserved for special hard-coded mod values.
inline constexpr ModId FIRST_META_MOD = 65520;

template <typename T>
concept material_storage_value = std::same_as<T, MaterialId> || std::same_as<T, MaterialHue>;

// Validate the stored width, not registration: world data may contain sentinel IDs.
template <material_storage_value T, std::integral I>
[[nodiscard]] std::expected<T, StarException> checked_material_value(I value,
                                                                     std::string_view field) {
    if (!std::in_range<T>(+value))
        return std::unexpected(
            StarException(Star::format("{} value {} is out of range [0, {}]", field, +value,
                                       +std::numeric_limits<T>::max())));
    return static_cast<T>(value);
}

template <material_storage_value T>
[[nodiscard]] std::expected<T, StarException> checked_material_value(Json const& value,
                                                                     std::string_view field) {
    // Every representable stored value is exact in double. Check before casting
    // so fractional inputs cannot become valid IDs, even immediately below zero.
    auto number = value.as<double>();
    if (!number)
        return std::unexpected(std::move(number.error()));
    if (!is_finite(*number) || *number < 0 || *number > std::numeric_limits<T>::max() ||
        std::trunc(*number) != *number)
        return std::unexpected(
            StarException(Star::format("{} must be an integer in [0, {}], got {}", field,
                                       +std::numeric_limits<T>::max(), *number)));
    return static_cast<T>(*number);
}

[[nodiscard]] inline std::expected<MaterialId, StarException>
biome_material_for_variant(std::int64_t variant) {
    if (variant < 0 || variant > BIOME5_MATERIAL_ID - BIOME_MATERIAL_ID)
        return std::unexpected(
            StarException(Star::format("surface variant {} is out of range [0, 5]", variant)));
    return static_cast<MaterialId>(BIOME_MATERIAL_ID + variant);
}

[[nodiscard]] constexpr float material_hue_to_degrees(MaterialHue hue) noexcept {
    return hue * 360.0f / 255.0f;
}

[[nodiscard]] inline std::expected<MaterialHue, StarException>
material_hue_from_degrees(float degrees) {
    if (!is_finite(degrees))
        return std::unexpected(StarException("Material hue in degrees must be finite"));
    // Truncate while signed; only the integer conversion wraps negative hues.
    return static_cast<MaterialHue>(static_cast<int>(std::fmod(degrees, 360.0f) * 255.0f / 360.0f));
}

[[nodiscard]] constexpr bool is_real_material(MaterialId material) noexcept {
    return material < FIRST_META_MATERIAL_ID;
}

// Connectivity is independent of catalog registration and collision.
[[nodiscard]] constexpr bool is_connectable_material(MaterialId material) noexcept {
    return material != NULL_MATERIAL_ID && material != EMPTY_MATERIAL_ID &&
           material != BOUNDARY_MATERIAL_ID;
}

[[nodiscard]] constexpr bool is_biome_material(MaterialId material) noexcept {
    return material >= BIOME_MATERIAL_ID && material <= BIOME5_MATERIAL_ID;
}

[[nodiscard]] constexpr bool is_real_mod(ModId mod) noexcept {
    return mod < FIRST_META_MOD;
}

[[nodiscard]] constexpr bool is_biome_mod(ModId mod) noexcept {
    return mod == BIOME_MOD_ID || mod == UNDERGROUND_BIOME_MOD_ID;
}
}  // namespace Star

export module star.material_types;

export namespace Star {
using ::Star::MaterialId;
using ::Star::MaterialHue;
using ::Star::FallingBehavior;
using ::Star::EMPTY_MATERIAL_ID;
using ::Star::NULL_MATERIAL_ID;
using ::Star::STRUCTURE_MATERIAL_ID;
using ::Star::BIOME5_MATERIAL_ID;
using ::Star::BIOME4_MATERIAL_ID;
using ::Star::BIOME3_MATERIAL_ID;
using ::Star::BIOME2_MATERIAL_ID;
using ::Star::BIOME1_MATERIAL_ID;
using ::Star::BIOME_MATERIAL_ID;
using ::Star::BOUNDARY_MATERIAL_ID;
using ::Star::OBJECT_SOLID_MATERIAL_ID;
using ::Star::OBJECT_PLATFORM_MATERIAL_ID;
using ::Star::FIRST_ENGINE_META_MATERIAL_ID;
using ::Star::FIRST_META_MATERIAL_ID;
using ::Star::MaterialColorVariant;
using ::Star::DEFAULT_MATERIAL_COLOR_VARIANT;
using ::Star::MAX_MATERIAL_COLOR_VARIANT;
using ::Star::ModId;
using ::Star::NO_MOD_ID;
using ::Star::BIOME_MOD_ID;
using ::Star::UNDERGROUND_BIOME_MOD_ID;
using ::Star::FIRST_META_MOD;
using ::Star::material_storage_value;
using ::Star::checked_material_value;
using ::Star::biome_material_for_variant;
using ::Star::material_hue_to_degrees;
using ::Star::material_hue_from_degrees;
using ::Star::is_real_material;
using ::Star::is_connectable_material;
using ::Star::is_biome_material;
using ::Star::is_real_mod;
using ::Star::is_biome_mod;
}  // namespace Star
