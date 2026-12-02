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
    auto actionType = json.get_string("type");
    if (!actionType)
        return std::unexpected(std::move(actionType.error()));
    if (*actionType != "placeDungeon")
        return std::unexpected(
            StarException::format("Unsupported universe flag action type {}", *actionType));
    auto dungeon = json.get_string("dungeonId");
    if (!dungeon)
        return std::unexpected(std::move(dungeon.error()));
    auto instance = json.get_string("targetInstance");
    if (!instance)
        return std::unexpected(std::move(instance.error()));
    auto positionData = json.get("targetPosition");
    if (!positionData)
        return std::unexpected(std::move(positionData.error()));
    auto position = json_to_vec2i(*positionData);
    if (!position)
        return std::unexpected(std::move(position.error()));
    return PlaceDungeonFlagAction{std::move(*dungeon), std::move(*instance), *position};
}

UniverseSettings::UniverseSettings(Root& root) : root_(root), uuid_(root.random()) {}

std::expected<std::shared_ptr<UniverseSettings>, StarException>
UniverseSettings::create(Root& root) {
    auto settings = std::shared_ptr<UniverseSettings>(new UniverseSettings(root));
    auto loaded = settings->load_flag_actions_();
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
    settings->uuid_ = std::move(*uuid);
    settings->flags_ = std::move(*flags);
    auto loaded = settings->load_flag_actions_();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return settings;
}

Json UniverseSettings::to_json() const {
    std::lock_guard locker(lock_);

    return JsonObject{{"uuid", uuid_.hex()}, {"flags", json_from_string_set(flags_)}};
}

Uuid UniverseSettings::uuid() const {
    return uuid_;
}

StringSet UniverseSettings::flags() const {
    std::lock_guard locker(lock_);

    return flags_;
}

std::expected<void, StarException> UniverseSettings::set_flag(String const& flag) {
    std::lock_guard locker(lock_);

    if (flags_.add(flag)) {
        auto logged = root_.logger().info("Universe flags set to {}", flags_);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        if (auto flagActions = flagActions_.maybe(flag)) {
            pendingFlagActions_.append_range(*flagActions);
        } else {
            auto logged = root_.logger().info("No actions configured for universe flag {}", flag);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    return {};
}

std::optional<List<UniverseFlagAction>> UniverseSettings::pull_pending_flag_actions() {
    if (!pendingFlagActions_.empty())
        return std::exchange(pendingFlagActions_, {});
    return {};
}

List<UniverseFlagAction> UniverseSettings::current_flag_actions() const {
    List<UniverseFlagAction> res;
    for (String const& flag : flags_) {
        if (auto flagActions = flagActions_.maybe(flag))
            res.append_range(*flagActions);
    }
    return res;
}

List<UniverseFlagAction>
UniverseSettings::current_flag_actions_for_instance_world(String const& instanceName) const {
    List<UniverseFlagAction> res;
    for (String const& flag : flags_) {
        for (auto flagAction : flagActions_.maybe(flag).value_or(List<UniverseFlagAction>{})) {
            if (std::holds_alternative<PlaceDungeonFlagAction>(flagAction) &&
                std::get<PlaceDungeonFlagAction>(flagAction).targetInstance == instanceName)
                res.push_back(flagAction);
        }
    }
    return res;
}

void UniverseSettings::reset_flags() {
    flags_.clear();
}

std::expected<void, StarException> UniverseSettings::load_flag_actions_() {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/universeflags.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto entries = config->iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    StringMap<List<UniverseFlagAction>> actionsByFlag;
    for (auto const& entry : *entries) {
        auto actionsData = entry.second.get("actions");
        if (!actionsData)
            return std::unexpected(std::move(actionsData.error()));
        auto actionArray = actionsData->iterate_array();
        if (!actionArray)
            return std::unexpected(std::move(actionArray.error()));
        List<UniverseFlagAction> actions;
        for (auto const& actionConfig : *actionArray) {
            auto action = parse_universe_flag_action(actionConfig);
            if (!action)
                return std::unexpected(std::move(action.error()));
            actions.push_back(std::move(*action));
        }
        actionsByFlag[entry.first] = std::move(actions);
    }
    flagActions_ = std::move(actionsByFlag);
    return {};
}

}  // namespace Star
