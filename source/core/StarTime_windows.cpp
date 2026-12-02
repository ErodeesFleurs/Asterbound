#include <time.h>
import std;
import star.format;

namespace Star { namespace time {

std::expected<std::tm, StarException> local_calendar_time(std::time_t time) {
    // The Windows CRT keeps localtime's buffer per thread; copy it immediately.
    auto calendar = std::localtime(&time);
    if (!calendar)
        return std::unexpected(
            StarException("Could not convert system time to local calendar time"));
    return *calendar;
}

}}  // namespace Star::time
