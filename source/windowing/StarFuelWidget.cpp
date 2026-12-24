import std;
import star.format;
import star.json;
import star.vector;
import star.color;
import star.list;
import star.rect;
import star.ref_ptr;
import star.string;
import star.text;
import star.asset_path;
import star.interpolation;
import star.renderer;
import star.assets;
import star.content_runtime;
import star.anchor_types;
import star.text_painter;
import star.asset_texture_group;
import star.gui_context;
import star.widget;
import star.fuel_widget;

namespace Star {

std::expected<std::shared_ptr<FuelWidget>, StarException> FuelWidget::create(GuiContext& context) {
    auto assets = context.content().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto font = config->get("font");
    if (!font)
        return std::unexpected(std::move(font.error()));
    auto size = font->get<std::uint64_t>("buttonSize");
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (!*size || !std::in_range<unsigned>(*size))
        return std::unexpected(GuiException("font.buttonSize out of range"));

    TextStyle style;
    style.fontSize = static_cast<unsigned>(*size);
    auto styleJson = config->get("textStyle");
    if (!styleJson)
        return std::unexpected(std::move(styleJson.error()));
    if (auto loaded = style.load_json(*styleJson); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (!style.fontSize)
        return std::unexpected(GuiException("textStyle.fontSize out of range"));
    return std::make_shared<FuelWidget>(ConstructionKey{}, context, std::move(style));
}

FuelWidget::FuelWidget(ConstructionKey, GuiContext& context, TextStyle&& textStyle)
    : Widget(context),
      textStyle_(std::move(textStyle)) {
    textStyle_.color = Color::PALETTE_RED.to_rgba();
    disable_scissoring();
}

void FuelWidget::set_fuel(std::uint64_t current, std::uint64_t capacity, std::uint64_t preview) {
    if (current == current_ && capacity == capacity_ && preview == preview_)
        return;

    // A zero-capacity gauge has historically displayed a full bar.
    auto ratio = [capacity](std::uint64_t amount) {
        return amount >= capacity ? 1.0f
                                  : static_cast<float>(static_cast<double>(amount) / capacity);
    };
    if (preview != preview_ || capacity != capacity_) {
        caption_ = Star::format("Fuel {}/{}", preview, capacity);
        previewRatio_ = ratio(preview);
    }
    if (current != current_ || capacity != capacity_)
        currentRatio_ = ratio(current);
    textStyle_.color = (current || preview ? Color::PALETTE_WHITE : Color::PALETTE_RED).to_rgba();
    current_ = current;
    capacity_ = capacity;
    preview_ = preview;
}

std::expected<void, StarException> FuelWidget::render_impl() {
    static AssetPath const gaugePath{"/interface/fuel/fuelgauge.png"};
    static AssetPath const background{"/interface/fuel/fuelgaugebackground.png"};
    static AssetPath const green{"/interface/fuel/fuelgaugegreen.png"};
    static AssetPath const markings{"/interface/fuel/fuelgaugemarkings.png"};

    auto& gui = context();
    auto textures = gui.asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto gauge = textures->get().load_texture(gaugePath);
    if (!gauge)
        return std::unexpected(std::move(gauge.error()));
    auto target = gui.renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));

    // All layers use the main image's pixel coordinates, including modded overlays.
    auto const scale = gui.interface_scale();
    Vec2F const size((*gauge)->size());
    auto const bounds = RectF::with_size(Vec2F(screen_position()), size);
    auto const screen = bounds.scaled(scale);
    auto const uv = RectF::with_size({}, size);
    if (auto drawn = gui.draw_quad(background, uv, screen); !drawn)
        return drawn;

    auto edge = [&](float ratio) { return lerp(ratio, bounds.x_min(), bounds.x_max()) * scale; };
    auto const x = edge(currentRatio_);
    auto const u = currentRatio_ * size.x();
    if (previewRatio_ > currentRatio_) {
        RectF const greenUv(u, 0, previewRatio_ * size.x(), size.y());
        RectF const greenScreen(x, screen.y_min(), edge(previewRatio_), screen.y_max());
        if (auto drawn = gui.draw_quad(green, greenUv, greenScreen); !drawn)
            return drawn;
    }
    if (currentRatio_ > 0) {
        target->get().immediate_primitives().emplace_back(std::in_place_type<RenderQuad>,
                                                          std::move(*gauge), screen.min(), uv.min(),
                                                          Vec2F(x, screen.y_min()), Vec2F(u, 0),
                                                          Vec2F(x, screen.y_max()),
                                                          Vec2F(u, size.y()),
                                                          Vec2F(screen.x_min(), screen.y_max()),
                                                          Vec2F(0, size.y()));
    }
    if (auto drawn = gui.draw_quad(markings, uv, screen); !drawn)
        return drawn;

    auto applied = gui.set_text_style(textStyle_, scale);
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    auto text = gui.render_text(caption_, {bounds.center() * scale, HorizontalAnchor::HMidAnchor,
                                           VerticalAnchor::VMidAnchor});
    auto cleared = gui.clear_text_style();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return cleared;
}

}  // namespace Star
