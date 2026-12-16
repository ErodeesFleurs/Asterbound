import std;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.string;
import star.color;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;

import star.drawable;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;

import star.animation;

import star.interface_cursor;

import star.image_metadata_database;

import star.gui_context;
import star.vector;
namespace Star {

InterfaceCursor::InterfaceCursor(GuiContext& context) : guiContext_(context), scale_(0) {}

std::expected<std::shared_ptr<InterfaceCursor>, StarException>
InterfaceCursor::create(GuiContext& context) {
    auto cursor = std::shared_ptr<InterfaceCursor>(new InterfaceCursor(context));
    auto reset = cursor->reset_cursor();
    if (!reset)
        return std::unexpected(std::move(reset.error()));
    return cursor;
}

std::expected<void, StarException> InterfaceCursor::reset_cursor() {
    auto binding = guiContext_.get().content().pin();
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config:defaultCursor");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto path = config->to_string();
    if (!path)
        return std::unexpected(std::move(path.error()));
    return select_cursor_(binding.snapshot(), *path, false);
}

std::expected<void, StarException> InterfaceCursor::set_cursor(String const& configFile) {
    auto binding = guiContext_.get().content().pin();
    return select_cursor_(binding.snapshot(), configFile, true);
}

std::expected<void, StarException> InterfaceCursor::select_cursor_(ContentSnapshot const& content,
                                                                   String const& configFile,
                                                                   bool optional) {
    if (optional && rejectedPublication_ == content.publication() &&
        rejectedOverride_ == configFile)
        return {};
    rejectedOverride_.reset();
    if (publication_ == content.publication() &&
        !std::holds_alternative<std::monostate>(drawable_) && configFile_ == configFile) {
        defaultCursor_ = !optional;
        return {};
    }

    auto view = content.snapshot<ImageMetadataDatabase>();
    if (!view)
        return std::unexpected(std::move(view.error()));
    auto loaded =
        load_cursor_(configFile, view->assets(), view->get<ImageMetadataDatabase>().get());
    if (loaded) {
        publication_ = content.publication();
        defaultCursor_ = !optional;
        return {};
    }
    if (!optional)
        return loaded;
    rejectedOverride_ = configFile;
    rejectedPublication_ = content.publication();
    return guiContext_.get().root().logger().warn("Ignoring invalid cursor override '{}': {}",
                                                  configFile, loaded.error().what());
}

std::expected<void, StarException>
InterfaceCursor::load_cursor_(String const& configFile, Assets const& assets,
                              ImageMetadataDatabase const& metadata) {
    auto config = assets.json(configFile);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto offsetJson = config->get("offset");
    if (!offsetJson)
        return std::unexpected(std::move(offsetJson.error()));
    auto offset = json_to_vec2i(*offsetJson);
    if (!offset)
        return std::unexpected(std::move(offset.error()));

    std::variant<std::monostate, String, Animation> drawable;
    Vec2I size;
    auto hasImage = config->contains("image");
    if (!hasImage)
        return std::unexpected(std::move(hasImage.error()));
    if (*hasImage) {
        auto image = config->get_string("image");
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto imageSize = metadata.image_size(*image);
        if (!imageSize)
            return std::unexpected(std::move(imageSize.error()));
        drawable = std::move(*image);
        size = Vec2I(*imageSize);
    } else {
        auto animationJson = config->get("animation");
        if (!animationJson)
            return std::unexpected(std::move(animationJson.error()));
        auto animation = Animation::create(guiContext_.get().root(), *animationJson, "/interface");
        if (!animation)
            return std::unexpected(std::move(animation.error()));
        auto frame = animation->drawable(1.0f);
        if (!frame)
            return std::unexpected(std::move(frame.error()));
        auto bounds = frame->bound_box(metadata, false);
        if (!bounds)
            return std::unexpected(std::move(bounds.error()));
        size = Vec2I(bounds->size());
        drawable = std::move(*animation);
    }
    auto scale = config->get_uint("scale", 0);
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    auto density = config->get_uint("pixelDensity", 1);
    if (!density)
        return std::unexpected(std::move(density.error()));
    if (!*density)
        return std::unexpected(StarException("Cursor pixelDensity must be positive"));
    configFile_ = configFile;
    offset_ = *offset;
    size_ = size;
    scale_ = *scale;
    interfaceScaleFactor_ = 1.0f / static_cast<float>(*density);
    drawable_ = std::move(drawable);
    return {};
}

std::expected<Drawable, StarException> InterfaceCursor::drawable() const {
    if (std::holds_alternative<String>(drawable_)) {
        auto const& image = std::get<String>(drawable_);
        auto metadata = guiContext_.get().root().content().get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        return Drawable::make_image(**metadata, image, 1.0f, false, {});
    }
    if (std::holds_alternative<Animation>(drawable_))
        return std::get<Animation>(drawable_).drawable(1.0f);
    return std::unexpected(StarException("Cursor has not been initialized"));
}

Vec2I InterfaceCursor::size() const {
    return size_;
}

Vec2I InterfaceCursor::offset() const {
    return offset_;
}

float InterfaceCursor::scale(float interfaceScale) const {
    return scale_ ? scale_ : interfaceScale * interfaceScaleFactor_;
}

std::expected<void, StarException> InterfaceCursor::update(float dt) {
    if (publication_ != guiContext_.get().content().publication()) {
        auto refreshed = defaultCursor_ ? reset_cursor() : set_cursor(configFile_);
        if (!refreshed)
            return refreshed;
    }
    if (std::holds_alternative<Animation>(drawable_))
        std::get<Animation>(drawable_).update(dt);
    return {};
}

}  // namespace Star
