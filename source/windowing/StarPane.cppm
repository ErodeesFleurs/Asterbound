module;
import std;
import star.format;
import star.type_identity;
import star.vector;
import star.rect;
import star.input_event;
import star.color;
import star.bi_map;
import star.list;
import star.string;
import star.text;
import star.widget;

namespace Star {

class GuiContext;
class LuaCallbacks;
class AudioInstance;
class GuiReader;
class Item;

// Only the callback knows whether a failure changed anything outside this pane.
// Never mark inventory operations, script lifecycle or cleanup errors as disposable.
struct PaneInputExceptionTag {
    static constexpr std::string_view name() {
        return "PaneInputException";
    }
};
using PaneInputException = StarError<PaneInputExceptionTag, StarException>;
[[nodiscard]] StarException pane_local_input_error(StarException error);

enum class PaneAnchor {
    None,
    BottomLeft,
    BottomRight,
    TopLeft,
    TopRight,
    CenterBottom,
    CenterTop,
    CenterLeft,
    CenterRight,
    Center
};
inline constexpr auto PANE_ANCHOR_NAMES =
    sorted_enum_names(std::to_array<std::pair<PaneAnchor, std::string_view>>({
        {PaneAnchor::None, "none"},
        {PaneAnchor::BottomLeft, "bottomLeft"},
        {PaneAnchor::BottomRight, "bottomRight"},
        {PaneAnchor::TopLeft, "topLeft"},
        {PaneAnchor::TopRight, "topRight"},
        {PaneAnchor::CenterBottom, "centerBottom"},
        {PaneAnchor::CenterTop, "centerTop"},
        {PaneAnchor::CenterLeft, "centerLeft"},
        {PaneAnchor::CenterRight, "centerRight"},
        {PaneAnchor::Center, "center"},
    }));

// Interface-pixel origin of an anchored pane, before authored offsets.
Vec2I pane_anchor_base(PaneAnchor anchor, Vec2I windowSize, Vec2I paneSize);

class Pane : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Pane, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Pane>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<Pane>, StarException>
    create(GuiContext& context);
    ~Pane() override;

    using Widget::remove_child;
    bool remove_child(Widget& member) override;

    struct BGResult {
        String header;
        String body;
        String footer;
    };

    [[nodiscard]] virtual std::expected<void, StarException> displayed();
    [[nodiscard]] virtual std::expected<void, StarException> dismissed();

    void dismiss();
    bool is_dismissed() const;
    bool is_displayed() const;

    Vec2I center_offset() const;

    // members are drawn strictly in the order they are added,
    // so add them in the correct order.

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;
    [[nodiscard]] std::expected<void, StarException> hide() override;
    [[nodiscard]] bool has_focused_child() const;
    [[nodiscard]] virtual std::expected<void, StarException> set_focus(Widget const& focus);
    virtual void remove_focus(Widget const& focus);
    virtual void remove_focus();

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
    [[nodiscard]] virtual std::expected<void, StarException> tick(float dt);

    bool drag_active() const;
    Vec2I drag_mouse_origin() const;
    void set_drag_active(bool dragActive, Vec2I dragMouseOrigin);
    void drag(Vec2I mousePosition);

    bool in_window(Vec2I const& position) const;
    bool in_drag_area(Vec2I const& position) const;
    Vec2I cursor_relative_to_pane(Vec2I const& position) const;

    [[nodiscard]] std::expected<void, StarException> set_bg(BGResult const& res);
    [[nodiscard]] std::expected<void, StarException>
    set_bg(String const& header, String const& body = "", String const& footer = "");
    BGResult get_bg() const;
    void set_size(Vec2I const& size) override;
    // Refresh before using the pane's dimensions for placement or clipping.
    [[nodiscard]] std::expected<void, StarException> refresh_background();

    void lock_position();
    void unlock_position();

    [[nodiscard]] std::expected<void, StarException>
    set_title(std::shared_ptr<Widget> icon, String const& title, String const& subTitle);
    void set_title_string(String const& title, String const& subTitle);
    [[nodiscard]] std::expected<void, StarException> set_title_icon(std::shared_ptr<Widget> icon);
    String title() const;
    String sub_title() const;
    std::shared_ptr<Widget> title_icon() const;

    std::optional<std::reference_wrapper<Pane>> window() override;
    std::optional<std::reference_wrapper<Pane const>> window() const override;

    PaneAnchor anchor();
    void set_anchor(PaneAnchor anchor);
    Vec2I anchor_offset() const;
    void set_anchor_offset(Vec2I anchorOffset);
    bool has_displayed() const;

    // If a tooltip popup should be created at the given mouse position, return a
    // new pane to be used as the tooltip.
    [[nodiscard]] virtual std::expected<std::shared_ptr<Pane>, StarException>
    create_tooltip(Vec2I const& screenPosition);
    [[nodiscard]] virtual std::expected<std::optional<String>, StarException>
    cursor_override(Vec2I const& screenPosition);
    [[nodiscard]] virtual std::expected<std::optional<std::shared_ptr<Item>>, StarException>
    shift_item_from_inventory(std::shared_ptr<Item> const& input);

    [[nodiscard]] virtual std::expected<LuaCallbacks, StarException> make_pane_callbacks();
protected:
    explicit Pane(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> initialize_pane();
    virtual std::shared_ptr<GuiReader> reader();
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
    [[nodiscard]] std::expected<bool, StarException>
    setup_draw_region(RectI const& region) override;

    bool paneDismissed{true};
    bool dragging{};
    Vec2I dragMouseOrigin{};
    bool lockPosition{};
    Vec2I centerOffset{};

    std::shared_ptr<Widget> paneTitleIcon;
    String paneTitle;
    String paneSubTitle;
    TextStyle textStyle;
    Vec2I iconOffset;
    Vec2I titleOffset;
    Vec2I subTitleOffset;
    Color titleColor;
    Color subTitleColor;

    PaneAnchor paneAnchor{PaneAnchor::None};
    Vec2I anchorOffset{};
    bool hasDisplayed{};
private:
    friend class PaneManager;
    [[nodiscard]] std::expected<void, StarException>
    measure_background_(String const& header, String const& body, String const& footer,
                        std::uint64_t revision, bool fit);
    BGResult background_;
    Vec2I bgFooterSize_;
    Vec2I bgBodySize_;
    Vec2I bgHeaderSize_;
    std::uint64_t backgroundRevision_{};
    bool fitBackground_{};

    friend class Widget;
    friend class StackWidget;
    void detach_input_(Widget const& subtree);
    [[nodiscard]] bool accepts_input_(Widget const& widget) const;
    [[nodiscard]] std::expected<void, StarException> release_pointer_();
    std::shared_ptr<Widget> mouseOver_;
    std::shared_ptr<Widget> clickDown_;
    std::shared_ptr<Widget> focusWidget_;
    std::uint64_t focusRevision_{};
    std::uint64_t pointerRevision_{};
    bool focusReceived_{};

    void stop_looping_sounds_();
    List<std::pair<String, std::shared_ptr<AudioInstance>>> playingSounds_;
};

std::expected<void, StarException> Pane::displayed() {
    auto shown = show();
    if (!shown)
        return std::unexpected(std::move(shown.error()));
    paneDismissed = false;
    hasDisplayed = true;
    return {};
}

}  // namespace Star

export module star.pane;

export namespace Star {
using ::Star::AudioInstance;
using ::Star::GuiReader;
using ::Star::Item;
using ::Star::LuaCallbacks;
using ::Star::Pane;
using ::Star::PaneAnchor;
using ::Star::PaneInputException;
using ::Star::PaneInputExceptionTag;
using ::Star::pane_local_input_error;
using ::Star::pane_anchor_base;
using ::Star::PANE_ANCHOR_NAMES;
}  // namespace Star
