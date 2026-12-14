import std;
import star.format;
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
import star.random;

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
import star.widget_parsing;
import star.gui_reader;
import star.list_widget;
import star.image_widget;

namespace Star {

ListWidget::ListWidget(GuiContext& context)
    : Widget(context),
      reader_(context),
      selectedItem_(npos),
      fillDown_(false),
      columns_(1) {
    update_size_and_position_();
}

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

RectI ListWidget::relative_bound_rect() const {
    if (fillDown_)
        return RectI::with_size(relative_position() - Vec2I(0, size()[1]), size());
    else
        return RectI::with_size(relative_position(), size());
}

void ListWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = std::move(callback);
}

std::expected<bool, StarException> ListWidget::send_event(InputEvent const& event) {
    if (!visible)
        return false;
    ChildTraversal children(*this, true);
    while (auto child = children.next()) {
        auto handled = child->get().send_event(event);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        auto index = children.current_index();
        if (!index) {
            if (*handled)
                return true;
            continue;
        }
        if (*handled || (std::holds_alternative<MouseButtonDownEvent>(event) &&
                         child->get().in_member(*context().mouse_position(event)) &&
                         std::get<MouseButtonDownEvent>(event).mouseButton == MouseButton::Left)) {
            auto selected = set_selected(*index);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            return true;
        }
        auto hovered =
            set_hovered(*index, std::holds_alternative<MouseMoveEvent>(event) &&
                                    child->get().in_member(*context().mouse_position(event)));
        if (!hovered)
            return std::unexpected(std::move(hovered.error()));
    }
    return false;
}

std::expected<void, StarException> ListWidget::set_schema(Json const& schema) {
    auto cleared = clear();
    if (!cleared)
        return std::unexpected(std::move(cleared.error()));
    listTemplate_.reset();
    schema_ = schema;
    auto schemaError = [](StarException error) -> std::expected<void, StarException> {
        if (error.is<JsonException>())
            return std::unexpected(
                GuiException("Missing required value in map", ExceptionDiagnostic(error)));
        return std::unexpected(std::move(error));
    };
    for (auto entry : {std::pair{std::string_view("selectedBG"), std::ref(selectedBg_)},
                       std::pair{std::string_view("unselectedBG"), std::ref(unselectedBg_)},
                       std::pair{std::string_view("hoverBG"), std::ref(hoverBg_)},
                       std::pair{std::string_view("disabledBG"), std::ref(disabledBg_)}}) {
        auto value = schema.get_string(entry.first, "");
        if (!value)
            return schemaError(std::move(value.error()));
        entry.second.get() = std::move(*value);
    }
    if (disabledBg_.empty() && !unselectedBg_.empty()) {
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json("/interface.config:disabledButton");
        if (!json)
            return schemaError(std::move(json.error()));
        auto suffix = json->to_string();
        if (!suffix)
            return schemaError(std::move(suffix.error()));
        disabledBg_ = unselectedBg_ + *suffix;
    }
    auto spacingJson = json_detail::require_field(schema, "spacing");
    if (!spacingJson)
        return schemaError(std::move(spacingJson.error()));
    auto spacing = json_to_vec2i(spacingJson->get());
    if (!spacing)
        return schemaError(std::move(spacing.error()));
    auto sizeJson = json_detail::require_field(schema, "memberSize");
    if (!sizeJson)
        return schemaError(std::move(sizeJson.error()));
    auto size = json_to_vec2i(sizeJson->get());
    if (!size)
        return schemaError(std::move(size.error()));
    spacing_ = *spacing;
    memberSize = *size;
    update_size_and_position_();
    return {};
}

std::expected<std::shared_ptr<Widget>, StarException> ListWidget::add_item() {
    auto item = construct_widget();
    if (!item)
        return std::unexpected(std::move(item.error()));
    return add_item(std::move(*item));
}

std::expected<std::shared_ptr<Widget>, StarException> ListWidget::add_item(std::size_t at) {
    auto item = construct_widget();
    if (!item)
        return std::unexpected(std::move(item.error()));
    auto added = add_child_at(Star::to_string(context().root().random().next_u64()), *item, at);
    if (!added)
        return std::unexpected(std::move(added.error()));
    update_size_and_position_();
    if (selectedItem_ != npos && at <= selectedItem_) {
        auto selected = set_selected(selectedItem_ + 1);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
    }
    return item;
}

std::expected<std::shared_ptr<Widget>, StarException>
ListWidget::add_item(std::shared_ptr<Widget> item) {
    auto added = add_child(Star::to_string(context().root().random().next_u64()), item);
    if (!added)
        return std::unexpected(std::move(added.error()));
    update_size_and_position_();
    return item;
}

std::expected<std::shared_ptr<Widget>, StarException> ListWidget::construct_widget() {
    // Lists populated with existing widgets don't require a template.
    if (!listTemplate_) {
        auto value = json_detail::require_field(schema_, "listTemplate");
        if (!value)
            return std::unexpected(std::move(value.error()));
        listTemplate_ = *value;
    }
    auto item = std::make_shared<Widget>(context());
    auto constructed = reader_.construct(listTemplate_->get(), *item);
    if (!constructed)
        return std::unexpected(std::move(constructed.error()));
    item->set_size(memberSize);
    doScissor ? item->enable_scissoring() : item->disable_scissoring();
    return item;
}

void ListWidget::update_size_and_position_() {
    int rows =
        members.size() % columns_ ? members.size() / columns_ + 1 : members.size() / columns_;
    for (std::size_t i = 0; i < members.size(); i++) {
        Vec2I currentOffset;
        int col = i % columns_;
        int row = rows - (i / columns_) - 1;
        if (fillDown_)
            row -= rows;
        currentOffset =
            Vec2I((memberSize[0] + spacing_[0]) * col, (memberSize[1] + spacing_[1]) * row);
        if (!fillDown_)
            currentOffset[1] += spacing_[1];
        members[i]->set_position(currentOffset);
    }
    if (members.size()) {
        auto width = (memberSize[0] + spacing_[0]) * columns_;
        auto height = (memberSize[1] + spacing_[1]) * rows;
        set_size(Vec2I(width, height));
    } else {
        set_size(Vec2I());
    }
}

std::expected<void, StarException> ListWidget::set_background_(std::size_t pos,
                                                               String const& image) {
    auto item = item_at(pos);
    if (!item)
        return std::unexpected(GuiException("List item index out of range"));
    auto background = item->fetch_child<ImageWidget>("background");
    if (!background)
        return std::unexpected(std::move(background.error()));
    if (*background)
        return (*background)->set_image(image);
    return {};
}

std::expected<void, StarException> ListWidget::set_enabled(std::size_t pos, bool enabled) {
    if (pos != npos && pos < list_size()) {
        if (enabled) {
            disabledItems_.remove(pos);
            return set_background_(pos, pos == selectedItem_ ? selectedBg_ : unselectedBg_);
        }
        disabledItems_.add(pos);
        if (selectedItem_ == pos) {
            auto cleared = clear_selected();
            if (!cleared)
                return std::unexpected(std::move(cleared.error()));
        }
        return set_background_(pos, disabledBg_);
    }
    return {};
}

std::expected<void, StarException> ListWidget::set_hovered(std::size_t pos, bool hovered) {
    if (!hoverBg_.empty() && pos != selectedItem_ && pos < list_size() &&
        !disabledItems_.contains(pos))
        return set_background_(pos, hovered ? hoverBg_ : unselectedBg_);
    return {};
}

std::expected<void, StarException> ListWidget::set_selected(std::size_t pos) {
    if (pos != npos && pos >= list_size())
        return std::unexpected(GuiException("List selection index out of range"));
    if (selectedItem_ != npos && selectedItem_ < list_size()) {
        auto background = set_background_(selectedItem_, unselectedBg_);
        if (!background)
            return std::unexpected(std::move(background.error()));
    }
    if (!disabledItems_.contains(pos) && selectedItem_ != pos) {
        selectedItem_ = pos;
        if (callback_) {
            auto called = callback_(*this);
            if (!called)
                return std::unexpected(std::move(called.error()));
        }
    }
    if (selectedItem_ != npos)
        return set_background_(selectedItem_, selectedBg_);
    return {};
}

std::expected<void, StarException> ListWidget::clear_selected() {
    return set_selected(npos);
}

std::expected<void, StarException>
ListWidget::set_selected_widget(std::shared_ptr<Widget> selected) {
    auto offset = item_position(selected);
    if (offset == npos)
        return std::unexpected(GuiException("Attempted to select item not in list."));
    return set_selected(offset);
}

void ListWidget::register_member_callback(String const& name, WidgetCallbackFunc const& callback) {
    reader_.register_callback(name, callback);
}

void ListWidget::set_fill_down(bool fillDown) {
    fillDown_ = fillDown;
}

std::expected<void, StarException> ListWidget::set_columns(std::uint64_t columns) {
    if (!columns)
        return std::unexpected(GuiException("List column count must be positive"));
    columns_ = columns;
    return {};
}

std::expected<void, StarException> ListWidget::remove_item(std::size_t at) {
    if (at >= members.size())
        return std::unexpected(GuiException("List removal index out of range"));
    remove_child_at(at);
    if (selectedItem_ == at) {
        auto selected = set_selected(npos);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
    } else if (selectedItem_ != npos && selectedItem_ > at) {
        auto selected = set_selected(selectedItem_ - 1);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
    }
    update_size_and_position_();
    return {};
}

std::expected<void, StarException> ListWidget::remove_item(std::shared_ptr<Widget> item) {
    auto offset = item_position(item);
    if (offset == npos)
        return std::unexpected(GuiException("Attempted to remove item not in list."));
    return remove_item(offset);
}

std::expected<void, StarException> ListWidget::clear() {
    auto selected = set_selected(npos);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    remove_all_children();
    update_size_and_position_();
    return {};
}

std::size_t ListWidget::selected_item() const {
    return selectedItem_;
}

std::size_t ListWidget::item_position(std::shared_ptr<Widget> item) const {
    std::size_t offset = npos;
    for (std::size_t i = 0; i < members.size(); ++i) {
        if (members[i] == item) {
            offset = i;
            break;
        }
    }
    return offset;
}

std::shared_ptr<Widget> ListWidget::item_at(std::size_t n) const {
    if (n < members.size()) {
        return members[n];
    } else {
        return {};
    }
}

std::shared_ptr<Widget> ListWidget::selected_widget() const {
    return item_at(selectedItem_);
}

List<std::shared_ptr<Widget>> const& ListWidget::list() const {
    return members;
}

std::size_t ListWidget::list_size() const {
    return num_children();
}

}  // namespace Star
