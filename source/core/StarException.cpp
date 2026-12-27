import std;
import star.format;
import star.logging;
import star.native_stack;
import star.output_proxy;
import star.text_formatter;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
import star.version;
#endif

namespace Star {

namespace {
struct CapturedOriginStack {
    explicit CapturedOriginStack(NativeStack&& frames) : frames(std::move(frames)) {}

    std::string const& render() const {
        std::call_once(renderOnce, [this] {
            TextBuffer output;
            frames.append_to(output);
            rendered = std::move(output).str();
        });
        return rendered;
    }

    NativeStack frames;
    mutable std::once_flag renderOnce;
    mutable std::string rendered;
};

void append_native_error(TextBuffer& buffer, std::string_view type, std::string_view message,
                         bool fullStacktrace,
                         std::unique_ptr<CapturedOriginStack const> const& stack) {
    buffer.push_back('(');
    buffer.append(type);
    buffer.push_back(')');
    if (!message.empty()) {
        buffer.push_back(' ');
        buffer.append(message);
    }
    if (fullStacktrace && stack) {
        buffer.push_back('\n');
        buffer.append(stack->render());
    }
}
}  // namespace

bool ExceptionSummary::EntityDetail::same_origin(EntityDetail const& other) const {
    // Moving, changing seats or consuming items must not defeat rate limiting.
    return id == other.id && type == other.type && mode == other.mode && stage == other.stage &&
           world == other.world && uniqueId == other.uniqueId && name == other.name &&
           species == other.species && configPath == other.configPath &&
           configProvider == other.configProvider && imagePath == other.imagePath &&
           imageProvider == other.imageProvider;
}

void ExceptionSummary::EntityDetail::append_to(TextBuffer& buffer, bool concise) const {
    buffer.append("\n  Entity: ");
    buffer.append(type);
    if (id)
        std::format_to(std::back_inserter(buffer), " #{}", *id);
    if (!mode.empty())
        std::format_to(std::back_inserter(buffer), " ({})", mode);
    if (!stage.empty())
        std::format_to(std::back_inserter(buffer), "\n    Stage: {}", stage);
    auto field = [&](std::string_view label, std::string_view value) {
        if (value.empty())
            return;
        auto shown = concise ? ExceptionSummary::prefix(value, 256) : value;
        std::format_to(std::back_inserter(buffer), "\n    {}: {:?}", label, shown);
        if (shown.size() != value.size())
            buffer.append("...");
    };
    field("Name", name);
    field("Species", species);
    field("Config", configPath);
    field("Config provider", configProvider);
    field("Image", imagePath);
    field("Image provider", imageProvider);
    field("Unique ID", uniqueId);
    if (position)
        std::format_to(std::back_inserter(buffer), "\n    Position: ({}, {})", (*position)[0],
                       (*position)[1]);
    field("World", world);
    // Script lists and vehicle occupants are data-driven. Leave room for the
    // trigger chain and failing Lua source even with very large definitions.
    auto start = buffer.view().size();
    for (auto const& [label, value] : fields) {
        if (concise && buffer.view().size() - start >= 1024) {
            buffer.append("\n    ... additional fields omitted");
            break;
        }
        field(label, value);
    }
}

void ExceptionSummary::TriggerChain::append_to(TextBuffer& buffer) const {
    buffer.append("\n  Trigger chain:");
    if (truncated)
        buffer.append(" (earlier steps omitted)");
    if (cycle)
        buffer.append(" (cycle collapsed)");
    for (auto const& frame : frames) {
        buffer.append("\n    ");
        if (!frame.type.empty())
            buffer.append(frame.type);
        if (frame.id)
            std::format_to(std::back_inserter(buffer), " #{}", *frame.id);
        if (!frame.name.empty())
            std::format_to(std::back_inserter(buffer), " {:?}", frame.name);
        if (!frame.type.empty() || frame.id)
            buffer.append(": ");
        buffer.append(frame.operation);
        if (!frame.detail.empty())
            std::format_to(std::back_inserter(buffer), " {:?}", frame.detail);
    }
}

std::string ExceptionSummary::JsonDetail::path() const {
    if (!first)
        return "$";
    std::string result;
    auto letter = [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
    };
    for (auto part = first; part; part = part->next) {
        if (std::holds_alternative<std::size_t>(part->part)) {
            std::format_to(std::back_inserter(result), "[{}]", std::get<std::size_t>(part->part));
            continue;
        }
        auto const& key = std::get<std::string>(part->part);
        if (!key.empty() && letter(key.front()) &&
            std::ranges::all_of(key, [&](char c) { return letter(c) || (c >= '0' && c <= '9'); })) {
            if (!result.empty())
                result.push_back('.');
            result += key;
        } else {
            std::format_to(std::back_inserter(result), "[{:?}]", key);
        }
    }
    return result;
}

bool ExceptionSummary::JsonDetail::operator==(JsonDetail const& other) const {
    if (expected != other.expected || actual != other.actual || value != other.value ||
        patchSources != other.patchSources)
        return false;
    auto a = first;
    auto b = other.first;
    while (a != b) {
        if (!a || !b || a->part != b->part)
            return false;
        a = a->next;
        b = b->next;
    }
    return true;
}

StarException::StarException(std::string_view type, std::string&& message, bool genStackTrace,
                             decltype(matches_error_type)& matcher, PayloadHandle cause) noexcept {
    auto stack = genStackTrace ? std::make_unique<CapturedOriginStack const>(NativeStack::capture())
                               : std::unique_ptr<CapturedOriginStack const>{};
    if (!cause) {
        auto summary =
            std::make_shared<ExceptionSummary const>(ExceptionSummaryKind::Native,
                                                     std::string(type), std::move(message));
        payload_ = make_payload_(
            [stack = std::move(stack)](TextBuffer& buffer, bool fullStacktrace,
                                       ExceptionSummary const& origin) {
                append_native_error(buffer, origin.category, origin.reason, fullStacktrace, stack);
            },
            matcher, std::move(summary), false);
        return;
    }
    auto summary = cause->summary;
    bool const related = cause->related;
    payload_ = make_payload_(
        [type = std::string(type), message = std::move(message), stack = std::move(stack),
         cause = std::move(cause)](TextBuffer& buffer, bool fullStacktrace,
                                   ExceptionSummary const&) {
            append_native_error(buffer, type, message, fullStacktrace, stack);
            buffer.append("\nCaused by: ");
            cause->emit(buffer, fullStacktrace);
        },
        matcher, std::move(summary), related);
}

OutputProxy output_exception(ExceptionDiagnostic const& diagnostic, bool fullStacktrace) {
    return OutputProxy([payload = diagnostic.payload_, fullStacktrace](TextBuffer& output) {
        output.append(payload->rendered(fullStacktrace));
    });
}

void print_stack(std::string_view message) {
    TextBuffer output;
    std::format_to(std::back_inserter(output), "Stack Trace ({})...\n", message);
    NativeStack::capture().append_to(output);
    EmergencyLog::log(LogLevel::Info, output.view());
}

void fatal_error(std::string_view message, bool showStackTrace) {
    TextBuffer output;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    std::format_to(std::back_inserter(output), "v{} ({})\nFatal Error: {}\n", PRODUCT_VERSION,
                   SOURCE_IDENTIFIER, message);
#else
    std::format_to(std::back_inserter(output), "Fatal Error: {}", message);
    if (showStackTrace)
        output.push_back('\n');
#endif
    if (showStackTrace)
        NativeStack::capture().append_to(output);
    EmergencyLog::log(LogLevel::Error, output.view());
    std::abort();
}

}  // namespace Star
