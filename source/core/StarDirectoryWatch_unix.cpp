module;
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#ifdef STAR_SYSTEM_LINUX
#include <sys/inotify.h>
#include <unistd.h>
#endif

import std;
import star.format;
import star.list;
import star.string;
import star.unicode;
#ifndef STAR_SYSTEM_LINUX
import star.thread;
import star.unique_function;
#endif

module star.directory_watch;

bool Star::DirectoryWatch::native_notifications() noexcept {
#ifdef STAR_SYSTEM_LINUX
    return true;
#else
    return false;
#endif
}

namespace Star::directory_watch {
namespace {

// Unix can spell filenames that have no unambiguous engine path.
bool valid_path(std::string_view name) {
    if (name.contains('\\'))
        return false;
    bool scalar = true;
    auto decoded = for_each_codepoint(name, [&](char32_t point, std::size_t, std::size_t) {
        if (is_utf16_lead_surrogate(point) || is_utf16_trail_surrogate(point))
            scalar = false;
    });
    return decoded && scalar;
}

std::expected<std::optional<struct stat>, StarException> inspect(Path const& path,
                                                                 bool allowMissing = false) {
    if (!valid_path(path.native()))
        return std::unexpected(IOException("Watch path is not a representable UTF-8 name"));
    struct stat status;
    int result;
    do {
        result = ::lstat(path.c_str(), &status);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        auto error = errno;
        if (allowMissing && error == ENOENT)
            return std::nullopt;
        return std::unexpected(IOException::format("Cannot inspect watch path '{}': {}",
                                                   path.native(), std::strerror(error)));
    }
    if (!S_ISDIR(status.st_mode) && (!S_ISREG(status.st_mode) || status.st_nlink != 1))
        return std::unexpected(
            IOException::format("Cannot watch link or special file '{}'", path.native()));
    return status;
}

}  // namespace

std::expected<bool, StarException> is_directory(Path const& path) {
    auto status = inspect(path);
    if (!status)
        return std::unexpected(std::move(status.error()));
    return S_ISDIR((**status).st_mode);
}

#ifdef STAR_SYSTEM_LINUX
namespace {

class InotifyWatch final : public DirectoryWatch {
public:
    explicit InotifyWatch(int descriptor) : descriptor_(descriptor) {}
    ~InotifyWatch() override {
        (void)::close(descriptor_);
    }

    std::expected<void, StarException> add(Path const& root, Names filter) {
        // Moving a directory above the root does not send IN_MOVE_SELF to
        // descendants. Watch only the ancestors themselves, not their entries.
        for (auto parent = root.parent_path(); parent.has_relative_path();
             parent = parent.parent_path()) {
            auto guard = watch_(parent, IN_MOVE_SELF | IN_DELETE_SELF | IN_MASK_ADD);
            if (!guard)
                return std::unexpected(std::move(guard.error()));
        }
        auto id = add_directory_(root, std::move(filter));
        if (!id)
            return std::unexpected(std::move(id.error()));
        auto const& names = directories_.find(*id)->second.filter;
        return visit_entries(root, names,
                             [&](Path const& path) -> std::expected<void, StarException> {
                                 auto directory = directory_watch::is_directory(path);
                                 if (!directory)
                                     return std::unexpected(std::move(directory.error()));
                                 if (*directory) {
                                     if (!names.empty())
                                         return std::unexpected(
                                             IOException("Watched file became a directory"));
                                     auto added = add_directory_(path, {});
                                     if (!added)
                                         return std::unexpected(std::move(added.error()));
                                 }
                                 return {};
                             });
    }
private:
    struct Directory {
        std::string prefix;
        Names filter;
    };

    std::expected<int, StarException> watch_(Path const& path, std::uint32_t events) const {
        auto id =
            ::inotify_add_watch(descriptor_, path.c_str(), events | IN_ONLYDIR | IN_DONT_FOLLOW);
        if (id < 0)
            return std::unexpected(IOException::format("Cannot watch directory '{}': {}",
                                                       path.native(), std::strerror(errno)));
        return id;
    }

    std::expected<int, StarException> add_directory_(Path const& path, Names filter) {
        constexpr auto EVENTS = IN_MOVE_SELF | IN_DELETE_SELF | IN_MOVE | IN_CREATE | IN_DELETE |
                                IN_ATTRIB | IN_MODIFY | IN_CLOSE_WRITE;
        auto id = watch_(path, EVENTS);
        if (!id)
            return id;
        auto prefix = path.native();
        if (!prefix.ends_with('/'))
            prefix += '/';
        if (!directories_.try_emplace(*id, std::move(prefix), std::move(filter)).second)
            return std::unexpected(
                IOException::format("Aliased directory in watch tree: '{}'", path.native()));
        return id;
    }

    bool event_(inotify_event const& event, std::string_view name, StringList& files) const {
        if (event.mask & (IN_Q_OVERFLOW | IN_IGNORED | IN_UNMOUNT | IN_MOVE_SELF | IN_DELETE_SELF))
            return false;
        auto found = directories_.find(event.wd);
        if (found == directories_.end() || name.empty())
            return false;
        auto const& [prefix, filter] = found->second;
        if (!filter.empty() && !filter.contains(name))
            return true;
        // A directory may already contain unobserved writes. For a filtered
        // file, either side of a rename is sufficient to invalidate that name.
        if ((event.mask & IN_ISDIR) || (filter.empty() && (event.mask & IN_MOVE)))
            return false;
        if (!valid_path(name))
            return false;

        bool duplicate =
            !files.empty() && files.back().utf8_size() == prefix.size() + name.size() &&
            files.back().utf8().starts_with(prefix) && files.back().utf8().ends_with(name);
        if (!duplicate) {
            std::string path;
            path.reserve(prefix.size() + name.size());
            path.append(prefix).append(name);
            files.emplace_back(std::move(path));
        }
        if (event.mask & (IN_CREATE | IN_MOVED_TO | IN_ATTRIB)) {
            // A link created after setup would make writes through its other
            // name invisible. A short-lived file may already have disappeared.
            struct stat status;
            if (::lstat(files.back().utf8().c_str(), &status) != 0)
                return errno == ENOENT;
            return S_ISREG(status.st_mode) && status.st_nlink == 1;
        }
        return true;
    }

    bool drain_(StringList& files) override {
        std::array<char, 16384> buffer;
        // Bound each poll even if producers continuously refill the queue.
        for (unsigned batch = 0; batch < 32; ++batch) {
            auto size = ::read(descriptor_, buffer.data(), buffer.size());
            if (size < 0) {
                if (errno == EINTR)
                    continue;
                return errno == EAGAIN;
            }
            if (!size)
                return false;
            std::string_view bytes(buffer.data(), static_cast<std::size_t>(size));
            while (!bytes.empty()) {
                inotify_event event;
                std::memcpy(&event, bytes.data(), sizeof(event));
                bytes.remove_prefix(sizeof(event));
                if (event.len > bytes.size())
                    return false;
                auto name = bytes.substr(0, event.len);
                if (!event_(event, name.substr(0, name.find('\0')), files))
                    return false;
                bytes.remove_prefix(event.len);
            }
        }
        // There may still be unread events. This is not a complete change set.
        return false;
    }

    int descriptor_;
    std::unordered_map<int, Directory> directories_;
};

}  // namespace

std::expected<std::unique_ptr<DirectoryWatch>, StarException> subscribe(Roots roots) {
    auto descriptor = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (descriptor < 0)
        return std::unexpected(
            IOException::format("Cannot initialize inotify: {}", std::strerror(errno)));
    auto watch = std::make_unique<InotifyWatch>(descriptor);
    for (auto& [root, filter] : roots) {
        auto added = watch->add(root, std::move(filter));
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return watch;
}

#else
namespace {

// On Unix systems without inotify, compare snapshots off the collecting
// thread. Never hold the handoff mutex while traversing the filesystem.
class PollWatch final : public DirectoryWatch {
public:
    explicit PollWatch(Roots roots) : roots_(std::move(roots)) {}
    ~PollWatch() override {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_one();
        // worker_ is destroyed (and joined) before its borrowed state.
    }

    std::expected<void, StarException> start() {
        auto snapshot = snapshot_();
        if (!snapshot)
            return std::unexpected(std::move(snapshot.error()));
        auto worker =
            Thread::invoke("DirectoryWatch",
                           [this, previous = std::move(
                                      *snapshot)]() mutable -> std::expected<void, StarException> {
                               std::unique_lock lock(mutex_);
                               while (!wake_.wait_for(lock, std::chrono::milliseconds(200),
                                                      [&] { return stopping_; })) {
                                   lock.unlock();
                                   auto next = snapshot_();
                                   Names changed;
                                   bool complete = next && compare_(previous, *next, changed);
                                   if (complete)
                                       previous = std::move(*next);
                                   lock.lock();
                                   if (!complete) {
                                       lost_ = true;
                                       break;
                                   }
                                   pending_.merge(changed);
                               }
                               return {};
                           });
        if (!worker)
            return std::unexpected(std::move(worker.error()));
        worker_ = std::move(*worker);
        return {};
    }
private:
    struct Revision {
        dev_t device;
        ino_t inode;
        off_t size;
        timespec modified;
        timespec changed;
        bool directory;

        explicit Revision(struct stat const& status)
            : device(status.st_dev),
              inode(status.st_ino),
              size(status.st_size),
#ifdef STAR_SYSTEM_MACOS
              modified(status.st_mtimespec),
              changed(status.st_ctimespec),
#else
              modified(status.st_mtim),
              changed(status.st_ctim),
#endif
              directory(S_ISDIR(status.st_mode)) {
        }
    };
    using Snapshot = std::map<std::string, Revision>;

    std::expected<Snapshot, StarException> snapshot_() const {
        Snapshot result;
        for (auto const& [root, filter] : roots_) {
            auto status = inspect(root);
            if (!status)
                return std::unexpected(std::move(status.error()));
            if (!S_ISDIR((**status).st_mode))
                return std::unexpected(IOException("Watched directory disappeared"));
            result.try_emplace(root.native(), **status);
            auto visited =
                visit_entries(root, filter,
                              [&](Path const& path) -> std::expected<void, StarException> {
                                  auto entry = inspect(path, !filter.empty());
                                  if (!entry)
                                      return std::unexpected(std::move(entry.error()));
                                  if (*entry) {
                                      if (!filter.empty() && S_ISDIR((**entry).st_mode))
                                          return std::unexpected(
                                              IOException("Watched file became a directory"));
                                      result.try_emplace(path.native(), **entry);
                                  }
                                  return {};
                              });
            if (!visited)
                return std::unexpected(std::move(visited.error()));
        }
        return result;
    }

    static bool compare_(Snapshot const& before, Snapshot const& after, Names& changes) {
        std::set<std::pair<dev_t, ino_t>> removed;
        for (auto const& [path, old] : before) {
            auto found = after.find(path);
            if (found == after.end()) {
                if (old.directory)
                    return false;
                removed.emplace(old.device, old.inode);
                changes.insert(path);
                continue;
            }
            auto const& now = found->second;
            bool replaced = old.device != now.device || old.inode != now.inode;
            if (old.directory || now.directory) {
                if (old.directory != now.directory || replaced)
                    return false;
            } else if (replaced || old.size != now.size ||
                       old.modified.tv_sec != now.modified.tv_sec ||
                       old.modified.tv_nsec != now.modified.tv_nsec ||
                       old.changed.tv_sec != now.changed.tv_sec ||
                       old.changed.tv_nsec != now.changed.tv_nsec) {
                changes.insert(path);
            }
        }
        for (auto const& [path, now] : after) {
            if (!before.contains(path)) {
                if (now.directory || removed.contains({now.device, now.inode}))  // Rename.
                    return false;
                changes.insert(path);
            }
        }
        return true;
    }

    bool drain_(StringList& files) override {
        Names pending;
        {
            std::unique_lock lock(mutex_, std::try_to_lock);
            if (!lock)
                return true;
            if (lost_)
                return false;
            pending.swap(pending_);
        }
        files.reserve(pending.size());
        while (!pending.empty())
            files.emplace_back(std::move(pending.extract(pending.begin()).value()));
        return true;
    }

    Roots roots_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_ = false;
    bool lost_ = false;
    Names pending_;
    ThreadFunction<void> worker_;
};

}  // namespace

std::expected<std::unique_ptr<DirectoryWatch>, StarException> subscribe(Roots roots) {
    auto watch = std::make_unique<PollWatch>(std::move(roots));
    auto started = watch->start();
    if (!started)
        return std::unexpected(std::move(started.error()));
    return watch;
}
#endif

}  // namespace Star::directory_watch
