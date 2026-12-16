module;
#include <stddef.h>
#include <windows.h>

import std;
import star.format;
import star.list;
import star.string;

module star.directory_watch;

bool Star::DirectoryWatch::native_notifications() noexcept {
    return true;
}

namespace Star::directory_watch {

std::expected<bool, StarException> is_directory(Path const& path) {
    auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        auto error = GetLastError();
        auto name = String::from_wstring(path.native());
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return std::unexpected(
                IOException::format("Cannot inspect watch path '{}': {}", *name, error));
        return std::unexpected(IOException::format("Cannot watch reparse point '{}'", *name));
    }
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

namespace {

struct NameLess {
    using is_transparent = void;
    bool operator()(std::wstring_view a, std::wstring_view b) const noexcept {
        return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                    static_cast<int>(b.size()), TRUE) == CSTR_LESS_THAN;
    }
};

class Subscription {
public:
    Subscription(Path const& root, Names filter, bool guard) : root_(root), guard_(guard) {
        filter_.merge(filter);
    }
    Subscription(Subscription const&) = delete;
    Subscription& operator=(Subscription const&) = delete;

    ~Subscription() {
        // Cancellation is asynchronous, and the issuing thread need not be
        // this one. Neither the buffer nor OVERLAPPED may die before completion.
        if (armed_) {
            CancelIoEx(handle_, &operation_);
            DWORD transferred;
            GetOverlappedResult(handle_, &operation_, &transferred, TRUE);
        }
        if (operation_.hEvent)
            CloseHandle(operation_.hEvent);
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
    }

    std::expected<void, StarException> start() {
        handle_ = CreateFileW(root_.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED |
                                  FILE_FLAG_OPEN_REPARSE_POINT,
                              nullptr);
        if (handle_ == INVALID_HANDLE_VALUE)
            return std::unexpected(
                IOException::format("Cannot open watch directory: {}", GetLastError()));
        BY_HANDLE_FILE_INFORMATION info;
        if (!GetFileInformationByHandle(handle_, &info) ||
            !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return std::unexpected(IOException("Cannot verify watch directory"));
        operation_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!operation_.hEvent || !arm_())
            return std::unexpected(
                IOException::format("Cannot start directory notifications: {}", GetLastError()));
        if (guard_)
            return {};
        if (!filter_.empty()) {
            for (auto const& name : filter_) {
                auto directory = directory_watch::is_directory(root_ / name);
                if (!directory)
                    return std::unexpected(std::move(directory.error()));
                if (*directory)
                    return std::unexpected(IOException("Watched file became a directory"));
            }
            return {};
        }
        // Notifications have no directory bit. Keep the existing directory
        // names so even a deletion can be distinguished from a file removal.
        auto offset = root_.native().size() + (root_.has_filename() ? 1 : 0);
        return visit_entries(root_, {},
                             [&](Path const& path) -> std::expected<void, StarException> {
                                 auto directory = directory_watch::is_directory(path);
                                 if (!directory)
                                     return std::unexpected(std::move(directory.error()));
                                 if (*directory)
                                     directories_.emplace(
                                         std::wstring_view(path.native()).substr(offset));
                                 return {};
                             });
    }

    bool drain(StringList& files) {
        for (unsigned batch = 0; batch < 32; ++batch) {
            DWORD transferred;
            if (!GetOverlappedResult(handle_, &operation_, &transferred, FALSE)) {
                if (GetLastError() == ERROR_IO_INCOMPLETE)
                    return true;
                armed_ = false;
                return false;
            }
            armed_ = false;
            // Zero bytes means the kernel discarded notifications on overflow.
            if (!transferred || !consume_(transferred, files) || !arm_())
                return false;
        }
        return false;
    }
private:
    bool arm_() {
        constexpr DWORD CHANGES = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                  FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
                                  FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
        auto event = operation_.hEvent;
        operation_ = {};
        operation_.hEvent = event;
        if (!ResetEvent(event))
            return false;
        armed_ =
            ReadDirectoryChangesW(handle_, buffer_.data(), static_cast<DWORD>(sizeof(buffer_)),
                                  filter_.empty(), guard_ ? FILE_NOTIFY_CHANGE_DIR_NAME : CHANGES,
                                  nullptr, &operation_, nullptr) ||
            GetLastError() == ERROR_IO_PENDING;
        return armed_;
    }

    bool consume_(DWORD transferred, StringList& files) const {
        constexpr auto HEADER = offsetof(FILE_NOTIFY_INFORMATION, FileName);
        std::size_t offset = 0;
        while (offset + HEADER <= transferred) {
            FILE_NOTIFY_INFORMATION info;
            auto record = std::span(buffer_).subspan(offset / sizeof(wchar_t));
            std::memcpy(&info, record.data(), HEADER);
            auto size = HEADER + info.FileNameLength;
            if (size > transferred - offset || !info.FileNameLength ||
                info.FileNameLength % sizeof(wchar_t))
                return false;
            auto name = std::wstring_view(record.data() + HEADER / sizeof(wchar_t),
                                          info.FileNameLength / sizeof(wchar_t));
            if (!event_(info.Action, name, files))
                return false;
            if (!info.NextEntryOffset)
                return true;
            if (info.NextEntryOffset < size || info.NextEntryOffset % sizeof(wchar_t))
                return false;
            offset += info.NextEntryOffset;
        }
        return false;
    }

    bool event_(DWORD action, std::wstring_view name, StringList& files) const {
        if (!filter_.empty()) {
            auto match = filter_.find(name);
            if (match == filter_.end())
                return true;
            if (guard_)
                return false;
            name = *match;
        } else if (action == FILE_ACTION_RENAMED_OLD_NAME ||
                   action == FILE_ACTION_RENAMED_NEW_NAME) {
            return false;
        }

        auto path = root_ / name;
        if (action != FILE_ACTION_REMOVED && action != FILE_ACTION_RENAMED_OLD_NAME) {
            auto attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                auto error = GetLastError();
                if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
                    return false;
            } else if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                return false;
            } else if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
                // Changing a child also updates its parent directory's timestamp.
                return action == FILE_ACTION_MODIFIED && directories_.contains(name);
            }
        }
        if (directories_.contains(name))
            return false;
        auto file = String::from_wstring(path.native());
        if (!file)
            return false;
        auto bytes = std::move(*file).utf8();
        std::replace(bytes.begin(), bytes.end(), '\\', '/');
        files.emplace_back(std::move(bytes));
        return true;
    }

    Path root_;
    bool guard_;
    std::set<std::wstring, NameLess> filter_;
    std::set<std::wstring, NameLess> directories_;
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    OVERLAPPED operation_{};
    bool armed_ = false;
    alignas(DWORD) std::array<wchar_t, 8192> buffer_;
};

class WindowsWatch final : public DirectoryWatch {
public:
    std::expected<void, StarException> add(Path const& root, Names filter, bool guard) {
        return subscriptions_.emplace_back(root, std::move(filter), guard).start();
    }
private:
    bool drain_(StringList& files) override {
        for (auto& subscription : subscriptions_) {
            if (!subscription.drain(files))
                return false;
        }
        return true;
    }

    // Stable addresses for the lifetime of every outstanding read.
    std::deque<Subscription> subscriptions_;
};

}  // namespace

std::expected<std::unique_ptr<DirectoryWatch>, StarException> subscribe(Roots roots) {
    // ReadDirectoryChangesW observes the contents, not the watched directory
    // itself. Guard the lexical ancestors with nonrecursive name-only reads.
    Roots guards;
    for (auto const& [root, filter] : roots) {
        for (auto path = root; path.has_relative_path(); path = path.parent_path())
            guards[path.parent_path()].emplace(path.filename().native());
    }
    auto watch = std::make_unique<WindowsWatch>();
    for (auto& [parent, names] : guards) {
        auto added = watch->add(parent, std::move(names), true);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    for (auto& [root, filter] : roots) {
        auto added = watch->add(root, std::move(filter), false);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return watch;
}

}  // namespace Star::directory_watch
