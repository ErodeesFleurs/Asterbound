module;
import std;
import star.json;
import star.string;
import star.list;
import star.map;
import star.set;
import star.byte_array;
import star.array;
import star.bi_map;
import star.format;
import star.mixer;
import star.vector;
import star.game_types;
import star.thread;
import star.data_stream_devices;

struct OpusDecoder;
struct OpusEncoder;

namespace Star {
class Root;

inline String const VOICE_BROADCAST_PREFIX = std::string("Voice\0", sizeof("Voice\0") - 1);

struct VoiceExceptionTag {
    static constexpr std::string_view name() {
        return "VoiceException";
    }
};
using VoiceException = StarError<VoiceExceptionTag, StarException>;

enum class VoiceInputMode : std::uint8_t { VoiceActivity, PushToTalk };
inline constexpr auto VOICE_INPUT_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<VoiceInputMode, std::string_view>>(
        {{VoiceInputMode::VoiceActivity, "VoiceActivity"},
         {VoiceInputMode::PushToTalk, "PushToTalk"}}));

enum class VoiceChannelMode : std::uint8_t { Mono = 1, Stereo = 2 };
inline constexpr auto VOICE_CHANNEL_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<VoiceChannelMode, std::string_view>>(
        {{VoiceChannelMode::Mono, "Mono"}, {VoiceChannelMode::Stereo, "Stereo"}}));

class VoiceAudioStream;
class ApplicationController;

struct VoiceAudioChunk {
    std::unique_ptr<std::int16_t[]> data;
    std::size_t remaining;
    std::size_t offset = 0;

    VoiceAudioChunk(std::unique_ptr<std::int16_t[]> ptr, std::size_t size)
        : data(std::move(ptr)),
          remaining(size) {}

    inline std::size_t take_samples(std::vector<std::int16_t>& out, std::size_t count) {
        std::size_t toRead = std::min<std::size_t>(count, remaining);
        auto samples =
            std::span<std::int16_t>(data.get(), offset + remaining).subspan(offset, toRead);
        out.insert(out.end(), samples.begin(), samples.end());
        offset += toRead;
        remaining -= toRead;
        return toRead;
    }

    //this one's unsafe
    inline std::int16_t take_sample() {
        --remaining;
        return data[offset++];
    }

    inline bool exhausted() {
        return remaining == 0;
    }
};

class Voice {
public:
    // Individual speakers are represented by their connection ID.
    using SpeakerId = ConnectionId;

    class Speaker {
    public:
        SpeakerId speakerId = 0;
        EntityId entityId = 0;

        Vec2F position = Vec2F();
        String name = "Unnamed";

        std::unique_ptr<::OpusDecoder, void (*)(::OpusDecoder*)> decoderMono;
        std::unique_ptr<::OpusDecoder, void (*)(::OpusDecoder*)> decoderStereo;
        std::shared_ptr<VoiceAudioStream> audioStream;
        std::mutex mutex;

        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
            lastReceiveTime{};
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
            lastPlayTime{};
        float smoothDb = -96.0f;
        Array<float, 10> dbHistory = Array<float, 10>::filled(0);

        std::atomic<bool> muted = false;
        std::atomic<bool> playing = 0;
        std::atomic<float> decibelLevel = -96.0f;
        std::atomic<float> volume = 1.0f;
        Vec2F channelVolumes = Vec2F::filled(1.f);

        unsigned int minimumPlaySamples = 4096;

        [[nodiscard]] static std::expected<std::shared_ptr<Speaker>, StarException>
        create(SpeakerId speakerId);
        Json to_json() const;
    private:
        Speaker(SpeakerId speakerId);
    };

    [[nodiscard]] static std::expected<std::shared_ptr<Voice>, StarException>
    create(Root& root, std::shared_ptr<ApplicationController> appController);
    ~Voice();

    Voice(Voice const&) = delete;
    Voice& operator=(Voice const&) = delete;

    [[nodiscard]] std::expected<void, StarException> init();

    [[nodiscard]] std::expected<void, StarException> load_json(Json const& config,
                                                               bool skipSave = false);
    Json save_json() const;

    [[nodiscard]] std::expected<void, StarException> save() const;
    void schedule_save();

    // Sets the local speaker ID and returns the local speaker. Must be called upon loading into a world.
    std::shared_ptr<Speaker> set_local_speaker(SpeakerId speakerId);
    std::shared_ptr<Speaker> local_speaker();
    [[nodiscard]] std::expected<std::shared_ptr<Speaker>, StarException>
    speaker(SpeakerId speakerId);
    HashMap<SpeakerId, std::shared_ptr<Speaker>>& speakers();
    List<std::shared_ptr<Voice::Speaker>> sorted_speakers(bool onlyPlaying);
    void clear_speakers();

    // Called when receiving input audio data from SDL, on its own thread.
    void read_audio_data(std::span<std::uint8_t> stream);

    // Called to mix voice audio with the game.
    void mix(std::span<std::int16_t> buffer, std::size_t frames, unsigned channels);

    [[nodiscard]] std::expected<void, StarException>
    update(float dt, Mixer::PositionalAttenuationFunction positionalAttenuation = {});

    [[nodiscard]] std::expected<void, StarException> set_device_name(std::optional<String> device);
    StringList available_devices();

    [[nodiscard]] std::expected<int, StarException> send(DataStreamBuffer& out,
                                                         std::size_t budget = 0);
    [[nodiscard]] std::expected<bool, StarException> receive(std::shared_ptr<Speaker> speaker,
                                                             std::string_view view);

    // Must be called every frame with input state, expires after 1s.
    void set_input(bool input = true);

    inline int encoder_channels() const {
        return static_cast<int>(channelMode_);
    }

    [[nodiscard]] static std::expected<std::unique_ptr<OpusDecoder, void (*)(OpusDecoder*)>,
                                       StarException>
    create_decoder(int channels);
    [[nodiscard]] static std::expected<std::unique_ptr<OpusEncoder, void (*)(OpusEncoder*)>,
                                       StarException>
    create_encoder(int channels);
private:
    Voice(Root& root, std::shared_ptr<ApplicationController> appController);
    [[nodiscard]] std::expected<bool, StarException>
    decode_(std::shared_ptr<Speaker> const& speaker, std::string_view view);
    Root& root_;
    [[nodiscard]] std::expected<void, StarException> reset_encoder_();
    [[nodiscard]] std::expected<void, StarException> reset_device_();
    [[nodiscard]] std::expected<void, StarException> open_device_();
    void close_device_();
    inline bool should_enable_input_() const {
        return enabled_ && inputEnabled_;
    }

    bool play_speaker_(std::shared_ptr<Speaker> const& speaker, int channels);

    [[nodiscard]] std::expected<void, StarException> run_capture_thread_(std::stop_token stopToken);

    SpeakerId speakerId_ = 0;
    std::shared_ptr<Speaker> clientSpeaker_;
    HashMap<SpeakerId, std::shared_ptr<Speaker>> speakers_;

    std::mutex activeSpeakersMutex_;
    HashSet<std::shared_ptr<Speaker>> activeSpeakers_;

    std::unique_ptr<::OpusEncoder, void (*)(::OpusEncoder*)> encoder_;

    float outputVolume_ = 1.0f;
    float inputVolume_ = 1.0f;

    std::atomic<float> outputAmplitude_ = 1.0f;
    float inputAmplitude_ = 1.0f;

    float threshold_ = -50.0f;

    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> lastSentTime_{};
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> lastInputTime_{};
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        lastThresholdTime_{};
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> nextSaveTime_{};
    bool enabled_ = true;
    bool inputEnabled_ = false;
    bool loopback_ = false;

    int deviceChannels_ = 1;
    bool deviceOpen_ = false;
    std::optional<String> deviceName_;
    VoiceInputMode inputMode_;
    VoiceChannelMode channelMode_;
    unsigned bitrate_ = 0;

    ThreadFunction<void> thread_;
    std::condition_variable threadCond_;
    std::stop_source threadStopSource_{std::nostopstate};

    std::vector<std::int16_t> decodeBuffer_;
    std::vector<std::int16_t> resampleBuffer_;
    std::vector<std::int16_t> mixFinalBuffer_;
    std::vector<std::int16_t> mixSpeakerBuffer_;
    std::vector<std::int32_t> mixSharedBuffer_;

    std::shared_ptr<ApplicationController> applicationController_;

    std::mutex encodeMutex_;
    std::vector<ByteArray> encodedChunks_;
    std::atomic<std::size_t> encodedChunksLength_ = 0;

    // Capture settings, encoder, PCM queue and wait predicate share this lock.
    // Never hold it while detaching SDL callbacks. Only nest encodeMutex_ inside it.
    std::mutex captureMutex_;
    std::queue<VoiceAudioChunk> capturedChunks_;
    std::size_t capturedChunksFrames_ = 0;

    void clear_capture_() {
        while (!capturedChunks_.empty())
            capturedChunks_.pop();
        capturedChunksFrames_ = 0;
    }
};

}  // namespace Star

export module star.voice;

export namespace Star {
using ::Star::VoiceExceptionTag;
using ::Star::VoiceException;
using ::Star::VoiceInputMode;
using ::Star::VOICE_INPUT_MODE_NAMES;
using ::Star::VoiceChannelMode;
using ::Star::VOICE_CHANNEL_MODE_NAMES;
using ::Star::Voice;
using ::Star::VoiceAudioStream;
using ::Star::ApplicationController;
using ::Star::VoiceAudioChunk;
using ::Star::VOICE_BROADCAST_PREFIX;
}  // namespace Star

export using ::OpusDecoder;
export using ::OpusEncoder;
