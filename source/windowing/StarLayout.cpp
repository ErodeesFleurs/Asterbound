import std;
import star.gui_context;
import star.widget;
import star.layout;

namespace Star {

Layout::Layout(GuiContext& context) : Widget(context) {
    mark_as_container();
}

}  // namespace Star
