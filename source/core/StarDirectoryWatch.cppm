module;
import std;
import star.file;
import star.format;
import star.list;
import star.string;

export module star.directory_watch;

export namespace Star {

struct DirectoryChanges {
    // Absolute UTF-8 filesystem names with '/' separators, once per batch.
    StringList files;
    bool rescan = false;
};

class DirectoryWatch {
public:
    // Non-native implementations poll the tree and should only run on request.
    [[nodiscard]] static bool native_notifications() noexcept;
    // Watch directory trees and individual regular files. A file subscription
    // watches its name in its parent, so replacement does not detach the watch.
    // Establish coverage before scanning the initial contents of the roots.
    [[nodiscard]] static std::expected<std::unique_ptr<DirectoryWatch>, StarException>
    create(StringList const& directories);

    virtual ~DirectoryWatch() = default;
    DirectoryWatch(DirectoryWatch const&) = delete;
    DirectoryWatch& operator=(DirectoryWatch const&) = delete;

    // Serial calls may come from different threads. Never wait for an event.
    // On loss of coverage, install a new watch before doing a full rescan.
    [[nodiscard]] std::expected<DirectoryChanges, StarException> collect() {
        DirectoryChanges result;
        if (stale_ || !drain_(result.files)) {
            stale_ = true;
            return DirectoryChanges{.files = {}, .rescan = true};
        }
        auto& files = result.files;
        if (files.size() > 1) {
            files.sort();
            files.erase(std::unique(files.begin(), files.end()), files.end());
        }
        return result;
    }
protected:
    DirectoryWatch() = default;
private:
    virtual bool drain_(StringList& files) = 0;
    bool stale_ = false;
};

}  // namespace Star

namespace Star::directory_watch {

using Path = std::filesystem::path;
using Names = std::set<Path::string_type, std::less<>>;
// An empty filter means recursive coverage of the entire directory.
using Roots = std::map<Path, Names>;

// Native checks reject links (including junctions), not just broken links.
std::expected<bool, StarException> is_directory(Path const& path);
std::expected<std::unique_ptr<DirectoryWatch>, StarException> subscribe(Roots roots);

template <typename Visitor>
std::expected<void, StarException> visit_entries(Path const& root, Names const& filter,
                                                 Visitor&& visit) {
    if (!filter.empty()) {
        for (auto const& name : filter) {
            if (auto visited = visit(root / name); !visited)
                return visited;
        }
        return {};
    }

    std::error_code error;
    std::filesystem::recursive_directory_iterator entry(root, error), end;
    while (!error && entry != end) {
        // Visit the directory (and on Linux arm its watch) before descending.
        if (auto visited = visit(entry->path()); !visited)
            return visited;
        entry.increment(error);
    }
    if (error)
        return std::unexpected(
            IOException::format("Cannot enumerate watch tree: {}", error.message()));
    return {};
}

}  // namespace Star::directory_watch

namespace Star {

std::expected<std::unique_ptr<DirectoryWatch>, StarException>
DirectoryWatch::create(StringList const& directories) {
    directory_watch::Roots roots;
    for (auto const& directory : directories) {
        if (directory.utf8().contains('\0'))
            return std::unexpected(IOException("Watch path contains an embedded NUL"));
        auto native = File::filesystem_path(directory);
        if (!native)
            return std::unexpected(std::move(native.error()));
        if (!native->is_absolute() ||
            std::find(native->begin(), native->end(), directory_watch::Path("..")) != native->end())
            return std::unexpected(
                IOException::format("Expected normalized absolute watch path: '{}'", directory));
        auto path = native->lexically_normal();
        if (path.has_relative_path() && !path.has_filename())
            path = path.parent_path();
        auto recursive = directory_watch::is_directory(path);
        if (!recursive)
            return std::unexpected(std::move(recursive.error()));
        if (*recursive) {
            roots[std::move(path)].clear();
        } else {
            auto [root, inserted] = roots.try_emplace(path.parent_path());
            if (inserted || !root->second.empty())
                root->second.emplace(path.filename().native());
        }
    }

    // A link above a root can be redirected without notifying the target.
    // Do not canonicalize away that blind spot. Fold overlapping trees here
    // so a file filter can never narrow an existing recursive subscription.
    for (auto root = roots.begin(); root != roots.end();) {
        bool covered = false;
        auto parent = root->first;
        for (;;) {
            if (parent != root->first || !root->second.empty()) {
                auto directory = directory_watch::is_directory(parent);
                if (!directory)
                    return std::unexpected(std::move(directory.error()));
                if (!*directory)
                    return std::unexpected(IOException("Watch ancestor is not a directory"));
            }
            if (!parent.has_relative_path())
                break;
            parent = parent.parent_path();
            auto ancestor = roots.find(parent);
            if (ancestor != roots.end() && ancestor->second.empty()) {
                covered = true;
                break;
            }
        }
        if (covered)
            root = roots.erase(root);
        else
            ++root;
    }
    return directory_watch::subscribe(std::move(roots));
}

}  // namespace Star
