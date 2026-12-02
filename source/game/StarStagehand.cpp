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
    return create_from_config(root, std::move(config), ConfigSource::Local);
}

std::expected<std::shared_ptr<Stagehand>, StarException>
Stagehand::create(Root& root, ByteArray const& store_data, NetCompatibilityRules) {
    auto config = DataStreamBuffer::deserialize<Json>(store_data.span());
    if (!config)
        return std::unexpected(std::move(config.error()));
    return create_from_config(root, std::move(*config), ConfigSource::Network);
}

std::expected<std::shared_ptr<Stagehand>, StarException>
Stagehand::create_from_config(Root& root, Json&& config, ConfigSource source) {
    auto stagehand = std::make_shared<Stagehand>(ConstructionKey{}, root);

    // The first network state encodes these fields in registration order.
    if (auto result = stagehand->m_net_group.add_net_element(stagehand->m_x_position); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = stagehand->m_net_group.add_net_element(stagehand->m_y_position); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = stagehand->m_net_group.add_net_element(stagehand->m_unique_id_net_state);
        !result)
        return std::unexpected(std::move(result.error()));

    // For a network replica the ID comes from that state, not the creation config.
    if (source == ConfigSource::Local) {
        auto unique_id = config.opt_string("uniqueId");
        if (!unique_id)
            return std::unexpected(std::move(unique_id.error()));
        stagehand->set_unique_id(std::move(*unique_id));
    }
    stagehand->m_config = std::move(config);
    if (auto result = stagehand->read_config(); !result)
        return std::unexpected(std::move(result.error()));
    return stagehand;
}

std::expected<Json, StarException> Stagehand::disk_store() const {
    auto save_data = m_config.to_object();
    if (!save_data)
        return std::unexpected(std::move(save_data.error()));
    (*save_data)["position"] = json_from_vec2f(position());
    (*save_data)["uniqueId"] = json_from_optional(uniqueId());
    if (m_scripted) {
        if (m_script) {
            auto storage = m_script->get_script_storage();
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            (*save_data)["scriptStorage"] = Json(std::move(*storage));
        } else {
            (*save_data)["scriptStorage"] = Json(m_script_storage.value_or(JsonObject{}));
        }
    }
    return Json(std::move(*save_data));
}

std::expected<ByteArray, StarException> Stagehand::net_store(NetCompatibilityRules) const {
    return DataStreamBuffer::serialize(m_config);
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
auto Stagehand::run_script(Function&& function) -> std::invoke_result_t<Function&> {
    auto const nested = std::exchange(m_executing_script, true);
    auto restore = make_scope_exit([&] { m_executing_script = nested; });
    auto result = recover_lua_script_error(std::invoke(function));
    // Keep the component and old Entity identity until its last Lua frame,
    // including any deferred shutdown hooks, has returned to native code.
    if (!nested && m_script_uninit_pending) {
        if (auto detached = finish_script_uninit(); !detached) {
            if (!result)
                return std::unexpected(
                    std::move(result.error())
                        .with_related(detached.error(), "Stagehand script detachment also failed"));
            return std::unexpected(std::move(detached.error()));
        }
    }
    return result;
}

std::expected<void, StarException> Stagehand::init(World& world, EntityId entity_id,
                                                   EntityMode mode) {
    if (auto result = Entity::init(world, entity_id, mode); !result)
        return result;
    if (!m_scripted || mode != EntityMode::Master)
        return {};

    auto result = init_script(world);
    if (!result) {
        if (auto cleanup = uninit(); !cleanup)
            return std::unexpected(
                std::move(result.error())
                    .with_related(cleanup.error(),
                                  "Stagehand initialization rollback also failed"));
    } else if (!inWorld()) {
        return std::unexpected(
            EntityException("Stagehand was uninitialized during initialization"));
    }
    return result;
}

std::expected<void, StarException> Stagehand::init_script(World& world) {
    auto& script = m_script.emplace(root());
    script.set_update_delta(m_script_delta);
    if (m_script_storage) {
        if (auto result = script.set_script_storage(std::move(*m_script_storage)); !result)
            return result;
        m_script_storage.reset();
    }
    if (auto result = script.set_scripts(std::move(m_scripts)); !result)
        return result;

    auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
        -> std::expected<void, StarException> {
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        return script.add_callbacks(std::move(name), std::move(*callbacks));
    };
    if (auto result = add("stagehand", make_stagehand_callbacks()); !result)
        return result;
    if (auto result = add("config", lua_bindings::makeConfigCallbacks(
                                        [this](String const& name, Json const& default_value) {
                                            return m_config.query(name, default_value);
                                        }));
        !result)
        return result;
    if (auto result = add("entity", lua_bindings::makeEntityCallbacks(*this)); !result)
        return result;
    if (auto result =
            add("behavior", lua_bindings::make_behavior_callbacks(root(), script.behaviors));
        !result)
        return result;
    return run_script([&] { return script.init(world); });
}

std::expected<void, StarException> Stagehand::uninit() {
    if (m_script_uninit_pending || !inWorld())
        return {};
    if (!m_script)
        return Entity::uninit();
    m_script_uninit_pending = true;
    return run_script([this] { return m_script->uninit(); });
}

std::expected<void, StarException> Stagehand::finish_script_uninit() {
    m_scripts = std::move(*m_script).take_scripts();
    m_script_storage = std::move(*m_script).take_saved_storage();
    m_script_delta = m_script->update_delta();
    // The context and its threads are gone; discard all installed callbacks,
    // including "behavior", before the host can be constructed for a new world.
    m_script.reset();
    m_script_uninit_pending = false;
    return Entity::uninit();
}

EntityType Stagehand::entity_type() const {
    return EntityType::Stagehand;
}

void Stagehand::set_position(Vec2F const& position) {
    m_x_position.set(position[0]);
    m_y_position.set(position[1]);
}

Vec2F Stagehand::position() const {
    return {m_x_position.get(), m_y_position.get()};
}

RectF Stagehand::meta_bound_box() const {
    return m_bound_box;
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Stagehand::write_net_state(std::uint64_t from_version, NetCompatibilityRules rules) {
    return m_net_group.write_net_state(from_version, rules);
}

std::expected<void, StarException> Stagehand::read_net_state(ByteArray const& data,
                                                             float interpolation_time,
                                                             NetCompatibilityRules rules) {
    return m_net_group.read_net_state(data, interpolation_time, rules);
}

std::expected<String, StarException> Stagehand::name() const {
    return type_name();
}

std::expected<void, StarException> Stagehand::update(float dt, std::uint64_t) {
    if (m_script) {
        auto result = run_script([&] { return m_script->update(m_script->update_dt(dt)); });
        if (!result)
            return std::unexpected(std::move(result.error()));
    }

    auto current_world = maybeWorld();
    if (!current_world || !current_world->get().isClient())
        return {};
    auto& logger = root().spatialLogger();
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
    return m_dead;
}

std::expected<std::optional<LuaValue>, StarException>
Stagehand::call_script(String const& function, LuaVariadic<LuaValue> const& args) {
    if (!m_script)
        return {};
    return run_script([&] { return m_script->invoke(function, args); });
}

std::expected<std::optional<LuaValue>, StarException> Stagehand::eval_script(String const& code) {
    if (!m_script)
        return {};
    return run_script([&] { return m_script->eval(code); });
}

std::expected<Json, StarException> Stagehand::config_value(String const& name,
                                                           Json const& def) const {
    return m_config.query(name, def);
}

Stagehand::Stagehand(ConstructionKey, Root& root) : Entity(root) {
    setPersistent(true);

    m_net_group.set_needs_load_callback(
        [&self = *this](bool) -> std::expected<void, StarException> {
            self.set_unique_id(self.m_unique_id_net_state.get());
            return {};
        });
    m_net_group.set_needs_store_callback([&self = *this]() -> std::expected<void, StarException> {
        self.m_unique_id_net_state.set(self.uniqueId());
        return {};
    });
}

std::expected<void, StarException> Stagehand::read_config() {
    auto scripts_json = m_config.find("scripts");
    if (!scripts_json)
        return std::unexpected(std::move(scripts_json.error()));
    m_scripted = scripts_json->has_value();
    auto mode = m_config.find("clientEntityMode");
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    if (*mode && !(**mode).get().is_null()) {
        auto name = (**mode).get().string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (!ClientEntityModeNames)
            return std::unexpected(ClientEntityModeNames.error());
        auto client_mode = ClientEntityModeNames->get_left(name->get());
        if (!client_mode)
            return std::unexpected(std::move(client_mode.error()));
        m_client_entity_mode = client_mode->get();
    } else {
        m_client_entity_mode = ClientEntityMode::ClientSlaveOnly;
    }

    auto position_json = m_config.find("position");
    if (!position_json)
        return std::unexpected(std::move(position_json.error()));
    if (*position_json && !(**position_json).get().is_null()) {
        auto position = json_to_vec2f((**position_json).get());
        if (!position)
            return std::unexpected(std::move(position.error()));
        set_position(*position);
    }

    m_bound_box = RectF(-5.0f, -5.0f, 5.0f, 5.0f);
    auto area_json = m_config.find("broadcastArea");
    if (!area_json)
        return std::unexpected(std::move(area_json.error()));
    if (*area_json && !(**area_json).get().is_null()) {
        auto broadcast_area = json_to_rectf((**area_json).get());
        if (!broadcast_area)
            return std::unexpected(std::move(broadcast_area.error()));
        auto size = broadcast_area->size();
        if (!(size[0] < 0.0f || size[1] < 0.0f))
            m_bound_box = *broadcast_area;
    }

    if (m_scripted) {
        if (!(**scripts_json).get().is_null()) {
            auto scripts = json_to_string_list((**scripts_json).get());
            if (!scripts)
                return std::unexpected(std::move(scripts.error()));
            m_scripts = std::move(*scripts);
        }

        auto script_delta = m_config.get_int("scriptDelta", 5);
        if (!script_delta)
            return std::unexpected(std::move(script_delta.error()));
        if (!std::in_range<unsigned>(*script_delta))
            return std::unexpected(JsonException::format("scriptDelta must be between 0 and {}",
                                                         std::numeric_limits<unsigned>::max()));
        m_script_delta = static_cast<unsigned>(*script_delta);

        auto script_storage = m_config.opt_object("scriptStorage");
        if (!script_storage)
            return std::unexpected(std::move(script_storage.error()));
        m_script_storage = std::move(*script_storage);
    }
    auto keep_alive = m_config.get_bool("keepAlive", false);
    if (!keep_alive)
        return std::unexpected(std::move(keep_alive.error()));
    setKeepAlive(*keep_alive);
    return {};
}

std::expected<LuaCallbacks, StarException> Stagehand::make_stagehand_callbacks() {
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("id", [&self = *this]() { return self.entityId(); });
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
    if (auto result = callbacks.register_callback("die", [&self = *this]() { self.m_dead = true; });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("typeName", [&self = *this]() { return self.type_name(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("setUniqueId",
                                                  [&self = *this](std::optional<String> unique_id) {
                                                      self.set_unique_id(std::move(unique_id));
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

ClientEntityMode Stagehand::client_entity_mode() const {
    return m_client_entity_mode;
}

std::expected<String, StarException> Stagehand::type_name() const {
    return m_config.get_string("type");
}

MessageResponseResult Stagehand::receive_message(ConnectionId sending_connection,
                                                 String const& message, JsonArray const& args) {
    if (!m_script)
        return {};
    auto current_world = world();
    if (!current_world)
        return std::unexpected(std::move(current_world.error()));
    bool const local = sending_connection == current_world->get().connection();
    return run_script([&] { return m_script->handle_message(message, local, args); });
}

}  // namespace Star
