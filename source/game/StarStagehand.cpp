import std;
import star.algorithm;
import star.behavior_lua_bindings;
import star.bi_map;
import star.byte_array;
import star.config_lua_bindings;
import star.data_stream_devices;
import star.data_stream_extra;
import star.entity;
import star.entity_lua_bindings;
import star.format;
import star.game_types;
import star.json;
import star.json_codec;
import star.json_extra;
import star.logging;
import star.lua;
import star.lua_components;
import star.lua_converters;
import star.map;
import star.message_types;
import star.net_compatibility;
import star.poly;
import star.rect;
import star.root;
import star.stagehand;
import star.string;
import star.vector;
import star.world;

namespace Star {

std::expected<std::shared_ptr<Stagehand>, StarException> Stagehand::create(Root& root,
                                                                           Json config) {
    return create_from_config_(root, std::move(config), ConfigSource::Local);
}

std::expected<std::shared_ptr<Stagehand>, StarException>
Stagehand::create(Root& root, ByteArray const& storeData, NetCompatibilityRules) {
    auto config = DataStreamBuffer::deserialize<Json>(storeData.span());
    if (!config)
        return std::unexpected(std::move(config.error()));
    return create_from_config_(root, std::move(*config), ConfigSource::Network);
}

std::expected<std::shared_ptr<Stagehand>, StarException>
Stagehand::create_from_config_(Root& root, Json&& config, ConfigSource source) {
    auto stagehand = std::make_shared<Stagehand>(ConstructionKey{}, root);

    // The first network state encodes these fields in registration order.
    if (auto result = stagehand->netGroup_.add_net_element(stagehand->xPosition_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = stagehand->netGroup_.add_net_element(stagehand->yPosition_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = stagehand->netGroup_.add_net_element(stagehand->uniqueIdNetState_); !result)
        return std::unexpected(std::move(result.error()));

    // For a network replica the ID comes from that state, not the creation config.
    if (source == ConfigSource::Local) {
        auto uniqueId = config.opt<String>("uniqueId");
        if (!uniqueId)
            return std::unexpected(std::move(uniqueId.error()));
        stagehand->set_unique_id(std::move(*uniqueId));
    }
    stagehand->config_ = std::move(config);
    if (auto result = stagehand->read_config_(); !result)
        return std::unexpected(std::move(result.error()));
    return stagehand;
}

std::expected<Json, StarException> Stagehand::disk_store() const {
    auto saveData = config_.as<JsonObject>();
    if (!saveData)
        return std::unexpected(std::move(saveData.error()));
    (*saveData)["position"] = json_from_vec2f(position());
    (*saveData)["uniqueId"] = json_from_optional(unique_id());
    if (scripted_) {
        if (script_) {
            auto storage = script_->get_script_storage();
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            (*saveData)["scriptStorage"] = Json(std::move(*storage));
        } else {
            (*saveData)["scriptStorage"] = Json(scriptStorage_.value_or(JsonObject{}));
        }
    }
    return Json(std::move(*saveData));
}

std::expected<ByteArray, StarException> Stagehand::net_store(NetCompatibilityRules) const {
    return DataStreamBuffer::serialize(config_);
}

std::expected<void, StarException> Stagehand::ScriptHost::context_shutdown() {
    auto result = LuaStoredEntityScript::context_shutdown();
    // Lua's uninit hook can still use its behavior handles. No behavior from a
    // retired context may survive into the next script session.
    behaviors.clear();
    return result;
}

template <typename Function>
requires std::invocable<Function&> &&
         std::same_as<typename std::invoke_result_t<Function&>::error_type, StarException>
auto Stagehand::run_script_(Function&& function) -> std::invoke_result_t<Function&> {
    auto const nested = std::exchange(executingScript_, true);
    auto restore = make_scope_exit([&] { executingScript_ = nested; });
    auto result = recover_lua_script_error(std::invoke(function));
    // Keep the component and old Entity identity until its last Lua frame,
    // including any deferred shutdown hooks, has returned to native code.
    if (!nested && scriptUninitPending_) {
        if (auto detached = finish_script_uninit_(); !detached) {
            if (!result)
                return std::unexpected(
                    std::move(result.error())
                        .with_related(detached.error(), "Stagehand script detachment also failed"));
            return std::unexpected(std::move(detached.error()));
        }
    }
    return result;
}

std::expected<void, StarException> Stagehand::init(World& world, EntityId entityId,
                                                   EntityMode mode) {
    if (auto result = Entity::init(world, entityId, mode); !result)
        return result;
    if (!scripted_ || mode != EntityMode::Master)
        return {};

    auto result = init_script_(world);
    if (!result) {
        if (auto cleanup = uninit(); !cleanup)
            return std::unexpected(
                std::move(result.error())
                    .with_related(cleanup.error(),
                                  "Stagehand initialization rollback also failed"));
    } else if (!in_world()) {
        return std::unexpected(
            EntityException("Stagehand was uninitialized during initialization"));
    }
    return result;
}

std::expected<void, StarException> Stagehand::init_script_(World& world) {
    auto& script = script_.emplace(root());
    script.set_update_delta(scriptDelta_);
    if (scriptStorage_) {
        if (auto result = script.set_script_storage(std::move(*scriptStorage_)); !result)
            return result;
        scriptStorage_.reset();
    }
    if (auto result = script.set_scripts(std::move(scripts_)); !result)
        return result;

    auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
        -> std::expected<void, StarException> {
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        return script.add_callbacks(std::move(name), std::move(*callbacks));
    };
    if (auto result = add("stagehand", make_stagehand_callbacks_()); !result)
        return result;
    if (auto result = add("config", lua_bindings::make_config_callbacks(
                                        [this](String const& name, Json const& defaultValue) {
                                            return config_.query(name, defaultValue);
                                        }));
        !result)
        return result;
    if (auto result = add("entity", lua_bindings::make_entity_callbacks(*this)); !result)
        return result;
    if (auto result =
            add("behavior", lua_bindings::make_behavior_callbacks(root(), script.behaviors));
        !result)
        return result;
    return run_script_([&] { return script.init(world, *this); });
}

std::expected<void, StarException> Stagehand::uninit() {
    if (scriptUninitPending_ || !in_world())
        return {};
    if (!script_)
        return Entity::uninit();
    scriptUninitPending_ = true;
    return run_script_([this] { return script_->uninit(); });
}

std::expected<void, StarException> Stagehand::finish_script_uninit_() {
    scripts_ = std::move(*script_).take_scripts();
    scriptStorage_ = std::move(*script_).take_saved_storage();
    scriptDelta_ = script_->update_delta();
    // The context and its threads are gone; discard all installed callbacks,
    // including "behavior", before the host can be constructed for a new world.
    script_.reset();
    scriptUninitPending_ = false;
    return Entity::uninit();
}

EntityType Stagehand::entity_type() const {
    return EntityType::Stagehand;
}

std::string_view Stagehand::trace_name() const noexcept {
    if (auto type = config_.find("type");
        type && *type && (**type).get().is_type(Json::Type::String))
        return (**type).get().string_ref()->get().utf8();
    return {};
}

void Stagehand::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    detail.name = trace_name();
    add_entity_asset(detail, origin_);
    auto const& scripts = script_ ? script_->scripts() : scripts_;
    for (auto const& script : scripts)
        detail.fields.emplace_back("Script", script.utf8());
}

void Stagehand::set_position(Vec2F const& position) {
    xPosition_.set(position[0]);
    yPosition_.set(position[1]);
}

Vec2F Stagehand::position() const {
    return {xPosition_.get(), yPosition_.get()};
}

RectF Stagehand::meta_bound_box() const {
    return boundBox_;
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Stagehand::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> Stagehand::read_net_state(ByteArray const& data,
                                                             float interpolationTime,
                                                             NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<String, StarException> Stagehand::name() const {
    return type_name();
}

std::expected<void, StarException> Stagehand::update(float dt, std::uint64_t) {
    if (script_) {
        auto result = run_script_([&] { return script_->update(script_->update_dt(dt)); });
        if (!result)
            return std::unexpected(std::move(result.error()));
    }

    auto currentWorld = maybe_world();
    if (!currentWorld || !currentWorld->get().is_client())
        return {};
    auto& logger = root().spatial_logger();
    if (!logger.observed())
        return {};

    auto bounds = meta_bound_box().translated(position());
    Vec4B const color = {0, 255, 255, 255};
    logger.log_poly("world", PolyF(bounds), color);
    logger.log_line("world", bounds.min(), bounds.max(), color);
    logger.log_line("world", {bounds.x_min(), bounds.y_max()}, {bounds.x_max(), bounds.y_min()},
                    color);
    return {};
}

std::expected<bool, StarException> Stagehand::should_destroy() const {
    return dead_;
}

std::expected<std::optional<LuaValue>, StarException>
Stagehand::call_script(String const& function, LuaVariadic<LuaValue> const& args) {
    if (!script_)
        return {};
    return run_script_([&] { return script_->invoke(function, args); });
}

std::expected<std::optional<LuaValue>, StarException> Stagehand::eval_script(String const& code) {
    if (!script_)
        return {};
    return run_script_([&] { return script_->eval(code); });
}

std::expected<Json, StarException> Stagehand::config_value(String const& name,
                                                           Json const& def) const {
    return config_.query(name, def);
}

Stagehand::Stagehand(ConstructionKey, Root& root) : Entity(root) {
    set_persistent(true);

    netGroup_.set_needs_load_callback([&self = *this](bool) -> std::expected<void, StarException> {
        self.set_unique_id(self.uniqueIdNetState_.get());
        return {};
    });
    netGroup_.set_needs_store_callback([&self = *this]() -> std::expected<void, StarException> {
        self.uniqueIdNetState_.set(self.unique_id());
        return {};
    });
}

std::expected<void, StarException> Stagehand::read_config_() {
    auto scriptsJson = config_.find("scripts");
    if (!scriptsJson)
        return std::unexpected(std::move(scriptsJson.error()));
    scripted_ = scriptsJson->has_value();
    auto mode = config_.find("clientEntityMode");
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    if (*mode && !(**mode).get().is_null()) {
        auto name = (**mode).get().string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto clientMode = enum_value<CLIENT_ENTITY_MODE_NAMES>(name->get());
        if (!clientMode)
            return std::unexpected(std::move(clientMode.error()));
        clientEntityMode_ = *clientMode;
    } else {
        clientEntityMode_ = ClientEntityMode::ClientSlaveOnly;
    }

    auto positionJson = config_.find("position");
    if (!positionJson)
        return std::unexpected(std::move(positionJson.error()));
    if (*positionJson && !(**positionJson).get().is_null()) {
        auto position = json_decode<Vec2F>((**positionJson).get());
        if (!position)
            return std::unexpected(std::move(position.error()));
        set_position(*position);
    }

    boundBox_ = RectF(-5.0f, -5.0f, 5.0f, 5.0f);
    auto areaJson = config_.find("broadcastArea");
    if (!areaJson)
        return std::unexpected(std::move(areaJson.error()));
    if (*areaJson && !(**areaJson).get().is_null()) {
        auto broadcastArea = json_decode<RectF>((**areaJson).get());
        if (!broadcastArea)
            return std::unexpected(std::move(broadcastArea.error()));
        auto size = broadcastArea->size();
        if (!(size[0] < 0.0f || size[1] < 0.0f))
            boundBox_ = *broadcastArea;
    }

    if (scripted_) {
        if (!(**scriptsJson).get().is_null()) {
            auto scripts = json_decode<StringList>((**scriptsJson).get());
            if (!scripts)
                return std::unexpected(std::move(scripts.error()));
            scripts_ = std::move(*scripts);
        }

        auto scriptDelta = config_.get<std::int64_t>("scriptDelta", 5);
        if (!scriptDelta)
            return std::unexpected(std::move(scriptDelta.error()));
        if (!std::in_range<unsigned>(*scriptDelta))
            return std::unexpected(JsonException::format("scriptDelta must be between 0 and {}",
                                                         std::numeric_limits<unsigned>::max()));
        scriptDelta_ = static_cast<unsigned>(*scriptDelta);

        auto scriptStorage = config_.opt<JsonObject>("scriptStorage");
        if (!scriptStorage)
            return std::unexpected(std::move(scriptStorage.error()));
        scriptStorage_ = std::move(*scriptStorage);
    }
    auto keepAlive = config_.get<bool>("keepAlive", false);
    if (!keepAlive)
        return std::unexpected(std::move(keepAlive.error()));
    set_keep_alive(*keepAlive);
    return {};
}

std::expected<LuaCallbacks, StarException> Stagehand::make_stagehand_callbacks_() {
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("id", [&self = *this]() { return self.entity_id(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("position", [&self = *this]() { return self.position(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setPosition",
                                                  [&self = *this](Vec2F const& position) {
                                                      self.set_position(position);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("die", [&self = *this]() { self.dead_ = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("typeName", [&self = *this]() { return self.type_name(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("setUniqueId",
                                        [&self = *this](std::optional<String> uniqueId) {
                                            if (auto current = self.maybe_world();
                                                current && !current->get().has_world_permission(
                                                               WorldPermissionType::Build))
                                                return;
                                            self.set_unique_id(std::move(uniqueId));
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

ClientEntityMode Stagehand::client_entity_mode() const {
    return clientEntityMode_;
}

std::expected<String, StarException> Stagehand::type_name() const {
    return config_.get<String>("type");
}

MessageResponseResult Stagehand::receive_message(ConnectionId sendingConnection,
                                                 String const& message, JsonArray const& args) {
    if (!script_)
        return {};
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    bool const local = sendingConnection == currentWorld->get().connection();
    return run_script_([&] { return script_->handle_message(message, local, args); });
}

}  // namespace Star
