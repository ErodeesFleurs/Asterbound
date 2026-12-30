import std;
import star.format;
import star.memory;
import star.list;
import star.vector;
import star.rect;
import star.string;
import star.casting;
import star.asset_path;
import star.content_runtime;
import star.image_metadata_database;
import star.asset_texture_group;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.stack_widget;
import star.layout;
import star.flow_layout;
import star.tab_set;

namespace Star {

struct TabSetWidget::TabBar final : FlowLayout {
    using FlowLayout::FlowLayout;

    std::expected<void, StarException> update(float dt) override {
        // TabSet fits the rows after all children, including the pages, have updated.
        return Widget::update(dt);
    }

    bool changed() const {
        if (childPositionChanged || size() != extent || members.size() != sizes.size())
            return true;
        for (std::size_t i = 0; i < sizes.size(); ++i)
            if (members[i]->size() != sizes[i])
                return true;
        return false;
    }

    std::vector<Vec2I> sizes;
    Vec2I extent{};
};

TabSetWidget::TabSetWidget(ConstructionKey, GuiContext& context, TabSetConfig config)
    : Widget(context),
      tabSetConfig_(std::move(config)) {}

std::expected<std::shared_ptr<TabSetWidget>, StarException>
TabSetWidget::create(GuiContext& context, TabSetConfig config) {
    auto metadata = context.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    // Reserve one row before the parser adds any buttons. Several states usually
    // share the same path, including the default pressed and selected states.
    std::array const images{std::cref(config.normal.base),    std::cref(config.normal.hover),
                            std::cref(config.normal.pressed), std::cref(config.selected.base),
                            std::cref(config.selected.hover), std::cref(config.selected.pressed)};
    int height{};
    for (auto image = images.begin(); image != images.end(); ++image) {
        if (std::any_of(images.begin(), image,
                        [&](auto path) { return path.get() == image->get(); }))
            continue;
        auto size = (*metadata)->image_size(image->get());
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (!std::in_range<int>(size->y()))
            return std::unexpected(GuiException("Tab image height out of range"));
        height = std::max(height, static_cast<int>(size->y()));
    }
    auto tabs = std::make_shared<TabSetWidget>(ConstructionKey{}, context, std::move(config));
    tabs->tabBar_ = std::make_shared<TabBar>(context);
    tabs->tabBar_->set_spacing(tabs->tabSetConfig_.spacing);
    tabs->tabBar_->set_fit_height(true);
    if (auto bar = tabs->Widget::add_child("tabBar", tabs->tabBar_); !bar)
        return std::unexpected(std::move(bar.error()));
    tabs->stack_ = std::make_shared<StackWidget>(context);
    if (auto stack = tabs->add_child("tabs", tabs->stack_); !stack)
        return std::unexpected(std::move(stack.error()));
    tabs->tabBar_->set_size({0, height});
    tabs->fit_rows_();
    tabs->mark_as_container();
    return tabs;
}

void TabSetWidget::set_size(Vec2I const& size) {
    requestedSize_ = size;
    tabBar_->set_size({size.x(), tabBar_->size().y()});
    fit_rows_();
}

void TabSetWidget::fit_rows_() {
    auto const height = tabBar_->size().y();
    auto const width = requestedSize_.x();
    auto const totalHeight = std::max(requestedSize_.y(), height);
    auto const pageHeight = totalHeight - height;
    Widget::set_size({width, totalHeight});
    tabBar_->set_position_if_changed({0, pageHeight});
    stack_->set_size({width, pageHeight});
}

std::expected<void, StarException> TabSetWidget::refresh_buttons_() {
    auto const count = tab_count();
    if (!count)
        return {};
    auto textures = context().asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto const revision = textures->get().revision();
    if (imageRevision_ == revision)
        return {};

    // Refresh even clipped buttons before FlowLayout reads their dimensions.
    // Commit the revision only when all buttons succeeded so a repair can retry.
    for (std::size_t i = 0; i < count; ++i) {
        auto button = tabBar_->get_child_num<ButtonWidget>(i);
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (*button) {
            if (auto refreshed = (*button)->refresh_images_(false); !refreshed)
                return refreshed;
        }
    }
    imageRevision_ = revision;
    return {};
}

std::expected<void, StarException> TabSetWidget::layout_() {
    if (!tabBar_->changed())
        return {};
    if (auto positioned = tabBar_->update_layout(); !positioned)
        return positioned;
    tabBar_->sizes.clear();
    tabBar_->sizes.reserve(tabBar_->members.size());
    for (auto const& child : tabBar_->members)
        tabBar_->sizes.push_back(child->size());
    tabBar_->extent = tabBar_->size();
    tabBar_->childPositionChanged = false;
    fit_rows_();
    return {};
}

std::expected<void, StarException> TabSetWidget::update(float dt) {
    if (auto refreshed = refresh_buttons_(); !refreshed)
        return refreshed;
    if (auto updated = Widget::update(dt); !updated)
        return updated;
    return layout_();
}

std::expected<bool, StarException> TabSetWidget::setup_draw_region(RectI const& region) {
    // A reload may arrive between update and render, even growing into the clip.
    if (auto refreshed = refresh_buttons_(); !refreshed)
        return std::unexpected(std::move(refreshed.error()));
    if (auto positioned = layout_(); !positioned)
        return std::unexpected(std::move(positioned.error()));
    return Widget::setup_draw_region(region);
}

std::expected<void, StarException> TabSetWidget::add_tab(String const& widgetName,
                                                         std::shared_ptr<Widget> widget,
                                                         String const& title,
                                                         ButtonWidget::Defaults& defaults) {
    auto created = ButtonWidget::create(context(), defaults);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto button = std::move(*created);
    // Copy only image state, never the first button's explicit size or input state.
    auto reuse = [&] {
        if (entries_.empty())
            return false;
        auto first = entries_.front().button.lock();
        if (!first || !first->imageRevision_)
            return false;
        auto textures = context().asset_texture_group();
        if (!textures || textures->get().revision() != first->imageRevision_)
            return false;
        auto matches = [](auto const& paths, auto const& style, bool automatic) {
            return automatic && paths.base == style.base && paths.hover == style.hover &&
                   paths.pressed == style.pressed && style.disabled.empty();
        };
        if (!matches(first->images_, tabSetConfig_.normal, first->autoDisabled_) ||
            !matches(first->checkedImages_, tabSetConfig_.selected, first->autoDisabledChecked_))
            return false;
        button->images_ = first->images_;
        button->checkedImages_ = first->checkedImages_;
        button->images_.script = tabSetConfig_.normal.script;
        button->checkedImages_.script = tabSetConfig_.selected.script;
        button->autoDisabled_ = button->autoDisabledChecked_ = true;
        button->buttonBoundSize_ = first->buttonBoundSize_;
        button->imageRevision_ = first->imageRevision_;
        button->Widget::set_size(Vec2I(button->buttonBoundSize_));
        return true;
    };
    if (!reuse()) {
        if (auto images =
                button->set_images(tabSetConfig_.normal, tabSetConfig_.selected, defaults);
            !images)
            return images;
    }
    button->set_checkable(true);
    button->set_text(title);
    button->set_text_offset(tabSetConfig_.textOffset);
    if (tabSetConfig_.pressedOffset)
        button->set_pressed_offset(*tabSetConfig_.pressedOffset);
    auto page = tabBar_->num_children();
    if (!page)
        imageRevision_ = button->imageRevision_;
    button->set_callback([owner = std::weak_ptr<TabSetWidget>(as<TabSetWidget>(shared_from_this())),
                          page](Widget& source) -> std::expected<void, StarException> {
        auto tabs = owner.lock();
        if (!tabs)
            return std::unexpected(GuiException("Tab set callback target no longer exists"));
        if (page >= tabs->tab_count() || tabs->tabBar_->members[page].get() != &source)
            return std::unexpected(GuiException("Detached tab button"));
        return tabs->tab_select(page);
    });
    if (page != entries_.size() || stack_->num_children() != page || widget->parent())
        return std::unexpected(GuiException("Invalid tab attachment"));
    Entry entry{button, widget};
    if (auto addedButton = tabBar_->add_child(Star::to_string(page), std::move(button));
        !addedButton)
        return addedButton;
    auto addedPage = stack_->add_child(widgetName, std::move(widget));
    if (!addedPage) {
        tabBar_->remove_child_at(page);
        return std::unexpected(std::move(addedPage.error()));
    }
    entries_.push_back(std::move(entry));
    if (!lastSelected_)
        return tab_select(0);
    return {};
}

std::size_t TabSetWidget::tab_count() const {
    return tabBar_->num_children();
}

bool TabSetWidget::paired_(std::size_t page) const {
    if (entries_.size() != tab_count() || entries_.size() != stack_->num_children() ||
        !tabBar_->parentWidget || &tabBar_->parentWidget->get() != this || !stack_->parentWidget ||
        &stack_->parentWidget->get() != this)
        return false;
    auto matches = [](auto const& expected, auto const& actual) {
        return !expected.owner_before(actual) && !actual.owner_before(expected);
    };
    auto valid = [&](std::size_t i) {
        return matches(entries_[i].button, tabBar_->members[i]) &&
               matches(entries_[i].page, stack_->members[i]) &&
               as_ref<ButtonWidget>(*tabBar_->members[i]);
    };
    // Reselecting only touches the active pair. Cross-page changes repair all checked states.
    if (lastSelected_ == page)
        return valid(page);
    for (std::size_t i = 0; i < entries_.size(); ++i)
        if (!valid(i))
            return false;
    return true;
}

std::expected<void, StarException> TabSetWidget::tab_select(std::size_t page) {
    if (page >= entries_.size())
        return std::unexpected(GuiException("Tab index out of range"));
    if (!paired_(page))
        return std::unexpected(GuiException("Tab buttons and pages no longer match"));
    auto owner = shared_from_this();
    if (auto shown = stack_->show_page(page); !shown)
        return shown;
    if (!paired_(page))
        return std::unexpected(GuiException("Tab structure changed during selection"));
    // Button release toggles even the active tab. Restore it without notifying again.
    if (lastSelected_ == page) {
        static_cast<ButtonWidget&>(*tabBar_->members[page]).set_checked(true);
        return {};
    }
    lastSelected_ = page;
    for (std::size_t i = 0; i < entries_.size(); ++i)
        static_cast<ButtonWidget&>(*tabBar_->members[i]).set_checked(i == page);
    if (callback_) {
        auto callback = callback_;
        return (*callback)(*this);
    }
    return {};
}

std::size_t TabSetWidget::selected_tab() const {
    return lastSelected_.value_or(npos);
}

void TabSetWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = callback ? std::make_shared<WidgetCallbackFunc>(std::move(callback)) : nullptr;
}

}  // namespace Star
