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
    void add_play_time(double elapsedTime);

    bool intro_complete() const;
    void set_intro_complete(bool complete);

    bool has_scanned_object(String const& name) const;
    StringList scanned_object_names() const;
    bool add_scanned_object(String const& name);
    void remove_scanned_object(String const& name);
    void clear_scanned_objects();

    bool has_radio_message(String const& messageName) const;
    void add_radio_message(String const& messageName);
    void clear_radio_messages();

    bool has_cinematic(String const& name) const;
    void add_cinematic(String const& name);
    void clear_cinematics();

    StringList collectables(String const& collection) const;
    bool has_collectable(String const& collection, String const& id) const;
    bool add_collectable(String const& collection, String const& collectable);
private:
    static auto save_fields_();
    std::int64_t deathCount_ = 0;
    double playTime_ = 0;
    bool introComplete_ = false;
    StringSet scannedObjects_;
    StringSet radioMessages_;
    StringSet cinematics_;
    StringMap<StringSet> collections_;
};

}  // namespace Star

export module star.player_log;

export namespace Star {
using ::Star::PlayerLog;
}
