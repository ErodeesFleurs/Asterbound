module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.vector;
import star.casting;
import star.input_event;
import star.rect;
import star.string;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.button_widget;

namespace Star {

class ScrollThumb final : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ScrollThumb, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ScrollThumb>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ScrollThumb>, StarException>
    create(GuiContext& context, GuiDirection direction, Json const& images);
    ScrollThumb(ConstructionKey, GuiContext& context, GuiDirection direction);
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;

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
    [[nodiscard]] std::expected<void, StarException> set_images_(Json const& images);
    void reset_pointer_state_() noexcept override;

    mutable std::uint64_t imageRevision_{};
    mutable Vec2U baseSize_{};

    GuiDirection direction_;

    ImageStretchSet baseThumb_;
    ImageStretchSet hoverThumb_;
    ImageStretchSet pressedThumb_;

    bool hovered_{};
    bool pressed_{};
};

class ScrollBar final : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ScrollBar, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ScrollBar>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ScrollBar>, StarException>
    create(GuiContext& context, GuiDirection direction, Json const& buttons, Json const& thumbs,
           ButtonWidget::Defaults& defaults, WidgetCallbackFunc forward,
           WidgetCallbackFunc backward);
    ScrollBar(ConstructionKey, GuiContext& context, GuiDirection direction);

    Vec2I size() const override;
    bool in_member(Vec2I const& position) const override;
    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;

    ScrollThumb& thumb();
    ScrollThumb const& thumb() const;
protected:
    [[nodiscard]] std::expected<void, StarException>
    draw_children(ChildTraversal& children) override;
private:
    friend class ScrollArea;
    [[nodiscard]] std::expected<void, StarException>
    set_button_images_(Json const& images, ButtonWidget::Defaults& defaults);
    void set_enabled_(bool enabled);

    GuiDirection direction_;
    bool enabled_{true};

    std::shared_ptr<ButtonWidget> forward_;   // up or right, makes the offset higher
    std::shared_ptr<ButtonWidget> backward_;  // down or left, makes the offset lower
    std::shared_ptr<ScrollThumb> thumb_;
};

class ScrollArea final : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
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
    create(GuiContext& context, ButtonWidget::Defaults& defaults, Json const& config);
    ScrollArea(ConstructionKey, GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> hide() override;

    RectI content_bound_rect() const;
    Vec2I content_size() const;

    Vec2I area_size() const;

    void scroll_area_by(Vec2I const& offset);
    void set_scroll_offset(Vec2I const& offset);

    Vec2I scroll_offset() const;
    Vec2I max_scroll_position() const;

    bool horizontal_scroll() const;
    void set_horizontal_scroll(bool horizontal);

    bool vertical_scroll() const;
    void set_vertical_scroll(bool vertical);

    void set_updates_children(bool enabled);

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
protected:
    [[nodiscard]] std::expected<void, StarException>
    draw_children(ChildTraversal& children) override;
private:
    friend class PaneManager;
    void reset_focus_state_() noexcept override;
    void end_drag_() noexcept;
    struct Drag {
        GuiDirection direction;
        std::int64_t offset;
    };

    ButtonRepeat repeat_;
    int buttonAdvance_{};
    Vec2I scrollOffset_{};
    Vec2I lastMaxScroll_{};
    std::optional<Drag> drag_;
    bool updatesChildren_{};

    std::shared_ptr<ScrollBar> vBar_;
    std::shared_ptr<ScrollBar> hBar_;
};
}  // namespace Star

export module star.scroll_area;

export namespace Star {
using ::Star::ScrollThumb;
using ::Star::ScrollBar;
using ::Star::ScrollArea;
}  // namespace Star
