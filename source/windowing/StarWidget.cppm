module;
import std;
import star.type_identity;
import star.format;
import star.text_formatter;
import star.json;

import star.vector;
import star.casting;
import star.input_event;
import star.string;
import star.list;
import star.map;

import star.rect;
namespace Star {

class GuiContext;

struct GuiExceptionTag {
    static constexpr std::string_view name() {
        return "GuiException";
    }
};
using GuiException = StarError<GuiExceptionTag, StarException>;

class Widget;
class Pane;

enum class KeyboardCaptureMode { None, KeyEvents, TextInput };

using WidgetCallbackFunc = std::function<std::expected<void, StarException>(Widget&)>;

class Widget : public std::enable_shared_from_this<Widget> {
public:
    Widget(GuiContext& context);
    virtual ~Widget();

    // Project UI capability lookup; successful queries return the adjusted
    // subobject address, independently of the Widget entry point.
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<Widget>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<Widget>();
    }

    Widget(Widget const& copy) = delete;
    Widget& operator=(Widget const&) = delete;

    [[nodiscard]] virtual std::expected<void, StarException> render(RectI const& region) final;
    [[nodiscard]] virtual std::expected<void, StarException> update(float dt);

    GuiContext& context() const;

    // Position of widget with drawing offset (useful for drawing)
    virtual Vec2I position() const;
    // Position of widget ignoring offset (useful for moving and placing widgets
    // relative to its current position)
    virtual Vec2I relative_position() const;
    // Set position of widget, ignoring offset
    virtual void set_position(Vec2I const& position);
    void set_position_if_changed(Vec2I const& position) {
        if (localPosition != position)
            set_position(position);
    }

    virtual Vec2I drawing_offset() const;
    virtual void set_drawing_offset(Vec2I const& offset);

    virtual Vec2I size() const;
    virtual void set_size(Vec2I const& size);

    // Bounds at a zero local position, retaining any anchor offset.
    virtual RectI local_bound_rect() const;
    virtual RectI relative_bound_rect() const;
    virtual RectI screen_bound_rect() const;

    virtual bool in_member(Vec2I const& position) const;

    [[nodiscard]] virtual std::expected<bool, StarException> send_event(InputEvent const& event);
    // Cancel an in-flight pointer gesture without delivering a release or a click.
    [[nodiscard]] virtual std::expected<void, StarException> cancel_pointer_input();

    [[nodiscard]] virtual std::expected<void, StarException> show();
    [[nodiscard]] virtual std::expected<void, StarException> hide();
    virtual bool visibility() const;
    [[nodiscard]] virtual std::expected<void, StarException> toggle_visibility();
    [[nodiscard]] virtual std::expected<void, StarException> set_visibility(bool visibility);

    [[nodiscard]] virtual std::expected<void, StarException> mouse_over();
    [[nodiscard]] virtual std::expected<void, StarException> mouse_out();
    [[nodiscard]] virtual std::expected<void, StarException> mouse_return_still_down();
    virtual void set_mouse_transparent(bool transparent);
    virtual bool mouse_transparent();

    virtual bool active() const;

    virtual bool interactive() const;

    [[nodiscard]] virtual std::expected<bool, StarException> has_focus() const;
    [[nodiscard]] virtual std::expected<void, StarException> focus();
    [[nodiscard]] virtual std::expected<void, StarException> blur();

    virtual std::optional<std::reference_wrapper<Widget>> parent() const;

    virtual std::optional<std::reference_wrapper<Pane const>> window() const;
    virtual std::optional<std::reference_wrapper<Pane>> window();

    [[nodiscard]] virtual std::expected<void, StarException>
    add_child(String const& name, std::shared_ptr<Widget> member);
    [[nodiscard]] virtual std::expected<void, StarException>
    add_child_at(String const& name, std::shared_ptr<Widget> member, std::size_t at);
    virtual bool remove_child(Widget& member);
    virtual bool remove_child(String const& name);
    virtual bool remove_child_at(std::size_t at);
    virtual std::shared_ptr<Widget> get_child_at(Vec2I const& pos);
    [[nodiscard]] virtual std::expected<bool, StarException> contains_child(String const& name);
    [[nodiscard]] virtual std::expected<std::shared_ptr<Widget>, StarException>
    fetch_child(String const& name);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    fetch_child_view(std::string_view path) const {
        return lookup_(path, false);
    }
    template <typename WidgetType>
    [[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
    fetch_child(String const& name);
    template <typename WidgetType = Widget>
    [[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
    require_child(String const& name);

    [[nodiscard]] virtual std::expected<std::shared_ptr<Widget>, StarException>
    find_child(String const& name);
    template <typename WidgetType>
    [[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
    find_child(String const& name);

    std::shared_ptr<Widget> child_ptr(Widget const& widget) const;

    virtual std::size_t num_children() const;
    [[nodiscard]] virtual std::expected<std::shared_ptr<Widget>, StarException>
    get_child_num(std::size_t num) const;
    template <typename WidgetType>
    [[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
    get_child_num(std::size_t num) const;
    virtual void remove_all_children();

    virtual String const& name() const;
    String full_name() const;

    [[nodiscard]] std::expected<unsigned, StarException> window_height() const;
    [[nodiscard]] std::expected<unsigned, StarException> window_width() const;
    [[nodiscard]] std::expected<Vec2I, StarException> window_size() const;
    virtual Vec2I screen_position() const;
    void disable_scissoring();
    void enable_scissoring();
    void determine_size_from_children();
    void mark_as_container();

    struct KeyboardCapturer {
        std::shared_ptr<Widget> widget;
        KeyboardCaptureMode mode{KeyboardCaptureMode::None};
    };
    [[nodiscard]] std::expected<KeyboardCapturer, StarException> keyboard_capturer() const;
    [[nodiscard]] virtual std::expected<KeyboardCaptureMode, StarException>
    keyboard_capture_mode() const;
    [[nodiscard]] virtual std::expected<std::optional<std::pair<RectI, int>>, StarException>
    keyboard_capture_area() const;

    void set_data(Json const& data);
    Json const& data();

    [[nodiscard]] std::expected<bool, StarException> set_label(String const& name,
                                                               String const& value);
protected:
    friend void write_text(TextBuffer& buffer, Widget const& widget);
    void write_tree_(TextBuffer& buffer, int indentLevel) const;
    [[nodiscard]] std::expected<void, StarException> check_attachment_(Widget const& child) const;
    [[nodiscard]] std::expected<void, StarException> check_name_(String const& name,
                                                                 Widget const& child) const;

    [[nodiscard]] virtual std::expected<void, StarException> render_impl();
    // Detachment must not run user callbacks while the parent is editing its child list.
    virtual void reset_pointer_state_() noexcept {}
    virtual void reset_focus_state_() noexcept {
        focused = false;
    }
    [[nodiscard]] static std::expected<bool, StarException>
    dispatch_child_event_(Widget& child, InputEvent const& event);

    // A child removed and reinserted at the same parent is a new attachment.
    struct ChildHandle {
        std::shared_ptr<Widget> widget;
        std::uint32_t attachment{};
        [[nodiscard]] bool current() const noexcept {
            return widget && widget->attachment_ == attachment;
        }
    };

    // Walk the original children in order. Only a mutation during iteration needs a snapshot.
    class ChildTraversal {
        friend class Widget;
        using Link = std::optional<std::reference_wrapper<ChildTraversal>>;
        static thread_local Link gActive;
        Link previous_;
        Widget& widget_;
        std::shared_ptr<Widget> owner_;
        std::optional<List<ChildHandle>> snapshot_;
        std::size_t visited_{};
        bool reverse_;
        bool stopped_{};
    public:
        explicit ChildTraversal(Widget& widget, bool reverse = false) noexcept;
        ChildTraversal(ChildTraversal const&) = delete;
        ChildTraversal& operator=(ChildTraversal const&) = delete;
        ~ChildTraversal();

        [[nodiscard]] bool skip_to(std::size_t index) noexcept;
        [[nodiscard]] std::optional<std::reference_wrapper<Widget>> next();
        [[nodiscard]] std::shared_ptr<Widget> const& current_child() const;
        [[nodiscard]] std::optional<std::size_t> current_index() const;
        [[nodiscard]] bool stopped() const noexcept {
            return stopped_;
        }
    };
    [[nodiscard]] bool render_active_() const noexcept;
    [[nodiscard]] virtual std::expected<void, StarException>
    draw_children(ChildTraversal& children);
    [[nodiscard]] virtual std::expected<bool, StarException> setup_draw_region(RectI const& region);
    virtual RectI get_scissor_rect() const;
    virtual RectI no_scissor() const;
    [[nodiscard]] static bool uses_scissor_(Widget const& child) noexcept {
        return child.doScissor;
    }
    // Derived bounds can move without a size change (e.g. anchored text).
    void geometry_changed() noexcept {
        if (parentWidget)
            parentWidget->get().childGeometryChanged = true;
    }

    // The owning parent detaches children before removing its last owner or
    // destroying itself; reparenting first removes the previous owner's child.
    std::optional<std::reference_wrapper<Widget>> parentWidget;

    GuiContext& widgetContext;

    std::uint32_t attachment_{};

    Vec2I localPosition;
    Vec2I widgetSize;
    RectI drawingArea;
    Vec2I drawingOffset;
    String widgetName;
    List<std::shared_ptr<Widget>> members;
    StringMap<std::shared_ptr<Widget>> memberHash;
    bool childPositionChanged{};
    bool childGeometryChanged{true};
    bool childStructureChanged{true};
    bool visible{true};
    bool focused{};
    bool doScissor{true};
    bool container{};
    bool mouseTransparent{};

    Json widgetData;
private:
    [[nodiscard]] std::expected<KeyboardCapturer, StarException> active_capturer_() const;
    friend class Pane;
    friend class WidgetParser;
    friend class StackWidget;
    friend class TabSetWidget;
    void set_parent(std::optional<std::reference_wrapper<Widget>> parent);
    [[nodiscard]] std::expected<void, StarException>
    attach_(String const& name, std::shared_ptr<Widget> member, std::size_t at);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    lookup_(std::string_view path, bool recursive) const;
    void append_name_(String& result) const;
    void changing_children_();
    void stop_traversals_() noexcept;
};

void write_text(TextBuffer& buffer, Widget const& widget);

template <typename WidgetType>
[[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
Widget::get_child_num(std::size_t num) const {
    auto child = get_child_num(num);
    if (!child)
        return std::unexpected(std::move(child.error()));
    return as<WidgetType>(std::move(*child));
}

template <typename WidgetType>
[[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
Widget::fetch_child(String const& name) {
    auto child = fetch_child(name);
    if (!child)
        return std::unexpected(std::move(child.error()));
    return as<WidgetType>(std::move(*child));
}

template <typename WidgetType>
[[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
Widget::require_child(String const& name) {
    auto child = fetch_child(name);
    if (!child)
        return std::unexpected(std::move(child.error()));
    if (!*child)
        return std::unexpected(GuiException::format("Required widget '{}' is missing", name));
    auto typed = as<WidgetType>(std::move(*child));
    if (!typed)
        return std::unexpected(
            GuiException::format("Required widget '{}' has an incompatible type", name));
    return typed;
}

template <typename WidgetType>
[[nodiscard]] std::expected<std::shared_ptr<WidgetType>, StarException>
Widget::find_child(String const& name) {
    auto child = find_child(name);
    if (!child)
        return std::unexpected(std::move(child.error()));
    return as<WidgetType>(std::move(*child));
}

}  // namespace Star

export module star.widget;

export template <>
struct std::formatter<Star::Widget> : Star::TextFormatter {};

export namespace Star {
using ::Star::GuiExceptionTag;
using ::Star::KeyboardCaptureMode;
using ::Star::Widget;
using ::Star::Pane;
using ::Star::GuiException;
using ::Star::WidgetCallbackFunc;
using ::Star::GuiContext;
using ::Star::write_text;
}  // namespace Star
