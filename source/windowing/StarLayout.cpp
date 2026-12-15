import std;
import star.format;
import star.casting;
import star.list;
import star.label_widget;
import star.widget;
import star.layout;

namespace Star {

std::expected<void, StarException> Layout::refresh_labels_() {
    // Font and scale changes can affect intrinsic size even before the next draw.
    for (auto const& child : members) {
        if (auto label = as_ref<LabelWidget>(*child)) {
            if (auto refreshed = label->get().refresh_layout(); !refreshed)
                return refreshed;
        }
    }
    return {};
}

}  // namespace Star
