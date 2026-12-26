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
    auto opened = sink->output_.open(truncate ? IOMode::Write | IOMode::Append | IOMode::Truncate
                                              : IOMode::Write | IOMode::Append);
    if (!opened)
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
    constexpr std::size_t MAX_CACHED_MESSAGE = 8 * 1024;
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
            auto backup =
                File::backup_file_in_sequence(output_.file_name(), backupFilename_, backups_);
            if (!backup)
                return std::unexpected(std::move(backup.error()));
            auto opened = output_.open(IOMode::Write | IOMode::Append | IOMode::Truncate);
            if (!opened)
                return std::unexpected(std::move(opened.error()));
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

std::expected<void, StarException> Logger::log_exception(LogLevel level, std::string_view operation,
                                                         ExceptionDiagnostic const& diagnostic) {
    auto sinks = sink_snapshot_(level);
    if (!sinks)
        return {};

    // Serialize the decision with emission, including same-thread sink reentry.
    std::lock_guard locker(dispatchMutex_);
    if (!accepts_(*sinks, level))
        return {};
    auto const& summary = diagnostic.diagnostic_summary();
    bool limited = summary->kind == ExceptionSummaryKind::ScriptRuntime ||
                   summary->kind == ExceptionSummaryKind::ScriptSyntax ||
                   summary->kind == ExceptionSummaryKind::PatchRuntime ||
                   summary->kind == ExceptionSummaryKind::PatchSyntax;
    std::uint64_t deliveryId = 0;
    std::uint64_t repeats = 0;
    if (limited) {
        bool debug = accepts_(*sinks, LogLevel::Debug);
        auto matches = [&](RepeatedException const& entry) {
            auto const& other = *entry.summary;
            return entry.level == level && entry.debug == debug && entry.operation == operation &&
                   other.kind == summary->kind && other.category == summary->category &&
                   other.reason == summary->reason && other.operation == summary->operation &&
                   other.asset == summary->asset && other.assetProvider == summary->assetProvider &&
                   other.referrer == summary->referrer &&
                   other.referrerProvider == summary->referrerProvider &&
                   (other.imageCall == summary->imageCall ||
                    (other.imageCall && summary->imageCall &&
                     *other.imageCall == *summary->imageCall)) &&
                   (other.render == summary->render ||
                    (other.render && summary->render && *other.render == *summary->render)) &&
                   other.patch == summary->patch && other.patchProvider == summary->patchProvider &&
                   (other.entity == summary->entity ||
                    (other.entity && summary->entity &&
                     other.entity->same_origin(*summary->entity))) &&
                   (other.triggers == summary->triggers ||
                    (other.triggers && summary->triggers &&
                     *other.triggers == *summary->triggers)) &&
                   (other.media == summary->media ||
                    (other.media && summary->media && *other.media == *summary->media)) &&
                   (other.json == summary->json ||
                    (other.json && summary->json && *other.json == *summary->json)) &&
                   std::ranges::equal(other.locations, summary->locations,
                                      [](ExceptionSummary::Location const& a,
                                         ExceptionSummary::Location const& b) {
                                          return a.source == b.source && a.line == b.line &&
                                                 a.provider == b.provider;
                                      });
        };
        auto now = std::chrono::steady_clock::now();
        auto entry = std::ranges::find_if(repeatedExceptions_, matches);
        if (entry != repeatedExceptions_.end()) {
            if (entry->repeats != std::numeric_limits<std::uint64_t>::max())
                ++entry->repeats;
            if (now - entry->reported < std::chrono::seconds(5))
                return {};
            repeats = std::exchange(entry->repeats, 0);
            entry->reported = now;
        } else {
            // Bound retained identities; never retain full exception stacks.
            if (repeatedExceptions_.size() == 128) {
                auto oldest =
                    std::ranges::min_element(repeatedExceptions_, {}, &RepeatedException::reported);
                repeatedExceptions_.erase(oldest);
            }
            repeatedExceptions_.push_back({level, debug, std::string(operation), summary, now});
            entry = std::prev(repeatedExceptions_.end());
        }
        deliveryId = ++deliverySequence_;
        entry->deliveryId = deliveryId;
    }
    auto message = repeats == 0
                       ? Star::format("{}: {}", operation, Star::exception_summary(diagnostic))
                       : Star::format("{}: repeated {} additional times: {}", operation, repeats,
                                      Star::exception_summary(diagnostic));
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
    if (!result && limited)
        std::erase_if(repeatedExceptions_, [deliveryId](RepeatedException const& entry) {
            return entry.deliveryId == deliveryId;
        });
    return result;
}

void Logger::reset_exception_repeats() {
    std::lock_guard locker(dispatchMutex_);
    repeatedExceptions_.clear();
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
