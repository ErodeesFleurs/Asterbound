module;
import star.format;

import std;
import star.string;
import star.set;
import star.json;

namespace Star {

class PlayerLog {
public:
    [[nodiscard]] static std::expected<PlayerLog, StarException> create(Json const& json);

    Json to_json() const;

    std::int64_t death_count() const;
    void record_death();

    double play_time() const;
    void add_play_time(double elapsed_time);

    bool intro_complete() const;
    void set_intro_complete(bool complete);

    bool has_scanned_object(String const& name) const;
    StringList scanned_object_names() const;
    bool add_scanned_object(String const& name);
    void remove_scanned_object(String const& name);
    void clear_scanned_objects();

    bool has_radio_message(String const& message_name) const;
    void add_radio_message(String const& message_name);
    void clear_radio_messages();

    bool has_cinematic(String const& name) const;
    void add_cinematic(String const& name);
    void clear_cinematics();

    StringList collectables(String const& collection) const;
    bool has_collectable(String const& collection, String const& id) const;
    bool add_collectable(String const& collection, String const& collectable);
private:
    std::int64_t m_death_count = 0;
    double m_play_time = 0;
    bool m_intro_complete = false;
    StringSet m_scanned_objects;
    StringSet m_radio_messages;
    StringSet m_cinematics;
    StringMap<StringSet> m_collections;
};

}  // namespace Star

export module star.player_log;

export namespace Star {
using ::Star::PlayerLog;
}
