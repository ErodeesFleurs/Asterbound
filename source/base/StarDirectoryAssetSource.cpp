#ifndef STAR_SYSTEM_FAMILY_WINDOWS
#include <errno.h>
#include <sys/stat.h>
#endif

import std;
import star.list;
import star.format;
import star.json;
import star.io_device;
import star.asset_source;
import star.memory_asset_source;
import star.string;
import star.directory_asset_source;
import star.file;
import star.logging;
import star.byte_array;
import star.sha256;
import star.encode;

namespace Star {
namespace {
// A lexical event is not proof that an aliased file was the only path
// affected. Keep the usual traversal semantics but disable event-only refresh
// for that source (including aliases of metadata and ignored files).
bool unaliased(std::filesystem::path const& path, bool directory) {
#ifndef STAR_SYSTEM_FAMILY_WINDOWS
    struct stat status;
    if (::lstat(path.c_str(), &status) != 0)
        return false;
    return directory ? S_ISDIR(status.st_mode) : S_ISREG(status.st_mode) && status.st_nlink == 1;
#else
    std::error_code error;
    auto status = std::filesystem::symlink_status(path, error);
    if (error || std::filesystem::is_symlink(status))
        return false;
    return directory ? std::filesystem::is_directory(status)
                     : std::filesystem::is_regular_file(status) &&
                           std::filesystem::hard_link_count(path, error) == 1 && !error;
#endif
}

bool canonical_name(std::filesystem::path const& path, String const& expected) {
    std::error_code error;
    auto canonical = std::filesystem::canonical(path, error);
    if (error)
        return false;
    auto name = canonical.generic_u8string();
    return std::ranges::equal(name, expected.utf8(), {}, std::identity{},
                              [](char c) { return static_cast<char8_t>(c); });
}

class ScanDirectoryIdentity {
public:
    explicit ScanDirectoryIdentity(std::filesystem::path path) : path_(std::move(path)) {
#ifndef STAR_SYSTEM_FAMILY_WINDOWS
        struct stat status;
        int result;
        do {
            result = ::stat(path_.c_str(), &status);
        } while (result < 0 && errno == EINTR);
        if (result == 0 && S_ISDIR(status.st_mode))
            identity_.emplace(status.st_dev, status.st_ino);
#endif
    }

    [[nodiscard]] bool equivalent_to(ScanDirectoryIdentity const& ancestor) const {
#ifndef STAR_SYSTEM_FAMILY_WINDOWS
        if (identity_ && ancestor.identity_)
            return *identity_ == *ancestor.identity_;
#endif
        // Preserve the best-effort path comparison when a native identity is unavailable.
        std::error_code error;
        return std::filesystem::equivalent(path_, ancestor.path_, error) && !error;
    }
private:
    std::filesystem::path path_;
#ifndef STAR_SYSTEM_FAMILY_WINDOWS
    std::optional<std::pair<dev_t, ino_t>> identity_;
#endif
};

class DirectoryPathFilter {
public:
    explicit DirectoryPathFilter(StringList const& patterns) : patterns_(patterns) {}

    [[nodiscard]] std::expected<bool, StarException> ignores(String const& assetPath) {
        constexpr std::array<std::string_view, 2> METADATA_PATTERNS{"^/_metadata$",
                                                                    "^/\\.metadata$"};
        auto const& bytes = assetPath.utf8();
        auto count = patterns_.size();
        if (bytes.size() > 1 && (bytes[1] == '_' || bytes[1] == '.'))
            count += METADATA_PATTERNS.size();
        for (std::size_t i = 0; i != count; ++i) {
            if (i == compiled_.size()) {
                // Never compile an unreachable suffix: an earlier match can mask an invalid regex.
                if (i == 0)
                    compiled_.reserve(count);
                auto pattern =
                    i < patterns_.size()
                        ? CompiledRegex::compile(patterns_[i], false)
                        : CompiledRegex::compile(String(METADATA_PATTERNS[i - patterns_.size()]),
                                                 false);
                if (!pattern)
                    return std::unexpected(std::move(pattern.error()));
                compiled_.push_back(std::move(*pattern));
            }
            if (compiled_[i].matches(assetPath, false))
                return true;
        }
        return false;
    }
private:
    StringList const& patterns_;
    std::vector<CompiledRegex> compiled_;
};

// A restart has no journal covering the offline interval. Persist only the
// filter/sort permutation. Its input is the actual enumeration, in order, plus
// the exact rules. No cached name, file stamp or payload is ever installed.
using PathOrder = std::vector<std::uint32_t>;

ContentHash index_key(StringList const& paths, StringList const& patterns) {
    Sha256Hasher hash;
    auto count = [&](std::size_t n) { hash.push(std::bit_cast<std::array<char, sizeof(n)>>(n)); };
    for (auto const& list : {std::cref(patterns), std::cref(paths)}) {
        count(list.get().size());
        for (auto const& name : list.get()) {
            count(name.utf8_size());
            hash.push(name);
        }
    }
    ContentHash key;
    hash.compute(key.bytes);
    return key;
}

ContentHash index_digest(ContentHash const& key, std::span<char const> permutation) {
    Sha256Hasher hash;
    hash.push(key.bytes);
    hash.push(permutation);
    ContentHash digest;
    hash.compute(digest.bytes);
    return digest;
}

std::optional<PathOrder> restore_order(String const& file, StringList const& paths,
                                       ContentHash const& key) {
    if (!File::is_regular_file(file).value_or(false))
        return {};
    auto opened = File::open(file, IOMode::Read);
    if (!opened)
        return {};
    auto length = (*opened)->size();
    constexpr auto HEADER = sizeof(key.bytes);
    if (!length || std::cmp_less(*length, HEADER) ||
        std::cmp_greater(*length, HEADER + paths.size() * sizeof(std::uint32_t)))
        return {};
    auto bytes = (*opened)->read_bytes(static_cast<std::size_t>(*length));
    if (!bytes || bytes->size() != static_cast<std::size_t>(*length))
        return {};
    auto permutation = bytes->span().subspan(HEADER);
    if (permutation.size() % sizeof(std::uint32_t) ||
        !std::ranges::equal(index_digest(key, permutation).bytes, bytes->span().first(HEADER)))
        return {};
    PathOrder order(permutation.size() / sizeof(std::uint32_t));
    if (!order.empty())
        std::memcpy(order.data(), permutation.data(), permutation.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (order[i] >= paths.size() || (i && !(paths[order[i - 1]] < paths[order[i]])))
            return {};
    }
    return order;
}

void store_order(String const& directory, String const& file, PathOrder const& order,
                 ContentHash const& key) {
    if (!File::is_directory(directory).value_or(false) && !File::create_directory(directory))
        return;
    ByteArray bytes;
    auto length = order.size() * sizeof(std::uint32_t);
    bytes.resize(sizeof(key.bytes) + length);
    auto permutation = bytes.span().subspan(sizeof(key.bytes));
    if (length)
        std::memcpy(permutation.data(), order.data(), length);
    std::ranges::copy(index_digest(key, permutation).bytes, bytes.begin());
    // This cache is optional, including on a read-only or shared installation.
    (void)File::overwrite_file_with_rename(bytes, file);
}
}  // namespace

DirectoryAssetSource::DirectoryAssetSource(ConstructionKey, String baseDirectory)
    : baseDirectory_(std::move(baseDirectory)) {}

std::expected<std::shared_ptr<DirectoryAssetSource>, StarException>
DirectoryAssetSource::create(Logger& logger, String baseDirectory,
                             StringList const& ignorePatterns) {
    return scan_source_(logger, std::move(baseDirectory), std::cref(ignorePatterns));
}

std::expected<std::shared_ptr<DirectoryAssetSource>, StarException>
DirectoryAssetSource::scan_source_(
    Logger& logger, String baseDirectory,
    std::optional<std::reference_wrapper<StringList const>> ignorePatterns, bool watchable) {
    auto source =
        std::make_shared<DirectoryAssetSource>(ConstructionKey{}, std::move(baseDirectory));
    if (watchable) {
        auto root = absolute_asset_path(source->baseDirectory_);
        auto native = File::filesystem_path(source->baseDirectory_);
        if (root && native && canonical_name(*native, *root))
            source->watchRoot_ = std::move(*root);
    }
    // Load metadata from either /_metadata or /.metadata, in that order.
    for (auto fileName : std::array<std::string_view, 2>{"/_metadata", "/.metadata"}) {
        auto metadataFile = source->to_filesystem(String(fileName));
        if (!metadataFile)
            return std::unexpected(std::move(metadataFile.error()));
        auto exists = File::is_regular_file(*metadataFile);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (*exists) {
            auto contents = File::read_file_string(*metadataFile);
            if (!contents)
                return std::unexpected(std::move(contents.error()));
            auto parsed = Json::parse_json(*contents);
            if (!parsed)
                return std::unexpected(
                    AssetSourceException(Star::
                                             format("Could not load metadata file '{}' from assets",
                                                    *metadataFile),
                                         parsed.error()));
            auto metadata = parsed->as<JsonObject>();
            if (!metadata)
                return std::unexpected(
                    AssetSourceException(Star::
                                             format("Could not load metadata file '{}' from assets",
                                                    *metadataFile),
                                         metadata.error()));
            if (watchable)
                source->metadataHash_ = ContentHash::of(std::span<char const>(contents->utf8()));
            source->usesDotMetadata_ = fileName == "/.metadata";
            source->metadata_ = std::move(*metadata);
            break;
        }
    }
    auto scanned = source->scan_(logger, ignorePatterns);
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    if (ignorePatterns)
        source->assetPaths_.sort();
    return source;
}

JsonObject const& DirectoryAssetSource::metadata() const& {
    return metadata_;
}
std::size_t DirectoryAssetSource::size() const {
    return assetPaths_.size();
}
StringList DirectoryAssetSource::asset_paths() const {
    return assetPaths_;
}
std::span<String const> DirectoryAssetSource::path_view() const& {
    return {assetPaths_.data(), assetPaths_.size()};
}

std::expected<void, StarException>
DirectoryAssetSource::visit_paths_(PathVisitor const& visit) const {
    for (auto const& path : assetPaths_)
        if (auto visited = visit(path); !visited)
            return visited;
    return {};
}

bool DirectoryAssetSource::contains(String const& path) const {
    return std::binary_search(assetPaths_.begin(), assetPaths_.end(), path);
}

std::expected<StreamOffset, StarException> DirectoryAssetSource::file_size(String const& path) {
    if (frozen_)
        return frozen_->file_size(path);
    if (!contains(path))
        return std::unexpected(
            AssetSourceException::
                format("Requested file '{}' does not exist in the directory assets", path));
    auto filesystem = to_filesystem(path);
    if (!filesystem)
        return std::unexpected(std::move(filesystem.error()));
    return File::file_size(*filesystem);
}

std::optional<String> DirectoryAssetSource::missing_file_path(String const& path) const {
    if (frozen_)
        return {};
    auto filesystem = to_filesystem(path);
    if (!filesystem)
        return {};
    auto native = File::filesystem_path(*filesystem);
    if (!native)
        return {};
    std::error_code error;
    auto status = std::filesystem::symlink_status(*native, error);
    if (status.type() == std::filesystem::file_type::not_found &&
        (!error || error == std::errc::no_such_file_or_directory))
        return std::move(*filesystem);
    return {};
}

std::expected<std::unique_ptr<IODevice>, StarException>
DirectoryAssetSource::open(String const& path) {
    auto filesystem = to_filesystem(path);
    if (!filesystem)
        return std::unexpected(std::move(filesystem.error()));
    if (frozen_)
        return frozen_->open_named_(path, *filesystem);
    return File::open(*filesystem, IOMode::Read);
}

std::expected<ByteArray, StarException> DirectoryAssetSource::read(String const& path) {
    return frozen_ ? frozen_->read(path) : read_disk_(path);
}

std::expected<std::shared_ptr<AssetBlob const>, StarException>
DirectoryAssetSource::capture_(String const& path, asset_source_detail::BlobStore& store,
                               AssetIndexStats& stats) const {
    auto bytes = read_disk_(path);
    if (!bytes)
        return std::unexpected(
            std::move(bytes.error())
                .with_context(
                    Star::format("Freezing asset '{}' in directory '{}'", path, baseDirectory_)));
    ++stats.filesRead;
    stats.bytesRead += bytes->size();
    return store.intern(std::move(*bytes));
}

std::expected<void, StarException>
DirectoryAssetSource::freeze_(asset_source_detail::BlobStore& store, AssetIndexStats& stats) {
    frozen_.emplace(baseDirectory_);
    frozen_->files_.reserve(assetPaths_.size());
    for (auto const& path : assetPaths_) {
        auto blob = capture_(path, store, stats);
        if (!blob)
            return std::unexpected(std::move(blob.error()));
        frozen_->files_.try_emplace(path, std::move(*blob));
    }
    return {};
}

bool DirectoryAssetSource::same_snapshot_(DirectoryAssetSource const& other) const {
    return watchRoot_ == other.watchRoot_ && usesDotMetadata_ == other.usesDotMetadata_ &&
           metadataHash_ == other.metadataHash_ && metadata_ == other.metadata_ &&
           frozen_->files_ == other.frozen_->files_;
}

// Called only with complete physical coverage, identical filtering and
// untouched metadata. A null result requests the ordinary discovery walk.
std::expected<std::shared_ptr<DirectoryAssetSource>, StarException>
DirectoryAssetSource::refresh_(std::shared_ptr<DirectoryAssetSource> const& previous,
                               StringList const& changes, StringList const& ignorePatterns,
                               asset_source_detail::BlobStore& store, AssetIndexStats& stats) {
    DirectoryPathFilter filter(ignorePatterns);
    std::shared_ptr<DirectoryAssetSource> next;
    bool membership = false;
    for (auto const& path : changes) {
        auto filesystem = previous->to_filesystem(path);
        if (!filesystem)
            return std::unexpected(std::move(filesystem.error()));
        auto native = File::filesystem_path(*filesystem);
        if (!native)
            return std::unexpected(std::move(native.error()));
        std::error_code error;
        auto status = std::filesystem::symlink_status(*native, error);
        bool removed = status.type() == std::filesystem::file_type::not_found &&
                       (!error || error == std::errc::no_such_file_or_directory);
        auto original = previous->blob(path);
        if (removed) {
            if (!original) {
                // A removed directory can stand for a whole subtree.
                auto prefix = path + "/";
                auto const& paths = previous->assetPaths_;
                auto child = std::lower_bound(paths.begin(), paths.end(), prefix);
                if (child != paths.end() && child->utf8().starts_with(prefix.utf8()))
                    return std::shared_ptr<DirectoryAssetSource>{};
                continue;
            }
        } else if (error || !unaliased(*native, false) ||
                   !canonical_name(*native, previous->watchRoot_ + path)) {
            return std::shared_ptr<DirectoryAssetSource>{};
        }

        std::shared_ptr<AssetBlob const> replacement;
        if (!removed) {
            if (!original) {
                auto ignored = filter.ignores(path);
                if (!ignored)
                    return std::unexpected(std::move(ignored.error()));
                if (*ignored)
                    continue;
            }
            auto captured = previous->capture_(path, store, stats);
            if (!captured)
                return std::unexpected(std::move(captured.error()));
            replacement = std::move(*captured);
            if (replacement == original)
                continue;
        }

        // A write of identical bytes, or an ignored event, never clones an
        // index. Only the first real change forks the immutable entry table.
        if (!next) {
            next =
                std::make_shared<DirectoryAssetSource>(ConstructionKey{}, previous->baseDirectory_);
            next->watchRoot_ = previous->watchRoot_;
            next->usesDotMetadata_ = previous->usesDotMetadata_;
            next->metadataHash_ = previous->metadataHash_;
            next->metadata_ = previous->metadata_;
            next->frozen_ = previous->frozen_;
        }
        membership |= removed || !original;
        if (removed)
            next->frozen_->erase(path);
        else
            next->frozen_->files_[path] = std::move(replacement);
    }
    if (!next)
        return previous;
    if (membership) {
        next->assetPaths_ = next->frozen_->asset_paths();
        next->assetPaths_.sort();
    } else {
        next->assetPaths_ = previous->assetPaths_;
    }
    return next;
}

std::expected<ByteArray, StarException> DirectoryAssetSource::read_disk_(String const& path) const {
    auto filesystem = to_filesystem(path);
    if (!filesystem)
        return std::unexpected(std::move(filesystem.error()));
    if (frozen_) {
        // Opening a FIFO during eager capture could block discovery forever.
        auto regular = File::is_regular_file(*filesystem);
        if (!regular)
            return std::unexpected(std::move(regular.error()));
        if (!*regular)
            return std::unexpected(IOException::format("Not a regular file: '{}'", *filesystem));
    }
    File file(std::move(*filesystem));
    auto opened = file.open(IOMode::Read);
    if (!opened)
        return std::unexpected(std::move(opened.error()));
    std::optional<File::Revision> initial;
    if (frozen_) {
        auto revision = file.revision();
        if (!revision)
            return std::unexpected(std::move(revision.error()));
        initial = *revision;
    }
    auto size = initial ? std::expected<StreamOffset, StarException>(initial->size) : file.size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (*size < 0 || std::cmp_greater(*size, ByteArray::max_size()))
        return std::unexpected(
            AssetSourceException::format("Requested file '{}' is too large to read", path));
    auto bytes = file.read_bytes(static_cast<std::size_t>(*size));
    if (bytes && initial) {
        auto revision = file.revision();
        if (!revision)
            return std::unexpected(std::move(revision.error()));
        if (*revision != *initial)
            return std::unexpected(
                AssetSourceException::format("File '{}' changed while freezing", file.file_name()));
    }
    return bytes;
}

std::expected<String, StarException> DirectoryAssetSource::to_filesystem(String const& path) const {
    auto absolute = path.starts_with("/");
    if (!absolute)
        return std::unexpected(std::move(absolute.error()));
    if (!*absolute)
        return std::unexpected(
            AssetSourceException::
                format("Asset path '{}' must be absolute in DirectoryAssetSource::to_filesystem",
                       path));
    auto relative = path.substr(1);
    if (!relative)
        return std::unexpected(std::move(relative.error()));
    return File::relative_to(baseDirectory_, File::convert_dir_separators(*relative));
}

std::expected<void, StarException> DirectoryAssetSource::set_metadata(JsonObject metadata) {
    if (frozen_)
        return std::unexpected(AssetSourceException("Cannot edit frozen asset source metadata"));
    if (metadata.empty() && metadata_.empty())
        return {};
    auto printed = Json(metadata).print_json(2, true);
    if (!printed)
        return std::unexpected(std::move(printed.error()));
    bool needsWrite = true;
    if (metadata == metadata_) {
        auto previous = Json(metadata_).print_json(2, true);
        if (!previous)
            return std::unexpected(std::move(previous.error()));
        needsWrite = *previous != *printed;
    }
    if (needsWrite) {
        auto filesystem =
            to_filesystem(usesDotMetadata_ ? String("/.metadata") : String("/_metadata"));
        if (!filesystem)
            return std::unexpected(std::move(filesystem.error()));
        if (metadata.empty()) {
            auto removed = File::remove(*filesystem);
            if (!removed)
                return std::unexpected(std::move(removed.error()));
        } else {
            auto written = File::write_file(*printed, *filesystem);
            if (!written)
                return std::unexpected(std::move(written.error()));
        }
    }
    metadata_ = std::move(metadata);
    return {};
}

std::expected<void, StarException>
DirectoryAssetSource::finish_paths_(StringList const& ignorePatterns, String const& cache,
                                    AssetIndexStats& stats) {
    DirectoryPathFilter filter(ignorePatterns);
    if (!cache.empty() && !watchRoot_.empty() && assetPaths_.size() >= 64 &&
        std::in_range<std::uint32_t>(assetPaths_.size())) {
        auto file = File::relative_to(cache, hex_encode(sha256(watchRoot_)) + ".idx");
        auto key = index_key(assetPaths_, ignorePatterns);
        auto order = restore_order(file, assetPaths_, key);
        if (order) {
            ++stats.restoredIndexes;
        } else {
            order.emplace().reserve(assetPaths_.size());
            for (std::uint32_t i = 0; i < assetPaths_.size(); ++i) {
                auto ignored = filter.ignores(assetPaths_[i]);
                if (!ignored)
                    return std::unexpected(std::move(ignored.error()));
                if (!*ignored)
                    order->push_back(i);
            }
            std::ranges::sort(*order,
                              [&](auto a, auto b) { return assetPaths_[a] < assetPaths_[b]; });
            store_order(cache, file, *order, key);
        }
        StringList sorted;
        sorted.reserve(order->size());
        for (auto i : *order)
            sorted.push_back(std::move(assetPaths_[i]));
        assetPaths_ = std::move(sorted);
        return {};
    }
    auto destination = assetPaths_.begin();
    // Preserve filesystem visitation order until after applying the regexes,
    // just as when filtering during a direct scan.
    for (auto path = assetPaths_.begin(); path != assetPaths_.end(); ++path) {
        auto ignored = filter.ignores(*path);
        if (!ignored)
            return std::unexpected(std::move(ignored.error()));
        if (!*ignored) {
            if (destination != path)
                *destination = std::move(*path);
            ++destination;
        }
    }
    assetPaths_.erase(destination, assetPaths_.end());
    assetPaths_.sort();
    return {};
}

std::expected<void, StarException> DirectoryAssetSource::scan_(
    Logger& logger, std::optional<std::reference_wrapper<StringList const>> ignorePatterns) {
    auto root = to_filesystem("/");
    if (!root)
        return std::unexpected(std::move(root.error()));
    auto nativeRoot = File::filesystem_path(*root);
    if (!nativeRoot)
        return std::unexpected(std::move(nativeRoot.error()));
    std::vector<ScanDirectoryIdentity> ancestors;

    std::optional<DirectoryPathFilter> filter;
    if (ignorePatterns)
        filter.emplace(ignorePatterns->get());

    auto scanDirectory =
        [&](this auto const& recurse, String const& assetDirectory,
            String const& filesystemDirectory) -> std::expected<void, StarException> {
        ++scannedDirectories_;
        auto entries = File::directory_entries(filesystemDirectory);
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, isDirectory] : *entries) {
            String assetPath = assetDirectory + name;
            if (!watchRoot_.empty()) {
                auto physical = File::filesystem_path(File::relative_to(filesystemDirectory, name));
                if (!physical || name.utf8().find_first_of("\\:") != std::string::npos ||
                    !unaliased(*physical, isDirectory))
                    watchRoot_.clear();
            }
            if (isDirectory) {
                String filesystem;
                auto const& bytes = name.utf8();
                auto const& parent = filesystemDirectory.utf8();
                if (assetDirectory != "/" && !parent.ends_with('/') && !parent.ends_with('\\') &&
                    !parent.ends_with('.') && bytes.find_first_of("\\:") == std::string::npos) {
                    auto valid = name.size();
                    if (!valid)
                        return std::unexpected(std::move(valid.error()));
                    filesystem = File::relative_to(filesystemDirectory, name);
                } else {
                    auto fallback = to_filesystem(assetPath);
                    if (!fallback)
                        return std::unexpected(std::move(fallback.error()));
                    filesystem = std::move(*fallback);
                }
                auto native = File::filesystem_path(filesystem);
                if (!native)
                    return std::unexpected(std::move(native.error()));
                if (ancestors.empty())
                    ancestors.emplace_back(std::move(*nativeRoot));
                ScanDirectoryIdentity directory(std::move(*native));
                // Check only this recursion chain: a sibling alias is a distinct lexical asset path.
                if (std::ranges::any_of(ancestors, [&](auto const& ancestor) {
                        return directory.equivalent_to(ancestor);
                    })) {
                    auto warned = logger.warn("DirectoryAssetSource: '{}' resolves to one of its "
                                              "own parent directories, not scanning it",
                                              assetPath);
                    if (!warned)
                        return std::unexpected(std::move(warned.error()));
                    continue;
                }
                ancestors.push_back(std::move(directory));
                assetPath += "/";
                auto scanned = recurse(assetPath, filesystem);
                ancestors.pop_back();
                if (!scanned)
                    return scanned;
            } else {
                if (filter) {
                    auto ignored = filter->ignores(assetPath);
                    if (!ignored)
                        return std::unexpected(std::move(ignored.error()));
                    if (*ignored)
                        continue;
                }
                assetPaths_.push_back(std::move(assetPath));
            }
        }
        return {};
    };
    return scanDirectory("/", *root);
}
}  // namespace Star
