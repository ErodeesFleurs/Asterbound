import std;
import star.format;
import star.json;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.text;
import star.asset_path;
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
import star.layout;
import star.vertical_layout;

import star.algorithm;
namespace Star {

VerticalLayout::VerticalLayout(GuiContext& context)
    : VerticalLayout(context, VerticalAnchor::TopAnchor, 0) {}

VerticalLayout::VerticalLayout(GuiContext& context, VerticalAnchor verticalAnchor,
                               int verticalSpacing)
    : Layout(context) {
    set_vertical_anchor(verticalAnchor);
    set_vertical_spacing(verticalSpacing);

    disable_scissoring();
}

std::expected<void, StarException> VerticalLayout::update(float) {
    update_layout_();
    return {};
}

void VerticalLayout::update_layout_() {
    size_ = Vec2I(0, 0);

    if (members.empty())
        return;

    for (auto const& child : members) {
        auto childSize = child->size();
        size_[1] += childSize[1];
        size_[0] = std::max(size_[0], childSize[0]);
    }
    size_[1] += (members.size() - 1) * verticalSpacing_;

    auto bounds = content_bound_rect_();

    int verticalPos = fillDown_ ? bounds.y_max() : bounds.y_min();
    for (auto const& child : std::views::reverse(members)) {
        auto childSize = child->size();

        Vec2I targetPosition;

        if (horizontalAnchor_ == HorizontalAnchor::LeftAnchor)
            targetPosition[0] = bounds.x_min();
        else if (horizontalAnchor_ == HorizontalAnchor::RightAnchor)
            targetPosition[0] = bounds.x_max() - childSize[0];
        else if (horizontalAnchor_ == HorizontalAnchor::HMidAnchor)
            targetPosition[0] = -childSize[0] / 2;

        if (fillDown_) {
            verticalPos -= childSize[1];
            targetPosition[1] = verticalPos;
            verticalPos -= verticalSpacing_;
        } else {
            targetPosition[1] = verticalPos;
            verticalPos -= childSize[1];
            verticalPos -= verticalSpacing_;
        }

        // needed because position is included in relative_bound_rect
        child->set_position(Vec2I(0, 0));

        child->set_position(targetPosition - child->relative_bound_rect().min());
    }
}

Vec2I VerticalLayout::size() const {
    return size_;
}

RectI VerticalLayout::relative_bound_rect() const {
    return content_bound_rect_().translated(relative_position());
}

void VerticalLayout::set_horizontal_anchor(HorizontalAnchor horizontalAnchor) {
    horizontalAnchor_ = horizontalAnchor;
    update_layout_();
}

void VerticalLayout::set_vertical_anchor(VerticalAnchor verticalAnchor) {
    verticalAnchor_ = verticalAnchor;
    update_layout_();
}

void VerticalLayout::set_vertical_spacing(int verticalSpacing) {
    verticalSpacing_ = verticalSpacing;
    update_layout_();
}

void VerticalLayout::set_fill_down(bool fillDown) {
    fillDown_ = fillDown;
    update_layout_();
}

RectI VerticalLayout::content_bound_rect_() const {
    auto min = Vec2I(0, 0);

    if (horizontalAnchor_ == HorizontalAnchor::RightAnchor)
        min[0] -= size_[0];
    else if (horizontalAnchor_ == HorizontalAnchor::HMidAnchor)
        min[0] -= size_[0] / 2;

    if (verticalAnchor_ == VerticalAnchor::TopAnchor)
        min[1] -= size_[1];
    else if (verticalAnchor_ == VerticalAnchor::VMidAnchor)
        min[1] -= size_[1] / 2;

    return RectI::with_size(min, size_);
}

}  // namespace Star
