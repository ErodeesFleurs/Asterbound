import std;
import star.json;
import star.json_extra;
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
import star.id_map;
import star.rpc_promise;
import star.strong_typedef;
import star.a_star;
import star.ordered_set;
import star.random;
import star.periodic_function;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.lua_root;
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
import star.pane;
import star.button_group;
import star.button_widget;
import star.canvas_widget;
import star.image_widget;
import star.image_stretch_widget;
import star.uuid;
import star.item_descriptor;
import star.particle;
import star.animated_part_set;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.portrait_widget;
import star.fuel_widget;
import star.progress_widget;
import star.label_widget;
import star.large_char_plate_widget;
import star.text_box_widget;
import star.animation;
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

import star.image_metadata_database;

import star.algorithm;
namespace Star {

WidgetConstructResult::WidgetConstructResult() : zlevel() {}

WidgetConstructResult::WidgetConstructResult(std::shared_ptr<Widget> obj, String const& name,
                                             float zlevel)
    : obj(std::move(obj)),
      name(name),
      zlevel(zlevel) {}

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

// Recursive handlers share a batch, but a new public parse (including a reentrant
// one) never inherits assets from a previous parse on the same reader.
class WidgetParser::ButtonBatch {
    WidgetParser& parser_;
    std::optional<std::reference_wrapper<ButtonBatch>> previous_;
    std::optional<ButtonWidget::Defaults> defaults_;
public:
    std::vector<std::reference_wrapper<String const>> includes;
    unsigned depth{};
    explicit ButtonBatch(WidgetParser& parser)
        : parser_(parser),
          previous_(std::exchange(parser.buttonBatch_, std::ref(*this))) {}
    ~ButtonBatch() {
        parser_.buttonBatch_ = previous_;
    }

    ButtonWidget::Defaults& defaults() {
        if (!defaults_)
            defaults_.emplace();
        return *defaults_;
    }
};

std::expected<void, StarException> WidgetParser::construct(Json const& config, Widget& widget) {
    return construct_root_(config, widget, !buttonBatch_);
}

std::expected<void, StarException> WidgetParser::construct_temporary(Json const& config,
                                                                     Widget& widget) {
    return construct_root_(config, widget, false);
}

std::expected<void, StarException> WidgetParser::construct_root_(Json const& config, Widget& widget,
                                                                 bool retainOwner) {
    ButtonBatch batch(*this);
    auto previous = std::exchange(ownerPane_, as<Pane>(widget.weak_from_this().lock()));
    auto result = construct_impl(config, widget);
    // Later Lua additions belong to the last successful persistent root, not a tooltip.
    if (!retainOwner || !result)
        ownerPane_ = std::move(previous);
    return result;
}

std::expected<void, StarException> WidgetParser::construct_impl(Json const& config,
                                                                Widget& widget) {
    List<WidgetConstructResult> widgets;
    if (auto collected = collect_widgets_(config, widgets); !collected)
        return collected;
    std::sort(widgets.begin(), widgets.end(),
              [](WidgetConstructResult const& a, WidgetConstructResult const& b) {
                  if (a.zlevel == b.zlevel)
                      return a.obj->position() < b.obj->position();
                  return a.zlevel < b.zlevel;
              });
    for (auto const& res : widgets) {
        auto added = widget.add_child(res.name, res.obj);
        if (!added)
            return std::unexpected(std::move(added.error()));
        auto focused = res.obj->has_focus();
        if (!focused)
            return std::unexpected(std::move(focused.error()));
        if (!*focused)
            continue;
        if (auto pane = ownerPane_.lock()) {
            auto focus = pane->set_focus(*res.obj);
            if (!focus)
                return std::unexpected(std::move(focus.error()));
        }
    }
    return {};
}

std::expected<std::shared_ptr<Widget>, StarException>
WidgetParser::make_single(String const& name, Json const& config) {
    ButtonBatch batch(*this);
    auto type = config.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto result = dispatch(*type, name, config);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::move(result->obj);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::finish_widget_(std::shared_ptr<Widget> widget, String const& name,
                             Json const& config) {
    auto level = config.get_float("zlevel", 0);
    if (!level)
        return std::unexpected(std::move(level.error()));
    return WidgetConstructResult(std::move(widget), name, *level);
}

std::expected<void, StarException>
WidgetParser::collect_widgets_(Json const& config, List<WidgetConstructResult>& widgets) {
    auto& batch = buttonBatch_->get();
    constexpr unsigned MAX_LAYOUT_DEPTH{128};
    if (batch.depth >= MAX_LAYOUT_DEPTH)
        return std::unexpected(WidgetParserException("GUI layout nesting limit exceeded"));
    ++batch.depth;
    auto leave = make_scope_exit([&] { --batch.depth; });

    auto add = [&](String const& type, String const& name,
                   Json const& member) -> std::expected<void, StarException> {
        if (type == "include") {
            auto file = member.get_string("file");
            if (!file)
                return std::unexpected(std::move(file.error()));
            for (auto const& active : batch.includes)
                if (active.get() == *file)
                    return std::unexpected(
                        WidgetParserException::format("Circular GUI include: {}", *file));
            auto assets = context.root().assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto included = (*assets)->json(*file);
            if (!included)
                return std::unexpected(std::move(included.error()));
            batch.includes.emplace_back(*file);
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
        if (batch.includes.empty())
            widgets.reserve(members->get().size());
        for (auto const& [name, member] : members->get()) {
            auto type = member.get_string("type");
            if (!type)
                return std::unexpected(std::move(type.error()));
            if (auto added = add(*type, name, member); !added)
                return added;
        }
    } else if (config.is_type(Json::Type::Array)) {
        auto members = config.array_ref();
        if (!members)
            return std::unexpected(std::move(members.error()));
        if (batch.includes.empty())
            widgets.reserve(members->get().size());
        for (auto const& member : members->get()) {
            if (!member.is_type(Json::Type::Object))
                return std::unexpected(
                    WidgetParserException("Malformed gui json: member configuration is not a map"));
            auto type = member.get_string("type");
            if (!type)
                return std::unexpected(std::move(type.error()));
            auto name = member.get_string("name");
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (auto added = add(*type, *name, member); !added)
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
        auto base = config.get_string("base");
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
        return std::unexpected(std::move(button.error()));
    (*button)->set_callback(callback);
    auto setup = (*button)->set_images(std::move(normal), std::move(selected), defaults);
    if (!setup)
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
        auto value = json_to_vec2i(offset->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.set_pressed_offset(*value);
    }
    return {};
}

std::expected<void, StarException> apply_button_font(ButtonWidget& button, JsonObject const& fields,
                                                     ButtonKind kind) {
    if (auto fontSize = fields.find_ref("fontSize")) {
        auto size = fontSize->get().to_int();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (*size < 0 || !std::in_range<int>(*size))
            return std::unexpected(
                WidgetParserException::format("Button fontSize {} out of range", *size));
        button.set_font_size(static_cast<int>(*size));
    }
    if (kind != ButtonKind::Radio) {
        if (auto directives = fields.find_ref("fontDirectives")) {
            auto value = directives->get().to_string();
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
            auto color = json_to_color(value->get());
            if (!color)
                return std::unexpected(std::move(color.error()));
            (button.*setter)(*color);
        }
    }
    return {};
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
        auto value = json_to_vec2i(offset->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.set_text_offset(*value);
    }
    for (auto [key, setter] :
         {std::pair{"checkable", &ButtonWidget::set_checkable},
          std::pair{"sustainCallbackOnDownHold", &ButtonWidget::set_sustain_callback_on_down_hold},
          std::pair{"checked", &ButtonWidget::set_checked}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto value = field->get().to_bool();
            if (!value)
                return std::unexpected(std::move(value.error()));
            (button.*setter)(*value);
        }
    }
    auto align = config.get_string("textAlign", "center");
    if (!align)
        return std::unexpected(std::move(align.error()));
    if (*align == "right")
        button.set_text_align(HorizontalAnchor::RightAnchor);
    else if (*align == "center")
        button.set_text_align(HorizontalAnchor::HMidAnchor);
    else if (*align == "left")
        button.set_text_align(HorizontalAnchor::LeftAnchor);
    else
        return std::unexpected(
            WidgetParserException::format("Malformed gui json, expected textAlign to be left, "
                                          "right, or center, got {}",
                                          *align));
    if (auto font = apply_button_font(button, fields, kind); !font)
        return font;
    if (auto disabled = fields.find_ref("disabled")) {
        auto value = disabled->get().to_bool();
        if (!value)
            return std::unexpected(std::move(value.error()));
        button.set_enabled(!*value);
    }
    return {};
}
}  // namespace

std::expected<WidgetConstructResult, StarException>
WidgetParser::button_handler(String const& name, Json const& config) {
    auto invisible = config.get_bool("invisible", false);
    if (!invisible)
        return std::unexpected(std::move(invisible.error()));
    auto kind = *invisible ? ButtonKind::Invisible : ButtonKind::Ordinary;
    auto images = button_images(config, kind);
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto callbackFunc = require_callback(callbacks, config, name);
    if (!callbackFunc)
        return std::unexpected(std::move(callbackFunc.error()));
    auto button = create_button(context, buttonBatch_->get().defaults(), callbackFunc->get(),
                                std::move(images->normal), std::move(images->selected));
    if (!button)
        return std::unexpected(std::move(button.error()));
    if (auto applied = apply_common_(**button, config); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto styled = apply_button_options(**button, config, kind); !styled)
        return std::unexpected(std::move(styled.error()));
    return finish_widget_(std::move(*button), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::image_handler(String const& name, Json const& config) {
    auto imageResult = ImageWidget::create(context);
    if (!imageResult)
        return std::unexpected(std::move(imageResult.error()));
    auto image = std::move(*imageResult);
    if (auto applied = apply_common_(*image, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    if (auto file = fields.find_ref("file")) {
        auto path = file->get().string_ref();
        if (!path)
            return std::unexpected(std::move(path.error()));
        if (auto set = image->set_image(path->get()); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("drawables")) {
        auto configs = field->get().array_ref();
        if (!configs)
            return std::unexpected(std::move(configs.error()));
        auto metadata = context.root().image_metadata_database();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        List<Drawable> drawables;
        drawables.reserve(configs->get().size());
        for (auto const& drawableConfig : configs->get()) {
            auto drawable = Drawable::create(**metadata, drawableConfig);
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            drawables.push_back(std::move(*drawable));
        }
        if (auto set = image->set_drawables(std::move(drawables)); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("scale")) {
        auto scale = field->get().to_float();
        if (!scale)
            return std::unexpected(std::move(scale.error()));
        if (auto set = image->set_scale(*scale); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("rotation")) {
        auto rotation = field->get().to_float();
        if (!rotation)
            return std::unexpected(std::move(rotation.error()));
        if (auto set = image->set_rotation(*rotation); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("centered")) {
        auto centered = field->get().to_bool();
        if (!centered)
            return std::unexpected(std::move(centered.error()));
        if (auto set = image->set_centered(*centered); !set)
            return std::unexpected(std::move(set.error()));
    }
    bool trim = image->centered();
    if (auto field = fields.find_ref("trim")) {
        auto value = field->get().to_bool();
        if (!value)
            return std::unexpected(std::move(value.error()));
        trim = *value;
    }
    if (auto set = image->set_trim(trim); !set)
        return std::unexpected(std::move(set.error()));
    if (auto field = fields.find_ref("offset")) {
        auto offset = json_to_vec2i(field->get());
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        image->set_offset(*offset);
    }
    for (auto [key, setter] : {std::pair{"maxSize", &ImageWidget::set_max_size},
                               std::pair{"minSize", &ImageWidget::set_min_size}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto size = json_to_vec2i(field->get());
            if (!size)
                return std::unexpected(std::move(size.error()));
            if (auto set = ((*image).*setter)(*size); !set)
                return std::unexpected(std::move(set.error()));
        }
    }
    return finish_widget_(std::move(image), name, config);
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
    auto stretchConfig = config.get("stretchSet");
    if (!stretchConfig)
        return std::unexpected(std::move(stretchConfig.error()));
    auto stretchSet = parse_image_stretch_set(*stretchConfig);
    if (!stretchSet)
        return std::unexpected(std::move(stretchSet.error()));
    auto direction = parse_gui_direction(config);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    auto imageStretchResult =
        ImageStretchWidget::create(context, std::move(*stretchSet), *direction);
    if (!imageStretchResult)
        return std::unexpected(std::move(imageStretchResult.error()));
    auto imageStretch = std::move(*imageStretchResult);
    if (auto applied = apply_common_(*imageStretch, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(imageStretch), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::spinner_handler(String const& name, Json const& config) {
    auto container = std::make_shared<Widget>(context);
    if (auto applied = apply_common_(*container, config); !applied)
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
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto metadata = context.root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto spinner = (*assets)->json("/interface.config:spinner");
    if (!spinner)
        return std::unexpected(std::move(spinner.error()));
    auto leftBase = spinner->get_string("leftBase");
    if (!leftBase)
        return std::unexpected(std::move(leftBase.error()));
    auto leftHover = spinner->get_string("leftHover");
    if (!leftHover)
        return std::unexpected(std::move(leftHover.error()));
    auto rightBase = spinner->get_string("rightBase");
    if (!rightBase)
        return std::unexpected(std::move(rightBase.error()));
    auto rightHover = spinner->get_string("rightHover");
    if (!rightHover)
        return std::unexpected(std::move(rightHover.error()));
    auto imageSize = (*metadata)->image_size(*leftBase);
    if (!imageSize)
        return std::unexpected(std::move(imageSize.error()));
    auto padding = spinner->get_int("defaultPadding");
    if (!padding)
        return std::unexpected(std::move(padding.error()));
    auto upOffset = config.get_float("upOffset", static_cast<float>((*imageSize)[0]) + *padding);
    if (!upOffset)
        return std::unexpected(std::move(upOffset.error()));
    auto leftBaseImage = config.get_string("leftBase", std::move(*leftBase));
    if (!leftBaseImage)
        return std::unexpected(std::move(leftBaseImage.error()));
    auto leftHoverImage = config.get_string("leftHover", std::move(*leftHover));
    if (!leftHoverImage)
        return std::unexpected(std::move(leftHoverImage.error()));
    auto rightBaseImage = config.get_string("rightBase", std::move(*rightBase));
    if (!rightBaseImage)
        return std::unexpected(std::move(rightBaseImage.error()));
    auto rightHoverImage = config.get_string("rightHover", std::move(*rightHover));
    if (!rightHoverImage)
        return std::unexpected(std::move(rightHoverImage.error()));
    auto& defaults = buttonBatch_->get().defaults();
    auto downResult =
        create_button(context, defaults, callbackDown->get(),
                      {std::move(*leftBaseImage), std::move(*leftHoverImage), {}, {}});
    if (!downResult)
        return std::unexpected(std::move(downResult.error()));
    auto down = std::move(*downResult);
    auto upResult =
        create_button(context, defaults, callbackUp->get(),
                      {std::move(*rightBaseImage), std::move(*rightHoverImage), {}, {}});
    if (!upResult)
        return std::unexpected(std::move(upResult.error()));
    auto up = std::move(*upResult);
    up->set_position(up->position() + Vec2I(*upOffset, 0));
    auto result2 = container->add_child("down", down);
    if (!result2)
        return std::unexpected(std::move(result2.error()));
    auto result3 = container->add_child("up", up);
    if (!result3)
        return std::unexpected(std::move(result3.error()));
    container->disable_scissoring();
    container->mark_as_container();
    container->determine_size_from_children();
    return finish_widget_(std::move(container), name, config);
}

namespace {
std::expected<std::shared_ptr<ButtonWidget>, StarException>
create_radio_button(GuiContext& context, std::shared_ptr<ButtonGroupWidget> const& group,
                    Json const& config, ButtonImages const& images,
                    ButtonWidget::Defaults& defaults) {
    auto overlay = config.get_string("image", "");
    if (!overlay)
        return std::unexpected(std::move(overlay.error()));
    auto id = config.get_int("id", ButtonGroup::NO_BUTTON);
    if (!id)
        return std::unexpected(std::move(id.error()));
    if (!std::in_range<int>(*id))
        return std::unexpected(
            WidgetParserException::format("Radio button id {} out of range", *id));
    auto created = ButtonWidget::create(context, defaults);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto& button = **created;
    if (auto joined = button.set_button_group(group, static_cast<int>(*id)); !joined)
        return std::unexpected(std::move(joined.error()));
    auto paths = button_images(config, ButtonKind::Radio, images);
    if (!paths)
        return std::unexpected(std::move(paths.error()));
    auto setup = button.set_images(std::move(paths->normal), std::move(paths->selected), defaults);
    if (!setup)
        return std::unexpected(std::move(setup.error()));
    button.set_overlay_image(*overlay);
    auto disabled = config.get_bool("disabled", false);
    if (!disabled)
        return std::unexpected(std::move(disabled.error()));
    if (*disabled)
        button.disable();
    auto selected = config.get_bool("selected", false);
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
    if (auto applied = apply_common_(*buttonGroup, config); !applied)
        return std::unexpected(std::move(applied.error()));
    buttonGroup->mark_as_container();
    buttonGroup->disable_scissoring();
    auto toggle = config.get_bool("toggleMode", false);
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
    auto& defaults = buttonBatch_->get().defaults();
    for (auto const& buttonConfig : buttons->get()) {
        auto button = create_radio_button(context, buttonGroup, buttonConfig, *images, defaults);
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (auto applied = apply_common_(**button, buttonConfig); !applied)
            return std::unexpected(std::move(applied.error()));
        auto added = buttonGroup->add_child(Star::to_string((*button)->button_group_id()), *button);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    // Install only after loading every button to avoid callbacks during parsing.
    buttonGroup->set_callback(callbackFunc->get());
    return finish_widget_(std::move(buttonGroup), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::portrait_handler(String const& name, Json const& config) {
    auto portraitResult = PortraitWidget::create(context);
    if (!portraitResult)
        return std::unexpected(std::move(portraitResult.error()));
    auto portrait = std::move(*portraitResult);
    auto hasMode = config.contains("portraitMode");
    if (!hasMode)
        return std::unexpected(std::move(hasMode.error()));
    if (*hasMode) {
        auto modeName = config.get_string("portraitMode");
        if (!modeName)
            return std::unexpected(std::move(modeName.error()));
        auto mode = enum_value<PORTRAIT_MODE_NAMES>(*modeName);
        if (!mode)
            return std::unexpected(std::move(mode.error()));
        auto changedMode = portrait->set_mode(*mode);
        if (!changedMode)
            return std::unexpected(std::move(changedMode.error()));
    }
    auto has1 = config.contains("renderHumanoid");
    if (!has1)
        return std::unexpected(std::move(has1.error()));
    if (*has1) {
        auto value1 = config.get_bool("renderHumanoid");
        if (!value1)
            return std::unexpected(std::move(value1.error()));
        portrait->set_render_humanoid(*value1);
    }
    auto scale = config.get_float("scale", 1);
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    auto changedScale = portrait->set_scale(*scale);
    if (!changedScale)
        return std::unexpected(std::move(changedScale.error()));
    if (auto applied = apply_common_(*portrait, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(portrait), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::textbox_handler(String const& name, Json const& config) {
    auto callbackFunc = require_callback(callbacks, config, name);
    if (!callbackFunc)
        return std::unexpected(std::move(callbackFunc.error()));
    auto initialText = config.get_string("value", "");
    if (!initialText)
        return std::unexpected(std::move(initialText.error()));
    auto hintText = config.get_string("hint", "");
    if (!hintText)
        return std::unexpected(std::move(hintText.error()));
    auto textboxResult =
        TextBoxWidget::create(context, *initialText, *hintText, callbackFunc->get());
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
    auto hAnchor = config.get_string("textAlign", "left");
    if (!hAnchor)
        return std::unexpected(std::move(hAnchor.error()));
    if (*hAnchor == "right")
        textbox->set_text_align(HorizontalAnchor::RightAnchor);
    else if (*hAnchor == "center")
        textbox->set_text_align(HorizontalAnchor::HMidAnchor);
    else if (*hAnchor != "left")
        return std::unexpected(
            WidgetParserException::format("Malformed gui json, expected textAlign to be left, "
                                          "right, or center, got {}",
                                          *hAnchor));
    if (auto field = fields.find_ref("fontSize")) {
        auto size = field->get().to_int();
        if (!size)
            return std::unexpected(std::move(size.error()));
        textbox->set_font_size(*size);
    }
    if (auto field = fields.find_ref("color")) {
        auto color = json_to_color(field->get());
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
        auto border = field->get().to_bool();
        if (!border)
            return std::unexpected(std::move(border.error()));
        textbox->set_draw_border(*border);
    }
    if (auto field = fields.find_ref("maxWidth")) {
        auto width = field->get().to_int();
        if (!width)
            return std::unexpected(std::move(width.error()));
        textbox->set_max_width(*width);
    }
    if (auto field = fields.find_ref("regex")) {
        auto regex = field->get().string_ref();
        if (!regex)
            return std::unexpected(std::move(regex.error()));
        textbox->set_regex(regex->get());
    }
    if (auto field = fields.find_ref("hidden")) {
        auto hidden = field->get().to_bool();
        if (!hidden)
            return std::unexpected(std::move(hidden.error()));
        textbox->set_hidden(*hidden);
    }
    if (auto applied = apply_common_(*textbox, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(textbox), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::label_handler(String const& name, Json const& config) {
    auto text = config.get_string("value", "");
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    Color color = Color::PALETTE_WHITE;
    if (auto field = fields.find_ref("color")) {
        auto value = json_to_color(field->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        color = *value;
    }
    auto anchors = widget_anchors(config, VerticalAnchor::BottomAnchor);
    if (!anchors)
        return std::unexpected(std::move(anchors.error()));
    auto labelResult = LabelWidget::create(context, *text, color, anchors->first, anchors->second);
    if (!labelResult)
        return std::unexpected(std::move(labelResult.error()));
    auto label = std::move(*labelResult);
    if (auto applied = apply_common_(*label, config); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto field = fields.find_ref("fontSize")) {
        auto size = field->get().to_int();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (auto set = label->set_font_size(*size); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("wrapWidth")) {
        auto width = field->get().to_int();
        if (!width)
            return std::unexpected(std::move(width.error()));
        if (auto set = label->set_wrap_width(*width); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("charLimit")) {
        auto limit = field->get().to_int();
        if (!limit)
            return std::unexpected(std::move(limit.error()));
        if (auto set = label->set_text_char_limit(*limit); !set)
            return std::unexpected(std::move(set.error()));
    }
    if (auto field = fields.find_ref("lineSpacing")) {
        auto spacing = field->get().to_float();
        if (!spacing)
            return std::unexpected(std::move(spacing.error()));
        if (auto set = label->set_line_spacing(*spacing); !set)
            return std::unexpected(std::move(set.error()));
    }
    for (auto [key, setter] : {std::pair{"directives", &LabelWidget::set_directives},
                               std::pair{"font", &LabelWidget::set_font}}) {
        if (auto field = fields.find_ref(std::string_view(key))) {
            auto value = field->get().string_ref();
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (auto set = ((*label).*setter)(value->get()); !set)
                return std::unexpected(std::move(set.error()));
        }
    }
    return finish_widget_(std::move(label), name, config);
}

namespace {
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
    auto backingImage = config.get_string("backingImage", "");
    if (!backingImage)
        return std::unexpected(std::move(backingImage.error()));
    auto names = item_callback_names(config, name);
    if (!names)
        return std::unexpected(std::move(names.error()));
    auto itemSlotResult = ItemSlotWidget::create(context, std::shared_ptr<Item>(), *backingImage);
    if (!itemSlotResult)
        return std::unexpected(std::move(itemSlotResult.error()));
    auto itemSlot = std::move(*itemSlotResult);
    if (auto bound = bind_item_callbacks(*itemSlot, "itemSlot", callbacks, *names); !bound)
        return std::unexpected(std::move(bound.error()));
    auto showFull = config.get_bool("showBackingImageWhenFull", false);
    if (!showFull)
        return std::unexpected(std::move(showFull.error()));
    auto showEmpty = config.get_bool("showBackingImageWhenEmpty", true);
    if (!showEmpty)
        return std::unexpected(std::move(showEmpty.error()));
    itemSlot->set_backing_image_affinity(*showFull, *showEmpty);
    auto showDurability = config.get_bool("showDurability", false);
    if (!showDurability)
        return std::unexpected(std::move(showDurability.error()));
    itemSlot->show_durability(*showDurability);
    auto showCount = config.get_bool("showCount", true);
    if (!showCount)
        return std::unexpected(std::move(showCount.error()));
    itemSlot->show_count(*showCount);
    auto showRarity = config.get_bool("showRarity", true);
    if (!showRarity)
        return std::unexpected(std::move(showRarity.error()));
    itemSlot->show_rarity(*showRarity);
    if (auto applied = apply_common_(*itemSlot, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(itemSlot), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::item_grid_handler(String const& name, Json const& config) {
    auto dimensionsConfig = config.get("dimensions");
    if (!dimensionsConfig)
        return std::unexpected(std::move(dimensionsConfig.error()));
    auto dimensions = json_to_vec2i(*dimensionsConfig);
    if (!dimensions)
        return std::unexpected(std::move(dimensions.error()));
    Vec2I rowSpacing;
    Vec2I columnSpacing;
    auto spacingConfig = config.find("spacing");
    if (!spacingConfig)
        return std::unexpected(std::move(spacingConfig.error()));
    if (*spacingConfig) {
        auto spacing = json_to_vec2i((*spacingConfig)->get());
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
        auto row = json_to_vec2i(*rowConfig);
        if (!row)
            return std::unexpected(std::move(row.error()));
        auto column = json_to_vec2i(*columnConfig);
        if (!column)
            return std::unexpected(std::move(column.error()));
        rowSpacing = *row;
        columnSpacing = *column;
    }
    auto names = item_callback_names(config, name);
    if (!names)
        return std::unexpected(std::move(names.error()));
    auto slotOffset = config.get_int("slotOffset", 0);
    if (!slotOffset)
        return std::unexpected(std::move(slotOffset.error()));
    auto backingImage = config.get_string("backingImage", "");
    if (!backingImage)
        return std::unexpected(std::move(backingImage.error()));
    auto itemGridResult =
        ItemGridWidget::create(context, std::shared_ptr<ItemBag const>(), *dimensions, rowSpacing,
                               columnSpacing, *backingImage, *slotOffset);
    if (!itemGridResult)
        return std::unexpected(std::move(itemGridResult.error()));
    auto itemGrid = std::move(*itemGridResult);
    auto showFull = config.get_bool("showBackingImageWhenFull", false);
    if (!showFull)
        return std::unexpected(std::move(showFull.error()));
    auto showEmpty = config.get_bool("showBackingImageWhenEmpty", true);
    if (!showEmpty)
        return std::unexpected(std::move(showEmpty.error()));
    auto backingAffinity = itemGrid->set_backing_image_affinity(*showFull, *showEmpty);
    if (!backingAffinity)
        return std::unexpected(std::move(backingAffinity.error()));
    auto durability = config.get_bool("showDurability", false);
    if (!durability)
        return std::unexpected(std::move(durability.error()));
    auto showDurability = itemGrid->show_durability(*durability);
    if (!showDurability)
        return std::unexpected(std::move(showDurability.error()));
    if (auto bound = bind_item_callbacks(*itemGrid, "itemGrid", callbacks, *names); !bound)
        return std::unexpected(std::move(bound.error()));
    if (auto applied = apply_common_(*itemGrid, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(itemGrid), name, config);
}

std::expected<WidgetConstructResult, StarException> WidgetParser::list_handler(String const& name,
                                                                               Json const& config) {
    auto schema = config.get("schema");
    if (!schema)
        return std::unexpected(std::move(schema.error()));
    auto listResult = ListWidget::create(context, *schema);
    if (!listResult)
        return std::unexpected(std::move(listResult.error()));
    auto list = std::move(*listResult);
    if (auto applied = apply_common_(*list, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto callback = callback_name(config, name);
    if (!callback)
        return std::unexpected(std::move(callback.error()));
    auto callbackFunc = callbacks.find_ref(*callback);
    if (callbackFunc && callbackFunc->get())
        list->set_callback(callbackFunc->get());
    auto fillDown = config.get_bool("fillDown", false);
    if (!fillDown)
        return std::unexpected(std::move(fillDown.error()));
    list->set_fill_down(*fillDown);
    auto columns = config.get_uint("columns", 1);
    if (!columns)
        return std::unexpected(std::move(columns.error()));
    auto result2 = list->set_columns(*columns);
    if (!result2)
        return std::unexpected(std::move(result2.error()));
    return finish_widget_(std::move(list), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::slider_handler(String const& name, Json const& config) {
    auto grid = config.get_string("gridImage");
    if (!grid)
        return std::unexpected(std::move(grid.error()));
    auto showSpinner = config.get_bool("showSpinner", true);
    if (!showSpinner)
        return std::unexpected(std::move(showSpinner.error()));
    auto sliderResult = SliderBarWidget::create(context, *grid, *showSpinner);
    if (!sliderResult)
        return std::unexpected(std::move(sliderResult.error()));
    auto slider = std::move(*sliderResult);
    if (auto applied = apply_common_(*slider, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto callback = callback_name(config, name);
    if (!callback)
        return std::unexpected(std::move(callback.error()));
    auto callbackFunc = callbacks.find_ref(*callback);
    if (callbackFunc && callbackFunc->get())
        slider->set_callback(callbackFunc->get());
    auto object = config.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto const& fields = object->get();
    if (auto range = fields.find_ref("range")) {
        auto range0 = range->get().get_int(0);
        if (!range0)
            return std::unexpected(std::move(range0.error()));
        auto range1 = range->get().get_int(1);
        if (!range1)
            return std::unexpected(std::move(range1.error()));
        auto range2 = range->get().get_int(2);
        if (!range2)
            return std::unexpected(std::move(range2.error()));
        auto result2 = slider->set_range(*range0, *range1, *range2);
        if (!result2)
            return std::unexpected(std::move(result2.error()));
    }
    if (auto jog = fields.find_ref("jogImages")) {
        auto const& jogConfig = jog->get();
        auto baseImage = jogConfig.get_string("baseImage");
        if (!baseImage)
            return std::unexpected(std::move(baseImage.error()));
        auto hoverImage = jogConfig.get_string("hoverImage", "");
        if (!hoverImage)
            return std::unexpected(std::move(hoverImage.error()));
        auto pressedImage = jogConfig.get_string("pressedImage", "");
        if (!pressedImage)
            return std::unexpected(std::move(pressedImage.error()));
        auto disabledImage = jogConfig.get_string("disabledImage", "");
        if (!disabledImage)
            return std::unexpected(std::move(disabledImage.error()));
        auto result3 =
            slider->set_jog_images(*baseImage, *hoverImage, *pressedImage, *disabledImage);
        if (!result3)
            return std::unexpected(std::move(result3.error()));
    }
    if (auto field = fields.find_ref("disabled")) {
        auto disabled = field->get().to_bool();
        if (!disabled)
            return std::unexpected(std::move(disabled.error()));
        slider->set_enabled(!*disabled);
    }
    return finish_widget_(std::move(slider), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::large_char_plate_handler(String const& name, Json const& config) {
    auto callbackFunc = require_callback(callbacks, config, name);
    if (!callbackFunc)
        return std::unexpected(std::move(callbackFunc.error()));
    auto charPlateResult = LargeCharPlateWidget::create(context, callbackFunc->get());
    if (!charPlateResult)
        return std::unexpected(std::move(charPlateResult.error()));
    auto charPlate = std::move(*charPlateResult);
    if (auto applied = apply_common_(*charPlate, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(charPlate), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::tab_set_handler(String const& name, Json const& config) {
    TabSetConfig tabSetConfig;
    auto tabButtonBaseImage = config.get_string("tabButtonBaseImage");
    if (!tabButtonBaseImage)
        return std::unexpected(std::move(tabButtonBaseImage.error()));
    tabSetConfig.tabButtonBaseImage = std::move(*tabButtonBaseImage);
    auto tabButtonHoverImage = config.get_string("tabButtonHoverImage");
    if (!tabButtonHoverImage)
        return std::unexpected(std::move(tabButtonHoverImage.error()));
    tabSetConfig.tabButtonHoverImage = std::move(*tabButtonHoverImage);
    auto tabButtonPressedImage =
        config.get_string("tabButtonPressedImage", tabSetConfig.tabButtonHoverImage);
    if (!tabButtonPressedImage)
        return std::unexpected(std::move(tabButtonPressedImage.error()));
    tabSetConfig.tabButtonPressedImage = std::move(*tabButtonPressedImage);
    auto tabButtonBaseImageSelected =
        config.get_string("tabButtonBaseImageSelected", tabSetConfig.tabButtonBaseImage);
    if (!tabButtonBaseImageSelected)
        return std::unexpected(std::move(tabButtonBaseImageSelected.error()));
    tabSetConfig.tabButtonBaseImageSelected = std::move(*tabButtonBaseImageSelected);
    auto tabButtonHoverImageSelected =
        config.get_string("tabButtonHoverImageSelected", tabSetConfig.tabButtonHoverImage);
    if (!tabButtonHoverImageSelected)
        return std::unexpected(std::move(tabButtonHoverImageSelected.error()));
    tabSetConfig.tabButtonHoverImageSelected = std::move(*tabButtonHoverImageSelected);
    auto tabButtonPressedImageSelected =
        config.get_string("tabButtonPressedImageSelected",
                          tabSetConfig.tabButtonHoverImageSelected);
    if (!tabButtonPressedImageSelected)
        return std::unexpected(std::move(tabButtonPressedImageSelected.error()));
    tabSetConfig.tabButtonPressedImageSelected = std::move(*tabButtonPressedImageSelected);
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto defaultPressedOffset = (*assets)->json("/interface.config:buttonPressedOffset");
    if (!defaultPressedOffset)
        return std::unexpected(std::move(defaultPressedOffset.error()));
    auto pressedOffsetConfig = config.get("tabButtonPressedOffset", *defaultPressedOffset);
    if (!pressedOffsetConfig)
        return std::unexpected(std::move(pressedOffsetConfig.error()));
    auto pressedOffset = json_to_vec2i(*pressedOffsetConfig);
    if (!pressedOffset)
        return std::unexpected(std::move(pressedOffset.error()));
    tabSetConfig.tabButtonPressedOffset = *pressedOffset;
    auto tabButtonTextOffset = config.opt("tabButtonTextOffset");
    if (!tabButtonTextOffset)
        return std::unexpected(std::move(tabButtonTextOffset.error()));
    if (*tabButtonTextOffset) {
        auto tabButtonTextOffsetVector = json_to_vec2i(**tabButtonTextOffset);
        if (!tabButtonTextOffsetVector)
            return std::unexpected(std::move(tabButtonTextOffsetVector.error()));
        tabSetConfig.tabButtonTextOffset = *tabButtonTextOffsetVector;
    } else {
        tabSetConfig.tabButtonTextOffset = Vec2I{};
    }
    auto tabButtonSpacing = config.opt("tabButtonSpacing");
    if (!tabButtonSpacing)
        return std::unexpected(std::move(tabButtonSpacing.error()));
    if (*tabButtonSpacing) {
        auto tabButtonSpacingVector = json_to_vec2i(**tabButtonSpacing);
        if (!tabButtonSpacingVector)
            return std::unexpected(std::move(tabButtonSpacingVector.error()));
        tabSetConfig.tabButtonSpacing = *tabButtonSpacingVector;
    } else {
        tabSetConfig.tabButtonSpacing = Vec2I{};
    }
    auto tabSetResult = TabSetWidget::create(context, tabSetConfig);
    if (!tabSetResult)
        return std::unexpected(std::move(tabSetResult.error()));
    auto tabSet = std::move(*tabSetResult);
    if (auto applied = apply_common_(*tabSet, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto tabsConfig = config.get("tabs");
    if (!tabsConfig)
        return std::unexpected(std::move(tabsConfig.error()));
    auto tabs = tabsConfig->array_ref();
    if (!tabs)
        return std::unexpected(std::move(tabs.error()));
    for (auto const& entry : tabs->get()) {
        auto widget = std::make_shared<Widget>(context);
        auto children = entry.get("children");
        if (!children)
            return std::unexpected(std::move(children.error()));
        auto result2 = construct_impl(*children, *widget);
        if (!result2)
            return std::unexpected(std::move(result2.error()));
        widget->determine_size_from_children();
        auto tabName = entry.get_string("tabName");
        if (!tabName)
            return std::unexpected(std::move(tabName.error()));
        auto tabTitle = entry.get_string("tabTitle");
        if (!tabTitle)
            return std::unexpected(std::move(tabTitle.error()));
        auto result3 = tabSet->add_tab(*tabName, widget, *tabTitle, buttonBatch_->get().defaults());
        if (!result3)
            return std::unexpected(std::move(result3.error()));
    }
    return finish_widget_(std::move(tabSet), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::widget_handler(String const& name, Json const& config) {
    auto widget = std::make_shared<Widget>(context);
    if (auto applied = apply_common_(*widget, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(widget), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::container_handler(String const& name, Json const& config) {
    auto widget = widget_handler(name, config);
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    widget->obj->disable_scissoring();
    widget->obj->mark_as_container();
    return std::move(*widget);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::layout_handler(String const& name, Json const& config) {
    auto type = config.get_string("layoutType");
    if (!type)
        return std::unexpected(std::move(type.error()));
    std::shared_ptr<Widget> widget;
    if (*type == "flow") {
        auto spacingConfig = config.get("spacing");
        if (!spacingConfig)
            return std::unexpected(std::move(spacingConfig.error()));
        auto spacing = json_to_vec2i(*spacingConfig);
        if (!spacing)
            return std::unexpected(std::move(spacing.error()));
        auto wrap = config.get_bool("wrap", true);
        if (!wrap)
            return std::unexpected(std::move(wrap.error()));
        auto flow = std::make_shared<FlowLayout>(context);
        flow->set_spacing(*spacing);
        flow->set_wrapping(*wrap);
        widget = std::move(flow);
    } else if (*type == "vertical") {
        auto vert = std::make_shared<VerticalLayout>(context);
        auto anchors = widget_anchors(config, VerticalAnchor::TopAnchor);
        if (!anchors)
            return std::unexpected(std::move(anchors.error()));
        vert->set_horizontal_anchor(anchors->first);
        vert->set_vertical_anchor(anchors->second);
        auto spacing = config.get_int("spacing", 0);
        if (!spacing)
            return std::unexpected(std::move(spacing.error()));
        auto fillDown = config.get_bool("fillDown", false);
        if (!fillDown)
            return std::unexpected(std::move(fillDown.error()));
        vert->set_vertical_spacing(*spacing);
        vert->set_fill_down(*fillDown);
        widget = std::move(vert);
    } else if (*type == "basic") {
        widget = std::make_shared<Layout>(context);
    } else {
        return std::unexpected(
            WidgetParserException::
                format("Invalid layout type {}. Options are basic, flow, vertical.", *type));
    }
    if (auto applied = apply_common_(*widget, config); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto updated = widget->update(0); !updated)
        return std::unexpected(std::move(updated.error()));
    return finish_widget_(std::move(widget), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::canvas_handler(String const& name, Json const& config) {
    auto canvasResult = CanvasWidget::create(context);
    if (!canvasResult)
        return std::unexpected(std::move(canvasResult.error()));
    auto canvas = std::move(*canvasResult);
    auto keyboard = config.get_bool("captureKeyboardEvents", false);
    if (!keyboard)
        return std::unexpected(std::move(keyboard.error()));
    auto mouse = config.get_bool("captureMouseEvents", false);
    if (!mouse)
        return std::unexpected(std::move(mouse.error()));
    canvas->set_capture_keyboard_events(*keyboard);
    canvas->set_capture_mouse_events(*mouse);
    auto ignoreInterfaceScale = config.get_bool("ignoreInterfaceScale", false);
    if (!ignoreInterfaceScale)
        return std::unexpected(std::move(ignoreInterfaceScale.error()));
    canvas->set_ignore_interface_scale(*ignoreInterfaceScale);
    if (auto applied = apply_common_(*canvas, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(canvas), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::fuel_gauge_handler(String const& name, Json const& config) {
    auto fuelGaugeResult = FuelWidget::create(context);
    if (!fuelGaugeResult)
        return std::unexpected(std::move(fuelGaugeResult.error()));
    auto fuelGauge = std::move(*fuelGaugeResult);
    if (auto applied = apply_common_(*fuelGauge, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(fuelGauge), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::progress_handler(String const& name, Json const& config) {
    auto backgroundConfig = config.get("background", "");
    if (!backgroundConfig)
        return std::unexpected(std::move(backgroundConfig.error()));
    auto background = backgroundConfig->to_string();
    if (!background)
        return std::unexpected(std::move(background.error()));
    auto overlayConfig = config.get("overlay", "");
    if (!overlayConfig)
        return std::unexpected(std::move(overlayConfig.error()));
    auto overlay = overlayConfig->to_string();
    if (!overlay)
        return std::unexpected(std::move(overlay.error()));
    auto progressConfig = config.get("progressSet");
    if (!progressConfig)
        return std::unexpected(std::move(progressConfig.error()));
    auto progressSet = parse_image_stretch_set(*progressConfig);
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
    if (auto applied = apply_common_(*progress, config); !applied)
        return std::unexpected(std::move(applied.error()));
    auto barColor = config.find("barColor");
    if (!barColor)
        return std::unexpected(std::move(barColor.error()));
    if (*barColor) {
        auto color = json_to_color((*barColor)->get());
        if (!color)
            return std::unexpected(std::move(color.error()));
        progress->set_color(*color);
    }
    auto maximum = config.find("max");
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    if (*maximum) {
        auto level = (*maximum)->get().to_float();
        if (!level)
            return std::unexpected(std::move(level.error()));
        progress->set_max_progress_level(*level);
    }
    auto initial = config.find("initial");
    if (!initial)
        return std::unexpected(std::move(initial.error()));
    if (*initial) {
        auto level = (*initial)->get().to_float();
        if (!level)
            return std::unexpected(std::move(level.error()));
        progress->set_current_progress_level(*level);
    }
    return finish_widget_(std::move(progress), name, config);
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
            auto widget = std::make_shared<Widget>(context);
            auto result1 = construct_impl(widgetCfg, *widget);
            if (!result1)
                return std::unexpected(std::move(result1.error()));
            widget->determine_size_from_children();
            auto result2 = stack->add_child(Star::to_string(stack->num_children()), widget);
            if (!result2)
                return std::unexpected(std::move(result2.error()));
        }
    }
    stack->determine_size_from_children();
    if (auto applied = apply_common_(*stack, config); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(stack), name, config);
}

std::expected<WidgetConstructResult, StarException>
WidgetParser::scroll_area_handler(String const& name, Json const& config) {
    auto& defaults = buttonBatch_->get().defaults();
    auto scrollAreaResult = ScrollArea::create(context, defaults);
    if (!scrollAreaResult)
        return std::unexpected(std::move(scrollAreaResult.error()));
    auto scrollArea = std::move(*scrollAreaResult);
    auto buttons = config.find("buttons");
    if (!buttons)
        return std::unexpected(std::move(buttons.error()));
    if (*buttons) {
        auto applied = scrollArea->set_button_images((*buttons)->get(), defaults);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
    }
    auto thumbs = config.find("thumbs");
    if (!thumbs)
        return std::unexpected(std::move(thumbs.error()));
    if (*thumbs) {
        auto applied = scrollArea->set_thumb_images((*thumbs)->get());
        if (!applied)
            return std::unexpected(std::move(applied.error()));
    }
    auto children = config.find("children");
    if (!children)
        return std::unexpected(std::move(children.error()));
    if (*children) {
        auto constructed = construct_impl((*children)->get(), *scrollArea);
        if (!constructed)
            return std::unexpected(std::move(constructed.error()));
    }
    auto horizontal = config.find("horizontalScroll");
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    if (*horizontal) {
        auto enabled = (*horizontal)->get().to_bool();
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        scrollArea->set_horizontal_scroll(*enabled);
    }
    auto vertical = config.find("verticalScroll");
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    if (*vertical) {
        auto enabled = (*vertical)->get().to_bool();
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        scrollArea->set_vertical_scroll(*enabled);
    }
    auto updatesChildren = config.get_bool("updatesChildren", false);
    if (!updatesChildren)
        return std::unexpected(std::move(updatesChildren.error()));
    scrollArea->set_updates_children(*updatesChildren);
    if (auto applied = apply_common_(*scrollArea, config, false); !applied)
        return std::unexpected(std::move(applied.error()));
    return finish_widget_(std::move(scrollArea), name, config);
}

std::expected<void, StarException> WidgetParser::apply_common_(Widget& widget, Json const& config,
                                                               bool getChildren) {
    auto rectConfig = config.find("rect");
    if (!rectConfig)
        return std::unexpected(std::move(rectConfig.error()));
    if (*rectConfig) {
        auto rect = json_to_recti((*rectConfig)->get());
        if (!rect)
            return std::unexpected(std::move(rect.error()));
        widget.set_position(rect->min());
        widget.set_size(rect->size());
    } else {
        auto sizeConfig = config.find("size");
        if (!sizeConfig)
            return std::unexpected(std::move(sizeConfig.error()));
        if (*sizeConfig) {
            auto size = json_to_vec2i((*sizeConfig)->get());
            if (!size)
                return std::unexpected(std::move(size.error()));
            widget.set_size(*size);
        }
        auto positionConfig = config.find("position");
        if (!positionConfig)
            return std::unexpected(std::move(positionConfig.error()));
        if (*positionConfig) {
            auto position = json_to_vec2i((*positionConfig)->get());
            if (!position)
                return std::unexpected(std::move(position.error()));
            widget.set_position(*position);
        }
    }
    auto visible = config.find("visible");
    if (!visible)
        return std::unexpected(std::move(visible.error()));
    if (*visible) {
        auto value = (*visible)->get().to_bool();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (auto applied = widget.set_visibility(*value); !applied)
            return std::unexpected(std::move(applied.error()));
    }
    auto focus = config.get_bool("focus", false);
    if (!focus)
        return std::unexpected(std::move(focus.error()));
    if (*focus) {
        if (auto focused = widget.focus(); !focused)
            return std::unexpected(std::move(focused.error()));
    }
    auto data = config.find("data");
    if (!data)
        return std::unexpected(std::move(data.error()));
    if (*data)
        widget.set_data((*data)->get());
    auto scissoring = config.get_bool("scissoring", true);
    if (!scissoring)
        return std::unexpected(std::move(scissoring.error()));
    if (!*scissoring)
        widget.disable_scissoring();
    auto mouseTransparent = config.get_bool("mouseTransparent", false);
    if (!mouseTransparent)
        return std::unexpected(std::move(mouseTransparent.error()));
    widget.set_mouse_transparent(*mouseTransparent);
    if (getChildren) {
        auto children = config.find("children");
        if (!children)
            return std::unexpected(std::move(children.error()));
        if (*children)
            return construct_impl((*children)->get(), widget);
    }
    return {};
}

std::expected<ImageStretchSet, StarException>
WidgetParser::parse_image_stretch_set(Json const& config) {
    ImageStretchSet result;
    auto readPath = [&](String const& key, AssetPath& path) -> std::expected<void, StarException> {
        auto field = config.find(key);
        if (!field)
            return std::unexpected(std::move(field.error()));
        if (*field) {
            auto value = (*field)->get().string_ref();
            if (!value)
                return std::unexpected(std::move(value.error()));
            path = AssetPath(value->get());
        }
        return {};
    };
    if (auto r = readPath("begin", result.begin); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = readPath("inner", result.inner); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = readPath("end", result.end); !r)
        return std::unexpected(std::move(r.error()));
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
