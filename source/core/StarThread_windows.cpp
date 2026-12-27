#include <windows.h>
import std;
import star.thread_native;
import star.thread;
import star.format;

namespace Star {

std::optional<std::chrono::nanoseconds> Thread::cpu_time() noexcept {
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
        return {};
    auto ticks = [](FILETIME time) {
        return (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    return std::chrono::nanoseconds(100 * (ticks(kernel) + ticks(user)));
}

static DWORD WINAPI run_thread(void* data) {
    unsigned long exceptionStackSize = 131072;
    SetThreadStackGuarantee(&exceptionStackSize);
    static_cast<NativeThread*>(data)->run_worker();
    return 0;
}

std::expected<void, StarException> NativeThread::launch_native_() {
    auto handle = CreateThread(nullptr, 0, run_thread, this, 0, nullptr);
    if (!handle)
        return std::unexpected(
            StarException::format("Failed to create thread, error {}", GetLastError()));
    handle_ = reinterpret_cast<std::uintptr_t>(handle);
    return {};
}

std::expected<void, StarException> NativeThread::join_native_() {
    auto handle = reinterpret_cast<HANDLE>(handle_);
    auto status = WaitForSingleObject(handle, INFINITE);
    if (status == WAIT_FAILED)
        return std::unexpected(
            StarException::format("Failed to join thread, error {}", GetLastError()));
    if (status != WAIT_OBJECT_0)
        return std::unexpected(StarException::format("Unexpected thread wait status {}", status));
    if (!CloseHandle(handle))
        return std::unexpected(
            StarException::format("Failed to close joined thread, error {}", GetLastError()));
    handle_ = 0;
    return {};
}

void Thread::sleep_tail_(std::chrono::steady_clock::duration remaining) {
    // At most 10ms remain. A sub-2ms tail gives up the time slice with Sleep(0).
    Sleep(static_cast<DWORD>(
        std::chrono::duration_cast<std::chrono::milliseconds>(remaining / 2).count()));
}

}  // namespace Star
