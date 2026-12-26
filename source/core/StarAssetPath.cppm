module;
import std;
import star.format;
import star.string;
import star.text_formatter;
import star.hash;

import star.data_stream;
import star.directives;

namespace Star {

struct AssetOrigin;

// Entity and layer labels come from static enum tables. Dynamic identifiers
// must survive equipment changes and despawn without retaining the owner.
struct AssetRenderPart {
    std::string name, slot, item;
};
using AssetRenderPartPtr = std::shared_ptr<AssetRenderPart const>;
AssetRenderPartPtr asset_render_part(std::string_view name, std::string_view slot = {},
                                     std::string_view item = {});

struct AssetRenderContext {
    AssetRenderPartPtr part;
    std::string_view type;
    std::int32_t id = 0;
    std::optional<bool> master;
    std::optional<std::uint32_t> layer;
    std::string_view layerName;

    // The submitting entity supersedes a cached owner, but not the part
    // selected while composing the sprite.
    void submit(AssetRenderContext const& source) noexcept {
        if (!part)
            part = source.part;
        type = source.type;
        id = source.id;
        master = source.master;
        layer = source.layer;
        layerName = source.layerName;
    }
};

class AssetRenderScope {
public:
    explicit AssetRenderScope(AssetRenderContext context) noexcept
        : previous_(std::exchange(storage_(), std::move(context))) {}
    explicit AssetRenderScope(AssetRenderPartPtr part) noexcept {
        auto& context = storage_();
        previous_ = context;
        context.part = std::move(part);
    }
    AssetRenderScope(AssetRenderScope const&) = delete;
    AssetRenderScope& operator=(AssetRenderScope const&) = delete;
    ~AssetRenderScope() {
        storage_() = std::move(previous_);
    }
    static AssetRenderContext const& current() noexcept {
        return storage_();
    }
    static void capture(AssetRenderContext& target) noexcept {
        if (!target.type.empty())
            return;
        auto const& context = current();
        if (!context.type.empty() || context.part)
            target.submit(context);
    }
private:
    static AssetRenderContext& storage_() noexcept;
    AssetRenderContext previous_;
};

// Asset paths use byte delimiters, not platform filesystem separators.
// Only '/' separates directories; Assets validates source containment.
// Source indexing may ignore case; locator equality/hash preserve exact bytes.
//
// In addition to the path portion of the asset path, some asset types may also
// have a sub-path, which is always separated from the path portion of the asset
// by ':'.  There can be at most 1 sub-path component.
//
// Image paths may also have a directives portion of the full asset path, which
// must come after the path and optional sub-path component. The directives
// portion starts with '?'; empty directive entries are omitted when joined.
struct AssetPath {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, AssetPath& path);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, AssetPath const& path);
    friend void write_text(TextBuffer& buffer, AssetPath const& rhs);
    friend struct ValueHash<AssetPath>;
    static AssetPath split(String const& path);
    static String join(AssetPath const& path);
    // Embedded payloads are byte-sensitive, not filesystem assets.
    static bool is_embedded(String const& path);
    static bool is_remote(String const& path);

    // Modify sub-paths while preserving normalized directive entries.
    static String set_sub_path(String const& joinedPath, String const& subPath);
    static String remove_sub_path(String const& joinedPath);

    // Get or modify directives directly on a joined path string.
    static String get_directives(String const& joinedPath);
    static String add_directives(String const& joinedPath, String const& directives);
    static String remove_directives(String const& joinedPath);

    // The base directory name for any given path, including the trailing '/'.
    // Ignores sub-path and directives.
    static String directory(String const& path);

    // The file part of any given path, ignoring sub-path and directives.  Path
    // must be a file not a directory.
    static String filename(String const& path);

    // The file extension of a given file path, ignoring directives and
    // sub-paths.
    static String extension(String const& path);

    // Resolves givenPath relative to the directory of sourcePath.
    // sourcePath is an absolute file or directory; its sub-path and
    // directives are ignored. Absolute givenPath values are returned unchanged.
    // Relative values are appended to the source directory without filesystem
    // normalization.
    static String relative_to(String const& sourcePath, String const& givenPath);

    AssetPath() = default;
    AssetPath(AssetPath const&) = default;
    AssetPath& operator=(AssetPath const&) = default;
    AssetPath(AssetPath&& path) noexcept;
    AssetPath& operator=(AssetPath&& path) noexcept;
    AssetPath(std::string_view path);
    template <std::size_t size>
    requires(size > 0)
    AssetPath(char const (&path)[size]) : AssetPath(std::string_view(path, size - 1)) {}
    AssetPath(String const& path);
    AssetPath(String&& basePath, std::optional<String>&& subPath,
              DirectivesGroup&& directives) noexcept;
    AssetPath(String const& basePath, std::optional<String> const& subPath,
              DirectivesGroup const& directives);
    String basePath;
    std::optional<String> subPath;
    DirectivesGroup directives;
    // Local request context only. Never part of locator equality, hash or wire bytes.
    std::shared_ptr<AssetOrigin const> referrer;
    AssetRenderContext render;
    ImageScriptSource script;

    bool operator==(AssetPath const& rhs) const;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, AssetPath& path);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, AssetPath const& path);

void write_text(TextBuffer& buffer, AssetPath const& rhs);

template <>
struct ValueHash<AssetPath> {
    std::size_t operator()(AssetPath const& s) const;
};

}  // namespace Star

export module star.asset_path;

export namespace Star {
template <>
struct ValueHash<AssetPath>;
}

export template <>
struct std::formatter<Star::AssetPath> : Star::TextFormatter {};

export namespace Star {
using ::Star::AssetPath;
using ::Star::AssetRenderContext;
using ::Star::AssetRenderPart;
using ::Star::AssetRenderPartPtr;
using ::Star::asset_render_part;
using ::Star::AssetRenderScope;
using ::Star::write_text;
}  // namespace Star
