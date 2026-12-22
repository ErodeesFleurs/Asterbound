import std;
import star.format;
import star.memory;
import star.casting;
import star.type_identity;
import star.json;
import star.vector;
import star.rect;
import star.input_event;
import star.list;
import star.string;
import star.set;
import star.random;
import star.assets;
import star.root;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.list_widget;
import star.image_widget;

namespace Star {

namespace {

// Only template rows have the standard Widget scissor and no custom render hooks.
// Rows supplied by callers can have arbitrary bounds and setup side effects.
class TemplateRow final : public Widget {
public:
    using Widget::Widget;
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TemplateRow, Widget>(*this, query);
    }
};

std::expected<Vec2I, StarException> list_vector(Json const& schema, String const& field) {
    auto value = json_detail::require_field(schema, field);
    if (!value)
        return std::unexpected(std::move(value.error()));
    auto components = value->get().array_ref();
    if (!components || components->get().size() != 2)
        return std::unexpected(GuiException::format("Expected two list {} components", field));
    Vec2I result;
    for (std::size_t i = 0; i < 2; ++i) {
        auto number = components->get()[i].as<std::int64_t>();
        if (!number)
            return std::unexpected(std::move(number.error()));
        if (!std::in_range<int>(*number))
            return std::unexpected(GuiException::format("List {} component out of range", field));
        result[i] = static_cast<int>(*number);
    }
    return result;
}

std::size_t row_count(std::size_t count, std::size_t columns) {
    return count ? 1 + (count - 1) / columns : 0;
}

// Both fill directions must remain available without a fallible change of anchor.
// All positions are linear in the row/column, so checking the endpoints suffices.
bool valid_geometry(Vec2I size, Vec2I spacing, std::size_t columns, std::size_t count) {
    auto const rows = std::max<std::size_t>(1, row_count(count, columns));
    if (!std::in_range<int>(rows))
        return false;
    auto const x = std::int64_t{size[0]} + spacing[0];
    auto const y = std::int64_t{size[1]} + spacing[1];
    auto const width = x * static_cast<int>(columns);
    auto const height = y * static_cast<int>(rows);
    return std::in_range<int>(width) && std::in_range<int>(width - spacing[0]) &&
           std::in_range<int>(height) && std::in_range<int>(-height) &&
           std::in_range<int>(height - size[1]) && std::in_range<int>(-std::int64_t{spacing[1]});
}

}  // namespace

ListWidget::ListWidget(GuiContext& context) : Widget(context), reader_(context) {}

std::expected<std::shared_ptr<ListWidget>, StarException> ListWidget::create(GuiContext& context) {
    return std::shared_ptr<ListWidget>(new ListWidget(context));
}

std::expected<std::shared_ptr<ListWidget>, StarException> ListWidget::create(GuiContext& context,
                                                                             Json const& schema) {
    auto widget = std::shared_ptr<ListWidget>(new ListWidget(context));
    auto configured = widget->set_schema(schema);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return widget;
}

RectI ListWidget::local_bound_rect() const {
    auto const extent = size();
    return RectI::with_size(Vec2I{0, fillDown_ ? -extent[1] : 0}, extent);
}

std::expected<void, StarException> ListWidget::draw_children(ChildTraversal& children) {
    auto const step = memberSize_[1] + spacing_[1];
    if (members.empty() || step <= 0 || memberSize_[1] <= 0 || childPositionChanged) {
        // Manual row positions break the index-to-screen mapping until relayout.
        childGeometryChanged = true;
        return Widget::draw_children(children);
    }

    if (childGeometryChanged) {
        childGeometryChanged = false;
        uniformRows_ = !childPositionChanged && std::ranges::all_of(members, [&](auto const& row) {
            return as_ref<TemplateRow>(*row) && uses_scissor_(*row) && row->size() == memberSize_ &&
                   row->drawing_offset() == Vec2I{};
        });
        // Initialize every hit clip once, including rows previously rendered elsewhere.
        lastBegin_ = 0;
        lastEnd_ = members.size();
    }
    if (!uniformRows_)
        return Widget::draw_children(children);

    // Include touching edges: hit testing uses closed bounds, even for zero-area clips.
    auto const firstY = std::int64_t{screen_position()[1]} + members.front()->position()[1];
    auto const above = firstY - drawingArea.max()[1];
    auto const below = firstY + memberSize_[1] - drawingArea.min()[1];
    auto const rows = row_count(members.size(), columns_);
    auto index = [&](std::int64_t row) {
        if (row >= static_cast<std::int64_t>(rows))
            return members.size();
        return static_cast<std::size_t>(row) * columns_;
    };
    auto const begin = index(above <= 0 ? 0 : 1 + (above - 1) / step);
    auto const end = index(below < 0 ? 0 : 1 + below / step);

    // Retire the previous viewport's hit clips. Jump over the gap on page jumps.
    auto draw = [&](std::size_t first, std::size_t limit) -> std::expected<void, StarException> {
        if (!children.skip_to(first))
            return Widget::draw_children(children);
        for (; first < limit; ++first) {
            auto child = children.next();
            if (!child)
                break;
            if (auto rendered = child->get().render(drawingArea); !rendered)
                return rendered;
            if (childGeometryChanged || childPositionChanged) {
                childGeometryChanged = true;
                return Widget::draw_children(children);
            }
        }
        return {};
    };
    auto left = std::pair{std::exchange(lastBegin_, begin), std::exchange(lastEnd_, end)};
    auto right = std::pair{begin, end};
    if (left.first > right.first)
        std::swap(left, right);
    bool const separated = left.second < right.first;
    auto result = draw(left.first, separated ? left.second : std::max(left.second, right.second));
    if (result && separated && !childGeometryChanged && !children.stopped())
        result = draw(right.first, right.second);
    if (!result || children.stopped())
        childGeometryChanged = true;
    return result;
}

void ListWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = callback ? std::make_shared<WidgetCallbackFunc>(std::move(callback)) : nullptr;
}

std::expected<void, StarException> ListWidget::notify_selection_() {
    // The callback may replace itself or detach the list from its last owner.
    if (auto callback = callback_) {
        auto owner = shared_from_this();
        return (*callback)(*this);
    }
    return {};
}

std::expected<bool, StarException> ListWidget::send_event(InputEvent const& event) {
    if (!visible || members.empty())
        return false;

    bool const moving{std::holds_alternative<MouseMoveEvent>(event) && !hoverBg_.empty()};
    bool const selecting{std::holds_alternative<MouseButtonDownEvent>(event) &&
                         std::get<MouseButtonDownEvent>(event).mouseButton == MouseButton::Left};
    auto const mouse = moving || selecting ? context().mouse_position(event) : std::nullopt;

    ChildTraversal children(*this, true);
    while (auto child = children.next()) {
        auto handled = dispatch_child_event_(child->get(), event);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        if (!*handled && !mouse && hoveredItems_.empty())
            continue;

        // A child handler may have removed or moved the row.
        auto const index = children.current_index();
        if (!index) {
            if (*handled)
                return true;
            continue;
        }
        if (*handled || (selecting && mouse && child->get().in_member(*mouse))) {
            if (auto selected = set_selected(*index); !selected)
                return std::unexpected(std::move(selected.error()));
            return true;
        }

        // Moves can hit overlapping rows. Other events only clear existing hovers.
        if ((!moving || !mouse) && !hoveredItems_.contains(*index))
            continue;
        auto hovered = set_hovered(*index, moving && mouse && child->get().in_member(*mouse));
        if (!hovered)
            return std::unexpected(std::move(hovered.error()));
    }
    return false;
}

std::expected<void, StarException> ListWidget::set_schema(Json const& schema) {
    auto schemaError = [](StarException error) -> std::expected<void, StarException> {
        if (error.is<JsonException>())
            return std::unexpected(
                GuiException("Missing required value in map", ExceptionDiagnostic(error)));
        return std::unexpected(std::move(error));
    };
    auto spacing = list_vector(schema, "spacing");
    if (!spacing)
        return schemaError(std::move(spacing.error()));
    auto size = list_vector(schema, "memberSize");
    if (!size)
        return schemaError(std::move(size.error()));
    if (!valid_geometry(*size, *spacing, columns_, 0))
        return std::unexpected(GuiException("List geometry out of range"));

    String selectedBg, unselectedBg, hoverBg, disabledBg;
    for (auto entry : {std::pair{std::string_view("selectedBG"), std::ref(selectedBg)},
                       std::pair{std::string_view("unselectedBG"), std::ref(unselectedBg)},
                       std::pair{std::string_view("hoverBG"), std::ref(hoverBg)},
                       std::pair{std::string_view("disabledBG"), std::ref(disabledBg)}}) {
        auto value = schema.get<String>(entry.first, "");
        if (!value)
            return schemaError(std::move(value.error()));
        entry.second.get() = std::move(*value);
    }
    if (disabledBg.empty() && !unselectedBg.empty()) {
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json("/interface.config:disabledButton");
        if (!json)
            return schemaError(std::move(json.error()));
        auto suffix = json->as<String>();
        if (!suffix)
            return schemaError(std::move(suffix.error()));
        disabledBg = unselectedBg + *suffix;
    }

    // The source may belong to a row that clear() detaches. Only the committed
    // schema owns the lazy listTemplate reference.
    auto source = schema;
    auto owner = selectedItem_ != npos && callback_ ? shared_from_this() : nullptr;
    auto const columns = columns_;
    if (!members.empty()) {
        if (auto cleared = clear(); !cleared)
            return cleared;
        if (columns_ != columns && !valid_geometry(*size, *spacing, columns_, 0))
            return std::unexpected(GuiException("List geometry out of range"));
    } else if (widgetSize != Vec2I{}) {
        set_size({});
    }

    listTemplate_.reset();
    schema_ = std::move(source);
    selectedBg_ = std::move(selectedBg);
    unselectedBg_ = std::move(unselectedBg);
    hoverBg_ = std::move(hoverBg);
    disabledBg_ = std::move(disabledBg);
    spacing_ = *spacing;
    memberSize_ = *size;
    return {};
}

std::expected<std::shared_ptr<Widget>, StarException> ListWidget::add_item() {
    return add_item(members.size());
}

std::expected<std::shared_ptr<Widget>, StarException> ListWidget::add_item(std::size_t at) {
    if (at > members.size())
        return std::unexpected(GuiException("Attempted to insert item after the end of the list."));
    auto item = construct_widget();
    if (!item)
        return std::unexpected(std::move(item.error()));
    return insert_item_(std::move(*item), at);
}

std::expected<std::shared_ptr<Widget>, StarException>
ListWidget::add_item(std::shared_ptr<Widget> item) {
    return insert_item_(std::move(item), members.size());
}

std::expected<std::shared_ptr<Widget>, StarException>
ListWidget::insert_item_(std::shared_ptr<Widget> item, std::size_t at) {
    auto const previous = selectedItem_;
    auto added = add_child_at(Star::to_string(context().root().random().next_u64()), item, at);
    if (!added)
        return std::unexpected(std::move(added.error()));
    if (previous != selectedItem_) {
        if (auto notified = notify_selection_(); !notified)
            return std::unexpected(std::move(notified.error()));
    }
    return item;
}

std::expected<void, StarException>
ListWidget::add_items(std::span<std::shared_ptr<Widget> const> items) {
    if (items.empty())
        return {};
    auto const previousSize = members.size();
    auto const count = previousSize + items.size();
    if (!valid_geometry(memberSize_, spacing_, columns_, count))
        return std::unexpected(GuiException("List geometry out of range"));

    using Row = std::shared_ptr<Widget>;
    HashSet<std::reference_wrapper<Row const>, std::hash<Row>, std::equal_to<Row>> seen;
    if (items.size() > 1)
        seen.reserve(items.size());
    for (auto const& item : items) {
        if (!item || item.get() == this || item->parent() ||
            (items.size() > 1 && !seen.add(std::cref(item))))
            return std::unexpected(GuiException("List batch requires distinct detached rows"));
        if (auto valid = check_attachment_(*item); !valid)
            return valid;
    }

    if (items.size() > 1)
        members.reserve(count);
    auto& random = context().root().random();
    for (auto const& item : items) {
        if (auto added = Widget::add_child(Star::to_string(random.next_u64()), item); !added) {
            update_size_and_position_(previousSize, previousSize);
            return added;
        }
    }
    update_size_and_position_(previousSize, previousSize);
    return {};
}

std::expected<void, StarException> ListWidget::add_child(String const& name,
                                                         std::shared_ptr<Widget> member) {
    return add_child_at(name, std::move(member), members.size());
}

std::expected<void, StarException>
ListWidget::add_child_at(String const& name, std::shared_ptr<Widget> member, std::size_t at) {
    auto const previousSize = members.size();
    if (at > previousSize)
        return std::unexpected(GuiException("Attempted to insert item after the end of the list."));
    if (!member || member.get() == this)
        return std::unexpected(GuiException("Invalid list item"));

    if (auto valid = check_name_(name, *member); !valid)
        return valid;
    auto const parent = member->parent();
    auto const from = parent && &parent->get() == this ? item_position(member) : npos;
    if (from != npos) {
        // A move within this list preserves the row's state and the final extent.
        if (from < at)
            --at;
        Widget::remove_child_at(from);
    } else if (!valid_geometry(memberSize_, spacing_, columns_, previousSize + 1)) {
        return std::unexpected(GuiException("List geometry out of range"));
    }

    auto added = at == members.size() ? Widget::add_child(name, std::move(member))
                                      : Widget::add_child_at(name, std::move(member), at);
    if (!added)
        return added;
    if (at != previousSize)
        remap_items_(from, at);
    update_size_and_position_(std::min(from, at), previousSize);
    return {};
}

std::expected<std::shared_ptr<Widget>, StarException> ListWidget::construct_widget() {
    RowDefaults defaults;
    return construct_widget(defaults);
}

std::expected<std::shared_ptr<Widget>, StarException>
ListWidget::construct_widget(RowDefaults& defaults) {
    // Lists populated with existing widgets don't require a template.
    if (!listTemplate_) {
        auto value = json_detail::require_field(schema_, "listTemplate");
        if (!value)
            return std::unexpected(std::move(value.error()));
        listTemplate_ = *value;
    }
    auto item = std::make_shared<TemplateRow>(context());
    auto constructed = reader_.construct_row(listTemplate_->get(), *item, defaults);
    if (!constructed)
        return std::unexpected(std::move(constructed.error()));
    item->set_size(memberSize_);
    doScissor ? item->enable_scissoring() : item->disable_scissoring();
    return item;
}

void ListWidget::remap_items_(std::size_t from, std::size_t to) {
    // npos represents insertion from outside or removal from the list.
    if (from == to)
        return;
    if (selectedItem_ != npos) {
        if (selectedItem_ == from)
            selectedItem_ = to;
        else if (from < selectedItem_ && selectedItem_ <= to)
            --selectedItem_;
        else if (to <= selectedItem_ && selectedItem_ < from)
            ++selectedItem_;
    }

    auto remap = [from, to](Set<std::size_t>& indices) {
        if (indices.empty() || *indices.rbegin() < std::min(from, to))
            return;
        auto const moving = from != npos && indices.remove(from);
        // Move toward the vacated index first, never overwriting an unvisited key.
        if (from < to) {
            for (auto it = indices.begin(); it != indices.end() && *it <= to;) {
                auto const index = *it;
                if (index > from) {
                    it = indices.erase(it);
                    indices.insert(it, index - 1);
                } else {
                    ++it;
                }
            }
        } else {
            auto end = indices.end();
            while (end != indices.begin()) {
                auto it = std::prev(end);
                auto const index = *it;
                if (index < to)
                    break;
                if (index < from) {
                    indices.erase(it);
                    end = indices.insert(end, index + 1);
                } else {
                    end = it;
                }
            }
        }
        if (moving && to != npos)
            indices.add(to);
    };
    remap(disabledItems_);
    remap(hoveredItems_);
}

void ListWidget::update_size_and_position_(std::size_t first, std::size_t previousSize) {
    auto const rows = row_count(members.size(), columns_);
    if (childPositionChanged || (!fillDown_ && rows != row_count(previousSize, columns_)))
        first = 0;

    auto const step = memberSize_ + spacing_;
    auto const height = step[1] * static_cast<int>(rows);
    auto const width = members.empty() ? 0 : step[0] * static_cast<int>(columns_);
    if (first < members.size()) {
        auto const top = fillDown_ ? -step[1] : height - memberSize_[1];
        auto col = first % columns_;
        auto y = top - static_cast<int>(first / columns_) * step[1];
        for (auto i = first; i < members.size(); ++i) {
            members[i]->set_position_if_changed({static_cast<int>(col) * step[0], y});
            if (++col == columns_ && i + 1 < members.size()) {
                col = 0;
                y -= step[1];
            }
        }
    }
    childGeometryChanged |= childPositionChanged;
    childPositionChanged = false;
    set_size({width, height});
}

std::expected<void, StarException> ListWidget::set_background_(std::size_t pos,
                                                               String const& image) {
    if (pos >= members.size())
        return std::unexpected(GuiException("List item index out of range"));
    auto background = members[pos]->fetch_child<ImageWidget>("background");
    if (!background)
        return std::unexpected(std::move(background.error()));
    if (*background)
        return (*background)->set_image(image);
    return {};
}

std::expected<void, StarException> ListWidget::set_enabled(std::size_t pos, bool enabled) {
    if (pos >= members.size())
        return {};
    if (enabled) {
        auto const& image = pos == selectedItem_          ? selectedBg_
                            : hoveredItems_.contains(pos) ? hoverBg_
                                                          : unselectedBg_;
        if (auto applied = set_background_(pos, image); !applied)
            return applied;
        disabledItems_.remove(pos);
        return {};
    }

    if (auto applied = set_background_(pos, disabledBg_); !applied)
        return applied;
    disabledItems_.add(pos);
    hoveredItems_.remove(pos);
    if (selectedItem_ != pos)
        return {};
    selectedItem_ = npos;
    return notify_selection_();
}

std::expected<void, StarException> ListWidget::set_hovered(std::size_t pos, bool hovered) {
    if (hoverBg_.empty() || pos == selectedItem_ || pos >= members.size() ||
        disabledItems_.contains(pos))
        return {};
    if (auto applied = set_background_(pos, hovered ? hoverBg_ : unselectedBg_); !applied)
        return applied;
    if (hovered)
        hoveredItems_.add(pos);
    else
        hoveredItems_.remove(pos);
    return {};
}

std::expected<void, StarException> ListWidget::set_selected(std::size_t pos) {
    if (pos != npos && pos >= members.size())
        return std::unexpected(GuiException("List selection index out of range"));
    if (disabledItems_.contains(pos))
        return {};
    if (selectedItem_ == pos) {
        if (pos == npos)
            return {};
        return set_background_(pos, selectedBg_);
    }
    if (selectedItem_ != npos) {
        if (auto applied = set_background_(selectedItem_, unselectedBg_); !applied)
            return applied;
    }

    // A changed selection still notifies on a failed selected image. Re-selecting
    // retries the image without notifying again. Never write past a reentrant callback.
    selectedItem_ = pos;
    std::expected<void, StarException> applied;
    if (pos != npos) {
        hoveredItems_.remove(pos);
        applied = set_background_(pos, selectedBg_);
    }
    if (auto called = notify_selection_(); !called)
        return called;
    return applied;
}

std::expected<void, StarException> ListWidget::clear_selected() {
    return set_selected(npos);
}

std::expected<void, StarException>
ListWidget::set_selected_widget(std::shared_ptr<Widget> const& selected) {
    auto offset = item_position(selected);
    if (offset == npos)
        return std::unexpected(GuiException("Attempted to select item not in list."));
    return set_selected(offset);
}

void ListWidget::register_member_callback(String const& name, WidgetCallbackFunc const& callback) {
    reader_.register_callback(name, callback);
}

void ListWidget::set_fill_down(bool fillDown) {
    if (fillDown_ == fillDown)
        return;
    fillDown_ = fillDown;
    geometry_changed();
    if (!members.empty())
        update_size_and_position_(0, members.size());
}

std::expected<void, StarException> ListWidget::set_columns(std::uint64_t columns) {
    if (!columns)
        return std::unexpected(GuiException("List column count must be positive"));
    if (columns == columns_)
        return {};
    if (!std::in_range<int>(columns) ||
        !valid_geometry(memberSize_, spacing_, static_cast<std::size_t>(columns), members.size()))
        return std::unexpected(GuiException("List geometry out of range"));
    columns_ = static_cast<std::size_t>(columns);
    if (!members.empty())
        update_size_and_position_(0, members.size());
    return {};
}

bool ListWidget::remove_child(Widget& member) {
    auto parent = member.parent();
    if (!parent || &parent->get() != this)
        return Widget::remove_child(member);
    auto child =
        std::ranges::find_if(members, [&](auto const& row) { return row.get() == &member; });
    return remove_child_at(child - members.begin());
}

bool ListWidget::remove_child(String const& name) {
    auto child =
        std::ranges::find_if(members, [&](auto const& row) { return row->name() == name; });
    return remove_child_at(child - members.begin());
}

bool ListWidget::remove_child_at(std::size_t at) {
    if (!Widget::remove_child_at(at))
        return false;
    remap_items_(at, npos);
    update_size_and_position_(at, members.size() + 1);
    return true;
}

void ListWidget::remove_all_children() {
    Widget::remove_all_children();
    disabledItems_.clear();
    hoveredItems_.clear();
    selectedItem_ = npos;
    childPositionChanged = false;
    set_size({});
}

std::expected<void, StarException> ListWidget::remove_item(std::size_t at) {
    if (at >= members.size())
        return std::unexpected(GuiException("List removal index out of range"));
    auto const previous = selectedItem_;
    if (at == previous || disabledItems_.contains(at) || hoveredItems_.contains(at)) {
        if (auto restored = set_background_(at, unselectedBg_); !restored)
            return restored;
    }
    remove_child_at(at);
    if (previous != selectedItem_)
        return notify_selection_();
    return {};
}

std::expected<void, StarException> ListWidget::remove_item(std::shared_ptr<Widget> const& item) {
    auto offset = item_position(item);
    if (offset == npos)
        return std::unexpected(GuiException("Attempted to remove item not in list."));
    return remove_item(offset);
}

std::expected<void, StarException> ListWidget::clear() {
    // As before, a deselection callback observes the old rows and may abort clearing.
    auto owner = selectedItem_ != npos && callback_ ? shared_from_this() : nullptr;
    if (auto cleared = clear_selected(); !cleared)
        return cleared;

    // Retained rows may be reused in another list, without an intervening mouse event.
    if (selectedItem_ != npos) {
        if (auto restored = set_background_(selectedItem_, unselectedBg_); !restored)
            return restored;
    }
    for (auto const& indices : {std::cref(hoveredItems_), std::cref(disabledItems_)}) {
        for (auto index : indices.get()) {
            if (auto restored = set_background_(index, unselectedBg_); !restored)
                return restored;
        }
    }
    remove_all_children();
    return {};
}

std::size_t ListWidget::selected_item() const noexcept {
    return selectedItem_;
}

std::size_t ListWidget::item_position(std::shared_ptr<Widget> const& item) const {
    if (selectedItem_ != npos && members[selectedItem_] == item)
        return selectedItem_;
    if (!members.empty() && members.back() == item)
        return members.size() - 1;
    auto it = std::ranges::find(members, item);
    return it == members.end() ? npos : static_cast<std::size_t>(it - members.begin());
}

std::shared_ptr<Widget> ListWidget::item_at(std::size_t n) const {
    return n < members.size() ? members[n] : nullptr;
}

std::shared_ptr<Widget> ListWidget::selected_widget() const {
    return item_at(selectedItem_);
}

List<std::shared_ptr<Widget>> const& ListWidget::list() const noexcept {
    return members;
}

std::size_t ListWidget::list_size() const noexcept {
    return members.size();
}

}  // namespace Star
