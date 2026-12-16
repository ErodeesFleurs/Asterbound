module;
import std;
import star.asset_path;
import star.set;
import star.string;

namespace Star {

// A catalog owns its observations, not an Assets generation or its decoded data.
// A scan depends on membership, even when the original result was empty.
struct AssetReads {
    StringSet paths;
    bool sources = false;
    // A successful lookup can still depend on mutable patch state or be a
    // substitute for a failed decode. Neither may satisfy a new generation.
    bool generationLocal = false;

    // Both selection and replay walk the same ordered stem/default candidates.
    // The returned view is valid until the next call.
    class FrameSearch {
    public:
        explicit FrameSearch(String const& image) {
            auto bytes = std::string_view(image.utf8());
            auto slash = bytes.rfind('/');
            if (slash == std::string_view::npos)
                return;
            directory_ = bytes.substr(0, slash + 1);
            auto filename = bytes.substr(slash + 1);
            stem_ = filename.substr(0, filename.rfind('.'));
            candidate_.reserve(directory_.size() + std::max(stem_.size(), FALLBACK.size()) +
                               EXTENSION.size());
        }
        std::string_view next() {
            if (directory_.empty())
                return {};
            candidate_.assign(directory_).append(fallback_ ? FALLBACK : stem_).append(EXTENSION);
            if (!fallback_ && stem_ != FALLBACK) {
                fallback_ = true;
            } else {
                fallback_ = false;
                directory_.remove_suffix(1);
                auto parent = directory_.rfind('/');
                directory_ = parent == std::string_view::npos ? std::string_view{}
                                                              : directory_.substr(0, parent + 1);
            }
            return candidate_;
        }
    private:
        static constexpr std::string_view FALLBACK = "default", EXTENSION = ".frames";
        std::string_view directory_, stem_;
        std::string candidate_;
        bool fallback_ = false;
    };

    // Decoder snapshots defer the frame probes that ordinary catalog scopes
    // materialize into paths. Check them without allocating a set per image.
    [[nodiscard]] bool matches_frames(auto const& changed) const {
        for (auto const& frame : frames_) {
            FrameSearch search(frame.image);
            for (std::size_t i = 0; i < frame.probes; ++i)
                if (changed(search.next()))
                    return true;
        }
        return false;
    }

    [[nodiscard]] bool matches_scan(String const& path) const {
        auto equalByte = [](unsigned char a, unsigned char b) {
            return String::char_equal(a, b, String::CaseInsensitive);
        };
        auto bytes = std::string_view(path.utf8());
        for (auto const& scan : scans_) {
            auto prefix = std::string_view(scan.prefix.utf8());
            if (!std::ranges::equal(bytes.substr(0, prefix.size()), prefix, equalByte))
                continue;
            auto suffix = std::string_view(scan.suffix.utf8());
            if (scan.extension) {
                if (suffix.starts_with('.'))
                    suffix.remove_prefix(1);
                if (std::ranges::equal(AssetPath::extension(path).utf8(), suffix, equalByte))
                    return true;
            } else if (bytes.size() >= suffix.size() &&
                       std::ranges::equal(bytes.substr(bytes.size() - suffix.size()), suffix,
                                          equalByte)) {
                return true;
            }
        }
        return false;
    }
private:
    friend class AssetReadScope;
    struct Scan {
        String prefix;
        String suffix;
        bool extension;
    };
    std::vector<Scan> scans_;
    // Most prefetched images never become catalog inputs. Keep a probe count
    // instead of interning two missing paths for every directory in the tree.
    struct FrameQuery {
        String image;
        std::size_t probes;
    };
    std::vector<FrameQuery> frames_;

    void add_frames_(String const& image, std::size_t probes, bool defer) {
        if (defer) {
            frames_.push_back({image, probes});
        } else {
            FrameSearch search(image);
            for (std::size_t i = 0; i < probes; ++i)
                paths.emplace(search.next());
        }
    }

    void add_scan_(String const& prefix, String const& suffix, bool extension) {
        if (std::ranges::none_of(scans_, [&](Scan const& scan) {
                return scan.prefix == prefix && scan.suffix == suffix &&
                       scan.extension == extension;
            }))
            scans_.push_back({prefix, suffix, extension});
    }

    void merge_(AssetReads const& reads, bool defer) {
        if (this == std::addressof(reads))
            return;
        sources |= reads.sources;
        generationLocal |= reads.generationLocal;
        for (auto const& path : reads.paths)
            paths.insert(path);
        for (auto const& scan : reads.scans_)
            add_scan_(scan.prefix, scan.suffix, scan.extension);
        for (auto const& frame : reads.frames_)
            add_frames_(frame.image, frame.probes, defer);
    }
public:
    void merge(AssetReads const& reads) {
        merge_(reads, false);
    }
};

// Nested scopes are isolated. In particular, a speculative decode may yield to
// another worker or lose its epoch: only replay the published result on use.
class AssetReadScope {
public:
    using Snapshot = std::shared_ptr<AssetReads const>;

    explicit AssetReadScope(AssetReads& out) noexcept : out_(out), previous_(gCurrent) {
        gCurrent.emplace(*this);
    }
    // Cache keys already contain the base path. Retain only additional inputs.
    AssetReadScope(AssetReads& out, std::string_view basePath) noexcept : AssetReadScope(out) {
        basePath_ = basePath;
    }
    AssetReadScope(AssetReadScope const&) = delete;
    AssetReadScope& operator=(AssetReadScope const&) = delete;
    ~AssetReadScope() {
        gCurrent = previous_;
    }

    [[nodiscard]] static bool active() noexcept {
        return gCurrent.has_value();
    }
    static void record(String const& path) {
        if (!gCurrent || AssetPath::is_embedded(path))
            return;
        auto& scope = gCurrent->get();
        auto bytes = std::string_view(path.utf8());
        auto separator = bytes.find_first_of(":?");
        if (scope.basePath_ == bytes.substr(0, separator))
            return;
        if (separator == std::string_view::npos)
            scope.out_.paths.insert(path);
        else
            scope.out_.paths.insert(String(bytes.substr(0, separator)));
    }
    static void record_generation_local() noexcept {
        if (gCurrent)
            gCurrent->get().out_.generationLocal = true;
    }
    static void record_sources() noexcept {
        if (gCurrent)
            gCurrent->get().out_.sources = true;
    }
    static void record_scan(String const& prefix, String const& suffix, bool extension) {
        if (gCurrent)
            gCurrent->get().out_.add_scan_(prefix, suffix, extension);
    }
    static void record_frames(String const& image, std::size_t probes) {
        if (gCurrent && probes) {
            auto& scope = gCurrent->get();
            scope.out_.add_frames_(image, probes, scope.basePath_.has_value());
        }
    }
    static void replay(Snapshot const& reads) {
        if (!gCurrent || !reads)
            return;
        auto& scope = gCurrent->get();
        // Selectors, aliases and most image directives reuse a single closure.
        if (scope.basePath_ && !scope.inherited_)
            scope.inherited_ = reads;
        else if (scope.inherited_ != reads)
            scope.out_.merge_(*reads, scope.basePath_.has_value());
    }
    [[nodiscard]] Snapshot finish() {
        if (!out_.generationLocal && !out_.sources && out_.paths.empty() && out_.scans_.empty() &&
            out_.frames_.empty())
            return std::move(inherited_);
        if (inherited_)
            out_.merge_(*inherited_, true);
        return std::make_shared<AssetReads const>(std::move(out_));
    }
private:
    using Link = std::optional<std::reference_wrapper<AssetReadScope>>;
    static inline constinit thread_local Link gCurrent;
    AssetReads& out_;
    Link const previous_;
    std::optional<std::string_view> basePath_;
    Snapshot inherited_;
};

}  // namespace Star

export module star.asset_dependencies;

export namespace Star {
using ::Star::AssetReads;
using ::Star::AssetReadScope;
}  // namespace Star
