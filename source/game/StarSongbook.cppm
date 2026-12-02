module;
import star.format;
import std;
import star.string;
import star.list;
import star.map;
import star.ordered_map;
import star.json;

import star.thread;
import star.vector;
import star.game_types;

import star.net_element_basic_fields;
import star.net_element_sync_group;

namespace Star {

class Assets;
class Audio;
class AudioInstance;
class World;
class RenderCallback;
class Root;

class SongbookSynchronization {
public:
    class TimeSource {
    public:
        TimeSource(std::int64_t epoch, std::int64_t now, std::optional<std::int64_t> wire_epoch);

        std::int64_t const epoch;
        void heartbeat(std::int64_t now) noexcept;
        std::int64_t wire_epoch_for(std::int64_t proposed);
    private:
        friend class SongbookSynchronization;
        bool expired(std::int64_t now) const noexcept;
        bool match_wire_epoch(std::int64_t wire_epoch, std::int64_t translated_epoch);

        std::atomic<std::int64_t> m_keepalive;
        std::mutex m_wire_mutex;
        std::optional<std::int64_t> m_wire_epoch;
    };

    [[nodiscard]] std::shared_ptr<TimeSource> acquire(String const& band, std::int64_t epoch,
                                                      std::int64_t now);
    [[nodiscard]] std::shared_ptr<TimeSource>
    acquire_anonymous(String const& label, std::int64_t epoch, std::int64_t now);
    [[nodiscard]] std::shared_ptr<TimeSource> acquire_remote(String const& band,
                                                             std::int64_t wire_epoch,
                                                             std::int64_t epoch, std::int64_t now);
private:
    using RemoteClocks = std::map<std::int64_t, std::shared_ptr<TimeSource>>;

    struct Band {
        std::shared_ptr<TimeSource> named_local;
        std::weak_ptr<TimeSource> anonymous_local;
        RemoteClocks remote;
        std::optional<RemoteClocks::iterator> preferred_remote;
    };

    using Bands = std::map<String, Band>;

    void prune(std::int64_t now);

    std::mutex m_mutex;
    Bands m_bands;
    Bands::iterator m_sweep_band = m_bands.end();
    std::optional<RemoteClocks::iterator> m_sweep_remote;
};

class Songbook : public NetElementSyncGroup {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    Songbook(ConstructionKey, Root& root, String const& species);
    [[nodiscard]] static std::expected<std::shared_ptr<Songbook>, StarException>
    create(Root& root, String const& species);
    ~Songbook() override;

    [[nodiscard]] std::expected<void, StarException> update(EntityMode mode, World& world);
    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& render_callback);

    // Equipped instruments refresh the heartbeat, including while a score is pending.
    void keep_alive(String const& instrument, Vec2F const& position);

    void stop();
    void play(Json const& song, String const& time_source);
    bool active() const;
    bool instrument_playing() const;

    std::optional<String> time_source() const;
    std::optional<String> instrument() const;
    Json song() const;
private:
    enum class PlaybackState { Idle, Pending, Playing };
    void rewind_track();
    void clear_track();
    struct Note {
        String file;
        double timecode;
        double duration;
        double fadeout;
        double velocity;
    };

    struct HeldNote {
        std::shared_ptr<AudioInstance> audio;
        double start;
        double end;
    };

    struct NoteMapping {
        std::shared_ptr<List<String> const> sample_bank;
        double frequency;
        double velocity = 1;
        double fadeout;

        List<String> const& files() const {
            return *sample_bank;
        }
    };

    using TimeSource = SongbookSynchronization::TimeSource;

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    Root& m_root;
    SongbookSynchronization& m_synchronization;

    String m_species;
    Vec2F m_position;

    bool m_server_mode = true;
    std::int64_t m_clock_offset = 0;
    int m_active_cooldown = 0;
    bool m_score_changed = false;
    PlaybackState m_state = PlaybackState::Idle;
    String m_time_source;
    std::optional<std::int64_t> m_pending_wire_epoch;
    String m_instrument;
    Json m_song;
    List<Note> m_track;
    std::size_t m_next_note = 0;

    List<HeldNote> m_held_notes;
    std::shared_ptr<TimeSource> m_time_source_instance;

    Deque<std::shared_ptr<AudioInstance>> m_pending_audio;

    [[nodiscard]] std::expected<List<Note>, StarException> parse_abc(String const& abc);

    Map<int, NoteMapping> m_note_mapping;

    [[nodiscard]] std::expected<std::reference_wrapper<NoteMapping const>, StarException>
    note_mapping(String const& instrument, String const& species, int note);

    struct CachedSample {
        std::shared_ptr<Audio const> audio;
        std::size_t bytes;
    };

    std::weak_ptr<Assets const> m_sample_assets;
    std::uint64_t m_sample_epoch = 0;
    OrderedHashMap<String, CachedSample> m_sample_cache;
    std::size_t m_sample_bytes = 0;
    bool m_delivering_audio = false;

    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    create_note_audio(Assets const& assets, String const& file);
    static double seconds_since_epoch(std::int64_t now_ms, std::int64_t epoch) noexcept;
    [[nodiscard]] std::expected<void, StarException> playback(std::int64_t now_ms);

    NetElementData<Json> m_song_net_state;
    NetElementInt m_time_source_epoch_net_state;
    NetElementString m_time_source_net_state;
    NetElementBool m_active_net_state;
    NetElementString m_instrument_net_state;
};

}  // namespace Star

export module star.songbook;

export namespace Star {
using ::Star::Audio;
using ::Star::AudioInstance;
using ::Star::World;
using ::Star::Songbook;
using ::Star::SongbookSynchronization;
using ::Star::RenderCallback;
}  // namespace Star
