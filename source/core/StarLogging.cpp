#include <stdio.h>
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <io.h>
#include <windows.h>
import star.windows_crt;
#else
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <syslog.h>
#endif
import std;
import star.logging;
import star.text_formatter;
import star.string;
import star.set;
import star.map;
import star.list;
import star.bi_map;
import star.file;
import star.io_device;
import star.format;
import star.output_proxy;
import star.time;

import star.array;
import star.vector;
import star.line;
import star.poly;
import star.algorithm;
namespace Star {

LogSink::LogSink() : level_(LogLevel::Info) {}

LogSink::~LogSink() = default;

void LogSink::set_level(LogLevel level) {
    level_ = level;
}

LogLevel LogSink::level() const noexcept {
    return level_;
}

namespace {

bool write_stdout_log(std::string_view line) {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    // Inspect the CRT's actual destination: it can differ from GetStdHandle
    // after redirection, and a closed descriptor must not terminate the process.
    auto previous = ::_set_thread_local_invalid_parameter_handler(
        [](wchar_t const*, wchar_t const*, wchar_t const*, unsigned, std::uintptr_t) {});
    auto restore =
        make_scope_exit([previous] { ::_set_thread_local_invalid_parameter_handler(previous); });
    auto descriptor = ::_fileno(stdout);
    if (descriptor < 0)
        return false;
    auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
    DWORD mode;
    if (!GetConsoleMode(handle, &mode))
        return Star::write_text(*stdout, line).has_value();

    // Bypass the console code page. Bound each conversion and console write
    // without splitting UTF-8 characters between chunks.
    std::array<wchar_t, 4096> wide;
    while (!line.empty()) {
        auto chunk = ExceptionSummary::prefix(line, wide.size());
        auto count = MultiByteToWideChar(CP_UTF8, 0, chunk.data(), static_cast<int>(chunk.size()),
                                         wide.data(), static_cast<int>(wide.size()));
        if (!count)
            return false;
        DWORD written;
        if (!WriteConsoleW(handle, wide.data(), count, &written, nullptr) ||
            written != static_cast<DWORD>(count))
            return false;
        line.remove_prefix(chunk.size());
    }
    return true;
#else
    // A closed reader can terminate the process before stdio reports EPIPE.
    // Block only this thread and leave any previously pending SIGPIPE alone.
    sigset_t mask, previous, pending;
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    if (pthread_sigmask(SIG_BLOCK, &mask, &previous) != 0)
        return false;
    auto restore = make_scope_exit([&] { pthread_sigmask(SIG_SETMASK, &previous, nullptr); });
    bool alreadyPending = sigismember(&previous, SIGPIPE) && sigpending(&pending) == 0 &&
                          sigismember(&pending, SIGPIPE);
    if (Star::write_text(*stdout, line))
        return true;
    if (!alreadyPending) {
#ifdef STAR_SYSTEM_LINUX
        // No signal is queued for some failures (e.g. ENOSPC or ignored
        // SIGPIPE). Never wait for a future signal to complete a log call.
        constexpr timespec NO_WAIT{};
        while (sigtimedwait(&mask, nullptr, &NO_WAIT) == -1 && errno == EINTR) {}
#else
        // Darwin has sigwait but not sigtimedwait.
        if (sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE)) {
            int signal;
            sigwait(&mask, &signal);
        }
#endif
    }
    return false;
#endif
}

}  // namespace

std::expected<void, StarException> StdoutLogSink::log(std::string_view msg, LogLevel level) {
    std::lock_guard locker(logMutex_);
    if (disabled_)
        return {};
    auto name = enum_name<LOG_LEVEL_NAMES>(level);
    if (!name)
        return std::unexpected(std::move(name.error()));
    TextBuffer line;
    std::format_to(std::back_inserter(line), "[{}] {}\n", *name, msg);
    if (!write_stdout_log(line.view()))
        disabled_ = true;
    return {};
}

std::expected<std::shared_ptr<FileLogSink>, StarException>
FileLogSink::create(String const& filename, LogLevel level, bool truncate, std::uint64_t sizeLimit,
                    unsigned backups, std::optional<String> backupFilename) {
    auto sink = std::make_shared<FileLogSink>(ConstructionKey{}, filename, sizeLimit, backups,
                                              std::move(backupFilename).value_or(filename));
    if (auto opened =
            sink->output_.open(truncate ? IOMode::Write | IOMode::Append | IOMode::Truncate
                                        : IOMode::Write | IOMode::Append);
        !opened)
        return std::unexpected(std::move(opened.error()));
    if (sizeLimit && !truncate) {
        auto size = sink->output_.size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        sink->size_ = static_cast<std::uint64_t>(*size);
    }
    sink->set_level(level);
    return sink;
}

std::expected<void, StarException> FileLogSink::log(std::string_view msg, LogLevel level) {
    std::lock_guard locker(logMutex_);
    auto timestamp = time::local_time(std::chrono::system_clock::now());
    if (!timestamp)
        return std::unexpected(std::move(timestamp.error()));
    auto name = enum_name<LOG_LEVEL_NAMES>(level);
    if (!name)
        return std::unexpected(std::move(name.error()));
    // Keep ordinary records in the sink, not an occasional oversized diagnostic.
    constexpr std::size_t MAX_CACHED_MESSAGE = 8uz * 1024;
    constexpr std::size_t LINE_FRAMING = std::string_view("[00:00:00.000] [] \n").size();
    std::string oversized;
    auto& line = msg.size() <= MAX_CACHED_MESSAGE ? line_ : oversized;
    line.clear();
    line.reserve(LINE_FRAMING + name->size() + msg.size());
    std::format_to(std::back_inserter(line), "[{:%H:%M:%S}] [{}] ", *timestamp, *name);
    line.append(msg);
    line.push_back('\n');
    if (sizeLimit_) {
        if (!size_) {
            auto size = output_.size();
            if (!size)
                return std::unexpected(std::move(size.error()));
            size_ = static_cast<std::uint64_t>(*size);
        }
        if (*size_ && (*size_ >= sizeLimit_ || line.size() > sizeLimit_ - *size_)) {
            if (auto backup =
                    File::backup_file_in_sequence(output_.file_name(), backupFilename_, backups_);
                !backup)
                return backup;
            if (auto opened = output_.open(IOMode::Write | IOMode::Append | IOMode::Truncate);
                !opened)
                return opened;
            size_ = 0;
        }
    }
    auto written = output_.write_full(line);
    if (sizeLimit_) {
        if (written)
            *size_ += line.size();
        else
            size_.reset();
    }
    return written;
}

void Logger::add_sink(std::shared_ptr<LogSink> sink) {
    std::shared_ptr<SinkRegistry const> retired;
    {
        std::lock_guard locker(registryMutex_);
        if (sinks_->contains(sink))
            return;
        auto next = std::make_shared<SinkRegistry>(*sinks_);
        next->insert(std::move(sink));
        retired = std::exchange(sinks_, std::move(next));
    }
}

void Logger::remove_sink(std::shared_ptr<LogSink> const& sink) {
    std::shared_ptr<SinkRegistry const> retired;
    {
        std::lock_guard locker(registryMutex_);
        if (!sinks_->contains(sink))
            return;
        auto next = std::make_shared<SinkRegistry>(*sinks_);
        next->erase(sink);
        retired = std::exchange(sinks_, std::move(next));
    }
}

void Logger::set_stdout_level(LogLevel level) {
    stdoutSink_->set_level(level);
}

void Logger::remove_stdout_sink() {
    remove_sink(stdoutSink_);
}

std::shared_ptr<Logger::SinkRegistry const> Logger::sink_snapshot_(LogLevel level) {
    std::lock_guard locker(registryMutex_);
    if (!accepts_(*sinks_, level))
        return {};
    return sinks_;
}

bool Logger::accepts_(SinkRegistry const& sinks, LogLevel level) {
    return std::any_of(sinks.begin(), sinks.end(), [level](std::shared_ptr<LogSink> const& sink) {
        return sink->accepts(level);
    });
}

std::expected<void, StarException> Logger::dispatch_(SinkRegistry const& sinks, LogLevel level,
                                                     std::string_view message) {
    std::lock_guard locker(dispatchMutex_);
    return dispatch_locked_(sinks, level, message);
}

std::expected<void, StarException>
Logger::dispatch_locked_(SinkRegistry const& sinks, LogLevel level, std::string_view message) {
    // The pre-format check is only a hint. Threshold changes during
    // formatting or while waiting for another dispatch remain effective.
    for (auto const& sink : sinks) {
        if (sink->accepts(level)) {
            auto result = sink->log(message, level);
            if (!result)
                return std::unexpected(
                    std::move(result.error())
                        .with_context(Star::format("While writing log message: {}", message)));
        }
    }
    return {};
}

std::expected<void, StarException> Logger::log(LogLevel level, std::string_view msg) {
    auto sinks = sink_snapshot_(level);
    if (!sinks)
        return {};
    return dispatch_(*sinks, level, msg);
}

namespace {

constexpr auto REPORT_INTERVAL = std::chrono::seconds(5);
constexpr unsigned TRIP_THRESHOLD = 3;

// Compare the structured origin, not rendered text (positions, stacks and
// other live state vary). Shared payloads take the pointer equality path.
bool same_fault(ExceptionSummary const& a, ExceptionSummary const& b) {
    auto equal = [](auto const& left, auto const& right) {
        return left == right || (left && right && *left == *right);
    };
    return &a == &b ||
           (a.kind == b.kind && a.category == b.category && a.reason == b.reason &&
            a.operation == b.operation && a.asset == b.asset &&
            a.assetProvider == b.assetProvider && a.referrer == b.referrer &&
            a.referrerProvider == b.referrerProvider && a.patch == b.patch &&
            a.patchProvider == b.patchProvider && a.directiveGroup == b.directiveGroup &&
            equal(a.imageCall, b.imageCall) && equal(a.render, b.render) &&
            equal(a.triggers, b.triggers) && equal(a.media, b.media) && equal(a.json, b.json) &&
            (a.entity == b.entity || (a.entity && b.entity && a.entity->same_origin(*b.entity))) &&
            std::ranges::equal(a.locations, b.locations, [](auto const& x, auto const& y) {
                return x.source == y.source && x.line == y.line && x.provider == y.provider;
            }));
}

}  // namespace

bool FaultCircuit::blocked(Logger const& logger, std::uint64_t revision) noexcept {
    if (state_ && (revision != revision_ || state_->epoch != logger.fault_epoch()))
        success();
    revision_ = revision;
    return state_ && state_->streak == TRIP_THRESHOLD &&
           std::chrono::steady_clock::now() < state_->retry;
}

std::expected<void, StarException> FaultCircuit::failure(Logger& logger, std::string_view operation,
                                                         ExceptionDiagnostic const& error,
                                                         LogLevel level) {
    auto const& summary = error.diagnostic_summary();
    auto epoch = logger.fault_epoch();
    bool same = state_ && epoch == state_->epoch && state_->operation == operation &&
                same_fault(*state_->summary, *summary);
    unsigned prior = same ? state_->streak : 0;
    unsigned streak = std::min(prior + 1, TRIP_THRESHOLD);
    // A failed probe extends the cooldown, not the stream of notifications.
    auto trip = streak == TRIP_THRESHOLD && prior < TRIP_THRESHOLD;
    auto logged = logger.report_(level, operation, error, trip);
    if (logged)
        state_ =
            std::make_shared<Failure>(summary, std::string(operation), epoch,
                                      std::chrono::steady_clock::now() + REPORT_INTERVAL, streak);
    return logged;
}

std::expected<void, StarException> Logger::log_exception(LogLevel level, std::string_view operation,
                                                         ExceptionDiagnostic const& diagnostic) {
    return report_(level, operation, diagnostic, false);
}

std::expected<void, StarException> Logger::report_(LogLevel level, std::string_view operation,
                                                   ExceptionDiagnostic const& diagnostic,
                                                   bool trip) {
    auto sinks = sink_snapshot_(level);
    if (!sinks)
        return {};

    // Serialize the decision with emission, including same-thread sink reentry.
    std::lock_guard locker(dispatchMutex_);
    if (!accepts_(*sinks, level))
        return {};
    auto const& summary = diagnostic.diagnostic_summary();
    // Never collapse cleanup errors or plain I/O failures such as failed
    // storage writes. Media decoder errors have their own structured origin.
    bool limited = level >= LogLevel::Warn && !diagnostic.has_related_error() &&
                   (!diagnostic.is<IOException>() || summary->media);
    std::uint64_t deliveryId = 0;
    std::uint64_t repeats = 0;
    if (limited) {
        bool debug = accepts_(*sinks, LogLevel::Debug);
        auto matches = [&](RepeatedException const& entry) {
            auto const& record = entry.record;
            return record.level == level && entry.debug == debug && record.operation == operation &&
                   same_fault(*record.summary, *summary);
        };
        std::lock_guard history(repeatsMutex_);
        auto now = std::chrono::steady_clock::now();
        auto entry = std::ranges::find_if(repeatedExceptions_, matches);
        auto increment = [](std::uint64_t& n) {
            if (n != std::numeric_limits<std::uint64_t>::max())
                ++n;
        };
        auto sequence = ++sequence_;
        if (entry != repeatedExceptions_.end()) {
            entry->seen = sequence;
            increment(entry->record.count);
            increment(entry->repeats);
            // Many instances can hit the same bad part on the same frame.
            // Announce the first trip immediately, then share the normal window.
            if (now - entry->reported < REPORT_INTERVAL && (!trip || entry->record.trips)) {
                if (trip)
                    increment(entry->record.trips);
                return {};
            }
            repeats = std::exchange(entry->repeats, 0);
            entry->reported = now;
        } else {
            if (repeatedExceptions_.size() == 128)
                repeatedExceptions_.erase(
                    std::ranges::min_element(repeatedExceptions_, {}, &RepeatedException::seen));
            repeatedExceptions_.push_back(
                {{0, level, std::string(operation), summary}, debug, now, sequence});
            entry = std::prev(repeatedExceptions_.end());
        }
        if (trip)
            increment(entry->record.trips);
        if (!entry->record.id || trip)
            entry->record.id = ++notification_;
        entry->deliveryId = deliveryId = sequence;
    }
    auto message = repeats == 0
                       ? Star::format("{}: {}", operation, Star::exception_summary(diagnostic))
                       : Star::format("{}: repeated {} additional times: {}", operation, repeats,
                                      Star::exception_summary(diagnostic));
    if (trip)
        message += "\n  Repeated failure: suspending this operation for 5 seconds";
    constexpr std::size_t MAX_ENTITY_REPORT = 8192;
    if ((summary->entity || summary->triggers) && message.size() > MAX_ENTITY_REPORT) {
        constexpr std::string_view SUFFIX = "\n  ... truncated; see Debug details";
        message.resize(ExceptionSummary::prefix(message, MAX_ENTITY_REPORT - SUFFIX.size()).size());
        message.append(SUFFIX);
    }
    auto result = dispatch_locked_(*sinks, level, message);
    // A summary callback can enable or disable details on the retained snapshot.
    if (result && repeats == 0 && accepts_(*sinks, LogLevel::Debug))
        result = dispatch_locked_(*sinks, LogLevel::Debug,
                                  Star::format("{} details:\n{}", operation,
                                               Star::output_exception(diagnostic, true)));

    // Retry a failed delivery, but don't erase a newer one installed by a callback.
    if (!result && limited) {
        std::lock_guard history(repeatsMutex_);
        std::erase_if(repeatedExceptions_, [deliveryId](RepeatedException const& entry) {
            return entry.deliveryId == deliveryId;
        });
    }
    return result;
}

void Logger::reset_exception_repeats() {
    std::lock_guard history(repeatsMutex_);
    repeatedExceptions_.clear();
    ++epoch_;
}

std::vector<FaultRecord> Logger::recent_faults(std::size_t limit) {
    std::lock_guard locker(dispatchMutex_);
    std::lock_guard history(repeatsMutex_);
    limit = std::min(limit, repeatedExceptions_.size());
    std::vector<FaultRecord> records;
    if (limit == 0)
        return records;
    std::vector<std::reference_wrapper<RepeatedException const>> order;
    order.reserve(repeatedExceptions_.size());
    for (auto const& entry : repeatedExceptions_)
        order.emplace_back(entry);
    std::ranges::partial_sort(order, order.begin() + limit, std::greater{},
                              &RepeatedException::seen);
    records.reserve(limit);
    for (std::size_t i = 0; i < limit; ++i)
        records.push_back(order[i].get().record);
    return records;
}

std::expected<void, StarException> Logger::error_exception(std::string_view operation,
                                                           ExceptionDiagnostic const& diagnostic) {
    return log_exception(LogLevel::Error, operation, diagnostic);
}

std::expected<void, StarException> Logger::warn_exception(std::string_view operation,
                                                          ExceptionDiagnostic const& diagnostic) {
    return log_exception(LogLevel::Warn, operation, diagnostic);
}

Logger::Logger()
    : stdoutSink_(std::make_shared<StdoutLogSink>()),
      sinks_(std::make_shared<SinkRegistry>(
          std::initializer_list<std::shared_ptr<LogSink>>{stdoutSink_})) {}

bool Logger::loggable(LogLevel level) {
    std::lock_guard locker(registryMutex_);
    return accepts_(*sinks_, level);
}

void EmergencyLog::log(LogLevel, std::string_view message) {
    auto emitted = [&] {
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
        // An invalid descriptor must reach the fallback, not the CRT's default
        // invalid-parameter termination. Leave the caller's thread policy intact.
        auto previous = ::_set_thread_local_invalid_parameter_handler(
            [](wchar_t const*, wchar_t const*, wchar_t const*, unsigned, std::uintptr_t) {});
        auto restore = make_scope_exit(
            [previous] { ::_set_thread_local_invalid_parameter_handler(previous); });
#endif
        return Star::println(*stderr, "{}", message);
    }();
    if (emitted)
        return;

    // Diagnostics cannot decide the caller's control flow or prevent its error
    // dialog. Keep the write failure and original message on a stdio-independent
    // system channel; file and custom sinks still propagate their I/O errors.
    auto diagnostic = Star::format("Asterbound emergency output failed: {}\n{}",
                                   Star::exception_summary(emitted.error()), message);
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    String text(std::move(diagnostic));
    auto wide = text.to_wstring();
    if (wide) {
        OutputDebugStringW(wide->c_str());
        return;
    }
    TextBuffer escaped;
    for (unsigned char byte : text.utf8()) {
        if ((byte >= 0x20 && byte < 0x7f) || byte == '\n' || byte == '\r' || byte == '\t')
            escaped.push_back(static_cast<char>(byte));
        else
            std::format_to(std::back_inserter(escaped), "\\x{:02X}", byte);
    }
    OutputDebugStringA(std::move(escaped).str().c_str());
#else
    ::syslog(LOG_ERR, "%s", diagnostic.c_str());
#endif
}

String LogMap::get_value(String const& key) const {
    std::lock_guard lock(mutex_);
    return values_.value(key);
}

void LogMap::set_value(String const& key, String const& value) {
    std::lock_guard lock(mutex_);
    values_.insert_or_assign(key, value);
}

void LogMap::set_value(String const& key, String&& value) {
    std::lock_guard lock(mutex_);
    values_.insert_or_assign(key, std::move(value));
}

Map<String, String> LogMap::snapshot() const {
    std::lock_guard lock(mutex_);
    return Map<String, String>::from(values_);
}

Map<String, String> LogMap::drain() {
    auto detached = [&] {
        std::lock_guard lock(mutex_);
        return std::move(values_);
    }();
    Map<String, String> sorted;
    for (auto&& [key, value] : detached)
        sorted.emplace(key, std::move(value));
    return sorted;
}

void LogMap::restore_missing(Map<String, String> const& drained) {
    std::lock_guard lock(mutex_);
    for (auto const& [key, value] : drained)
        values_.try_emplace(key, value);
}

void LogMap::clear() {
    std::lock_guard lock(mutex_);
    values_.clear();
}

namespace {

template <typename T>
concept spatial_log_value = std::copy_constructible<T>;

template <spatial_log_value T>
void append_capped(Deque<T>& values, T value, std::size_t maximum) {
    values.push_back(std::move(value));
    while (values.size() > maximum)
        values.pop_front();
}

template <spatial_log_value T>
Deque<T> query_spatial(StringMap<Deque<T>>& spaces, std::string_view space, bool andClear) {
    auto found = spaces.find(space);
    if (found == spaces.end())
        return {};
    if (andClear)
        return std::exchange(found->second, {});
    return found->second;
}

}  // namespace

void SpatialLogger::log_poly(std::string_view space, PolyF const& poly, Vec4B const& color) {
    if (!observed())
        return;

    std::lock_guard locker(mutex_);
    auto& lines = lines_[space];

    auto sides = poly.sides();
    auto first = sides > MAX_LINES ? sides - MAX_LINES : 0;
    if (first != 0)
        lines.clear();
    for (std::size_t i = first; i < sides; ++i) {
        auto side = poly.side(i);
        append_capped(lines, Line{.begin = side.min(), .end = side.max(), .color = color},
                      MAX_LINES);
    }
}

void SpatialLogger::log_line(std::string_view space, Line2F const& line, Vec4B const& color) {
    log_line(space, line.min(), line.max(), color);
}

void SpatialLogger::log_line(std::string_view space, Vec2F const& begin, Vec2F const& end,
                             Vec4B const& color) {
    if (!observed())
        return;

    std::lock_guard locker(mutex_);
    auto& lines = lines_[space];

    append_capped(lines, Line{.begin = begin, .end = end, .color = color}, MAX_LINES);
}

void SpatialLogger::log_point(std::string_view space, Vec2F const& position, Vec4B const& color) {
    if (!observed())
        return;

    std::lock_guard locker(mutex_);
    auto& points = points_[space];

    append_capped(points, Point{.position = position, .color = color}, MAX_POINTS);
}

void SpatialLogger::log_text(std::string_view space, String text, Vec2F const& position,
                             Vec4B const& color) {
    if (!observed())
        return;

    std::lock_guard locker(mutex_);
    auto& texts = text_[space];

    append_capped(texts, LogText{.text = std::move(text), .position = position, .color = color},
                  MAX_TEXT);
}

Deque<SpatialLogger::Line> SpatialLogger::get_lines(std::string_view space, bool andClear) {
    std::lock_guard locker(mutex_);
    return query_spatial(lines_, space, andClear);
}

Deque<SpatialLogger::Point> SpatialLogger::get_points(std::string_view space, bool andClear) {
    std::lock_guard locker(mutex_);
    return query_spatial(points_, space, andClear);
}

Deque<SpatialLogger::LogText> SpatialLogger::get_text(std::string_view space, bool andClear) {
    std::lock_guard locker(mutex_);
    return query_spatial(text_, space, andClear);
}

void SpatialLogger::clear() {
    decltype(lines_) lines;
    decltype(points_) points;
    decltype(text_) text;
    {
        std::lock_guard locker(mutex_);
        lines = std::move(lines_);
        points = std::move(points_);
        text = std::move(text_);
    }  // Move while locked to deallocate contents while unlocked.
}

bool SpatialLogger::observed() const noexcept {
    return observed_;
}

void SpatialLogger::set_observed(bool observed) {
    observed_ = observed;
}
}  // namespace Star
