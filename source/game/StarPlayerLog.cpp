import star.format;
import std;
import star.string;
import star.set;
import star.json;
import star.json_codec;
import star.json_extra;

import star.player_log;

namespace Star {

std::expected<PlayerLog, StarException> PlayerLog::create(Json const& json) {
    PlayerLog log;
    auto count = json.get("deathCount");
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto deaths = count->exact_int();
    if (!deaths || *deaths < 0)
        return std::unexpected(
            JsonException("deathCount must be a nonnegative signed 64-bit integer"));
    log.deathCount_ = *deaths;
    auto playTime = json.get<double>("playTime");
    if (!playTime)
        return std::unexpected(std::move(playTime.error()));
    log.playTime_ = *playTime;
    auto introComplete = json.get<bool>("introComplete");
    if (!introComplete)
        return std::unexpected(std::move(introComplete.error()));
    log.introComplete_ = *introComplete;
    for (auto const& field :
         {std::pair{std::string_view{"scannedObjects"}, std::ref(log.scannedObjects_)},
          std::pair{std::string_view{"radioMessages"}, std::ref(log.radioMessages_)},
          std::pair{std::string_view{"cinematics"}, std::ref(log.cinematics_)}}) {
        auto value = json.get(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto strings = value->as<StringSet>();
        if (!strings)
            return std::unexpected(std::move(strings.error()));
        field.second.get() = std::move(*strings);
    }
    auto collections =
        json.get("collections").and_then([](Json const& value) { return value.iterate_object(); });
    if (!collections)
        return std::unexpected(std::move(collections.error()));
    for (auto const& entry : *collections) {
        auto strings = json_decode<StringSet>(entry.second);
        if (!strings)
            return std::unexpected(std::move(strings.error()));
        log.collections_.try_emplace(entry.first, std::move(*strings));
    }
    return log;
}

Json PlayerLog::to_json() const {
    JsonObject collections;
    for (auto const& [name, entries] : collections_)
        collections.emplace(name, json_from_string_set(entries));

    return JsonObject{{"deathCount", deathCount_},
                      {"playTime", playTime_},
                      {"introComplete", introComplete_},
                      {"scannedObjects", json_from_string_set(scannedObjects_)},
                      {"radioMessages", json_from_string_set(radioMessages_)},
                      {"cinematics", json_from_string_set(cinematics_)},
                      {"collections", std::move(collections)}};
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
