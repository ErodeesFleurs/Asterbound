module;

import std;
import star.set;
import star.string;
import star.map;
import star.list;
import star.format;
import star.poly;
import star.bi_map;
import star.file;

import star.array;
import star.vector;
import star.line;
namespace Star {

enum class LogLevel { Debug, Info, Warn, Error };
inline constexpr auto LOG_LEVEL_NAMES = sorted_enum_names(
    std::to_array<std::pair<LogLevel, std::string_view>>({{LogLevel::Debug, "Debug"},
                                                          {LogLevel::Info, "Info"},
                                                          {LogLevel::Warn, "Warn"},
                                                          {LogLevel::Error, "Error"}}));
static_assert(valid_enum_names<LOG_LEVEL_NAMES>());

// A sink for Logger messages.
class LogSink {
public:
    LogSink();
    virtual ~LogSink();

    [[nodiscard]] virtual std::expected<void, StarException> log(std::string_view msg,
                                                                 LogLevel level) = 0;

    void set_level(LogLevel level);
    [[nodiscard]] LogLevel level() const noexcept;
    [[nodiscard]] bool accepts(LogLevel level) const noexcept {
        return level_ <= level && !disabled_;
    }
protected:
    std::atomic<bool> disabled_{false};
private:
    std::atomic<LogLevel> level_;
};

// Best effort: retire this sink on output failure without losing the record
// for other sinks. Changing the verbosity does not reopen a broken stream.
class StdoutLogSink : public LogSink {
public:
    [[nodiscard]] std::expected<void, StarException> log(std::string_view msg,
                                                         LogLevel level) override;
private:
    std::mutex logMutex_;
};

class FileLogSink : public LogSink {
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    FileLogSink(ConstructionKey, String filename, std::uint64_t sizeLimit, unsigned backups,
                String backupFilename)
        : output_(std::move(filename)),
          sizeLimit_(sizeLimit),
          backups_(backups),
          backupFilename_(std::move(backupFilename)) {}

    // Zero disables size-based rotation. Oversized records remain whole, rotating
    // before the next record. The sink exclusively owns writes to this file.
    [[nodiscard]] static std::expected<std::shared_ptr<FileLogSink>, StarException>
    create(String const& filename, LogLevel level, bool truncate, std::uint64_t sizeLimit = 0,
           unsigned backups = 10, std::optional<String> backupFilename = {});

    [[nodiscard]] std::expected<void, StarException> log(std::string_view msg,
                                                         LogLevel level) override;
private:
    File output_;
    std::uint64_t sizeLimit_;
    unsigned backups_;
    String backupFilename_;
    // A failed write may have partially succeeded; refresh only on that path.
    std::optional<std::uint64_t> size_ = 0;
    std::string line_;
    std::mutex logMutex_;
};

// A snapshot owns only structured context, never the native stack or the
// reporting object. The id advances on first report and circuit opening.
struct FaultRecord {
    std::uint64_t id;
    LogLevel level;
    std::string operation;
    std::shared_ptr<ExceptionSummary const> summary;
    std::uint64_t count = 1;
    std::uint64_t trips = 0;
};

// A fixed-address log domain. Its sinks never affect another owner.
// Accepted calls retain one immutable registry snapshot. Mutations from callbacks
// affect later calls; removed sinks live until their in-flight snapshots retire.
// Dispatch through one Logger is serialized across all its sinks, preserving
// their message order. Custom sinks shared across Loggers must synchronize
// themselves; the built-in sinks already do. Same-thread recursive dispatch is
// supported; callbacks must not wait on another thread dispatching to this Logger.
class Logger {
public:
    Logger();
    void add_sink(std::shared_ptr<LogSink> s);
    void remove_sink(std::shared_ptr<LogSink> const& sink);
    void set_stdout_level(LogLevel level);
    void remove_stdout_sink();
    [[nodiscard]] std::expected<void, StarException> log(LogLevel level, std::string_view msg);

    template <typename... Args>
    requires(format_argument<Args> && ...)
    [[nodiscard]] std::expected<void, StarException>
    logf(LogLevel level, std::format_string<Args...> msg, Args const&... args);
    template <typename... Args>
    requires(format_argument<Args> && ...)
    [[nodiscard]] std::expected<void, StarException> debug(std::format_string<Args...> msg,
                                                           Args const&... args);
    template <typename... Args>
    requires(format_argument<Args> && ...)
    [[nodiscard]] std::expected<void, StarException> info(std::format_string<Args...> msg,
                                                          Args const&... args);
    template <typename... Args>
    requires(format_argument<Args> && ...)
    [[nodiscard]] std::expected<void, StarException> warn(std::format_string<Args...> msg,
                                                          Args const&... args);
    template <typename... Args>
    requires(format_argument<Args> && ...)
    [[nodiscard]] std::expected<void, StarException> error(std::format_string<Args...> msg,
                                                           Args const&... args);

    // Summary at the requested severity; complete diagnostics only for Debug sinks.
    [[nodiscard]] std::expected<void, StarException>
    log_exception(LogLevel level, std::string_view operation, ExceptionDiagnostic const& error);
    [[nodiscard]] std::expected<void, StarException>
    error_exception(std::string_view operation, ExceptionDiagnostic const& error);
    [[nodiscard]] std::expected<void, StarException>
    warn_exception(std::string_view operation, ExceptionDiagnostic const& error);
    // Start a fresh diagnostic epoch after script/asset reload.
    void reset_exception_repeats();
    [[nodiscard]] std::vector<FaultRecord> recent_faults(std::size_t limit = 10);
    [[nodiscard]] std::uint64_t last_fault_id() const noexcept {
        return notification_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t fault_epoch() const noexcept {
        return epoch_.load(std::memory_order_relaxed);
    }
    bool loggable(LogLevel level);
private:
    using SinkRegistry = HashSet<std::shared_ptr<LogSink>>;
    std::shared_ptr<SinkRegistry const> sink_snapshot_(LogLevel level);
    static bool accepts_(SinkRegistry const& sinks, LogLevel level);
    [[nodiscard]] std::expected<void, StarException>
    dispatch_(SinkRegistry const& sinks, LogLevel level, std::string_view message);
    [[nodiscard]] static std::expected<void, StarException>
    dispatch_locked_(SinkRegistry const& sinks, LogLevel level, std::string_view message);

    friend class FaultCircuit;
    [[nodiscard]] std::expected<void, StarException>
    report_(LogLevel level, std::string_view operation, ExceptionDiagnostic const& error, bool trip);
    struct RepeatedException {
        FaultRecord record;
        bool debug;
        std::chrono::steady_clock::time_point reported;
        std::uint64_t seen;
        std::uint64_t repeats = 0;
        std::uint64_t deliveryId = 0;
    };
    // Reload can reset the fault history while a sink is still delivering an old message.
    // Take after dispatchMutex_ if both are needed; never hold across sink callbacks.
    std::mutex repeatsMutex_;
    std::vector<RepeatedException> repeatedExceptions_;
    std::uint64_t sequence_ = 0;
    std::atomic<std::uint64_t> notification_{0};
    std::atomic<std::uint64_t> epoch_{0};

    std::shared_ptr<StdoutLogSink> stdoutSink_;
    std::shared_ptr<SinkRegistry const> sinks_;
    std::mutex registryMutex_;
    std::recursive_mutex dispatchMutex_;
};

// Owned by one optional operation on one component. Check before work,
// then report success or an already classified, rolled-back content failure.
class FaultCircuit {
public:
    [[nodiscard]] bool blocked(Logger const& logger, std::uint64_t revision = 0) noexcept;
    void success() noexcept {
        state_.reset();
    }
    [[nodiscard]] std::expected<void, StarException>
    failure(Logger& logger, std::string_view operation, ExceptionDiagnostic const& error,
            LogLevel level = LogLevel::Warn);
private:
    struct Failure {
        std::shared_ptr<ExceptionSummary const> summary;
        std::string operation;
        std::uint64_t epoch;
        std::chrono::steady_clock::time_point retry;
        unsigned streak;
    };
    std::shared_ptr<Failure const> state_;
    std::uint64_t revision_ = 0;
};

// Stateless diagnostics for process/bootstrap code without a business owner.
// This path has no registry, sink configuration, or shared mutable cache.
// Best-effort stderr output falls back to native system diagnostics on failure;
// reporting never terminates the caller or prevents its native error dialog.
class EmergencyLog {
public:
    static void log(LogLevel level, std::string_view message);
    template <typename... Args>
    requires(format_argument<Args> && ...)
    static void debug(std::format_string<Args...> format, Args const&... args) {
        auto message = Star::format_checked(format, args...);
        log(LogLevel::Debug, message);
    }
    template <typename... Args>
    requires(format_argument<Args> && ...)
    static void info(std::format_string<Args...> format, Args const&... args) {
        auto message = Star::format_checked(format, args...);
        log(LogLevel::Info, message);
    }
    template <typename... Args>
    requires(format_argument<Args> && ...)
    static void warn(std::format_string<Args...> format, Args const&... args) {
        auto message = Star::format_checked(format, args...);
        log(LogLevel::Warn, message);
    }
    template <typename... Args>
    requires(format_argument<Args> && ...)
    static void error(std::format_string<Args...> format, Args const&... args) {
        auto message = Star::format_checked(format, args...);
        log(LogLevel::Error, message);
    }
};

// For logging data that is very high frequency. It is a map of debug values to
// be displayed every frame, or in a debug output window, etc.
class LogMap {
public:
    [[nodiscard]] String get_value(String const& key) const;
    void set_value(String const& key, String const& value);
    void set_value(String const& key, String&& value);

    template <typename T>
    requires format_argument<T>
    void set(String const& key, T const& t);

    [[nodiscard]] Map<String, String> snapshot() const;
    [[nodiscard]] Map<String, String> drain();
    // Restore a failed drain without overwriting values published since then.
    void restore_missing(Map<String, String> const& drained);
    void clear();
private:
    HashMap<String, String> values_;
    mutable std::mutex mutex_;
};

// Logging for spatial data.  Divided into multiple named coordinate spaces.
class SpatialLogger {
public:
    // Maximum count of objects stored per space
    static constexpr std::size_t MAX_LINES = 200000;
    static constexpr std::size_t MAX_POINTS = 200000;
    static constexpr std::size_t MAX_TEXT = 10000;

    struct Line {
        Vec2F begin;
        Vec2F end;
        Vec4B color;
    };

    struct Point {
        Vec2F position;
        Vec4B color;
    };

    struct LogText {
        String text;
        Vec2F position;
        Vec4B color;
    };

    void log_poly(std::string_view space, PolyF const& poly, Vec4B const& color);
    void log_line(std::string_view space, Line2F const& line, Vec4B const& color);
    void log_line(std::string_view space, Vec2F const& begin, Vec2F const& end, Vec4B const& color);
    void log_point(std::string_view space, Vec2F const& position, Vec4B const& color);
    void log_text(std::string_view space, String text, Vec2F const& position, Vec4B const& color);

    Deque<Line> get_lines(std::string_view space, bool andClear);
    Deque<Point> get_points(std::string_view space, bool andClear);
    Deque<LogText> get_text(std::string_view space, bool andClear);
    void clear();
    bool observed() const noexcept;
    void set_observed(bool observed);
private:
    std::mutex mutex_;
    StringMap<Deque<Line>> lines_;
    StringMap<Deque<Point>> points_;
    StringMap<Deque<LogText>> text_;
    std::atomic<bool> observed_{false};
};

template <typename... Args>
requires(format_argument<Args> && ...)
[[nodiscard]] std::expected<void, StarException>
Logger::logf(LogLevel level, std::format_string<Args...> msg, Args const&... args) {
    auto sinks = sink_snapshot_(level);
    if (!sinks)
        return {};
    auto output = Star::format_checked(msg, args...);
    return dispatch_(*sinks, level, output);
}

template <typename... Args>
requires(format_argument<Args> && ...)
[[nodiscard]] std::expected<void, StarException> Logger::debug(std::format_string<Args...> msg,
                                                               Args const&... args) {
    return logf(LogLevel::Debug, msg, args...);
}

template <typename... Args>
requires(format_argument<Args> && ...)
[[nodiscard]] std::expected<void, StarException> Logger::info(std::format_string<Args...> msg,
                                                              Args const&... args) {
    return logf(LogLevel::Info, msg, args...);
}

template <typename... Args>
requires(format_argument<Args> && ...)
[[nodiscard]] std::expected<void, StarException> Logger::warn(std::format_string<Args...> msg,
                                                              Args const&... args) {
    return logf(LogLevel::Warn, msg, args...);
}

template <typename... Args>
requires(format_argument<Args> && ...)
[[nodiscard]] std::expected<void, StarException> Logger::error(std::format_string<Args...> msg,
                                                               Args const&... args) {
    return logf(LogLevel::Error, msg, args...);
}

template <typename T>
requires format_argument<T>
void LogMap::set(String const& key, T const& t) {
    set_value(key, Star::to_string(t));
}

}  // namespace Star

export module star.logging;

export namespace Star {
using ::Star::LogLevel;
using ::Star::LOG_LEVEL_NAMES;
using ::Star::LogSink;
using ::Star::StdoutLogSink;
using ::Star::FileLogSink;
using ::Star::Logger;
using ::Star::FaultRecord;
using ::Star::FaultCircuit;
using ::Star::EmergencyLog;
using ::Star::LogMap;
using ::Star::SpatialLogger;
}  // namespace Star
