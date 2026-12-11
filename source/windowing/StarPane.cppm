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

namespace Star {

class LuaCallbacks;
class AudioInstance;
class GuiReader;
class Item;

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
extern std::expected<EnumMap<PaneAnchor>, StarException> const PANE_ANCHOR_NAMES;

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
    Pane(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> initialize_pane();
    virtual std::shared_ptr<GuiReader> reader();
    [[nodiscard]] std::expected<void, StarException> render_impl() override;

    String bgHeader;
    String bgBody;
    String bgFooter;

    Vec2I bgFooterSize;
    Vec2I bgBodySize;
    Vec2I bgHeaderSize;

    bool paneDismissed;
    bool dragging;
    Vec2I dragMouseOrigin;
    bool lockPosition;
    Vec2I centerOffset;

    std::shared_ptr<Widget> mouseOver;
    std::shared_ptr<Widget> clickDown;
    std::shared_ptr<Widget> focusWidget;

    std::shared_ptr<Widget> paneTitleIcon;
    String paneTitle;
    String paneSubTitle;
    TextStyle textStyle;
    Vec2I iconOffset;
    Vec2I titleOffset;
    Vec2I subTitleOffset;
    Color titleColor;
    Color subTitleColor;

    PaneAnchor paneAnchor;
    Vec2I anchorOffset;
    bool hasDisplayed;

    List<std::pair<String, std::shared_ptr<AudioInstance>>> playingSounds;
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
using ::Star::pane_anchor_base;
using ::Star::PANE_ANCHOR_NAMES;
}  // namespace Star
