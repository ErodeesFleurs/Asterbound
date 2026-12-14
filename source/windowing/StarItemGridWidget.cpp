import std;
import star.memory;
import star.json;
import star.json_extra;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.strong_typedef;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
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
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.item_grid_widget;

import star.item_bag;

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
    auto widget =
        std::shared_ptr<ItemGridWidget>(new ItemGridWidget(context, dimensions, rowSpacing,
                                                           columnSpacing, backingImage, bagOffset));
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto areaJson = (*assets)->json("/interface.config:itemDraggableArea");
    if (!areaJson)
        return std::unexpected(std::move(areaJson.error()));
    auto area = json_to_recti(*areaJson);
    if (!area)
        return std::unexpected(std::move(area.error()));
    widget->itemDraggableArea_ = *area;
    auto durabilityJson = (*assets)->json("/interface.config:itemIconDurabilityOffset");
    if (!durabilityJson)
        return std::unexpected(std::move(durabilityJson.error()));
    auto durabilityOffset = json_to_vec2i(*durabilityJson);
    if (!durabilityOffset)
        return std::unexpected(std::move(durabilityOffset.error()));
    auto anchorJson = (*assets)->json("/interface.config:itemCountRightAnchor");
    if (!anchorJson)
        return std::unexpected(std::move(anchorJson.error()));
    auto anchor = json_to_vec2i(*anchorJson);
    if (!anchor)
        return std::unexpected(std::move(anchor.error()));
    widget->scissorExtra_ =
        (*durabilityOffset * -1).piecewise_max(*anchor * -1).piecewise_max(Vec2I());
    Vec2I calculatedSize = {dimensions[0] * rowSpacing[0] + dimensions[1] * columnSpacing[0],
                            dimensions[0] * rowSpacing[1] + dimensions[1] * columnSpacing[1]};
    widget->set_size(calculatedSize.piecewise_max(area->size()));
    auto result = widget->set_item_bag(std::move(bag));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return widget;
}

ItemGridWidget::ItemGridWidget(GuiContext& context, Vec2I const& dimensions,
                               Vec2I const& rowSpacing, Vec2I const& columnSpacing,
                               String const& backingImage, unsigned bagOffset)
    : Widget(context),
      bagOffset_(bagOffset),
      dimensions_(dimensions),
      rowSpacing_(rowSpacing),
      columnSpacing_(columnSpacing),
      backingImage_(backingImage) {
    progress_ = 1;
    drawBackingImageWhenFull_ = false;
    drawBackingImageWhenEmpty_ = true;
    showDurability_ = false;
    highlightEmpty_ = false;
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

std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
ItemGridWidget::item_widget_at(Vec2I const& position) const {
    auto pos = bag_location_at(position);
    if (pos == npos)
        return std::shared_ptr<ItemSlotWidget>{};
    return item_widget_at(pos - bagOffset_);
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
    return dimensions_.x() * dimensions_.y();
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
    auto local = position - screen_position();
    for (std::size_t i = 0; i < count; ++i) {
        if (itemDraggableArea_.contains(local - slots_[i]->position()))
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
    auto index = bag_location_at(*context().mouse_position(event));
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

Vec2I ItemGridWidget::loc_of_item_slot_(unsigned slot) const {
    Vec2I loc = {
        static_cast<int>(slot) % static_cast<int>(dimensions_[0]) *
                rowSpacing_[0] +  // x contribution from row
            static_cast<int>(slot) / static_cast<int>(dimensions_[0]) *
                columnSpacing_[0],  // x contribution from column
        (dimensions_[0] - 1) * rowSpacing_[1] -
            static_cast<int>(slot) % static_cast<int>(dimensions_[0]) *
                rowSpacing_[1] +  // y contribution from row
            (dimensions_[1] - 1) * columnSpacing_[1] -
            static_cast<int>(slot) / static_cast<int>(dimensions_[0]) *
                columnSpacing_[1]  // y contribution from column
    };
    return loc;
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
    bag_ = std::move(bag);
    remove_all_children();
    slots_.clear();
    itemNames_.clear();
    changedSlots_.clear();
    selectedIndex_ = bagOffset_;
    auto count = effective_size();
    if (!count)
        return {};
    slots_.reserve(count);
    itemNames_.reserve(count);
    ItemSlotWidget::Batch batch(context(), backingImage_);
    for (std::size_t i = 0; i < count; ++i) {
        auto item = bag_->at(bagOffset_ + i);
        if (!item)
            return std::unexpected(std::move(item.error()));
        auto slot = batch.create(*item);
        if (!slot)
            return std::unexpected(std::move(slot.error()));
        auto child = add_child(Star::to_string(i), *slot);
        if (!child)
            return std::unexpected(std::move(child.error()));
        itemNames_.push_back(*item ? (*item)->name() : String());
        (*slot)->set_highlight_enabled(!*item && highlightEmpty_);
        (*slot)->set_backing_image_affinity(drawBackingImageWhenFull_, drawBackingImageWhenEmpty_);
        (*slot)->set_progress(progress_);
        (*slot)->set_position(loc_of_item_slot_(i));
        (*slot)->show_durability(showDurability_);
        slots_.push_back(std::move(*slot));
    }
    return {};
}

std::expected<void, StarException> ItemGridWidget::set_progress(float progress) {
    progress_ = progress;
    for (auto const& slot : slots_)
        slot->set_progress(progress_);
    return {};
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

std::expected<void, StarException> ItemGridWidget::refresh_slots_(bool trackChanges) {
    auto count = effective_size();
    if (count != slots_.size())
        return set_item_bag(bag_);
    if (!count)
        return {};

    // A borrowed slot can retain a stack exhausted in place between update and render.
    auto items = bag_->item_slots().subspan(bagOffset_, count);
    std::shared_ptr<Item> const empty;
    for (std::size_t i = 0; i < count; ++i) {
        auto const& item = items[i] && !items[i]->empty() ? items[i] : empty;
        auto& slot = *slots_[i];
        slot.set_item(item);
        slot.set_highlight_enabled(!item && highlightEmpty_);
        if (trackChanges) {
            auto name = item ? item->name() : String();
            if (name == itemNames_[i])
                continue;
            if (name.empty())
                changedSlots_.remove(i);
            else
                changedSlots_.insert(i);
            itemNames_[i] = std::move(name);
        }
    }
    return {};
}

void ItemGridWidget::indicate_changed_slots() {
    for (auto i : changedSlots_)
        slots_[i]->indicate_new();
}

void ItemGridWidget::set_highlight_empty(bool highlight) {
    highlightEmpty_ = highlight;
}

void ItemGridWidget::clear_changed_slots() {
    changedSlots_.clear();
}

bool ItemGridWidget::slots_changed() {
    return changedSlots_.size() > 0;
}

HashSet<ItemDescriptor> ItemGridWidget::unique_item_state() {
    HashSet<ItemDescriptor> state;
    if (!bag_)
        return state;
    for (auto const& item : bag_->items()) {
        if (item)
            state.add(item->descriptor().singular());
    }
    return state;
}

std::expected<void, StarException> ItemGridWidget::set_backing_image_affinity(bool full,
                                                                              bool empty) {
    drawBackingImageWhenFull_ = full;
    drawBackingImageWhenEmpty_ = empty;
    for (auto const& slot : slots_)
        slot->set_backing_image_affinity(full, empty);
    return {};
}

std::expected<void, StarException> ItemGridWidget::show_durability(bool show) {
    showDurability_ = show;
    for (auto const& slot : slots_)
        slot->show_durability(show);
    return {};
}

RectI ItemGridWidget::get_scissor_rect() const {
    return RectI::with_size(screen_position() - scissorExtra_, size() + scissorExtra_);
}

std::expected<void, StarException> ItemGridWidget::render_impl() {
    return update_all_item_slots();
}

}  // namespace Star
