import star.json;
import star.json_schema;
import star.vector;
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

namespace Star {

namespace {
std::expected<PlaceDungeonFlagAction, StarException> parse_flag_action(Json const& json) {
    auto actionType = json.get<String>("type");
    if (!actionType)
        return std::unexpected(std::move(actionType.error()));
    if (*actionType != "placeDungeon")
        return std::unexpected(
            StarException::format("Unsupported universe flag action type {}", *actionType));
    constexpr auto ACTION =
        json_read_schema(json_fields::read_required("dungeonId",
                                                    &PlaceDungeonFlagAction::dungeonId),
                         json_fields::read_required("targetInstance",
                                                    &PlaceDungeonFlagAction::targetInstance),
                         json_fields::read_required("targetPosition",
                                                    &PlaceDungeonFlagAction::targetPosition));
    PlaceDungeonFlagAction result;
    if (auto read = ACTION.read_into(json, result); !read)
        return std::unexpected(std::move(read.error()));
    return result;
}

constexpr char FLAG_CATALOG_PATH[] = "/universeflags.config";

std::expected<StringMap<List<PlaceDungeonFlagAction>>, StarException>
load_flag_actions(Assets const& assets) {
    auto config = assets.json(FLAG_CATALOG_PATH);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto entries = config->object_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    StringMap<List<PlaceDungeonFlagAction>> catalog;
    for (auto const& [flag, entry] : entries->get()) {
        auto data = entry.get("actions");
        if (!data)
            return std::unexpected(std::move(data.error()));
        auto array = data->array_ref();
        if (!array)
            return std::unexpected(std::move(array.error()));
        auto& actions = catalog[flag];
        actions.reserve(array->get().size());
        for (auto const& actionConfig : array->get()) {
            auto action = parse_flag_action(actionConfig);
            if (!action)
                return std::unexpected(
                    std::move(action.error())
                        .with_context(Star::format("Parsing action for universe flag '{}'", flag)));
            actions.push_back(std::move(*action));
        }
    }
    return catalog;
}
}  // namespace

UniverseSettings::UniverseSettings(ConstructionKey, Root& root, Stored stored,
                                   std::shared_ptr<ActionCatalog const> catalog)
    : root_(root),
      uuid_(stored.uuid),
      flags_(std::move(stored.flags)),
      catalog_(std::move(catalog)) {}

std::expected<std::shared_ptr<UniverseSettings>, StarException>
UniverseSettings::create(Root& root) {
    return create(root, Stored{Uuid(root.random()), {}});
}

std::expected<UniverseSettings::Stored, StarException> UniverseSettings::decode(Json const& json) {
    constexpr auto SETTINGS =
        json_read_schema(json_fields::read_required("uuid", &Stored::uuid,
                                                    [](Json const& value) {
                                                        return value.string_ref().and_then(
                                                            [](auto text) {
                                                                return Uuid::from_hex(
                                                                    text.get().utf8());
                                                            });
                                                    }),
                         json_fields::read_required("flags", &Stored::flags));
    Stored result{Uuid::nil(), {}};
    if (auto read = SETTINGS.read_into(json, result); !read)
        return std::unexpected(std::move(read.error()));
    return result;
}

std::expected<std::shared_ptr<UniverseSettings>, StarException>
UniverseSettings::create(Root& root, Stored stored) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto catalog = load_flag_actions(**assets);
    if (!catalog)
        return std::unexpected((*assets)->with_asset_context(std::move(catalog.error()),
                                                             FLAG_CATALOG_PATH,
                                                             "Loading universe flag actions"));
    return std::make_shared<UniverseSettings>(ConstructionKey{}, root, std::move(stored),
                                              std::make_shared<ActionCatalog const>(
                                                  std::move(*catalog)));
}

std::shared_ptr<UniverseSettings> UniverseSettings::create_isolated() const {
    return std::make_shared<UniverseSettings>(ConstructionKey{}, root_,
                                              Stored{Uuid(root_.random()), {}}, catalog_);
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

bool UniverseSettings::has_flag(String const& flag) const {
    std::lock_guard locker(lock_);
    return flags_.contains(flag);
}

std::expected<void, StarException> UniverseSettings::set_flag(String const& flag) {
    bool configured = false;
    {
        std::lock_guard locker(lock_);
        if (!flags_.add(flag))
            return {};
        if (auto actions = catalog_->find_ref(flag)) {
            pendingFlagActions_.append_range(actions->get());
            configured = true;
        }
    }
    // Log sinks can fail or re-enter. Both the flag and its actions are already visible.
    if (auto logged = root_.logger().info("Universe flag set: {}", flag); !logged)
        return logged;
    if (!configured)
        return root_.logger().info("No actions configured for universe flag {}", flag);
    return {};
}

List<PlaceDungeonFlagAction> UniverseSettings::pull_pending_flag_actions() {
    std::lock_guard locker(lock_);
    return std::exchange(pendingFlagActions_, {});
}

List<PlaceDungeonFlagAction>
UniverseSettings::current_flag_actions_for_instance_world(String const& instanceName) const {
    std::lock_guard locker(lock_);
    List<PlaceDungeonFlagAction> res;
    for (String const& flag : flags_) {
        if (auto actions = catalog_->find_ref(flag)) {
            for (auto const& action : actions->get()) {
                if (action.targetInstance == instanceName)
                    res.push_back(action);
            }
        }
    }
    return res;
}

void UniverseSettings::reset_flags() {
    std::lock_guard locker(lock_);
    flags_.clear();
}

}  // namespace Star
