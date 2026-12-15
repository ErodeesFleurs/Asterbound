import std;
import star.format;
import star.json;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.string;
import star.text;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.button_group;
import star.button_widget;
import star.image_widget;
import star.slider_bar;
import star.widget_parsing;
import star.gui_reader;

import star.image_metadata_database;

import star.math_common;
namespace Star {

SliderBarWidget::SliderBarWidget(GuiContext& context)
    : Widget(context),
      low_(0),
      high_(1),
      delta_(1),
      sliderValue_(0),
      updateJog_(true),
      jogDragActive_(false),
      enabled_(true) {}

std::expected<std::shared_ptr<SliderBarWidget>, StarException>
SliderBarWidget::create(GuiContext& context, String const& grid, bool showSpinner) {
    auto slider = std::shared_ptr<SliderBarWidget>(new SliderBarWidget(context));
    auto initialized = slider->initialize_(grid, showSpinner);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return slider;
}

std::expected<void, StarException> SliderBarWidget::initialize_(String const& grid,
                                                                bool showSpinner) {
    auto image = ImageWidget::create(context(), grid);
    if (!image)
        return std::unexpected(std::move(image.error()));
    grid_ = *image;
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto metadata = context().root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto config = (*assets)->json("/interface.config:slider");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto jogImage = config->get_string("jog");
    if (!jogImage)
        return std::unexpected(std::move(jogImage.error()));
    auto jog = ButtonWidget::create(context());
    if (!jog)
        return std::unexpected(std::move(jog.error()));
    jog_ = *jog;
    auto images = jog_->set_images(*jogImage);
    if (!images)
        return std::unexpected(std::move(images.error()));
    jog_->set_pressed_offset({0, 0});
    if (showSpinner) {
        GuiReader reader(context());
        reader.register_callback("spinner.down",
                                 [owner = std::weak_ptr<SliderBarWidget>(
                                      as<SliderBarWidget>(shared_from_this()))](
                                     Widget&) -> std::expected<void, StarException> {
                                     auto slider = owner.lock();
                                     if (!slider)
                                         return std::unexpected(GuiException(
                                             "Slider callback target no longer exists"));
                                     return slider->left_callback_();
                                 });
        reader.register_callback("spinner.up",
                                 [owner = std::weak_ptr<SliderBarWidget>(
                                      as<SliderBarWidget>(shared_from_this()))](
                                     Widget&) -> std::expected<void, StarException> {
                                     auto slider = owner.lock();
                                     if (!slider)
                                         return std::unexpected(GuiException(
                                             "Slider callback target no longer exists"));
                                     return slider->right_callback_();
                                 });
        auto leftBase = config->get_string("leftBase");
        if (!leftBase)
            return std::unexpected(std::move(leftBase.error()));
        auto leftHover = config->get_string("leftHover");
        if (!leftHover)
            return std::unexpected(std::move(leftHover.error()));
        auto rightBase = config->get_string("rightBase");
        if (!rightBase)
            return std::unexpected(std::move(rightBase.error()));
        auto rightHover = config->get_string("rightHover");
        if (!rightHover)
            return std::unexpected(std::move(rightHover.error()));
        auto padding = config->get_int("defaultPadding");
        if (!padding)
            return std::unexpected(std::move(padding.error()));
        auto leftSize = (*metadata)->image_size(*leftBase);
        if (!leftSize)
            return std::unexpected(std::move(leftSize.error()));
        auto gridSize = (*metadata)->image_size(grid);
        if (!gridSize)
            return std::unexpected(std::move(gridSize.error()));
        float gridOffset = (*leftSize)[0] + *padding;
        float rightOffset = gridOffset + (*gridSize)[0] + *padding;
        Json spinner = JsonObject{{"spinner", JsonObject{{"type", "spinner"},
                                                         {"leftBase", *leftBase},
                                                         {"leftHover", *leftHover},
                                                         {"rightBase", *rightBase},
                                                         {"rightHover", *rightHover},
                                                         {"position", JsonArray{0, 0}},
                                                         {"upOffset", rightOffset}}}};
        auto constructed = reader.construct(spinner, *this);
        if (!constructed)
            return std::unexpected(std::move(constructed.error()));
        grid_->set_position(Vec2I(gridOffset, 0));
        auto left = fetch_child<ButtonWidget>("spinner.down");
        if (!left)
            return std::unexpected(std::move(left.error()));
        auto right = fetch_child<ButtonWidget>("spinner.up");
        if (!right)
            return std::unexpected(std::move(right.error()));
        leftButton_ = *left;
        rightButton_ = *right;
    }
    auto addedGrid = add_child("grid", grid_);
    if (!addedGrid)
        return std::unexpected(std::move(addedGrid.error()));
    auto addedJog = add_child("jog", jog_);
    if (!addedJog)
        return std::unexpected(std::move(addedJog.error()));
    mark_as_container();
    disable_scissoring();
    return {};
}

std::expected<void, StarException> SliderBarWidget::set_jog_images(String const& baseImage,
                                                                   String const& hoverImage,
                                                                   String const& pressedImage,
                                                                   String const& disabledImage) {
    return jog_->set_images(baseImage, hoverImage, pressedImage, disabledImage);
}

std::expected<void, StarException> SliderBarWidget::set_range(int low, int high, int delta) {
    low_ = low;
    high_ = high;
    high_ = std::max(low_ + 1, high_);
    if (delta <= 0)
        delta_ = 1;
    else
        delta_ = delta;
    return set_val(sliderValue_);
}

std::expected<void, StarException> SliderBarWidget::set_range(Vec2I const& range, int delta) {
    return set_range(range[0], range[1], delta);
}

std::expected<void, StarException> SliderBarWidget::set_val(int val, bool callbackIfChanged) {
    bool doCallback = false;
    if (callback_ && callbackIfChanged && sliderValue_ != val)
        doCallback = true;

    if (sliderValue_ != val)
        updateJog_ = true;

    sliderValue_ = val;
    sliderValue_ = std::clamp(sliderValue_, low_, high_);

    if (doCallback)
        return callback_(*this);
    return {};
}

int SliderBarWidget::val() const {
    return sliderValue_;
}

void SliderBarWidget::set_enabled(bool enabled) {
    if (enabled_ != enabled) {
        enabled_ = enabled;
        jogDragActive_ = false;
        jog_->set_enabled(enabled);
        if (rightButton_)
            rightButton_->set_enabled(enabled);
        if (leftButton_)
            leftButton_->set_enabled(enabled);
    }
}

void SliderBarWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = std::move(callback);
}

std::expected<void, StarException> SliderBarWidget::update(float dt) {
    float gridLow = grid_->position()[0];
    float gridHigh = gridLow + grid_->size()[0];

    if (jogDragActive_) {
        auto clampedPos = clamp<float>(jogDragPos_, gridLow, gridHigh);
        float clampedPercent = (clampedPos - gridLow) / (gridHigh - gridLow);
        auto changed = set_val(clampedPercent * (high_ - low_), true);
        if (!changed)
            return std::unexpected(std::move(changed.error()));
    }

    if (updateJog_) {
        float percent = static_cast<float>(sliderValue_) / (high_ - low_);

        float jogPos = (gridHigh - gridLow) * percent + gridLow - jog_->size()[0] * 0.5;

        jog_->set_position(Vec2I(jogPos, 0));
        updateJog_ = false;
    }

    return Widget::update(dt);
}

std::expected<void, StarException> SliderBarWidget::cancel_pointer_input() {
    if (std::exchange(jogDragActive_, false))
        if (auto blurred = blur(); !blurred)
            return blurred;
    return Widget::cancel_pointer_input();
}

std::expected<bool, StarException> SliderBarWidget::send_event(InputEvent const& event) {
    if (std::holds_alternative<MouseButtonUpEvent>(event)) {
        if (!context().mouse_position(event))
            return false;
        auto blurred = blur();
        if (!blurred)
            return std::unexpected(std::move(blurred.error()));
        jogDragActive_ = false;
    } else if (enabled_) {
        bool const down = std::holds_alternative<MouseButtonDownEvent>(event);
        if (down || (jogDragActive_ && std::holds_alternative<MouseMoveEvent>(event))) {
            auto const mouse = context().mouse_position(event);
            if (!mouse)
                return false;
            if (down && jog_->in_member(*mouse)) {
                auto focused = focus();
                if (!focused)
                    return std::unexpected(std::move(focused.error()));
                jogDragActive_ = true;
            } else if (down) {
                return Widget::send_event(event);
            }
            jogDragPos_ = static_cast<float>(std::int64_t{mouse->x()} - screen_position().x());
        }
    }

    return Widget::send_event(event);
}

std::expected<void, StarException> SliderBarWidget::left_callback_() {
    return set_val(std::max(low_, sliderValue_ - delta_), true);
}

std::expected<void, StarException> SliderBarWidget::right_callback_() {
    return set_val(std::min(high_, sliderValue_ + delta_), true);
}

}  // namespace Star
