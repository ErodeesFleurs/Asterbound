import std;
import star.format;
import star.json;
import star.json_extra;
import star.strong_typedef;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.lua;

import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.item_descriptor;
import star.item_recipe;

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
import star.pane;
import star.lua_components;
import star.lua_root;
import star.widget_parsing;
import star.gui_reader;

import star.base_script_pane;
import star.lua_game_converters;
import star.widget_lua_bindings;
import star.canvas_widget;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.item_grid_widget;
import star.image_widget;

import star.simple_tooltip;
import star.item_tooltip;
import star.config_lua_bindings;
import star.item_database;

namespace Star {

BaseScriptPane::BaseScriptPane(GuiContext& guiContext)
    : Pane(guiContext),
      paneInteractive(true),
      callbacksAdded(false),
      script(guiContext.root()) {}

std::expected<std::shared_ptr<BaseScriptPane>, StarException>
BaseScriptPane::create(GuiContext& guiContext, Json config, bool construct) {
    auto pane = std::shared_ptr<BaseScriptPane>(new BaseScriptPane(guiContext));
    auto initialized = pane->init(std::move(config), construct);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException> BaseScriptPane::init(Json config, bool construct) {
    auto initialized = initialize_pane();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    rawConfig = config;
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    bool hasBase = false;
    if (config.type() == Json::Type::Object) {
        auto contains = config.contains("baseConfig");
        if (!contains)
            return std::unexpected(std::move(contains.error()));
        hasBase = *contains;
    }
    if (hasBase) {
        auto path = config.get_string("baseConfig");
        if (!path)
            return std::unexpected(std::move(path.error()));
        auto baseConfig = (*assets)->fetch_json(*path);
        if (!baseConfig)
            return std::unexpected(std::move(baseConfig.error()));
        resolvedConfig = json_merge(*baseConfig, config);
    } else {
        auto fetched = (*assets)->fetch_json(config);
        if (!fetched)
            return std::unexpected(std::move(fetched.error()));
        resolvedConfig = std::move(*fetched);
    }
    auto interactive = resolvedConfig.get_bool("interactive", true);
    if (!interactive)
        return std::unexpected(std::move(interactive.error()));
    paneInteractive = *interactive;
    guiReader = std::make_shared<GuiReader>(context());
    guiReader->register_callback("close", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });
    auto callbacksJson = resolvedConfig.get("scriptWidgetCallbacks", JsonArray{});
    if (!callbacksJson)
        return std::unexpected(std::move(callbacksJson.error()));
    auto callbacks = json_to_string_list(*callbacksJson);
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    for (auto const& callbackName : *callbacks) {
        guiReader->register_callback(callbackName,
                                     [this, callbackName](
                                         Widget& widget) -> std::expected<void, StarException> {
                                         auto result = recover_lua_script_error(
                                             script.invoke(callbackName, widget.name(),
                                                           widget.data()));
                                         if (!result)
                                             return std::unexpected(std::move(result.error()));
                                         return {};
                                     });
    }
    if (construct) {
        auto gui = resolvedConfig.get("gui");
        if (!gui)
            return std::unexpected(std::move(gui.error()));
        auto layout = (*assets)->fetch_json(*gui);
        if (!layout)
            return std::unexpected(std::move(layout.error()));
        return this->construct(std::move(*layout));
    }
    return {};
}

std::expected<void, StarException> BaseScriptPane::show() {
    return Pane::show();
}

std::expected<void, StarException> BaseScriptPane::displayed() {
    auto displayed = Pane::displayed();
    if (!displayed)
        return std::unexpected(std::move(displayed.error()));
    if (!callbacksAdded) {
        auto paneCallbacks = make_pane_callbacks();
        if (!paneCallbacks)
            return std::unexpected(std::move(paneCallbacks.error()));
        auto paneAdded = script.add_callbacks("pane", std::move(*paneCallbacks));
        if (!paneAdded)
            return std::unexpected(std::move(paneAdded.error()));
        auto widgetCallbacks = lua_bindings::make_widget_callbacks(context(), *this, guiReader);
        if (!widgetCallbacks)
            return std::unexpected(std::move(widgetCallbacks.error()));
        auto widgetAdded = script.add_callbacks("widget", std::move(*widgetCallbacks));
        if (!widgetAdded)
            return std::unexpected(std::move(widgetAdded.error()));
        auto configCallbacks =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return resolvedConfig.query(name, def);
            });
        if (!configCallbacks)
            return std::unexpected(std::move(configCallbacks.error()));
        auto configAdded = script.add_callbacks("config", std::move(*configCallbacks));
        if (!configAdded)
            return std::unexpected(std::move(configAdded.error()));
        callbacksAdded = true;
    }
    auto initialized = recover_lua_script_error(script.init());
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto invoked = recover_lua_script_error(script.invoke("displayed"));
    if (!invoked)
        return std::unexpected(std::move(invoked.error()));
    return {};
}

std::expected<void, StarException> BaseScriptPane::stop_scripts() {
    return recover_lua_script_error(script.uninit());
}

std::expected<void, StarException> BaseScriptPane::resume_scripts() {
    if (!script.initialized()) {
        auto initialized = recover_lua_script_error(script.init());
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
    }
    return {};
}

std::expected<void, StarException> BaseScriptPane::dismissed() {
    auto dismissed = Pane::dismissed();
    auto uninitialized = recover_lua_script_error(script.uninit("dismissed"));
    if (!dismissed)
        return std::unexpected(std::move(dismissed.error()));
    return uninitialized;
}

std::expected<void, StarException> BaseScriptPane::tick(float dt) {
    auto ticked = Pane::tick(dt);
    if (!ticked)
        return std::unexpected(std::move(ticked.error()));
    for (auto const& p : canvasClickCallbacks) {
        for (auto const& clickEvent : p.first->pull_click_events()) {
            auto result = recover_lua_script_error(
                script.invoke(p.second, json_from_vec2i(clickEvent.position),
                              static_cast<std::uint8_t>(clickEvent.button), clickEvent.buttonDown));
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    for (auto const& p : canvasKeyCallbacks) {
        for (auto const& keyEvent : p.first->pull_key_events()) {
            auto keyName = enum_name<KEY_NAMES>(keyEvent.key);
            if (!keyName)
                return std::unexpected(std::move(keyName.error()));
            // key_names borrows whole static string literals; Lua copies their bytes.
            auto result =
                recover_lua_script_error(script.invoke(p.second, static_cast<int>(keyEvent.key),
                                                       keyEvent.keyDown, *keyName));
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto updated = recover_lua_script_error(script.update(script.update_dt(dt)));
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    return {};
}

std::expected<bool, StarException> BaseScriptPane::send_event(InputEvent const& event) {
    if (!visibility() || !interactive())
        return false;
    auto handlesInput = recover_lua_script_error(script.has_method("onInput"));
    if (!handlesInput)
        return std::unexpected(std::move(handlesInput.error()));
    if (*handlesInput) {
        auto data = input_json(event);
        if (!data)
            return std::unexpected(std::move(data.error()));
        auto consumed = recover_lua_script_error(script.invoke<bool>("onInput", *data));
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
        if (consumed->value_or(false))
            return true;
    }
    // GuiClose must dismiss even when the canvas does not implement it.
    if (context().has_action(event, InterfaceAction::GuiClose)) {
        auto dismissable = resolvedConfig.get_bool("dismissable", true);
        if (!dismissable)
            return std::unexpected(std::move(dismissable.error()));
        if (*dismissable) {
            dismiss();
            return true;
        }
    }
    return Pane::send_event(event);
}

std::expected<void, StarException> BaseScriptPane::cancel_pointer_input() {
    if (auto reset = Pane::cancel_pointer_input(); !reset)
        return reset;
    if (!visibility() || !interactive())
        return {};
    auto result = recover_lua_script_error(script.invoke("onPointerCancel"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

Json const& BaseScriptPane::config() const {
    return resolvedConfig;
}
Json const& BaseScriptPane::raw_config() const {
    return rawConfig;
}

bool BaseScriptPane::interactive() const {
    return paneInteractive;
}

std::expected<std::shared_ptr<Pane>, StarException>
BaseScriptPane::build_script_tooltip(Json const& value) {
    if (value.is_type(Json::Type::String)) {
        auto text = value.to_string();
        if (!text)
            return std::unexpected(std::move(text.error()));
        return simple_tooltip_builder::build_tooltip(context(), *text);
    }
    auto tooltip = Pane::create(context());
    if (!tooltip)
        return std::unexpected(std::move(tooltip.error()));
    auto constructed = guiReader->construct_temporary(value, **tooltip);
    if (!constructed) {
        // Only reject malformed authored layout. A missing renderer, for example,
        // is not a bad tooltip and must still reach the caller.
        auto& error = constructed.error();
        if (error.is<WidgetParserException>() || error.is<JsonException>() ||
            error.is<MapException>() || error.is<GuiException>() || error.is<ColorException>() ||
            error.is<AssetException>())
            return std::shared_ptr<Pane>{};
        return std::unexpected(std::move(error));
    }
    return std::move(*tooltip);
}

std::expected<std::shared_ptr<Pane>, StarException>
BaseScriptPane::create_tooltip(Vec2I const& screenPosition) {
    auto result = recover_lua_script_error(script.invoke<Json>("createTooltip", screenPosition));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result && !(**result).is_null())
        return build_script_tooltip(**result);
    std::shared_ptr<Item> item;
    auto authoredItem =
        recover_lua_script_error(script.invoke<LuaValue>("tooltipItem", screenPosition));
    if (!authoredItem)
        return std::unexpected(std::move(authoredItem.error()));
    if (*authoredItem) {
        if (**authoredItem == LUA_NIL)
            return std::shared_ptr<Pane>{};
        auto handle = std::get_if<LuaUserData>(&**authoredItem);
        if (!handle)
            return std::unexpected(GuiException("tooltipItem must return an Item handle or nil"));
        auto value = handle->get<std::shared_ptr<Item>>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        item = value->get();
    } else if (auto child = get_child_at(screenPosition)) {
        if (auto itemSlot = as<ItemSlotWidget>(child))
            item = itemSlot->item();
        if (auto itemGrid = as<ItemGridWidget>(child)) {
            auto selected = itemGrid->item_at(screenPosition);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            item = std::move(*selected);
        }
    }
    if (item) {
        auto available = recover_lua_script_error(script.has_method("interface.itemTooltip"));
        if (!available)
            return std::unexpected(std::move(available.error()));
        if (*available) {
            auto handle = script.context()->create_userdata(std::move(item));
            if (!handle)
                return std::unexpected(std::move(handle.error()));
            auto tooltip = recover_lua_script_error(
                script.invoke<LuaUserData>("interface.itemTooltip", *handle));
            if (!tooltip)
                return std::unexpected(std::move(tooltip.error()));
            if (!*tooltip)
                return std::shared_ptr<Pane>{};
            auto pane = (**tooltip).get<std::shared_ptr<Pane>>();
            if (!pane)
                return std::unexpected(std::move(pane.error()));
            return pane->get();
        }
        return item_tooltip_builder::build_item_tooltip(context(), item);
    }
    return std::shared_ptr<Pane>{};
}

std::expected<std::optional<String>, StarException>
BaseScriptPane::cursor_override(Vec2I const& screenPosition) {
    auto result = recover_lua_script_error(
        script.invoke<std::optional<String>>("cursorOverride", screenPosition));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result)
        return std::move(**result);
    return std::optional<String>{};
}

std::expected<std::optional<std::shared_ptr<Item>>, StarException>
BaseScriptPane::shift_item_from_inventory(std::shared_ptr<Item> const& input) {
    auto result = recover_lua_script_error(
        script.invoke<Json>("shiftItemFromInventory", input->descriptor().to_json()));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!*result || (**result).is_null())
        return std::optional<std::shared_ptr<Item>>{};
    auto database = context().root().item_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    ItemDescriptor descriptor;
    if ((**result).type() == Json::Type::Bool) {
        auto accepted = (**result).to_bool();
        if (!accepted)
            return std::unexpected(std::move(accepted.error()));
        if (!*accepted)
            return std::optional<std::shared_ptr<Item>>{};
    } else {
        auto parsed = ItemDescriptor::create(**result);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        descriptor = std::move(*parsed);
    }
    auto item = (*database)->item(descriptor);
    if (!item)
        return std::unexpected(std::move(item.error()));
    return std::optional<std::shared_ptr<Item>>(std::move(*item));
}

std::shared_ptr<GuiReader> BaseScriptPane::reader() {
    return guiReader;
}

std::expected<void, StarException> BaseScriptPane::construct(Json config) {
    auto constructed = guiReader->construct(config, *this);
    if (!constructed)
        return std::unexpected(std::move(constructed.error()));
    auto dimensions = resolvedConfig.opt("size");
    if (!dimensions)
        return std::unexpected(std::move(dimensions.error()));
    if (*dimensions) {
        auto configuredSize = json_to_vec2i(**dimensions);
        if (!configuredSize)
            return std::unexpected(std::move(configuredSize.error()));
        set_size(*configuredSize);
    } else if (size() == Vec2I{}) {
        // Backgrounds establish legacy pane bounds; parked helper widgets must not
        // enlarge them. Only widget-only panes need bounds inferred from children.
        determine_size_from_children();
    }
    auto clicks = resolvedConfig.get_object("canvasClickCallbacks", {});
    if (!clicks)
        return std::unexpected(std::move(clicks.error()));
    for (auto const& pair : *clicks) {
        auto callback = pair.second.to_string();
        if (!callback)
            return std::unexpected(std::move(callback.error()));
        auto canvas = find_child<CanvasWidget>(pair.first);
        if (!canvas)
            return std::unexpected(std::move(canvas.error()));
        if (!*canvas)
            return std::unexpected(
                GUIBuilderException::format("Missing canvas widget '{}'", pair.first));
        canvasClickCallbacks.set(std::move(*canvas), std::move(*callback));
    }
    auto keys = resolvedConfig.get_object("canvasKeyCallbacks", {});
    if (!keys)
        return std::unexpected(std::move(keys.error()));
    for (auto const& pair : *keys) {
        auto callback = pair.second.to_string();
        if (!callback)
            return std::unexpected(std::move(callback.error()));
        auto canvas = find_child<CanvasWidget>(pair.first);
        if (!canvas)
            return std::unexpected(std::move(canvas.error()));
        if (!*canvas)
            return std::unexpected(
                GUIBuilderException::format("Missing canvas widget '{}'", pair.first));
        canvasKeyCallbacks.set(std::move(*canvas), std::move(*callback));
    }
    auto scriptsJson = resolvedConfig.get("scripts", JsonArray());
    if (!scriptsJson)
        return std::unexpected(std::move(scriptsJson.error()));
    auto scripts = json_to_string_list(*scriptsJson);
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    auto configured = script.set_scripts(std::move(*scripts));
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    auto delta = resolvedConfig.get_uint("scriptDelta", 1);
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    script.set_update_delta(*delta);
    script.set_auto_reinit(true);
    return {};
}

std::expected<void, StarException> BaseScriptPane::add_callbacks(String name,
                                                                 LuaCallbacks callbacks) {
    return script.add_callbacks(std::move(name), std::move(callbacks));
}

std::expected<bool, StarException> BaseScriptPane::remove_callbacks(String const& name) {
    return script.remove_callbacks(name);
}

std::expected<void, StarException> BaseScriptPane::set_lua_root(std::shared_ptr<LuaRoot> root) {
    return script.set_lua_root(std::move(root));
}

std::expected<std::optional<Json>, StarException> BaseScriptPane::call(String const& method,
                                                                       JsonArray const& args) {
    return recover_lua_script_error(script.invoke<Json>(method, lua_unpack(args)));
}

std::expected<bool, StarException> BaseScriptPane::has_method(String const& method) {
    return recover_lua_script_error(script.has_method(method));
}

std::expected<void, StarException> BaseScriptPane::render_impl() {
    if (auto result = call("render", {}); !result)
        return std::unexpected(std::move(result.error()));
    return Pane::render_impl();
}

std::expected<LuaCallbacks, StarException> BaseScriptPane::make_pane_callbacks() {
    auto callbacks = Pane::make_pane_callbacks();
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    if (auto result =
            callbacks->register_callback("isVisible",
                                         [owner = weak_from_this()]()
                                             -> std::expected<bool, StarException> {
                                             auto pane = owner.lock();
                                             if (!pane)
                                                 return std::unexpected(GuiException(
                                                     "Pane callback target no longer exists"));
                                             return pane->visibility();
                                         });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

std::expected<Json, StarException> BaseScriptPane::input_json(InputEvent const& event) const {
    JsonObject result;
    JsonArray actions;
    if (!INTERFACE_ACTION_NAMES)
        return std::unexpected(INTERFACE_ACTION_NAMES.error());
    for (auto action : context().actions(event)) {
        auto name = INTERFACE_ACTION_NAMES->get_right(action);
        if (!name)
            return std::unexpected(std::move(name.error()));
        actions.emplace_back(name->get());
    }
    result.set("actions", std::move(actions));
    // Non-pointer input does not depend on window geometry or display scaling.
    if (std::holds_alternative<MouseMoveEvent>(event) ||
        std::holds_alternative<MouseButtonDownEvent>(event) ||
        std::holds_alternative<MouseButtonUpEvent>(event) ||
        std::holds_alternative<MouseWheelEvent>(event)) {
        auto position = *context().mouse_position(event);
        result.set("position", json_from_vec2i(position - screen_position()));
        result.set("screenPosition", json_from_vec2i(position));
    }
    if (auto move = std::get_if<MouseMoveEvent>(&event))
        result.set("physicalPosition", json_from_vec2f(move->mousePosition));
    else if (auto down = std::get_if<MouseButtonDownEvent>(&event))
        result.set("physicalPosition", json_from_vec2f(down->mousePosition));
    else if (auto up = std::get_if<MouseButtonUpEvent>(&event))
        result.set("physicalPosition", json_from_vec2f(up->mousePosition));
    if (auto down = std::get_if<KeyDownEvent>(&event)) {
        auto name = enum_name<KEY_NAMES>(down->key);
        if (!name)
            return std::unexpected(std::move(name.error()));
        result.set("type", "keyDown");
        result.set("key", String(*name));
        result.set("mods", static_cast<int>(down->mods));
    } else if (auto up = std::get_if<KeyUpEvent>(&event)) {
        auto name = enum_name<KEY_NAMES>(up->key);
        if (!name)
            return std::unexpected(std::move(name.error()));
        result.set("type", "keyUp");
        result.set("key", String(*name));
    } else if (auto text = std::get_if<TextInputEvent>(&event)) {
        result.set("type", "textInput");
        result.set("text", text->text);
    } else if (std::holds_alternative<MouseMoveEvent>(event)) {
        result.set("type", "move");
    } else if (auto down = std::get_if<MouseButtonDownEvent>(&event)) {
        result.set("type", "buttonDown");
        result.set("button", static_cast<int>(down->mouseButton));
        auto name = enum_name<MOUSE_BUTTON_NAMES>(down->mouseButton);
        if (!name)
            return std::unexpected(std::move(name.error()));
        result.set("buttonName", String(*name));
    } else if (auto up = std::get_if<MouseButtonUpEvent>(&event)) {
        result.set("type", "buttonUp");
        result.set("button", static_cast<int>(up->mouseButton));
    } else if (auto wheel = std::get_if<MouseWheelEvent>(&event)) {
        result.set("type", "wheel");
        result.set("direction", wheel->mouseWheel == MouseWheel::Up ? 1 : -1);
    } else {
        result.set("type", "controller");
        if (auto down = std::get_if<ControllerButtonDownEvent>(&event)) {
            auto name = enum_name<CONTROLLER_BUTTON_NAMES>(down->controllerButton);
            if (!name)
                return std::unexpected(std::move(name.error()));
            result.set("controllerButton", String(*name));
            result.set("controller", down->controller);
        }
    }
    return Json(std::move(result));
}

std::expected<bool, StarException> BaseScriptPane::forward_event(InputEvent const& event) {
    return Pane::send_event(event);
}

}  // namespace Star
