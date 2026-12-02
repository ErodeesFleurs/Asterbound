import std;
import star.format;
import star.memory;
import star.json;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.string;
import star.text;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.lexical_cast;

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
import star.button_group;
import star.tab_set;
import star.button_widget;
import star.stack_widget;
import star.layout;
import star.flow_layout;
import star.widget_parsing;
import star.gui_reader;

import star.image_metadata_database;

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
    for (auto image :
         {std::cref(config.tabButtonBaseImage), std::cref(config.tabButtonHoverImage),
          std::cref(config.tabButtonPressedImage), std::cref(config.tabButtonBaseImageSelected),
          std::cref(config.tabButtonHoverImageSelected),
          std::cref(config.tabButtonPressedImageSelected)}) {
        auto size = (*metadata)->image_size(image.get());
        if (!size)
            return std::unexpected(std::move(size.error()));
        tabs->tabHeight_ = std::max<int>(tabs->tabHeight_, size->y());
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
    tabs->mark_as_container();
    return tabs;
}

void TabSetWidget::set_size(Vec2I const& size) {
    auto tabHeight = tabHeight_;
    Widget::set_size(Vec2I(size.x(), std::max<int>(size.y(), tabHeight)));
    tabBar_->set_size({size.x(), tabHeight});
    tabBar_->set_position({0, size.y() - tabHeight});
    stack_->set_size({size.x(), size.y() - tabHeight});
}

std::expected<void, StarException> TabSetWidget::add_tab(String const& widgetName,
                                                         std::shared_ptr<Widget> widget,
                                                         String const& title) {
    auto created = ButtonWidget::create(context());
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto button = *created;
    auto images =
        button->set_images(tabSetConfig_.tabButtonBaseImage, tabSetConfig_.tabButtonHoverImage,
                           tabSetConfig_.tabButtonPressedImage);
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto checked = button->set_checked_images(tabSetConfig_.tabButtonBaseImageSelected,
                                              tabSetConfig_.tabButtonHoverImageSelected,
                                              tabSetConfig_.tabButtonPressedImageSelected);
    if (!checked)
        return std::unexpected(std::move(checked.error()));
    button->set_checkable(true);
    button->set_text(title);
    button->set_text_offset(tabSetConfig_.tabButtonTextOffset);
    button->set_pressed_offset(tabSetConfig_.tabButtonPressedOffset);
    auto page = tabBar_->num_children();
    button->set_callback([owner = std::weak_ptr<TabSetWidget>(as<TabSetWidget>(shared_from_this())),
                          page](Widget&) -> std::expected<void, StarException> {
        auto tabs = owner.lock();
        if (!tabs)
            return std::unexpected(GuiException("Tab set callback target no longer exists"));
        return tabs->tab_select(page);
    });
    auto addedButton = tabBar_->add_child(Star::to_string(page), button);
    if (!addedButton)
        return std::unexpected(std::move(addedButton.error()));
    auto addedPage = stack_->add_child(widgetName, widget);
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
