module;
import std;
import star.string;
import star.format;
import star.io_device;

namespace Star {

extern float const DEFAULT_PERCEPTUAL_RANGE_DB;
extern float const DEFAULT_PERCEPTUAL_BOOST_RANGE_DB;

float perceptual_to_amplitude(float perceptual, float normalizedMax = 1.f,
                              float range = DEFAULT_PERCEPTUAL_RANGE_DB,
                              float boostRange = DEFAULT_PERCEPTUAL_BOOST_RANGE_DB);

float amplitude_to_perceptual(float amp, float normalizedMax = 1.f,
                              float range = DEFAULT_PERCEPTUAL_RANGE_DB,
                              float boostRange = DEFAULT_PERCEPTUAL_BOOST_RANGE_DB);

class CompressedAudioImpl;
class UncompressedAudioImpl;
struct AudioPromotion;

enum class AudioReadMode { Buffered, Stream };

struct AudioExceptionTag {
    static constexpr std::string_view name() {
        return "AudioException";
    }
};
using AudioException = StarError<AudioExceptionTag, StarException>;

// Simple class for reading audio files in ogg/vorbis and wav format.
// Reads and allows for decompression of a limited subset of ogg/vorbis.  Does
// not handle multiple bitstreams, sample rate or channel number changes.
// Entire stream is kept in memory by default. clone() explicitly creates an
// independent cursor while sharing immutable audio bytes.
class Audio {
public:
    [[nodiscard]] static std::expected<Audio, StarException>
    create(std::unique_ptr<IODevice> device, String name = "");
    // Streaming retains the input cursor; only subsequent clones require a cloneable device.
    [[nodiscard]] static std::expected<Audio, StarException>
    create(std::unique_ptr<IODevice> device, String name, AudioReadMode mode);
    Audio(Audio const&) = delete;
    Audio& operator=(Audio const&) = delete;
    Audio(Audio&& audio) noexcept;
    Audio& operator=(Audio&& audio) noexcept;
    ~Audio();
    [[nodiscard]] std::expected<Audio, StarException> clone() const;
    // Independent PCM cursor at the current position; leaves the source untouched.
    [[nodiscard]] std::expected<Audio, StarException> uncompressed_copy() const;

    // This function returns the number of channels that this file has.  Channels
    // are static throughout file.
    unsigned channels() const;

    // This function returns the sample rate that this file has.  Sample rates
    // are static throughout file.
    unsigned sample_rate() const;

    // This function returns the playtime duration of the file.
    [[nodiscard]] std::expected<double, StarException> total_time() const;

    // Returns the total number of frames (one scalar sample per channel).
    [[nodiscard]] std::expected<std::uint64_t, StarException> total_samples() const;

    // This function returns true when the datastream or file being read from is
    // a vorbis compressed file.  False otherwise.
    bool compressed() const;

    // Allocated backing bytes for buffered PCM, including unused capacity.
    // Compressed and streaming sources have no buffered PCM allocation.
    std::optional<std::size_t> pcm_storage_bytes() const;
    [[nodiscard]] bool shares_pcm_storage() const noexcept;
    // Resident decoder and buffered audio storage. Streaming input belongs
    // to the device, not to the decoder's buffered byte allocation.
    [[nodiscard]] std::size_t storage_bytes() const noexcept;

    // If compressed, permanently uncompresses audio for faster reading.
    // Decodes the complete clip while preserving the current frame position.
    // On failure the original decoder and its cursor are retained. Decoded bytes
    // are shared with all further clones.
    [[nodiscard]] std::expected<void, StarException> uncompress();

    // This function seeks the data stream to the given time in seconds.
    [[nodiscard]] std::expected<void, StarException> seek_time(double time);

    // Seeks to the given frame number.
    [[nodiscard]] std::expected<void, StarException> seek_sample(std::uint64_t sample);

    // This function converts the current offset of the file to the time value of
    // that offset in seconds.
    [[nodiscard]] std::expected<double, StarException> current_time() const;

    // Returns the current frame number, rounding down partial interleaved frames.
    [[nodiscard]] std::expected<std::uint64_t, StarException> current_sample() const;

    // Reads into 16 bit signed buffer with channels interleaved.  Returns total
    // number of samples read (counting each channel individually).  0 indicates
    // end of stream.
    [[nodiscard]] std::expected<std::size_t, StarException>
    read_partial(std::span<std::int16_t> buffer);

    // Same as read_partial, but repeats read attempting to fill buffer as much as
    // possible
    [[nodiscard]] std::expected<std::size_t, StarException> read(std::span<std::int16_t> buffer);

    // Read into a given buffer, while also converting into the given number of
    // channels at the given sample rate and playback velocity.  If the number of
    // channels in the file is higher, only populates lower channels, if it is
    // lower, the last channel is copied to the remaining channels.  Attempts to
    // fill the buffer as much as possible up to end of stream.  May fail to fill
    // an entire buffer depending on the destinationSampleRate / velocity /
    // available samples.
    [[nodiscard]] std::expected<std::size_t, StarException>
    resample(unsigned destinationChannels, unsigned destinationSampleRate,
             std::span<std::int16_t> destinationBuffer, double velocity = 1.0);

    // Like resample from a frame boundary, but advances only the caller's logical
    // frame. Both destinationSize and the returned count are scalar samples.
    [[nodiscard]] std::expected<std::size_t, StarException>
    advance_silent(std::uint64_t& frame, unsigned destinationChannels,
                   unsigned destinationSampleRate, std::size_t destinationSize,
                   double velocity) const;

    String const& name() const;
    void set_name(String name);

    // Shared by a compressed asset and its playback cursors, never by the published PCM.
    std::shared_ptr<AudioPromotion> promotion;
private:
    Audio();
    // If audio is uncompressed, this will be null.
    std::unique_ptr<CompressedAudioImpl> compressed_;
    std::unique_ptr<UncompressedAudioImpl> uncompressed_;

    std::unique_ptr<std::int16_t[]> workingBuffer_;
    std::size_t workingCapacity_ = 0;
    String name_;
};

struct AudioPromotion {
    // libc++ supports atomic shared_ptr operations through the free functions.
    class PcmPublication {
    public:
        PcmPublication() = default;
        PcmPublication(PcmPublication const&) = delete;
        PcmPublication& operator=(PcmPublication const&) = delete;

        [[nodiscard]] std::shared_ptr<Audio const> load() const noexcept {
            return std::atomic_load(&audio_);
        }

        void store(std::shared_ptr<Audio const> audio) noexcept {
            std::atomic_store(&audio_, std::move(audio));
        }
    private:
        std::shared_ptr<Audio const> audio_;
    };

    PcmPublication pcm;
};

}  // namespace Star

export module star.audio;

export namespace Star {
using ::Star::amplitude_to_perceptual;
using ::Star::Audio;
using ::Star::AudioException;
using ::Star::AudioExceptionTag;
using ::Star::AudioPromotion;
using ::Star::AudioReadMode;
using ::Star::DEFAULT_PERCEPTUAL_BOOST_RANGE_DB;
using ::Star::DEFAULT_PERCEPTUAL_RANGE_DB;
using ::Star::perceptual_to_amplitude;
}  // namespace Star
