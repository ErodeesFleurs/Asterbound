module;
import std;
import star.format;
import star.bi_map;
import star.vector;
import star.input_event;
import star.list;
import star.set;
import star.gui_context;
import star.widget;
import star.pane;
import star.game_timers;

namespace Star {

enum class PaneLayer {
    // A special class of window only meant to be used by PaneManager to display
    // tooltips given by Pane::create_tooltip
    Tooltip,
    // A special class of window that is displayed above all other windows and
    // turns off input to other windows and the hud until it is dismissed.
    ModalWindow,
    // Window layer for regular windows that are regularly displayed and
    // dismissed and dragged around.
    Window,
    // The bottom GUI layer, for persistent hud elements that are always or almost
    // always shown.  Not key dismissable.
    Hud,
    // Layer for interface elements which are logically part of the world but
    // handled by GUI panes (such as wires)
    World,
    // Behind the regular GUI layers; may be rendered separately before native
    // overlays by an interface with multiple compositing phases.
    Background
};
extern std::expected<EnumMap<PaneLayer>, StarException> const PANE_LAYER_NAMES;

// This class handles a set of panes to be drawn as a collective windowing
// interface.  It is a set of panes on separate distinct layers, where each
// layer contains a z-ordered list of panes to display.
class PaneManager {
public:
    using DismissCallback =
        std::function<std::expected<void, StarException>(std::shared_ptr<Pane> const&)>;

    explicit PaneManager(GuiContext& context);
    PaneManager(PaneManager const&) = delete;
    PaneManager(PaneManager&&) = default;
    [[nodiscard]] static std::expected<std::shared_ptr<PaneManager>, StarException>
    create(GuiContext& context);

    // Display a pane on any given layer.  The pane lifetime in this class is
    // only during display, once dismissed, the pane is forgotten completely.
    [[nodiscard]] std::expected<void, StarException> display_pane(PaneLayer paneLayer,
                                                                  std::shared_ptr<Pane> const& pane,
                                                                  DismissCallback onDismiss = {});

    bool is_displayed(std::shared_ptr<Pane> const& pane) const;

    // Dismiss a given displayed pane.  Pane must already be displayed.
    [[nodiscard]] std::expected<void, StarException>
    dismiss_pane(std::shared_ptr<Pane> const& pane);

    // Dismisses all panes in the given layers.
    [[nodiscard]] std::expected<void, StarException>
    dismiss_all_panes(Set<PaneLayer> const& paneLayers);
    [[nodiscard]] std::expected<void, StarException> dismiss_all_panes();

    std::shared_ptr<Pane> top_pane(Set<PaneLayer> const& paneLayers) const;
    std::shared_ptr<Pane> top_pane() const;

    // Bring an already displayed pane to the top of its layer.
    [[nodiscard]] std::expected<void, StarException>
    bring_to_top(std::shared_ptr<Pane> const& pane);

    // Position a pane adjacent to an anchor pane in a direction where
    // it will fit on the screen
    [[nodiscard]] std::expected<void, StarException>
    bring_pane_adjacent(std::shared_ptr<Pane> const& anchor, std::shared_ptr<Pane> const& adjacent,
                        int gap);

    std::shared_ptr<Pane> get_pane_at(Set<PaneLayer> const& paneLayers,
                                      Vec2I const& position) const;
    std::shared_ptr<Pane> get_pane_at(Vec2I const& position) const;
    List<std::shared_ptr<Pane>> get_all_panes();

    void set_background_widget(std::shared_ptr<Widget> bg);

    [[nodiscard]] std::expected<void, StarException> dismiss_where(
        std::function<std::expected<bool, StarException>(std::shared_ptr<Pane> const&)> func);

    // Returns the pane/widget that has captured the keyboard, if any.
    [[nodiscard]] std::expected<std::pair<std::shared_ptr<Pane>, std::shared_ptr<Widget>>,
                                StarException>
    keyboard_capture() const;
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    keyboard_captured_pane() const;
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    keyboard_captured_widget() const;
    // Returns true if the current widget that has captured the keyboard is
    // accepting text input.
    [[nodiscard]] std::expected<bool, StarException> keyboard_captured_for_text_input() const;
    // Keyboard action candidates in exactly the native dispatch order, including
    // its captured-pane exclusivity and first-modal barrier.
    [[nodiscard]] std::expected<List<std::shared_ptr<Pane>>, StarException>
    input_target_panes() const;

    [[nodiscard]] std::expected<bool, StarException> send_input_event(InputEvent const& event);
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input();

    [[nodiscard]] std::expected<void, StarException> render();
    // Draw an inclusive front-to-back layer range, without the background widget.
    [[nodiscard]] std::expected<void, StarException> render_layers(PaneLayer front, PaneLayer back);
    [[nodiscard]] std::expected<void, StarException> update(float dt);
protected:
    [[nodiscard]] std::expected<void, StarException> initialize_pane_manager();
private:
    // Identity belongs to one display, not to the pane: callbacks may close and
    // redisplay the same object while a traversal is suspended.
    struct Display {
        PaneLayer layer;
        std::shared_ptr<Pane> pane;
        DismissCallback onDismiss;
        bool attached{true};

        bool accepts_input() const {
            return attached && !pane->is_dismissed() && pane->active() && pane->interactive();
        }
    };
    using Displays = std::vector<std::shared_ptr<Display>>;

    Displays& writable_displays_();
    [[nodiscard]] std::shared_ptr<Display> display_at_(Vec2I const& position) const;
    [[nodiscard]] std::expected<void, StarException>
    display_(PaneLayer layer, std::shared_ptr<Pane> pane, DismissCallback onDismiss,
             std::shared_ptr<Display> tooltipParent);
    [[nodiscard]] std::expected<void, StarException> dismiss_(std::shared_ptr<Display> display);
    [[nodiscard]] std::expected<void, StarException> update_tooltip_(float dt);
    [[nodiscard]] std::expected<void, StarException> position_tooltip_(Pane& tooltip);
    [[nodiscard]] std::expected<Vec2I, StarException> window_size_() const;
    [[nodiscard]] std::expected<void, StarException>
    render_layers_(PaneLayer front, PaneLayer back, bool withBackground);

    GuiContext& context_;
    float prevInterfaceScale_{1};

    // Front to back. A traversal pins the order with one shared owner; only a
    // concurrent change of order or membership needs a new vector of handles.
    std::shared_ptr<Displays> displays_{std::make_shared<Displays>()};
    std::shared_ptr<Widget> backgroundWidget_;

    float tooltipMouseoverRadius_{};
    Vec2I tooltipMouseOffset_;
    GameTimer tooltipShowTimer_;
    Vec2I tooltipLastMousePos_;
    Vec2I tooltipInitialPosition_;
    std::shared_ptr<Display> activeTooltip_;
    std::shared_ptr<Display> tooltipParent_;
};

}  // namespace Star

export module star.pane_manager;

export namespace Star {
using ::Star::PaneLayer;
using ::Star::PaneManager;
using ::Star::PANE_LAYER_NAMES;
}  // namespace Star
