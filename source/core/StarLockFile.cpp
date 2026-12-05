#include <stdio.h>
import std;
import star.format;
import star.string;
import star.lock_file;

namespace Star {
namespace {
void report_unlock_error(std::expected<void, StarException> result, std::string_view operation) {
    if (!result) {
        if (auto written = Star::print(*stderr, "Error unlocking file during {}: {}\n", operation,
                                       result.error().what());
            !written)
            std::_Exit(1);
    }
}
}  // namespace

LockFile::LockFile(String filename) : filename_(std::move(filename)) {}

LockFile::LockFile(LockFile&& other) noexcept
    : filename_(std::move(other.filename_)),
      handle_(std::exchange(other.handle_, INVALID_HANDLE)) {}

LockFile& LockFile::operator=(LockFile&& other) noexcept {
    if (this != std::addressof(other)) {
        report_unlock_error(unlock(), "move assignment");
        filename_ = std::move(other.filename_);
        handle_ = std::exchange(other.handle_, INVALID_HANDLE);
    }
    return *this;
}

LockFile::~LockFile() {
    report_unlock_error(unlock(), "destruction");
}

std::expected<std::optional<LockFile>, StarException>
LockFile::try_acquire(String filename, std::int64_t timeoutMs) {
    LockFile file(std::move(filename));
    auto acquired = file.lock(timeoutMs);
    if (!acquired)
        return std::unexpected(std::move(acquired.error()));
    if (!*acquired)
        return std::nullopt;
    return std::optional(std::move(file));
}

std::expected<void, StarException> LockFile::unlock() {
    if (!owns_lock())
        return {};
    return close_native_(std::exchange(handle_, INVALID_HANDLE));
}

LockFile::RetryWindow::RetryWindow(std::int64_t timeoutMs) : deadline_(Clock::time_point::max()) {
    using namespace std::chrono;
    constexpr auto MAX_INTERVAL = milliseconds(25);
    if (timeoutMs <= 0) {
        interval_ = timeoutMs == 0 ? milliseconds::zero() : MAX_INTERVAL;
        return;
    }
    auto now = Clock::now();
    auto budget = milliseconds(timeoutMs);
    if (budget < floor<milliseconds>(deadline_ - now))
        deadline_ = now + budget;
    interval_ = std::clamp(budget / 4, milliseconds(1), MAX_INTERVAL);
}

bool LockFile::RetryWindow::wait() const {
    if (interval_.count() == 0)
        return false;
    auto now = Clock::now();
    if (now >= deadline_)
        return false;
    std::this_thread::sleep_for(std::min<Clock::duration>(interval_, deadline_ - now));
    return Clock::now() < deadline_;
}
}  // namespace Star
