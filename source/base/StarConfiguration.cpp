import std;
import star.format;
import star.json;
import star.map;
import star.json_path;
import star.unicode;
import star.string;
import star.configuration;

namespace Star {

namespace {
String const HUMANOID_HEAD_ROTATION_KEY = "humanoidHeadRotation";
}

Configuration::Configuration(Json defaultConfiguration, Json currentConfiguration)
    : defaults_(std::move(defaultConfiguration)),
      current_{std::move(currentConfiguration)} {}

Json Configuration::current_configuration() const {
    std::lock_guard locker(mutex_);
    return current_.value;
}

ConfigurationSnapshot Configuration::snapshot() const {
    std::lock_guard locker(mutex_);
    return current_;
}

std::expected<Json, StarException> Configuration::get(String const& key, Json def) const {
    std::lock_guard locker(mutex_);
    return current_.value.get(key, std::move(def));
}

std::expected<Json, StarException> Configuration::get_path(String const& path, Json def) const {
    std::lock_guard locker(mutex_);
    return current_.value.query(path, std::move(def));
}

std::expected<Json, StarException> Configuration::get_default(String const& key) const {
    return defaults_.get(key, {});
}

std::expected<bool, StarException> Configuration::humanoid_head_rotation_enabled() const {
    std::lock_guard locker(mutex_);
    if (!humanoidHeadRotation_)
        humanoidHeadRotation_ = current_.value.get_bool(HUMANOID_HEAD_ROTATION_KEY, true);
    return *humanoidHeadRotation_;
}

std::expected<void, StarException> Configuration::set(String const& key, Json const& value) {
    if (key == "configurationVersion")
        return std::unexpected(ConfigurationException("cannot set configurationVersion"));

    std::lock_guard locker(mutex_);
    auto updated = value ? current_.value.set(key, value) : current_.value.erase(key);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    current_.value = std::move(*updated);
    ++current_.revision;
    if (key == HUMANOID_HEAD_ROTATION_KEY)
        humanoidHeadRotation_.reset();
    return {};
}

std::expected<void, StarException> Configuration::set_path(String const& path, Json const& value) {
    if (path.empty())
        return std::unexpected(
            ConfigurationException("cannot replace or erase the configuration root"));

    bool touchesHeadRotation = false;
    auto parseComponent =
        [&](String& component, String const& query,
            Utf8Cursor& cursor) -> std::expected<json_path::TypeHint, StarException> {
        bool first = cursor.offset() == 0;
        auto parsed = json_path::parse_query_path(component, query, cursor);
        if (parsed && first) {
            if (component == "configurationVersion")
                return std::unexpected(ConfigurationException("cannot set configurationVersion"));
            touchesHeadRotation = component == HUMANOID_HEAD_ROTATION_KEY;
        }
        return parsed;
    };
    std::lock_guard locker(mutex_);
    auto updated = value ? json_path::path_set(current_.value, parseComponent, path, value)
                         : json_path::path_remove(current_.value, parseComponent, path);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    current_.value = std::move(*updated);
    ++current_.revision;
    if (touchesHeadRotation)
        humanoidHeadRotation_.reset();
    return {};
}

namespace {

std::expected<void, StarException>
replace_member(JsonObject& object, std::span<std::reference_wrapper<String const> const> keys,
               Json value) {
    auto const& key = keys.front().get();
    if (keys.size() == 1) {
        if (value.is_null())
            object.erase(key);
        else
            object[key] = std::move(value);
        return {};
    }
    auto existing = object.find_ref(key);
    JsonObject child;
    if (existing && existing->get().is_type(Json::Type::Object)) {
        auto members = existing->get().to_object();
        if (!members)
            return std::unexpected(std::move(members.error()));
        child = std::move(*members);
    } else if (value.is_null()) {
        return {};
    }
    if (auto result = replace_member(child, keys.subspan(1), std::move(value)); !result)
        return result;
    if (existing)
        existing->get() = Json(std::move(child));
    else
        object.emplace(key, Json(std::move(child)));
    return {};
}

}  // namespace

std::expected<void, StarException>
Configuration::set_object_path(std::span<std::reference_wrapper<String const> const> keys,
                               Json value) {
    if (keys.empty())
        return std::unexpected(
            ConfigurationException("cannot replace or erase the configuration root"));
    if (keys.front().get() == "configurationVersion")
        return std::unexpected(ConfigurationException("cannot set configurationVersion"));
    std::lock_guard locker(mutex_);
    auto object = current_.value.to_object();
    if (!object)
        return std::unexpected(std::move(object.error()));
    if (auto result = replace_member(*object, keys, std::move(value)); !result)
        return result;
    current_.value = Json(std::move(*object));
    ++current_.revision;
    if (keys.front().get() == HUMANOID_HEAD_ROTATION_KEY)
        humanoidHeadRotation_.reset();
    return {};
}

}  // namespace Star
