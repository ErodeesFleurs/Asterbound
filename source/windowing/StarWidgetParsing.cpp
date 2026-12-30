import std;
import star.math_common;
import star.algorithm;
import star.format;
import star.json;
import star.json_schema;
import star.json_extra;
import star.list;
import star.map;
import star.string;
import star.string_view;
import star.vector;
import star.rect;
import star.casting;
import star.color;
import star.bi_map;
import star.text;
import star.game_types;
import star.assets;
import star.content_runtime;
import star.image_metadata_database;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.pane;
import star.button_group;
import star.button_widget;
import star.canvas_widget;
import star.image_widget;
import star.image_stretch_widget;
import star.portrait_widget;
import star.fuel_widget;
import star.progress_widget;
import star.label_widget;
import star.large_char_plate_widget;
import star.text_box_widget;
import star.item_slot_widget;
import star.item;
import star.item_grid_widget;
import star.gui_reader;
import star.list_widget;
import star.slider_bar;
import star.stack_widget;
import star.scroll_area;
import star.layout;
import star.flow_layout;
import star.vertical_layout;
import star.tab_set;

namespace Star {

namespace {
using json_fields::read_defaulted;
using json_fields::read_required;

std::expected<unsigned, StarException> widget_font_size(Json const& value, std::string_view widget,
                                                        unsigned minimum, unsigned maximum) {
    auto size = value.as<double>();
    if (!size)
        return std::unexpected(std::move(size.error()));
    // Truncate before interface scaling. Check the original sign and allow the last fractional bin.
    if (!is_finite(*size) || *size < minimum || *size >= maximum + 1.0)
        return std::unexpected(WidgetParserException::format("{} fontSize out of range", widget));
    return static_cast<unsigned>(*size);
}

std::expected<int, StarException> coordinate(Json const& value) {
    auto n = value.as<std::int64_t>();
    if (!n)
        return std::unexpected(std::move(n.error()));
    if (!std::in_range<int>(*n))
        return std::unexpected(WidgetParserException("GUI coordinate out of range"));
    return static_cast<int>(*n);
}
std::expected<Vec2I, StarException> gui_pair(Json const& value) {
    auto a = value.array_ref();
    if (!a || a->get().size() != 2)
        return std::unexpected(JsonException("Expected two GUI coordinates"));
    Vec2I result;
    for (unsigned i = 0; i < 2; ++i) {
        auto n = coordinate(a->get()[i]);
        if (!n)
            return std::unexpected(std::move(n.error()));
        result[i] = *n;
    }
    return result;
}
std::expected<RectI, StarException> gui_rect(Json const& value) {
    auto a = value.array_ref();
    if (!a)
        return std::unexpected(std::move(a.error()));
    auto const& fields = a->get();
    std::array<Vec2I, 2> corners;
    if (fields.size() == 2) {
        for (unsigned i = 0; i < 2; ++i) {
            auto pair = gui_pair(fields[i]);
            if (!pair)
                return std::unexpected(std::move(pair.error()));
            corners[i] = *pair;
        }
    } else if (fields.size() == 4) {
        for (unsigned i = 0; i < 4; ++i) {
            auto n = coordinate(fields[i]);
            if (!n)
                return std::unexpected(std::move(n.error()));
            corners[i / 2][i % 2] = *n;
        }
    } else
        return std::unexpected(JsonException("Expected a GUI rectangle"));
    for (unsigned axis = 0; axis < 2; ++axis)
        if (!std::in_range<int>(std::int64_t{corners[1][axis]} - corners[0][axis]))
            return std::unexpected(WidgetParserException("GUI rectangle extent out of range"));
    return RectI(corners[0], corners[1]);
}
}  // namespace
WidgetParser::WidgetParser(GuiContext& context) : context(context) {
    callbacks["null"] = [](Widget&) -> std::expected<void, StarException> { return {}; };
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::dispatch(String const& type, String const& name, Json const& config) {
    std::string_view key = type.utf8();
    if (key == "widget")
        return widget_handler(name, config);
    if (key == "canvas")
        return canvas_handler(name, config);
    if (key == "image")
        return image_handler(name, config);
    if (key == "imageStretch")
        return image_stretch_handler(name, config);
    if (key == "label")
        return label_handler(name, config);
    if (key == "portrait")
        return portrait_handler(name, config);
    if (key == "fuelGauge")
        return fuel_gauge_handler(name, config);
    if (key == "progress")
        return progress_handler(name, config);
    if (key == "largeCharPlate")
        return large_char_plate_handler(name, config);
    if (key == "container")
        return container_handler(name, config);
    if (key == "layout")
        return layout_handler(name, config);
    return std::unexpected(WidgetParserException::format("Unknown type in gui json. {}", type));
}

struct WidgetParser::Defaults {
    explicit Defaults(std::uint64_t publication) : publication(publication) {}
    std::uint64_t publication;
    struct SlotBatch {
        String path;
        ItemSlotWidget::Batch batch;
        SlotBatch(GuiContext& context, String image)
            : path(std::move(image)),
              batch(context, path) {}
    };
    std::unique_ptr<SlotBatch> slots;
    struct Spinner {
        String leftBase, leftHover, rightBase, rightHover;
        float offset;
    };
    std::optional<Spinner> spinner;
    std::optional<ButtonWidget::Defaults> buttons;
    TextBoxWidget::Batch textBoxes;
};
// Each public invocation owns its traversal state. Only explicit row batches share defaults.
class WidgetParser::ParseBatch {
    WidgetParser& parser_;
    std::optional<std::reference_wrapper<ParseBatch>> previous_;
public:
    ContentBinding binding;
    RowDefaults resources;
    std::vector<std::reference_wrapper<String const>> includes;
    std::vector<std::weak_ptr<Widget>> focus;
    unsigned depth{};
    bool expanded{};
    bool single{};
    explicit ParseBatch(WidgetParser& parser)
        : parser_(parser),
          previous_(std::exchange(parser.batch_, std::ref(*this))),
          binding(parser.context.content().pin()) {}
    ~ParseBatch() {
        parser_.batch_ = previous_;
    }
    Defaults& shared() {
        if (!resources)
            resources = std::make_shared<Defaults>(binding.snapshot().publication());
        return *resources;
    }
    ButtonWidget::Defaults& defaults() {
        auto& buttons = shared().buttons;
        if (!buttons)
            buttons.emplace();
        return *buttons;
    }
};
std::expected<void, StarException> WidgetParser::construct_row(Json const& config, Widget& widget,
                                                               RowDefaults& defaults) {
    ParseBatch batch(*this);
    if (defaults && defaults->publication == batch.binding.snapshot().publication())
        batch.resources = std::move(defaults);
    else
        defaults.reset();
    auto previous = std::exchange(ownerPane, std::weak_ptr<Pane>{});
    auto result = construct_impl(config, widget);
    ownerPane = std::move(previous);
    if (result)
        defaults = std::move(batch.resources);
    return result;
}

std::expected<void, StarException> WidgetParser::construct(Json const& config, Widget& widget) {
    return construct_root_(config, widget, !batch_);
}

std::expected<void, StarException> WidgetParser::construct_temporary(Json const& config,
                                                                     Widget& widget) {
    return construct_root_(config, widget, false);
}

std::expected<void, StarException> WidgetParser::construct_root_(Json const& config, Widget& widget,
                                                                 bool retainOwner) {
    ParseBatch batch(*this);
    auto previous = std::exchange(ownerPane, as<Pane>(widget.weak_from_this().lock()));
    auto result = construct_impl(config, widget);
    if (result) {
        if (auto pane = ownerPane.lock()) {
            for (auto const& request : batch.focus) {
                auto target = request.lock();
                if (!target || !pane->child_ptr(*target))
                    continue;
                result = pane->set_focus(*target);
                if (!result)
                    break;
            }
        }
    }
    // Later Lua additions belong to the last successful persistent root, not a tooltip.
    if (!retainOwner || !result)
        ownerPane = std::move(previous);
    return result;
}

std::expected<void, StarException> WidgetParser::construct_impl(Json const& config,
                                                                Widget& widget) {
    List<WidgetConstructResult> widgets;
    if (auto collected = collect_widgets_(config, widgets); !collected)
        return collected;
    if (widgets.empty())
        return {};
    // Object keys are already unique unless includes expanded into this level.
    if (config.is_type(Json::Type::Array) || batch_->get().expanded) {
        std::unordered_set<std::string_view> seen;
        seen.reserve(widgets.size());
        for (auto const& entry : widgets)
            if (!seen.insert(entry.name.utf8()).second)
                return std::unexpected(
                    WidgetParserException::format("Duplicate child widget '{}'", entry.name));
    }
    if (!widget.members.empty())
        for (auto const& entry : widgets)
            if (auto valid = widget.check_name(entry.name, *entry.obj); !valid)
                return valid;
    if (widgets.size() > 1) {
        auto count = widget.members.size() + widgets.size();
        widget.members.reserve(count);
        widget.memberHash.reserve(count);
        std::sort(widgets.begin(), widgets.end(),
                  [](WidgetConstructResult const& a, WidgetConstructResult const& b) {
                      if (a.zlevel == b.zlevel)
                          return a.obj->position() < b.obj->position();
                      return a.zlevel < b.zlevel;
                  });
    }
    for (auto const& res : widgets) {
        if (auto added = widget.add_child(res.name, res.obj); !added)
            return added;
        if (res.obj->focused)
            batch_->get().focus.emplace_back(res.obj);
    }
    return {};
}

std::expected<std::shared_ptr<Widget>, StarException>
WidgetParser::make_single(String const& name, Json const& config) {
    ParseBatch batch(*this);
    batch.single = true;
    auto type = json_detail::string_field(config, "type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto result = dispatch(type->get(), name, config);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::move(result->obj);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::apply_and_finish_(std::shared_ptr<Widget> widget, String const& name,
                                Json const& config) {
    if (auto applied = apply_common(*widget, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget(std::move(widget), name, config);
}
std::expected<WidgetConstructResult, StarException>
WidgetParser::finish_widget(std::shared_ptr<Widget> widget, String const& name,
                            Json const& config) {
    auto level = config.get<float>("zlevel", 0);
    if (!level)
        return std::unexpected(std::move(level.error()));
    if (!is_finite(*level))
        return std::unexpected(WidgetParserException::format("Invalid zlevel for '{}'", name));
    auto const& batch = batch_->get();
    return WidgetConstructResult{std::move(widget), batch.single && !batch.depth ? String{} : name,
                                 *level};
}

std::expected<void, StarException>
WidgetParser::collect_widgets_(Json const& config, List<WidgetConstructResult>& widgets) {
    auto& batch = batch_->get();
    constexpr unsigned MAX_LAYOUT_DEPTH{128};
    if (batch.depth >= MAX_LAYOUT_DEPTH)
        return std::unexpected(WidgetParserException("GUI layout nesting limit exceeded"));
    ++batch.depth;
    auto leave = make_scope_exit([&] { --batch.depth; });

    auto add = [&](String const& type, String const& name,
                   Json const& member) -> std::expected<void, StarException> {
        if (type == "include") {
            batch.expanded = true;
            auto file = json_detail::string_field(member, "file");
            if (!file)
                return std::unexpected(std::move(file.error()));
            for (auto const& active : batch.includes)
                if (active.get() == file->get())
                    return std::unexpected(
                        WidgetParserException::format("Circular GUI include: {}", file->get()));
            auto assets = batch.binding.snapshot().get<Assets>();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto included = (*assets)->json(file->get());
            if (!included)
                return std::unexpected(std::move(included.error()));
            batch.includes.emplace_back(file->get());
            auto pop = make_scope_exit([&] { batch.includes.pop_back(); });
            return collect_widgets_(*included, widgets);
        }
        auto result = dispatch(type, name, member);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (result->obj)
            widgets.push_back(std::move(*result));
        return {};
    };
    if (config.is_type(Json::Type::Object)) {
        auto members = config.object_ref();
        if (!members)
            return std::unexpected(std::move(members.error()));
        if (widgets.empty())
            widgets.reserve(members->get().size());
        for (auto const& [name, member] : members->get()) {
            auto type = json_detail::string_field(member, "type");
            if (!type)
                return std::unexpected(std::move(type.error()));
            if (auto added = add(type->get(), name, member); !added)
                return added;
        }
    } else if (config.is_type(Json::Type::Array)) {
        auto members = config.array_ref();
        if (!members)
            return std::unexpected(std::move(members.error()));
        if (widgets.empty())
            widgets.reserve(members->get().size());
        for (auto const& member : members->get()) {
            if (!member.is_type(Json::Type::Object))
                return std::unexpected(
                    WidgetParserException("Malformed gui json: member configuration is not a map"));
            auto type = json_detail::string_field(member, "type");
            if (!type)
                return std::unexpected(std::move(type.error()));
            auto name = json_detail::string_field(member, "name");
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (auto added = add(type->get(), name->get(), member); !added)
                return added;
        }
    } else {
        return std::unexpected(
            WidgetParserException::
                format("Malformed gui json, expected a Map or a List. Instead got {}",
                       config.type_name()));
    }
    return {};
}

void WidgetParser::register_callback(String const& name, WidgetCallbackFunc callback) {
    callbacks[name] = std::move(callback);
}

namespace {
// Callback names borrow the configuration or widget name only during construction.
std::expected<std::string_view, StarException> callback_name(Json const& config,
                                                             String const& name) {
    auto field = config.find("callback");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return name.utf8();
    auto value = (*field)->get().string_ref();
    if (!value)
        return std::unexpected(std::move(value.error()));
    return value->get().utf8();
}

std::expected<std::reference_wrapper<WidgetCallbackFunc const>, StarException>
require_callback(StringMap<WidgetCallbackFunc> const& callbacks, std::string_view name) {
    auto callback = callbacks.find_ref(name);
    if (!callback || !callback->get())
        return std::unexpected(
            WidgetParserException::format("Failed to find callback named: {}", name));
    return *callback;
}

std::expected<std::reference_wrapper<WidgetCallbackFunc const>, StarException>
require_callback(StringMap<WidgetCallbackFunc> const& callbacks, Json const& config,
                 String const& name) {
    auto key = callback_name(config, name);
    if (!key)
        return std::unexpected(std::move(key.error()));
    return require_callback(callbacks, *key);
}

std::string_view suffixed_callback(std::string& storage, std::string_view name,
                                   std::string_view suffix) {
    storage.reserve(name.size() + suffix.size());
    storage.assign(name);
    storage.append(suffix);
    return storage;
}

struct ButtonImages {
    ButtonWidget::Images normal;
    ButtonWidget::Images selected;
};

enum class ButtonKind { Ordinary, Invisible, Radio };

std::expected<ButtonImages, StarException> button_images(Json const& config, ButtonKind kind,
                                                         ButtonImages const& defaults = {}) {
    ButtonImages images;
    bool radio = kind == ButtonKind::Radio;
    if (kind == ButtonKind::Ordinary) {
        auto base = config.get<String>("base");
        if (!base)
            return std::unexpected(std::move(base.error()));
        images.normal.base = std::move(*base);
    }
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    struct Field {
        std::string_view key;
        String& target;
        String const& fallback;
    };
    Field const optionalImages[]{{"baseImage", images.normal.base, defaults.normal.base},
                                 {radio ? "hoverImage" : "hover", images.normal.hover,
                                  defaults.normal.hover},
                                 {radio ? "pressedImage" : "pressed", images.normal.pressed,
                                  defaults.normal.pressed},
                                 {"disabledImage", images.normal.disabled,
                                  defaults.normal.disabled},
                                 {"baseImageChecked", images.selected.base, defaults.selected.base},
                                 {"hoverImageChecked", images.selected.hover,
                                  defaults.selected.hover},
                                 {"pressedImageChecked", images.selected.pressed,
                                  defaults.selected.pressed},
                                 {"disabledImageChecked", images.selected.disabled,
                                  defaults.selected.disabled}};
    // Only radio buttons inherit a base image. Invisible buttons ignore base altogether.
    for (auto const& [key, target, fallback] : std::span(optionalImages).subspan(radio ? 0 : 1)) {
        auto field = object->get().find_ref(key);
        if (!field || field->get().is_null()) {
            if (!fallback.empty())
                target = fallback;
            continue;
        }
        auto value = field->get().string_ref();
        if (!value)
            return std::unexpected(std::move(value.error()));
        target = value->get();
    }
    return images;
}

std::expected<std::shared_ptr<ButtonWidget>, StarException>
create_button(GuiContext& context, ButtonWidget::Defaults& defaults,
              WidgetCallbackFunc const& callback, ButtonWidget::Images&& normal,
              ButtonWidget::Images&& selected = {}) {
    auto button = ButtonWidget::create(context, defaults);
    if (!button)
        return button;
    (*button)->set_callback(callback);
    if (auto setup = (*button)->set_images(std::move(normal), std::move(selected), defaults);
        !setup)
        return std::unexpected(std::move(setup.error()));
    return button;
}

// Style and behavior overrides reject explicit null, unlike optional images.
std::expected<void, StarException> apply_button_text(ButtonWidget& button, JsonObject const& fields,
                                                     std::string_view key) {
    if (auto text = fields.find_ref(key)) {
        auto value = text->get().string_ref();
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.set_text(value->get());
    }
    if (auto offset = fields.find_ref("pressedOffset")) {
        auto value = gui_pair(offset->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.set_pressed_offset(*value);
    }
    return {};
}

std::expected<void, StarException> apply_button_font(ButtonWidget& button, JsonObject const& fields,
                                                     ButtonKind kind) {
    if (auto fontSize = fields.find_ref("fontSize")) {
        auto size = widget_font_size(fontSize->get(), "Button", 0, std::numeric_limits<int>::max());
        if (!size)
            return std::unexpected(std::move(size.error()));
        button.set_font_size(static_cast<int>(*size));
    }
    if (kind != ButtonKind::Radio) {
        if (auto directives = fields.find_ref("fontDirectives")) {
            auto value = directives->get().as<String>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            button.set_font_directives(std::move(*value));
        }
    }
    for (auto [key, setter] :
         {std::pair{"fontColor", &ButtonWidget::set_font_color},
          std::pair{"fontColorChecked", &ButtonWidget::set_font_color_checked},
          std::pair{"fontColorDisabled", &ButtonWidget::set_font_color_disabled}}) {
        if (kind != ButtonKind::Radio && setter == &ButtonWidget::set_font_color_checked)
            continue;
        if (auto value = fields.find_ref(std::string_view(key))) {
            auto color = json_decode<Color>(value->get());
            if (!color)
                return std::unexpected(std::move(color.error()));
            (button.*setter)(*color);
        }
    }
    return {};
}

std::expected<HorizontalAnchor, StarException> text_alignment(JsonObject const& fields,
                                                              HorizontalAnchor fallback) {
    auto field = fields.find_ref("textAlign");
    if (!field || field->get().is_null())
        return fallback;
    auto value = field->get().string_ref();
    if (!value)
        return std::unexpected(std::move(value.error()));
    auto const& align = value->get();
    if (align == "left")
        return HorizontalAnchor::LeftAnchor;
    if (align == "center")
        return HorizontalAnchor::HMidAnchor;
    if (align == "right")
        return HorizontalAnchor::RightAnchor;
    return std::unexpected(
        WidgetParserException::
            format("Malformed gui json, expected textAlign to be left, right, or center, got {}",
                   align));
}
std::expected<void, StarException> apply_button_options(ButtonWidget& button, Json const& config,
                                                        ButtonKind kind) {
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    button.set_invisible(kind == ButtonKind::Invisible);
    if (auto text = apply_button_text(button, fields, "caption"); !text)
        return text;
    if (auto offset = fields.find_ref("textOffset")) {
        auto value = gui_pair(offset->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.set_text_offset(*value);
    }
    for (auto [key, setter] :
         {std::pair{"checkable", &ButtonWidget::set_checkable},
          std::pair{"sustainCallbackOnDownHold", &ButtonWidget::set_sustain_callback_on_down_hold},
          std::pair{"checked", &ButtonWidget::set_checked}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto value = field->get().as<bool>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            (button.*setter)(*value);
        }
    }
    auto align = text_alignment(fields, HorizontalAnchor::HMidAnchor);
    if (!align)
        return std::unexpected(std::move(align.error()));
    button.set_text_align(*align);
    if (auto font = apply_button_font(button, fields, kind); !font)
        return font;
    if (auto disabled = fields.find_ref("disabled")) {
        auto value = disabled->get().as<bool>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.set_enabled(!*value);
    }
    return {};
}
}  // namespace

std::expected<WidgetConstructResult, StarException>
WidgetParser::button_handler(String const& name, Json const& config) {
    auto invisible = config.get<bool>("invisible", false);
    if (!invisible)
        return std::unexpected(std::move(invisible.error()));
    auto kind = *invisible ? ButtonKind::Invisible : ButtonKind::Ordinary;
    auto images = button_images(config, kind);
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto callbackFunc = require_callback(callbacks, config, name);
    if (!callbackFunc)
        return std::unexpected(std::move(callbackFunc.error()));
    auto button = create_button(context, batch_->get().defaults(), callbackFunc->get(),
                                std::move(images->normal), std::move(images->selected));
    if (!button)
        return std::unexpected(std::move(button.error()));
    if (auto applied = apply_common(**button, config); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto styled = apply_button_options(**button, config, kind); !styled)
        return std::unexpected(std::move(styled.error()));
    return finish_widget(std::move(*button), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::image_handler(String const& name, Json const& config) {
    auto imageResult = ImageWidget::create(context);
    if (!imageResult)
        return std::unexpected(std::move(imageResult.error()));
    auto image = std::move(*imageResult);
    if (auto applied = apply_common(*image, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    auto drawableField = fields.find_ref("drawables");
    std::optional<std::reference_wrapper<String const>> imagePath;
    if (auto file = fields.find_ref("file")) {
        auto path = file->get().string_ref();
        if (!path)
            return std::unexpected(std::move(path.error()));
        if (drawableField) {
            // A drawable list replaces the file, but the file must still load first.
            if (auto set = image->set_image(path->get()); !set)
                return std::unexpected(std::move(set.error()));
        } else {
            imagePath = *path;
        }
    }
    List<Drawable> drawables;
    if (drawableField) {
        auto parsed = ImageWidget::parse_drawables(context, drawableField->get());
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        drawables = std::move(*parsed);
    }
    ImageWidget::Layout layout;
    if (auto field = fields.find_ref("scale")) {
        auto scale = field->get().as<float>();
        if (!scale)
            return std::unexpected(std::move(scale.error()));
        layout.scale = *scale;
    }
    if (auto field = fields.find_ref("rotation")) {
        auto rotation = field->get().as<float>();
        if (!rotation)
            return std::unexpected(std::move(rotation.error()));
        layout.rotation = *rotation;
    }
    if (auto field = fields.find_ref("centered")) {
        auto centered = field->get().as<bool>();
        if (!centered)
            return std::unexpected(std::move(centered.error()));
        layout.centered = *centered;
    }
    layout.trim = layout.centered;
    if (auto field = fields.find_ref("trim")) {
        auto value = field->get().as<bool>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        layout.trim = *value;
    }
    if (auto field = fields.find_ref("offset")) {
        auto offset = gui_pair(field->get());
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        image->set_offset(*offset);
    }
    for (auto [key, limit] : {std::pair{"maxSize", &ImageWidget::Layout::maxSize},
                              std::pair{"minSize", &ImageWidget::Layout::minSize}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto size = gui_pair(field->get());
            if (!size)
                return std::unexpected(std::move(size.error()));
            layout.*limit = *size;
        }
    }
    if (auto set = imagePath ? image->set_image(imagePath->get(), layout)
                             : image->set_drawables(std::move(drawables), layout);
        !set)
        return std::unexpected(std::move(set.error()));
    return finish_widget(std::move(image), name, config);
}

static std::expected<GuiDirection, StarException> parse_gui_direction(Json const& config) {
    auto field = config.find("direction");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return GuiDirection::Horizontal;
    auto name = (*field)->get().string_ref();
    if (!name)
        return std::unexpected(std::move(name.error()));
    return enum_value<GUI_DIRECTION_NAMES>(name->get());
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::image_stretch_handler(String const& name, Json const& config) {
    auto stretchConfig = json_detail::require_field(config, "stretchSet");
    if (!stretchConfig)
        return std::unexpected(std::move(stretchConfig.error()));
    auto stretchSet = parse_image_stretch_set(stretchConfig->get());
    if (!stretchSet)
        return std::unexpected(std::move(stretchSet.error()));
    auto direction = parse_gui_direction(config);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    auto imageStretch =
        std::make_shared<ImageStretchWidget>(context, std::move(*stretchSet), *direction);
    return apply_and_finish_(std::move(imageStretch), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::spinner_handler(String const& name, Json const& config) {
    auto container = std::make_shared<Widget>(context);
    if (auto applied = apply_common(*container, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto callback = callback_name(config, name);
    if (!callback)
        return std::unexpected(std::move(callback.error()));
    std::string storage;
    auto callbackDown = callbacks.find_ref(suffixed_callback(storage, *callback, ".down"));
    if (!callbackDown || !callbackDown->get())
        return std::unexpected(
            WidgetParserException::format("Failed to find spinner callback named: '{}.down'",
                                          *callback));
    auto callbackUp = callbacks.find_ref(suffixed_callback(storage, *callback, ".up"));
    if (!callbackUp || !callbackUp->get())
        return std::unexpected(
            WidgetParserException::format("Failed to find spinner callback named: '{}.up'",
                                          *callback));
    using Spinner = Defaults::Spinner;
    auto& cache = batch_->get().shared().spinner;
    if (!cache) {
        auto view = batch_->get().binding.snapshot().snapshot<ImageMetadataDatabase>();
        if (!view)
            return std::unexpected(std::move(view.error()));
        auto spinner = view->assets().json("/interface.config:spinner");
        if (!spinner)
            return std::unexpected(std::move(spinner.error()));
        Spinner images;
        static constexpr auto IMAGES = json_read_schema(
            read_required("leftBase", &Spinner::leftBase),
            read_required("leftHover", &Spinner::leftHover),
            read_required("rightBase", &Spinner::rightBase),
            read_required("rightHover", &Spinner::rightHover));
        if (auto result = IMAGES.read_into(*spinner, images); !result)
            return std::unexpected(std::move(result.error()));
        auto imageSize = view->get<ImageMetadataDatabase>().get().image_size(images.leftBase);
        if (!imageSize)
            return std::unexpected(std::move(imageSize.error()));
        auto padding = spinner->get<std::int64_t>("defaultPadding");
        if (!padding)
            return std::unexpected(std::move(padding.error()));
        images.offset = float((*imageSize)[0]) + float(*padding);
        cache.emplace(std::move(images));
    }
    Spinner images;
    constexpr auto INHERIT = [](auto member) {
        return [member](Spinner const&, Spinner const& defaults) { return defaults.*member; };
    };
    static constexpr auto OVERRIDES =
        json_read_schema(read_defaulted("upOffset", &Spinner::offset, INHERIT(&Spinner::offset)),
                         read_defaulted("leftBase", &Spinner::leftBase,
                                        INHERIT(&Spinner::leftBase)),
                         read_defaulted("leftHover", &Spinner::leftHover,
                                        INHERIT(&Spinner::leftHover)),
                         read_defaulted("rightBase", &Spinner::rightBase,
                                        INHERIT(&Spinner::rightBase)),
                         read_defaulted("rightHover", &Spinner::rightHover,
                                        INHERIT(&Spinner::rightHover)));
    if (auto result = OVERRIDES.read_into(config, images, *cache); !result)
        return std::unexpected(std::move(result.error()));
    auto& defaults = batch_->get().defaults();
    if (!is_finite(images.offset) || double(images.offset) < std::numeric_limits<int>::min() ||
        double(images.offset) > std::numeric_limits<int>::max())
        return std::unexpected(GuiException("Spinner offset out of range"));
    auto buttons =
        SpinnerButtons::attach(*container, defaults, static_cast<int>(images.offset),
                               {std::move(images.leftBase), std::move(images.leftHover), {}, {}},
                               {std::move(images.rightBase), std::move(images.rightHover), {}, {}},
                               callbackDown->get(), callbackUp->get());
    if (!buttons)
        return std::unexpected(std::move(buttons.error()));
    return finish_widget(std::move(container), name, config);
}

namespace {
std::expected<std::shared_ptr<ButtonWidget>, StarException>
create_radio_button(GuiContext& context, std::shared_ptr<ButtonGroupWidget> const& group,
                    Json const& config, ButtonImages const& images,
                    ButtonWidget::Defaults& defaults) {
    struct Radio {
        String overlay;
        std::int64_t id;
    } radio;
    static constexpr auto RADIO = json_read_schema(
        read_defaulted("image", &Radio::overlay),
        read_defaulted("id", &Radio::id, ButtonGroup::NO_BUTTON));
    if (auto result = RADIO.read_into(config, radio); !result)
        return std::unexpected(std::move(result.error()));
    auto& [overlay, id] = radio;
    if (!std::in_range<int>(id))
        return std::unexpected(
            WidgetParserException::format("Radio button id {} out of range", id));
    auto created = ButtonWidget::create(context, defaults);
    if (!created)
        return created;
    auto& button = **created;
    if (auto joined = button.set_button_group(group, static_cast<int>(id)); !joined)
        return std::unexpected(std::move(joined.error()));
    auto paths = button_images(config, ButtonKind::Radio, images);
    if (!paths)
        return std::unexpected(std::move(paths.error()));
    if (auto setup =
            button.set_images(std::move(paths->normal), std::move(paths->selected), defaults);
        !setup)
        return std::unexpected(std::move(setup.error()));
    button.set_overlay_image(overlay);
    auto disabled = config.get<bool>("disabled", false);
    if (!disabled)
        return std::unexpected(std::move(disabled.error()));
    if (*disabled)
        button.disable();
    auto selected = config.get<bool>("selected", false);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    if (*selected) {
        if (auto checked = button.check(); !checked)
            return std::unexpected(std::move(checked.error()));
    }
    auto fields = config.object_ref();
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    if (auto font = apply_button_font(button, fields->get(), ButtonKind::Radio); !font)
        return std::unexpected(std::move(font.error()));
    if (auto text = apply_button_text(button, fields->get(), "text"); !text)
        return std::unexpected(std::move(text.error()));
    return created;
}
}  // namespace

std::expected<WidgetConstructResult, StarException>
WidgetParser::radio_group_handler(String const& name, Json const& config) {
    auto buttonGroup = std::make_shared<ButtonGroupWidget>(context);
    if (auto applied = apply_common(*buttonGroup, config); !applied)
        return std::unexpected(std::move(applied.error()));
    buttonGroup->mark_as_container();
    buttonGroup->disable_scissoring();
    auto toggle = config.get<bool>("toggleMode", false);
    if (!toggle)
        return std::unexpected(std::move(toggle.error()));
    buttonGroup->set_toggle(*toggle);
    auto callbackFunc = require_callback(callbacks, config, name);
    if (!callbackFunc)
        return std::unexpected(std::move(callbackFunc.error()));
    auto buttonsJson = config.get("buttons");
    if (!buttonsJson)
        return std::unexpected(std::move(buttonsJson.error()));
    auto buttons = buttonsJson->array_ref();
    if (!buttons)
        return std::unexpected(std::move(buttons.error()));
    auto images = button_images(config, ButtonKind::Radio);
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto& defaults = batch_->get().defaults();
    for (auto const& buttonConfig : buttons->get()) {
        auto button = create_radio_button(context, buttonGroup, buttonConfig, *images, defaults);
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (auto applied = apply_common(**button, buttonConfig); !applied)
            return std::unexpected(std::move(applied.error()));
        if (auto added =
                buttonGroup->add_child(Star::to_string((*button)->button_group_id()), *button);
            !added)
            return std::unexpected(std::move(added.error()));
    }
    // Install only after loading every button to avoid callbacks during parsing.
    buttonGroup->set_callback(callbackFunc->get());
    return finish_widget(std::move(buttonGroup), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::portrait_handler(String const& name, Json const& config) {
    PortraitWidget::Layout layout;
    auto mode = config.find("portraitMode");
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    if (*mode) {
        auto value = (*mode)->get().as<String>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto parsed = enum_value<PORTRAIT_MODE_NAMES>(*value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        layout.mode = *parsed;
    }
    auto humanoid = config.find("renderHumanoid");
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    if (*humanoid) {
        auto value = (*humanoid)->get().as<bool>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        layout.renderHumanoid = *value;
    }
    auto scale = config.get<float>("scale", 1);
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    layout.scale = *scale;
    auto portrait = PortraitWidget::create(context, {}, layout);
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    return apply_and_finish_(std::move(*portrait), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::textbox_handler(String const& name, Json const& config) {
    auto callbackFunc = require_callback(callbacks, config, name);
    if (!callbackFunc)
        return std::unexpected(std::move(callbackFunc.error()));
    struct Text {
        String value, hint;
    } text;
    static constexpr auto TEXT = json_read_schema(
        read_defaulted("value", &Text::value), read_defaulted("hint", &Text::hint));
    if (auto result = TEXT.read_into(config, text); !result)
        return std::unexpected(std::move(result.error()));
    auto textboxResult =
        TextBoxWidget::create(context, std::move(text.value), std::move(text.hint),
                              callbackFunc->get(), std::ref(batch_->get().shared().textBoxes));
    if (!textboxResult)
        return std::unexpected(std::move(textboxResult.error()));
    auto textbox = std::move(*textboxResult);
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    // These hooks may be absent, but a present hook must name a registered callback.
    for (auto [key, setter] :
         {std::pair{"blur", &TextBoxWidget::set_on_blur_callback},
          std::pair{"enterKey", &TextBoxWidget::set_on_enter_key_callback},
          std::pair{"escapeKey", &TextBoxWidget::set_on_escape_key_callback}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto hook = field->get().string_ref();
            if (!hook)
                return std::unexpected(std::move(hook.error()));
            auto callback = require_callback(callbacks, hook->get().utf8());
            if (!callback)
                return std::unexpected(std::move(callback.error()));
            ((*textbox).*setter)(callback->get());
        }
    }
    for (auto [key, setter] : {std::pair{"nextFocus", &TextBoxWidget::set_next_focus},
                               std::pair{"prevFocus", &TextBoxWidget::set_prev_focus}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto focus = field->get().string_ref();
            if (!focus)
                return std::unexpected(std::move(focus.error()));
            ((*textbox).*setter)(focus->get());
        }
    }
    auto align = text_alignment(fields, HorizontalAnchor::LeftAnchor);
    if (!align)
        return std::unexpected(std::move(align.error()));
    if (*align != HorizontalAnchor::LeftAnchor)
        textbox->set_text_align(*align);
    if (auto field = fields.find_ref("fontSize")) {
        auto size = widget_font_size(field->get(), "Text box", 1, TextBoxWidget::MAX_FONT_SIZE);
        if (!size)
            return std::unexpected(std::move(size.error()));
        textbox->set_font_size(static_cast<int>(*size));
    }
    if (auto field = fields.find_ref("color")) {
        auto color = json_decode<Color>(field->get());
        if (!color)
            return std::unexpected(std::move(color.error()));
        textbox->set_color(*color);
    }
    for (auto [key, setter] : {std::pair{"directives", &TextBoxWidget::set_directives},
                               std::pair{"font", &TextBoxWidget::set_font}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto value = field->get().string_ref();
            if (!value)
                return std::unexpected(std::move(value.error()));
            ((*textbox).*setter)(value->get());
        }
    }
    if (auto field = fields.find_ref("border")) {
        auto border = field->get().as<bool>();
        if (!border)
            return std::unexpected(std::move(border.error()));
        textbox->set_draw_border(*border);
    }
    if (auto field = fields.find_ref("maxWidth")) {
        auto width = field->get().exact_int();
        if (!width || *width < -1 || *width > std::numeric_limits<int>::max() - 6)
            return std::unexpected(WidgetParserException("Invalid text box width"));
        textbox->set_max_width(static_cast<int>(*width));
    }
    if (auto field = fields.find_ref("regex")) {
        auto regex = field->get().string_ref();
        if (!regex)
            return std::unexpected(std::move(regex.error()));
        textbox->set_regex(regex->get());
    }
    if (auto field = fields.find_ref("hidden")) {
        auto hidden = field->get().as<bool>();
        if (!hidden)
            return std::unexpected(std::move(hidden.error()));
        textbox->set_hidden(*hidden);
    }
    return apply_and_finish_(std::move(textbox), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::label_handler(String const& name, Json const& config) {
    auto text = config.get<String>("value", "");
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    Color color = Color::PALETTE_WHITE;
    if (auto field = fields.find_ref("color")) {
        auto value = json_decode<Color>(field->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        color = *value;
    }
    auto anchors = widget_anchors(config, VerticalAnchor::BottomAnchor);
    if (!anchors)
        return std::unexpected(std::move(anchors.error()));
    auto style = context.label_style();
    if (!style)
        return std::unexpected(std::move(style.error()));
    style->color = color.to_rgba();
    TextPositioning position(Vec2F{}, anchors->first, anchors->second);
    bool overridesSize = false;
    if (auto field = fields.find_ref("fontSize")) {
        auto size =
            widget_font_size(field->get(), "Label", 0, std::numeric_limits<unsigned>::max());
        if (!size)
            return std::unexpected(std::move(size.error()));
        style->fontSize = *size;
        overridesSize = true;
    }
    for (std::string_view key : {"wrapWidth", "charLimit"}) {
        if (auto field = fields.find_ref(key)) {
            auto number = field->get().exact_int();
            if (!number || !std::in_range<unsigned>(*number))
                return std::unexpected(WidgetParserException::format("Invalid label {}", key));
            auto value = static_cast<unsigned>(*number);
            if (key == "wrapWidth")
                position.wrapWidth = value;
            else
                position.charLimit = value;
            overridesSize = true;
        }
    }
    if (auto field = fields.find_ref("lineSpacing")) {
        auto spacing = field->get().as<float>();
        if (!spacing)
            return std::unexpected(std::move(spacing.error()));
        style->lineSpacing = *spacing;
        overridesSize = true;
    }
    for (std::string_view key : {"directives", "font"}) {
        if (auto field = fields.find_ref(key)) {
            auto value = field->get().string_ref();
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (key == "font")
                style->font = value->get();
            else
                style->directives = value->get();
            overridesSize = true;
        }
    }
    auto label = LabelWidget::create_styled(context, std::move(*text), std::move(*style), position);
    if (!label)
        return std::unexpected(std::move(label.error()));
    if (auto applied = apply_common(**label, config); !applied)
        return std::unexpected(std::move(applied.error()));
    // Historically any label-specific setter after apply_common restored intrinsic size.
    if (overridesSize)
        (*label)->restore_intrinsic_size();
    return finish_widget(std::move(*label), name, config);
}

namespace {
std::expected<void, StarException> apply_item_display(auto& widget, Json const& config) {
    struct Backing {
        bool full, empty;
    } backing;
    static constexpr auto BACKING = json_read_schema(
        read_defaulted("showBackingImageWhenFull", &Backing::full),
        read_defaulted("showBackingImageWhenEmpty", &Backing::empty, true));
    if (auto result = BACKING.read_into(config, backing); !result)
        return result;
    widget.set_backing_image_affinity(backing.full, backing.empty);
    auto showDurability = config.get<bool>("showDurability", false);
    if (!showDurability)
        return std::unexpected(std::move(showDurability.error()));
    widget.show_durability(*showDurability);
    return {};
}
struct ItemCallbackNames {
    std::string_view left;
    std::optional<std::string_view> right;
    std::optional<std::string_view> middle;
};

// Validate the configuration before constructing slots; resolve names only at binding time.
std::expected<ItemCallbackNames, StarException> item_callback_names(Json const& config,
                                                                    String const& name) {
    auto left = callback_name(config, name);
    if (!left)
        return std::unexpected(std::move(left.error()));
    auto fields = config.object_ref();
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    ItemCallbackNames names{*left, {}, {}};
    for (auto [key, target] : {std::pair{"rightClickCallback", std::ref(names.right)},
                               std::pair{"middleClickCallback", std::ref(names.middle)}}) {
        auto field = fields->get().find_ref(std::string_view(key));
        if (!field || field->get().is_null())
            continue;
        auto value = field->get().string_ref();
        if (!value)
            return std::unexpected(std::move(value.error()));
        target.get() = value->get().utf8();
    }
    return names;
}

std::expected<void, StarException>
bind_item_callbacks(auto& widget, std::string_view type,
                    StringMap<WidgetCallbackFunc> const& callbacks,
                    ItemCallbackNames const& names) {
    auto left = callbacks.find_ref(names.left);
    if (!left || !left->get())
        return std::unexpected(
            WidgetParserException::format("Failed to find {} callback named: '{}'", type,
                                          names.left));
    widget.set_callback(left->get());

    std::string storage;
    auto resolveName = [&](std::optional<std::string_view> key, std::string_view suffix) {
        if (key)
            return *key;
        if (names.left == "null")
            return names.left;
        return suffixed_callback(storage, names.left, suffix);
    };
    auto rightName = resolveName(names.right, ".right");
    auto right = rightName == names.left ? left : callbacks.find_ref(rightName);
    if (!right || !right->get())
        return std::unexpected(
            WidgetParserException::format("Failed to find {} rightClickCallback named: '{}'", type,
                                          rightName));
    widget.set_right_click_callback(right->get());

    auto middleName = resolveName(names.middle, ".middle");
    auto middle = middleName == names.left ? left : callbacks.find_ref(middleName);
    if (middle) {
        if (!middle->get())
            return std::unexpected(
                WidgetParserException::format("Empty {} middleClickCallback named: '{}'", type,
                                              middleName));
        widget.set_middle_click_callback(middle->get());
    }
    return {};
}
}  // namespace

std::expected<WidgetConstructResult, StarException>
WidgetParser::item_slot_handler(String const& name, Json const& config) {
    auto backingImage = config.get<String>("backingImage", "");
    if (!backingImage)
        return std::unexpected(std::move(backingImage.error()));
    auto names = item_callback_names(config, name);
    if (!names)
        return std::unexpected(std::move(names.error()));
    auto& slots = batch_->get().shared().slots;
    if (!slots || slots->path != *backingImage)
        slots = std::make_unique<Defaults::SlotBatch>(context, std::move(*backingImage));
    auto itemSlotResult = slots->batch.create({});
    if (!itemSlotResult)
        return std::unexpected(std::move(itemSlotResult.error()));
    auto itemSlot = std::move(*itemSlotResult);
    if (auto bound = bind_item_callbacks(*itemSlot, "itemSlot", callbacks, *names); !bound)
        return std::unexpected(std::move(bound.error()));
    if (auto applied = apply_item_display(*itemSlot, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto showCount = config.get<bool>("showCount", true);
    if (!showCount)
        return std::unexpected(std::move(showCount.error()));
    itemSlot->show_count(*showCount);
    auto showRarity = config.get<bool>("showRarity", true);
    if (!showRarity)
        return std::unexpected(std::move(showRarity.error()));
    itemSlot->show_rarity(*showRarity);
    return apply_and_finish_(std::move(itemSlot), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::item_grid_handler(String const& name, Json const& config) {
    auto dimensionsConfig = config.get("dimensions");
    if (!dimensionsConfig)
        return std::unexpected(std::move(dimensionsConfig.error()));
    auto dimensions = gui_pair(*dimensionsConfig);
    if (!dimensions)
        return std::unexpected(std::move(dimensions.error()));
    Vec2I rowSpacing;
    Vec2I columnSpacing;
    auto spacingConfig = config.find("spacing");
    if (!spacingConfig)
        return std::unexpected(std::move(spacingConfig.error()));
    if (*spacingConfig) {
        auto spacing = gui_pair((*spacingConfig)->get());
        if (!spacing)
            return std::unexpected(std::move(spacing.error()));
        rowSpacing = {(*spacing)[0], 0};
        columnSpacing = {0, (*spacing)[1]};
    } else {
        auto rowConfig = config.get("rowSpacing");
        if (!rowConfig)
            return std::unexpected(std::move(rowConfig.error()));
        auto columnConfig = config.get("columnSpacing");
        if (!columnConfig)
            return std::unexpected(std::move(columnConfig.error()));
        auto row = gui_pair(*rowConfig);
        if (!row)
            return std::unexpected(std::move(row.error()));
        auto column = gui_pair(*columnConfig);
        if (!column)
            return std::unexpected(std::move(column.error()));
        rowSpacing = *row;
        columnSpacing = *column;
    }
    auto names = item_callback_names(config, name);
    if (!names)
        return std::unexpected(std::move(names.error()));
    auto slotOffset = config.get<std::int64_t>("slotOffset", 0);
    if (!slotOffset)
        return std::unexpected(std::move(slotOffset.error()));
    if (!std::in_range<unsigned>(*slotOffset))
        return std::unexpected(WidgetParserException("Invalid item grid slotOffset"));
    auto backingImage = config.get<String>("backingImage", "");
    if (!backingImage)
        return std::unexpected(std::move(backingImage.error()));
    auto itemGridResult =
        ItemGridWidget::create(context, std::shared_ptr<ItemBag const>(), *dimensions, rowSpacing,
                               columnSpacing, *backingImage, *slotOffset);
    if (!itemGridResult)
        return std::unexpected(std::move(itemGridResult.error()));
    auto itemGrid = std::move(*itemGridResult);
    if (auto applied = apply_item_display(*itemGrid, config); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto bound = bind_item_callbacks(*itemGrid, "itemGrid", callbacks, *names); !bound)
        return std::unexpected(std::move(bound.error()));
    return apply_and_finish_(std::move(itemGrid), name, config);
}

std::expected<WidgetConstructResult, StarException> WidgetParser::list_handler(String const& name,
                                                                               Json const& config) {
    auto schema = json_detail::require_field(config, "schema");
    if (!schema)
        return std::unexpected(std::move(schema.error()));
    auto listResult = ListWidget::create(context, schema->get());
    if (!listResult)
        return std::unexpected(std::move(listResult.error()));
    auto list = std::move(*listResult);
    if (auto applied = apply_common(*list, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto callback = callback_name(config, name);
    if (!callback)
        return std::unexpected(std::move(callback.error()));
    auto callbackFunc = callbacks.find_ref(*callback);
    if (callbackFunc && callbackFunc->get())
        list->set_callback(callbackFunc->get());
    auto fillDown = config.get<bool>("fillDown", false);
    if (!fillDown)
        return std::unexpected(std::move(fillDown.error()));
    list->set_fill_down(*fillDown);
    auto columns = config.get<std::uint64_t>("columns", 1);
    if (!columns)
        return std::unexpected(std::move(columns.error()));
    if (auto updated = list->set_columns(*columns); !updated)
        return std::unexpected(std::move(updated.error()));
    return finish_widget(std::move(list), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::slider_handler(String const& name, Json const& config) {
    struct Slider {
        String grid;
        bool showSpinner;
    } style;
    static constexpr auto SLIDER = json_read_schema(
        read_required("gridImage", &Slider::grid),
        read_defaulted("showSpinner", &Slider::showSpinner, true));
    if (auto result = SLIDER.read_into(config, style); !result)
        return std::unexpected(std::move(result.error()));
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    std::optional<Vec3I> limits;
    if (auto range = fields.find_ref("range")) {
        Vec3I values;
        for (std::size_t i = 0; i < 3; ++i) {
            auto n = range->get().get<std::int64_t>(i);
            if (!n)
                return std::unexpected(std::move(n.error()));
            if (!std::in_range<int>(*n))
                return std::unexpected(GuiException("Slider range out of bounds"));
            values[i] = static_cast<int>(*n);
        }
        limits = values;
    }
    std::optional<ButtonWidget::Images> images;
    if (auto jog = fields.find_ref("jogImages")) {
        using Images = ButtonWidget::Images;
        static constexpr auto JOG = json_read_schema(
            read_required("baseImage", &Images::base),
            read_defaulted("hoverImage", &Images::hover),
            read_defaulted("pressedImage", &Images::pressed),
            read_defaulted("disabledImage", &Images::disabled));
        if (auto result = JOG.read_into(jog->get(), images.emplace()); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto result = SliderBarWidget::create(context, style.grid, style.showSpinner,
                                          batch_->get().defaults(), std::move(images));
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto slider = std::move(*result);
    if (auto applied = apply_common(*slider, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto callback = callback_name(config, name);
    if (!callback)
        return std::unexpected(std::move(callback.error()));
    auto callbackFunc = callbacks.find_ref(*callback);
    if (callbackFunc && callbackFunc->get())
        slider->set_callback(callbackFunc->get());
    if (limits) {
        if (auto set = slider->set_range((*limits)[0], (*limits)[1], (*limits)[2]); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("disabled")) {
        auto disabled = field->get().as<bool>();
        if (!disabled)
            return std::unexpected(std::move(disabled.error()));
        slider->set_enabled(!*disabled);
    }
    return finish_widget(std::move(slider), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::large_char_plate_handler(String const& name, Json const& config) {
    auto callbackFunc = require_callback(callbacks, config, name);
    if (!callbackFunc)
        return std::unexpected(std::move(callbackFunc.error()));
    auto charPlateResult = LargeCharPlateWidget::create(context, callbackFunc->get());
    if (!charPlateResult)
        return std::unexpected(std::move(charPlateResult.error()));
    return apply_and_finish_(std::move(*charPlateResult), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::tab_set_handler(String const& name, Json const& config) {
    TabSetConfig style;
    auto image = [&](std::string_view key, String& target)
        -> std::expected<void, StarException> {
        auto value = config.find(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value)
            return std::unexpected(GuiException::format("Missing tab image: {}", key));
        auto path = (*value)->get().string_ref();
        if (!path)
            return std::unexpected(std::move(path.error()));
        target = path->get();
        return {};
    };
    auto& normal = style.normal;
    if (auto r = image("tabButtonBaseImage", normal.base); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = image("tabButtonHoverImage", normal.hover); !r)
        return std::unexpected(std::move(r.error()));
    using Images = ButtonWidget::Images;
    using json_fields::member_path;
    static constexpr auto STYLE = json_read_schema(
        read_defaulted("tabButtonPressedImage", member_path(&TabSetConfig::normal, &Images::pressed),
                       [](TabSetConfig const& tabs) { return tabs.normal.hover; }),
        read_defaulted("tabButtonBaseImageSelected", member_path(&TabSetConfig::selected, &Images::base),
                       [](TabSetConfig const& tabs) { return tabs.normal.base; }),
        read_defaulted("tabButtonHoverImageSelected", member_path(&TabSetConfig::selected, &Images::hover),
                       [](TabSetConfig const& tabs) { return tabs.normal.hover; }),
        read_defaulted("tabButtonPressedImageSelected",
                       member_path(&TabSetConfig::selected, &Images::pressed),
                       [](TabSetConfig const& tabs) { return tabs.selected.hover; }),
        json_fields::read_if_present("tabButtonPressedOffset", &TabSetConfig::pressedOffset,
                                     [](Json const& value) {
                                         return gui_pair(value).transform([](Vec2I offset) {
                                             return std::optional{offset};
                                         });
                                     }),
        read_defaulted("tabButtonTextOffset", &TabSetConfig::textOffset, {}, gui_pair),
        read_defaulted("tabButtonSpacing", &TabSetConfig::spacing, {}, gui_pair));
    if (auto result = STYLE.read_into(config, style); !result)
        return std::unexpected(std::move(result.error()));
    auto tabSetResult = TabSetWidget::create(context, std::move(style));
    if (!tabSetResult)
        return std::unexpected(std::move(tabSetResult.error()));
    auto tabSet = std::move(*tabSetResult);
    if (auto applied = apply_common(*tabSet, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto tabsConfig = json_detail::require_field(config, "tabs");
    if (!tabsConfig)
        return std::unexpected(std::move(tabsConfig.error()));
    auto tabs = tabsConfig->get().array_ref();
    if (!tabs)
        return std::unexpected(std::move(tabs.error()));
    for (auto const& entry : tabs->get()) {
        auto children = json_detail::require_field(entry, "children");
        if (!children)
            return std::unexpected(std::move(children.error()));
        auto widget = construct_page_(children->get());
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto tabName = json_detail::string_field(entry, "tabName");
        if (!tabName)
            return std::unexpected(std::move(tabName.error()));
        auto tabTitle = json_detail::string_field(entry, "tabTitle");
        if (!tabTitle)
            return std::unexpected(std::move(tabTitle.error()));
        if (auto added = tabSet->add_tab(tabName->get(), std::move(*widget), tabTitle->get(),
                                         batch_->get().defaults());
            !added)
            return std::unexpected(std::move(added.error()));
    }
    return finish_widget(std::move(tabSet), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::widget_handler(String const& name, Json const& config) {
    auto widget = std::make_shared<Widget>(context);
    return apply_and_finish_(std::move(widget), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::container_handler(String const& name, Json const& config) {
    auto widget = widget_handler(name, config);
    if (!widget)
        return widget;
    widget->obj->disable_scissoring();
    widget->obj->mark_as_container();
    return std::move(*widget);
}

static std::expected<int, StarException> layout_spacing(Json const& value) {
    auto spacing = value.as<std::int64_t>();
    if (!spacing)
        return std::unexpected(std::move(spacing.error()));
    if (!std::in_range<int>(*spacing))
        return std::unexpected(WidgetParserException("Layout spacing out of range"));
    return static_cast<int>(*spacing);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::layout_handler(String const& name, Json const& config) {
    auto field = json_detail::require_field(config, "layoutType");
    if (!field)
        return std::unexpected(std::move(field.error()));
    auto typeName = field->get().string_ref();
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    std::string_view type = typeName->get().utf8();
    std::shared_ptr<Widget> widget;
    if (type == "flow") {
        auto spacingConfig = json_detail::require_field(config, "spacing");
        if (!spacingConfig)
            return std::unexpected(std::move(spacingConfig.error()));
        auto components = spacingConfig->get().array_ref();
        if (!components || components->get().size() != 2)
            return std::unexpected(JsonException("Flow layout spacing requires two components"));
        Vec2I spacing;
        for (std::size_t i = 0; i < 2; ++i) {
            auto component = layout_spacing(components->get()[i]);
            if (!component)
                return std::unexpected(std::move(component.error()));
            spacing[i] = *component;
        }
        auto wrap = config.get<bool>("wrap", true);
        if (!wrap)
            return std::unexpected(std::move(wrap.error()));
        auto flow = std::make_shared<FlowLayout>(context);
        flow->set_spacing(spacing);
        flow->set_wrapping(*wrap);
        widget = std::move(flow);
    } else if (type == "vertical") {
        VerticalLayoutConfig layout;
        auto anchors = widget_anchors(config, layout.verticalAnchor);
        if (!anchors)
            return std::unexpected(std::move(anchors.error()));
        layout.horizontalAnchor = anchors->first;
        layout.verticalAnchor = anchors->second;
        auto spacing = config.find("spacing");
        if (!spacing)
            return std::unexpected(std::move(spacing.error()));
        if (*spacing && !(*spacing)->get().is_null()) {
            auto value = layout_spacing((*spacing)->get());
            if (!value)
                return std::unexpected(std::move(value.error()));
            layout.verticalSpacing = *value;
        }
        auto fillDown = config.get<bool>("fillDown", layout.fillDown);
        if (!fillDown)
            return std::unexpected(std::move(fillDown.error()));
        layout.fillDown = *fillDown;
        widget = std::make_shared<VerticalLayout>(context, layout);
    } else if (type == "basic") {
        widget = std::make_shared<Layout>(context);
    } else {
        return std::unexpected(
            WidgetParserException::
                format("Invalid layout type {}. Options are basic, flow, vertical.", type));
    }
    if (auto applied = apply_common(*widget, config); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto updated = widget->update(0); !updated)
        return std::unexpected(std::move(updated.error()));
    return finish_widget(std::move(widget), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::canvas_handler(String const& name, Json const& config) {
    auto canvasResult = CanvasWidget::create(context);
    if (!canvasResult)
        return std::unexpected(std::move(canvasResult.error()));
    auto canvas = std::move(*canvasResult);
    struct Capture {
        bool keyboard, mouse;
    } capture;
    static constexpr auto CAPTURE = json_read_schema(
        read_defaulted("captureKeyboardEvents", &Capture::keyboard),
        read_defaulted("captureMouseEvents", &Capture::mouse));
    if (auto result = CAPTURE.read_into(config, capture); !result)
        return std::unexpected(std::move(result.error()));
    canvas->set_capture_keyboard_events(capture.keyboard);
    canvas->set_capture_mouse_events(capture.mouse);
    auto ignoreInterfaceScale = config.get<bool>("ignoreInterfaceScale", false);
    if (!ignoreInterfaceScale)
        return std::unexpected(std::move(ignoreInterfaceScale.error()));
    canvas->set_ignore_interface_scale(*ignoreInterfaceScale);
    return apply_and_finish_(std::move(canvas), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::fuel_gauge_handler(String const& name, Json const& config) {
    auto fuelGaugeResult = FuelWidget::create(context);
    if (!fuelGaugeResult)
        return std::unexpected(std::move(fuelGaugeResult.error()));
    return apply_and_finish_(std::move(*fuelGaugeResult), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::progress_handler(String const& name, Json const& config) {
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    String const empty;
    auto image = [&](std::string_view key)
        -> std::expected<std::reference_wrapper<String const>, StarException> {
        if (auto field = fields.find_ref(key))
            return field->get().string_ref();
        return std::cref(empty);
    };
    auto background = image("background");
    if (!background)
        return std::unexpected(std::move(background.error()));
    auto overlay = image("overlay");
    if (!overlay)
        return std::unexpected(std::move(overlay.error()));
    auto progressConfig = json_detail::require_field(config, "progressSet");
    if (!progressConfig)
        return std::unexpected(std::move(progressConfig.error()));
    auto progressSet = parse_image_stretch_set(progressConfig->get());
    if (!progressSet)
        return std::unexpected(std::move(progressSet.error()));
    auto direction = parse_gui_direction(config);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    auto progressResult =
        ProgressWidget::create(context, *background, *overlay, std::move(*progressSet), *direction);
    if (!progressResult)
        return std::unexpected(std::move(progressResult.error()));
    auto progress = std::move(*progressResult);
    if (auto applied = apply_common(*progress, config); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto barColor = fields.find_ref("barColor")) {
        auto color = json_decode<Color>(barColor->get());
        if (!color)
            return std::unexpected(std::move(color.error()));
        progress->set_color(*color);
    }
    float maxLevel = 1;
    if (auto maximum = fields.find_ref("max")) {
        auto level = maximum->get().as<float>();
        if (!level)
            return std::unexpected(std::move(level.error()));
        if (!is_finite(*level))
            return std::unexpected(WidgetParserException("Invalid progress maximum"));
        maxLevel = *level;
        progress->set_max_progress_level(*level);
    }
    if (auto initial = fields.find_ref("initial")) {
        auto level = initial->get().as<float>();
        if (!level)
            return std::unexpected(std::move(level.error()));
        if (!is_finite(*level) || (maxLevel > 0 && !is_finite(*level / maxLevel)))
            return std::unexpected(WidgetParserException("Invalid initial progress"));
        progress->set_current_progress_level(*level);
    }
    return finish_widget(std::move(progress), name, config);
}

std::expected<std::shared_ptr<Widget>, StarException>
WidgetParser::construct_page_(Json const& children) {
    auto page = std::make_shared<Widget>(context);
    if (auto result = construct_impl(children, *page); !result)
        return std::unexpected(std::move(result.error()));
    page->determine_size_from_children();
    return page;
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::stack_handler(String const& name, Json const& config) {
    auto stack = std::make_shared<StackWidget>(context);
    auto pages = config.find("stack");
    if (!pages)
        return std::unexpected(std::move(pages.error()));
    if (*pages) {
        auto stackList = (*pages)->get().array_ref();
        if (!stackList)
            return std::unexpected(std::move(stackList.error()));
        for (auto const& widgetCfg : stackList->get()) {
            auto page = construct_page_(widgetCfg);
            if (!page)
                return std::unexpected(std::move(page.error()));
            if (auto added =
                    stack->add_child(Star::to_string(stack->num_children()), std::move(*page));
                !added)
                return std::unexpected(std::move(added.error()));
        }
    }
    stack->determine_size_from_children();
    return apply_and_finish_(std::move(stack), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::scroll_area_handler(String const& name, Json const& config) {
    auto& defaults = batch_->get().defaults();
    auto scrollAreaResult = ScrollArea::create(context, defaults, config);
    if (!scrollAreaResult)
        return std::unexpected(std::move(scrollAreaResult.error()));
    auto scrollArea = std::move(*scrollAreaResult);
    auto children = config.find("children");
    if (!children)
        return std::unexpected(std::move(children.error()));
    if (*children) {
        if (auto constructed = construct_impl((*children)->get(), *scrollArea); !constructed)
            return std::unexpected(std::move(constructed.error()));
    }
    auto horizontal = config.find("horizontalScroll");
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    if (*horizontal) {
        auto enabled = (*horizontal)->get().as<bool>();
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        scrollArea->set_horizontal_scroll(*enabled);
    }
    auto vertical = config.find("verticalScroll");
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    if (*vertical) {
        auto enabled = (*vertical)->get().as<bool>();
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        scrollArea->set_vertical_scroll(*enabled);
    }
    auto updatesChildren = config.get<bool>("updatesChildren", false);
    if (!updatesChildren)
        return std::unexpected(std::move(updatesChildren.error()));
    scrollArea->set_updates_children(*updatesChildren);
    if (auto applied = apply_common(*scrollArea, config, false); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget(std::move(scrollArea), name, config);
}

std::expected<void, StarException> WidgetParser::apply_common(Widget& widget, Json const& config,
                                                              bool getChildren) {
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    auto boolean = [&](std::string_view key, bool fallback) -> std::expected<bool, StarException> {
        auto field = fields.find_ref(key);
        if (!field || field->get().is_null())
            return fallback;
        return field->get().as<bool>();
    };
    if (auto rectConfig = fields.find_ref("rect")) {
        auto rect = gui_rect(rectConfig->get());
        if (!rect)
            return std::unexpected(std::move(rect.error()));
        widget.set_position(rect->min());
        widget.set_size(rect->size());
    } else {
        if (auto sizeConfig = fields.find_ref("size")) {
            auto size = gui_pair(sizeConfig->get());
            if (!size)
                return std::unexpected(std::move(size.error()));
            widget.set_size(*size);
        }
        if (auto positionConfig = fields.find_ref("position")) {
            auto position = gui_pair(positionConfig->get());
            if (!position)
                return std::unexpected(std::move(position.error()));
            widget.set_position(*position);
        }
    }
    if (auto visible = fields.find_ref("visible")) {
        auto value = visible->get().as<bool>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (auto applied = widget.set_visibility(*value); !applied)
            return applied;
    }
    auto focus = boolean("focus", false);
    if (!focus)
        return std::unexpected(std::move(focus.error()));
    if (*focus) {
        if (auto focused = widget.focus(); !focused)
            return focused;
    }
    if (auto data = fields.find_ref("data"))
        widget.set_data(data->get());
    auto scissoring = boolean("scissoring", true);
    if (!scissoring)
        return std::unexpected(std::move(scissoring.error()));
    if (!*scissoring)
        widget.disable_scissoring();
    auto mouseTransparent = boolean("mouseTransparent", false);
    if (!mouseTransparent)
        return std::unexpected(std::move(mouseTransparent.error()));
    widget.set_mouse_transparent(*mouseTransparent);
    if (getChildren) {
        if (auto children = fields.find_ref("children"))
            return construct_impl(children->get(), widget);
    }
    return {};
}

std::expected<ImageStretchSet, StarException>
WidgetParser::parse_image_stretch_set(Json const& config) {
    ImageStretchSet result;
    if (auto paths = result.set_images(config, ImageStretchSet::NullImage::Reject); !paths)
        return std::unexpected(std::move(paths.error()));
    auto field = config.find("type");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (*field) {
        auto type = (*field)->get().string_ref();
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (type->get() == "repeat")
            result.type = ImageStretchSet::ImageStretchType::Repeat;
        else if (type->get() != "stretch")
            return std::unexpected(
                WidgetParserException::format("Could not parse Image Stretch Set, unknown type: {}",
                                              type->get()));
    }
    return result;
}

}  // namespace Star
