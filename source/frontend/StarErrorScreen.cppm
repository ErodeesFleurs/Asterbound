module;
import std;
import star.json;
import star.format;

import star.vector;
import star.string;
import star.input_event;

import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;

import star.drawable;
import star.animation;
import star.interface_cursor;

namespace Star {

class Pane;
class PaneManager;
class GuiContext;

class ErrorScreen {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<ErrorScreen>, StarException>
    create(GuiContext& context);

    // Resets accepted
    [[nodiscard]] std::expected<void, StarException> set_message(String const& message);

    bool accepted();

    [[nodiscard]] std::expected<void, StarException> render();

    [[nodiscard]] std::expected<bool, StarException> handle_input_event(InputEvent const& event);
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input();
    [[nodiscard]] std::expected<void, StarException> update(float dt);
private:
    explicit ErrorScreen(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> render_cursor_();

    float interface_scale_() const;
    [[nodiscard]] std::expected<unsigned, StarException> window_height_() const;
    [[nodiscard]] std::expected<unsigned, StarException> window_width_() const;

    std::reference_wrapper<GuiContext> guiContext_;
    std::shared_ptr<PaneManager> paneManager_;
    std::shared_ptr<Pane> errorPane_;

    bool accepted_;
    Vec2I cursorScreenPos_;
    std::shared_ptr<InterfaceCursor> cursor_;
};

}  // namespace Star

export module star.error_screen;

export namespace Star {
using ::Star::Pane;
using ::Star::PaneManager;
using ::Star::GuiContext;
using ::Star::ErrorScreen;
}  // namespace Star
