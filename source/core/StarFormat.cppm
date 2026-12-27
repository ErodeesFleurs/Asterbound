module;
#include <stdio.h>
import std;

import star.type_identity;
import star.text_formatter;

namespace Star {
struct OutputProxy;
#ifndef NDEBUG
inline constexpr bool DEBUG_ENABLED = true;
#else
inline constexpr bool DEBUG_ENABLED = false;
#endif

// Formatting reads the same const lvalue arguments used by make_format_args.
// std::formattable checks the mapped formatter's real parse/format operations,
// including character arrays, rather than an unconstrained format call.
template <typename T>
concept format_argument = std::formattable<std::remove_reference_t<T> const&, char>;

template <typename... T>
requires(format_argument<T> && ...)
std::string format(std::format_string<T...> fmt, T&&... args);

template <typename Char, typename... T>
requires std::same_as<Char, char> && (format_argument<T> && ...)
std::string format_checked(std::basic_format_string<Char, T...> fmt, T const&... args);

class StarException;
struct ExceptionSummary;
inline void append_diagnostic_details(TextBuffer& buffer, ExceptionSummary const& summary,
                                      bool concise = false);

// Evaluate only at category-query/base instantiation sites, not on the
// incomplete StarError specialization while its constructors are declared.
template <typename Error>
concept error_category =
    std::derived_from<std::remove_cvref_t<Error>, StarException> && requires(TypeKey key) {
        { std::remove_cvref_t<Error>::matches_error_type(key) } noexcept -> std::same_as<bool>;
    };

using ExceptionMatcher = bool(TypeKey) noexcept;

// A diagnostic is an immutable graph. Only its lazily rendered views mutate;
// child emission deliberately bypasses whole-chain caches so rendering a deep
// chain does not materialize and retain every suffix of that chain.
class ExceptionPayload {
public:
    explicit ExceptionPayload(ExceptionMatcher& matcher,
                              std::shared_ptr<ExceptionSummary const> summary, bool related)
        : matcher(matcher),
          summary(std::move(summary)),
          related(related) {}
    virtual ~ExceptionPayload() noexcept = default;

    virtual void emit(TextBuffer& buffer, bool fullStacktrace) const = 0;

    std::string const& rendered(bool fullStacktrace) const {
        auto index = fullStacktrace ? 1u : 0u;
        std::call_once(renderOnce_[index], [this, index, fullStacktrace] {
            TextBuffer buffer;
            emit(buffer, fullStacktrace);
            append_diagnostic_details(buffer, *summary);
            rendered_[index] = std::move(buffer).str();
        });
        return rendered_[index];
    }

    ExceptionMatcher& matcher;
    std::shared_ptr<ExceptionSummary const> const summary;
    bool const related;
private:
    mutable std::array<std::once_flag, 2> renderOnce_;
    mutable std::array<std::string, 2> rendered_;
};

template <typename Printer>
concept exception_printer = requires(Printer const& printer, TextBuffer& buffer,
                                     bool fullStacktrace, ExceptionSummary const& summary) {
    { printer(buffer, fullStacktrace, summary) } -> std::same_as<void>;
};

// Keep the concrete closure in the same allocation as its immutable metadata
// and caches. A root printer reads its original text from the node's own summary.
template <exception_printer Printer>
class PrintedExceptionPayload final : public ExceptionPayload {
public:
    template <typename Source>
    requires std::constructible_from<Printer, Source>
    PrintedExceptionPayload(Source&& printer, ExceptionMatcher& matcher,
                            std::shared_ptr<ExceptionSummary const> summary, bool related)
        : ExceptionPayload(matcher, std::move(summary), related),
          printer_(std::forward<Source>(printer)) {}

    void emit(TextBuffer& buffer, bool fullStacktrace) const override {
        printer_(buffer, fullStacktrace, *summary);
    }
private:
    Printer const printer_;
};

enum class ExceptionSummaryKind {
    Native,
    ScriptRuntime,
    ScriptSyntax,
    PatchRuntime,
    PatchSyntax,
    Resource
};

struct ExceptionSummary {
    // A byte budget may end inside a UTF-8 character. Never retain a partial one.
    static std::string_view prefix(std::string_view text, std::size_t bytes) {
        if (text.size() <= bytes)
            return text;
        while (bytes && (static_cast<unsigned char>(text[bytes]) & 0xc0) == 0x80)
            --bytes;
        return text.substr(0, bytes);
    }
    struct Location {
        std::string source;
        int line = -1;
        std::string provider;
    };
    ExceptionSummaryKind kind = ExceptionSummaryKind::Native;
    std::string category;
    std::string reason;
    std::string operation;
    std::vector<Location> locations;
    std::string asset;
    std::string assetProvider;
    std::string referrer;
    std::string referrerProvider;
    std::string patch;
    std::string patchProvider;
    // The image and its selected frame layout may come from different sources.
    // Registered patches are candidates, not necessarily the cause of a failure.
    struct MediaDetail {
        std::vector<std::pair<std::string, std::string>> patchSources;
        std::string frames;
        std::string framesProvider;
        std::vector<std::pair<std::string, std::string>> framePatchSources;
        bool operator==(MediaDetail const&) const = default;
    };
    std::shared_ptr<MediaDetail const> media;
    struct RenderDetail {
        std::string type;
        std::int32_t id = 0;
        std::string mode;
        std::optional<std::uint32_t> layer;
        std::string layerName;
        std::string part, slot, item;
        bool operator==(RenderDetail const&) const = default;
    };
    std::shared_ptr<RenderDetail const> render;
    struct ImageCall {
        std::string source;
        int line;
        std::string provider;
        std::string api;
        bool operator==(ImageCall const&) const = default;
    };
    std::shared_ptr<ImageCall const> imageCall;
    // Decoder failures are shared. Resolve this group against the requesting
    // path only when delivering a failure, never against the first cache user.
    std::optional<std::size_t> directiveGroup;
    struct JsonDetail {
        // Prefixes share their immutable suffix. Keep keys distinct from numeric indices
        // for provenance lookup, even when a key contains dots or brackets.
        struct Segment {
            std::variant<std::string, std::size_t> part;
            std::shared_ptr<Segment const> next;
        };
        std::shared_ptr<Segment const> first;
        std::string expected;
        std::string actual;
        std::string value;
        // Registered patches are candidates, not proof that any one wrote the bad field.
        std::vector<std::pair<std::string, std::string>> patchSources;
        std::string path() const;
        bool operator==(JsonDetail const& other) const;
    };
    std::shared_ptr<JsonDetail const> json;

    // Owned values only: diagnostics can outlive both the entity and its world.
    struct EntityDetail {
        std::string type;
        std::optional<std::int32_t> id;
        std::string uniqueId;
        std::string mode;
        std::optional<std::array<float, 2>> position;
        std::string world;
        std::string stage;
        // Definition identity is distinct from a failing script, patch or nested asset.
        std::string name;
        std::string species;
        std::string configPath;
        std::string configProvider;
        std::string imagePath;
        std::string imageProvider;
        std::vector<std::pair<std::string, std::string>> fields;

        bool same_origin(EntityDetail const& other) const;
        void append_to(TextBuffer& buffer, bool concise) const;
    };
    std::shared_ptr<EntityDetail const> entity;

    struct Trigger {
        std::optional<std::int32_t> id;
        std::string type;
        std::string name;
        std::string operation;
        std::string detail;
        bool operator==(Trigger const&) const = default;
    };
    struct TriggerChain {
        static constexpr std::size_t MAX_DEPTH = 12;
        std::vector<Trigger> frames;
        bool truncated = false;
        bool cycle = false;
        bool operator==(TriggerChain const&) const = default;
        void append_to(TextBuffer& buffer) const;
    };
    std::shared_ptr<TriggerChain const> triggers;
    // Sampled state is diagnostic context, not part of the fault identity.
    std::string observation;
};

// Render the completed context only once, not at every intermediate cause.
inline void append_diagnostic_details(TextBuffer& buffer, ExceptionSummary const& summary,
                                      bool concise) {
    if (!summary.referrer.empty()) {
        buffer.append("\n  Referenced by: ");
        buffer.append(summary.referrer);
        if (!summary.referrerProvider.empty()) {
            buffer.append("\n  Referrer provider: ");
            buffer.append(summary.referrerProvider);
        }
    }
    if (summary.imageCall) {
        auto const& call = *summary.imageCall;
        buffer.append("\n  Lua image call: ");
        buffer.append(call.api);
        buffer.append(" at ");
        buffer.append(call.source);
        if (call.line > 0)
            buffer.append(std::format(":{}", call.line));
        if (!call.provider.empty()) {
            buffer.append("\n  Lua image provider: ");
            buffer.append(call.provider);
        }
    }
    if (summary.render) {
        auto const& render = *summary.render;
        if (!render.type.empty()) {
            buffer.append("\n  Render entity: ");
            buffer.append(render.type);
            if (render.id)
                buffer.append(std::format(" #{}", render.id));
            if (!render.mode.empty())
                buffer.append(std::format(" ({})", render.mode));
        }
        if (render.layer) {
            buffer.append("\n  Render layer: ");
            if (!render.layerName.empty()) {
                buffer.append(render.layerName);
                buffer.append(" ");
            }
            buffer.append(std::to_string(*render.layer));
        }
        if (!render.part.empty()) {
            buffer.append("\n  Render part: ");
            buffer.append(render.part);
        }
        if (!render.slot.empty()) {
            buffer.append("\n  Equipment slot: ");
            buffer.append(render.slot);
            if (!render.item.empty())
                buffer.append(std::format(" ({})", render.item));
        }
    }
    if (summary.entity)
        summary.entity->append_to(buffer, concise);
    if (summary.triggers)
        summary.triggers->append_to(buffer);
    auto patches = [&](std::string_view label, auto const& sources) {
        for (auto const& [patch, provider] : sources) {
            buffer.append(label);
            buffer.append(patch);
            buffer.append(" from ");
            buffer.append(provider);
        }
    };
    if (summary.media) {
        if (!concise && !summary.assetProvider.empty()) {
            buffer.append("\n  Asset: ");
            buffer.append(summary.asset);
            buffer.append("\n  Asset provider: ");
            buffer.append(summary.assetProvider);
        }
        auto const& media = *summary.media;
        patches("\n  Candidate patch: ", media.patchSources);
        if (!media.frames.empty()) {
            buffer.append("\n  Frames: ");
            buffer.append(media.frames);
            if (!media.framesProvider.empty()) {
                buffer.append("\n  Frames provider: ");
                buffer.append(media.framesProvider);
            }
            patches("\n  Candidate frames patch: ", media.framePatchSources);
        }
    }
    if (!summary.json)
        return;
    auto const& detail = *summary.json;
    buffer.append("\n  JSON path: ");
    buffer.append(detail.path());
    if (!detail.expected.empty()) {
        buffer.append("\n  Expected: ");
        buffer.append(detail.expected);
    }
    if (!detail.actual.empty()) {
        buffer.append("\n  Actual: ");
        buffer.append(detail.actual);
    }
    if (!detail.value.empty()) {
        buffer.append("\n  Value: ");
        buffer.append(detail.value);
    }
    patches("\n  Candidate patch: ", detail.patchSources);
}

// Owning diagnostics remain valid after the originating error value is gone.
class ExceptionDiagnostic {
public:
    ExceptionDiagnostic(StarException const& exception);
    bool has_related_error() const noexcept {
        return payload_->related;
    }
    template <error_category Error>
    bool is() const noexcept {
        return payload_->matcher(type_key<Error>());
    }
    std::shared_ptr<ExceptionSummary const> const& diagnostic_summary() const& noexcept {
        return payload_->summary;
    }
    std::shared_ptr<ExceptionSummary const> diagnostic_summary() const&& noexcept {
        return payload_->summary;
    }

    friend void print_exception(TextBuffer& buffer, ExceptionDiagnostic const& e,
                                bool fullStacktrace);
    friend std::string print_exception(ExceptionDiagnostic const& e, bool fullStacktrace);
    friend OutputProxy output_exception(ExceptionDiagnostic const& e, bool fullStacktrace);
private:
    friend class StarException;
    std::shared_ptr<ExceptionPayload const> payload_;
};

class StarException {
public:
    template <typename... Args>
    requires(format_argument<Args> && ...)
    static StarException format(std::format_string<Args...> fmt, Args const&... args);

    StarException() noexcept : StarException(std::string("StarException")) {}
    ~StarException() noexcept = default;
    StarException(StarException const&) = default;
    StarException& operator=(StarException const&) = default;
    StarException(StarException&&) noexcept = default;
    StarException& operator=(StarException&&) noexcept = default;

    explicit StarException(std::string message, bool genStackTrace = true) noexcept
        : StarException("StarException", std::move(message), genStackTrace) {}
    explicit StarException(ExceptionDiagnostic cause) noexcept
        : StarException("StarException", std::string(), std::move(cause)) {}
    StarException(std::string message, ExceptionDiagnostic cause) noexcept
        : StarException("StarException", std::move(message), std::move(cause)) {}

    std::string const& what() const& noexcept {
        return payload_->rendered(false);
    }
    std::string what() const&& {
        return payload_->rendered(false);
    }

    template <error_category Error>
    bool is() const noexcept {
        return payload_->matcher(type_key<Error>());
    }

    static bool matches_error_type(TypeKey key) noexcept {
        return key == type_key<StarException>();
    }

    bool has_related_error() const noexcept {
        return payload_->related;
    }

    std::shared_ptr<ExceptionSummary const> const& diagnostic_summary() const& noexcept {
        return payload_->summary;
    }
    std::shared_ptr<ExceptionSummary const> diagnostic_summary() const&& noexcept {
        return payload_->summary;
    }

    StarException with_summary(ExceptionSummary summary) const& {
        return make_summary_(payload_, std::move(summary));
    }

    StarException with_summary(ExceptionSummary summary) && {
        return make_summary_(std::move(payload_), std::move(summary));
    }

    StarException with_context(std::string context) const& {
        return make_context_(payload_, std::move(context));
    }

    StarException with_context(std::string context) && {
        return make_context_(std::move(payload_), std::move(context));
    }

    StarException with_related(StarException const& secondary, std::string context) const& {
        return make_related_(payload_, secondary.payload_, std::move(context));
    }

    StarException with_related(StarException const& secondary, std::string context) && {
        // Retain the secondary before moving the primary: they may be the same object.
        auto related = secondary.payload_;
        return make_related_(std::move(payload_), std::move(related), std::move(context));
    }

    friend class ExceptionDiagnostic;
protected:
    StarException(std::string_view type, std::string message, bool genStackTrace = true,
                  ExceptionMatcher& matcher = StarException::matches_error_type) noexcept
        : StarException(type, std::move(message), genStackTrace, matcher, {}) {}
    StarException(std::string_view type, std::string message, ExceptionDiagnostic cause,
                  ExceptionMatcher& matcher = StarException::matches_error_type) noexcept
        : StarException(type, std::move(message), true, matcher, std::move(cause.payload_)) {}
private:
    using PayloadHandle = std::shared_ptr<ExceptionPayload const>;
    template <typename Printer>
    requires exception_printer<std::remove_cvref_t<Printer>> &&
             std::constructible_from<std::remove_cvref_t<Printer>, Printer>
    static PayloadHandle make_payload_(Printer&& printer, ExceptionMatcher& matcher,
                                       std::shared_ptr<ExceptionSummary const> summary, bool related) {
        using Payload = PrintedExceptionPayload<std::remove_cvref_t<Printer>>;
        return std::make_shared<Payload const>(std::forward<Printer>(printer), matcher,
                                              std::move(summary), related);
    }

    StarException(std::string_view type, std::string&& message, bool genStackTrace,
                  ExceptionMatcher& matcher, PayloadHandle cause) noexcept;

    static StarException make_summary_(PayloadHandle source, ExceptionSummary&& summary) {
        auto& matcher = source->matcher;
        bool const related = source->related;
        return StarException([source = std::move(source)](
                                 TextBuffer& buffer, bool fullStacktrace,
                                 ExceptionSummary const&) { source->emit(buffer, fullStacktrace); },
                             matcher, std::make_shared<ExceptionSummary const>(std::move(summary)),
                             related);
    }

    static StarException make_context_(PayloadHandle cause, std::string&& context) {
        auto& matcher = cause->matcher;
        bool const related = cause->related;
        auto summary = cause->summary;
        return StarException(
            [context = std::move(context), cause = std::move(cause)](TextBuffer& buffer,
                                                                     bool fullStacktrace,
                                                                     ExceptionSummary const&) {
                buffer.append(context);
                buffer.append("\nCaused by: ");
                cause->emit(buffer, fullStacktrace);
            },
            matcher, std::move(summary), related);
    }

    static StarException make_related_(PayloadHandle primary, PayloadHandle secondary,
                                       std::string&& context) {
        auto& matcher = primary->matcher;
        auto summary = primary->summary;
        return StarException(
            [primary = std::move(primary), secondary = std::move(secondary),
             context = std::move(context)](TextBuffer& buffer, bool fullStacktrace,
                                           ExceptionSummary const&) {
                primary->emit(buffer, fullStacktrace);
                buffer.push_back('\n');
                buffer.append(context);
                buffer.append("\nRelated error: ");
                secondary->emit(buffer, fullStacktrace);
            },
            matcher, std::move(summary), true);
    }

    template <typename Printer>
    requires exception_printer<std::remove_cvref_t<Printer>> &&
             std::constructible_from<std::remove_cvref_t<Printer>, Printer>
    StarException(Printer&& printer, ExceptionMatcher& matcher,
                  std::shared_ptr<ExceptionSummary const> summary, bool related) noexcept
        : payload_(make_payload_(std::forward<Printer>(printer), matcher, std::move(summary),
                                 related)) {}
    PayloadHandle payload_;
};

inline ExceptionDiagnostic::ExceptionDiagnostic(StarException const& exception)
    : payload_(exception.payload_) {}

inline void print_exception(TextBuffer& buffer, ExceptionDiagnostic const& e, bool fullStacktrace) {
    buffer.append(e.payload_->rendered(fullStacktrace));
}

inline std::string print_exception(ExceptionDiagnostic const& e, bool fullStacktrace) {
    return e.payload_->rendered(fullStacktrace);
}
OutputProxy output_exception(ExceptionDiagnostic const& e, bool fullStacktrace);

inline void append_exception_summary(TextBuffer& buffer,
                                     std::shared_ptr<ExceptionSummary const> const& summary) {
    if (!summary) {
        buffer.append("Error");
        return;
    }
    std::string_view category = summary->category;
    switch (summary->kind) {
        case ExceptionSummaryKind::Native:
            break;
        case ExceptionSummaryKind::ScriptRuntime:
            category = "Lua runtime error";
            break;
        case ExceptionSummaryKind::ScriptSyntax:
            category = "Lua syntax error";
            break;
        case ExceptionSummaryKind::PatchRuntime:
            category = "Lua patch runtime error";
            break;
        case ExceptionSummaryKind::PatchSyntax:
            category = "Lua patch syntax error";
            break;
        case ExceptionSummaryKind::Resource:
            category = "Resource error";
            break;
    }
    buffer.append(category);
    auto reason = std::string_view(summary->reason);
    reason = reason.substr(0, reason.find_first_of("\r\n"));
    bool const entityReport = summary->entity || summary->triggers;
    auto appendField = [&](std::string_view prefix, std::string_view value) {
        if (!value.empty()) {
            buffer.append(prefix);
            auto displayed = entityReport ? ExceptionSummary::prefix(value, 512) : value;
            buffer.append(displayed);
            if (displayed.size() < value.size())
                buffer.append("...");
        }
    };
    appendField(": ", reason);
    appendField("\n  Operation: ", summary->operation);
    appendField("\n  Observed: ", summary->observation);
    appendField("\n  Asset: ", summary->asset);
    if (summary->media || summary->assetProvider != summary->patchProvider)
        appendField("\n  Asset provider: ", summary->assetProvider);
    appendField("\n  Patch: ", summary->patch);
    appendField("\n  Patch provider: ", summary->patchProvider);
    append_diagnostic_details(buffer, *summary, true);
    for (std::size_t i = 0; i < summary->locations.size(); ++i) {
        if (entityReport && i == 12) {
            buffer.append("\n  ... additional callers omitted");
            break;
        }
        auto const& location = summary->locations[i];
        appendField(i == 0 ? "\n  Script: " : "\n  Called from: ", location.source);
        if (location.line > 0) {
            buffer.push_back(':');
            append_text(buffer, location.line);
        }
        if (!location.provider.empty() && location.provider != summary->patchProvider &&
            location.provider != summary->assetProvider &&
            std::none_of(summary->locations.begin(), summary->locations.begin() + i,
                         [&](auto const& previous) {
                             return previous.provider == location.provider;
                         })) {
            appendField("\n    Provider: ", location.provider);
        }
    }
}

inline std::string exception_summary(std::shared_ptr<ExceptionSummary const> const& summary) {
    TextBuffer buffer;
    append_exception_summary(buffer, summary);
    return std::move(buffer).str();
}

inline std::string exception_summary(StarException const& error) {
    return exception_summary(error.diagnostic_summary());
}

inline std::string exception_summary(ExceptionDiagnostic const& error) {
    return exception_summary(error.diagnostic_summary());
}
inline std::string exception_report(ExceptionDiagnostic const& error) {
    TextBuffer buffer;
    append_exception_summary(buffer, error.diagnostic_summary());
    buffer.append("\nDetails:\n");
    print_exception(buffer, error, true);
    return std::move(buffer).str();
}

void print_stack(std::string_view message);

// Write an emergency diagnostic and abort without waiting for interaction.
void fatal_error(std::string_view message, bool showStackTrace);

// The file and line of an assertion are a language construct now
// (std::source_location) instead of __FILE__/__LINE__ stringification.
// Callers guard this function with `if constexpr (Star::DEBUG_ENABLED)` so a
// release build never evaluates the assertion operand.
// The condition is a forwarding reference, not a bool: it has to go through the
// same contextual conversion the old macro's `if (COND)` performed, otherwise
// types with an explicit operator bool (std::unique_ptr, for instance) stop
// compiling.
template <typename T>
requires(!DEBUG_ENABLED || requires(T& value) { value ? true : false; })
inline void star_assert_failed(T&& condition,
                               std::source_location location = std::source_location::current()) {
#ifndef NDEBUG
    if (condition)
        return;

    std::string const message =
        format("assert failure in file {} line {}", location.file_name(), location.line());
    Star::fatal_error(message, true);
#else
    (void)condition;
    (void)location;
#endif
}

inline void debug_print_stack(std::source_location location = std::source_location::current()) {
#ifndef NDEBUG
    // The message outlives the call: print_stack may hand it on before returning.
    std::string const message =
        format("Debug: file {} line {}", location.file_name(), location.line());
    Star::print_stack(message);
#else
    (void)location;
#endif
}

// Domain error values preserve their category when stored as StarException.
template <typename Tag, typename Base>
requires std::same_as<Base, std::remove_cvref_t<Base>> && error_category<Base> && requires {
    { Tag::name() } -> std::convertible_to<std::string_view>;
}
class StarError : public Base {
public:
    template <typename... Args>
    requires(format_argument<Args> && ...)
    static StarError format(std::format_string<Args...> fmt, Args const&... args) {
        return StarError(format_checked(fmt, args...));
    }

    static bool matches_error_type(TypeKey key) noexcept {
        return key == type_key<StarError>() || Base::matches_error_type(key);
    }

    StarError() : StarError(Tag::name(), std::string(), true) {}
    explicit StarError(std::string message, bool genStackTrace = true)
        : StarError(Tag::name(), std::move(message), genStackTrace) {}
    explicit StarError(ExceptionDiagnostic cause)
        : StarError(Tag::name(), std::string(), std::move(cause)) {}
    StarError(std::string message, ExceptionDiagnostic cause)
        : StarError(Tag::name(), std::move(message), std::move(cause)) {}
protected:
    // Each base forwards the final matcher unchanged. No published node is
    // subsequently rewritten while a more-derived category is constructed.
    StarError(std::string_view type, std::string message, bool genStackTrace = true,
              ExceptionMatcher& matcher = StarError::matches_error_type)
        : Base(type, std::move(message), genStackTrace, matcher) {}
    StarError(std::string_view type, std::string message, ExceptionDiagnostic cause,
              ExceptionMatcher& matcher = StarError::matches_error_type)
        : Base(type, std::move(message), std::move(cause), matcher) {}
};

struct OutOfRangeExceptionTag {
    static constexpr std::string_view name() {
        return "OutOfRangeException";
    }
};
using OutOfRangeException = StarError<OutOfRangeExceptionTag, StarException>;
struct IOExceptionTag {
    static constexpr std::string_view name() {
        return "IOException";
    }
};
using IOException = StarError<IOExceptionTag, StarException>;
struct MemoryExceptionTag {
    static constexpr std::string_view name() {
        return "MemoryException";
    }
};
using MemoryException = StarError<MemoryExceptionTag, StarException>;

template <typename... Args>
requires(format_argument<Args> && ...)
StarException StarException::format(std::format_string<Args...> fmt, Args const&... args) {
    return StarException(format_checked(fmt, args...));
}

}  // namespace Star
namespace Star {

struct FormatExceptionTag {
    static constexpr std::string_view name() {
        return "FormatException";
    }
};
using FormatException = StarError<FormatExceptionTag, StarException>;

// Tags are UTF-8 byte sequences; values are copied verbatim, including NULs.
// A doubled '<' is literal. Bindings use the first matching name.
template <typename Lookup>
concept tag_lookup = requires(Lookup& lookup, std::string_view key) {
    { lookup(key) } -> std::same_as<std::optional<std::string_view>>;
};

template <tag_lookup Lookup>
[[nodiscard]] std::expected<std::string, StarException> format_tags(std::string_view text,
                                                                    Lookup&& lookup) {
    std::string output;
    output.reserve(text.size());
    std::size_t position = 0;
    while (position < text.size()) {
        auto open = text.find('<', position);
        if (open == std::string_view::npos) {
            output.append(text.substr(position));
            break;
        }
        output.append(text.substr(position, open - position));
        if (open + 1 < text.size() && text[open + 1] == '<') {
            output.push_back('<');
            position = open + 2;
            continue;
        }
        auto close = text.find('>', open + 1);
        if (close == std::string_view::npos)
            return std::unexpected(FormatException("Unterminated template tag"));
        auto name = text.substr(open + 1, close - open - 1);
        if (name.empty())
            return std::unexpected(FormatException("Empty template tag"));
        auto binding = lookup(name);
        if (!binding)
            return std::unexpected(FormatException::format("Unknown template tag '{}'", name));
        output.append(*binding);
        position = close + 1;
    }
    return output;
}

[[nodiscard]] inline std::expected<std::string, StarException>
format_tags(std::string_view text,
            std::span<std::pair<std::string_view, std::string_view> const> tags) {
    return format_tags(text, [tags](std::string_view name) -> std::optional<std::string_view> {
        for (auto const& [key, value] : tags)
            if (key == name)
                return value;
        return {};
    });
}

namespace format_detail {
// Only callers holding a compile-time checked format string use this path.
template <typename... T>
requires(format_argument<T> && ...)
std::string format_checked_text(std::string_view fmt, T const&... args) {
    return std::vformat(fmt, std::make_format_args(args...));
}

template <typename... T>
concept console_format_arguments =
    (format_argument<T> && ...) &&
    requires(TextBuffer& buffer, std::format_string<T...> fmt, T&... args) {
        std::format_to(std::back_inserter(buffer), fmt, std::forward<T>(args)...);
    };

inline std::mutex gConsoleMutex;

}  // namespace format_detail

// Write preformatted bytes with the same serialization and flush semantics as print.
[[nodiscard]] inline std::expected<void, StarException> write_text(std::FILE& file,
                                                                   std::string_view text) {
    std::lock_guard lock(format_detail::gConsoleMutex);
    auto written = text.empty() ? 0 : std::fwrite(text.data(), 1, text.size(), &file);
    bool writeFailed = written != text.size() || std::ferror(&file);
    auto flushStatus = std::fflush(&file);
    if (writeFailed)
        return std::unexpected(IOException("Failed to write console output"));
    if (flushStatus != 0)
        return std::unexpected(IOException("Failed to flush console output"));
    return {};
}

// Consteval validation happens at the caller, before a literal is forwarded.
template <typename... T>
requires(format_argument<T> && ...)
std::string format(std::format_string<T...> fmt, T&&... args) {
    return format_detail::format_checked_text(fmt.get(), args...);
}

// Keep the argument types used to check a wrapper's format string.
template <typename Char, typename... T>
requires std::same_as<Char, char> && (format_argument<T> && ...)
std::string format_checked(std::basic_format_string<Char, T...> fmt, T const&... args) {
    return format_detail::format_checked_text(fmt.get(), args...);
}

template <typename... T>
requires format_detail::console_format_arguments<T...>
[[nodiscard]] std::expected<void, StarException> print(std::FILE& file,
                                                       std::format_string<T...> fmt, T&&... args) {
    TextBuffer buffer;
    std::format_to(std::back_inserter(buffer), fmt, std::forward<T>(args)...);
    return write_text(file, buffer.view());
}

template <typename... T>
requires format_detail::console_format_arguments<T...>
[[nodiscard]] std::expected<void, StarException> print(std::format_string<T...> fmt, T&&... args) {
    return Star::print(*stdout, fmt, std::forward<T>(args)...);
}

template <typename... T>
requires format_detail::console_format_arguments<T...>
[[nodiscard]] std::expected<void, StarException>
println(std::FILE& file, std::format_string<T...> fmt, T&&... args) {
    TextBuffer buffer;
    std::format_to(std::back_inserter(buffer), fmt, std::forward<T>(args)...);
    buffer.push_back('\n');
    return write_text(file, buffer.view());
}

template <typename... T>
requires format_detail::console_format_arguments<T...>
[[nodiscard]] std::expected<void, StarException> println(std::format_string<T...> fmt,
                                                         T&&... args) {
    return Star::println(*stdout, fmt, std::forward<T>(args)...);
}

[[nodiscard]] inline std::expected<void, StarException> flush(std::FILE& file) {
    std::lock_guard lock(format_detail::gConsoleMutex);
    if (std::fflush(&file) != 0 || std::ferror(&file))
        return std::unexpected(IOException("Failed to flush console output"));
    return {};
}

[[nodiscard]] inline std::expected<void, StarException> flush() {
    return Star::flush(*stdout);
}

template <class Type>
requires format_argument<Type>
inline std::string to_string(Type const& t) {
    return std::format("{}", t);
}

}  // namespace Star

export module star.format;

export namespace Star {
using ::Star::format_argument;
using ::Star::DEBUG_ENABLED;
using ::Star::ExceptionDiagnostic;
using ::Star::ExceptionSummaryKind;
using ::Star::ExceptionSummary;
using ::Star::exception_summary;
using ::Star::exception_report;
using ::Star::StarException;
using ::Star::error_category;
using ::Star::StarError;
using ::Star::OutOfRangeExceptionTag;
using ::Star::OutOfRangeException;
using ::Star::IOExceptionTag;
using ::Star::IOException;
using ::Star::MemoryExceptionTag;
using ::Star::MemoryException;
using ::Star::FormatExceptionTag;
using ::Star::FormatException;
using ::Star::print_exception;
using ::Star::output_exception;
using ::Star::print_stack;
using ::Star::fatal_error;
using ::Star::star_assert_failed;
using ::Star::debug_print_stack;
using ::Star::format;
using ::Star::format_checked;
using ::Star::write_text;
using ::Star::print;
using ::Star::println;
using ::Star::flush;
using ::Star::to_string;
using ::Star::tag_lookup;
using ::Star::format_tags;
}  // namespace Star
