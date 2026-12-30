#include "vorbis/vorbisfile.h"
#include <stdio.h>
#ifndef STAR_SYSTEM_FAMILY_WINDOWS
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

import star.file;
import star.lock_file;
import star.io_device;
import star.string;
import star.buffer;
import star.format;
import star.random;
import star.logging;

import std;

#include "gtest/gtest.h"
import star.io_device_callbacks;

import star.byte_array;
import star.algorithm;
using namespace Star;

static_assert(!std::is_copy_constructible_v<File>);
static_assert(!std::is_copy_assignable_v<File>);
static_assert(!std::is_move_constructible_v<File>);
static_assert(!std::is_move_assignable_v<File>);
static_assert(noexcept(std::declval<LogSink const&>().level()));
static_assert(std::same_as<decltype(std::declval<IODevice&>().clone()),
                           std::expected<std::unique_ptr<IODevice>, StarException>>);

namespace {
// An IODevice that reports more bytes than it was asked for, the way
// File::pread used to turn a failed read into SIZE_MAX.
struct OverlongReadDevice : IODevice {
    [[nodiscard]] std::expected<std::size_t, StarException> read(std::span<char>) override {
        return 0;
    }
    [[nodiscard]] std::expected<std::size_t, StarException> write(std::span<char const>) override {
        return 0;
    }
    [[nodiscard]] std::expected<StreamOffset, StarException> pos() override {
        return 0;
    }
    [[nodiscard]] std::expected<void, StarException> seek(StreamOffset, IOSeek) override {
        return {};
    }
    [[nodiscard]] std::expected<std::size_t, StarException>
    read_absolute(StreamOffset, std::span<char>) override {
        return std::numeric_limits<std::size_t>::max();
    }
    [[nodiscard]] std::expected<std::size_t, StarException>
    write_absolute(StreamOffset, std::span<char const>) override {
        return std::numeric_limits<std::size_t>::max();
    }
    [[nodiscard]] std::expected<std::unique_ptr<::Star::IODevice>, StarException> clone() override {
        return std::make_unique<OverlongReadDevice>();
    }
};
}  // namespace

TEST(FileTest, AbsoluteTransfersRejectOverflowBeforePartialIO) {
    struct Device : OverlongReadDevice {
        std::vector<StreamOffset> offsets;
        std::expected<std::size_t, StarException> read_absolute(StreamOffset pos,
                                                                std::span<char>) override {
            offsets.push_back(pos);
            return 1;
        }
        std::expected<std::size_t, StarException> write_absolute(StreamOffset pos,
                                                                 std::span<char const>) override {
            offsets.push_back(pos);
            return 1;
        }
    } device;
    constexpr auto LAST = std::numeric_limits<StreamOffset>::max();
    char data[2]{};
    EXPECT_FALSE(device.read_full_absolute(LAST, data));
    EXPECT_FALSE(device.write_full_absolute(LAST, data));
    EXPECT_TRUE(device.offsets.empty());
    ASSERT_TRUE(device.read_full_absolute(LAST - 1, data));
    ASSERT_TRUE(device.write_full_absolute(LAST - 1, data));
    EXPECT_EQ(device.offsets, (std::vector<StreamOffset>{LAST - 1, LAST, LAST - 1, LAST}));
}

TEST(FileTest, FullReadRejectsImpossibleLengths) {
    auto device = std::make_shared<OverlongReadDevice>();
    char buffer[4];
    // Without the length check these underflow the remaining length and loop
    // forever instead of failing.
    auto read = device->read_full_absolute(0, buffer);
    ASSERT_FALSE(read);
    EXPECT_TRUE(read.error().is<IOException>());
    auto write = device->write_full_absolute(0, buffer);
    ASSERT_FALSE(write);
    EXPECT_TRUE(write.error().is<IOException>());
}

TEST(BufferTest, SeekChecksPreserveMemoryEndConventionAndCursorOnFailure) {
    Buffer owned(ByteArray::from_string("012345"));
    ExternalBuffer borrowed(owned.span());
    for (IODevice* device : std::array<IODevice*, 2>{&owned, &borrowed}) {
        ASSERT_TRUE(device->seek(2, IOSeek::End));
        EXPECT_EQ(device->pos(), 4);
        ASSERT_TRUE(device->seek(-2, IOSeek::End));
        EXPECT_EQ(device->pos(), 8);
        EXPECT_FALSE(device->seek(std::numeric_limits<StreamOffset>::min(), IOSeek::End));
        EXPECT_EQ(device->pos(), 8);
        EXPECT_FALSE(device->seek(std::numeric_limits<StreamOffset>::max(), IOSeek::Relative));
        EXPECT_EQ(device->pos(), 8);
        EXPECT_FALSE(device->seek(-9, IOSeek::Relative));
        EXPECT_EQ(device->pos(), 8);
        ASSERT_TRUE(device->seek(-8, IOSeek::Relative));
        EXPECT_EQ(device->pos(), 0);
        EXPECT_FALSE(device->seek(-1));
        EXPECT_EQ(device->pos(), 0);
    }
}

TEST(BufferTest, ClonesRetainIndependentCursorsAndBackingContracts) {
    Buffer owned(ByteArray::from_string("abcdef"));
    ASSERT_TRUE(owned.seek(2));
    auto copied = owned.clone();
    ASSERT_TRUE(copied);
    EXPECT_EQ((*copied)->mode(), owned.mode());
    EXPECT_EQ((*copied)->pos(), 0);
    ASSERT_TRUE(owned.write_full(std::span("ZZ", 2)));
    EXPECT_EQ((*copied)->read_bytes(6), ByteArray::from_string("abcdef"));
    EXPECT_EQ(owned.pos(), 4);

    auto borrowed = [&] {
        ExternalBuffer buffer(owned.span());
        EXPECT_TRUE(buffer.seek(2));
        return buffer.clone();
    }();
    ASSERT_TRUE(borrowed);
    EXPECT_EQ((*borrowed)->mode(), IOMode::Read);
    EXPECT_EQ((*borrowed)->pos(), 2);
    EXPECT_EQ((*borrowed)->read_bytes(2), ByteArray::from_string("ZZ"));
    EXPECT_EQ(owned.pos(), 4);
}

namespace {
std::filesystem::path fs_path(String const& path) {
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<char8_t const*>(path.utf8().data()), path.utf8_size()));
}

// Never follows symlinks, so it is safe even when the removal under test
// misbehaves.
void remove_tree(String const& path) {
    std::error_code ignored;
    std::filesystem::remove_all(fs_path(path), ignored);
}
}  // namespace

namespace {
void in_lock_directory(std::invocable<String const&> auto&& scenario) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    scenario(File::relative_to(*directory, "宇宙.lock"));
}
}  // namespace

TEST(LockFileTest, MoveReleasesTargetAndTransfersExclusiveOwnership) {
    static_assert(!std::is_copy_constructible_v<LockFile> && !std::is_copy_assignable_v<LockFile>);
    in_lock_directory([](String const& path) {
        auto acquired = LockFile::try_acquire(path);
        ASSERT_TRUE(acquired && acquired->has_value());
        LockFile source(std::move(**acquired));
        EXPECT_FALSE((**acquired).owns_lock());
        EXPECT_TRUE(source.owns_lock());
        EXPECT_EQ(source.lock(), true);

        auto otherPath = path + ".other";
        LockFile target(otherPath);
        ASSERT_EQ(target.lock(), true);
        target = std::move(source);
        EXPECT_FALSE(source.owns_lock());
        EXPECT_TRUE(target.owns_lock());
        EXPECT_EQ(LockFile(otherPath).lock(), true);
        auto busy = LockFile::try_acquire(path, 0);
        ASSERT_TRUE(busy);
        EXPECT_FALSE(busy->has_value());
        ASSERT_TRUE(target.unlock());
        EXPECT_FALSE(target.owns_lock());
        EXPECT_TRUE(target.unlock());
        EXPECT_EQ(LockFile(path).lock(), true);
    });
}

TEST(LockFileTest, BusyTimeoutsAreDistinctFromOpenErrors) {
    in_lock_directory([](String const& path) {
        LockFile owner(path), contender(path);
        ASSERT_EQ(owner.lock(), true);
        for (int timeoutMs : {0, 1, 3, 30}) {
            SCOPED_TRACE(timeoutMs);
            auto start = std::chrono::steady_clock::now();
            ASSERT_EQ(contender.lock(timeoutMs), false);
            EXPECT_GE(std::chrono::steady_clock::now() - start,
                      std::chrono::milliseconds(timeoutMs));
            EXPECT_FALSE(contender.owns_lock());
        }
        auto invalid = LockFile::try_acquire(path + ".missing/child", 30);
        EXPECT_FALSE(invalid.has_value());
        ASSERT_TRUE(owner.unlock());
        EXPECT_EQ(contender.lock(1), true);
    });
}

#if !defined(STAR_SYSTEM_FAMILY_WINDOWS) && GTEST_HAS_DEATH_TEST
namespace {
// Start in a fresh, single-threaded test process before forking peers. Neither
// descriptor surgery nor signal dispositions can affect the rest of core_tests.
void isolated_lock_scenario(std::invocable<String const&> auto&& scenario) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT((in_lock_directory(scenario), std::_Exit(testing::Test::HasFailure() ? 1 : 0)),
                testing::ExitedWithCode(0), "");
}

class LockPeer {
public:
    LockPeer() = default;
    LockPeer(LockPeer const&) = delete;
    LockPeer& operator=(LockPeer const&) = delete;
    ~LockPeer() {
        if (channel >= 0)
            ::close(channel);
        if (pid > 0) {
            ::kill(pid, SIGKILL);
            reap_(0);
        }
    }

    bool start(std::invocable<int> auto&& body) {
        int ends[2];
        if (::socketpair(AF_UNIX, SOCK_STREAM, 0, ends) != 0)
            return false;
        pid = ::fork();
        if (pid == 0) {
            ::close(ends[0]);
            body(ends[1]);
            std::_Exit(testing::Test::HasFailure() ? 1 : 0);
        }
        ::close(ends[1]);
        channel = ends[0];
        return pid > 0;
    }

    // The parent only receives markers and sends EOF, never writes to a peer
    // that may have already failed (SIGPIPE).
    bool reports(char expected) const {
        pollfd event{channel, POLLIN, 0};
        char byte;
        return ::poll(&event, 1, 5000) > 0 && ::read(channel, &byte, 1) == 1 && byte == expected;
    }

    bool finish(int expectedSignal = 0) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            if (auto status = reap_(WNOHANG))
                return expectedSignal ? WIFSIGNALED(*status) && WTERMSIG(*status) == expectedSignal
                                      : WIFEXITED(*status) && WEXITSTATUS(*status) == 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }

    pid_t pid = -1;
    int channel = -1;
private:
    std::optional<int> reap_(int options) {
        int status;
        pid_t result;
        do {
            result = ::waitpid(pid, &status, options);
        } while (result < 0 && errno == EINTR);
        if (result != pid)
            return {};
        pid = -1;
        return status;
    }
};

void hold_until_eof(String const& path, int channel) {
    LockFile owner(path);
    ASSERT_EQ(owner.lock(), true);
    ASSERT_EQ(::write(channel, "L", 1), 1);
    char byte;
    ASSERT_EQ(::read(channel, &byte, 1), 0);
    ASSERT_TRUE(owner.unlock());
}
}  // namespace

TEST(LockFileTest, ThreeProcessesKeepOneInodeAcrossHandoff) {
    isolated_lock_scenario([](String const& path) {
        LockPeer owner;
        ASSERT_TRUE(owner.start([&](int channel) { hold_until_eof(path, channel); }));
        ASSERT_TRUE(owner.reports('L'));
        // B opened A's inode before release. Even if A unlinks the name, B can
        // still lock its descriptor; C must not acquire a newly created inode.
        int waiter = ::open(path.utf8().c_str(), O_RDONLY | O_CLOEXEC);
        ASSERT_GE(waiter, 0);
        auto closeWaiter = make_scope_exit([&] { ::close(waiter); });
        struct stat original{};
        ASSERT_EQ(::fstat(waiter, &original), 0);
        ASSERT_EQ(::flock(waiter, LOCK_EX | LOCK_NB), -1);
        ASSERT_EQ(errno, EWOULDBLOCK);
        ASSERT_EQ(::shutdown(owner.channel, SHUT_WR), 0);
        ASSERT_TRUE(owner.finish());
        ASSERT_EQ(::flock(waiter, LOCK_EX | LOCK_NB), 0);

        LockPeer contender;
        ASSERT_TRUE(contender.start([&](int) {
            ASSERT_EQ(::close(waiter), 0);  // C owns no share of B's description.
            LockFile fresh(path);
            EXPECT_EQ(fresh.lock(), false);
            struct stat named{};
            ASSERT_EQ(::stat(path.utf8().c_str(), &named), 0);
            EXPECT_EQ(named.st_dev, original.st_dev);
            EXPECT_EQ(named.st_ino, original.st_ino);
        }));
        EXPECT_TRUE(contender.finish());
    });
}

TEST(LockFileTest, DescriptorZeroIsOwnedAndFailedCloseConsumesIt) {
    isolated_lock_scenario([](String const& path) {
        ASSERT_TRUE(::close(STDIN_FILENO) == 0 || errno == EBADF);
        LockFile owner(path);
        ASSERT_EQ(owner.lock(), true);
        ASSERT_TRUE(owner.owns_lock());
        auto flags = ::fcntl(STDIN_FILENO, F_GETFD);
        ASSERT_GE(flags, 0);
        EXPECT_NE(flags & FD_CLOEXEC, 0);
        EXPECT_EQ(LockFile(path).lock(), false);
        ASSERT_TRUE(owner.unlock());
        EXPECT_EQ(::fcntl(STDIN_FILENO, F_GETFD), -1);
        EXPECT_EQ(errno, EBADF);

        ASSERT_EQ(owner.lock(), true);
        ASSERT_EQ(::close(STDIN_FILENO), 0);
        EXPECT_FALSE(owner.unlock().has_value());
        EXPECT_FALSE(owner.owns_lock());
        EXPECT_TRUE(owner.unlock());
    });
}

TEST(LockFileTest, ExecDoesNotRetainAnInheritedLock) {
    isolated_lock_scenario([](String const& path) {
        LockFile owner(path);
        ASSERT_EQ(owner.lock(), true);
        LockPeer shell;
        ASSERT_TRUE(shell.start([](int channel) {
            ASSERT_EQ(::dup2(channel, STDIN_FILENO), STDIN_FILENO);
            ASSERT_EQ(::dup2(channel, STDOUT_FILENO), STDOUT_FILENO);
            ::close(channel);
            ::execlp("sh", "sh", "-c", "printf E; read line; exit 0", static_cast<char*>(nullptr));
            FAIL() << "exec sh: " << std::strerror(errno);
        }));
        ASSERT_TRUE(shell.reports('E'));  // exec completed; shell is still alive.
        ASSERT_TRUE(owner.unlock());
        EXPECT_EQ(LockFile(path).lock(), true);
        ASSERT_EQ(::shutdown(shell.channel, SHUT_WR), 0);
        EXPECT_TRUE(shell.finish());
    });
}

TEST(LockFileTest, ProcessDeathReleasesLockWithoutDestructors) {
    isolated_lock_scenario([](String const& path) {
        LockPeer owner;
        ASSERT_TRUE(owner.start([&](int channel) { hold_until_eof(path, channel); }));
        ASSERT_TRUE(owner.reports('L'));
        LockFile contender(path);
        ASSERT_EQ(contender.lock(), false);
        ASSERT_EQ(::kill(owner.pid, SIGKILL), 0);
        ASSERT_TRUE(owner.finish(SIGKILL));
        EXPECT_EQ(contender.lock(), true);
    });
}

#ifdef STAR_SYSTEM_LINUX
namespace {
// /proc/locks marks a queued waiter with "->". Observing it avoids racing a
// signal against the window between an IPC "ready" and entering flock(2).
bool queued_for_flock(pid_t pid) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    do {
        std::ifstream locks("/proc/locks");
        if (!locks)
            return false;
        for (std::string line; std::getline(locks, line);) {
            int waiter;
            if (std::sscanf(line.c_str(), "%*d: -> FLOCK %*s %*s %d", &waiter) == 1 &&
                waiter == pid)
                return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}
volatile sig_atomic_t gSignalChannel = -1;
void report_interrupt(int) {
    int saved = errno;
    (void)::write(gSignalChannel, "I", 1);
    errno = saved;
}
}  // namespace

TEST(LockFileTest, BlockingFlockRetriesAfterRealSignalInterruption) {
    isolated_lock_scenario([](String const& path) {
        int holder = ::open(path.utf8().c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        ASSERT_GE(holder, 0);
        auto closeHolder = make_scope_exit([&] { ::close(holder); });
        ASSERT_EQ(::flock(holder, LOCK_EX | LOCK_NB), 0);
        LockPeer waiter;
        ASSERT_TRUE(waiter.start([&](int channel) {
            ASSERT_EQ(::close(holder), 0);
            gSignalChannel = channel;
            struct sigaction action{};
            action.sa_handler = report_interrupt;  // deliberately no SA_RESTART
            ASSERT_EQ(::sigemptyset(&action.sa_mask), 0);
            ASSERT_EQ(::sigaction(SIGUSR1, &action, nullptr), 0);
            sigset_t unblocked;
            ASSERT_EQ(::sigemptyset(&unblocked), 0);
            ASSERT_EQ(::sigaddset(&unblocked, SIGUSR1), 0);
            ASSERT_EQ(::sigprocmask(SIG_UNBLOCK, &unblocked, nullptr), 0);
            LockFile contender(path);
            EXPECT_EQ(contender.lock(-1), true);
            EXPECT_TRUE(contender.owns_lock());
        }));
        ASSERT_TRUE(queued_for_flock(waiter.pid));
        ASSERT_EQ(::kill(waiter.pid, SIGUSR1), 0);
        ASSERT_TRUE(waiter.reports('I'));
        ASSERT_TRUE(queued_for_flock(waiter.pid));
        ASSERT_EQ(::flock(holder, LOCK_UN), 0);
        EXPECT_TRUE(waiter.finish());
    });
}
#endif
#endif

TEST(FileTest, LogSinkRotatesAtTheBoundaryAndRetainsOnlyNewestBackups) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "active.log");
    auto backupDirectory = File::relative_to(*directory, "logs");
    ASSERT_TRUE(File::create_directory(backupDirectory));
    auto backupPath = File::relative_to(backupDirectory, "active.log");
    String startup("previous session");
    ASSERT_TRUE(File::write_file(startup, path));
    ASSERT_TRUE(File::backup_file_in_sequence(path, backupPath, 2));
    {
        auto seed = FileLogSink::create(path, LogLevel::Info, true);
        ASSERT_TRUE(seed);
        ASSERT_TRUE((*seed)->log("first", LogLevel::Info));
    }
    auto first = File::read_file_string(path);
    ASSERT_TRUE(first);
    auto limit = 2 * first->utf8_size();
    auto sink = FileLogSink::create(path, LogLevel::Info, false, limit, 2, backupPath);
    ASSERT_TRUE(sink);
    ASSERT_TRUE((*sink)->log("secnd", LogLevel::Info));
    auto firstPair = File::read_file_string(path);
    ASSERT_TRUE(firstPair);
    EXPECT_EQ(firstPair->utf8_size(), limit);
    EXPECT_TRUE(firstPair->utf8().starts_with(first->utf8()));
    EXPECT_EQ(File::read_file_string(backupPath + ".1"), startup);

    ASSERT_TRUE((*sink)->log("third", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(backupPath + ".1"), *firstPair);
    EXPECT_EQ(File::read_file_string(backupPath + ".2"), startup);
    ASSERT_TRUE((*sink)->log("forth", LogLevel::Info));
    auto secondPair = File::read_file_string(path);
    ASSERT_TRUE(secondPair);
    EXPECT_EQ(secondPair->utf8_size(), limit);
    ASSERT_TRUE((*sink)->log("ééx", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(backupPath + ".2"), *firstPair);
    EXPECT_EQ(File::read_file_string(backupPath + ".1"), *secondPair);
    ASSERT_TRUE((*sink)->log("sixth", LogLevel::Info));
    auto thirdPair = File::read_file_string(path);
    ASSERT_TRUE(thirdPair);
    ASSERT_TRUE((*sink)->log("sevth", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(backupPath + ".2"), *secondPair);
    EXPECT_EQ(File::read_file_string(backupPath + ".1"), *thirdPair);
    EXPECT_EQ(File::exists(backupPath + ".3"), false);
    EXPECT_EQ(File::exists(path + ".1"), false);
    auto current = File::read_file_string(path);
    ASSERT_TRUE(current);
    EXPECT_TRUE(current->utf8().ends_with("sevth\n"));
    EXPECT_EQ(current->utf8_size(), first->utf8_size());
    auto entries = File::directory_entries(backupDirectory);
    ASSERT_TRUE(entries);
    EXPECT_EQ(entries->size(), 2u);
}

TEST(FileTest, LogSinkKeepsOversizedMultilineRecordsWhole) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "oversized.log");
    auto sink = FileLogSink::create(path, LogLevel::Info, true, 1, 2);
    ASSERT_TRUE(sink);
    std::string message(64 * 1024, '#');
    message += "\nfirst line";
    message.push_back('\0');
    message += "尾\nlast line";
    ASSERT_TRUE((*sink)->log(message, LogLevel::Info));
    auto first = File::read_file_string(path);
    ASSERT_TRUE(first);
    constexpr auto INFO_FRAMING = std::string_view("[00:00:00.000] [Info] \n").size();
    EXPECT_EQ(first->utf8_size(), INFO_FRAMING + message.size());
    EXPECT_TRUE(first->utf8().ends_with(message + "\n"));
    EXPECT_EQ(File::exists(path + ".1"), false);
    ASSERT_TRUE((*sink)->log("next", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(path + ".1"), *first);
    auto second = File::read_file_string(path);
    ASSERT_TRUE(second);
    EXPECT_EQ(second->utf8_size(), INFO_FRAMING + std::string_view("next").size());
    EXPECT_TRUE(second->utf8().ends_with("next\n"));
    ASSERT_TRUE((*sink)->log("last", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(path + ".2"), *first);
    EXPECT_EQ(File::read_file_string(path + ".1"), *second);
    auto current = File::read_file_string(path);
    ASSERT_TRUE(current);
    EXPECT_TRUE(current->utf8().ends_with("last\n"));
}

TEST(FileTest, LogSinkAppendsExistingBytesBeforeRotating) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "existing.log");
    String existing("existing bytes without a newline");
    ASSERT_TRUE(File::write_file(existing, path));
    auto sink = FileLogSink::create(path, LogLevel::Info, false, existing.utf8_size(), 1);
    ASSERT_TRUE(sink);
    ASSERT_TRUE((*sink)->log("fresh", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(path + ".1"), existing);
    auto current = File::read_file_string(path);
    ASSERT_TRUE(current);
    EXPECT_TRUE(current->utf8().ends_with("fresh\n"));
    EXPECT_EQ(current->utf8().find(existing.utf8()), std::string::npos);
}

TEST(FileTest, LogSinkTruncationDoesNotCountReplacedBytes) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "truncated.log");
    ASSERT_TRUE(File::write_file(String(std::string(1024, '#')), path));
    auto sink = FileLogSink::create(path, LogLevel::Info, true, 1, 1);
    ASSERT_TRUE(sink);
    EXPECT_EQ(File::read_file_string(path), String());
    ASSERT_TRUE((*sink)->log("fresh", LogLevel::Info));
    EXPECT_EQ(File::exists(path + ".1"), false);
    auto current = File::read_file_string(path);
    ASSERT_TRUE(current);
    EXPECT_TRUE(current->utf8().ends_with("fresh\n"));
    EXPECT_EQ(current->utf8().find('#'), std::string::npos);
}

TEST(FileTest, LogSinkZeroLimitDisablesRotationAndZeroBackupsDiscardsOldRecords) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { remove_tree(*directory); });
    for (bool disabled : {false, true}) {
        SCOPED_TRACE(disabled);
        auto path = File::relative_to(*directory,
                                      disabled ? String("disabled.log") : String("discard.log"));
        auto sink =
            FileLogSink::create(path, LogLevel::Info, true, disabled ? 0 : 1, disabled ? 2 : 0);
        ASSERT_TRUE(sink);
        ASSERT_TRUE((*sink)->log("first", LogLevel::Info));
        auto first = File::read_file_string(path);
        ASSERT_TRUE(first);
        ASSERT_TRUE((*sink)->log("other", LogLevel::Info));
        auto current = File::read_file_string(path);
        ASSERT_TRUE(current);
        EXPECT_TRUE(current->utf8().ends_with("other\n"));
        EXPECT_EQ(current->utf8_size(), first->utf8_size() * (disabled ? 2 : 1));
        if (disabled)
            EXPECT_TRUE(current->utf8().starts_with(first->utf8()));
        EXPECT_EQ(File::exists(path + ".1"), false);
    }
}

TEST(FileTest, LogSinkRotationPropagatesBackupFailureWithoutLosingCurrentRecords) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "failure.log");
    auto sink = FileLogSink::create(path, LogLevel::Info, true, 1, 1);
    ASSERT_TRUE(sink);
    ASSERT_TRUE((*sink)->log("preserved", LogLevel::Info));
    auto first = File::read_file_string(path);
    ASSERT_TRUE(first);
    ASSERT_TRUE(File::create_directory(path + ".1"));
    ASSERT_TRUE(
        File::write_file(String("block replacement"), File::relative_to(path + ".1", "blocker")));
    auto failed = (*sink)->log("must not be written", LogLevel::Info);
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<IOException>());
    EXPECT_EQ(File::read_file_string(path), *first);
    ASSERT_TRUE(File::remove_all(path + ".1"));
    ASSERT_TRUE((*sink)->log("recovered", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(path + ".1"), *first);
    auto current = File::read_file_string(path);
    ASSERT_TRUE(current);
    EXPECT_TRUE(current->utf8().ends_with("recovered\n"));
    EXPECT_EQ(current->utf8().find("must not be written"), std::string::npos);
}

TEST(FileTest, DirectoryOpenFailsWithoutPreventingSubsequentFileReads) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });

    auto opened = File::open(*directory, IOMode::Read);
    ASSERT_FALSE(opened);
    EXPECT_TRUE(opened.error().is<IOException>());
    auto contents = File::read_file(*directory);
    ASSERT_FALSE(contents);
    EXPECT_TRUE(contents.error().is<IOException>());

    auto file = File::relative_to(*directory, "contents");
    String payload("ordinary file remains readable");
    ASSERT_TRUE(File::write_file(payload, file));
    EXPECT_EQ(File::read_file_string(file), payload);
}

TEST(FileTest, ClonePreservesTruncatedFileAndIndependentPosition) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "clone");
    auto opened = File::open(path, IOMode::ReadWrite | IOMode::Truncate | IOMode::Append);
    ASSERT_TRUE(opened);
    auto& file = **opened;
    auto payload = ByteArray::from_string("0123456789abcdef");
    ASSERT_TRUE(file.write_full(payload.span()));
    ASSERT_TRUE(file.seek(5));
    auto cloned = file.clone();
    ASSERT_TRUE(cloned);
    EXPECT_EQ(file.size(), static_cast<StreamOffset>(payload.size()));
    EXPECT_EQ(file.pos(), 5);
    EXPECT_EQ((*cloned)->pos(), 5);
    EXPECT_FALSE((*cloned)->mode() & IOMode::Truncate);
    EXPECT_FALSE((*cloned)->mode() & IOMode::Append);
    char bytes[4]{};
    ASSERT_TRUE((*cloned)->read_full(bytes));
    EXPECT_EQ(ByteArray(bytes), ByteArray::from_string("5678"));
    EXPECT_EQ(file.pos(), 5);
    EXPECT_EQ((*cloned)->pos(), 9);
    ASSERT_TRUE(file.seek(2));
    EXPECT_EQ((*cloned)->pos(), 9);
    EXPECT_EQ(File::read_file(path), payload);
    EXPECT_TRUE(file.close());
    opened->reset();
    EXPECT_EQ((*cloned)->read_bytes(2), ByteArray::from_string("9a"));
    EXPECT_TRUE((*cloned)->close());
}

TEST(FileTest, CloneDoesNotRecreateAnUnlinkedOriginal) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "unlinked");
    File file{path};
    ASSERT_TRUE(file.open(IOMode::ReadWrite));
    ASSERT_TRUE(file.write_full(std::span<char const>("kept", 4)));
    ASSERT_TRUE(File::remove(path));
    auto cloned = file.clone();
    ASSERT_FALSE(cloned);
    EXPECT_TRUE(cloned.error().is<IOException>());
    EXPECT_EQ(file.pos(), 4);
    char bytes[4]{};
    ASSERT_TRUE(file.read_full_absolute(0, bytes));
    EXPECT_EQ(ByteArray(bytes), ByteArray::from_string("kept"));
    ASSERT_TRUE(file.close());
    // Windows keeps a delete-pending directory entry until the last handle closes.
    EXPECT_EQ(File::exists(path), false);

    ASSERT_TRUE(file.open_temporary(**random, File::TemporaryKind::Ephemeral));
    EXPECT_TRUE(file.file_name().empty());
    auto unnamedClone = file.clone();
    ASSERT_FALSE(unnamedClone);
    EXPECT_TRUE(unnamedClone.error().is<IOException>());
    EXPECT_TRUE(file.close());
}

TEST(FileTest, WholeReadsPreserveEmptyBinaryLargeAndUtf8Contents) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "whole");
    for (std::size_t size : {std::size_t(0), std::size_t(1), std::size_t(1024), std::size_t(4095),
                             std::size_t(4096), std::size_t(4097), std::size_t(65536),
                             std::size_t(1024 * 1024 - 1), std::size_t(1024 * 1024),
                             std::size_t(1024 * 1024 + 1), std::size_t(3 * 1024 * 1024 + 137)}) {
        SCOPED_TRACE(size);
        std::string bytes(size, '\0');
        for (std::size_t i = 0; i < size; ++i)
            bytes[i] = static_cast<char>(i % 251);
        auto payload = ByteArray(std::span<char const>(bytes));
        ASSERT_TRUE(File::write_file(payload, path));
        auto binary = File::read_file(path);
        ASSERT_TRUE(binary);
        EXPECT_EQ(*binary, payload);
        auto text = File::read_file_string(path);
        ASSERT_TRUE(text);
        EXPECT_EQ(text->utf8(), bytes);
    }
    String utf8("目录-é / данные / 🌌\n");
    ASSERT_TRUE(File::write_file(utf8, path));
    EXPECT_EQ(File::read_file_string(path), utf8);
    EXPECT_EQ(File::read_file(path), ByteArray(std::span<char const>(utf8.utf8())));
}

TEST(FileTest, SizeAndPositionedIoPreserveSequentialCursor) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    File file;
    ASSERT_TRUE(file.open_temporary(**random, File::TemporaryKind::Ephemeral));
    std::string initial(64 + 4 * 4096, '#');
    ASSERT_TRUE(file.write_full(std::span<char const>(initial)));
    ASSERT_TRUE(file.seek(7));
    EXPECT_EQ(file.size(), static_cast<StreamOffset>(initial.size()));
    EXPECT_EQ(file.pos(), 7);
    EXPECT_EQ(file.at_end(), false);
    EXPECT_EQ(file.pos(), 7);
    ASSERT_TRUE(file.resize(static_cast<StreamOffset>(initial.size() + 1)));
    EXPECT_EQ(file.pos(), 7);
    ASSERT_TRUE(file.resize(static_cast<StreamOffset>(initial.size())));
    EXPECT_EQ(file.pos(), 7);

    std::atomic<bool> failed = false;
    std::vector<std::jthread> workers;
    for (unsigned worker = 0; worker < 4; ++worker) {
        workers.emplace_back([&, worker]() {
            std::array<char, 4096> expected;
            expected.fill(static_cast<char>('a' + worker));
            auto offset = static_cast<StreamOffset>(64 + worker * expected.size());
            for (unsigned iteration = 0; iteration < 64; ++iteration) {
                if (!file.write_full_absolute(offset, expected)) {
                    failed = true;
                    return;
                }
                std::array<char, 4096> actual{};
                if (!file.read_full_absolute(offset, actual) || actual != expected) {
                    failed = true;
                    return;
                }
            }
        });
    }
    for (unsigned iteration = 0; iteration < 64; ++iteration) {
        ASSERT_TRUE(file.seek(7));
        EXPECT_EQ(file.size(), static_cast<StreamOffset>(initial.size()));
        EXPECT_EQ(file.at_end(), false);
        std::array<char, 16> actual{};
        ASSERT_TRUE(file.read_full(actual));
        EXPECT_TRUE(std::ranges::all_of(actual, [](char c) { return c == '#'; }));
        EXPECT_EQ(file.pos(), 23);
    }
    workers.clear();
    EXPECT_FALSE(failed);
    EXPECT_EQ(file.pos(), 23);
    ASSERT_TRUE(file.seek(0, IOSeek::End));
    EXPECT_EQ(file.at_end(), true);
    EXPECT_EQ(file.pos(), static_cast<StreamOffset>(initial.size()));
    EXPECT_TRUE(file.close());
}

TEST(FileTest, ClosedResizeDoesNotOpenOrAlterAFile) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "closed");
    ASSERT_TRUE(File::write_file(String("unchanged"), path));
    File file(path);
    auto resized = file.resize(1);
    ASSERT_FALSE(resized);
    EXPECT_TRUE(resized.error().is<IOException>());
    EXPECT_FALSE(file.is_open());
    EXPECT_EQ(File::read_file_string(path), "unchanged");
    ASSERT_TRUE(file.open(IOMode::Read));
    EXPECT_FALSE(file.resize(1));
    EXPECT_TRUE(file.close());
    EXPECT_EQ(File::read_file_string(path), "unchanged");
}

TEST(FileTest, All) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto& random = **randomResult;
    File file;
    ASSERT_TRUE(file.open_temporary(random, File::TemporaryKind::Ephemeral));
    ASSERT_TRUE(file.resize(1000));
    ASSERT_TRUE(file.resize(0));
    ASSERT_TRUE(file.resize(500));
    auto size = file.size();
    ASSERT_TRUE(size);
    EXPECT_EQ(*size, 500);

    auto dirResult = File::temporary_directory(random);
    ASSERT_TRUE(dirResult);
    auto dir = std::move(*dirResult);
    ASSERT_TRUE(File::create_directory(File::relative_to(dir, "inner")));
    EXPECT_EQ(File::is_directory(File::relative_to(dir, "inner") + "/"), true);
    EXPECT_TRUE(File::remove_all(dir));

#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    EXPECT_EQ(File::base_name("/foo/bar"), "bar");
    EXPECT_EQ(File::base_name("\\foo\\bar\\"), "bar");
    EXPECT_EQ(File::base_name("/foo/bar/baz"), "baz");
    EXPECT_EQ(File::dir_name("\\foo\\bar"), "\\foo");
    EXPECT_EQ(File::dir_name("/foo\\bar/"), "/foo");
    EXPECT_EQ(File::dir_name("/foo/bar\\baz"), "/foo/bar");
    EXPECT_EQ(File::dir_name("foo/bar/baz"), "foo/bar");

    EXPECT_EQ(File::relative_to("c:\\foo\\", "bar"), "c:\\foo\\bar");
    EXPECT_EQ(File::relative_to("c:\\foo", "bar"), "c:\\foo\\bar");
    EXPECT_EQ(File::relative_to("c:\\foo\\", "\\bar"), "\\bar");
    EXPECT_EQ(File::relative_to("c:\\foo\\", ".\\bar"), "c:\\foo\\bar");
    EXPECT_EQ(File::relative_to("c:\\foo\\.", ".\\bar"), "c:\\foo\\bar");
    EXPECT_EQ(File::relative_to("c:\\foo\\.", "c:\\bar"), "c:\\bar");
    EXPECT_EQ(File::relative_to("c:\\foo\\.", "c:bar\\"), "c:bar\\");
    EXPECT_EQ(File::relative_to("c:\\foo.", "bar"), "c:\\foo.\\bar");
#else
    EXPECT_EQ(File::base_name("/foo/bar"), "bar");
    EXPECT_EQ(File::base_name("/foo/bar/"), "bar");
    EXPECT_EQ(File::base_name("/foo/bar/baz"), "baz");
    EXPECT_EQ(File::dir_name("/foo/bar"), "/foo");
    EXPECT_EQ(File::dir_name("/foo/bar/"), "/foo");
    EXPECT_EQ(File::dir_name("/foo/bar/baz"), "/foo/bar");
    EXPECT_EQ(File::dir_name("foo/bar/baz"), "foo/bar");

    EXPECT_EQ(File::relative_to("/foo", "bar"), "/foo/bar");
    EXPECT_EQ(File::relative_to("/foo", "bar/"), "/foo/bar/");
    EXPECT_EQ(File::relative_to("/foo", "/bar/"), "/bar/");
#endif
}

TEST(FileTest, CopyOverwritesBinaryFilesAndRotatesBackups) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto source = File::relative_to(*directory, "source-日");
    auto target = File::relative_to(*directory, "target-日");
    std::string bytes(8193, '\0');
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<char>(i % 251);
    String payload(std::move(bytes));
    ASSERT_TRUE(File::write_file(payload, source));
    ASSERT_TRUE(File::write_file(String(std::string(16384, 'x')), target));
    ASSERT_TRUE(File::copy(source, target));
    EXPECT_EQ(File::read_file_string(target), payload);
    EXPECT_EQ(File::read_file_string(source), payload);

    ASSERT_TRUE(File::write_file(String("first"), target));
    ASSERT_TRUE(File::backup_file_in_sequence(target, 2));
    ASSERT_TRUE(File::write_file(String("second"), target));
    ASSERT_TRUE(File::backup_file_in_sequence(target, 2));
    EXPECT_EQ(File::read_file_string(target + ".1"), "second");
    EXPECT_EQ(File::read_file_string(target + ".2"), "first");
    EXPECT_EQ(File::read_file_string(target), "second");

    ASSERT_TRUE(File::write_file(String(), source));
    ASSERT_TRUE(File::copy(source, target));
    EXPECT_EQ(File::read_file_string(target), "");
}

TEST(FileTest, CopyErrorsDoNotTruncateSourceOrExistingTarget) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto source = File::relative_to(*directory, "source");
    auto target = File::relative_to(*directory, "target");
    ASSERT_TRUE(File::write_file(String("source bytes"), source));
    ASSERT_TRUE(File::write_file(String("target bytes"), target));
    auto sameFile = File::copy(source, source);
    ASSERT_FALSE(sameFile);
    EXPECT_TRUE(sameFile.error().is<IOException>());
    EXPECT_EQ(File::read_file_string(source), "source bytes");
    EXPECT_FALSE(File::copy(File::relative_to(*directory, "missing"), target));
    EXPECT_FALSE(File::copy(*directory, target));
    EXPECT_EQ(File::read_file_string(target), "target bytes");
    EXPECT_FALSE(File::copy(source, File::relative_to(*directory, "missing/target")));

#ifdef STAR_SYSTEM_LINUX
    auto alias = File::relative_to(*directory, "alias");
    ASSERT_EQ(::link(source.utf8().c_str(), alias.utf8().c_str()), 0);
    EXPECT_FALSE(File::copy(source, alias));
    EXPECT_EQ(File::read_file_string(source), "source bytes");
#endif
}

TEST(FileTest, DirectoryHelpersPreserveFailureBoundaries) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto directory = File::temporary_directory(**randomResult);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto child = File::relative_to(*directory, "nested/child");
    ASSERT_TRUE(File::create_directories(child));
    EXPECT_TRUE(File::create_directories(child));
    auto existing = File::create_directory(child);
    ASSERT_FALSE(existing);
    EXPECT_TRUE(existing.error().is<IOException>());

    auto file = File::relative_to(*directory, "regular");
    ASSERT_TRUE(File::write_file(String("kept"), file));
    EXPECT_FALSE(File::create_directory(file));
    EXPECT_FALSE(File::create_directories(file));
    EXPECT_FALSE(File::create_directories(File::relative_to(file, "child")));
    EXPECT_FALSE(File::remove_all(file));
    auto contents = File::read_file_string(file);
    ASSERT_TRUE(contents);
    EXPECT_EQ(*contents, "kept");
    EXPECT_FALSE(File::directory_entries(file));

    auto missing = File::relative_to(*directory, "missing");
    EXPECT_FALSE(File::remove(missing));
    EXPECT_FALSE(File::remove_all(missing));
    EXPECT_EQ(File::exists(missing), false);
    EXPECT_FALSE(File::create_directory(""));
    EXPECT_FALSE(File::create_directories(""));
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    EXPECT_FALSE(File::create_directories("\\"));
    EXPECT_FALSE(File::create_directories("/"));
#else
    EXPECT_TRUE(File::create_directories("/"));
#endif
}

TEST(FileTest, CurrentDirectoryChangesAndReportsErrors) {
    auto original = File::current_directory();
    ASSERT_TRUE(original);
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto directory = File::temporary_directory(**randomResult);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto restore = make_scope_exit([&]() { EXPECT_TRUE(File::change_directory(*original)); });
    auto child = File::relative_to(*directory, "目录-é");
    ASSERT_TRUE(File::create_directory(child));
    ASSERT_TRUE(File::change_directory(child));
    auto current = File::current_directory();
    auto expected = File::full_path(child);
    ASSERT_TRUE(current);
    ASSERT_TRUE(expected);
    EXPECT_EQ(*current, *expected);
    EXPECT_FALSE(File::change_directory(File::relative_to(child, "missing")));
    auto unchanged = File::current_directory();
    ASSERT_TRUE(unchanged);
    EXPECT_EQ(*unchanged, *current);
}

TEST(FileTest, DirectoryListingPreservesDotsAndUtf8Names) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto directory = File::temporary_directory(**randomResult);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    String child = "目录-é";
    String file = "данные.txt";
    ASSERT_TRUE(File::create_directory(File::relative_to(*directory, child)));
    ASSERT_TRUE(File::write_file(String("contents"), File::relative_to(*directory, file)));

    auto entries = File::directory_entries(*directory);
    ASSERT_TRUE(entries);
    ASSERT_EQ(entries->size(), 2u);
    auto contains = [](auto const& list, String const& name, bool directoryEntry) {
        return std::ranges::any_of(list, [&](auto const& entry) {
            return entry.first == name && entry.second == directoryEntry;
        });
    };
    EXPECT_TRUE(contains(*entries, child, true));
    EXPECT_TRUE(contains(*entries, file, false));

    auto withDots = File::directory_entries(*directory, false);
    ASSERT_TRUE(withDots);
    EXPECT_EQ(withDots->size(), 4u);
    EXPECT_TRUE(contains(*withDots, ".", true));
    EXPECT_TRUE(contains(*withDots, "..", true));
    EXPECT_TRUE(contains(*withDots, child, true));
    EXPECT_TRUE(contains(*withDots, file, false));
}

#ifndef STAR_SYSTEM_FAMILY_WINDOWS
TEST(FileTest, FullPathRequiresExistingTargetsAndResolvesSymlinks) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto directory = File::temporary_directory(**randomResult);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto real = File::relative_to(*directory, "real");
    ASSERT_TRUE(File::create_directory(real));
    auto resolved = File::full_path(real + "/../real/");
    auto canonical = File::full_path(real);
    ASSERT_TRUE(resolved);
    ASSERT_TRUE(canonical);
    EXPECT_EQ(*resolved, *canonical);
    EXPECT_FALSE(File::full_path(File::relative_to(*directory, "missing")));

    auto link = File::relative_to(*directory, "link");
    std::error_code error;
    std::filesystem::create_directory_symlink(fs_path(real), fs_path(link), error);
    if (error)
        GTEST_SKIP() << "cannot create directory symlinks here: " << error.message();
    auto linked = File::full_path(link);
    ASSERT_TRUE(linked);
    EXPECT_EQ(*linked, *canonical);
    EXPECT_TRUE(File::create_directories(link));
    EXPECT_FALSE(File::create_directory(link));
    EXPECT_EQ(File::is_directory(link), true);

    auto broken = File::relative_to(*directory, "broken");
    std::filesystem::create_symlink(fs_path(File::relative_to(*directory, "missing")),
                                    fs_path(broken), error);
    ASSERT_FALSE(error) << error.message();
    EXPECT_EQ(File::is_symlink(broken), true);
    EXPECT_EQ(File::exists(broken), false);
    EXPECT_FALSE(File::full_path(broken));
    EXPECT_TRUE(File::remove_all(broken));
    EXPECT_EQ(File::is_symlink(broken), false);
}
#endif

TEST(FileTest, RemoveDirectoryRecursiveKeepsSymlinkTargets) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto& random = **randomResult;
    // The removal used to descend into directory symlinks, so a link pointing
    // outside of the directory deleted the target's contents.
    auto dirResult = File::temporary_directory(random);
    ASSERT_TRUE(dirResult);
    auto dir = std::move(*dirResult);
    auto outsideResult = File::temporary_directory(random);
    ASSERT_TRUE(outsideResult);
    auto outside = std::move(*outsideResult);
    auto finallyGuard = make_scope_exit([&dir, &outside]() {
        remove_tree(dir);
        remove_tree(outside);
    });

    std::error_code ec;
    std::filesystem::create_directories(fs_path(File::relative_to(outside, "real")), ec);
    ASSERT_TRUE(
        File::write_file(String("kept"),
                         File::relative_to(File::relative_to(outside, "real"), "keep.txt")));
    ASSERT_TRUE(File::write_file(String("doomed"), File::relative_to(dir, "file.txt")));
    std::filesystem::create_directory_symlink(fs_path(File::relative_to(outside, "real")),
                                              fs_path(File::relative_to(dir, "link")), ec);
    if (ec)
        GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();

    EXPECT_EQ(File::is_symlink(File::relative_to(dir, "link")), true);
    EXPECT_EQ(File::is_symlink(File::relative_to(dir, "file.txt")), false);

    EXPECT_TRUE(File::remove_all(dir));
    EXPECT_EQ(File::is_directory(dir), false);
    // The directory the symlink pointed at has to be untouched.
    EXPECT_EQ(File::is_regular_file(
                  File::relative_to(File::relative_to(outside, "real"), "keep.txt")),
              true);

    // The root itself can be a link, with or without a trailing separator.
    for (std::string_view suffix : {"", "/"}) {
        std::filesystem::create_directory_symlink(fs_path(File::relative_to(outside, "real")),
                                                  fs_path(dir), ec);
        ASSERT_FALSE(ec) << ec.message();
        EXPECT_TRUE(File::remove_all(dir + suffix));
        EXPECT_EQ(File::is_symlink(dir), false);
        EXPECT_EQ(File::is_regular_file(
                      File::relative_to(File::relative_to(outside, "real"), "keep.txt")),
                  true);
    }
}

TEST(FileTest, RemoveDirectoryRecursiveHandlesSymlinkLoops) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto& random = **randomResult;
    // A symlink pointing at one of its own parent directories used to make the
    // removal walk the same tree over and over until it errored out half way
    // through ("remove error: No such file or directory").
    auto dirResult = File::temporary_directory(random);
    ASSERT_TRUE(dirResult);
    auto dir = std::move(*dirResult);
    auto finallyGuard = make_scope_exit([&dir]() { remove_tree(dir); });

    std::error_code ec;
    std::filesystem::create_directories(fs_path(File::relative_to(dir, "real")), ec);
    ASSERT_TRUE(File::write_file(String("doomed"),
                                 File::relative_to(File::relative_to(dir, "real"), "file.txt")));
    std::filesystem::create_directory_symlink(fs_path(dir), fs_path(File::relative_to(dir, "loop")),
                                              ec);
    if (ec)
        GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();

    EXPECT_TRUE(File::remove_all(dir));
    EXPECT_EQ(File::is_directory(dir), false);
}

TEST(FileTest, OggDeviceCallbacksReadAndSeek) {
    Buffer device(ByteArray::from_string("abcdef"));
    auto adapterResult = IODeviceCallbacks::create(device);
    ASSERT_TRUE(adapterResult);
    auto adapter = std::move(*adapterResult);
    auto callbacks = IODeviceCallbacks::callbacks();

    char output[4]{};
    EXPECT_EQ(callbacks.read_func(output, 2, 2, &adapter), 2u);
    EXPECT_FALSE(adapter.take_error());
    EXPECT_EQ(ByteArray(std::span(output).first(4)), ByteArray::from_string("abcd"));
    EXPECT_EQ(callbacks.tell_func(&adapter), 4);
    EXPECT_FALSE(adapter.take_error());

    EXPECT_EQ(callbacks.seek_func(&adapter, -2, SEEK_CUR), 0);
    EXPECT_FALSE(adapter.take_error());
    EXPECT_EQ(callbacks.tell_func(&adapter), 2);
    EXPECT_FALSE(adapter.take_error());
    EXPECT_EQ(callbacks.read_func(output, 2, 2, &adapter), 2u);
    EXPECT_FALSE(adapter.take_error());
    EXPECT_EQ(ByteArray(std::span(output).first(4)), ByteArray::from_string("cdef"));
    EXPECT_EQ(callbacks.read_func(output, 2, 2, &adapter), 0u);
    EXPECT_FALSE(adapter.take_error());
}

#if GTEST_HAS_DEATH_TEST && !defined(STAR_SYSTEM_FAMILY_WINDOWS)
TEST(FileHandleDeathTest, DescriptorZeroSupportsIoAndCheckedClose) {
    // Re-exec before releasing stdin; never touch the test runner's descriptors.
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ASSERT_EXIT(
        {
            File file("/dev/null");
            if (::close(STDIN_FILENO) < 0 && errno != EBADF)
                std::_Exit(1);
            if (!file.open(IOMode::Read) || ::fcntl(STDIN_FILENO, F_GETFD) < 0)
                std::_Exit(2);
            char byte[1];
            if (file.read(byte) != 0 || !file.close() || file.is_open())
                std::_Exit(3);
            if (::fcntl(STDIN_FILENO, F_GETFD) != -1 || errno != EBADF)
                std::_Exit(4);
            if (!file.open(IOMode::Read) || ::close(STDIN_FILENO) < 0)
                std::_Exit(5);
            auto closed = file.close();
            if (closed || !closed.error().is<IOException>() || file.is_open() || !file.close())
                std::_Exit(6);
            std::_Exit(0);
        },
        ::testing::ExitedWithCode(0), "");
}
#endif

#ifdef STAR_SYSTEM_LINUX
TEST(FileTest, WholeReadsStopAtActualEofWhenMetadataOverstatesContents) {
    // sysfs text attributes conventionally report a page-sized stat length even
    // when their complete payload is only a few bytes. CPU possible is boot-time
    // configuration, unlike counters whose value can change between reads.
    String path("/sys/devices/system/cpu/possible");
    auto opened = File::open(path, IOMode::Read);
    if (!opened)
        GTEST_SKIP() << "sysfs CPU configuration is unavailable";
    auto& file = **opened;
    auto hint = file.size();
    ASSERT_TRUE(hint);
    std::string expected;
    std::array<char, 256> chunk;
    while (true) {
        auto count = file.read(chunk);
        ASSERT_TRUE(count);
        if (*count == 0)
            break;
        expected.append(chunk.data(), *count);
    }
    ASSERT_TRUE(file.close());
    if (*hint <= static_cast<StreamOffset>(expected.size()))
        GTEST_SKIP() << "This kernel does not overstate the sysfs attribute length";
    ASSERT_FALSE(expected.empty());
    auto bytes = File::read_file(path);
    ASSERT_TRUE(bytes);
    EXPECT_TRUE(std::ranges::equal(bytes->span(), expected));
    auto text = File::read_file_string(path);
    ASSERT_TRUE(text);
    EXPECT_EQ(text->utf8(), expected);
}

TEST(FileTest, WholeReadsConsumeStreamsWhoseMetadataSizeIsZero) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&]() { remove_tree(*directory); });
    auto path = File::relative_to(*directory, "whole-read-pipe");
    ASSERT_EQ(::mkfifo(path.utf8().c_str(), 0600), 0);
    std::string bytes(4096, '\0');
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<char>(i % 251);
    auto payload = ByteArray(std::span<char const>(bytes));
    for (bool asText : {false, true}) {
        std::atomic<bool> writerFailed = false;
        std::jthread writer([&]() {
            // The initial write-only open waits for the reader. The ReadWrite handle
            // then keeps a read endpoint alive even if a broken reader returns early,
            // so this regression cannot terminate the process with SIGPIPE.
            File initial(path);
            if (!initial.open(IOMode::Write)) {
                writerFailed = true;
                return;
            }
            File stream(path);
            if (!stream.open(IOMode::ReadWrite)) {
                writerFailed = true;
                return;
            }
            if (!initial.close() || !stream.write_full(payload.span()) || !stream.close())
                writerFailed = true;
        });
        if (asText) {
            auto contents = File::read_file_string(path);
            ASSERT_TRUE(contents);
            EXPECT_EQ(contents->utf8(), bytes);
        } else {
            auto contents = File::read_file(path);
            ASSERT_TRUE(contents);
            EXPECT_EQ(*contents, payload);
        }
        writer.join();
        EXPECT_FALSE(writerFailed);
    }
}

namespace {
int descriptor_for_file(String const& path) {
    for (auto const& entry : std::filesystem::directory_iterator("/proc/self/fd")) {
        std::error_code ec;
        auto target = std::filesystem::read_symlink(entry.path(), ec);
        if (!ec && target == fs_path(path))
            return std::stoi(entry.path().filename().string());
    }
    return -1;
}

}  // namespace

TEST(FileTest, AppendSeekFailureReleasesDescriptor) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto& random = **randomResult;
    auto dirResult = File::temporary_directory(random);
    ASSERT_TRUE(dirResult);
    auto dir = std::move(*dirResult);
    auto cleanup = make_scope_exit([&]() { remove_tree(dir); });
    auto path = File::relative_to(dir, "pipe");
    ASSERT_EQ(::mkfifo(path.utf8().c_str(), 0600), 0);
    // Only this FIFO is owned here; other threads may open unrelated descriptors.
    for (unsigned i = 0; i < 8; ++i) {
        auto opened = File::open(path, IOMode::ReadWrite | IOMode::Append);
        ASSERT_FALSE(opened);
        EXPECT_TRUE(opened.error().is<IOException>());
        EXPECT_LT(descriptor_for_file(path), 0);
    }
}

TEST(FileTest, FailedCloseConsumesDescriptorOwnership) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto& random = **randomResult;
    File file;
    ASSERT_TRUE(file.open_temporary(random));
    auto path = file.file_name();
    auto cleanup = make_scope_exit([&]() { EXPECT_TRUE(File::remove(path)); });
    int descriptor = descriptor_for_file(path);
    ASSERT_GE(descriptor, 0);
    ASSERT_EQ(::close(descriptor), 0);

    auto closed = file.close();
    ASSERT_FALSE(closed);
    EXPECT_TRUE(closed.error().is<IOException>());
    EXPECT_FALSE(file.is_open());
    EXPECT_TRUE(file.close());
}

TEST(FileTest, DestructorReportsCloseFailureWithoutTerminating) {
    auto randomResult = RandomService::create();
    ASSERT_TRUE(randomResult);
    auto& random = **randomResult;
    String path;
    auto cleanup = make_scope_exit([&] {
        if (!path.empty())
            EXPECT_TRUE(File::remove(path));
    });
    File file;
    ASSERT_TRUE(file.open_temporary(random));
    path = file.file_name();
    int descriptor = descriptor_for_file(path);
    ASSERT_GE(descriptor, 0);
    ASSERT_EQ(::close(descriptor), 0);
}

TEST(FileTest, SyncFailureReachesCaller) {
    auto fileResult = File::open("/dev/full", IOMode::Write);
    ASSERT_TRUE(fileResult);
    auto file = std::move(*fileResult);
    auto synced = file->sync();
    ASSERT_FALSE(synced);
    EXPECT_TRUE(synced.error().is<IOException>());
    EXPECT_TRUE(file->close());
}
#endif
