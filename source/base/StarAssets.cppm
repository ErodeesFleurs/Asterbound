module;
import std;
import star.string;
import star.map;
import star.format;
import star.json;
import star.json_patch;
import star.byte_array;
import star.ordered_map;
import star.rect;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image;
import star.vector;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;

import star.asset_dependencies;
import star.resource_budget;
import star.asset_source;
import star.memory_asset_source;
import star.font;

namespace Star {

class Logger;
class RandomService;
class LogMap;

class Audio;
class Image;
struct AssetChanges;

class LuaCallbacks;
class LuaContext;
class LuaEngine;

struct AssetExceptionTag {
    static constexpr std::string_view name() {
        return "AssetException";
    }
};
using AssetException = StarError<AssetExceptionTag, StarException>;

// The contents of an assets .frames file, which can be associated with one or
// more images, and specifies named sub-rects of those images.
struct FramesSpecification {
    // Get the target sub-rect of a given frame name (which can be an alias).
    // Returns nothing if the frame name is not found.
    [[nodiscard]] std::expected<std::optional<RectU>, StarException>
    get_rect(String const& frame) const;
    // Converts to Json.
    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    // The full path to the .frames file from which this was loaded.
    String framesFile;
    // Named sub-frames
    StringMap<RectU> frames;
    // Aliases for named sub-frames, always points to a valid frame name in the
    // 'frames' map.
    StringMap<String> aliases;
};

template <typename Range>
concept asset_path_range =
    std::ranges::input_range<Range const> &&
    (std::same_as<std::remove_cvref_t<std::ranges::range_reference_t<Range const>>, String> ||
     std::same_as<std::remove_cvref_t<std::ranges::range_reference_t<Range const>>,
                  CaseInsensitiveString>);

// Diagnostic identity of one resolved path, independent of the legacy network
// digest. Keep selector spelling and patch multiplicity/order observable.
struct AssetFingerprint {
    struct Input {
        String provider;
        String path;
        ContentHash metadata;
        ContentHash payload;
        std::uint64_t size = 0;
        bool image = false;
        bool operator==(Input const&) const = default;
    };

    Input primary;
    std::vector<Input> patches;
    bool operator==(AssetFingerprint const&) const = default;
};

// Catalog definitions can outlive their asset generation. Retain just the
// selected file and provider identity, not its archive or its patch list.
struct AssetOrigin {
    struct Provider;
    String path;
    std::shared_ptr<Provider const> provider;
    std::string provider_diagnostic() const;
};

// A synchronous decoder may nest another definition. Deferred requests copy
// only its immutable origin, never a reference to the decoder or its Assets.
class AssetReferenceScope {
public:
    explicit AssetReferenceScope(std::shared_ptr<AssetOrigin const> origin) noexcept
        : origin_(std::move(origin)),
          previous_(gCurrent) {
        gCurrent.emplace(*this);
    }
    AssetReferenceScope(AssetReferenceScope const&) = delete;
    AssetReferenceScope& operator=(AssetReferenceScope const&) = delete;
    ~AssetReferenceScope() {
        gCurrent = previous_;
    }

    static std::shared_ptr<AssetOrigin const> current() noexcept {
        return gCurrent ? gCurrent->get().origin_ : nullptr;
    }
private:
    using Link = std::optional<std::reference_wrapper<AssetReferenceScope const>>;
    static inline constinit thread_local Link gCurrent;
    std::shared_ptr<AssetOrigin const> origin_;
    Link previous_;
};

// The assets system can load image, font, json, and data assets from a set of
// sources.  Each source is either a directory on the filesystem or a single
// packed asset file.
//
// Assets is thread safe and performs TTL caching.
class Assets {
public:
    struct Settings {
        // TTL for cached assets
        float assetTimeToLive;

        // Audio under this length will be automatically decompressed
        float audioDecompressLimit;

        // Number of background worker threads
        unsigned workerPoolSize;

        // If given, if an image is unable to load, will log the error and load
        // this path instead
        std::optional<String> missingImage;

        // Same, but for audio
        std::optional<String> missingAudio;

        // When loading assets from a directory, will automatically ignore any
        // files whose asset paths matching any of the given patterns.
        StringList pathIgnore;

        // Same, but only ignores the file for the purposes of calculating the
        // digest.
        StringList digestIgnore;

        // Longer lifetime for recently referenced blend/mask images. The pixel
        // budget limits this extension, not total cache or externally held memory.
        float referenceImageTimeToLive = 300;
        std::uint64_t referenceImagePixelBudget = 16uz * 1024 * 1024;

        // Remote paths contain data, never scripts or implicitly readable bytes.
        bool allowRemoteAssets = true;
        ResourceBudget budget{};
        bool incrementalDiscovery = true;
        bool autoReload = false;
        // Private derived-data directory supplied by the host, never a mod path.
        String directoryIndex{};
    };

    enum class QueuePriority { None, Working, PostProcess, Load };

    enum class AssetType { Json, Image, Audio, Font, Bytes };

    struct AssetId {
        AssetType type;
        AssetPath path;

        bool operator==(AssetId const& assetId) const;
    };

    struct AssetIdHash {
        std::size_t operator()(AssetId const& id) const;
    };

    // Opaque cache receipt. Only failed media and values derived from a
    // placeholder have one. A receipt owns neither the catalog nor its pixels.
    struct MediaReport;
    using MediaTrace = std::shared_ptr<MediaReport const>;

    struct AssetData;
private:
    // The index owns stable nodes in TTL order. Secondary queues only splice iterators;
    // neither a hit nor a promotion copies the asset path or allocates another node.
    using CacheIndex = OrderedHashMap<AssetId, std::shared_ptr<AssetData>, AssetIdHash>;
    using Entry = CacheIndex::iterator;
    using Recency = std::list<Entry>;
    struct Tier {
        Recency order;
        std::uint64_t bytes = 0;
    };
    struct WorkingSet {
        Tier probation, hot, held, preloaded, uncharged;
    };
public:
    struct AssetData {
        virtual ~AssetData() = default;

        // Decoders are selected by AssetId::type. Keep checked access local to this closed set.
        AssetType const type;
        explicit AssetData(AssetType kind) noexcept : type(kind) {}

        // Should return true if this asset is shared and still in use, so freeing
        // it from cache will not really free the resource, so it should persist in
        // the cache.
        virtual bool should_persist() const = 0;

        // Keep absolute seconds at double precision before computing cache ages.
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> time{};
        bool needsPostProcessing = false;
        bool forcePersist = false;
        std::uint64_t storageBytes = 0;
        AssetReadScope::Snapshot reads;
    private:
        friend class Assets;
        MediaTrace mediaTrace_;
        Tier* tier_ = nullptr;
        Recency::iterator position_;
        // Only reference images and promotable compressed clips need secondary probes.
        std::optional<Recency::iterator> probe_;
    };

    struct JsonData final : AssetData {
        static constexpr AssetType KIND = AssetType::Json;
        JsonData() noexcept : AssetData(KIND) {}

        bool should_persist() const override;

        Json json;
    };

    // Image data for an image, sub-frame, or post-processed image.
    struct ImageData final : AssetData {
        static constexpr AssetType KIND = AssetType::Image;
        ImageData() noexcept : AssetData(KIND) {}

        bool should_persist() const override;

        std::shared_ptr<Image const> image;

        // *Optional* sub-frames data for this image, only will exist when the
        // image is a top-level image and has an associated frames file.
        std::shared_ptr<FramesSpecification const> frames;

        // If this image aliases another asset entry, this will be true and
        // should_persist will never be true (to ensure that this alias and its
        // target can be removed from the cache).
        bool alias = false;

        bool extendedTtl = false;
    };

    struct AudioData final : AssetData {
        static constexpr AssetType KIND = AssetType::Audio;
        AudioData() noexcept : AssetData(KIND) {}

        bool should_persist() const override;

        std::shared_ptr<Audio const> audio;
        // Nonzero only for compressed clips eligible for on-demand promotion.
        std::uint64_t promotionBytes = 0;
    };

    struct FontData final : AssetData {
        static constexpr AssetType KIND = AssetType::Font;
        FontData() noexcept : AssetData(KIND) {}

        bool should_persist() const override;

        std::shared_ptr<Font const> font;
    };

    struct BytesData final : AssetData {
        static constexpr AssetType KIND = AssetType::Bytes;
        BytesData() noexcept : AssetData(KIND) {}

        bool should_persist() const override;

        std::shared_ptr<ByteArray const> bytes;
    };

    struct AssetFileDescriptor {
        // The mixed case original source name;
        String sourceName;
        // The source that has the primary asset copy
        std::shared_ptr<AssetSource> source;
        // List of source names and sources for patches to this file.
        List<std::pair<String, std::shared_ptr<AssetSource>>> patchSources;
    };

    [[nodiscard]] static std::expected<std::shared_ptr<Assets>, StarException>
    create(Logger& logger, RandomService& random, LogMap& logMap, Settings settings,
           StringList assetSources);
    // Discover, validate, and order sources before installing them. Reuse their
    // indexes until a nonempty onLoad group may have changed pending sources.
    // Only complete physical event coverage authorizes skipping a loose read.
    // A missing list forces discovery to capture and compare all loose bytes.
    [[nodiscard]] static std::expected<std::shared_ptr<Assets>, StarException>
    create_discovered(Logger& logger, RandomService& random, LogMap& logMap, Settings settings,
                      StringList const& directories, StringList const& manual, bool freeze = false,
                      std::shared_ptr<Assets const> previous = {},
                      std::optional<StringList> dirtyFiles = {});
    [[nodiscard]] AssetIndexStats index_stats() const noexcept {
        return indexStats_;
    }
    [[nodiscard]] std::size_t index_size() const noexcept {
        return files_.size();
    }
    [[nodiscard]] std::uint64_t shared_raw_bytes(Assets const& previous) const;
    [[nodiscard]] std::expected<std::optional<AssetFingerprint>, StarException>
    fingerprint(String const& path) const;
    ~Assets();

    // Standalone services can invalidate their decoder cache in place. Root
    // publishes const Assets and replaces the entire generation instead.
    void hot_reload();
    // Identifies the current contents within this Assets instance without taking assetsMutex_.
    std::uint64_t reload_epoch() const noexcept {
        return loadEpoch_.load(std::memory_order_acquire);
    }

    // Returns a list of all the asset source paths used by Assets in load order.
    StringList asset_sources() const;

    // Return metadata for the given loaded asset source path
    [[nodiscard]] std::expected<JsonObject, StarException>
    asset_source_metadata(String const& sourcePath) const;

    // Exact metadata name lookup in load order, excluding generated providers.
    // The returned path is borrowed from this Assets generation.
    [[nodiscard]] std::optional<std::reference_wrapper<String const>>
    asset_source_path_for_name(String const& name) const&;
    std::optional<std::reference_wrapper<String const>>
    asset_source_path_for_name(String const&) const&& = delete;

    // Read an indexed path directly from one provider, even if shadowed in the VFS.
    [[nodiscard]] std::expected<String, StarException> source_bytes(String const& sourcePath,
                                                                    String const& path) const;

    // An imperfect sha256 digest of the contents of all combined asset sources.
    // Useful for detecting if there are mismatched assets between a client and
    // server or if assets sources have changed from a previous load.
    ByteArray digest() const;

    // Is there an asset associated with the given path?  Path must not contain
    // sub-paths or directives.
    [[nodiscard]] std::expected<bool, StarException> asset_exists(String const& path) const;

    [[nodiscard]] std::expected<std::optional<AssetFileDescriptor>, StarException>
    asset_descriptor(String const& path) const;
    [[nodiscard]] std::shared_ptr<AssetOrigin const> origin(String const& path) const;
    // Mirror fetch_json: an external definition supersedes the surrounding file.
    [[nodiscard]] std::shared_ptr<AssetOrigin const>
    reference_origin(Json const& value, String const& directory) const;

    // The name of the asset source within which the path exists.
    [[nodiscard]] std::expected<String, StarException> asset_source(String const& path) const;

    std::optional<String> asset_source_path(std::shared_ptr<AssetSource> const& source) const;

    // Describe a held provider without resolving a possibly overridden virtual path.
    // Missing or invalid optional metadata falls back to the physical source path.
    static std::string
    source_diagnostic(AssetSource const& source,
                      std::optional<std::reference_wrapper<String const>> sourcePath);
    StarException with_asset_context(StarException error, String const& path,
                                     std::string_view operation) const;
    StarException with_original_declaration(StarException error, String const& path,
                                            std::string_view operation) const;

    // Scans for all assets with the given suffix in any directory.
    [[nodiscard]] std::expected<StringList, StarException> scan(String const& suffix) const;
    // Scans for all assets matching both prefix and suffix (prefix may be, for
    // example, a directory)
    [[nodiscard]] std::expected<StringList, StarException> scan(String const& prefix,
                                                                String const& suffix) const;
    // Scans all assets for files with the given extension, which is specially
    // indexed and much faster than a normal scan.  Extension may contain leading
    // '.' character or it may be omitted.
    [[nodiscard]] std::expected<std::reference_wrapper<CaseInsensitiveStringSet const>,
                                StarException>
    scan_extension(String const& extension) const;

    // Get json asset with an optional sub-path.  The sub-path portion of the
    // path refers to a key in the top-level object, and may use dot notation
    // for deeper field access and [] notation for array access.  Example:
    // "/path/to/json:key1.key2.key3[4]".
    [[nodiscard]] std::expected<Json, StarException> json(String const& path) const;

    // Like json(path) followed by Json::as<T>(): return an owning value without
    // adding the provider or error context of read_json.
    template <json_decodable T>
    [[nodiscard]] std::expected<T, StarException> json_as(String const& path) const {
        return json(path).and_then(&Json::as<T>);
    }

    // Decode while the document and its provider generation are still together.
    // A nested asset failure keeps its own source rather than the caller's path.
    template <typename Decoder>
    requires std::invocable<Decoder, Json const&> &&
             std::same_as<
                 std::invoke_result_t<Decoder, Json const&>,
                 std::expected<typename std::invoke_result_t<Decoder, Json const&>::value_type,
                               StarException>>
    [[nodiscard]] auto read_json(String const& path, Decoder&& decode) const
        -> std::invoke_result_t<Decoder, Json const&> {
        auto document = json(path);
        if (!document)
            return std::unexpected(
                with_asset_context(std::move(document.error()), path, "Loading JSON asset"));
        AssetReferenceScope reference(origin(path));
        auto result = std::invoke(std::forward<Decoder>(decode), std::as_const(*document));
        if (!result)
            return std::unexpected(
                with_asset_context(std::move(result.error()), path, "Decoding JSON asset"));
        return result;
    }

    // Either returns the json v, or, if v is a string type, returns the json
    // pointed to by interpreting v as a string path.
    [[nodiscard]] std::expected<Json, StarException> fetch_json(Json const& v,
                                                                String const& dir = "/") const;

    // Batch queues validate the entire range before publishing any work.
    // JSON selectors preload just the base document.
    [[nodiscard]] std::expected<void, StarException>
    queue_jsons(asset_path_range auto const& paths) const {
        return queue_batch_(AssetType::Json, paths);
    }

    // Returns *either* an image asset or a sub-frame.  Frame files are JSON
    // descriptor files that reference a particular image and label separate
    // sub-rects of the image.  If the given path has a ':' sub-path, then the
    // assets system will look for an associated .frames named either
    // <full-path-minus-extension>.frames or default.frames, going up to assets
    // root.  May return the same ImageConstPtr for different paths if the paths
    // are equivalent or they are aliases of other image paths.
    [[nodiscard]] std::expected<std::shared_ptr<Image const>, StarException>
    image(AssetPath const& path) const;
    // For an unqualified path, inspect its stored Image or PNG header without
    // executing patches. No hint means callers must use the normal image loader.
    [[nodiscard]] std::expected<std::optional<std::pair<Vec2U, PixelFormat>>, StarException>
    image_size_hint(String const& path) const;
    // Load images using background processing.
    [[nodiscard]] std::expected<void, StarException>
    queue_images(asset_path_range auto const& paths) const {
        return queue_batch_(AssetType::Image, paths);
    }
    // A successful null result means the image was queued for loading.
    [[nodiscard]] std::expected<std::shared_ptr<Image const>, StarException>
    try_image(AssetPath const& path) const;

    // Secondary caches must replay a fallback against the *current* caller,
    // without touching the decoder cache or resubmitting a load.
    [[nodiscard]] std::expected<std::shared_ptr<Image const>, StarException>
    image_for_cache(AssetPath const& path, bool tryImage, MediaTrace& trace) const;
    [[nodiscard]] std::expected<void, StarException>
    report_media_request(MediaTrace const& trace, AssetPath const& path) const;

    // Returns the best associated FramesSpecification for a given image path, if
    // it exists.  The given path must not contain sub-paths or directives, and
    // this function may return nullptr if no frames file is associated with the
    // given image path.
    [[nodiscard]] std::expected<std::shared_ptr<FramesSpecification const>, StarException>
    image_frames(String const& path) const;

    [[nodiscard]] std::expected<std::shared_ptr<Audio const>, StarException>
    audio(String const& path) const;
    [[nodiscard]] std::expected<void, StarException>
    queue_audios(asset_path_range auto const& paths) const {
        return queue_batch_(AssetType::Audio, paths);
    }
    // A successful null result means the audio was queued for loading.
    [[nodiscard]] std::expected<std::shared_ptr<Audio const>, StarException>
    try_audio(String const& path) const;

    // Returns pointer to shared font asset
    [[nodiscard]] std::expected<std::shared_ptr<Font const>, StarException>
    font(String const& path) const;

    // Embedded bytes require explicit permission, even after a cache hit.
    [[nodiscard]] std::expected<std::shared_ptr<ByteArray const>, StarException>
    bytes(String const& path, bool allowRemote = false) const;

    // Bypass asset caching and open an asset file directly.
    [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException>
    open_file(String const& basePath) const;

    // Clear all cached assets that are not queued, persistent, or broken.
    void clear_cache() const;

    // Expire idle entries and retire cold payloads in bounded lock slices.
    void cleanup();

    // Transfer immutable results only; the destination owns its own cache
    // policy, decoder state and preloads. Returns the newly inherited counts.
    ResourceUsage inherit_cache(Assets const& previous, AssetChanges const& changes) const;
    // Logical resident payloads, with one hit or miss per request (not per
    // worker retry or recursive decoder probe).
    [[nodiscard]] ResourceUsage cache_usage() const;
private:
    friend struct AssetChanges;
    friend struct AssetWorkerBenchmarkAccess;
    friend struct AssetWorkerTestAccess;

    explicit Assets(Logger& logger);
    struct PreparedSource {
        std::shared_ptr<AssetSource> provider;
        bool directory = false;
        std::optional<StringList> changes = {};
    };
    struct SourceSelection {
        StringList paths;
        std::vector<PreparedSource> providers;
        bool freeze = false;
        std::shared_ptr<Assets const> previous = {};
        AssetIndexStats stats{};
    };
    [[nodiscard]] static std::expected<SourceSelection, StarException>
    discover_sources_(Logger& logger, StringList const& directories, StringList const& manual,
                      bool freeze, Settings const& settings, std::shared_ptr<Assets const> previous,
                      std::optional<StringList> dirtyFiles);
    std::shared_ptr<AssetSource> physical_source_(String const& path, bool directory) const;
    [[nodiscard]] static std::expected<std::shared_ptr<Assets>, StarException>
    create_with_sources_(Logger& logger, RandomService& random, LogMap& logMap, Settings settings,
                         SourceSelection sources);
    [[nodiscard]] std::expected<void, StarException>
    initialize_(RandomService& random, LogMap& logMap, Settings settings, SourceSelection sources);
    struct LoadScriptState;
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_asset_callbacks_();
    [[nodiscard]] std::expected<void, StarException>
    decorate_load_context_(LuaContext& context, std::shared_ptr<MemoryAssetSource> newFiles,
                           std::shared_ptr<LoadScriptState> const& loadScriptState);
    [[nodiscard]] std::expected<void, StarException>
    index_patch_list_(String const& filename, std::shared_ptr<AssetSource> const& source);
    [[nodiscard]] std::expected<void, StarException>
    index_patch_file_(String const& filename, std::shared_ptr<AssetSource> const& source);
    [[nodiscard]] std::expected<void, StarException>
    add_source_(SourceSelection const& sources, String const& sourcePath,
                std::shared_ptr<AssetSource> source);
    [[nodiscard]] std::expected<void, StarException>
    execute_load_scripts_(PreparedSource const& prepared, bool freeze, JsonArray const& paths,
                          std::shared_ptr<MemoryAssetSource> const& memoryAssets,
                          std::shared_ptr<LoadScriptState> const& loadScriptState);
    [[nodiscard]] std::expected<void, StarException>
    run_load_scripts_(SourceSelection& sources,
                      std::shared_ptr<LoadScriptState> const& loadScriptState,
                      bool& pendingDiscovery, std::size_t sourceIndex, bool onLoad);
    [[nodiscard]] std::expected<void, StarException>
    load_sources_(SourceSelection& sources,
                  std::shared_ptr<LoadScriptState> const& loadScriptState);
    void account_blobs_(SourceSelection const& sources);
    [[nodiscard]] std::expected<void, StarException> compute_digest_();
    [[nodiscard]] std::expected<void, StarException> start_workers_();
    [[nodiscard]] std::expected<void, StarException> preload_assets_();

    [[nodiscard]] static std::expected<FramesSpecification, StarException>
    parse_frames_specification_(Json const& frameConfig, String path);
    [[nodiscard]] std::expected<std::reference_wrapper<CaseInsensitiveStringSet const>,
                                StarException>
    scan_extension_(String const& prefix, String const& extension) const;
    void record_patch_lists_(CaseInsensitiveStringView const& key) const;
    StarException media_failure_(StarException error, String const& path,
                                 String const& frames) const;

    static String const& queue_path_(String const& path) {
        return path;
    }
    static String const& queue_path_(CaseInsensitiveString const& path) {
        return path.string();
    }
    [[nodiscard]] static std::expected<AssetId, StarException>
    prepare_queued_asset_(AssetType type, String const& path);
    template <asset_path_range Range>
    [[nodiscard]] std::expected<void, StarException> queue_batch_(AssetType type,
                                                                  Range const& paths) const {
        List<AssetId> ids;
        if constexpr (std::ranges::sized_range<Range const>)
            ids.reserve(std::ranges::size(paths));
        for (auto const& path : paths) {
            auto id = prepare_queued_asset_(type, queue_path_(path));
            if (!id)
                return std::unexpected(std::move(id.error()));
            ids.push_back(std::move(*id));
        }
        return ids.empty() ? std::expected<void, StarException>{} : publish_queued_assets_(ids);
    }
    [[nodiscard]] std::expected<void, StarException>
    publish_queued_assets_(std::span<AssetId> ids) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    try_asset_(AssetId const& id) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    get_asset_(AssetId const& id, bool persist = false) const;
    [[nodiscard]] std::expected<Json, StarException> json_(AssetPath path, bool persist) const;

    [[nodiscard]] std::expected<void, StarException> worker_main_(std::stop_token stopToken);
    [[nodiscard]] std::expected<void, StarException> stop_workers_();

    // All methods below assume that the asset mutex is locked when calling.

    // Do some processing that might take a long time and should not hold the
    // assets mutex during it. Unlocks for the callback and re-locks before return.
    template <typename Function>
    requires std::invocable<Function&>
    [[nodiscard]] auto unlock_during_(Function&& function) const;

    // Returns the best frames specification for the given image path, if it exists.
    [[nodiscard]] std::expected<std::shared_ptr<FramesSpecification const>, StarException>
    best_frames_specification_(String const& image) const;
    struct FrameFile {
        String path;  // Empty only for a completed catalog miss, never for an I/O or parse error.
        bool shareable = false;
        std::size_t probes = 0;
    };
    struct FrameEntry {
        std::shared_ptr<FramesSpecification const> spec;
        AssetReadScope::Snapshot reads;
    };
    [[nodiscard]] std::expected<FrameFile, StarException>
    find_frame_file_(String const& image) const;
    // A content change invalidates both decoded assets and cached failures.
    void clear_asset_data_cache_() const;
    void clear_frame_catalog_cache_() const;
    [[nodiscard]] std::expected<void, StarException>
    invalidate_frame_file_(String const& path) const;

    [[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException>
    open_(String const& basePath) const;
    struct ReadBytes {
        std::shared_ptr<AssetBlob const> blob;
        ByteArray owned;

        ByteArray const& data() const& {
            return blob ? blob->bytes : owned;
        }
        std::shared_ptr<ByteArray const> share() &&;
    };
    [[nodiscard]] std::expected<ReadBytes, StarException> read_(String const& basePath) const;
    [[nodiscard]] std::expected<std::shared_ptr<Image const>, StarException>
    read_image_(String const& path) const;
    using PatchSources = decltype(AssetFileDescriptor::patchSources);
    [[nodiscard]] std::expected<std::shared_ptr<Image const>, StarException>
    apply_image_patches_(Image const& image, String const& path, PatchSources const& patches) const;

    [[nodiscard]] std::expected<Json, StarException> read_json_(String const& basePath) const;
    [[nodiscard]] std::expected<Json, StarException>
    apply_json_patches_(Json const& input, String const& path, PatchSources const& patches) const;
    [[nodiscard]] std::expected<void, StarException>
    report_patch_rejection_(String const& path, std::shared_ptr<AssetSource> const& source,
                            StarException const& error) const;
    [[nodiscard]] std::expected<void, StarException>
    check_patch_array_(String const& path, std::shared_ptr<AssetSource> const& source,
                       json_patching::Builder& builder, JsonArray const& patchData,
                       Json externalRef) const;

    // Load / post process an asset and log any failure. Returns true if the
    // work was performed (whether successful or not), false if the work is
    // blocking on something.
    [[nodiscard]] std::expected<bool, StarException> do_load_(AssetId const& id) const;
    struct PostTask {
        std::uint64_t epoch;
        std::shared_ptr<AssetData> original;
    };
    struct WorkerTask {
        AssetId id;
        std::optional<PostTask> post;
    };
    void queue_hot_audio_(AssetId const& id, AudioData const& data) const;
    [[nodiscard]] std::optional<WorkerTask> next_worker_task_() const;
    [[nodiscard]] std::expected<bool, StarException>
    publish_post_(AssetId const& id, PostTask task,
                  std::expected<std::shared_ptr<AssetData>, StarException> processed) const;

    [[nodiscard]] std::expected<std::shared_ptr<Image const>, StarException>
    image_(AssetPath const& path, bool tryImage,
           std::optional<std::reference_wrapper<MediaTrace>> receipt) const;

    struct MediaError {
        std::string operation;
        StarException error;
        std::uint64_t number;
    };
    using MediaLog = std::vector<std::variant<MediaError, std::shared_ptr<ExceptionSummary const>>>;
    struct QueueEntry {
        QueuePriority priority = QueuePriority::None;
        std::vector<AssetPath> waiters;
        void join(AssetPath const& first, AssetPath const& path);
    };
    void collect_waiters_(AssetId const& id, MediaTrace const& trace, MediaLog& messages) const;
    [[nodiscard]] std::expected<void, StarException>
    deliver_media_log_(MediaLog const& messages) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    deliver_cached_(AssetId const& id, std::shared_ptr<AssetData> data) const;
    struct AssetFailure;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    deliver_failure_(AssetId const& id, AssetFailure const& failure) const;

    // A successful null result means loading is blocked by another busy asset.
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    load_asset_(AssetId const& id, MediaLog& messages) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    load_dependency_(AssetId const& id, MediaLog& messages, MediaReport& trace,
                     std::optional<std::size_t> group) const;
    void publish_asset_failure_(AssetId const& id, StarException const& error,
                                AssetReadScope::Snapshot reads, MediaTrace trace) const;
    [[nodiscard]] std::uint64_t current_load_epoch_() const;

    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    load_json_(AssetPath const& path) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    load_image_(AssetPath const& path, MediaLog& messages, MediaReport& trace) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    load_audio_(AssetPath const& path) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    load_font_(AssetPath const& path) const;
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    load_bytes_(AssetPath const& path) const;

    // The claimed task owns its readable original; decode without the asset mutex.
    [[nodiscard]] std::expected<std::shared_ptr<AssetData>, StarException>
    post_process_audio_(PostTask const& task) const;

    using Retired = std::vector<std::shared_ptr<AssetData>>;
    WorkingSet& working_set_(AssetType type) const;
    static void move_to_(Tier& tier, Entry entry);
    void admit_(AssetId const& id, std::shared_ptr<AssetData> const& asset, bool expensive) const;
    void freshen_(Entry entry, bool promote) const;
    void detach_(Entry entry) const;
    bool eligible_(Entry entry) const;
    void retire_(Entry entry, Retired& retired) const;
    void retire_image_aliases_(std::unique_lock<std::mutex>& lock, Retired& retired,
                               std::optional<std::chrono::steady_clock::time_point> now) const;
    void trim_(AssetType type, std::unique_lock<std::mutex>& lock, Retired& retired) const;

    Logger& logger_;
    std::optional<FontLibrary> fontLibrary_;

    Settings settings_;

    mutable std::mutex assetsMutex_;
    mutable std::atomic<std::uint64_t> loadEpoch_{0};

    mutable std::condition_variable assetsQueued_;
    mutable OrderedHashMap<AssetId, QueueEntry, AssetIdHash> queue_;
    // Identifies the current cache even to receipts surviving a catalog swap.
    struct MediaEpoch;
    mutable std::shared_ptr<MediaEpoch> mediaEpoch_;
    // Protected by assetsMutex_. One worker claims collection for a drained
    // load burst; in-flight work must not compete with idle full collections.
    mutable bool luaGcPending_ = true;

    mutable std::condition_variable assetsDone_;
    mutable ResourceUsage cacheUsage_;
    // Estimated net growth of queued and in-flight hot decodes, not resident bytes.
    mutable std::uint64_t pendingAudioBytes_ = 0;
    mutable CacheIndex assetsCache_;
    mutable std::array<WorkingSet, std::to_underlying(AssetType::Bytes) + 1> workingSets_;
    mutable Recency references_;
    mutable Recency promotions_;
    struct AssetFailure {
        StarException error;
        AssetReadScope::Snapshot reads;
        MediaTrace mediaTrace;
    };
    mutable HashMap<AssetId, AssetFailure, AssetIdHash> assetErrors_;

    mutable StringMap<FrameFile> frameFilesByImage_;
    mutable StringMap<FrameEntry> framesByFile_;
    mutable StringMap<FrameEntry> patchedFramesByImage_;

    // Lua
    struct PatchContextKey {
        std::reference_wrapper<AssetSource> source;
        String path;

        bool operator==(PatchContextKey const& other) const {
            // Native addresses identify sources; asset contents do not define identity.
            return std::addressof(source.get()) == std::addressof(other.source.get()) &&
                   path == other.path;
        }
    };

    struct PatchContextKeyHash {
        std::size_t operator()(PatchContextKey const& key) const {
            return hash_of(std::addressof(key.source.get()), key.path);
        }
    };

    // Requires luaMutex_; the returned owner survives reentrant cache growth.
    [[nodiscard]] std::expected<std::shared_ptr<LuaContext>, StarException>
    load_patch_context_(std::span<char const> contents, String const& scriptPath,
                        std::shared_ptr<AssetSource> const& source, String const& targetPath,
                        String const& patchPath) const;

    RefPtr<LuaEngine> luaEngine_;
    struct PatchContext {
        std::shared_ptr<LuaContext> context;
        AssetReadScope::Snapshot chunkReads;
    };
    mutable HashMap<PatchContextKey, PatchContext, PatchContextKeyHash> patchContexts_;
    mutable std::recursive_mutex luaMutex_;

    AssetIndexStats indexStats_;
    std::shared_ptr<asset_source_detail::BlobStore> blobs_;
    std::unordered_map<std::shared_ptr<void const>, std::uint64_t> rawBlobs_;
    std::unordered_map<std::shared_ptr<AssetSource>, ContentHash> metadataHashes_;

    // Paths of all used asset sources, in load order.
    StringList assetSources_;
    // Built during initialization; values borrow paths from assetSources_.
    StringMap<std::reference_wrapper<String const>> assetSourcePathsByName_;

    // Maps an asset path to the loaded asset source and vice versa
    BiMap<String, std::shared_ptr<AssetSource>> assetSourcePaths_;
    mutable std::unordered_map<std::shared_ptr<AssetSource>,
                               std::shared_ptr<AssetOrigin::Provider const>>
        originProviders_;

    // Load scripts can mutate patch lists during a nested read. Once published,
    // the index is immutable and readers can borrow the lists directly.
    bool buildingIndex_ = true;
    // Maps the source asset name to the source containing it
    CaseInsensitiveStringMap<AssetFileDescriptor> files_;
    // A patchlist may refer to a separate file rather than an inline selector.
    CaseInsensitiveStringMap<StringList> patchLists_;
    // Maps an extension to the files with that extension
    CaseInsensitiveStringMap<CaseInsensitiveStringSet> filesByExtension_;

    ByteArray digest_;

    // Requests and CV notifications use assetsMutex_; shared by this worker run.
    std::stop_source workerStopSource_{std::nostopstate};
    mutable std::optional<StarException> workerError_;
    List<ThreadFunction<void>> workerThreads_;
};

}  // namespace Star

export module star.assets;

export namespace Star {
using ::Star::Font;
using ::Star::Audio;
using ::Star::Image;
using ::Star::FramesSpecification;
using ::Star::AssetIndexStats;
using ::Star::AssetFingerprint;
using ::Star::AssetOrigin;
using ::Star::AssetReferenceScope;
using ::Star::ContentHash;
using ::Star::asset_path_range;
using ::Star::Assets;
using ::Star::LuaContext;
using ::Star::AssetExceptionTag;
using ::Star::AssetException;
}  // namespace Star
