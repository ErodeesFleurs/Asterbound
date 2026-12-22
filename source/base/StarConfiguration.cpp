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
    return current_configuration().query(path, std::move(def));
}

std::expected<Json, StarException> Configuration::get_default(String const& key) const {
    return defaults_.get(key, {});
}

std::expected<bool, StarException> Configuration::humanoid_head_rotation_enabled() const {
    std::lock_guard locker(mutex_);
    if (!humanoidHeadRotation_)
        humanoidHeadRotation_ = current_.value.get<bool>(HUMANOID_HEAD_ROTATION_KEY, true);
    return *humanoidHeadRotation_;
}

std::expected<void, StarException> Configuration::set(String const& key, Json const& value) {
    std::array keys{std::cref(key)};
    return set_object_path(keys, value);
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
    commit_locked_(std::move(*updated), touchesHeadRotation);
    return {};
}

namespace {

// A disengaged result means no object on this path needs rebuilding.
std::optional<Json> replace_member(JsonObject const& object,
                                   std::span<std::reference_wrapper<String const> const> keys,
                                   Json value) {
    auto const& key = keys.front().get();
    if (keys.size() == 1) {
        if (value.is_null() && !object.contains(key))
            return {};
        auto updated = object;
        if (value.is_null())
            updated.erase(key);
        else
            updated[key] = std::move(value);
        return Json(std::move(updated));
    }
    auto existing = object.find_ref(key);
    if (existing && existing->get().is_type(Json::Type::Object)) {
        auto child =
            replace_member(existing->get().object_ref()->get(), keys.subspan(1), std::move(value));
        if (!child)
            return {};
        value = std::move(*child);
    } else {
        if (value.is_null())
            return {};
        // Build the missing suffix inside out; none of these parents need a copy.
        for (auto const& component : keys.subspan(1) | std::views::reverse) {
            JsonObject parent;
            parent.emplace(component.get(), std::move(value));
            value = Json(std::move(parent));
        }
    }
    auto updated = object;
    updated[key] = std::move(value);
    return Json(std::move(updated));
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
    auto object = current_.value.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    commit_locked_(replace_member(object->get(), keys, std::move(value)),
                   keys.front().get() == HUMANOID_HEAD_ROTATION_KEY);
    return {};
}

void Configuration::commit_locked_(std::optional<Json> updated, bool touchesHeadRotation) {
    if (updated)
        current_.value = std::move(*updated);
    ++current_.revision;
    if (touchesHeadRotation)
        humanoidHeadRotation_.reset();
}

}  // namespace Star
