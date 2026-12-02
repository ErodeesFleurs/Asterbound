#include <cerrno>
#include <unistd.h>

import std;
import star.algorithm;
import star.curve25519;
import star.file;
import star.format;
import star.io_device;
import star.logging;
import star.random;
import star.string;

#include "gtest/gtest.h"

using namespace Star;
using curve25519::SecretKey;

namespace {
thread_local bool fail_entropy_read = false;
thread_local bool shorten_next_write = false;
thread_local unsigned shortened_writes = 0;
}  // namespace

extern "C" ssize_t __real_read(int, void*, size_t);
extern "C" ssize_t __wrap_read(int descriptor, void* output, size_t size) {
    if (std::exchange(fail_entropy_read, false)) {
        errno = EIO;
        return -1;
    }
    return __real_read(descriptor, output, size);
}

extern "C" ssize_t __real_write(int fd, void const* buffer, size_t count);
extern "C" ssize_t __wrap_write(int fd, void const* buffer, size_t count) {
    if (shorten_next_write && count > 0) {
        shorten_next_write = false;
        ++shortened_writes;
        return __real_write(fd, buffer, count - 1);
    }
    return __real_write(fd, buffer, count);
}

TEST(FileTest, LogSinkRejectsShortWriteWithoutRetrying) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto path = File::relative_to(*directory, "short-log-write.log");
    auto sink = FileLogSink::create(path, LogLevel::Info, true);
    ASSERT_TRUE(sink);
    shortened_writes = 0;
    shorten_next_write = true;
    auto result = (*sink)->log("short-write-marker", LogLevel::Info);
    shorten_next_write = false;
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<EofException>());
    EXPECT_EQ(shortened_writes, 1u);
    auto written = File::read_file_string(path);
    ASSERT_TRUE(written);
    EXPECT_TRUE(written->utf8().ends_with("short-write-marker"));
    ASSERT_TRUE((*sink)->log("next-complete-marker", LogLevel::Info));
    auto continued = File::read_file_string(path);
    ASSERT_TRUE(continued);
    EXPECT_TRUE(continued->utf8().ends_with("next-complete-marker\n"));
}

TEST(FileTest, LogSinkCountsPartialWritesBeforeTheNextRotation) {
    auto random = RandomService::create();
    ASSERT_TRUE(random);
    auto directory = File::temporary_directory(**random);
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto path = File::relative_to(*directory, "partial-size.log");
    {
        auto probe = FileLogSink::create(path, LogLevel::Info, true);
        ASSERT_TRUE(probe);
        ASSERT_TRUE((*probe)->log("probe", LogLevel::Info));
    }
    auto probe = File::read_file_string(path);
    ASSERT_TRUE(probe);
    auto limit = 2 * probe->utf8_size() - 1;
    auto sink = FileLogSink::create(path, LogLevel::Info, true, limit, 1);
    ASSERT_TRUE(sink);
    shortened_writes = 0;
    shorten_next_write = true;
    auto result = (*sink)->log("short", LogLevel::Info);
    shorten_next_write = false;
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<EofException>());
    EXPECT_EQ(shortened_writes, 1u);
    ASSERT_TRUE((*sink)->log("whole", LogLevel::Info));
    auto boundary = File::read_file_string(path);
    ASSERT_TRUE(boundary);
    EXPECT_EQ(boundary->utf8_size(), limit);
    EXPECT_EQ(File::exists(path + ".1"), false);
    ASSERT_TRUE((*sink)->log("third", LogLevel::Info));
    EXPECT_EQ(File::read_file_string(path + ".1"), *boundary);
    auto current = File::read_file_string(path);
    ASSERT_TRUE(current);
    EXPECT_TRUE(current->utf8().ends_with("third\n"));
    EXPECT_EQ(current->utf8_size(), probe->utf8_size());
}

TEST(Curve25519Test, EntropyFailureCannotCreateAnIdentity) {
    // Finish native initialization before the scoped OS-read failure.
    ASSERT_TRUE(curve25519::KeySet::from_seed(SecretKey{}));
    fail_entropy_read = true;
    auto generated = curve25519::KeySet::create();
    fail_entropy_read = false;
    EXPECT_FALSE(generated);
    auto recovered = curve25519::KeySet::create();
    ASSERT_TRUE(recovered) << recovered.error().what();
    auto signature = recovered->sign({});
    EXPECT_TRUE(curve25519::verify(signature, recovered->public_key(), {}));
}
