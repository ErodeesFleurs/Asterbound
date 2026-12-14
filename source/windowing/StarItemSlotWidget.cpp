import std;
import star.json;
import star.json_extra;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.string;
import star.color;
import star.vector;
import star.casting;
import star.input_event;
import star.font;
import star.bi_map;
import star.text;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.format;
import star.game_types;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.strong_typedef;

import star.drawable;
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
import star.widget_parsing;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.durability_item;

import star.image_metadata_database;

import star.format;
namespace Star {

static String format_short_size(std::uint64_t n) {
    if (n < 10000)
        return Star::to_string(n);

    std::uint64_t divisor = 1000ull;
    char suffix = 'k';

    if (n >= 1000000000000000000ull) {
        divisor = 1000000000000000000ull;
        suffix = 'Q';
    } else if (n >= 1000000000000000ull) {
        divisor = 1000000000000000ull;
        suffix = 'q';
    } else if (n >= 1000000000000ull) {
        divisor = 1000000000000ull;
        suffix = 't';
    } else if (n >= 1000000000ull) {
        divisor = 1000000000ull;
        suffix = 'b';
    } else if (n >= 1000000ull) {
        divisor = 1000000ull;
        suffix = 'm';
    }

    std::uint64_t whole = n / divisor;
    if (whole >= 100ull)
        return Star::format("{}{:c}", whole, suffix);

    std::uint64_t remainder = n - (whole * divisor);
    std::uint64_t frac = (remainder / (divisor / 1000));

    if (frac == 0)
        return Star::format("{}{:c}", whole, suffix);
    else if (whole >= 10)
        return Star::format("{}.{}{:c}", whole, frac / 100, suffix);
    else
        return Star::format("{}.{:02d}{:c}", whole, frac / 10, suffix);
}

ItemSlotWidget::ItemSlotWidget(ConstructionKey, GuiContext& context,
                               std::shared_ptr<Item> const& item, String const& backingImage,
                               Animation&& newItemIndicator, Animation&& highlightAnimation)
    : Widget(context),
      item_(item),
      backingImage_(backingImage),
      newItemIndicator_(std::move(newItemIndicator)),
      highlightAnimation_(std::move(highlightAnimation)) {
    drawBackingImageWhenFull_ = false;
    drawBackingImageWhenEmpty_ = true;
    progress_ = 1;
    countFontMode_ = FontMode::Normal;
    showDurability_ = false;
    showCount_ = true;
    showRarity_ = true;
    showLinkIndicator_ = false;
    showSecondaryIcon_ = false;
    disable_scissoring();
}

std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
ItemSlotWidget::create(GuiContext& context, std::shared_ptr<Item> const& item,
                       String const& backingImage) {
    return Batch(context, backingImage).create(item);
}

std::expected<void, StarException> ItemSlotWidget::Batch::load_defaults_(Json const& config) {
    auto countJson = json_detail::require_field(config, "itemCountRightAnchor");
    if (!countJson)
        return std::unexpected(std::move(countJson.error()));
    auto count = json_to_vec2f(countJson->get());
    if (!count)
        return std::unexpected(std::move(count.error()));
    countPosition_ = TextPositioning(*count, HorizontalAnchor::RightAnchor);
    auto styleJson = json_detail::require_field(config, "itemSlotTextStyle");
    if (!styleJson)
        return std::unexpected(std::move(styleJson.error()));
    auto style = TextStyle::create(styleJson->get());
    if (!style)
        return std::unexpected(std::move(style.error()));
    textStyle_ = std::move(*style);
    auto areaJson = json_detail::require_field(config, "itemDraggableArea");
    if (!areaJson)
        return std::unexpected(std::move(areaJson.error()));
    auto area = json_to_recti(areaJson->get());
    if (!area)
        return std::unexpected(std::move(area.error()));
    itemDraggableArea_ = *area;
    auto offsetJson = json_detail::require_field(config, "itemIconDurabilityOffset");
    if (!offsetJson)
        return std::unexpected(std::move(offsetJson.error()));
    auto offset = json_to_vec2i(offsetJson->get());
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    durabilityOffset_ = *offset;
    Vec2I backingSize;
    if (!backingImage_.empty()) {
        auto metadata = context_.root().image_metadata_database();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto size = (*metadata)->image_size(backingImage_);
        if (!size)
            return std::unexpected(std::move(size.error()));
        backingSize = Vec2I(*size);
    }
    size_ = area->max().piecewise_max(backingSize);
    return {};
}

std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
ItemSlotWidget::Batch::create(std::shared_ptr<Item> const& item) {
    auto& root = context_.root();
    std::shared_ptr<Assets const> assets;
    Json config;
    if (!parser_) {
        auto source = root.assets();
        if (!source)
            return std::unexpected(std::move(source.error()));
        assets = std::move(*source);
        auto loaded = assets->json("/interface.config");
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        config = std::move(*loaded);
    }

    // Resolve in order, but draw an independent variant and clock for every slot.
    auto animation = [&](std::string_view key, Json& spec) -> std::expected<Animation, StarException> {
        if (!parser_) {
            auto value = config.get(key);
            if (!value)
                return std::unexpected(std::move(value.error()));
            spec = std::move(*value);
        }
        return Animation::create(root, spec);
    };
    auto indicator = animation("newItemAnimation", newItemAnimation_);
    if (!indicator)
        return std::unexpected(std::move(indicator.error()));
    auto highlight = animation("highlightAnimation", highlightAnimation_);
    if (!highlight)
        return std::unexpected(std::move(highlight.error()));

    if (!parser_) {
        if (auto loaded = load_defaults_(config); !loaded)
            return std::unexpected(std::move(loaded.error()));
        auto slotConfig = assets->json("/interface/itemSlot.config");
        if (!slotConfig)
            return std::unexpected(std::move(slotConfig.error()));
        auto children = slotConfig->get("config");
        if (!children)
            return std::unexpected(std::move(children.error()));
        children_ = std::move(*children);
        parser_.emplace(context_);
    }

    auto widget = std::make_shared<ItemSlotWidget>(ConstructionKey{}, context_, item, backingImage_,
                                                   std::move(*indicator), std::move(*highlight));
    widget->countPosition_ = countPosition_;
    widget->textStyle_ = textStyle_;
    widget->itemDraggableArea_ = itemDraggableArea_;
    widget->durabilityOffset_ = durabilityOffset_;
    widget->set_size(size_);
    auto parsed = parser_->construct(children_, *widget);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto bar = widget->require_child<ProgressWidget>("durabilityBar");
    if (!bar)
        return std::unexpected(std::move(bar.error()));
    widget->durabilityBar_ = std::move(*bar);
    auto hidden = widget->durabilityBar_->hide();
    if (!hidden)
        return std::unexpected(std::move(hidden.error()));
    return widget;
}

std::expected<void, StarException> ItemSlotWidget::update(float dt) {
    if (indicating_new()) {
        newItemIndicator_.update(dt);
        newItemIndicatorActive_ = !newItemIndicator_.is_complete();
    }
    if (highlightEnabled_)
        highlightAnimation_.update(dt);
    return Widget::update(dt);
}

std::expected<bool, StarException> ItemSlotWidget::send_event(InputEvent const& event) {
    if (visible) {
        if (std::holds_alternative<MouseButtonDownEvent>(event)) {
            auto const& mouseButton = std::get<MouseButtonDownEvent>(event);
            if (mouseButton.mouseButton == MouseButton::Left ||
                (rightClickCallback_ && mouseButton.mouseButton == MouseButton::Right) ||
                (middleClickCallback_ && mouseButton.mouseButton == MouseButton::Middle)) {
                Vec2I mousePos = *context().mouse_position(event);
                RectI itemArea = itemDraggableArea_.translated(screen_position());
                if (itemArea.contains(mousePos)) {
                    auto const& callback =
                        mouseButton.mouseButton == MouseButton::Right    ? rightClickCallback_
                        : mouseButton.mouseButton == MouseButton::Middle ? middleClickCallback_
                                                                         : callback_;
                    if (!callback)
                        return std::unexpected(GuiException("Item slot has no click callback"));
                    auto result = callback(*this);
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                    return true;
                }
            }
        }
    }

    return false;
}

void ItemSlotWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = std::move(callback);
}

void ItemSlotWidget::set_right_click_callback(WidgetCallbackFunc callback) {
    rightClickCallback_ = std::move(callback);
}

void ItemSlotWidget::set_middle_click_callback(WidgetCallbackFunc callback) {
    middleClickCallback_ = std::move(callback);
}

void ItemSlotWidget::set_item(std::shared_ptr<Item> const& item) {
    if (item_ != item)
        item_ = item;
}

std::shared_ptr<Item> ItemSlotWidget::item() const {
    return item_;
}

void ItemSlotWidget::set_progress(float progress) {
    progress_ = progress;
}

void ItemSlotWidget::set_backing_image_affinity(bool full, bool empty) {
    drawBackingImageWhenFull_ = full;
    drawBackingImageWhenEmpty_ = empty;
}

void ItemSlotWidget::set_count_position(TextPositioning textPositioning) {
    countPosition_ = textPositioning;
}

void ItemSlotWidget::set_count_font_mode(FontMode fontMode) {
    countFontMode_ = fontMode;
}

void ItemSlotWidget::show_durability(bool show) {
    showDurability_ = show;
}

void ItemSlotWidget::show_count(bool show) {
    showCount_ = show;
}

void ItemSlotWidget::show_rarity(bool showRarity) {
    showRarity_ = showRarity;
}

void ItemSlotWidget::show_link_indicator(bool showLinkIndicator) {
    showLinkIndicator_ = showLinkIndicator;
}

void ItemSlotWidget::show_secondary_icon(bool show) {
    showSecondaryIcon_ = show;
}

void ItemSlotWidget::indicate_new() {
    newItemIndicator_.reset();
    newItemIndicatorActive_ = true;
}

bool ItemSlotWidget::indicating_new() const noexcept {
    return item_ && newItemIndicatorActive_;
}

void ItemSlotWidget::set_highlight_enabled(bool highlight) {
    if (!highlightEnabled_ && highlight)
        highlightAnimation_.reset();
    highlightEnabled_ = highlight;
}

static std::expected<void, StarException> draw_rarity_border(GuiContext& context, Item const& item,
                                                          Vec2F position) {
    auto value = item.instance_value("rarityBorder");
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (value->is_type(Json::Type::String)) {
        auto custom = value->string_ref();
        if (!custom)
            return std::unexpected(std::move(custom.error()));
        auto const& name = custom->get();
        if (!name.empty()) {
            auto valid = name.size();
            if (!valid)
                return std::unexpected(std::move(valid.error()));
            constexpr std::string_view PREFIX = "/interface/inventory/itemborder";
            constexpr std::string_view SUFFIX = ".png";
            auto const& bytes = name.utf8();
            bool absolute = bytes.front() == '/';
            std::string path;
            path.reserve(bytes.size() + (absolute ? 0 : PREFIX.size() + SUFFIX.size()));
            if (!absolute)
                path.append(PREFIX);
            for (char byte : bytes)
                path.push_back(byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte);
            if (!absolute)
                path.append(SUFFIX);
            if (path.find_first_of(":?") != std::string::npos)
                return context.draw_interface_quad(AssetPath(std::string_view(path)), position);
            return context.draw_interface_quad(AssetPath(String(std::move(path)), {}, {}), position);
        }
    }

    // Invalid or empty presentation overrides fall back to the item's current rarity.
    static std::array const BORDERS{
        AssetPath("/interface/inventory/itembordercommon.png"),
        AssetPath("/interface/inventory/itemborderuncommon.png"),
        AssetPath("/interface/inventory/itemborderrare.png"),
        AssetPath("/interface/inventory/itemborderlegendary.png"),
        AssetPath("/interface/inventory/itemborderessential.png"),
    };
    static_assert(BORDERS.size() == RARITY_NAMES.size());
    auto index = static_cast<std::size_t>(item.rarity());
    if (index >= BORDERS.size())
        return std::unexpected(GuiException("Invalid item rarity"));
    return context.draw_interface_quad(BORDERS[index], position);
}

std::expected<void, StarException> ItemSlotWidget::render_impl() {
    auto drawCooldown = [&slot = *this]() -> std::expected<void, StarException> {
        int frame = static_cast<int>(std::roundf(slot.progress_ * 18));
        return slot.context().draw_interface_quad(AssetPath(String(
                                                      Star::format("/interface/cooldown.png:{}",
                                                                   frame))),
                                                  Vec2F(slot.screen_position()));
    };
    if (item_) {
        if (drawBackingImageWhenFull_ && !backingImage_.empty()) {
            auto result = context().draw_interface_quad(backingImage_, Vec2F(screen_position()));
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        auto icons = item_->icon_drawables();
        if (!icons)
            return std::unexpected(std::move(icons.error()));
        if (showSecondaryIcon_) {
            auto secondary = item_->secondary_drawables();
            if (!secondary)
                return std::unexpected(std::move(secondary.error()));
            if (*secondary)
                *icons = std::move(**secondary);
        }
        if (showRarity_) {
            auto drawn = draw_rarity_border(context(), *item_, Vec2F(screen_position()));
            if (!drawn)
                return std::unexpected(std::move(drawn.error()));
        }
        if (showLinkIndicator_) {
            auto result =
                context().draw_interface_quad("/interface/inventory/itemlinkindicator.png",
                                              Vec2F(screen_position() - Vec2I(1, 1)));
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        for (auto const& icon : *icons) {
            auto result =
                context().draw_interface_drawable(icon, Vec2F(screen_position() + size() / 2));
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        if (indicating_new()) {
            auto drawable = newItemIndicator_.drawable(1.0f);
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            auto result =
                context().draw_interface_drawable(*drawable, Vec2F(screen_position() + size() / 2),
                                                  Color::PALETTE_WHITE.to_rgba());
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        if (showDurability_) {
            bool visible = false;
            if (auto item = as<DurabilityItem>(item_)) {
                auto amount = item->durability_status();
                if (!amount)
                    return std::unexpected(std::move(amount.error()));
                durabilityBar_->set_current_progress_level(*amount);
                visible = *amount < 1;
            }
            auto result = durabilityBar_->set_visibility(visible);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        auto cooldown = drawCooldown();
        if (!cooldown)
            return std::unexpected(std::move(cooldown.error()));
        if (item_->count() > 1 && showCount_) {
            auto style = context().set_text_style(textStyle_);
            if (!style)
                return std::unexpected(std::move(style.error()));
            auto mode = context().set_font_mode(countFontMode_);
            if (!mode)
                return std::unexpected(std::move(mode.error()));
            auto text = context().render_interface_text(format_short_size(item_->count()),
                                                        countPosition_.translated(
                                                            Vec2F(screen_position())));
            auto cleared = context().clear_text_style();
            if (!text)
                return std::unexpected(std::move(text.error()));
            if (!cleared)
                return std::unexpected(std::move(cleared.error()));
        }
    } else if (drawBackingImageWhenEmpty_ && !backingImage_.empty()) {
        auto result = context().draw_interface_quad(backingImage_, Vec2F(screen_position()));
        if (!result)
            return std::unexpected(std::move(result.error()));
        auto cooldown = drawCooldown();
        if (!cooldown)
            return std::unexpected(std::move(cooldown.error()));
    }
    if (highlightEnabled_) {
        auto drawable = highlightAnimation_.drawable(1.0f);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        auto result =
            context().draw_interface_drawable(*drawable, Vec2F(screen_position() + size() / 2),
                                              Color::PALETTE_WHITE.to_rgba());
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    if (!item_)
        return durabilityBar_->hide();
    return {};
}

}  // namespace Star
