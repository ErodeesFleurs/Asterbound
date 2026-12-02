import star.format;
import std;
import star.string;
import star.set;
import star.json;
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
    log.m_death_count = *deaths;
    auto play_time = json.get_double("playTime");
    if (!play_time)
        return std::unexpected(std::move(play_time.error()));
    log.m_play_time = *play_time;
    auto intro_complete = json.get_bool("introComplete");
    if (!intro_complete)
        return std::unexpected(std::move(intro_complete.error()));
    log.m_intro_complete = *intro_complete;
    for (auto const& field :
         {std::pair{std::string_view{"scannedObjects"}, std::ref(log.m_scanned_objects)},
          std::pair{std::string_view{"radioMessages"}, std::ref(log.m_radio_messages)},
          std::pair{std::string_view{"cinematics"}, std::ref(log.m_cinematics)}}) {
        auto value = json.get(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto strings = json_to_string_set(*value);
        if (!strings)
            return std::unexpected(std::move(strings.error()));
        field.second.get() = std::move(*strings);
    }
    auto collections =
        json.get("collections").and_then([](Json const& value) { return value.iterate_object(); });
    if (!collections)
        return std::unexpected(std::move(collections.error()));
    for (auto const& entry : *collections) {
        auto strings = json_to_string_set(entry.second);
        if (!strings)
            return std::unexpected(std::move(strings.error()));
        log.m_collections.try_emplace(entry.first, std::move(*strings));
    }
    return log;
}

Json PlayerLog::to_json() const {
    JsonObject collections;
    for (auto const& [name, entries] : m_collections)
        collections.emplace(name, json_from_string_set(entries));

    return JsonObject{{"deathCount", m_death_count},
                      {"playTime", m_play_time},
                      {"introComplete", m_intro_complete},
                      {"scannedObjects", json_from_string_set(m_scanned_objects)},
                      {"radioMessages", json_from_string_set(m_radio_messages)},
                      {"cinematics", json_from_string_set(m_cinematics)},
                      {"collections", std::move(collections)}};
}

std::int64_t PlayerLog::death_count() const {
    return m_death_count;
}

void PlayerLog::record_death() {
    if (m_death_count < std::numeric_limits<std::int64_t>::max())
        ++m_death_count;
}

double PlayerLog::play_time() const {
    return m_play_time;
}

void PlayerLog::add_play_time(double elapsed_time) {
    m_play_time += elapsed_time;
}

bool PlayerLog::intro_complete() const {
    return m_intro_complete;
}

void PlayerLog::set_intro_complete(bool complete) {
    m_intro_complete = complete;
}

bool PlayerLog::has_scanned_object(String const& name) const {
    return m_scanned_objects.contains(name);
}

StringList PlayerLog::scanned_object_names() const {
    return StringList::from(m_scanned_objects);
}

bool PlayerLog::add_scanned_object(String const& name) {
    return m_scanned_objects.add(name);
}

void PlayerLog::remove_scanned_object(String const& name) {
    m_scanned_objects.remove(name);
}

void PlayerLog::clear_scanned_objects() {
    m_scanned_objects.clear();
}

bool PlayerLog::has_radio_message(String const& message_name) const {
    return m_radio_messages.contains(message_name);
}

void PlayerLog::add_radio_message(String const& message_name) {
    m_radio_messages.add(message_name);
}

void PlayerLog::clear_radio_messages() {
    m_radio_messages.clear();
}

bool PlayerLog::has_cinematic(String const& name) const {
    return m_cinematics.contains(name);
}

void PlayerLog::add_cinematic(String const& name) {
    m_cinematics.add(name);
}

void PlayerLog::clear_cinematics() {
    m_cinematics.clear();
}

StringList PlayerLog::collectables(String const& collection) const {
    if (auto entries = m_collections.find_ref(collection))
        return StringList::from(entries->get());
    return {};
}

bool PlayerLog::has_collectable(String const& collection, String const& id) const {
    auto entries = m_collections.find_ref(collection);
    return entries && entries->get().contains(id);
}

bool PlayerLog::add_collectable(String const& collection, String const& collectable) {
    return m_collections[collection].add(collectable);
}

}  // namespace Star
