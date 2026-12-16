import std;
import star.format;
import star.json;
import star.math_common;
import star.vector;
import star.rect;
import star.list;
import star.string;
import star.directives;
import star.asset_path;
import star.drawable;
import star.image_metadata_database;
import star.assets;
import star.content_runtime;
import star.gui_context;
import star.widget;
import star.image_widget;

namespace Star {
namespace {

// A set_image source has at most one directives group entry, retaining the
// original '?' suffix. Compare its parts without joining or parsing another path.
bool matches_image(AssetPath const& source, String const& image) {
    std::string_view remaining{image.utf8()};
    if (!remaining.starts_with(source.basePath.utf8()))
        return false;
    remaining.remove_prefix(source.basePath.utf8().size());
    if (source.subPath) {
        if (!remaining.starts_with(':') || !remaining.substr(1).starts_with(source.subPath->utf8()))
            return false;
        remaining.remove_prefix(1 + source.subPath->utf8().size());
    }
    auto const& directives = source.directives.list();
    return directives.empty() ? remaining.empty()
                              : remaining == directives.front().maybe_string()->get().utf8();
}

bool valid_layout(ImageWidget::Layout const& layout) {
    return is_finite(layout.scale) && is_finite(layout.rotation) && layout.minSize[0] >= 0 &&
           layout.minSize[1] >= 0 && layout.maxSize[0] >= 0 && layout.maxSize[1] >= 0;
}

// Preserve the requested scale across content changes. If the aspect ratio makes
// the constraints incompatible, the maximum is the hard limit.
float fit_scale(ImageWidget::Layout const& layout, Vec2F extent) {
    float lower{};
    float upper{std::numeric_limits<float>::max()};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        if (extent[axis] > 0) {
            lower = std::max(lower, layout.minSize[axis] / extent[axis]);
            upper = std::min(upper, layout.maxSize[axis] / extent[axis]);
        }
    }
    return std::copysign(std::min(upper, std::max(lower, std::abs(layout.scale))), layout.scale);
}

}  // namespace

std::expected<std::shared_ptr<ImageWidget>, StarException>
ImageWidget::create(GuiContext& context, String const& image) {
    auto widget = std::make_shared<ImageWidget>(ConstructionKey{}, context);
    if (!image.empty()) {
        if (auto result = widget->set_image(image); !result)
            return std::unexpected(std::move(result.error()));
    }
    return widget;
}

std::expected<List<Drawable>, StarException> ImageWidget::parse_drawables(GuiContext& context,
                                                                          Json const& config) {
    auto entries = config.array_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    List<Drawable> result;
    if (entries->get().empty())
        return result;
    auto metadata = context.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    result.reserve(entries->get().size());
    for (auto const& entry : entries->get()) {
        auto drawable = Drawable::create(**metadata, entry);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        result.push_back(std::move(*drawable));
    }
    return result;
}

std::expected<void, StarException> ImageWidget::render_impl() {
    if (baseDrawables_.empty())
        return {};
    auto& gui = context();
    float const scale{gui.interface_scale()};
    auto const origin = Vec2F(screen_position()) * scale + Vec2F(offset_);
    for (auto const& drawable : transformed_.empty() ? baseDrawables_ : transformed_) {
        if (auto result = gui.draw_drawable(drawable, origin, scale); !result)
            return result;
    }
    return {};
}

std::expected<String, StarException> ImageWidget::image() const {
    if (baseDrawables_.empty())
        return String{};
    if (!baseDrawables_.front().is_image())
        return std::unexpected(GuiException("Image widget drawable is not an image"));
    return AssetPath::join(baseDrawables_.front().image_part().image);
}

std::expected<void, StarException> ImageWidget::set_image(String const& image) {
    return set_image(image, layout_);
}

std::expected<void, StarException> ImageWidget::set_image(String const& image,
                                                          Layout const& layout) {
    if (image.empty())
        return set_drawables({}, layout);
    auto metadata = context().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable = Drawable::make_image(**metadata, image, 1.0f, false, {});
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    List<Drawable> source;
    source.push_back(std::move(*drawable));
    if (auto result = transform_(**metadata, source, layout); !result)
        return result;
    lastUpdate_.reset();
    baseDrawables_ = std::move(source);
    imageSource_ = true;
    return {};
}

std::expected<void, StarException> ImageWidget::set_list_background(String const& image) {
    // Lua may have replaced the source (including a custom drawable with the
    // same path) or overridden its size. Reuse only our own plain image.
    if (image.empty() && baseDrawables_.empty() && size() == Vec2I{})
        return {};
    if (imageSource_ && !image.empty() &&
        matches_image(baseDrawables_.front().image_part().image, image))
        return apply_layout_(layout_);
    return set_image(image);
}

std::expected<void, StarException> ImageWidget::set_drawables(List<Drawable> drawables) {
    return set_drawables(std::move(drawables), layout_);
}

std::expected<void, StarException> ImageWidget::set_drawables(List<Drawable> drawables,
                                                              Layout const& layout) {
    if (drawables.empty()) {
        if (!valid_layout(layout))
            return std::unexpected(GuiException("Invalid image layout"));
        layout_ = layout;
        transformed_.clear();
        set_size({});
    } else {
        auto metadata = context().content().get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        if (auto result = transform_(**metadata, drawables, layout); !result)
            return result;
    }
    lastUpdate_.reset();
    baseDrawables_ = std::move(drawables);
    imageSource_ = false;
    return {};
}

std::expected<void, StarException> ImageWidget::set_scale(float scale) {
    auto layout = layout_;
    layout.scale = scale;
    return apply_layout_(layout);
}

std::expected<void, StarException> ImageWidget::set_rotation(float rotation) {
    auto layout = layout_;
    layout.rotation = rotation;
    return apply_layout_(layout);
}

std::expected<void, StarException> ImageWidget::set_centered(bool centered) {
    auto layout = layout_;
    layout.centered = centered;
    return apply_layout_(layout);
}

std::expected<void, StarException> ImageWidget::set_trim(bool trim) {
    auto layout = layout_;
    layout.trim = trim;
    return apply_layout_(layout);
}

std::expected<void, StarException> ImageWidget::set_max_size(Vec2I const& size) {
    auto layout = layout_;
    layout.maxSize = size;
    return apply_layout_(layout);
}

std::expected<void, StarException> ImageWidget::set_min_size(Vec2I const& size) {
    auto layout = layout_;
    layout.minSize = size;
    return apply_layout_(layout);
}

RectI ImageWidget::screen_bound_rect() const {
    auto origin = screen_position();
    auto const extent = size();
    if (layout_.centered)
        origin -= extent / 2;
    return RectI::with_size(origin, extent);
}

std::expected<void, StarException> ImageWidget::apply_layout_(Layout const& layout) {
    if (baseDrawables_.empty())
        return set_drawables({}, layout);
    // Even an unchanged setter restores the measured size after widget.setSize.
    auto content = context().content().capture();
    auto generation = content.publication();
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto epoch = (*assets)->reload_epoch();
    if (lastUpdate_ && lastUpdate_->generation == generation && lastUpdate_->epoch == epoch &&
        layout == layout_) {
        if (size() != lastUpdate_->size)
            set_size(lastUpdate_->size);
        return {};
    }
    auto metadata = content.get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    if (auto result = transform_(**metadata, baseDrawables_, layout); !result)
        return result;
    lastUpdate_ = LayoutRevision{generation, epoch, size()};
    return {};
}

std::expected<void, StarException> ImageWidget::transform_(ImageMetadataDatabase const& metadata,
                                                           List<Drawable> const& source,
                                                           Layout const& layout) {
    if (!valid_layout(layout))
        return std::unexpected(GuiException("Invalid image layout"));
    List<Drawable> rotated;
    if (layout.rotation != 0) {
        rotated = source;
        Drawable::rotate_all(rotated, layout.rotation);
    }
    auto bounds =
        Drawable::bound_box_all(metadata, rotated.empty() ? source : rotated, layout.trim);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    auto const extent = bounds->is_null() ? Vec2F{} : bounds->size();
    auto const center = layout.centered && !bounds->is_null() ? bounds->center() : Vec2F{};
    if (!is_finite(extent[0]) || !is_finite(extent[1]))
        return std::unexpected(GuiException("Invalid image extent"));
    auto const scale = fit_scale(layout, extent);
    auto pixels = (extent * std::abs(scale)).ceil();
    for (std::size_t axis = 0; axis < 2; ++axis) {
        if (!is_finite(center[axis]) || !is_finite(pixels[axis]) || pixels[axis] < 0 ||
            static_cast<double>(pixels[axis]) > std::numeric_limits<int>::max())
            return std::unexpected(GuiException("Image bounds exceed widget coordinate range"));
        // A rounded ratio multiplied back by the extent can overshoot by one ulp.
        pixels[axis] = std::min(pixels[axis], static_cast<float>(layout.maxSize[axis]));
    }

    // No fallible work after this point. Identity layouts render the original list.
    if (!rotated.empty())
        transformed_ = std::move(rotated);
    else if (center != Vec2F{} || scale != 1)
        transformed_ = source;
    else
        transformed_.clear();
    if (center != Vec2F{})
        Drawable::translate_all(transformed_, -center);
    if (scale != 1)
        Drawable::scale_all(transformed_, scale);
    layout_ = layout;
    set_size(Vec2I(pixels));
    return {};
}

}  // namespace Star
