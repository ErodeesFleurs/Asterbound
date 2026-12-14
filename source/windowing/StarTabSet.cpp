import std;
import star.format;
import star.memory;
import star.vector;
import star.rect;
import star.string;
import star.casting;
import star.asset_path;
import star.root;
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

TabSetWidget::TabSetWidget(GuiContext& context, TabSetConfig const& config)
    : Widget(context),
      tabSetConfig_(config) {}

std::expected<std::shared_ptr<TabSetWidget>, StarException>
TabSetWidget::create(GuiContext& context, TabSetConfig const& config) {
    auto tabs = std::shared_ptr<TabSetWidget>(new TabSetWidget(context, config));
    auto metadata = context.root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    // Reserve one row before the parser adds any buttons. Several states usually
    // share the same path, including the default pressed and selected states.
    std::array const images{
        std::cref(config.tabButtonBaseImage), std::cref(config.tabButtonHoverImage),
        std::cref(config.tabButtonPressedImage), std::cref(config.tabButtonBaseImageSelected),
        std::cref(config.tabButtonHoverImageSelected),
        std::cref(config.tabButtonPressedImageSelected)};
    int height{};
    for (auto image = images.begin(); image != images.end(); ++image) {
        if (std::any_of(images.begin(), image, [&](auto path) { return path.get() == image->get(); }))
            continue;
        auto size = (*metadata)->image_size(image->get());
        if (!size)
            return std::unexpected(std::move(size.error()));
        height = std::max<int>(height, size->y());
    }
    tabs->tabBar_ = std::make_shared<FlowLayout>(context);
    tabs->tabBar_->set_spacing(config.tabButtonSpacing);
    auto bar = tabs->Widget::add_child("tabBar", tabs->tabBar_);
    if (!bar)
        return std::unexpected(std::move(bar.error()));
    tabs->stack_ = std::make_shared<StackWidget>(context);
    auto stack = tabs->add_child("tabs", tabs->stack_);
    if (!stack)
        return std::unexpected(std::move(stack.error()));
    tabs->set_bar_height_(height);
    tabs->mark_as_container();
    return tabs;
}

void TabSetWidget::set_size(Vec2I const& size) {
    if (size.x() != requestedSize_.x())
        layoutPending_ = true;
    requestedSize_ = size;
    set_bar_height_(tabBar_->size().y());
}

void TabSetWidget::set_bar_height_(int height) {
    auto const width = requestedSize_.x();
    auto const totalHeight = std::max(requestedSize_.y(), height);
    auto const pageHeight = totalHeight - height;
    Widget::set_size({width, totalHeight});
    tabBar_->set_size({width, height});
    tabBar_->set_position({0, pageHeight});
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
    layoutPending_ = true;
    return {};
}

std::expected<void, StarException> TabSetWidget::fit_rows_() {
    // A changed height moves the top edge in local coordinates. Reposition
    // without ticking the children a second time, only when that edge moved.
    auto const height = tabBar_->occupied_height();
    if (tab_count() && height != tabBar_->size().y()) {
        set_bar_height_(height);
        if (auto positioned = tabBar_->update_layout(); !positioned)
            return positioned;
    }
    layoutPending_ = false;
    return {};
}

std::expected<void, StarException> TabSetWidget::update(float dt) {
    if (auto refreshed = refresh_buttons_(); !refreshed)
        return refreshed;
    if (auto updated = Widget::update(dt); !updated)
        return updated;
    return fit_rows_();
}

std::expected<bool, StarException> TabSetWidget::setup_draw_region(RectI const& region) {
    // A reload may arrive between update and render, even growing into the clip.
    if (auto refreshed = refresh_buttons_(); !refreshed)
        return std::unexpected(std::move(refreshed.error()));
    if (layoutPending_) {
        if (auto positioned = tabBar_->update_layout(); !positioned)
            return std::unexpected(std::move(positioned.error()));
        if (auto fitted = fit_rows_(); !fitted)
            return std::unexpected(std::move(fitted.error()));
    }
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
    auto images = button->set_images(
        {tabSetConfig_.tabButtonBaseImage, tabSetConfig_.tabButtonHoverImage,
         tabSetConfig_.tabButtonPressedImage, {}},
        {tabSetConfig_.tabButtonBaseImageSelected, tabSetConfig_.tabButtonHoverImageSelected,
         tabSetConfig_.tabButtonPressedImageSelected, {}},
        defaults);
    if (!images)
        return std::unexpected(std::move(images.error()));
    button->set_checkable(true);
    button->set_text(title);
    button->set_text_offset(tabSetConfig_.tabButtonTextOffset);
    button->set_pressed_offset(tabSetConfig_.tabButtonPressedOffset);
    auto page = tabBar_->num_children();
    if (!page)
        imageRevision_ = button->imageRevision_;
    button->set_callback([owner = std::weak_ptr<TabSetWidget>(as<TabSetWidget>(shared_from_this())),
                          page](Widget&) -> std::expected<void, StarException> {
        auto tabs = owner.lock();
        if (!tabs)
            return std::unexpected(GuiException("Tab set callback target no longer exists"));
        return tabs->tab_select(page);
    });
    auto addedButton = tabBar_->add_child(Star::to_string(page), std::move(button));
    if (!addedButton)
        return std::unexpected(std::move(addedButton.error()));
    layoutPending_ = true;
    auto addedPage = stack_->add_child(widgetName, std::move(widget));
    if (!addedPage)
        return std::unexpected(std::move(addedPage.error()));
    if (!lastSelected_)
        return tab_select(0);
    return {};
}

std::size_t TabSetWidget::tab_count() const {
    return tabBar_->num_children();
}

std::expected<void, StarException> TabSetWidget::tab_select(std::size_t page) {
    if (page >= tab_count())
        return std::unexpected(GuiException("Tab index out of range"));
    if (lastSelected_ != page) {
        auto shown = stack_->show_page(page);
        if (!shown)
            return std::unexpected(std::move(shown.error()));
        lastSelected_ = page;
        for (std::size_t i = 0; i < tabBar_->num_children(); ++i) {
            auto button = tabBar_->get_child_num<ButtonWidget>(i);
            if (!button)
                return std::unexpected(std::move(button.error()));
            (*button)->set_checked(i == page);
        }
        if (callback_)
            return callback_(*this);
    } else {
        auto button = tabBar_->get_child_num<ButtonWidget>(page);
        if (!button)
            return std::unexpected(std::move(button.error()));
        (*button)->set_checked(true);
    }
    return {};
}

std::size_t TabSetWidget::selected_tab() const {
    return lastSelected_.value_or(npos);
}

void TabSetWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = std::move(callback);
}

}  // namespace Star
