import star.format;
import std;
import star.string;
import star.set;
import star.json;
import star.json_codec;
import star.json_extra;
import star.json_schema;

import star.player_log;

namespace Star {

auto PlayerLog::save_fields_() {
    using namespace json_fields;
    constexpr auto deaths = converted(
        [](Json const& value) -> std::expected<std::int64_t, StarException> {
            auto count = value.exact_int();
            if (!count || *count < 0)
                return std::unexpected(
                    JsonException("deathCount must be a nonnegative signed 64-bit integer"));
            return *count;
        },
        [](std::int64_t count) { return Json(count); });
    constexpr auto strings = converted(json_decode<StringSet>, json_from_string_set);
    constexpr auto collections = converted(
        [](Json const& value) -> std::expected<StringMap<StringSet>, StarException> {
            auto entries = value.iterate_object();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            StringMap<StringSet> result;
            for (auto const& [name, items] : *entries) {
                auto ids = json_decode<StringSet>(items);
                if (!ids)
                    return std::unexpected(std::move(ids.error()));
                result.try_emplace(name, std::move(*ids));
            }
            return result;
        },
        [](StringMap<StringSet> const& values) {
            JsonObject result;
            for (auto const& [name, entries] : values)
                result.emplace(name, json_from_string_set(entries));
            return Json(std::move(result));
        });
    return json_schema(required("deathCount", &PlayerLog::deathCount_, deaths),
                       required("playTime", &PlayerLog::playTime_),
                       required("introComplete", &PlayerLog::introComplete_),
                       required("scannedObjects", &PlayerLog::scannedObjects_, strings),
                       required("radioMessages", &PlayerLog::radioMessages_, strings),
                       required("cinematics", &PlayerLog::cinematics_, strings),
                       required("collections", &PlayerLog::collections_, collections));
}

std::expected<PlayerLog, StarException> PlayerLog::create(Json const& json) {
    PlayerLog log;
    if (auto read = save_fields_().read_into(json, log); !read)
        return std::unexpected(std::move(read.error()));
    return log;
}

Json PlayerLog::to_json() const {
    return save_fields_().encode_infallible(*this);
}

std::int64_t PlayerLog::death_count() const {
    return deathCount_;
}

void PlayerLog::record_death() {
    if (deathCount_ < std::numeric_limits<std::int64_t>::max())
        ++deathCount_;
}

double PlayerLog::play_time() const {
    return playTime_;
}

void PlayerLog::add_play_time(double elapsedTime) {
    playTime_ += elapsedTime;
}

bool PlayerLog::intro_complete() const {
    return introComplete_;
}

void PlayerLog::set_intro_complete(bool complete) {
    introComplete_ = complete;
}

bool PlayerLog::has_scanned_object(String const& name) const {
    return scannedObjects_.contains(name);
}

StringList PlayerLog::scanned_object_names() const {
    return StringList::from(scannedObjects_);
}

bool PlayerLog::add_scanned_object(String const& name) {
    return scannedObjects_.add(name);
}

void PlayerLog::remove_scanned_object(String const& name) {
    scannedObjects_.remove(name);
}

void PlayerLog::clear_scanned_objects() {
    scannedObjects_.clear();
}

bool PlayerLog::has_radio_message(String const& messageName) const {
    return radioMessages_.contains(messageName);
}

void PlayerLog::add_radio_message(String const& messageName) {
    radioMessages_.add(messageName);
}

void PlayerLog::clear_radio_messages() {
    radioMessages_.clear();
}

bool PlayerLog::has_cinematic(String const& name) const {
    return cinematics_.contains(name);
}

void PlayerLog::add_cinematic(String const& name) {
    cinematics_.add(name);
}

void PlayerLog::clear_cinematics() {
    cinematics_.clear();
}

StringList PlayerLog::collectables(String const& collection) const {
    if (auto entries = collections_.find_ref(collection))
        return StringList::from(entries->get());
    return {};
}

bool PlayerLog::has_collectable(String const& collection, String const& id) const {
    auto entries = collections_.find_ref(collection);
    return entries && entries->get().contains(id);
}

bool PlayerLog::add_collectable(String const& collection, String const& collectable) {
    return collections_[collection].add(collectable);
}

}  // namespace Star
