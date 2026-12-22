#include <pthread.h>
#include <signal.h>

import std;
import star.signal_handler;

#include "gtest/gtest.h"

namespace {
using Star::SignalHandler;

static_assert(std::is_nothrow_move_constructible_v<SignalHandler>);
static_assert(!std::is_copy_constructible_v<SignalHandler>);
static_assert(!std::is_move_assignable_v<SignalHandler>);

constexpr std::array HANDLED_SIGNALS{SIGSEGV, SIGILL, SIGFPE, SIGBUS, SIGINT};
volatile sig_atomic_t gRestoredSignal = 0;

void previous_handler(int signalNumber) noexcept {
    gRestoredSignal = signalNumber;
}

bool unblock_signals() {
    sigset_t mask;
    if (sigemptyset(&mask) != 0)
        return false;
    for (int signalNumber : HANDLED_SIGNALS)
        if (sigaddset(&mask, signalNumber) != 0)
            return false;
    return ::pthread_sigmask(SIG_UNBLOCK, &mask, nullptr) == 0;
}

int exercise_owner() {
    struct sigaction original{};
    original.sa_handler = previous_handler;
    original.sa_flags = SA_RESTART;
    if (!unblock_signals() || sigemptyset(&original.sa_mask) != 0 ||
        sigaddset(&original.sa_mask, SIGUSR1) != 0)
        return 1;
    for (int signalNumber : HANDLED_SIGNALS)
        if (::sigaction(signalNumber, &original, nullptr) != 0)
            return 2;
    {
        std::optional<SignalHandler> owner;
        {
            auto result = SignalHandler::create();
            if (!result)
                return 3;
            owner.emplace(std::move(*result));
            if (owner->interrupted())
                return 4;
            int delivered = -1;
            std::thread worker([&] { delivered = ::raise(SIGINT); });
            worker.join();
            if (delivered != 0 || !owner->interrupted() || result->interrupted())
                return 5;
        }
        if (SignalHandler::create() || !owner->interrupted() || gRestoredSignal != 0)
            return 6;
    }
    if (SignalHandler::create())
        return 9;
    for (int signalNumber : HANDLED_SIGNALS) {
        struct sigaction restored{};
        if (::sigaction(signalNumber, nullptr, &restored) != 0 ||
            restored.sa_handler != previous_handler || !(restored.sa_flags & SA_RESTART) ||
            sigismember(&restored.sa_mask, SIGUSR1) != 1)
            return 7;
        if (::raise(signalNumber) != 0 || gRestoredSignal != signalNumber)
            return 8;
    }
    return 0;
}

TEST(SignalHandlerDeathTest, ExclusiveMovedOwnerCapturesStickyInterruptAndRestoresDispositions) {
    EXPECT_EXIT(std::_Exit(exercise_owner()), ::testing::ExitedWithCode(0), "");
}

int raise_fatal(int signalNumber) {
    auto owner = SignalHandler::create();
    if (!owner || !unblock_signals())
        return 1;
    ::raise(signalNumber);
    return 2;
}

TEST(SignalHandlerDeathTest, FatalSignalsWriteDiagnosticAndExitWithSignalStatus) {
    struct FatalCase {
        int signalNumber;
        std::string diagnostic;
    };
    for (auto const& fatal : {FatalCase{SIGSEGV, "Segfault Encountered!\n"},
                              {SIGILL, "Illegal Instruction Encountered!\n"},
                              {SIGFPE, "Floating Point Exception Encountered!\n"},
                              {SIGBUS, "Bus Error Encountered!\n"}}) {
        SCOPED_TRACE(fatal.signalNumber);
        EXPECT_EXIT(std::_Exit(raise_fatal(fatal.signalNumber)),
                    ::testing::ExitedWithCode(128 + fatal.signalNumber), fatal.diagnostic);
    }
}
}  // namespace
