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

namespace Star {
namespace {
std::expected<std::filesystem::path, StarException> native_path(String const& path) {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    auto native = path.to_wstring();
    if (!native)
        return std::unexpected(std::move(native.error()));
    return std::filesystem::path(std::move(*native));
#else
    return std::filesystem::path(path.utf8());
#endif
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
    std::optional<std::reference_wrapper<StringList const>> ignorePatterns) {
    auto source =
        std::make_shared<DirectoryAssetSource>(ConstructionKey{}, std::move(baseDirectory));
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
            auto metadata = parsed->to_object();
            if (!metadata)
                return std::unexpected(
                    AssetSourceException(Star::
                                             format("Could not load metadata file '{}' from assets",
                                                    *metadataFile),
                                         metadata.error()));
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
    auto native = native_path(*filesystem);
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

std::expected<void, StarException> DirectoryAssetSource::freeze_() {
    frozen_.emplace(baseDirectory_);
    frozen_->files_.reserve(assetPaths_.size());
    for (auto const& path : assetPaths_) {
        auto bytes = read_disk_(path);
        if (!bytes)
            return std::unexpected(
                std::move(bytes.error())
                    .with_context(Star::format("Freezing asset '{}' in directory '{}'", path,
                                               baseDirectory_)));
        frozen_->set(path, std::move(*bytes));
    }
    return {};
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
DirectoryAssetSource::finish_paths_(StringList const& ignorePatterns) {
    DirectoryPathFilter filter(ignorePatterns);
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
    auto nativeRoot = native_path(*root);
    if (!nativeRoot)
        return std::unexpected(std::move(nativeRoot.error()));
    std::vector<ScanDirectoryIdentity> ancestors;

    std::optional<DirectoryPathFilter> filter;
    if (ignorePatterns)
        filter.emplace(ignorePatterns->get());

    auto scanDirectory =
        [&](this auto const& recurse, String const& assetDirectory,
            String const& filesystemDirectory) -> std::expected<void, StarException> {
        auto entries = File::directory_entries(filesystemDirectory);
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, isDirectory] : *entries) {
            String assetPath = assetDirectory + name;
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
                auto native = native_path(filesystem);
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
