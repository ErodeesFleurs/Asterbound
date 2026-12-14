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
import star.button_group;
import star.button_widget;
import star.image_widget;

namespace Star {

class ScrollThumb : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ScrollThumb, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ScrollThumb>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ScrollThumb>, StarException>
    create(GuiContext& context, GuiDirection direction, Json const& images);
    ~ScrollThumb() override = default;

    void set_direction(GuiDirection direction);
    void set_images(ImageStretchSet const& base, ImageStretchSet const& hover = ImageStretchSet(),
                    ImageStretchSet const& pressed = ImageStretchSet());
    [[nodiscard]] std::expected<void, StarException> set_images(Json const& images);

    bool is_hovered() const;
    bool is_pressed() const;

    void set_hovered(bool hovered);
    void set_pressed(bool pressed);

    [[nodiscard]] std::expected<void, StarException> mouse_over() override;
    [[nodiscard]] std::expected<void, StarException> mouse_out() override;

    [[nodiscard]] std::expected<Vec2U, StarException> base_size() const;
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    ScrollThumb(GuiContext& context, GuiDirection direction);

    GuiDirection direction_;

    ImageStretchSet baseThumb_;
    ImageStretchSet hoverThumb_;
    ImageStretchSet pressedThumb_;

    bool hovered_;
    bool pressed_;
};

class ScrollBar : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ScrollBar, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ScrollBar>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ScrollBar>, StarException>
    create(GuiContext& context, GuiDirection direction, Json const& config,
           ButtonWidget::Defaults& defaults, WidgetCallbackFunc forward, WidgetCallbackFunc backward);

    [[nodiscard]] std::expected<void, StarException>
    set_button_images(Json const& images, ButtonWidget::Defaults& defaults);

    [[nodiscard]] std::expected<int, StarException> track_size() const;
    [[nodiscard]] std::expected<float, StarException> size_ratio() const;
    Vec2I size() const override;
    [[nodiscard]] std::expected<float, StarException> scroll_ratio() const;
    [[nodiscard]] std::expected<Vec2I, StarException>
    offset_from_thumb_position(Vec2I const& thumbPosition) const;

    std::shared_ptr<ButtonWidget> forward_button() const;
    std::shared_ptr<ButtonWidget> backward_button() const;
    std::shared_ptr<ScrollThumb> thumb() const;
protected:
    [[nodiscard]] std::expected<void, StarException> draw_children(ChildTraversal& children) override;
private:
    ScrollBar(GuiContext& context, GuiDirection direction);
    GuiDirection direction_;

    std::shared_ptr<ButtonWidget> forward_;   // up or right, makes the offset higher
    std::shared_ptr<ButtonWidget> backward_;  // down or left, makes the offset lower
    std::shared_ptr<ScrollThumb> thumb_;

    ImageStretchSet track_;
};

class ScrollArea : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ScrollArea, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ScrollArea>();
    }

    class ButtonRepeat {
    public:
        [[nodiscard]] Vec2I advance(Vec2I direction, std::uint32_t pressId, int step,
                                    std::chrono::steady_clock::time_point now);
    private:
        std::chrono::steady_clock::time_point last_{};
        Vec2I direction_{};
        std::uint32_t pressId_{};
        int remainder_{};
    };

    [[nodiscard]] static std::expected<std::shared_ptr<ScrollArea>, StarException>
    create(GuiContext& context, ButtonWidget::Defaults& defaults);

    [[nodiscard]] std::expected<void, StarException>
    set_button_images(Json const& images, ButtonWidget::Defaults& defaults);
    [[nodiscard]] std::expected<void, StarException> set_thumb_images(Json const& images);

    RectI content_bound_rect() const;
    Vec2I content_size() const;

    Vec2I area_size() const;

    void scroll_area_by(Vec2I const& offset);

    Vec2I scroll_offset() const;
    Vec2I max_scroll_position() const;

    bool horizontal_scroll() const;
    void set_horizontal_scroll(bool horizontal);

    bool vertical_scroll() const;
    void set_vertical_scroll(bool vertical);

    void set_updates_children(bool slop);

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
protected:
    [[nodiscard]] std::expected<void, StarException> draw_children(ChildTraversal& children) override;
private:
    explicit ScrollArea(GuiContext& context);
    ButtonRepeat repeat_;
    int buttonAdvance_{};

    Vec2I scrollOffset_;
    Vec2I lastMaxScroll_;
    Vec2I contentSize_;

    bool dragActive_;
    GuiDirection dragDirection_;
    Vec2I dragOffset_;

    std::shared_ptr<ScrollBar> vBar_;
    std::shared_ptr<ScrollBar> hBar_;
    std::shared_ptr<ImageWidget> cornerBlock_;

    bool horizontalScroll_;
    bool verticalScroll_;

    bool updatesChildren_;
};
}  // namespace Star

export module star.scroll_area;

export namespace Star {
using ::Star::ScrollThumb;
using ::Star::ScrollBar;
using ::Star::ScrollArea;
}  // namespace Star
