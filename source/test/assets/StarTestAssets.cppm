module;
import star.json;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.asset_path;
import star.ref_ptr;
import star.io_device;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.asset_changes;
import star.asset_source;
import star.data_stream_devices;
import star.data_stream_extra;
import star.sha256;
import star.audio;
import star.mixer;
import star.buffer;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.entity_rendering;
import star.entity_rendering_types;
import star.particle;
import star.algorithm;

#include "gtest/gtest.h"

namespace Star {
struct AssetWorkerTestAccess {
    static bool cached_frame_miss(Assets const& assets, String const& path) {
        std::lock_guard lock(assets.assetsMutex_);
        auto file = assets.frameFilesByImage_.find_ref(path);
        return file && file->get().path.empty();
    }

    static List<Assets::AssetId> queued_ids(Assets const& assets) {
        std::lock_guard lock(assets.assetsMutex_);
        return assets.queue_.keys();
    }

    static auto take_worker_task(Assets& assets) {
        std::lock_guard lock(assets.assetsMutex_);
        return assets.next_worker_task_();
    }

    static std::expected<std::shared_ptr<Assets::AssetData>, StarException>
    decode_post(Assets& assets, Assets::WorkerTask const& task) {
        if (!task.post)
            return std::unexpected(StarException("Expected an audio post-processing task"));
        return assets.post_process_audio_(*task.post);
    }

    static std::expected<bool, StarException>
    finish_post(Assets& assets, Assets::WorkerTask task,
                std::expected<std::shared_ptr<Assets::AssetData>, StarException> processed) {
        std::lock_guard lock(assets.assetsMutex_);
        return assets.publish_post_(task.id, std::move(*task.post), std::move(processed));
    }

    static std::expected<void, StarException> drain(Assets& assets) {
        std::unique_lock lock(assets.assetsMutex_);
        if (!assets.assetsDone_.wait_for(lock, std::chrono::seconds(60), [&] {
                return assets.queue_.empty() || assets.workerError_ ||
                       assets.workerStopSource_.stop_requested();
            }))
            return std::unexpected(StarException("Asset queue regression did not drain"));
        if (assets.workerError_)
            return std::unexpected(*assets.workerError_);
        if (assets.workerStopSource_.stop_requested())
            return std::unexpected(StarException("Asset queue stopped before draining"));
        return {};
    }

    static void age_cached_assets(Assets& assets, std::chrono::hours age) {
        std::lock_guard lock(assets.assetsMutex_);
        auto time = std::chrono::time_point_cast<std::chrono::duration<double>>(
            std::chrono::steady_clock::now() - age);
        for (auto const& entry : assets.assetsCache_) {
            if (entry.second)
                entry.second->time = time;
        }
    }

    // Retain the former reader-based algorithm as an independent byte oracle.
    static std::expected<ByteArray, StarException> reader_digest(Assets const& assets) {
        Sha256Hasher digest;
        StringList paths;
        for (auto const& entry : assets.files_) {
            auto lower = entry.first.string().to_lower();
            if (!lower)
                return std::unexpected(std::move(lower.error()));
            paths.push_back(std::move(*lower));
        }
        paths.sort();
        for (auto const& path : paths) {
            bool ignored = false;
            for (auto const& pattern : assets.settings_.digestIgnore) {
                auto matches = path.regex_match(pattern, false, false);
                if (!matches)
                    return std::unexpected(std::move(matches.error()));
                if (*matches) {
                    ignored = true;
                    break;
                }
            }
            if (ignored)
                continue;
            auto key = CaseInsensitiveStringView::create(path);
            if (!key)
                return std::unexpected(std::move(key.error()));
            auto descriptor = assets.files_.get(*key);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            digest.push(path);
            auto device = descriptor->get().source->open(descriptor->get().sourceName);
            if (!device)
                return std::unexpected(std::move(device.error()));
            auto size = (*device)->size();
            if (!size)
                return std::unexpected(std::move(size.error()));
            auto bytes = DataStreamBuffer::serialize(*size);
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
            digest.push(*bytes);
            for (auto const& patch : descriptor->get().patchSources) {
                auto patchDevice = patch.second->open(AssetPath::remove_sub_path(patch.first));
                if (!patchDevice)
                    return std::unexpected(std::move(patchDevice.error()));
                auto patchSize = (*patchDevice)->size();
                if (!patchSize)
                    return std::unexpected(std::move(patchSize.error()));
                auto patchBytes = DataStreamBuffer::serialize(*patchSize);
                if (!patchBytes)
                    return std::unexpected(std::move(patchBytes.error()));
                digest.push(*patchBytes);
            }
        }
        return digest.compute();
    }
};
}  // namespace Star

export module star.test_assets;

export namespace Star {
using ::Star::AssetWorkerTestAccess;

std::filesystem::path fs_path(String const& path) {
    return std::filesystem::path(path.utf8());
}

[[nodiscard]] std::expected<Image, StarException> png_test_image(PixelFormat format) {
    Image image(2, 2, format);
    for (auto const& [position, color] :
         std::array{std::pair{Vec2U{0, 0}, Vec4B{255, 0, 0, 64}},
                    std::pair{Vec2U{1, 0}, Vec4B{0, 255, 0, 128}},
                    std::pair{Vec2U{0, 1}, Vec4B{0, 0, 255, 192}},
                    std::pair{Vec2U{1, 1}, Vec4B{255, 255, 0, 255}}}) {
        auto set = image.set(position[0], position[1], color);
        if (!set)
            return std::unexpected(std::move(set.error()));
    }
    return image;
}

[[nodiscard]] std::expected<ByteArray, StarException> png_test_bytes(Logger& logger) {
    Buffer buffer;
    auto image = png_test_image(PixelFormat::RGBA32);
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto written = image->write_png(logger, buffer);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return buffer.take_data();
}

inline constexpr std::array<unsigned char, 48> PCM_TEST_WAVE = {'R',  'I',  'F',  'F',  40,   0,   0,
                                                         0,    'W',  'A',  'V',  'E',  'f', 'm',
                                                         't',  ' ',  16,   0,    0,    0,   1,
                                                         0,    1,    0,    0x40, 0x1f, 0,   0,
                                                         0x80, 0x3e, 0,    0,    2,    0,   16,
                                                         0,    'd',  'a',  't',  'a',  4,   0,
                                                         0,    0,    0x34, 0x12, 0xfe, 0xff};

std::expected<std::unique_ptr<Root>, StarException>
effect_test_root(GameTest& fixture, String const& directory,
                 std::initializer_list<std::pair<String, String>> files,
                 bool includeGameAssets = false) {
    auto overlay = File::relative_to(directory, "assets");
    auto created = File::create_directory(overlay);
    if (!created)
        return std::unexpected(std::move(created.error()));
    for (auto const& [name, contents] : files) {
        auto written = File::write_file(contents, File::relative_to(overlay, name));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    auto wave = std::bit_cast<std::array<char, PCM_TEST_WAVE.size()>>(PCM_TEST_WAVE);
    auto audio =
        File::write_file(std::span<char const>(wave), File::relative_to(overlay, "loop.wav"));
    if (!audio)
        return std::unexpected(std::move(audio.error()));
    if (!includeGameAssets) {
        auto preload = File::write_file(String("[]"), File::relative_to(overlay, "preload.config"));
        if (!preload)
            return std::unexpected(std::move(preload.error()));
    }
    auto settings = fixture.root_settings();
    if (!includeGameAssets) {
        settings.assetDirectories.clear();
        settings.assetSources.clear();
    }
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    settings.assetsSettings.missingAudio = {};
    return Root::create(std::move(settings));
}

struct EffectEventSink : NullRenderCallback {
    std::string accepted;
    std::optional<std::size_t> failAt;
    List<Vec2F> particles;
    List<std::shared_ptr<AudioInstance>> sounds;
    std::optional<Vec2F> rejectedParticle;
    std::shared_ptr<AudioInstance> rejectedAudio;

    std::expected<void, StarException> add_particle(Particle&& particle) override {
        if (accepted.size() == failAt) {
            failAt.reset();
            rejectedParticle = particle.position;
            return std::unexpected(StarException("Rejected particle"));
        }
        accepted += 'p';
        particles.push_back(particle.position);
        return {};
    }
    std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance> audio) override {
        if (accepted.size() == failAt) {
            failAt.reset();
            rejectedAudio = std::move(audio);
            return std::unexpected(StarException("Rejected audio"));
        }
        accepted += 'a';
        sounds.push_back(std::move(audio));
        return {};
    }
};

}  // namespace Star
