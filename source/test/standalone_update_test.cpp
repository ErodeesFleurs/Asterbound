#include <sys/ioctl.h>
#include <unistd.h>

#include "SDL3/SDL.h"
#include "gtest/gtest.h"

import std;
import star.application_controller;
import star.native_runtime;
import star.standalone_update;

namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using Star::StandaloneUpdate;
using State = Star::StandaloneUpdateState;

constexpr std::string_view READY = "READY\n", COMMIT = "COMMIT\n";

thread_local bool gShortCommit = false;

template <typename Predicate>
bool wait_until(Predicate predicate) {
    auto deadline = std::chrono::steady_clock::now() + 2s;
    do {
        if (predicate())
            return true;
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

bool publish(fs::path const& path, std::string_view contents = {}) {
    auto staging = path;
    staging += ".writing";
    std::ofstream file(staging, std::ios::binary);
    file << contents;
    file.close();
    if (!file)
        return false;
    std::error_code error;
    fs::rename(staging, path, error);
    return !error;
}

std::string read_report(fs::path const& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

int run_helper(fs::path const& directory, std::string_view scenario) {
    if (scenario == "exit")
        return 3;

    if (scenario == "split" || scenario == "partial") {
        constexpr auto PREFIX_SIZE = READY.size() - 1;
        if (write(STDOUT_FILENO, READY.data(), PREFIX_SIZE) != PREFIX_SIZE || !wait_until([] {
                // Confirm the first fragment was actually consumed from the pipe.
                int pending;
                return ioctl(STDOUT_FILENO, FIONREAD, &pending) == 0 && pending == 0;
            }) ||
            !publish(directory / "prefix-consumed") ||
            !wait_until([&] { return fs::exists(directory / "continue"); }))
            return 1;
        if (scenario == "partial")
            return 0;
        if (write(STDOUT_FILENO, READY.data() + PREFIX_SIZE, 1) != 1)
            return 1;
    } else if (scenario == "short" &&
               write(STDOUT_FILENO, READY.data(), READY.size()) != READY.size()) {
        return 1;
    }

    if (!publish(directory / "reading"))
        return 1;
    std::string command;
    std::array<char, COMMIT.size() + 1> buffer;
    while (command.size() < COMMIT.size()) {
        auto count = read(STDIN_FILENO, buffer.data(), buffer.size());
        if (count < 0)
            return 1;
        if (count == 0)
            break;
        command.append(buffer.data(), count);
    }
    if (!publish(directory / "command", command))
        return 1;
    if (scenario == "split" || scenario == "cancel") {
        if (!wait_until([&] { return fs::exists(directory / "finish"); })) {
            publish(directory / "timed-out");
            return 1;
        }
        if (!publish(directory / "done"))
            return 1;
    }
    return 0;
}

class StandaloneUpdatePipe : public testing::Test {
protected:
    void SetUp() override {
        // main() supplies an owned TMPDIR for the staged helper and rendezvous files.
        auto path = (fs::path(std::getenv("TMPDIR")) / "case-XXXXXX").native();
        ASSERT_NE(mkdtemp(path.data()), nullptr);
        directory_ = std::move(path);
    }

    void TearDown() override {
        update_.shutdown();
        gShortCommit = false;
        if (!directory_.empty()) {
            // Unblock an owned helper even if an assertion aborted a test early.
            for (auto gate : {"continue", "finish"}) {
                if (!fs::exists(directory_ / gate))
                    publish(directory_ / gate);
            }
        }
    }

    void start(std::string_view scenario) {
        update_.capture_launch({"--pipe-fixture", directory_.native(), std::string(scenario)});
        ASSERT_EQ(update_.state(), State::Ready);
        ASSERT_FALSE(update_.poll());
        update_.start("9.9.9");
        ASSERT_EQ(update_.state(), State::Preparing);
    }

    bool poll_until_file(char const* name) {
        return wait_until([&] {
            EXPECT_FALSE(update_.poll());
            return fs::exists(directory_ / name);
        });
    }

    bool poll_until_state(State expected) {
        return wait_until([&] {
            EXPECT_FALSE(update_.poll());
            return update_.state() == expected;
        });
    }

    StandaloneUpdate update_;
    fs::path directory_;
};
}  // namespace

extern "C" size_t __real_SDL_WriteIO(SDL_IOStream*, void const*, size_t);
extern "C" size_t __wrap_SDL_WriteIO(SDL_IOStream* stream, void const* bytes, size_t size) {
    if (std::exchange(gShortCommit, false))
        return __real_SDL_WriteIO(stream, bytes, size / 2);
    return __real_SDL_WriteIO(stream, bytes, size);
}

TEST_F(StandaloneUpdatePipe, CommitsSplitReadyWithoutWaitingForHelper) {
    ASSERT_NO_FATAL_FAILURE(start("split"));
    ASSERT_TRUE(poll_until_file("prefix-consumed"));
    EXPECT_EQ(update_.state(), State::Preparing);
    EXPECT_FALSE(update_.poll());  // No remaining bytes, but the output pipe is still open.
    ASSERT_TRUE(publish(directory_ / "continue"));
    ASSERT_TRUE(wait_until([&] { return update_.poll(); }));
    EXPECT_EQ(update_.state(), State::Restarting);
    ASSERT_TRUE(wait_until([&] { return fs::exists(directory_ / "command"); }));
    EXPECT_EQ(read_report(directory_ / "command"), COMMIT);
    EXPECT_FALSE(fs::exists(directory_ / "timed-out"));
    ASSERT_TRUE(publish(directory_ / "finish"));
    EXPECT_TRUE(wait_until([&] { return fs::exists(directory_ / "done"); }));
}

TEST_F(StandaloneUpdatePipe, FailsOnHelperExitBeforeReady) {
    ASSERT_NO_FATAL_FAILURE(start("exit"));
    EXPECT_TRUE(poll_until_state(State::Failed));
}

TEST_F(StandaloneUpdatePipe, DoesNotCommitAnUnterminatedReady) {
    ASSERT_NO_FATAL_FAILURE(start("partial"));
    ASSERT_TRUE(poll_until_file("prefix-consumed"));
    EXPECT_EQ(update_.state(), State::Preparing);
    ASSERT_TRUE(publish(directory_ / "continue"));
    EXPECT_TRUE(poll_until_state(State::Failed));
}

TEST_F(StandaloneUpdatePipe, CancelClosesInputWithoutAnotherPoll) {
    ASSERT_NO_FATAL_FAILURE(start("cancel"));
    ASSERT_TRUE(poll_until_file("reading"));
    update_.cancel();
    EXPECT_EQ(update_.state(), State::Cancelling);
    ASSERT_TRUE(wait_until([&] { return fs::exists(directory_ / "command"); }));
    EXPECT_TRUE(read_report(directory_ / "command").empty());
    ASSERT_TRUE(publish(directory_ / "finish"));
    EXPECT_TRUE(poll_until_state(State::Ready));
}

TEST_F(StandaloneUpdatePipe, PartialCommitDoesNotAuthorizeExit) {
    ASSERT_NO_FATAL_FAILURE(start("short"));
    gShortCommit = true;
    ASSERT_TRUE(poll_until_state(State::Failed));
    ASSERT_TRUE(fs::exists(directory_ / "command"));
    EXPECT_EQ(read_report(directory_ / "command"), "COM");
}

int main(int argc, char** argv) {
    if (argc == 8 && std::string_view(argv[1]) == "--install" &&
        std::string_view(argv[5]) == "--pipe-fixture")
        return run_helper(argv[6], argv[7]);

    auto native = Star::NativeRuntime::create();
    if (!native || !SDL_Init(0))
        return 1;
    auto temporary = (fs::temp_directory_path() / "asterbound-pipe-XXXXXX").native();
    if (!mkdtemp(temporary.data()))
        return 1;
    int status = 1;
    if (!setenv("TMPDIR", temporary.c_str(), 1)) {
        testing::InitGoogleTest(&argc, argv);
        status = RUN_ALL_TESTS();
    }
    std::error_code error;
    fs::remove_all(temporary, error);
    SDL_Quit();
    return error ? 1 : status;
}
