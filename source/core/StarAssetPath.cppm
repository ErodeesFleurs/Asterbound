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
using ::Star::write_text;
}  // namespace Star
