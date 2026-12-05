module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.vector;
import star.casting;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.rect;
import star.application_controller;
import star.color;
import star.font;
import star.bi_map;
import star.ref_ptr;
import star.renderer;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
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

namespace Star {

class VerticalLayout : public Layout {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<VerticalLayout, Layout>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<VerticalLayout>();
    }

    VerticalLayout(GuiContext& context);
    VerticalLayout(GuiContext& context, VerticalAnchor verticalAnchor, int verticalSpacing = 0);

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
    Vec2I size() const override;
    RectI relative_bound_rect() const override;

    void set_horizontal_anchor(HorizontalAnchor horizontalAnchor);
    void set_vertical_anchor(VerticalAnchor verticalAnchor);
    void set_vertical_spacing(int verticalSpacing);
    void set_fill_down(bool fillDown);
private:
    RectI content_bound_rect_() const;
    void update_layout_();

    HorizontalAnchor horizontalAnchor_;
    VerticalAnchor verticalAnchor_;
    int verticalSpacing_;
    bool fillDown_;
    Vec2I size_;
};

}  // namespace Star

export module star.vertical_layout;

export namespace Star {
using ::Star::VerticalLayout;
}
