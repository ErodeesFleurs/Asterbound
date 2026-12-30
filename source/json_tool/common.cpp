#include <stdio.h>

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

import star.algorithm;
using namespace Star;

std::expected<FormattedJson, StarException> GenericInputFormat::to_json(String const& input) const {
    return FormattedJson::parse(input);
}

std::expected<String, StarException>
GenericInputFormat::from_json(FormattedJson const& json) const {
    return json.repr();
}

std::expected<FormattedJson, StarException> GenericInputFormat::get_default() const {
    return FormattedJson::of_type(Json::Type::Null);
}

std::expected<FormattedJson, StarException>
CommaSeparatedStrings::to_json(String const& input) const {
    auto trimmed = input.trim();
    if (!trimmed)
        return std::unexpected(std::move(trimmed.error()));
    if (trimmed->empty())
        return FormattedJson::of_type(Json::Type::Array);
    auto fields = input.split(',');
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    JsonArray array;
    for (auto const& text : *fields) {
        auto field = text.trim();
        if (!field)
            return std::unexpected(std::move(field.error()));
        array.push_back(Json(std::move(*field)));
    }
    return FormattedJson::create(Json(std::move(array)));
}

std::expected<String, StarException>
CommaSeparatedStrings::from_json(FormattedJson const& json) const {
    auto strings = json.to_json().as<StringList>();
    if (!strings)
        return std::unexpected(std::move(strings.error()));
    return strings->join(", ");
}

std::expected<FormattedJson, StarException> CommaSeparatedStrings::get_default() const {
    return FormattedJson::of_type(Json::Type::Array);
}

std::expected<FormattedJson, StarException> StringInputFormat::to_json(String const& input) const {
    return FormattedJson::create(Json(input));
}

std::expected<String, StarException> StringInputFormat::from_json(FormattedJson const& json) const {
    return json.to_json().as<String>();
}

std::expected<FormattedJson, StarException> StringInputFormat::get_default() const {
    return FormattedJson::create(Json(""));
}

static void append_line_ending(String& text) {
    text.append(text.utf8().find('\r') != std::string::npos ? std::string_view{"\r\n"}
                                                            : std::string_view{"\n"});
}

std::expected<String, StarException> Star::repr_with_line_ending(FormattedJson const& json) {
    auto repr = json.repr();
    if (!repr)
        return repr;
    append_line_ending(*repr);
    return repr;
}

std::expected<void, StarException> OutputOnSeparateLines::out(FormattedJson const& json) {
    auto repr = repr_with_line_ending(json);
    if (!repr)
        return std::unexpected(std::move(repr.error()));
    return Star::print("{}", *repr);
}

std::expected<void, StarException> OutputOnSeparateLines::flush() {
    return {};
}

std::expected<void, StarException> ArrayOutput::out(FormattedJson const& json) {
    if (!unique_ || !results_.contains(json))
        results_.push_back(json);
    return {};
}

std::expected<void, StarException> ArrayOutput::flush() {
    auto repr = FormattedJson::repr_array(results_);
    if (!repr)
        return std::unexpected(std::move(repr.error()));
    append_line_ending(*repr);

    // Serialization is complete before touching stdout; write the existing
    // buffer by length so no formatter copies it or truncates embedded NULs.
    auto const& bytes = repr->utf8();
    auto written = std::fwrite(bytes.data(), 1, bytes.size(), stdout);
    bool writeFailed = written != bytes.size() || std::ferror(stdout);
    auto flushStatus = std::fflush(stdout);
    if (writeFailed)
        return std::unexpected(IOException("Failed to write console output"));
    if (flushStatus != 0)
        return std::unexpected(IOException("Failed to flush console output"));
    return {};
}

std::expected<FormattedJson, StarException>
Star::add_or_set(bool add, std::shared_ptr<::Star::json_path::Path> path,
                 FormattedJson const& input, InsertLocation insertLocation,
                 FormattedJson const& value) {
    auto emptyPathOp =
        [&value,
         add](FormattedJson const& document) -> std::expected<FormattedJson, StarException> {
        if (!add || document.type() == Json::Type::Null)
            return value;
        return std::unexpected(
            JsonException("Cannot add a value to the entire document, it is not empty."));
    };
    auto objectOp = [&value, &insertLocation](FormattedJson const& object, String const& key)
        -> std::expected<FormattedJson, StarException> {
        if (std::holds_alternative<AtBeginning>(insertLocation))
            return object.prepend(key, value);
        if (std::holds_alternative<AtEnd>(insertLocation))
            return object.append(key, value);
        if (std::holds_alternative<BeforeKey>(insertLocation))
            return object.insert_before(key, value, std::get<BeforeKey>(insertLocation).key);
        if (std::holds_alternative<AfterKey>(insertLocation))
            return object.insert_after(key, value, std::get<AfterKey>(insertLocation).key);
        return object.set(key, value);
    };
    auto arrayOp = [&value, add](FormattedJson const& array, std::optional<std::size_t> index)
        -> std::expected<FormattedJson, StarException> {
        if (index) {
            if (add)
                return array.insert(*index, value);
            return array.set(*index, value);
        }
        return array.append(value);
    };
    return path->apply(input, emptyPathOp, objectOp, arrayOp);
}

[[nodiscard]]
std::expected<void, StarException> for_each_file_recursive(
    Logger& logger, String const& directory,
    std::function<std::expected<void, StarException>(String const&)> const& func) {
    auto entries = File::directory_entries(directory);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        String filename = File::relative_to(directory, entry.first);
        if (entry.second) {
            auto symlink = File::is_symlink(filename);
            if (!symlink)
                return std::unexpected(std::move(symlink.error()));
            if (*symlink) {
                if (auto logged =
                        logger.warn("json_tool: Not descending into '{}' because it is a symlink",
                                    filename);
                    !logged)
                    return logged;
                continue;
            }
        }
        if (entry.second) {
            if (auto visited = for_each_file_recursive(logger, filename, func); !visited)
                return visited;
        } else {
            if (auto visited = func(filename); !visited)
                return visited;
        }
    }
    return {};
}

std::expected<StringList, StarException> Star::find_files(Logger& logger,
                                                          FindInput const& findArgs) {
    StringList matches;
    if (auto visited = for_each_file_recursive(logger, findArgs.directory,
                                               [&findArgs, &matches](String const& filename)
                                                   -> std::expected<void, StarException> {
                                                   auto matchesSuffix =
                                                       filename.ends_with(findArgs.filenameSuffix);
                                                   if (!matchesSuffix)
                                                       return std::unexpected(
                                                           std::move(matchesSuffix.error()));
                                                   if (*matchesSuffix)
                                                       matches.push_back(filename);
                                                   return {};
                                               });
        !visited)
        return std::unexpected(std::move(visited.error()));
    return matches;
}

std::shared_ptr<::Star::json_path::Path> parse_path(String const& path) {
    if (path.utf8().starts_with('/'))
        return std::make_shared<json_path::Pointer>(path);
    return std::make_shared<json_path::QueryPath>(path);
}

std::pair<std::shared_ptr<::Star::json_path::Path>, bool> parse_get_path(String path) {
    auto text = std::move(path).utf8();
    bool children = false;
    if (text.ends_with("/*") || text.ends_with(".*")) {
        text.resize(text.size() - 2);
        children = true;
    } else if (text.ends_with("[*]")) {
        text.resize(text.size() - 3);
        children = true;
    }
    return {parse_path(String(std::move(text))), children};
}

[[nodiscard]]
std::expected<std::optional<ParsedArgs>, StarException> Star::parse_args(int argc, char** argv) {
    ParsedArgs parsed;
    int next = 1;
    auto available = [&] { return argc - next; };
    auto take = [&] { return String(std::string_view(argv[next++])); };
    auto noCommand = [&] { return std::holds_alternative<std::monostate>(parsed.command); };
    auto noLocation = [&] {
        return std::holds_alternative<std::monostate>(parsed.options.insertLocation);
    };

    while (available() > 0) {
        String arg = take();
        if (arg == "--get" || arg == "--opt") {
            if (!noCommand() || available() < 1)
                return {};
            auto [path, children] = parse_get_path(take());
            parsed.command = GetCommand{std::move(path), arg == "--opt", children};
        } else if (arg == "--set" || arg == "--add") {
            if (!noCommand() || available() < 2)
                return {};
            auto path = parse_path(take());
            auto value = FormattedJson::parse(take());
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (arg == "--set")
                parsed.command = SetCommand{std::move(path), std::move(*value)};
            else
                parsed.command = AddCommand{std::move(path), std::move(*value)};
        } else if (arg == "--remove" || arg == "--edit") {
            if (!noCommand() || available() < 1)
                return {};
            auto path = parse_path(take());
            if (arg == "--remove")
                parsed.command = RemoveCommand{std::move(path)};
            else
                parsed.command = EditCommand{std::move(path)};
        } else if (arg == "--editor-image") {
            if (available() < 1)
                return {};
            parsed.options.editorImages.push_back(parse_path(take()));
        } else if (arg == "--input") {
            if (available() < 1)
                return {};
            String format = take();
            if (format == "json" || format == "generic")
                parsed.options.editFormat = std::make_shared<GenericInputFormat>();
            else if (format == "css" || format == "csv")
                parsed.options.editFormat = std::make_shared<CommaSeparatedStrings>();
            else if (format == "string")
                parsed.options.editFormat = std::make_shared<StringInputFormat>();
            else
                return {};
        } else if (arg == "--array" || arg == "--array-unique") {
            parsed.options.output = std::make_shared<ArrayOutput>(arg == "--array-unique");
        } else if (arg == "--help") {
            return {};
        } else if (arg == "-j") {
            if (available() < 1)
                return {};
            parsed.inputs.push_back(JsonLiteralInput{take()});
        } else if (arg == "--find") {
            if (available() < 2)
                return {};
            String directory = take();
            String suffix = take();
            parsed.inputs.push_back(FindInput{std::move(directory), std::move(suffix)});
        } else if (arg == "-i") {
            parsed.options.inPlace = true;
        } else if (arg == "--at") {
            if (!noLocation() || available() < 1)
                return {};
            String position = take();
            if (position == "beginning" || position == "start")
                parsed.options.insertLocation = AtBeginning{};
            else if (position == "end")
                parsed.options.insertLocation = AtEnd{};
            else
                return {};
        } else if (arg == "--before" || arg == "--after") {
            if (!noLocation() || available() < 1)
                return {};
            String key = take();
            if (arg == "--before")
                parsed.options.insertLocation = BeforeKey{std::move(key)};
            else
                parsed.options.insertLocation = AfterKey{std::move(key)};
        } else {
            auto exists = File::exists(arg);
            if (!exists)
                return std::unexpected(std::move(exists.error()));
            if (!*exists) {
                if (auto written = Star::print(*stderr, "File {} doesn't exist\n", arg); !written)
                    return std::unexpected(std::move(written.error()));
                return {};
            }
            parsed.inputs.push_back(FileInput{std::move(arg)});
        }
    }

    if (!parsed.options.output)
        parsed.options.output = std::make_shared<OutputOnSeparateLines>();
    bool anyFileInputs = false;
    bool anyNonFileInputs = false;
    for (auto const& input : parsed.inputs) {
        if (std::holds_alternative<FindInput>(input) || std::holds_alternative<FileInput>(input))
            anyFileInputs = true;
        else
            anyNonFileInputs = true;
    }
    bool editing = std::holds_alternative<EditCommand>(parsed.command);
    if (editing && !anyFileInputs) {
        if (auto written =
                Star::print(*stderr, "Files to edit must be supplied when using --edit.\n");
            !written)
            return std::unexpected(std::move(written.error()));
        return {};
    }
    if (parsed.options.inPlace && !anyFileInputs) {
        if (auto written = Star::print(*stderr, "In-place writing (-i) can only be used with files "
                                                "specified on the command line.\n");
            !written)
            return std::unexpected(std::move(written.error()));
        return {};
    }
    if (parsed.options.inPlace && editing) {
        if (auto written = Star::print(*stderr, "Interactive edit (--edit) is always in-place. "
                                                "Explicitly specifying -i is not needed.\n");
            !written)
            return std::unexpected(std::move(written.error()));
        return {};
    }
    if (editing && anyNonFileInputs) {
        if (auto written = Star::
                print(*stderr,
                      "Interactive edit (--edit) can only be used with file input sources.\n");
            !written)
            return std::unexpected(std::move(written.error()));
        return {};
    }
    if (parsed.options.editFormat && !editing) {
        if (auto written = Star::print(*stderr, "--input can only be used with --edit.\n");
            !written)
            return std::unexpected(std::move(written.error()));
        return {};
    }
    if (!editing && !parsed.options.editorImages.empty()) {
        if (auto written = Star::print(*stderr, "--editor-image can only be used with --edit.\n");
            !written)
            return std::unexpected(std::move(written.error()));
        return {};
    }
    if (!parsed.options.editFormat && editing)
        parsed.options.editFormat = std::make_shared<GenericInputFormat>();
    return std::optional<ParsedArgs>(std::move(parsed));
}

int Star::report_error(StarException const& error) {
    if (error.is<JsonParsingException>() || error.is<JsonException>()) {
        if (!Star::print(*stderr, "{}\n", error.what()))
            return 1;
    } else {
        if (!Star::print(*stderr, "Error: {}\n",
                         Star::output_exception(ExceptionDiagnostic(error), true)))
            return 1;
    }
    return 1;
}
