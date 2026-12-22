import std;
import star.memory;
import star.casting;
import star.math_common;
import star.json;
import star.json_codec;
import star.json_extra;
import star.vector;
import star.input_event;
import star.list;
import star.rect;
import star.string;
import star.set;
import star.assets;
import star.content_runtime;
import star.item;
import star.item_bag;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.item_slot_widget;
import star.item_grid_widget;

import star.format;
namespace Star {

std::expected<std::shared_ptr<ItemGridWidget>, StarException>
ItemGridWidget::create(GuiContext& context, std::shared_ptr<ItemBag const> bag,
                       Vec2I const& dimensions, Vec2I const& spacing, String const& backingImage,
                       unsigned bagOffset) {
    return create(context, std::move(bag), dimensions, {spacing[0], 0}, {0, spacing[1]},
                  backingImage, bagOffset);
}

std::expected<std::shared_ptr<ItemGridWidget>, StarException>
ItemGridWidget::create(GuiContext& context, std::shared_ptr<ItemBag const> bag,
                       Vec2I const& dimensions, Vec2I const& rowSpacing, Vec2I const& columnSpacing,
                       String const& backingImage, unsigned bagOffset) {
    auto const width = std::int64_t{dimensions.x()};
    auto const height = std::int64_t{dimensions.y()};
    if (width < 0 || height < 0 || !std::in_range<std::size_t>(width * height))
        return std::unexpected(GuiException("Invalid item grid dimensions"));

    Vec2I calculatedSize;
    for (unsigned axis = 0; axis < 2; ++axis) {
        auto const row = width * rowSpacing[axis];
        auto const column = height * columnSpacing[axis];
        // Opposing contributions can cancel in the total but overflow at a corner.
        if (!std::in_range<int>(row + column) ||
            (width && height &&
             (!std::in_range<int>(row - rowSpacing[axis]) ||
              !std::in_range<int>(column - columnSpacing[axis]) ||
              !std::in_range<int>(row + column - rowSpacing[axis] - columnSpacing[axis]))))
            return std::unexpected(GuiException("Item grid coordinates out of range"));
        calculatedSize[axis] = static_cast<int>(row + column);
    }
    auto binding = context.content().pin();
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto area = json_detail::require_field(*config, "itemDraggableArea").and_then([](auto value) {
        return json_decode<RectI>(value.get());
    });
    if (!area)
        return std::unexpected(std::move(area.error()));
    auto offset = [&](std::string_view key) {
        return json_detail::require_field(*config, key).and_then([](auto value) {
            return json_decode<Vec2I>(value.get());
        });
    };
    auto durability = offset("itemIconDurabilityOffset");
    if (!durability)
        return std::unexpected(std::move(durability.error()));
    auto anchor = offset("itemCountRightAnchor");
    if (!anchor)
        return std::unexpected(std::move(anchor.error()));
    auto widget =
        std::make_shared<ItemGridWidget>(ConstructionKey{}, context, dimensions, rowSpacing,
                                         columnSpacing, backingImage, bagOffset);
    widget->itemDraggableArea_ = *area;
    widget->scissorExtra_ = (*durability * -1).piecewise_max(*anchor * -1).piecewise_max(Vec2I());
    widget->set_size(calculatedSize.piecewise_max(area->size()));
    auto result = widget->set_item_bag(std::move(bag));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return widget;
}

ItemGridWidget::ItemGridWidget(ConstructionKey, GuiContext& context, Vec2I const& dimensions,
                               Vec2I const& rowSpacing, Vec2I const& columnSpacing,
                               String const& backingImage, unsigned bagOffset)
    : Widget(context),
      bagOffset_(bagOffset),
      dimensions_(dimensions),
      rowSpacing_(rowSpacing),
      columnSpacing_(columnSpacing),
      backingImage_(backingImage) {
    disable_scissoring();
    mark_as_container();
}

std::shared_ptr<ItemBag const> ItemGridWidget::bag() const {
    return bag_;
}

std::expected<std::shared_ptr<Item>, StarException>
ItemGridWidget::item_at(Vec2I const& position) const {
    auto pos = bag_location_at(position);
    if (pos != npos && bag_)
        return bag_->at(pos);

    return std::shared_ptr<Item>{};
}

std::expected<std::shared_ptr<Item>, StarException>
ItemGridWidget::item_at(std::size_t index) const {
    if (bag_ && index < bag_->size())
        return bag_->at(index);
    return std::shared_ptr<Item>{};
}

std::expected<std::shared_ptr<Item>, StarException> ItemGridWidget::selected_item() const {
    return item_at(selected_index());
}

std::shared_ptr<ItemSlotWidget> ItemGridWidget::item_widget_at(Vec2I const& position) const {
    auto pos = bag_location_at(position);
    return pos == npos ? nullptr : slots_[pos - bagOffset_];
}

std::shared_ptr<ItemSlotWidget> ItemGridWidget::item_widget_at(std::size_t index) const {
    if (index < slots_.size() && index < effective_size())
        return slots_[index];
    return {};
}

Vec2I ItemGridWidget::dimensions() const {
    return dimensions_;
}

std::size_t ItemGridWidget::item_slots() const {
    return static_cast<std::size_t>(dimensions_.x()) * dimensions_.y();
}

std::size_t ItemGridWidget::bag_size() const {
    if (!bag_)
        return 0;

    return bag_->size();
}

std::size_t ItemGridWidget::effective_size() const {
    auto size = bag_size();
    return size > bagOffset_ ? std::min(item_slots(), size - bagOffset_) : 0;
}

std::size_t ItemGridWidget::bag_location_at(Vec2I const& position) const {
    auto count = std::min(effective_size(), slots_.size());
    if (!count)
        return npos;
    auto const origin = screen_position();
    auto const x = std::int64_t{position.x()} - origin.x();
    auto const y = std::int64_t{position.y()} - origin.y();
    auto const left = x - itemDraggableArea_.max().x();
    auto const right = x - itemDraggableArea_.min().x();
    auto const bottom = y - itemDraggableArea_.max().y();
    auto const top = y - itemDraggableArea_.min().y();
    // Children can move independently. First match wins even for overlapping slots.
    for (std::size_t i = 0; i < count; ++i) {
        auto const p = slots_[i]->position();
        if (p.x() >= left && p.x() <= right && p.y() >= bottom && p.y() <= top)
            return bagOffset_ + i;
    }
    return npos;
}

std::expected<Vec2I, StarException> ItemGridWidget::position_of_slot(std::size_t slotNumber) {
    auto slot = slots_.at(slotNumber);
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    return (slot->get())->position() + position();
}

std::expected<bool, StarException> ItemGridWidget::send_event(InputEvent const& event) {
    if (!visible || !std::holds_alternative<MouseButtonDownEvent>(event))
        return false;
    auto button = std::get<MouseButtonDownEvent>(event).mouseButton;
    if (button != MouseButton::Left && !(button == MouseButton::Right && rightClickCallback_) &&
        !(button == MouseButton::Middle && middleClickCallback_))
        return false;
    auto mouse = context().mouse_position(event);
    if (!mouse)
        return false;
    auto index = bag_location_at(*mouse);
    if (index == npos)
        return false;

    selectedIndex_ = index;
    auto const& callback = button == MouseButton::Right    ? rightClickCallback_
                           : button == MouseButton::Middle ? middleClickCallback_
                                                           : callback_;
    if (!callback)
        return std::unexpected(GuiException("Item grid has no click callback"));
    auto result = callback(*this);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return true;
}

Vec2I ItemGridWidget::loc_of_item_slot_(std::size_t slot) const {
    auto const column = static_cast<int>(slot % dimensions_.x());
    auto const row = static_cast<int>(slot / dimensions_.x());
    return {column * rowSpacing_.x() + row * columnSpacing_.x(),
            (dimensions_.x() - 1 - column) * rowSpacing_.y() +
                (dimensions_.y() - 1 - row) * columnSpacing_.y()};
}

void ItemGridWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = std::move(callback);
}

void ItemGridWidget::set_right_click_callback(WidgetCallbackFunc callback) {
    rightClickCallback_ = std::move(callback);
}

void ItemGridWidget::set_middle_click_callback(WidgetCallbackFunc callback) {
    middleClickCallback_ = std::move(callback);
}

std::expected<void, StarException>
ItemGridWidget::set_item_bag(std::shared_ptr<ItemBag const> bag) {
    auto const size = bag ? bag->size() : 0;
    auto const count = size > bagOffset_ ? std::min(item_slots(), size - bagOffset_) : 0;
    List<std::shared_ptr<ItemSlotWidget>> slots;
    List<SlotState> states;
    if (count) {
        slots.reserve(count);
        states.reserve(count);
        auto binding = context().content().pin();
        ItemSlotWidget::Batch batch(context(), backingImage_);
        std::shared_ptr<Item> const empty;
        for (auto const& entry : bag->item_slots().subspan(bagOffset_, count)) {
            auto const& item = entry && !entry->empty() ? entry : empty;
            auto slot = batch.create(item);
            if (!slot)
                return std::unexpected(std::move(slot.error()));
            (*slot)->set_highlight_enabled(!item && highlightEmpty_);
            (*slot)->set_backing_image_affinity(drawBackingImageWhenFull_,
                                                drawBackingImageWhenEmpty_);
            (*slot)->set_progress(progress_);
            (*slot)->set_position(loc_of_item_slot_(slots.size()));
            (*slot)->show_durability(showDurability_);
            slots.push_back(std::move(*slot));
            states.push_back(SlotState{item ? item->name() : String{}});
        }
    }

    // Only attach fresh, parentless children after all resource-dependent work succeeded.
    remove_all_children();
    bag_ = std::move(bag);
    slots_ = std::move(slots);
    states_ = std::move(states);
    changedCount_ = 0;
    selectedIndex_ = bagOffset_;
    for (std::size_t i = 0; i < count; ++i) {
        if (auto child = add_child(Star::to_string(i), slots_[i]); !child)
            return child;
    }
    return {};
}

std::expected<void, StarException> ItemGridWidget::update_all_item_slots(float progress) {
    if (!is_finite(progress))
        return std::unexpected(GuiException("Non-finite grid progress"));
    return refresh_slots_(false, {}, std::clamp(progress, 0.0f, 1.0f));
}

std::size_t ItemGridWidget::selected_index() const {
    return selectedIndex_;
}

std::expected<void, StarException> ItemGridWidget::update_all_item_slots() {
    return refresh_slots_(false);
}

std::expected<void, StarException> ItemGridWidget::update_item_state() {
    return refresh_slots_(true);
}

std::expected<void, StarException>
ItemGridWidget::update_item_state(HashSet<std::shared_ptr<Item>> const& linkedItems) {
    return refresh_slots_(true, std::cref(linkedItems));
}

std::expected<void, StarException> ItemGridWidget::refresh_slots_(bool trackChanges, Links links,
                                                                  std::optional<float> progress) {
    auto const count = effective_size();
    if (count != slots_.size()) {
        if (auto rebound = set_item_bag(bag_); !rebound)
            return rebound;
        if (!links && !progress)
            return {};
    }
    if (progress)
        progress_ = *progress;
    if (!count)
        return {};

    // Count can reach zero between update and render without replacing the stack.
    auto items = bag_->item_slots().subspan(bagOffset_, count);
    std::shared_ptr<Item> const empty;
    for (std::size_t i = 0; i < count; ++i) {
        auto const& item = items[i] && !items[i]->empty() ? items[i] : empty;
        auto& slot = *slots_[i];
        // The frame-end pass still observes changes made by later panes.
        if (slot.item_ != item)
            slot.set_item(item);
        auto const highlight = !item && highlightEmpty_;
        if (slot.highlightEnabled_ != highlight)
            slot.set_highlight_enabled(highlight);
        if (progress)
            slot.set_progress(*progress);
        if (links)
            slot.show_link_indicator(item && links->get().contains(item));
        if (!trackChanges)
            continue;

        auto& state = states_[i];
        if (!item || item->name_ref().empty()) {
            if (state.changed) {
                state.changed = false;
                --changedCount_;
            }
            if (!state.name.empty())
                state.name.clear();
        } else if (state.name != item->name_ref()) {
            state.name = item->name_ref();
            if (!state.changed) {
                state.changed = true;
                ++changedCount_;
            }
        }
    }
    return {};
}

void ItemGridWidget::indicate_changed_slots() {
    if (changedCount_) {
        for (std::size_t i = 0; i < states_.size(); ++i)
            if (states_[i].changed)
                slots_[i]->indicate_new();
    }
}

void ItemGridWidget::set_highlight_empty(bool highlight) {
    highlightEmpty_ = highlight;
}

void ItemGridWidget::clear_changed_slots() {
    if (!changedCount_)
        return;
    for (auto& state : states_)
        state.changed = false;
    changedCount_ = 0;
}

bool ItemGridWidget::slots_changed() const noexcept {
    return changedCount_ != 0;
}

void ItemGridWidget::set_backing_image_affinity(bool full, bool empty) {
    drawBackingImageWhenFull_ = full;
    drawBackingImageWhenEmpty_ = empty;
    for (auto const& slot : slots_)
        slot->set_backing_image_affinity(full, empty);
}

void ItemGridWidget::show_durability(bool show) {
    showDurability_ = show;
    for (auto const& slot : slots_)
        slot->show_durability(show);
}

RectI ItemGridWidget::get_scissor_rect() const {
    return RectI::with_size(screen_position() - scissorExtra_, size() + scissorExtra_);
}

std::expected<void, StarException> ItemGridWidget::render_impl() {
    return update_all_item_slots();
}

std::expected<void, StarException> ItemGridWidget::draw_children(ChildTraversal& children) {
    // Slots still own live item, animation, pointer and durability state. Only omit
    // the render traversal when no child or decoration can contribute pixels.
    while (auto child = children.next()) {
        auto& widget = child->get();
        if (auto slot = as_ref<ItemSlotWidget>(widget)) {
            auto skipped = slot->get().skip_empty_(drawingArea);
            if (!skipped)
                return std::unexpected(std::move(skipped.error()));
            if (*skipped)
                continue;
        }
        if (auto drawn = widget.render(drawingArea); !drawn)
            return drawn;
    }
    return {};
}

}  // namespace Star
