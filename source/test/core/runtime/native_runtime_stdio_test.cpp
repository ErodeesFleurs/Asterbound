#include <errno.h>
#include <stdio.h>
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

import std;
import star.algorithm;
import star.file;
import star.format;
import star.logging;
import star.native_runtime;
import star.random;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

#if GTEST_HAS_DEATH_TEST
namespace {

// All descriptor mutations happen after EXPECT_EXIT enters its child. In
// threadsafe mode even NativeRuntime's initial core_tests_main startup has
// already run before these helpers explicitly exercise the selected policy.
void prepare_child() {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    // A closed CRT descriptor must report a checked I/O error, not invoke the
    // process-wide default invalid-parameter termination policy.
    _set_invalid_parameter_handler(
        [](wchar_t const*, wchar_t const*, wchar_t const*, unsigned, uintptr_t) {});
#endif
}

int descriptor(FILE* stream) {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    return _fileno(stream);
#else
    return fileno(stream);
#endif
}

bool close_descriptor(int fd) {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    return _close(fd) == 0;
#else
    return close(fd) == 0;
#endif
}

bool duplicate_to(int from, int to) {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    return _dup2(from, to) == 0;
#else
    return dup2(from, to) == to;
#endif
}

bool remove_output(FILE* stream) {
    if (fflush(stream) != 0 || !close_descriptor(descriptor(stream)))
        return false;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    if (!SetStdHandle(stream == stdout ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE, nullptr))
        return false;
#endif
    return true;
}

bool checked_failure(std::expected<void, StarException> const& result) {
    return !result && result.error().is<IOException>();
}

int repair_absent(unsigned missing) {
    prepare_child();
    if ((missing & 1) && !remove_output(stdout))
        return 10;
    if ((missing & 2) && !remove_output(stderr))
        return 11;
    // Leave a real FILE error without constructing an IOException: its stack
    // capture can open/cache object files and reuse the descriptors under test.
    auto markOutputError = [](FILE* stream) {
        constexpr char MARKER[] = "before repair";
        auto written = fwrite(MARKER, 1, sizeof(MARKER) - 1, stream);
        auto flushed = fflush(stream);
        return (written != sizeof(MARKER) - 1 || flushed != 0) && ferror(stream);
    };
    if ((missing & 1) && !markOutputError(stdout))
        return 12;
    if ((missing & 2) && !markOutputError(stderr))
        return 13;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    _set_invalid_parameter_handler(nullptr);
#endif
    auto runtime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
    if (!runtime)
        return 14;
    if ((missing & 1) && !Star::print(*stdout, "after repair\n"))
        return 15;
    if ((missing & 2) && !Star::print(*stderr, "after repair\n"))
        return 16;
    Logger logger;
    if (!logger.info("normal logger after repair"))
        return 17;
    return 0;
}

int inherit_absent() {
    prepare_child();
    if (!remove_output(stdout) || !remove_output(stderr))
        return 20;
    auto runtime = NativeRuntime::create();
    if (!runtime)
        return 21;
    if (!checked_failure(Star::print(*stdout, "required CLI output")) ||
        !checked_failure(Star::print(*stderr, "required CLI diagnostic")))
        return 22;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    _set_invalid_parameter_handler(nullptr);
#endif
    Logger logger;
    if (!logger.info("optional console log") || logger.loggable(LogLevel::Error))
        return 23;
    return 0;
}

int redirected_file() {
    prepare_child();
    std::unique_ptr<FILE, decltype(&fclose)> output(tmpfile(), &fclose);
    std::unique_ptr<FILE, decltype(&fclose)> error(tmpfile(), &fclose);
    if (!output || !error || !duplicate_to(descriptor(output.get()), descriptor(stdout)) ||
        !duplicate_to(descriptor(error.get()), descriptor(stderr)))
        return 30;
    auto runtime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
    if (!runtime)
        return 31;
    constexpr std::string_view PAYLOAD("redirected\0stdout\n", 18);
    if (!Star::print(*stdout, "{}", PAYLOAD) || !Star::print(*stderr, "redirected stderr\n"))
        return 32;
    Logger logger;
    if (!logger.info("聊天记录"))
        return 33;
    auto exactContents = [](FILE* file, std::string_view expected) {
        if (fseek(file, 0, SEEK_SET) != 0)
            return false;
        std::array<char, 128> bytes{};
        auto size = fread(bytes.data(), 1, bytes.size(), file);
        return !ferror(file) && feof(file) && std::string_view(bytes.data(), size) == expected;
    };
    if (!exactContents(output.get(), std::string(PAYLOAD) + "[Info] 聊天记录\n") ||
        !exactContents(error.get(), "redirected stderr\n"))
        return 34;
    return 0;
}

int redirected_pipe(unsigned missing) {
    prepare_child();
    int pipeFds[2];
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    if (_pipe(pipeFds, 4096, _O_BINARY) != 0)
#else
    if (pipe(pipeFds) != 0)
#endif
        return 40;
    auto cleanup = make_scope_exit([&] {
        if (pipeFds[0] >= 0)
            close_descriptor(pipeFds[0]);
        if (pipeFds[1] >= 0)
            close_descriptor(pipeFds[1]);
    });
    FILE* preserved = missing == 1 ? stderr : stdout;
    FILE* absent = missing == 1 ? stdout : stderr;
    if (!duplicate_to(pipeFds[1], descriptor(preserved)) || !remove_output(absent))
        return 41;
    auto runtime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
    if (!runtime || !Star::print(*absent, "discarded output\n"))
        return 42;
    constexpr std::string_view PAYLOAD("pipe\0bytes\n", 11);
    if (!Star::print(*preserved, "{}", PAYLOAD))
        return 43;
    // Close every writer before reading, so a missing/truncated write fails at
    // EOF rather than hanging a read waiting for bytes that will never arrive.
    if (!close_descriptor(descriptor(preserved)) || !close_descriptor(pipeFds[1]))
        return 44;
    pipeFds[1] = -1;
    std::array<char, 64> bytes{};
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    auto count = _read(pipeFds[0], bytes.data(), static_cast<unsigned>(bytes.size()));
#else
    auto count = read(pipeFds[0], bytes.data(), bytes.size());
#endif
    if (count != static_cast<decltype(count)>(PAYLOAD.size()) ||
        std::string_view(bytes.data(), PAYLOAD.size()) != PAYLOAD)
        return 45;
    return 0;
}

int file_logger_without_console() {
    prepare_child();
    auto random = RandomService::create();
    if (!random)
        return 50;
    auto directory = File::temporary_directory(**random);
    if (!directory)
        return 51;
    auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
    auto path = File::relative_to(*directory, "without-console.log");
    if (!remove_output(stdout) || !remove_output(stderr))
        return 52;
    auto runtime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
    if (!runtime)
        return 53;
    auto sink = FileLogSink::create(path, LogLevel::Info, true);
    if (!sink)
        return 54;
    Logger logger;  // Keep its default stdout sink: removing it hides the bug.
    logger.add_sink(*sink);
    if (!logger.info("first file marker") || !logger.error("second file marker"))
        return 55;
    auto contents = File::read_file_string(path);
    if (!contents)
        return 56;
    auto const& bytes = contents->utf8();
    auto first = bytes.find("first file marker\n");
    auto second = bytes.find("second file marker\n");
    if (first == std::string::npos || second == std::string::npos || first >= second)
        return 58;
    return 0;
}

int broken_stdout_pipe() {
    auto random = RandomService::create();
    if (!random)
        return 100;
    auto directory = File::temporary_directory(**random);
    if (!directory)
        return 101;
    auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
    auto path = File::relative_to(*directory, "broken-pipe.log");
    auto file = FileLogSink::create(path, LogLevel::Info, true);
    if (!file)
        return 102;
    Logger logger;
    logger.add_sink(*file);
    logger.set_stdout_level(LogLevel::Debug);

    int pipeFds[2];
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    if (_pipe(pipeFds, 4096, _O_BINARY) != 0)
        return 103;
#else
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    if (signal(SIGPIPE, SIG_DFL) == SIG_ERR || pthread_sigmask(SIG_UNBLOCK, &mask, nullptr) != 0 ||
        pipe(pipeFds) != 0)
        return 103;
#endif
    if (!duplicate_to(pipeFds[1], descriptor(stdout)) || !close_descriptor(pipeFds[1]) ||
        !close_descriptor(pipeFds[0]))
        return 104;
    if (!logger.info("聊天消息") || logger.loggable(LogLevel::Debug))
        return 105;
#ifndef STAR_SYSTEM_FAMILY_WINDOWS
    struct sigaction disposition{};
    if (sigaction(SIGPIPE, nullptr, &disposition) != 0 || disposition.sa_handler != SIG_DFL ||
        pthread_sigmask(SIG_BLOCK, nullptr, &mask) != 0 || sigismember(&mask, SIGPIPE))
        return 106;
#endif

    // Give stdout a working destination again. The failed sink must stay
    // retired, but the same Logger must still deliver the next diagnostic.
    std::unique_ptr<FILE, decltype(&fclose)> output(tmpfile(), &fclose);
    if (!output || !duplicate_to(descriptor(output.get()), descriptor(stdout)))
        return 107;
    clearerr(stdout);
    // dup2 changes the descriptor, not the FILE buffer. Drain any bytes retained
    // after EPIPE before measuring what the next log call writes.
    if (fflush(stdout) != 0 || fseek(output.get(), 0, SEEK_END) != 0)
        return 111;
    auto const before = ftell(output.get());
    if (before < 0)
        return 112;
    logger.set_stdout_level(LogLevel::Info);
    if (!logger.error_exception("after chat", ExceptionDiagnostic(IOException("marker", false))) ||
        fflush(stdout) != 0 || fseek(output.get(), 0, SEEK_END) != 0 ||
        ftell(output.get()) != before)
        return 108;
    auto contents = File::read_file_string(path);
    if (!contents)
        return 109;
    auto const& bytes = contents->utf8();
    auto first = bytes.find("[Info] 聊天消息\n");
    auto second = bytes.find("[Error] after chat:");
    if (first == std::string::npos || second == std::string::npos || first >= second ||
        bytes.find("marker", second) == std::string::npos)
        return 110;
    return 0;
}

int configured_errors(char const* device, char const* mode) {
    prepare_child();
    if (!freopen(device, mode, stdout) || !freopen(device, mode, stderr))
        return 60;
    auto runtime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
    if (!runtime)
        return 61;
    if (!checked_failure(Star::print(*stdout, "must not be discarded")) ||
        !checked_failure(Star::print(*stderr, "must not be discarded")))
        return 62;
    Logger logger;
    if (!logger.error("optional console log") || logger.loggable(LogLevel::Error))
        return 63;
    // A diagnostic failure must return to the caller's error handling instead
    // of terminating before that code can choose its own outcome.
    EmergencyLog::error("original emergency diagnostic after checked failure");
    if (!checked_failure(Star::print(*stderr, "still a real write error")))
        return 64;
    return 0;
}

int emergency_without_stderr() {
    prepare_child();
    if (!remove_output(stderr) || !checked_failure(Star::print(*stderr, "missing stderr")))
        return 70;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    _set_invalid_parameter_handler(nullptr);
#endif
    EmergencyLog::info("startup must continue without a console");
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    prepare_child();
#endif
    bool errorHandled = false;
    auto result = Star::print(*stderr, "caller handles this error");
    if (checked_failure(result)) {
        EmergencyLog::error("caller is reporting the original checked output failure");
        errorHandled = true;
    }
    return errorHandled ? 0 : 71;
}

class NativeRuntimeStdioDeathTest : public ::testing::Test {
protected:
    void SetUp() override {
        previousStyle_ = GTEST_FLAG_GET(death_test_style);
        GTEST_FLAG_SET(death_test_style, "threadsafe");
    }
    void TearDown() override {
        GTEST_FLAG_SET(death_test_style, std::move(previousStyle_));
    }
private:
    std::string previousStyle_;
};

TEST_F(NativeRuntimeStdioDeathTest, OptionalRepairsEitherOrBothAbsentOutputsAndTheirErrorState) {
    for (unsigned missing : {1u, 2u, 3u}) {
        SCOPED_TRACE(missing);
        EXPECT_EXIT(std::_Exit(repair_absent(missing)), ::testing::ExitedWithCode(0), "");
    }
}

TEST_F(NativeRuntimeStdioDeathTest, InheritKeepsRequiredCliWritesChecked) {
    EXPECT_EXIT(std::_Exit(inherit_absent()), ::testing::ExitedWithCode(0), "");
}

TEST_F(NativeRuntimeStdioDeathTest, OptionalPreservesExactRedirectedFileBytes) {
    EXPECT_EXIT(std::_Exit(redirected_file()), ::testing::ExitedWithCode(0), "");
}

#ifdef STAR_SYSTEM_FAMILY_WINDOWS
TEST_F(NativeRuntimeStdioDeathTest, OptionalPreservesCrtOutputWhenNativeSlotIsUnset) {
    EXPECT_EXIT(([] {
                    prepare_child();
                    std::unique_ptr<FILE, decltype(&fclose)> output(tmpfile(), &fclose);
                    if (!output || !duplicate_to(descriptor(output.get()), descriptor(stdout)) ||
                        !SetStdHandle(STD_OUTPUT_HANDLE, nullptr))
                        std::_Exit(95);
                    auto runtime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
                    constexpr std::string_view MARKER = "CRT-only output\n";
                    if (!runtime || !Star::print(*stdout, "{}", MARKER) ||
                        fseek(output.get(), 0, SEEK_SET) != 0)
                        std::_Exit(96);
                    std::array<char, 32> bytes{};
                    auto count = fread(bytes.data(), 1, bytes.size(), output.get());
                    std::_Exit(!ferror(output.get()) && feof(output.get()) &&
                                       std::string_view(bytes.data(), count) == MARKER
                                   ? 0
                                   : 97);
                }()),
                ::testing::ExitedWithCode(0), "");
}
#endif

TEST_F(NativeRuntimeStdioDeathTest, RepairingOneOutputPreservesOtherRedirectedPipe) {
    for (unsigned missing : {1u, 2u}) {
        SCOPED_TRACE(missing);
        EXPECT_EXIT(std::_Exit(redirected_pipe(missing)), ::testing::ExitedWithCode(0), "");
    }
}

TEST_F(NativeRuntimeStdioDeathTest, OptionalAllowsNormalLoggerToWriteRealFileWithoutConsole) {
    EXPECT_EXIT(std::_Exit(file_logger_without_console()), ::testing::ExitedWithCode(0), "");
}

TEST_F(NativeRuntimeStdioDeathTest, BrokenStdoutPipeRetiresOnlyConsoleAndPreservesFileDelivery) {
    EXPECT_EXIT(std::_Exit(broken_stdout_pipe()), ::testing::ExitedWithCode(0), "");
}

TEST_F(NativeRuntimeStdioDeathTest, OptionalDoesNotRepairConfiguredReadOnlyStreams) {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    EXPECT_EXIT(std::_Exit(configured_errors("NUL", "rb")), ::testing::ExitedWithCode(0), "");
#else
    EXPECT_EXIT(std::_Exit(configured_errors("/dev/null", "r")), ::testing::ExitedWithCode(0), "");
#endif
}

TEST_F(NativeRuntimeStdioDeathTest, EmergencyFailureReturnsToCallerWithoutRepairingStderr) {
    EXPECT_EXIT(std::_Exit(emergency_without_stderr()), ::testing::ExitedWithCode(0), "");
}

#ifndef STAR_SYSTEM_FAMILY_WINDOWS
TEST_F(NativeRuntimeStdioDeathTest, OptionalDoesNotReuseClosedInputAsRepairedOutput) {
    EXPECT_EXIT(
        {
            if (close(STDIN_FILENO) != 0)
                std::_Exit(80);
            auto result = repair_absent(3);
            if (result != 0)
                std::_Exit(result);
            errno = 0;
            std::_Exit(fcntl(STDIN_FILENO, F_GETFD) == -1 && errno == EBADF ? 0 : 81);
        },
        ::testing::ExitedWithCode(0), "");
}
#endif

#ifdef STAR_SYSTEM_LINUX
TEST_F(NativeRuntimeStdioDeathTest, OptionalPreservesFullDeviceErrorsAndEmergencyContinuation) {
    EXPECT_EXIT(std::_Exit(configured_errors("/dev/full", "w")), ::testing::ExitedWithCode(0), "");
}

TEST_F(NativeRuntimeStdioDeathTest, RealFileLogSinkStillReportsFullDeviceWriteFailure) {
    EXPECT_EXIT(
        {
            auto sink = FileLogSink::create("/dev/full", LogLevel::Info, false);
            if (!sink)
                std::_Exit(90);
            std::_Exit(checked_failure((*sink)->log("must report ENOSPC", LogLevel::Info)) ? 0
                                                                                           : 91);
        },
        ::testing::ExitedWithCode(0), "");
}
#endif

}  // namespace
#endif
