import star.json_extra;
import std;
import star.json;
import star.json_codec;
import star.color;
import star.string;
import star.string_view;
import star.bi_map;
import star.vector;
import star.game_types;
import star.liquid_types;
import star.material_types;
import star.entity_rendering_types;
import star.lexical_cast;
import star.format;

namespace Star {

namespace {
constexpr auto RENDER_LAYER_NAMES = std::to_array<std::pair<EntityRenderLayer, std::string_view>>({
    {RENDER_LAYER_BACKGROUND_OVERLAY, "BackgroundOverlay"},
    {RENDER_LAYER_BACKGROUND_TILE, "BackgroundTile"},
    {RENDER_LAYER_PLATFORM, "Platform"},
    {RENDER_LAYER_PLANT, "Plant"},
    {RENDER_LAYER_PLANT_DROP, "PlantDrop"},
    {RENDER_LAYER_OBJECT, "Object"},
    {RENDER_LAYER_PREVIEW_OBJECT, "PreviewObject"},
    {RENDER_LAYER_BACK_PARTICLE, "BackParticle"},
    {RENDER_LAYER_VEHICLE, "Vehicle"},
    {RENDER_LAYER_EFFECT, "Effect"},
    {RENDER_LAYER_PROJECTILE, "Projectile"},
    {RENDER_LAYER_MONSTER, "Monster"},
    {RENDER_LAYER_NPC, "Npc"},
    {RENDER_LAYER_PLAYER, "Player"},
    {RENDER_LAYER_ITEM_DROP, "ItemDrop"},
    {RENDER_LAYER_LIQUID, "Liquid"},
    {RENDER_LAYER_MIDDLE_PARTICLE, "MiddleParticle"},
    {RENDER_LAYER_FOREGROUND_TILE, "ForegroundTile"},
    {RENDER_LAYER_FOREGROUND_ENTITY, "ForegroundEntity"},
    {RENDER_LAYER_FOREGROUND_OVERLAY, "ForegroundOverlay"},
    {RENDER_LAYER_FRONT_PARTICLE, "FrontParticle"},
    {RENDER_LAYER_OVERLAY, "Overlay"},
});
}

std::string_view render_layer_group(EntityRenderLayer layer) noexcept {
    return PerfectEnumMap<RENDER_LAYER_NAMES>::find_name(layer & ~RENDER_LAYER_LOWER_MASK)
        .value_or("");
}

std::expected<EntityRenderLayer, StarException> parse_render_layer(StringView renderLayer) {
    auto name = renderLayer.utf8();
    // '+' has priority even when '-' appears earlier in the spelling.
    auto separator = name.find('+');
    bool subtract = separator == std::string_view::npos;
    if (subtract)
        separator = name.find('-');
    EntityRenderLayer offset = 0;
    if (separator != std::string_view::npos) {
        auto amount = lexical_cast<int>(name.substr(separator + 1));
        if (!amount) {
            // Legacy delimiter searches diagnose malformed UTF-8 before a bad
            // number, but only if the searches actually traverse those bytes.
            for (StringView sign : {StringView("+"), StringView("-")}) {
                if (auto found = renderLayer.contains(sign); !found)
                    return std::unexpected(std::move(found.error()));
            }
            return std::unexpected(std::move(amount.error()));
        }
        offset = static_cast<EntityRenderLayer>(*amount);
        if (subtract)
            offset = 0u - offset;
        name = name.substr(0, separator);
    }
    auto layer = enum_value<RENDER_LAYER_NAMES>(name);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    return *layer + offset;
}

PreviewTile::PreviewTile(Vec2I const& position, bool foreground, MaterialId matId,
                         MaterialHue hueShift, bool updateMatId)
    : position(position),
      foreground(foreground),
      matId(matId),
      hueShift(hueShift),
      updateMatId(updateMatId) {}

PreviewTile::PreviewTile(Vec2I const& position, bool foreground, Vec3B const& light,
                         bool updateLight)
    : position(position),
      foreground(foreground),
      light(light),
      updateLight(updateLight) {}

PreviewTile::PreviewTile(Vec2I const& position, bool foreground, MaterialId matId,
                         MaterialHue hueShift, bool updateMatId, Vec3B const& light,
                         bool updateLight, MaterialColorVariant colorVariant)
    : position(position),
      foreground(foreground),
      matId(matId),
      hueShift(hueShift),
      updateMatId(updateMatId),
      colorVariant(colorVariant),
      light(light),
      updateLight(updateLight) {}

PreviewTile::PreviewTile(Vec2I const& position, LiquidId liqId)
    : position(position),
      foreground(true),
      liqId(liqId) {}

std::expected<OverheadBar, StarException> OverheadBar::create(Json const& json) {
    OverheadBar bar;
    auto position = json.opt("position");
    if (!position)
        return std::unexpected(std::move(position.error()));
    if (*position) {
        auto parsed = json_decode<Vec2F>(**position);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        bar.entityPosition = *parsed;
    }
    auto icon = json.opt<String>("icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    bar.icon = std::move(*icon);
    auto percentage = json.get<float>("percentage");
    if (!percentage)
        return std::unexpected(std::move(percentage.error()));
    bar.percentage = *percentage;
    auto color = json.get<Color>("color");
    if (!color)
        return std::unexpected(std::move(color.error()));
    bar.color = std::move(*color);
    auto detailOnly = json.get<bool>("detailOnly", false);
    if (!detailOnly)
        return std::unexpected(std::move(detailOnly.error()));
    bar.detailOnly = *detailOnly;
    return bar;
}

OverheadBar::OverheadBar(std::optional<String> icon, float percentage, Color color, bool detailOnly)
    : icon(std::move(icon)),
      percentage(percentage),
      color(std::move(color)),
      detailOnly(detailOnly) {}

}  // namespace Star
