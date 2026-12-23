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
        TimeSource(std::int64_t epoch, std::int64_t now, std::optional<std::int64_t> wireEpoch);

        std::int64_t const epoch;
        void heartbeat(std::int64_t now) noexcept;
        std::int64_t wire_epoch_for(std::int64_t proposed);
    private:
        friend class SongbookSynchronization;
        bool expired_(std::int64_t now) const noexcept;
        bool match_wire_epoch_(std::int64_t wireEpoch, std::int64_t translatedEpoch);

        std::atomic<std::int64_t> keepalive_;
        std::mutex wireMutex_;
        std::optional<std::int64_t> wireEpoch_;
    };

    [[nodiscard]] std::shared_ptr<TimeSource> acquire(String const& band, std::int64_t epoch,
                                                      std::int64_t now);
    [[nodiscard]] std::shared_ptr<TimeSource>
    acquire_anonymous(String const& label, std::int64_t epoch, std::int64_t now);
    [[nodiscard]] std::shared_ptr<TimeSource> acquire_remote(String const& band,
                                                             std::int64_t wireEpoch,
                                                             std::int64_t epoch, std::int64_t now);
private:
    using RemoteClocks = std::map<std::int64_t, std::shared_ptr<TimeSource>>;

    struct Band {
        std::shared_ptr<TimeSource> namedLocal;
        std::weak_ptr<TimeSource> anonymousLocal;
        RemoteClocks remote;
        std::optional<RemoteClocks::iterator> preferredRemote;
    };

    using Bands = std::map<String, Band>;

    void prune_(std::int64_t now);

    std::mutex mutex_;
    Bands bands_;
    Bands::iterator sweepBand_ = bands_.end();
    std::optional<RemoteClocks::iterator> sweepRemote_;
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
    collect_render_events(RenderCallback& renderCallback);

    // Equipped instruments refresh the heartbeat, including while a score is pending.
    void keep_alive(String const& instrument, Vec2F const& position);

    void stop();
    void play(Json const& song, String const& timeSource);
    bool active() const;
    bool instrument_playing() const;

    std::optional<String> time_source() const;
    std::optional<String> instrument() const;
    Json song() const;
private:
    friend struct SongbookTestAccess;
    void play_(Json const& song, String const& timeSource, std::optional<std::int64_t> clockMs);
    [[nodiscard]] std::expected<void, StarException> update_(EntityMode mode, World& world,
                                                             std::optional<std::int64_t> clockMs);

    enum class PlaybackState { Idle, Pending, Playing };
    void rewind_track_();
    void clear_track_();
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
        std::shared_ptr<List<String> const> sampleBank;
        double frequency;
        double velocity = 1;
        double fadeout;

        List<String> const& files() const {
            return *sampleBank;
        }
    };

    using TimeSource = SongbookSynchronization::TimeSource;

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    Root& root_;
    SongbookSynchronization& synchronization_;

    String species_;
    Vec2F position_;

    bool serverMode_ = true;
    std::int64_t clockOffset_ = 0;
    int activeCooldown_ = 0;
    bool scoreChanged_ = false;
    PlaybackState state_ = PlaybackState::Idle;
    String timeSource_;
    std::optional<std::int64_t> pendingWireEpoch_;
    String instrument_;
    Json song_;
    List<Note> track_;
    std::size_t nextNote_ = 0;

    List<HeldNote> heldNotes_;
    std::shared_ptr<TimeSource> timeSourceInstance_;

    Deque<std::shared_ptr<AudioInstance>> pendingAudio_;

    [[nodiscard]] std::expected<List<Note>, StarException> parse_abc_(String const& abc);

    Map<int, NoteMapping> noteMapping_;

    [[nodiscard]] std::expected<std::reference_wrapper<NoteMapping const>, StarException>
    note_mapping_(String const& instrument, String const& species, int note);

    struct CachedSample {
        std::shared_ptr<Audio const> audio;
        std::size_t bytes;
    };

    std::weak_ptr<Assets const> sampleAssets_;
    std::uint64_t sampleEpoch_ = 0;
    OrderedHashMap<String, CachedSample> sampleCache_;
    std::size_t sampleBytes_ = 0;
    bool deliveringAudio_ = false;

    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    create_note_audio_(Assets const& assets, String const& file);
    static double seconds_since_epoch_(std::int64_t nowMs, std::int64_t epoch) noexcept;
    [[nodiscard]] std::expected<void, StarException> playback_(std::int64_t nowMs);

    NetElementData<Json> songNetState_;
    NetElementInt timeSourceEpochNetState_;
    NetElementString timeSourceNetState_;
    NetElementBool activeNetState_;
    NetElementString instrumentNetState_;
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
