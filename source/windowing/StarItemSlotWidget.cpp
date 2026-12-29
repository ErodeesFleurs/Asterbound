import std;
import star.json;
import star.json_schema;
import star.json_codec;
import star.json_extra;
import star.list;
import star.rect;
import star.math_common;
import star.asset_path;
import star.string;
import star.color;
import star.font;
import star.vector;
import star.matrix3;
import star.casting;
import star.input_event;
import star.text;
import star.game_types;
import star.drawable;
import star.assets;
import star.content_runtime;
import star.anchor_types;
import star.text_painter;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.widget_parsing;
import star.item;
import star.durability_item;

import star.image_metadata_database;

import star.format;
namespace Star {

static String format_short_size(std::uint64_t n) {
    if (n < 10000)
        return Star::to_string(n);

    constexpr std::string_view SUFFIXES{"kmbtqQ"};
    std::uint64_t divisor{1000};
    std::size_t unit{};
    while (unit + 1 < SUFFIXES.size() && n >= divisor * 1000) {
        divisor *= 1000;
        ++unit;
    }
    char const suffix = SUFFIXES[unit];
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
                               std::shared_ptr<Item> const& item,
                               std::shared_ptr<AssetPath const> backingImage,
                               Animation&& newItemIndicator, Animation&& highlightAnimation)
    : Widget(context),
      item_(item),
      backingImage_(std::move(backingImage)),
      newItemIndicator_(std::move(newItemIndicator)),
      highlightAnimation_(std::move(highlightAnimation)) {
    disable_scissoring();
}

std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
ItemSlotWidget::create(GuiContext& context, std::shared_ptr<Item> const& item,
                       String const& backingImage) {
    return Batch(context, backingImage).create(item);
}

std::expected<void, StarException> ItemSlotWidget::Batch::load_defaults_(Json const& config) {
    using json_fields::read_required;
    static constexpr auto STYLE =
        json_read_schema(read_required("itemCountRightAnchor", &Batch::countPosition_,
                                       [](Json const& value) {
                                           return json_decode<Vec2F>(value).transform(
                                               [](Vec2F pos) {
                                                   return TextPositioning(pos, HorizontalAnchor::
                                                                                   RightAnchor);
                                               });
                                       }),
                         read_required("itemSlotTextStyle", &Batch::textStyle_,
                                       [](Json const& value) {
                                           return TextStyle::create(value).transform(
                                               [](TextStyle style) {
                                                   style.shadow =
                                                       font_mode_to_color(FontMode::Normal)
                                                           .to_rgba();
                                                   return style;
                                               });
                                       }),
                         read_required("itemDraggableArea", &Batch::itemDraggableArea_),
                         read_required("itemIconDurabilityOffset", &Batch::durabilityOffset_));
    if (auto read = STYLE.read_into(config, *this); !read)
        return read;
    Vec2I backingSize;
    if (!backingImage_.empty()) {
        auto metadata = context_.content().get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto size = (*metadata)->image_size(backingImage_);
        if (!size)
            return std::unexpected(std::move(size.error()));
        backingSize = Vec2I(*size);
        backingPath_ = std::make_shared<AssetPath const>(backingImage_);
    }
    size_ = itemDraggableArea_.max().piecewise_max(backingSize);
    return {};
}

std::expected<std::shared_ptr<ItemSlotWidget>, StarException>
ItemSlotWidget::Batch::create(std::shared_ptr<Item> const& item) {
    auto binding = context_.content().pin();
    std::shared_ptr<Assets const> assets;
    Json config;
    if (!parser_) {
        auto source = binding.snapshot().get<Assets>();
        if (!source)
            return std::unexpected(std::move(source.error()));
        assets = std::move(*source);
        auto loaded = assets->json("/interface.config");
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        config = std::move(*loaded);
    }

    // Resolve in order, but draw an independent variant and clock for every slot.
    auto animation = [&](std::string_view key,
                         Json& spec) -> std::expected<Animation, StarException> {
        if (!parser_) {
            auto value = config.get(key);
            if (!value)
                return std::unexpected(std::move(value.error()));
            spec = std::move(*value);
        }
        return Animation::create(context_.root(), spec);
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

    auto widget = std::make_shared<ItemSlotWidget>(ConstructionKey{}, context_, item, backingPath_,
                                                   std::move(*indicator), std::move(*highlight));
    widget->countPosition_ = countPosition_;
    widget->textStyle_ = textStyle_;
    widget->itemDraggableArea_ = itemDraggableArea_;
    widget->durabilityOffset_ = durabilityOffset_;
    widget->set_size(size_);
    if (auto parsed = parser_->construct(children_, *widget); !parsed)
        return std::unexpected(std::move(parsed.error()));
    auto bar = widget->require_child<ProgressWidget>("durabilityBar");
    if (!bar)
        return std::unexpected(std::move(bar.error()));
    widget->durabilityBar_ = std::move(*bar);
    if (auto hidden = widget->durabilityBar_->hide(); !hidden)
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
                auto mouse = context().mouse_position(event);
                if (mouse && itemDraggableArea_.translated(screen_position()).contains(*mouse)) {
                    auto const& callback =
                        mouseButton.mouseButton == MouseButton::Right    ? rightClickCallback_
                        : mouseButton.mouseButton == MouseButton::Middle ? middleClickCallback_
                                                                         : callback_;
                    if (!callback)
                        return std::unexpected(GuiException("Item slot has no click callback"));
                    if (auto result = callback(*this); !result)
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
    if (is_finite(progress))
        cooldownFrame_ =
            static_cast<std::uint8_t>(std::round(std::clamp(progress, 0.0f, 1.0f) * 18));
}

void ItemSlotWidget::set_backing_image_affinity(bool full, bool empty) {
    drawBackingImageWhenFull_ = full;
    drawBackingImageWhenEmpty_ = empty;
}

void ItemSlotWidget::set_count_position(TextPositioning textPositioning) {
    countPosition_ = textPositioning;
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
    if (highlightEnabled_ == highlight)
        return;
    highlightEnabled_ = highlight;
    if (highlight)
        highlightAnimation_.reset();
}

static AssetPath const& cooldown_frame(std::uint8_t frame) {
    static auto const frames = [] {
        std::array<AssetPath, 19> frames;
        for (std::size_t i = 0; i < frames.size(); ++i)
            frames[i] = AssetPath(String(Star::format("/interface/cooldown.png:{}", i)));
        return frames;
    }();
    return frames[frame];
}

std::expected<bool, StarException> ItemSlotWidget::skip_empty_(RectI const& region) {
    if (!visible)
        return true;
    if (item_ || highlightEnabled_ || doScissor || durabilityBar_->visibility() ||
        members.size() != 1 || members.front() != durabilityBar_)
        return false;
    if (backingImage_ && drawBackingImageWhenEmpty_) {
        auto const origin = screen_position();
        if (region.contains(origin))
            return false;
        // Neither the draggable area nor the slot's original size bounds modded
        // or reloaded art. Both quads grow from the lower-left corner.
        if (origin.x() <= region.max().x() && origin.y() <= region.max().y()) {
            for (auto const& path :
                 {std::cref(*backingImage_), std::cref(cooldown_frame(cooldownFrame_))}) {
                auto size = context().texture_size(path.get());
                if (!size)
                    return std::unexpected(std::move(size.error()));
                if (RectF(region)
                        .padded(1.0f / context().interface_scale())
                        .intersects(RectF::with_size(Vec2F(origin), Vec2F(*size))))
                    return false;
            }
        }
    }
    drawingArea = region;
    return true;
}

template <typename Draw>
static std::expected<void, StarException> draw_rarity_border(Item const& item, Vec2F position,
                                                             Draw const& draw) {
    static std::array const borders{
        AssetPath("/interface/inventory/itembordercommon.png"),
        AssetPath("/interface/inventory/itemborderuncommon.png"),
        AssetPath("/interface/inventory/itemborderrare.png"),
        AssetPath("/interface/inventory/itemborderlegendary.png"),
        AssetPath("/interface/inventory/itemborderessential.png"),
    };
    static_assert(borders.size() == RARITY_NAMES.size());
    auto value = item.instance_value("rarityBorder");
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (value->is_type(Json::Type::String)) {
        auto custom = value->string_ref();
        if (!custom)
            return std::unexpected(std::move(custom.error()));
        auto const& name = custom->get();
        if (!name.empty()) {
            if (auto valid = name.size(); !valid)
                return std::unexpected(std::move(valid.error()));
            constexpr std::string_view PREFIX = "/interface/inventory/itemborder";
            constexpr std::string_view SUFFIX = ".png";
            auto const& bytes = name.utf8();
            bool absolute = bytes.front() == '/';
            if (!absolute) {
                constexpr std::array<std::string_view, 5> NAMES{"common", "uncommon", "rare",
                                                                "legendary", "essential"};
                for (std::size_t i = 0; i < NAMES.size(); ++i)
                    if (std::ranges::equal(bytes, NAMES[i], {}, [](char c) {
                            return char(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
                        }))
                        return draw(borders[i], position);
            }
            std::string path;
            path.reserve(bytes.size() + (absolute ? 0 : PREFIX.size() + SUFFIX.size()));
            if (!absolute)
                path.append(PREFIX);
            for (char byte : bytes)
                path.push_back(byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte);
            if (!absolute)
                path.append(SUFFIX);
            if (path.find_first_of(":?") != std::string::npos)
                return draw(AssetPath(std::string_view(path)), position);
            return draw(AssetPath(String(std::move(path)), {}, {}), position);
        }
    }

    auto index = static_cast<std::size_t>(item.rarity());
    if (index >= borders.size())
        return std::unexpected(GuiException("Invalid item rarity"));
    return draw(borders[index], position);
}

std::expected<void, StarException> ItemSlotWidget::update_durability_() {
    bool show{};
    if (item_ && showDurability_) {
        if (auto durable = as_ref<DurabilityItem>(*item_)) {
            auto amount = durable->get().durability_status();
            if (!amount)
                return std::unexpected(std::move(amount.error()));
            show = is_finite(*amount) && *amount < 1;
            if (show)
                durabilityBar_->set_current_progress_level(std::max(0.0f, *amount));
        }
    }
    if (durabilityBar_->visibility() != show)
        return durabilityBar_->set_visibility(show);
    return {};
}

std::expected<void, StarException> ItemSlotWidget::draw_count_(Vec2F position) {
    auto const count = item_->count();
    if (count <= 1)
        return {};
    auto& gui = context();
    if (auto style = gui.set_text_style(textStyle_); !style)
        return std::unexpected(std::move(style.error()));
    auto text =
        gui.render_interface_text(format_short_size(count), countPosition_.translated(position));
    auto cleared = gui.clear_text_style();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return cleared;
}

std::expected<void, StarException> ItemSlotWidget::render_impl() {
    auto& gui = context();
    bool const backing =
        backingImage_ && (item_ ? drawBackingImageWhenFull_ : drawBackingImageWhenEmpty_);
    if (!item_ && !backing && !highlightEnabled_)
        return update_durability_();

    auto const origin = screen_position();
    Vec2F const position(origin);
    Vec2F const center(origin + size() / 2);
    // Slots normally disable their own scissor. Test actual art rather than
    // dropping an offscreen cell whose transformed icon overlaps the viewport.
    bool const outside = drawingArea.limited(RectI::with_size(origin, size())).is_empty();
    auto drawQuad = [&](AssetPath const& path, Vec2F at) -> std::expected<void, StarException> {
        if (outside) {
            auto extent = gui.texture_size(path);
            if (!extent)
                return std::unexpected(std::move(extent.error()));
            if (!RectF(drawingArea)
                     .padded(1.0f / gui.interface_scale())
                     .intersects(RectF::with_size(at, Vec2F(*extent))))
                return {};
        }
        return gui.draw_interface_quad(path, at);
    };
    auto drawIcon = [&](Drawable const& icon) -> std::expected<void, StarException> {
        if (outside && icon.is_image()) {
            auto const& image = icon.image_part();
            auto extent = gui.texture_size(image.image);
            if (!extent)
                return std::unexpected(std::move(extent.error()));
            Vec2F const dimensions(*extent);
            auto const& transform = image.transformation;
            RectF bounds;
            for (auto corner :
                 {Vec2F{}, Vec2F(dimensions.x(), 0), dimensions, Vec2F(0, dimensions.y())})
                bounds.combine(transform.transform_point(corner));
            if (!RectF(drawingArea)
                     .padded(1.0f / gui.interface_scale())
                     .intersects(bounds.translated(center + icon.position)))
                return {};
        }
        return gui.draw_interface_drawable(icon, center);
    };
    auto drawAnimation = [&](Animation const& animation) -> std::expected<void, StarException> {
        auto drawable = animation.drawable(1.0f);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        return drawIcon(*drawable);
    };
    if (backing)
        if (auto drawn = drawQuad(*backingImage_, position); !drawn)
            return drawn;
    if (item_) {
        if (showRarity_)
            if (auto drawn = draw_rarity_border(*item_, position, drawQuad); !drawn)
                return drawn;
        if (showLinkIndicator_) {
            static AssetPath const link{"/interface/inventory/itemlinkindicator.png"};
            if (auto drawn = drawQuad(link, Vec2F(origin - Vec2I(1, 1))); !drawn)
                return drawn;
        }
        auto const icons = item_->display_icon(showSecondaryIcon_);
        if (icons.underlay)
            if (auto drawn = drawIcon(icons.underlay->get()); !drawn)
                return drawn;
        for (auto const& icon : icons.layers)
            if (auto drawn = drawIcon(icon); !drawn)
                return drawn;
        if (indicating_new())
            if (auto drawn = drawAnimation(newItemIndicator_); !drawn)
                return drawn;
    }
    if (auto updated = update_durability_(); !updated)
        return updated;
    if (item_ || backing) {
        if (auto drawn = drawQuad(cooldown_frame(cooldownFrame_), position); !drawn)
            return drawn;
    }
    if (item_ && showCount_)
        if (auto drawn = draw_count_(position); !drawn)
            return drawn;
    if (highlightEnabled_)
        return drawAnimation(highlightAnimation_);
    return {};
}

}  // namespace Star
