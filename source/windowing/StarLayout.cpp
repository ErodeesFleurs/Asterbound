import std;
import star.format;
import star.casting;
import star.list;
import star.label_widget;
import star.widget;
import star.layout;

namespace Star {

std::expected<void, StarException> Layout::refresh_labels_() {
    // Attach/detach invalidates borrowed labels, including equal-size replacements.
    if (childStructureChanged) {
        labels_.clear();
        for (auto const& child : members)
            if (auto label = as_ref<LabelWidget>(*child))
                labels_.push_back(*label);
        childStructureChanged = false;
    }
    // Font and scale changes can affect intrinsic size even before the next draw.
    for (auto label : labels_)
        if (auto refreshed = label.get().refresh_layout(); !refreshed)
            return refreshed;
    return {};
}

}  // namespace Star
