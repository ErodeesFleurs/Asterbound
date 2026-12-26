module;
import std;
import star.json;
import star.format;

import star.color;
import star.string;
import star.string_view;
import star.bi_map;
import star.vector;
import star.game_types;
import star.liquid_types;
import star.material_types;

namespace Star {

// Captured once for a display frame. World geometry, lights and overlays share
// the same sample and scheduler-discontinuity epoch; this is not simulation time.
class PresentationContext {
public:
    explicit PresentationContext(float interpolation = 1.0f, std::uint64_t epoch = 0)
        : interpolation_(std::clamp(interpolation, 0.0f, 1.0f)),
          epoch_(epoch) {}

    float interpolation() const {
        return interpolation_;
    }
    std::uint64_t epoch() const {
        return epoch_;
    }
    PresentationContext current() const {
        return PresentationContext(1.0f, epoch_);
    }
private:
    float interpolation_;
    std::uint64_t epoch_;
};

using EntityRenderLayer = std::uint32_t;

inline constexpr unsigned RENDER_LAYER_UPPER_BITS = 5;
inline constexpr unsigned RENDER_LAYER_LOWER_BITS = 32 - RENDER_LAYER_UPPER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_LOWER_MASK =
    static_cast<EntityRenderLayer>(-1) >> RENDER_LAYER_UPPER_BITS;

inline constexpr EntityRenderLayer RENDER_LAYER_BACKGROUND_OVERLAY = 1u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_BACKGROUND_TILE = 2u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_PLATFORM = 3u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_PLANT = 4u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_PLANT_DROP = 5u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_OBJECT = 6u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_PREVIEW_OBJECT = 7u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_BACK_PARTICLE = 8u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_VEHICLE = 9u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_EFFECT = 10u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_PROJECTILE = 11u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_MONSTER = 12u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_NPC = 13u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_PLAYER = 14u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_ITEM_DROP = 15u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_LIQUID = 16u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_MIDDLE_PARTICLE = 17u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_FOREGROUND_TILE = 18u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_FOREGROUND_ENTITY = 19u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_FOREGROUND_OVERLAY = 20u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_FRONT_PARTICLE = 21u << RENDER_LAYER_LOWER_BITS;
inline constexpr EntityRenderLayer RENDER_LAYER_OVERLAY = 22u << RENDER_LAYER_LOWER_BITS;

constexpr EntityRenderLayer vehicle_layer_offset(EntityId entityId,
                                                 EntityRenderLayer vehicleLayer) {
    return (static_cast<EntityRenderLayer>(entityId) * 4u + vehicleLayer) & RENDER_LAYER_LOWER_MASK;
}

[[nodiscard]] std::expected<EntityRenderLayer, StarException>
parse_render_layer(StringView renderLayer);

// Static table storage; an arbitrary packed layer may have no named group.
std::string_view render_layer_group(EntityRenderLayer layer) noexcept;

struct PreviewTile {
    PreviewTile() = default;
    PreviewTile(Vec2I const& position, bool foreground, MaterialId matId, MaterialHue hueShift,
                bool updateMatId);
    PreviewTile(Vec2I const& position, bool foreground, Vec3B const& light, bool updateLight);
    PreviewTile(Vec2I const& position, bool foreground, MaterialId matId, MaterialHue hueShift,
                bool updateMatId, Vec3B const& light, bool updateLight,
                MaterialColorVariant colorVariant);
    PreviewTile(Vec2I const& position, LiquidId liqId);

    Vec2I position;
    bool foreground = false;

    LiquidId liqId = EMPTY_LIQUID_ID;
    MaterialId matId = NULL_MATERIAL_ID;
    MaterialHue hueShift = 0;
    bool updateMatId = false;
    MaterialColorVariant colorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
    Vec3B light;
    bool updateLight = false;
};

struct OverheadBar {
    OverheadBar() = default;
    [[nodiscard]] static std::expected<OverheadBar, StarException> create(Json const& json);
    OverheadBar(std::optional<String> icon, float percentage, Color color, bool detailOnly);

    Vec2F entityPosition;
    std::optional<String> icon;
    float percentage = 0.0f;
    Color color;
    bool detailOnly = false;
};

enum class EntityHighlightEffectType { None, Interactive, Inspectable, Interesting, Inspected };
inline constexpr auto ENTITY_HIGHLIGHT_EFFECT_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<EntityHighlightEffectType, std::string_view>>(
        {{EntityHighlightEffectType::None, "none"},
         {EntityHighlightEffectType::Interactive, "interactive"},
         {EntityHighlightEffectType::Inspectable, "inspectable"},
         {EntityHighlightEffectType::Interesting, "interesting"},
         {EntityHighlightEffectType::Inspected, "inspected"}}));

struct EntityHighlightEffect {
    EntityHighlightEffectType type = EntityHighlightEffectType::None;
    float level = 0.0f;
};

}  // namespace Star

export module star.entity_rendering_types;

export namespace Star {
using ::Star::PresentationContext;
using ::Star::EntityRenderLayer;
using ::Star::parse_render_layer;
using ::Star::render_layer_group;
using ::Star::vehicle_layer_offset;
using ::Star::PreviewTile;
using ::Star::OverheadBar;
using ::Star::EntityHighlightEffectType;
using ::Star::ENTITY_HIGHLIGHT_EFFECT_TYPE_NAMES;
using ::Star::EntityHighlightEffect;
using ::Star::RENDER_LAYER_UPPER_BITS;
using ::Star::RENDER_LAYER_LOWER_BITS;
using ::Star::RENDER_LAYER_LOWER_MASK;
using ::Star::RENDER_LAYER_BACKGROUND_OVERLAY;
using ::Star::RENDER_LAYER_BACKGROUND_TILE;
using ::Star::RENDER_LAYER_PLATFORM;
using ::Star::RENDER_LAYER_PLANT;
using ::Star::RENDER_LAYER_PLANT_DROP;
using ::Star::RENDER_LAYER_OBJECT;
using ::Star::RENDER_LAYER_PREVIEW_OBJECT;
using ::Star::RENDER_LAYER_BACK_PARTICLE;
using ::Star::RENDER_LAYER_VEHICLE;
using ::Star::RENDER_LAYER_EFFECT;
using ::Star::RENDER_LAYER_PROJECTILE;
using ::Star::RENDER_LAYER_MONSTER;
using ::Star::RENDER_LAYER_NPC;
using ::Star::RENDER_LAYER_PLAYER;
using ::Star::RENDER_LAYER_ITEM_DROP;
using ::Star::RENDER_LAYER_LIQUID;
using ::Star::RENDER_LAYER_MIDDLE_PARTICLE;
using ::Star::RENDER_LAYER_FOREGROUND_TILE;
using ::Star::RENDER_LAYER_FOREGROUND_ENTITY;
using ::Star::RENDER_LAYER_FOREGROUND_OVERLAY;
using ::Star::RENDER_LAYER_FRONT_PARTICLE;
using ::Star::RENDER_LAYER_OVERLAY;
}  // namespace Star
