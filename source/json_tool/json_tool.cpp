#include <stdio.h>
#ifdef STAR_SYSTEM_WINDOWS
#include <windows.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

import std;
import star.string;
import star.list;
import star.format;
import star.output_proxy;
import star.json;
import star.json_codec;
import star.file;
import star.logging;
import star.json_tool;
import star.formatted_json;
import star.json_path;
import star.native_runtime;

// Tool for scripting and mass-editing of JSON+Comments files without affecting
// formatting.

import star.algorithm;
using namespace Star;

using JsonOutput = std::function<std::expected<void, StarException>(FormattedJson const&)>;

[[nodiscard]]
std::expected<void, StarException> for_each_child(FormattedJson const& parent,
                                                  JsonOutput const& output) {
    if (parent.is_type(Json::Type::Object)) {
        auto object = parent.to_json().iterate_object();
        if (!object)
            return std::unexpected(std::move(object.error()));
        for (auto const& [key, value] : *object) {
            auto child = parent.get(key);
            if (!child)
                return std::unexpected(std::move(child.error()));
            auto emitted = output(*child);
            if (!emitted)
                return std::unexpected(std::move(emitted.error()));
        }
    } else if (parent.is_type(Json::Type::Array)) {
        auto size = parent.size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        for (std::size_t i = 0; i < *size; ++i) {
            auto child = parent.get(i);
            if (!child)
                return std::unexpected(std::move(child.error()));
            auto emitted = output(*child);
            if (!emitted)
                return std::unexpected(std::move(emitted.error()));
        }
    } else {
        return std::unexpected(
            json_path::TraversalException::
                format("Cannot get the children of Json type {}, must be either Array or Object",
                       parent.type_name()));
    }
    return {};
}

[[nodiscard]]
std::expected<void, StarException> process(JsonOutput const& output, Command const& command,
                                           Options const& options, FormattedJson const& input) {
    if (std::holds_alternative<GetCommand>(command)) {
        auto const& get = std::get<GetCommand>(command);
        auto value = get.path->get(input);
        if (!value) {
            if (get.opt && value.error().is<json_path::TraversalException>())
                return {};
            return std::unexpected(std::move(value.error()));
        }
        auto emitted = get.children ? for_each_child(*value, output) : output(*value);
        if (!emitted && get.opt && emitted.error().is<json_path::TraversalException>())
            return {};
        return emitted;
    }
    if (std::holds_alternative<SetCommand>(command)) {
        auto const& set = std::get<SetCommand>(command);
        auto value = add_or_set(false, set.path, input, options.insertLocation, set.value);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return output(*value);
    }
    if (std::holds_alternative<AddCommand>(command)) {
        auto const& add = std::get<AddCommand>(command);
        auto value = add_or_set(true, add.path, input, options.insertLocation, add.value);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return output(*value);
    }
    if (std::holds_alternative<RemoveCommand>(command)) {
        auto const& remove = std::get<RemoveCommand>(command);
        auto value = remove.path->remove(input);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return output(*value);
    }
    return output(input);
}

[[nodiscard]]
std::expected<void, StarException> process(JsonOutput const& output, Command const& command,
                                           Options const& options, String const& input) {
    auto json = FormattedJson::parse(input);
    if (!json)
        return std::unexpected(std::move(json.error()));
    return process(output, command, options, *json);
}

[[nodiscard]]
std::expected<void, StarException> process(Logger& logger, JsonOutput output,
                                           Command const& command, Options const& options,
                                           Input const& input) {
    if (std::holds_alternative<JsonLiteralInput>(input))
        return process(output, command, options, std::get<JsonLiteralInput>(input).json);
    StringList files;
    if (std::holds_alternative<FileInput>(input)) {
        files.push_back(std::get<FileInput>(input).filename);
    } else {
        auto found = find_files(logger, std::get<FindInput>(input));
        if (!found)
            return std::unexpected(std::move(found.error()));
        files = std::move(*found);
    }
    for (String const& file : files) {
        if (options.inPlace) {
            output = [&file](FormattedJson const& json) -> std::expected<void, StarException> {
                auto repr = repr_with_line_ending(json);
                if (!repr)
                    return std::unexpected(std::move(repr.error()));
                return File::overwrite_file_with_rename(*repr, file);
            };
        }
        auto contents = File::read_file_string(file);
        if (!contents)
            return std::unexpected(std::move(contents.error()));
        auto processed = process(output, command, options, *contents);
        if (!processed)
            return std::unexpected(std::move(processed.error()));
    }
    return {};
}

// Use only the installed sibling. Never search PATH or interpret JSON paths,
// filenames or image selectors as shell syntax.
[[nodiscard]] int launch_editor([[maybe_unused]] char** argv) {
    auto self = executable_path();
    if (self.empty())
        return report_error(IOException("Cannot locate json_tool executable"));
#ifdef STAR_SYSTEM_WINDOWS
    auto editor = self.parent_path() / L"json_editor.exe";
    // Preserve the original UTF-16 arguments, including quotes and empty values.
    std::wstring command(GetCommandLineW());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(editor.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                       &startup, &process)) {
        CloseHandle(process.hThread);
        DWORD code = 1;
        bool completed = WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 &&
                         GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hProcess);
        if (!completed)
            return report_error(IOException("Cannot obtain json_editor exit status"));
        return static_cast<int>(code);
    }
    std::error_code error(static_cast<int>(GetLastError()), std::system_category());
#else
    auto editor = self.parent_path() / "json_editor";
    ::execv(editor.c_str(), argv);
    std::error_code error(errno, std::generic_category());
#endif
    if (!Star::print(*stderr,
                     "json_tool: --edit requires the adjacent json_editor executable "
                     "(STAR_BUILD_GUI=ON): {}\n",
                     error.message()))
        return 1;
    return 1;
}

[[nodiscard]]
std::expected<String, StarException> read_stdin() {
    String result;
    char buffer[1024];
    while (!std::feof(stdin)) {
        std::size_t readBytes = std::fread(buffer, 1, sizeof(buffer), stdin);
        result.append(std::string_view(buffer, readBytes));
        if (std::ferror(stdin))
            return std::unexpected(IOException("Failed reading JSON from standard input"));
    }
    return result;
}

[[nodiscard]]
std::expected<int, StarException> run(int argc, char** argv) {
    Logger logger;
    auto parsed = parse_args(argc, argv);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    if (!*parsed) {
        if (auto written =
                Star::print(*stderr, "Usage: {} [--get <json-path>] (-j <json> | <json-file>*)\n",
                            argv[0]);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::print(*stderr,
                                       "Usage: {} --set <json-path> <json> [-i] [(--at "
                                       "(beginning|end) | --before <key> | --after <key>)] (-j "
                                       "<json> | <json-file>*)\n",
                                       argv[0]);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::print(*stderr,
                                       "Usage: {} --add <json-path> <json> [-i] [(--at "
                                       "(beginning|end) | --before <key> | --after <key>)] (-j "
                                       "<json> | <json-file>*)\n",
                                       argv[0]);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::print(*stderr,
                                       "Usage: {} --edit <json-path> [(--at (beginning|end) | "
                                       "--before <key> | --after <key>)] [--input "
                                       "(csv|json|string)] <json-file>+ (requires json_editor)\n",
                                       argv[0]);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::print(*stderr, "\n"); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written =
                Star::print(*stderr, "Example: {} --get /dialog/0/message guard.npctype\n",
                            argv[0]);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written =
                Star::print(*stderr, "Example: {} --get 'foo[0]' -j '{{\"foo\":[0,1,2,3]}}'\n",
                            argv[0]);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written =
                Star::print(*stderr,
                            "Example: {} --edit /tags --input csv --find ../assets/ .object\n",
                            argv[0]);
            !written)
            return std::unexpected(std::move(written.error()));
        return 1;
    }

    ParsedArgs const& parsedArgs = **parsed;
    auto const& output = parsedArgs.options.output;
    if (std::holds_alternative<EditCommand>(parsedArgs.command))
        return launch_editor(argv);
    if (parsedArgs.inputs.empty()) {
        auto input = read_stdin();
        if (!input)
            return std::unexpected(std::move(input.error()));
        auto processed =
            process(output->to_function(), parsedArgs.command, parsedArgs.options, *input);
        if (!processed)
            return std::unexpected(std::move(processed.error()));
    } else {
        for (Input const& input : parsedArgs.inputs) {
            auto processed = process(logger, output->to_function(), parsedArgs.command,
                                     parsedArgs.options, input);
            if (!processed)
                return std::unexpected(std::move(processed.error()));
        }
    }
    auto flushed = output->flush();
    if (!flushed)
        return std::unexpected(std::move(flushed.error()));
    return 0;
}

int main(int argc, char** argv) {
    auto nativeRuntime = NativeRuntime::create();
    if (!nativeRuntime)
        return report_error(nativeRuntime.error());
    auto result = run(argc, argv);
    return result ? *result : report_error(result.error());
}
