// Native Vorbis callbacks report errors through their datasource, never unwind.
#define OV_EXCLUDE_STATIC_CALLBACKS

#include "vorbis/codec.h"
#include "vorbis/vorbisfile.h"

import std;
import star.memory;
import star.audio;
import star.io_device;
import star.io_device_callbacks;
import star.string;
import star.buffer;
import star.format;
import star.byte_array;
import star.bytes;
import star.math_common;
namespace Star {

extern float const DEFAULT_PERCEPTUAL_RANGE_DB = 40.f;
extern float const DEFAULT_PERCEPTUAL_BOOST_RANGE_DB = 6.f;
// https://github.com/discord/perceptual
float perceptual_to_amplitude(float perceptual, float normalizedMax, float range,
                              float boostRange) {
    if (perceptual == 0.f)
        return 0.f;
    float db = perceptual > normalizedMax
                   ? ((perceptual - normalizedMax) / normalizedMax) * boostRange
                   : (perceptual / normalizedMax) * range - range;
    return normalizedMax * std::pow(10.f, db / 20.f);
}

float amplitude_to_perceptual(float amp, float normalizedMax, float range, float boostRange) {
    if (amp == 0.f)
        return 0.f;
    float const db = 20.f * std::log10(amp / normalizedMax);
    float perceptual = db > 0.f ? db / boostRange + 1 : (range + db) / range;
    return normalizedMax * perceptual;
}

namespace {
struct MemoryPcm {
    std::shared_ptr<ByteArray const> bytes;
    std::size_t cursor = 0;  // Scalar samples, including partial interleaved frames.
};

struct WaveStream {
    std::unique_ptr<IODevice> device;
    StreamOffset start;
};

struct WaveData {
    std::variant<MemoryPcm, WaveStream> source;
    unsigned channels;
    unsigned sampleRate;
    std::size_t dataSize;
};

template <byte_order_value T>
[[nodiscard]] std::expected<T, StarException> read_le_type(IODevice& device) {
    std::array<char, sizeof(T)> bytes;
    auto read = device.read_full(bytes);
    if (!read)
        return std::unexpected(std::move(read.error()));
    return from_byte_order(ByteOrder::LittleEndian, std::bit_cast<T>(bytes));
}

[[nodiscard]] std::expected<bool, StarException> is_uncompressed(IODevice& device) {
    std::array<char, 12> signature{};
    auto previous = device.pos();
    if (!previous)
        return std::unexpected(std::move(previous.error()));
    auto seek = device.seek(0);
    if (!seek)
        return std::unexpected(std::move(seek.error()));
    auto read = device.read_full(signature);
    auto restore = device.seek(*previous);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!restore)
        return std::unexpected(std::move(restore.error()));
    auto header = std::string_view(signature);
    return header.starts_with("RIFF") && header.substr(8) == "WAVE";
}

[[nodiscard]] std::expected<WaveData, StarException> parse_wav(std::unique_ptr<IODevice> device,
                                                               AudioReadMode mode) {
    auto seek = device->seek(0);
    if (!seek)
        return std::unexpected(std::move(seek.error()));
    std::array<char, 4> signature{};
    auto read = device->read_full(signature);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (std::string_view(signature) != "RIFF")
        return std::unexpected(AudioException("Wav file has invalid RIFF magic bytes"));
    auto fileSize = read_le_type<std::uint32_t>(*device);
    if (!fileSize)
        return std::unexpected(std::move(fileSize.error()));
    auto actualSize = device->size();
    if (!actualSize)
        return std::unexpected(std::move(actualSize.error()));
    if (*actualSize < 0 || std::uint64_t(*fileSize) + 8 != std::uint64_t(*actualSize))
        return std::unexpected(
            AudioException::format("Wav file is wrong size, reports {} is actually {}",
                                   std::uint64_t(*fileSize) + 8, *actualSize));
    read = device->read_full(signature);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (std::string_view(signature) != "WAVE")
        return std::unexpected(AudioException("Wav file has invalid WAVE magic bytes"));
    read = device->read_full(signature);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (std::string_view(signature) != "fmt ")
        return std::unexpected(AudioException("Wav file fmt subchunk has invalid magic bytes"));
    auto fmtSize = read_le_type<std::uint32_t>(*device);
    if (!fmtSize)
        return std::unexpected(std::move(fmtSize.error()));
    if (*fmtSize < 16)
        return std::unexpected(
            AudioException::format("fmt subchunk is sized wrong, expected at least 16 got {}",
                                   *fmtSize));
    auto audioFormat = read_le_type<std::uint16_t>(*device);
    if (!audioFormat)
        return std::unexpected(std::move(audioFormat.error()));
    if (*audioFormat != 1)
        return std::unexpected(AudioException("Only PCM wav format is supported"));
    auto channels = read_le_type<std::uint16_t>(*device);
    if (!channels)
        return std::unexpected(std::move(channels.error()));
    auto rate = read_le_type<std::uint32_t>(*device);
    if (!rate)
        return std::unexpected(std::move(rate.error()));
    auto byteRate = read_le_type<std::uint32_t>(*device);
    if (!byteRate)
        return std::unexpected(std::move(byteRate.error()));
    auto alignment = read_le_type<std::uint16_t>(*device);
    if (!alignment)
        return std::unexpected(std::move(alignment.error()));
    auto bits = read_le_type<std::uint16_t>(*device);
    if (!bits)
        return std::unexpected(std::move(bits.error()));
    if (*bits != 16)
        return std::unexpected(AudioException("Only 16-bit PCM wavs are supported"));
    if (*channels == 0 || *rate == 0)
        return std::unexpected(AudioException("Wav channel count and sample rate must be nonzero"));
    if (std::uint64_t(*byteRate) * 8 != std::uint64_t(*rate) * *channels * *bits)
        return std::unexpected(AudioException("Sanity check failed, ByteRate is wrong"));
    if (std::uint64_t(*alignment) * 8 != std::uint64_t(*channels) * *bits)
        return std::unexpected(AudioException("Sanity check failed, BlockAlign is wrong"));
    seek = device->seek(*fmtSize - 16, IOSeek::Relative);
    if (!seek)
        return std::unexpected(std::move(seek.error()));
    read = device->read_full(signature);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (std::string_view(signature) != "data")
        return std::unexpected(AudioException("Wav file data subchunk has invalid magic bytes"));
    auto dataSize = read_le_type<std::uint32_t>(*device);
    if (!dataSize)
        return std::unexpected(std::move(dataSize.error()));
    auto dataStart = device->pos();
    if (!dataStart)
        return std::unexpected(std::move(dataStart.error()));
    if (*dataStart < 0 || *dataStart > *actualSize ||
        *dataSize > std::uint64_t(*actualSize - *dataStart))
        return std::unexpected(AudioException("Wav data size is inconsistent with file size"));
    if (*dataSize % *alignment != 0)
        return std::unexpected(AudioException("Wav data ends in an incomplete sample frame"));
    if (mode == AudioReadMode::Stream)
        return WaveData{WaveStream{std::move(device), *dataStart}, *channels, *rate, *dataSize};
    auto bytes = device->read_bytes(*dataSize);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    if constexpr (std::endian::native == std::endian::big) {
        auto pcm = bytes->span();
        for (std::size_t i = 0; i < pcm.size(); i += 2)
            std::swap(pcm[i], pcm[i + 1]);
    }
    return WaveData{MemoryPcm{std::make_shared<ByteArray>(std::move(*bytes))}, *channels, *rate,
                    *dataSize};
}
}  // namespace

class CompressedAudioImpl {
public:
    CompressedAudioImpl() = default;

    [[nodiscard]] static std::expected<std::unique_ptr<CompressedAudioImpl>, StarException>
    create(std::unique_ptr<IODevice> device, AudioReadMode mode) {
        auto impl = std::make_unique<CompressedAudioImpl>();
        if (mode == AudioReadMode::Stream) {
            impl->source_ = std::move(device);
        } else {
            auto seek = device->seek(0);
            if (!seek)
                return std::unexpected(std::move(seek.error()));
            auto size = device->size();
            if (!size)
                return std::unexpected(std::move(size.error()));
            if (!std::in_range<std::size_t>(*size))
                return std::unexpected(AudioException("Audio device size is out of range"));
            auto bytes = device->read_bytes(static_cast<std::size_t>(*size));
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
            impl->source_.emplace<BufferedInput>(std::make_shared<ByteArray>(std::move(*bytes)));
        }
        auto opened = impl->open_stream_();
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        return impl;
    }

    [[nodiscard]] std::expected<std::unique_ptr<CompressedAudioImpl>, StarException>
    clone(std::optional<std::uint64_t> frame = {}) const {
        auto impl = std::make_unique<CompressedAudioImpl>();
        if (auto buffered = std::get_if<BufferedInput>(&source_)) {
            impl->source_.emplace<BufferedInput>(buffered->bytes);
        } else {
            auto device = std::get<std::unique_ptr<IODevice>>(source_)->clone();
            if (!device)
                return std::unexpected(std::move(device.error()));
            impl->source_ = std::move(*device);
        }
        auto opened = impl->open_stream_();
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        if (!frame) {
            auto position = current_sample();
            if (!position)
                return std::unexpected(std::move(position.error()));
            frame = *position;
        }
        if (*frame != 0) {
            auto seek = impl->seek_sample(*frame);
            if (!seek)
                return std::unexpected(std::move(seek.error()));
        }
        return impl;
    }

    ~CompressedAudioImpl() {
        if (open_)
            ov_clear(&file_);
    }

    unsigned channels() const {
        return channels_;
    }
    unsigned sample_rate() const {
        return sampleRate_;
    }
    double total_time() const {
        return totalTime_;
    }
    std::uint64_t total_samples() const {
        return totalSamples_;
    }
    std::size_t storage_bytes() const noexcept {
        if (auto buffered = std::get_if<BufferedInput>(&source_))
            return buffered->bytes->capacity();
        return 0;
    }

    [[nodiscard]] std::expected<void, StarException> seek_time(double time) {
        if (!is_finite(time) || time < 0 || time > totalTime_)
            return std::unexpected(AudioException("Cannot seek ogg stream to an invalid time"));
        int result = ov_time_seek(&file_, time);
        if (auto error = callbacks_->take_error())
            return std::unexpected(std::move(*error));
        if (result != 0)
            return std::unexpected(
                AudioException::format("Cannot seek ogg stream by time ({})", result));
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> seek_sample(std::uint64_t sample) {
        if (sample > totalSamples_ ||
            sample > std::uint64_t(std::numeric_limits<ogg_int64_t>::max()))
            return std::unexpected(AudioException("Cannot seek ogg stream to an invalid sample"));
        int result = ov_pcm_seek(&file_, static_cast<ogg_int64_t>(sample));
        if (auto error = callbacks_->take_error())
            return std::unexpected(std::move(*error));
        if (result != 0)
            return std::unexpected(
                AudioException::format("Cannot seek ogg stream by sample ({})", result));
        return {};
    }

    // Vorbis tell operations read decoder metadata without calling the device.
    // Leave callback state untouched when cloning an immutable asset concurrently.
    [[nodiscard]] std::expected<double, StarException> current_time() const {
        double time = ov_time_tell(&file_);
        if (time < 0)
            return std::unexpected(
                AudioException::format("Cannot determine ogg stream time ({})", time));
        return time;
    }

    [[nodiscard]] std::expected<std::uint64_t, StarException> current_sample() const {
        ogg_int64_t sample = ov_pcm_tell(&file_);
        if (sample < 0)
            return std::unexpected(
                AudioException::format("Cannot determine ogg stream sample ({})", sample));
        return static_cast<std::uint64_t>(sample);
    }

    [[nodiscard]] std::expected<std::size_t, StarException>
    read_partial(std::span<std::int16_t> buffer) {
        auto count = read_pcm_bytes(std::as_writable_bytes(buffer));
        if (!count)
            return std::unexpected(std::move(count.error()));
        return *count / sizeof(std::int16_t);
    }

    [[nodiscard]] std::expected<std::size_t, StarException>
    read_pcm_bytes(std::span<std::byte> buffer) {
        int bitstream;
        long count;
        int bytes = static_cast<int>(
            std::min(buffer.size() / 2, std::size_t(std::numeric_limits<int>::max() / 2)) * 2);
        do {
            count = ov_read(&file_, reinterpret_cast<char*>(buffer.data()), bytes,
                            std::endian::native == std::endian::big, 2, 1, &bitstream);
            if (auto error = callbacks_->take_error())
                return std::unexpected(std::move(*error));
        } while (count == OV_HOLE);
        if (count < 0)
            return std::unexpected(AudioException::format("Error in Audio::read ({})", count));
        return static_cast<std::size_t>(count);
    }
private:
    IODevice& input_device_() {
        if (auto buffered = std::get_if<BufferedInput>(&source_))
            return buffered->cursor;
        return *std::get<std::unique_ptr<IODevice>>(source_);
    }

    [[nodiscard]] std::expected<void, StarException> open_stream_() {
        auto seek = input_device_().seek(0);
        if (!seek)
            return std::unexpected(std::move(seek.error()));
        auto adapter = IODeviceCallbacks::create(input_device_());
        if (!adapter)
            return std::unexpected(std::move(adapter.error()));
        callbacks_.emplace(std::move(*adapter));
        int result =
            ov_open_callbacks(&*callbacks_, &file_, nullptr, 0, IODeviceCallbacks::callbacks());
        open_ = result == 0;
        if (auto error = callbacks_->take_error())
            return std::unexpected(std::move(*error));
        if (result != 0)
            return std::unexpected(
                AudioException::format("File is not a valid ogg bitstream ({})", result));
        {
            auto const* info = ov_info(&file_, -1);
            if (auto error = callbacks_->take_error())
                return std::unexpected(std::move(*error));
            if (!info || info->channels <= 0 || info->rate <= 0 ||
                !std::in_range<unsigned>(info->rate))
                return std::unexpected(AudioException("Ogg stream has invalid audio metadata"));
            channels_ = info->channels;
            sampleRate_ = info->rate;
        }
        auto samples = ov_pcm_total(&file_, -1);
        if (auto error = callbacks_->take_error())
            return std::unexpected(std::move(*error));
        auto time = ov_time_total(&file_, -1);
        if (auto error = callbacks_->take_error())
            return std::unexpected(std::move(*error));
        if (samples < 0 || !is_finite(time) || time < 0)
            return std::unexpected(AudioException("Cannot determine ogg stream duration"));
        totalSamples_ = samples;
        totalTime_ = time;
        return {};
    }

    struct BufferedInput {
        explicit BufferedInput(std::shared_ptr<ByteArray const> storage)
            : bytes(std::move(storage)),
              cursor(bytes->span()) {}
        std::shared_ptr<ByteArray const> bytes;
        ExternalBuffer cursor;
    };
    std::variant<std::unique_ptr<IODevice>, BufferedInput> source_;
    std::optional<IODeviceCallbacks> callbacks_;
    mutable OggVorbis_File file_{};
    bool open_ = false;
    unsigned channels_ = 0;
    unsigned sampleRate_ = 0;
    std::uint64_t totalSamples_ = 0;
    double totalTime_ = 0;
};

class UncompressedAudioImpl {
public:
    explicit UncompressedAudioImpl(WaveData data) : data_(std::move(data)) {}

    [[nodiscard]] static std::expected<std::unique_ptr<UncompressedAudioImpl>, StarException>
    decode(CompressedAudioImpl const& source) {
        auto position = source.current_sample();
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto staging = source.clone(0);
        if (!staging)
            return std::unexpected(std::move(staging.error()));
        auto& compressed = **staging;
        constexpr std::size_t DECODE_CHUNK_BYTES = 8 * 1024;
        constexpr std::size_t HINT_LIMIT = 1024 * 1024 - DECODE_CHUNK_BYTES;
        std::uint64_t frameBytes = std::uint64_t(compressed.channels()) * sizeof(std::int16_t);
        std::size_t hint = compressed.total_samples() > HINT_LIMIT / frameBytes
                               ? HINT_LIMIT
                               : static_cast<std::size_t>(compressed.total_samples() * frameBytes);
        ByteArray bytes = ByteArray::with_reserve(hint + DECODE_CHUNK_BYTES);
        std::size_t decodedSize = 0;
        while (true) {
            if (decodedSize > ByteArray::max_size() - DECODE_CHUNK_BYTES)
                return std::unexpected(AudioException("Decoded audio is too large"));
            bytes.resize(decodedSize + DECODE_CHUNK_BYTES);
            auto count = compressed.read_pcm_bytes(
                std::as_writable_bytes(bytes.span().subspan(decodedSize)));
            if (!count)
                return std::unexpected(std::move(count.error()));
            if (*count == 0)
                break;
            decodedSize += *count;
        }
        bytes.resize(decodedSize);
        auto pcm = std::make_unique<UncompressedAudioImpl>(
            WaveData{MemoryPcm{std::make_shared<ByteArray>(std::move(bytes))},
                     compressed.channels(), compressed.sample_rate(), decodedSize});
        if (auto restored = pcm->seek_sample(*position); !restored)
            return std::unexpected(std::move(restored.error()));
        return pcm;
    }

    [[nodiscard]] std::expected<std::unique_ptr<UncompressedAudioImpl>, StarException>
    clone() const {
        if (auto memory = std::get_if<MemoryPcm>(&data_.source))
            return std::make_unique<UncompressedAudioImpl>(
                WaveData{*memory, channels(), sample_rate(), data_.dataSize});
        auto const& stream = std::get<WaveStream>(data_.source);
        auto device = stream.device->clone();
        if (!device)
            return std::unexpected(std::move(device.error()));
        auto position = stream.device->pos();
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto seek = (*device)->seek(*position);
        if (!seek)
            return std::unexpected(std::move(seek.error()));
        return std::make_unique<UncompressedAudioImpl>(
            WaveData{WaveStream{std::move(*device), stream.start}, channels(), sample_rate(),
                     data_.dataSize});
    }

    unsigned channels() const {
        return data_.channels;
    }
    unsigned sample_rate() const {
        return data_.sampleRate;
    }
    std::uint64_t total_samples() const {
        return data_.dataSize / 2 / channels();
    }
    double total_time() const {
        return static_cast<double>(total_samples()) / sample_rate();
    }

    std::optional<std::size_t> storage_bytes() const {
        if (auto memory = std::get_if<MemoryPcm>(&data_.source))
            return memory->bytes->capacity();
        return std::nullopt;
    }

    bool shares_pcm_storage() const noexcept {
        auto memory = std::get_if<MemoryPcm>(&data_.source);
        return memory && memory->bytes.use_count() > 1;
    }

    [[nodiscard]] std::expected<void, StarException> seek_time(double time) {
        if (!is_finite(time) || time < 0 || time > total_time())
            return std::unexpected(AudioException("Cannot seek PCM audio to an invalid time"));
        long double sample = static_cast<long double>(time) * sample_rate();
        if (sample >= static_cast<long double>(total_samples()))
            return seek_sample(total_samples());
        return seek_sample(static_cast<std::uint64_t>(sample));
    }

    [[nodiscard]] std::expected<void, StarException> seek_sample(std::uint64_t sample) {
        if (sample > total_samples())
            return std::unexpected(AudioException("Cannot seek PCM audio past end of stream"));
        if (auto stream = std::get_if<WaveStream>(&data_.source))
            return stream->device->seek(stream->start +
                                        static_cast<StreamOffset>(sample * 2 * channels()));
        std::get<MemoryPcm>(data_.source).cursor = static_cast<std::size_t>(sample * channels());
        return {};
    }

    [[nodiscard]] std::expected<std::uint64_t, StarException> current_sample() const {
        if (auto memory = std::get_if<MemoryPcm>(&data_.source))
            return memory->cursor / channels();
        auto offset = stream_offset_(std::get<WaveStream>(data_.source));
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        return *offset / 2 / channels();
    }

    [[nodiscard]] std::expected<double, StarException> current_time() const {
        auto sample = current_sample();
        if (!sample)
            return std::unexpected(std::move(sample.error()));
        return static_cast<double>(*sample) / sample_rate();
    }

    [[nodiscard]] std::expected<std::size_t, StarException>
    read_partial(std::span<std::int16_t> buffer) {
        if (auto memory = std::get_if<MemoryPcm>(&data_.source)) {
            auto count =
                std::min(buffer.size(), data_.dataSize / sizeof(std::int16_t) - memory->cursor);
            if (count != 0) {
                auto bytes = memory->bytes->span().subspan(memory->cursor * sizeof(std::int16_t),
                                                           count * sizeof(std::int16_t));
                std::memcpy(buffer.data(), bytes.data(), bytes.size());
                memory->cursor += count;
            }
            return count;
        }
        auto const& stream = std::get<WaveStream>(data_.source);
        auto offset = stream_offset_(stream);
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        auto remaining = data_.dataSize - *offset;
        std::size_t requested = std::min(buffer.size(), remaining / 2) * 2;
        if (requested == 0)
            return 0;
        std::span bytes(reinterpret_cast<char*>(buffer.data()), requested);
        auto read = stream.device->read(bytes);
        if (!read)
            return std::unexpected(std::move(read.error()));
        if (*read == 0)
            return std::unexpected(AudioException("PCM audio data is truncated"));
        if (*read % 2 != 0) {
            auto tail = stream.device->read_full(bytes.subspan(*read, 1));
            if (!tail)
                return std::unexpected(std::move(tail.error()));
            ++*read;
        }
        if constexpr (std::endian::native == std::endian::big)
            for (auto& sample : buffer.first(*read / 2))
                sample = std::byteswap(sample);
        return *read / 2;
    }
private:
    WaveData data_;

    [[nodiscard]] std::expected<std::size_t, StarException>
    stream_offset_(WaveStream const& stream) const {
        auto position = stream.device->pos();
        if (!position)
            return std::unexpected(std::move(position.error()));
        if (*position < stream.start || std::uint64_t(*position - stream.start) > data_.dataSize)
            return std::unexpected(
                AudioException("PCM audio device position is outside the data chunk"));
        return static_cast<std::size_t>(*position - stream.start);
    }
};

std::expected<Audio, StarException> Audio::create(std::unique_ptr<IODevice> device, String name) {
#ifdef STAR_STREAM_AUDIO
    constexpr auto MODE = AudioReadMode::Stream;
#else
    constexpr auto MODE = AudioReadMode::Buffered;
#endif
    return create(std::move(device), std::move(name), MODE);
}

std::expected<Audio, StarException> Audio::create(std::unique_ptr<IODevice> device, String name,
                                                  AudioReadMode mode) {
    if (!device)
        return std::unexpected(AudioException("Cannot load audio from a null device"));
    if (!device->is_open()) {
        auto open = device->open(IOMode::Read);
        if (!open)
            return std::unexpected(std::move(open.error()));
    }
    Audio audio;
    audio.name_ = std::move(name);
    auto wav = is_uncompressed(*device);
    if (!wav)
        return std::unexpected(std::move(wav.error()));
    if (*wav) {
        auto data = parse_wav(std::move(device), mode);
        if (!data)
            return std::unexpected(std::move(data.error()));
        audio.uncompressed_ = std::make_unique<UncompressedAudioImpl>(std::move(*data));
    } else {
        auto compressed = CompressedAudioImpl::create(std::move(device), mode);
        if (!compressed)
            return std::unexpected(std::move(compressed.error()));
        audio.compressed_ = std::move(*compressed);
    }
    return audio;
}

Audio::Audio() = default;
Audio::~Audio() = default;
Audio::Audio(Audio&& audio) noexcept = default;
Audio& Audio::operator=(Audio&& audio) noexcept = default;

std::expected<Audio, StarException> Audio::clone() const {
    Audio audio;
    audio.name_ = name_;
    if (uncompressed_) {
        auto cloned = uncompressed_->clone();
        if (!cloned)
            return std::unexpected(std::move(cloned.error()));
        audio.uncompressed_ = std::move(*cloned);
    } else {
        auto cloned = compressed_->clone();
        if (!cloned)
            return std::unexpected(std::move(cloned.error()));
        audio.compressed_ = std::move(*cloned);
        audio.promotion = promotion;
    }
    return audio;
}

unsigned Audio::channels() const {
    return uncompressed_ ? uncompressed_->channels() : compressed_->channels();
}

unsigned Audio::sample_rate() const {
    return uncompressed_ ? uncompressed_->sample_rate() : compressed_->sample_rate();
}

std::expected<double, StarException> Audio::total_time() const {
    return uncompressed_ ? uncompressed_->total_time() : compressed_->total_time();
}

std::expected<std::uint64_t, StarException> Audio::total_samples() const {
    return uncompressed_ ? uncompressed_->total_samples() : compressed_->total_samples();
}

bool Audio::compressed() const {
    return static_cast<bool>(compressed_);
}

std::optional<std::size_t> Audio::pcm_storage_bytes() const {
    return uncompressed_ ? uncompressed_->storage_bytes() : std::nullopt;
}

bool Audio::shares_pcm_storage() const noexcept {
    return uncompressed_ && uncompressed_->shares_pcm_storage();
}

std::size_t Audio::storage_bytes() const noexcept {
    auto bytes = sizeof(Audio) + workingCapacity_ * sizeof(std::int16_t);
    if (compressed_)
        bytes += sizeof(CompressedAudioImpl) + compressed_->storage_bytes();
    else if (uncompressed_)
        bytes += sizeof(UncompressedAudioImpl) + uncompressed_->storage_bytes().value_or(0);
    return bytes;
}

std::expected<Audio, StarException> Audio::uncompressed_copy() const {
    if (!compressed_)
        return clone();
    auto pcm = UncompressedAudioImpl::decode(*compressed_);
    if (!pcm)
        return std::unexpected(std::move(pcm.error()));
    Audio copy;
    copy.name_ = name_;
    copy.uncompressed_ = std::move(*pcm);
    return copy;
}

std::expected<void, StarException> Audio::uncompress() {
    if (compressed_) {
        auto uncompressed = UncompressedAudioImpl::decode(*compressed_);
        if (!uncompressed)
            return std::unexpected(std::move(uncompressed.error()));
        uncompressed_ = std::move(*uncompressed);
        compressed_.reset();
        promotion.reset();
    }
    return {};
}

std::expected<void, StarException> Audio::seek_time(double time) {
    return uncompressed_ ? uncompressed_->seek_time(time) : compressed_->seek_time(time);
}

std::expected<void, StarException> Audio::seek_sample(std::uint64_t sample) {
    return uncompressed_ ? uncompressed_->seek_sample(sample) : compressed_->seek_sample(sample);
}

std::expected<double, StarException> Audio::current_time() const {
    return uncompressed_ ? uncompressed_->current_time() : compressed_->current_time();
}

std::expected<std::uint64_t, StarException> Audio::current_sample() const {
    return uncompressed_ ? uncompressed_->current_sample() : compressed_->current_sample();
}

std::expected<std::size_t, StarException> Audio::read_partial(std::span<std::int16_t> buffer) {
    if (buffer.empty())
        return 0;
    return uncompressed_ ? uncompressed_->read_partial(buffer) : compressed_->read_partial(buffer);
}

std::expected<std::size_t, StarException> Audio::read(std::span<std::int16_t> buffer) {
    std::size_t total = 0;
    while (total < buffer.size()) {
        auto count = read_partial(buffer.subspan(total));
        if (!count)
            return std::unexpected(std::move(count.error()));
        total += *count;
        if (*count == 0)
            break;
    }
    return total;
}

namespace {
constexpr unsigned SUPER_SAMPLE_FACTOR = 8;

struct ResamplePlan {
    unsigned sourceChannels;
    unsigned sourceSamples;
    unsigned destinationSamples;
    bool sameRate;

    unsigned output_frames(unsigned readSamples) const {
        if (sourceSamples == destinationSamples)
            return readSamples;
        if (readSamples == sourceSamples)
            return destinationSamples;
        // A frame contributes iff its first supersample is available:
        // floor(frame * sourceSamples / destinationSamples) < readSamples.
        return static_cast<unsigned>(
            (std::uint64_t(readSamples) * destinationSamples + sourceSamples - 1) / sourceSamples);
    }
};

[[nodiscard]] std::expected<ResamplePlan, StarException>
plan_resample(Audio const& audio, unsigned destinationChannels, unsigned destinationSampleRate,
              std::size_t destinationSize, double velocity) {
    if (destinationChannels == 0 || destinationSampleRate == 0 || !is_finite(velocity) ||
        velocity <= 0)
        return std::unexpected(
            AudioException("Invalid audio resampling channels, rate, or velocity"));
    if (destinationSize > std::numeric_limits<unsigned>::max() ||
        destinationSize / destinationChannels >
            std::numeric_limits<unsigned>::max() / SUPER_SAMPLE_FACTOR)
        return std::unexpected(AudioException("Audio resampling buffer is too large"));
    unsigned destinationSamples = static_cast<unsigned>(destinationSize / destinationChannels);
    if (destinationSamples == 0)
        return ResamplePlan{};

    unsigned sourceChannels = audio.channels();
    unsigned sourceSampleRate = audio.sample_rate();
    if (velocity != 1.0) {
        double effectiveRate = sourceSampleRate * velocity;
        if (!is_finite(effectiveRate) || effectiveRate < 1 ||
            effectiveRate > std::numeric_limits<unsigned>::max())
            return std::unexpected(
                AudioException("Audio resampling velocity produces an invalid sample rate"));
        sourceSampleRate = static_cast<unsigned>(effectiveRate);
    }

    // Preserve the per-call ceiling and consumption of the complete source chunk.
    std::uint64_t sourceSamplesWide = destinationSamples;
    if (destinationSampleRate != sourceSampleRate)
        sourceSamplesWide =
            (std::uint64_t(sourceSampleRate) * destinationSamples + destinationSampleRate - 1) /
            destinationSampleRate;
    if (sourceSamplesWide > std::numeric_limits<unsigned>::max() / sourceChannels ||
        sourceSamplesWide * sourceChannels >
            std::numeric_limits<std::size_t>::max() / sizeof(std::int16_t))
        return std::unexpected(AudioException("Audio resampling source buffer is too large"));
    return ResamplePlan{sourceChannels, static_cast<unsigned>(sourceSamplesWide),
                        destinationSamples, destinationSampleRate == sourceSampleRate};
}
}  // namespace

std::expected<std::size_t, StarException> Audio::advance_silent(std::uint64_t& frame,
                                                                unsigned destinationChannels,
                                                                unsigned destinationSampleRate,
                                                                std::size_t destinationSize,
                                                                double velocity) const {
    auto plan =
        plan_resample(*this, destinationChannels, destinationSampleRate, destinationSize, velocity);
    if (!plan)
        return std::unexpected(std::move(plan.error()));
    if (!plan->destinationSamples)
        return 0;
    auto total = total_samples();
    if (!total)
        return std::unexpected(std::move(total.error()));
    if (frame > *total)
        return std::unexpected(AudioException("Cannot advance audio from past end of stream"));
    auto consumed =
        static_cast<unsigned>(std::min<std::uint64_t>(plan->sourceSamples, *total - frame));
    frame += consumed;
    // A direct PCM read can also return part of the next interleaved frame.
    if (plan->sameRate && destinationChannels == plan->sourceChannels && !compressed() &&
        frame < *total)
        return destinationSize;
    return plan->output_frames(consumed) * destinationChannels;
}

std::expected<std::size_t, StarException> Audio::resample(unsigned destinationChannels,
                                                          unsigned destinationSampleRate,
                                                          std::span<std::int16_t> destinationBuffer,
                                                          double velocity) {
    auto plan = plan_resample(*this, destinationChannels, destinationSampleRate,
                              destinationBuffer.size(), velocity);
    if (!plan)
        return std::unexpected(std::move(plan.error()));
    auto const& [sourceChannels, sourceSamples, destinationSamples, sameRate] = *plan;
    if (destinationSamples == 0)
        return 0;
    if (destinationChannels == sourceChannels && sameRate)
        return read(destinationBuffer);

    unsigned sourceBufferSize = sourceSamples * sourceChannels;
    if (sourceBufferSize > workingCapacity_) {
        constexpr std::size_t MAX_CAPACITY =
            std::min<std::size_t>(std::numeric_limits<unsigned>::max(),
                                  std::numeric_limits<std::size_t>::max() / sizeof(std::int16_t));
        std::size_t grownCapacity =
            workingCapacity_ > MAX_CAPACITY / 2 ? MAX_CAPACITY : workingCapacity_ * 2;
        std::size_t capacity = std::max<std::size_t>(sourceBufferSize, grownCapacity);
        workingBuffer_.reset();
        workingBuffer_ = std::make_unique_for_overwrite<std::int16_t[]>(capacity);
        workingCapacity_ = capacity;
    }
    std::span<std::int16_t> sourceBuffer(workingBuffer_.get(), sourceBufferSize);
    auto count = read(sourceBuffer);
    if (!count)
        return std::unexpected(std::move(count.error()));
    unsigned readSamples = static_cast<unsigned>(*count / sourceChannels);
    unsigned convertedChannels = std::min(sourceChannels, destinationChannels);

    if (sameRate) {
        auto sourcePosition = sourceBuffer.first(std::size_t(readSamples) * sourceChannels).begin();
        auto destinationPosition =
            destinationBuffer.first(std::size_t(readSamples) * destinationChannels).begin();
        for (unsigned sample = 0; sample < readSamples; ++sample) {
            for (unsigned channel = 0; channel < destinationChannels; ++channel)
                *destinationPosition++ = sourcePosition[std::min(channel, sourceChannels - 1)];
            sourcePosition += sourceChannels;
        }
        return readSamples * destinationChannels;
    }

    unsigned outputFrames = plan->output_frames(readSamples);
    for (unsigned destinationSample = 0; destinationSample < outputFrames; ++destinationSample) {
        std::array<unsigned, SUPER_SAMPLE_FACTOR> sourceIndices;
        unsigned sampleCount = 0;
        int firstSample = 0;
        for (unsigned superSample = 0; superSample < SUPER_SAMPLE_FACTOR; ++superSample) {
            unsigned sourceSample = static_cast<unsigned>(
                (std::uint64_t(destinationSample) * SUPER_SAMPLE_FACTOR + superSample) *
                sourceSamples / destinationSamples / SUPER_SAMPLE_FACTOR);
            if (sourceSample < readSamples) {
                unsigned sourceOffset = sourceSample * sourceChannels;
                if (convertedChannels > 1)
                    sourceIndices[sampleCount] = sourceOffset;
                firstSample += sourceBuffer[sourceOffset];
                ++sampleCount;
            }
        }

        auto destinationFrame =
            destinationBuffer.subspan(destinationSample * destinationChannels, destinationChannels);
        destinationFrame[0] =
            static_cast<std::int16_t>(firstSample / static_cast<int>(sampleCount));
        for (unsigned channel = 1; channel < convertedChannels; ++channel) {
            int sample = 0;
            for (unsigned index = 0; index < sampleCount; ++index) {
                if constexpr (Star::DEBUG_ENABLED) {
                    Star::star_assert_failed((sourceIndices[index] + channel < sourceBufferSize));
                }
                sample += sourceBuffer[sourceIndices[index] + channel];
            }
            sample /= static_cast<int>(sampleCount);
            destinationFrame[channel] = static_cast<std::int16_t>(sample);
        }
        if (destinationChannels > convertedChannels)
            std::ranges::fill(destinationFrame.subspan(convertedChannels),
                              destinationFrame[convertedChannels - 1]);
    }
    return outputFrames * destinationChannels;
}

String const& Audio::name() const {
    return name_;
}

void Audio::set_name(String name) {
    name_ = std::move(name);
}
}  // namespace Star
