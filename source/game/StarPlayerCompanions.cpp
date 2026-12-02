import std;

import star.config_lua_bindings;
import star.drawable;
import star.entity_lua_bindings;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.lua;
import star.lua_components;
import star.matrix3;
import star.message_types;
import star.player;
import star.player_companions;
import star.player_lua_bindings;
import star.root;
import star.status_controller_lua_bindings;
import star.string;
import star.uuid;
import star.vector;
import star.world;

namespace Star {

namespace {

std::shared_ptr<CompanionGroup const> const& empty_companion_group() {
    static auto const empty = std::make_shared<CompanionGroup const>();
    return empty;
}

std::expected<std::shared_ptr<JsonObject const>, StarException>
find_optional_object(Json const& owner, String const& key) {
    auto value = owner.find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value || (*value)->get().is_null())
        return std::shared_ptr<JsonObject const>();
    return (*value)->get().object_ptr();
}

// Ordinary Json equality intentionally treats numeric representations as interchangeable.
// Storage must preserve the exact values, including those in unknown nested fields.
bool exact_json_equal(Json const& left, Json const& right) {
    if (left.type() != right.type())
        return false;
    switch (left.type()) {
        case Json::Type::Float:
            return std::bit_cast<std::uint64_t>(*left.to_double()) ==
                   std::bit_cast<std::uint64_t>(*right.to_double());
        case Json::Type::Array:
            {
                auto lhs = *left.array_ptr();
                auto rhs = *right.array_ptr();
                return lhs == rhs || std::ranges::equal(*lhs, *rhs, exact_json_equal);
            }
        case Json::Type::Object:
            {
                auto lhs = *left.object_ptr();
                auto rhs = *right.object_ptr();
                if (lhs == rhs)
                    return true;
                if (lhs->size() != rhs->size())
                    return false;
                for (auto const& [key, value] : *lhs) {
                    auto match = rhs->find_ref(key);
                    if (!match || !exact_json_equal(value, match->get()))
                        return false;
                }
                return true;
            }
        default:
            return left == right;
    }
}

// Call only after this drawable has been validated. This is the branch in
// Drawable::create where image size affects the stored transformation.
bool uses_image_metadata(Json const& entry, Drawable const& drawable) {
    if (!drawable.is_image())
        return false;
    auto transformation = *entry.find("transformation");
    return (!transformation || transformation->get().is_null()) &&
           *entry.get_bool("centered", true);
}

bool same_image_transformation(Mat3F const& left, Mat3F const& right) {
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t col = 0; col < 3; ++col) {
            if (std::bit_cast<std::uint32_t>(left[row][col]) !=
                std::bit_cast<std::uint32_t>(right[row][col]))
                return false;
        }
    }
    return true;
}

JsonArray encode_companion_group(CompanionGroup const& group) {
    JsonArray entries;
    entries.reserve(group.size());
    for (auto const& companion : group)
        entries.push_back(companion->to_json());
    return entries;
}

}  // namespace

std::expected<std::shared_ptr<Companion const>, StarException> Companion::create(Root& root,
                                                                                 Json const& json) {
    auto portrait_value = json.find("portrait");
    if (!portrait_value)
        return std::unexpected(std::move(portrait_value.error()));
    List<Drawable> portrait;
    bool portrait_uses_image_metadata = false;
    if (*portrait_value && !(*portrait_value)->get().is_null()) {
        auto entries = (*portrait_value)->get().array_ptr();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        if (!(*entries)->empty()) {
            auto metadata = root.image_metadata_database();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            portrait.reserve((*entries)->size());
            for (auto const& entry : **entries) {
                auto drawable = Drawable::create(**metadata, entry);
                if (!drawable)
                    return std::unexpected(std::move(drawable.error()));
                portrait_uses_image_metadata =
                    portrait_uses_image_metadata || uses_image_metadata(entry, *drawable);
                portrait.push_back(std::move(*drawable));
            }
        }
    }
    return std::make_shared<Companion const>(ConstructionKey{}, json, std::move(portrait),
                                             portrait_uses_image_metadata);
}

std::expected<std::shared_ptr<Companion const>, StarException>
Companion::refresh_portrait(Root& root) const {
    if (!m_portrait_uses_image_metadata)
        return std::shared_ptr<Companion const>();

    // This source already decoded successfully. Refresh only the drawables
    // whose centering can change when the image resources are reloaded.
    auto entries = *(*m_json.find("portrait"))->get().array_ptr();
    auto metadata = root.image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    List<Drawable> refreshed;
    for (std::size_t index = 0; index < entries->size(); ++index) {
        auto const& entry = (*entries)[index];
        auto const& previous = m_portrait[index];
        if (!uses_image_metadata(entry, previous)) {
            if (!refreshed.empty())
                refreshed.push_back(previous);
            continue;
        }
        auto drawable = Drawable::create(**metadata, entry);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        if (refreshed.empty()) {
            if (same_image_transformation(previous.image_part().transformation,
                                          drawable->image_part().transformation))
                continue;
            refreshed.reserve(entries->size());
            refreshed.append_range(std::span(m_portrait).first(index));
        }
        refreshed.push_back(std::move(*drawable));
    }
    if (refreshed.empty())
        return std::shared_ptr<Companion const>();
    return std::make_shared<Companion const>(ConstructionKey{}, m_json, std::move(refreshed), true);
}

std::expected<Uuid, StarException> Companion::pod_uuid() const {
    auto text = m_json.get_string("podUuid");
    if (!text)
        return std::unexpected(std::move(text.error()));
    return Uuid::from_hex((*text).utf8());
}

std::expected<std::optional<String>, StarException> Companion::name() const {
    return m_json.opt_string("name");
}

std::expected<std::optional<String>, StarException> Companion::description() const {
    return m_json.opt_string("description");
}

std::expected<std::optional<float>, StarException>
Companion::status_value(String const& group, String const& name) const {
    auto status = m_json.find("status");
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (!*status || (*status)->get().is_null())
        return std::optional<float>();
    auto values = (*status)->get().find(group);
    if (!values)
        return std::unexpected(std::move(values.error()));
    if (!*values || (*values)->get().is_null())
        return std::optional<float>();
    return (*values)->get().opt_float(name);
}

std::expected<std::optional<float>, StarException> Companion::resource(String const& name) const {
    return status_value("resources", name);
}

std::expected<std::optional<float>, StarException>
Companion::resource_max(String const& name) const {
    return status_value("resourceMax", name);
}

std::expected<std::optional<float>, StarException> Companion::stat(String const& name) const {
    return status_value("stats", name);
}

PlayerCompanions::PlayerCompanions(Root& root, Json const& config)
    : m_root(root),
      m_config(config),
      m_script_component(root) {}

std::expected<void, StarException> PlayerCompanions::disk_load(Json const& store) {
    auto storage = find_optional_object(store, "scriptStorage");
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto categories = find_optional_object(store, "companions");
    if (!categories)
        return std::unexpected(std::move(categories.error()));

    StringMap<std::shared_ptr<CompanionGroup const>> loaded;
    if (*categories) {
        loaded.reserve((*categories)->size());
        for (auto const& [category, value] : **categories) {
            auto entries = value.array_ptr();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            auto group = decode_category(category, **entries);
            if (!group)
                return std::unexpected(std::move(group.error()));
            loaded.set(category, std::move(*group));
        }
    }

    // No companion state is published unless the complete input decoded and
    // setting storage (including in an active Lua context) also succeeded.
    auto stored = m_script_component.set_script_storage(*storage ? **storage : JsonObject());
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    m_companions.swap(loaded);
    return {};
}

std::expected<Json, StarException> PlayerCompanions::disk_store() const {
    auto storage = m_script_component.get_script_storage();
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    JsonObject companions;
    companions.reserve(m_companions.size());
    for (auto const& [category, group] : m_companions)
        companions.set(category, encode_companion_group(*group));
    return JsonObject{{"scriptStorage", std::move(*storage)},
                      {"companions", std::move(companions)}};
}

std::shared_ptr<CompanionGroup const>
PlayerCompanions::category_snapshot(String const& category) const {
    if (auto group = m_companions.find_ref(category))
        return group->get();
    return empty_companion_group();
}

std::shared_ptr<Companion const> PlayerCompanions::first_companion(String const& category) const {
    if (auto group = m_companions.find_ref(category); group && !group->get()->empty())
        return group->get()->front();
    return {};
}

std::expected<std::shared_ptr<CompanionGroup const>, StarException>
PlayerCompanions::decode_category(String const& category, JsonArray const& entries) const {
    if (entries.empty())
        return empty_companion_group();

    auto previous = category_snapshot(category);
    CompanionGroup decoded;
    bool changed = entries.size() != previous->size();
    if (changed)
        decoded.reserve(entries.size());
    for (std::size_t index = 0; index < entries.size(); ++index) {
        auto const& entry = entries[index];
        auto companion =
            index < previous->size() && exact_json_equal(entry, (*previous)[index]->to_json())
                ? (*previous)[index]->refresh_portrait(m_root)
                : Companion::create(m_root, entry);
        if (!companion)
            return std::unexpected(std::move(companion.error()));
        if (!changed && *companion) {
            changed = true;
            decoded.reserve(entries.size());
            decoded.append_range(std::span(*previous).first(index));
        }
        if (changed)
            decoded.push_back(*companion ? std::move(*companion) : (*previous)[index]);
    }
    if (!changed)
        return previous;
    return std::make_shared<CompanionGroup const>(std::move(decoded));
}

std::expected<void, StarException> PlayerCompanions::init(Player& player, World& world) {
    auto setup = [&]() -> std::expected<void, StarException> {
        auto scripts_json = m_config.get("scripts", JsonArray());
        if (!scripts_json)
            return std::unexpected(std::move(scripts_json.error()));
        auto scripts = json_to_string_list(*scripts_json);
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        auto installed = m_script_component.set_scripts(std::move(*scripts));
        if (!installed)
            return std::unexpected(std::move(installed.error()));
        auto delta = m_config.get_int("scriptDelta", 10);
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        m_script_component.set_update_delta(*delta);
        auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
            -> std::expected<void, StarException> {
            if (!callbacks)
                return std::unexpected(std::move(callbacks.error()));
            return m_script_component.add_callbacks(std::move(name), std::move(*callbacks));
        };
        if (auto result = add("entity", lua_bindings::makeEntityCallbacks(player)); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("player", lua_bindings::make_player_callbacks(m_root, player));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("status", lua_bindings::make_status_controller_callbacks(
                                            player.status_controller()));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("playerCompanions", make_companions_callbacks()); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = add("config", lua_bindings::makeConfigCallbacks(
                                            [this](String const& name, Json const& def) {
                                                return m_config.query(name, def);
                                            }));
            !result)
            return std::unexpected(std::move(result.error()));
        return recover_lua_script_error(m_script_component.init(world));
    }();
    if (!setup) {
        auto cleanup = uninit();
        if (!cleanup)
            return std::unexpected(setup.error().with_context(
                Star::format("Companion initialization rollback failed: {}",
                             cleanup.error().what())));
    }
    return setup;
}

std::expected<void, StarException> PlayerCompanions::uninit() {
    std::optional<StarException> error;
    auto remember = [&](StarException next) {
        if (error)
            *error = error->with_context(next.what());
        else
            error = std::move(next);
    };
    if (auto stopped = recover_lua_script_error(m_script_component.uninit()); !stopped)
        remember(std::move(stopped.error()));
    for (auto const& name : std::initializer_list<std::string_view>{"entity", "player", "status",
                                                                    "playerCompanions", "config"}) {
        if (auto removed = m_script_component.remove_callbacks(name); !removed)
            remember(std::move(removed.error()));
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> PlayerCompanions::dismiss_companion(String const& category,
                                                                       Uuid const& pod_uuid) {
    auto result = recover_lua_script_error(
        m_script_component.invoke("dismissCompanion", category, pod_uuid.hex()));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

MessageResponseResult PlayerCompanions::receive_message(String const& message, bool local_message,
                                                        JsonArray const& args) {
    return recover_lua_script_error(
        m_script_component.handle_message(message, local_message, args));
}

std::expected<void, StarException> PlayerCompanions::update(float dt) {
    auto updated =
        recover_lua_script_error(m_script_component.update(m_script_component.update_dt(dt)));
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    return {};
}

std::expected<LuaCallbacks, StarException> PlayerCompanions::make_companions_callbacks() {
    LuaCallbacks callbacks;
    auto get = callbacks.register_callback("getCompanions", [this](String const& category) {
        if (auto group = m_companions.find_ref(category))
            return encode_companion_group(*group->get());
        return JsonArray();
    });
    if (!get)
        return std::unexpected(std::move(get.error()));
    auto set = callbacks.register_callback("setCompanions",
                                           [this](String const& category, JsonArray const& entries)
                                               -> std::expected<void, StarException> {
                                               auto group = decode_category(category, entries);
                                               if (!group)
                                                   return std::unexpected(std::move(group.error()));
                                               auto existing = m_companions.find_ref(category);
                                               if (!existing)
                                                   m_companions.set(category, std::move(*group));
                                               else if (existing->get() != *group)
                                                   existing->get() = std::move(*group);
                                               return {};
                                           });
    if (!set)
        return std::unexpected(std::move(set.error()));
    return callbacks;
}

}  // namespace Star
