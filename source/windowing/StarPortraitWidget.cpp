import std;
import star.format;
import star.json;
import star.json_codec;
import star.json_extra;
import star.string;
import star.math_common;
import star.vector;
import star.rect;
import star.list;
import star.asset_path;
import star.casting;
import star.input_event;
import star.ref_ptr;
import star.renderer;
import star.game_types;
import star.assets;
import star.content_runtime;
import star.image_metadata_database;
import star.drawable;
import star.entity;
import star.portrait_entity;
import star.humanoid;
import star.player;
import star.asset_texture_group;
import star.gui_context;
import star.widget;
import star.portrait_widget;

namespace Star {
namespace {

std::optional<std::reference_wrapper<Player>>
preview_player(std::shared_ptr<PortraitEntity> const& entity) {
    auto player = entity ? as_ref<Player>(*entity) : std::nullopt;
    if (!player || player->get().in_world() || player->get().invisible())
        return {};
    return player;
}

}  // namespace

std::expected<std::shared_ptr<PortraitWidget>, StarException>
PortraitWidget::create(GuiContext& context, std::shared_ptr<PortraitEntity> entity) {
    return create(context, std::move(entity), {});
}

std::expected<std::shared_ptr<PortraitWidget>, StarException>
PortraitWidget::create(GuiContext& context, std::shared_ptr<PortraitEntity> entity, Layout layout) {
    auto widget = std::make_shared<PortraitWidget>(ConstructionKey{}, context, layout);
    if (auto result = widget->set_entity(std::move(entity)); !result)
        return std::unexpected(std::move(result.error()));
    return widget;
}

RectI PortraitWidget::get_scissor_rect() const {
    return no_scissor();
}

std::expected<void, StarException> PortraitWidget::render_impl() {
    if (auto result = refresh_(); !result)
        return result;

    auto& gui = context();
    auto const interfaceScale = gui.interface_scale();
    auto position = screen_position();
    if (layout_.icon || !entity_) {
        auto target = gui.renderer();
        if (!target)
            return std::unexpected(std::move(target.error()));
        auto textures = gui.asset_texture_group();
        if (!textures)
            return std::unexpected(std::move(textures.error()));

        auto const imageScale = interfaceScale * layout_.scale;
        auto drawImage = [&](AssetPath const& image,
                             bool icon) -> std::expected<void, StarException> {
            auto texture = textures->get().load_texture(image);
            if (!texture)
                return std::unexpected(std::move(texture.error()));

            // Truncate each half-size in logical pixels before adding the unscaled icon offset.
            auto const half = Vec2F((*texture)->size()) * layout_.scale * 0.5f;
            Vec2I shifted;
            for (unsigned axis = 0; axis < 2; ++axis) {
                if (!is_finite(half[axis]) || half[axis] < std::numeric_limits<int>::min() ||
                    static_cast<double>(half[axis]) > std::numeric_limits<int>::max())
                    return std::unexpected(GuiException("Portrait image center out of range"));
                auto const center = static_cast<std::int64_t>(half[axis]);
                auto const coordinate =
                    position[axis] + (icon ? center + images_.iconOffset[axis] : -center);
                if (!std::in_range<int>(coordinate))
                    return std::unexpected(GuiException("Portrait image position out of range"));
                shifted[axis] = static_cast<int>(coordinate);
            }
            auto const corner = Vec2F(icon ? position : shifted) * interfaceScale;
            target->get().immediate_primitives().emplace_back(std::in_place_type<RenderQuad>,
                                                              std::move(*texture), corner,
                                                              imageScale);
            position = shifted;
            return {};
        };
        if (layout_.icon) {
            if (auto result = drawImage(images_.icon, true); !result)
                return result;
        }
        if (!entity_)
            return drawImage(images_.placeholder(layout_.mode), false);
    }

    std::shared_ptr<Humanoid> humanoid;
    if (layout_.renderHumanoid) {
        if (auto player = as_ref<Player>(*entity_); player && !player->get().is_perma_dead())
            humanoid = player->get().humanoid();
    }
    auto portrait = humanoid ? humanoid->render(false, false) : entity_->portrait(layout_.mode);
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto const scale = humanoid ? layout_.scale * TILE_PIXELS : layout_.scale;
    auto const origin = Vec2F(position) * interfaceScale;
    for (auto& drawable : *portrait) {
        // Scale geometry first; only the interface projection scales line widths.
        if (scale != 1.0f)
            drawable.scale(scale);
        if (auto result = gui.draw_drawable(drawable, origin, interfaceScale); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> PortraitWidget::Images::load(Assets const& assets) {
    auto config = assets.json("/interface.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto fullImage = config->get<String>("portraitNullPlayerImageFull");
    if (!fullImage)
        return std::unexpected(std::move(fullImage.error()));
    auto partImage = config->get<String>("portraitNullPlayerImagePart");
    if (!partImage)
        return std::unexpected(std::move(partImage.error()));
    auto iconImage = config->get<String>("portraitIconImage");
    if (!iconImage)
        return std::unexpected(std::move(iconImage.error()));
    auto offset =
        json_detail::require_field(*config, "portraitIconOffset").and_then([](auto field) {
            return json_decode<Vec2I>(field.get());
        });
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    full = AssetPath(*fullImage);
    part = AssetPath(*partImage);
    icon = AssetPath(*iconImage);
    iconOffset = *offset;
    return {};
}

AssetPath const& PortraitWidget::Images::placeholder(PortraitMode mode) const {
    return mode == PortraitMode::Head || mode == PortraitMode::Bust ? part : full;
}

std::expected<void, StarException>
PortraitWidget::set_entity(std::shared_ptr<PortraitEntity> entity) {
    if (auto result = apply_layout_(entity, layout_, Change::Bind); !result)
        return result;
    entity_ = std::move(entity);
    return {};
}

bool PortraitWidget::Metrics::matches_(std::shared_ptr<PortraitEntity> const& entity, Layout layout,
                                       Revision revision, bool dead) const {
    return revision_ == revision && mode_ == layout.mode && scale_ == layout.scale &&
           dead_ == dead && entity_.lock() == entity;
}

std::expected<void, StarException>
PortraitWidget::set_preview(std::shared_ptr<PortraitEntity> entity, Metrics& metrics) {
    auto player = layout_.icon ? std::nullopt : preview_player(entity);
    if (!player) {
        auto result = set_entity(std::move(entity));
        if (result)
            metrics = {};
        return result;
    }

    bool const dead = player->get().is_perma_dead();
    if (metrics.matches_(entity, layout_, revision_, dead) && current_()) {
        // A metrics hit skips Player::portrait, not its out-of-world armor sync.
        if (!dead) {
            if (auto result = player->get().refresh_humanoid(); !result)
                return result;
        }
        Widget::set_size(metrics.size_);
        naturalSize_ = true;
        entity_ = std::move(entity);
        return {};
    }

    if (auto result = set_entity(std::move(entity)); !result)
        return result;
    metrics.entity_ = entity_;
    metrics.revision_ = revision_;
    metrics.mode_ = layout_.mode;
    metrics.scale_ = layout_.scale;
    metrics.dead_ = dead;
    metrics.size_ = size();
    return {};
}

void PortraitWidget::clear_preview() noexcept {
    entity_.reset();
}

std::expected<void, StarException> PortraitWidget::set_mode(PortraitMode mode) {
    auto layout = layout_;
    layout.mode = mode;
    return apply_layout_(entity_, layout, Change::Layout);
}

std::expected<void, StarException> PortraitWidget::set_scale(float scale) {
    auto layout = layout_;
    layout.scale = scale;
    return apply_layout_(entity_, layout, Change::Layout);
}

void PortraitWidget::set_size(Vec2I const& size) {
    naturalSize_ = false;
    Widget::set_size(size);
}

std::expected<bool, StarException> PortraitWidget::send_event(InputEvent const&) {
    return false;
}

bool PortraitWidget::current_() const {
    auto assets = assets_.lock();
    return assets && revision_.generation == context().content().publication() &&
           revision_.epoch == assets->reload_epoch();
}

std::expected<void, StarException> PortraitWidget::refresh_() {
    if (current_())
        return {};
    return apply_layout_(entity_, layout_, Change::Reload);
}

std::expected<void, StarException>
PortraitWidget::apply_layout_(std::shared_ptr<PortraitEntity> const& entity, Layout layout,
                              Change change) {
    if (!is_finite(layout.scale))
        return std::unexpected(GuiException("Invalid portrait scale"));

    // A reload can change the configured paths as well as the images behind them.
    auto binding = context().content().pin();
    std::optional<Images> replacement;
    std::shared_ptr<Assets const> assets;
    Revision revision;
    if (change == Change::Reload || !current_()) {
        auto const& content = binding.snapshot();
        revision.generation = content.publication();
        auto loaded = content.get<Assets>();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        assets = std::move(*loaded);
        revision.epoch = assets->reload_epoch();
        if (auto result = replacement.emplace().load(*assets); !result)
            return result;
    }

    // Explicit setters restore natural sizing; a background reload respects set_size.
    bool const resize = change != Change::Reload || naturalSize_;
    Vec2I size;
    if (resize || layout.icon || !entity) {
        auto measured = measure_(entity, layout, replacement ? *replacement : images_);
        if (!measured)
            return std::unexpected(std::move(measured.error()));
        size = *measured;
    }

    // Icon bounds come from the frame, so binding never needs to generate the portrait.
    if (change == Change::Bind && layout.icon) {
        if (auto player = preview_player(entity); player && !player->get().is_perma_dead()) {
            if (auto result = player->get().refresh_humanoid(); !result)
                return result;
        }
    }

    if (replacement) {
        images_ = std::move(*replacement);
        assets_ = assets;
        revision_ = revision;
    }
    layout_ = layout;
    if (resize) {
        Widget::set_size(size);
        naturalSize_ = true;
    }
    return {};
}

std::expected<Vec2I, StarException>
PortraitWidget::measure_(std::shared_ptr<PortraitEntity> const& entity, Layout layout,
                         Images const& images) const {
    auto metadata = context().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    Vec2F extent;
    if (layout.icon || !entity) {
        auto const& image = layout.icon ? images.icon : images.placeholder(layout.mode);
        auto imageSize = (*metadata)->image_size(image);
        if (!imageSize)
            return std::unexpected(std::move(imageSize.error()));
        extent = Vec2F(*imageSize);
    } else {
        // Even a live humanoid preview uses stable, pixel-space portrait bounds for layout.
        auto portrait = entity->portrait(layout.mode);
        if (!portrait)
            return std::unexpected(std::move(portrait.error()));
        auto bounds = Drawable::bound_box_all(**metadata, *portrait, false);
        if (!bounds)
            return std::unexpected(std::move(bounds.error()));
        extent = bounds->is_null() ? Vec2F{} : bounds->size();
    }
    auto const pixels = (extent * std::abs(layout.scale)).ceil();
    for (auto length : pixels) {
        if (!is_finite(length) || length < 0 ||
            static_cast<double>(length) > std::numeric_limits<int>::max())
            return std::unexpected(GuiException("Portrait bounds exceed widget coordinate range"));
    }
    return Vec2I(pixels);
}

}  // namespace Star
