import star.json;
import star.json_extra;
import star.thread;
import star.data_stream;
import star.game_types;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.string;
import star.format;

import star.uuid;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;

import star.universe_settings;

import star.algorithm;
namespace Star {

std::expected<UniverseFlagAction, StarException> parse_universe_flag_action(Json const& json) {
    auto action_type = json.get_string("type");
    if (!action_type)
        return std::unexpected(std::move(action_type.error()));
    if (*action_type != "placeDungeon")
        return std::unexpected(
            StarException::format("Unsupported universe flag action type {}", *action_type));
    auto dungeon = json.get_string("dungeonId");
    if (!dungeon)
        return std::unexpected(std::move(dungeon.error()));
    auto instance = json.get_string("targetInstance");
    if (!instance)
        return std::unexpected(std::move(instance.error()));
    auto position_data = json.get("targetPosition");
    if (!position_data)
        return std::unexpected(std::move(position_data.error()));
    auto position = json_to_vec2i(*position_data);
    if (!position)
        return std::unexpected(std::move(position.error()));
    return PlaceDungeonFlagAction{std::move(*dungeon), std::move(*instance), *position};
}

UniverseSettings::UniverseSettings(Root& root) : m_root(root), m_uuid(root.random()) {}

std::expected<std::shared_ptr<UniverseSettings>, StarException>
UniverseSettings::create(Root& root) {
    auto settings = std::shared_ptr<UniverseSettings>(new UniverseSettings(root));
    auto loaded = settings->loadFlagActions();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return settings;
}

std::expected<std::shared_ptr<UniverseSettings>, StarException>
UniverseSettings::create(Root& root, Json const& json) {
    auto settings = std::shared_ptr<UniverseSettings>(new UniverseSettings(root));
    auto uuidText = json.get_string("uuid");
    if (!uuidText)
        return std::unexpected(std::move(uuidText.error()));
    auto uuid = Uuid::from_hex((*uuidText).utf8());
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto flagData = json.get("flags");
    if (!flagData)
        return std::unexpected(std::move(flagData.error()));
    auto flags = json_to_string_set(*flagData);
    if (!flags)
        return std::unexpected(std::move(flags.error()));
    settings->m_uuid = std::move(*uuid);
    settings->m_flags = std::move(*flags);
    auto loaded = settings->loadFlagActions();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return settings;
}

Json UniverseSettings::toJson() const {
    std::lock_guard locker(m_lock);

    return JsonObject{{"uuid", m_uuid.hex()}, {"flags", json_from_string_set(m_flags)}};
}

Uuid UniverseSettings::uuid() const {
    return m_uuid;
}

StringSet UniverseSettings::flags() const {
    std::lock_guard locker(m_lock);

    return m_flags;
}

std::expected<void, StarException> UniverseSettings::setFlag(String const& flag) {
    std::lock_guard locker(m_lock);

    if (m_flags.add(flag)) {
        auto logged = m_root.logger().info("Universe flags set to {}", m_flags);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        if (auto flagActions = m_flagActions.maybe(flag)) {
            m_pendingFlagActions.append_range(*flagActions);
        } else {
            auto logged = m_root.logger().info("No actions configured for universe flag {}", flag);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    return {};
}

std::optional<List<UniverseFlagAction>> UniverseSettings::pullPendingFlagActions() {
    if (!m_pendingFlagActions.empty())
        return std::exchange(m_pendingFlagActions, {});
    return {};
}

List<UniverseFlagAction> UniverseSettings::currentFlagActions() const {
    List<UniverseFlagAction> res;
    for (String const& flag : m_flags) {
        if (auto flagActions = m_flagActions.maybe(flag))
            res.append_range(*flagActions);
    }
    return res;
}

List<UniverseFlagAction>
UniverseSettings::currentFlagActionsForInstanceWorld(String const& instance_name) const {
    List<UniverseFlagAction> res;
    for (String const& flag : m_flags) {
        for (auto flag_action : m_flagActions.maybe(flag).value_or(List<UniverseFlagAction>{})) {
            if (std::holds_alternative<PlaceDungeonFlagAction>(flag_action) &&
                std::get<PlaceDungeonFlagAction>(flag_action).target_instance == instance_name)
                res.push_back(flag_action);
        }
    }
    return res;
}

void UniverseSettings::resetFlags() {
    m_flags.clear();
}

std::expected<void, StarException> UniverseSettings::loadFlagActions() {
    auto assets = m_root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/universeflags.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto entries = config->iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    StringMap<List<UniverseFlagAction>> actions_by_flag;
    for (auto const& entry : *entries) {
        auto actions_data = entry.second.get("actions");
        if (!actions_data)
            return std::unexpected(std::move(actions_data.error()));
        auto action_array = actions_data->iterate_array();
        if (!action_array)
            return std::unexpected(std::move(action_array.error()));
        List<UniverseFlagAction> actions;
        for (auto const& action_config : *action_array) {
            auto action = parse_universe_flag_action(action_config);
            if (!action)
                return std::unexpected(std::move(action.error()));
            actions.push_back(std::move(*action));
        }
        actions_by_flag[entry.first] = std::move(actions);
    }
    m_flagActions = std::move(actions_by_flag);
    return {};
}

}  // namespace Star
