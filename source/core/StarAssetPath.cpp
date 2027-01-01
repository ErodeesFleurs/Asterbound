import std;
import star.text_formatter;
import star.format;
import star.string;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;

namespace Star {

AssetRenderContext& AssetRenderScope::storage_() noexcept {
    static constinit thread_local AssetRenderContext context;
    return context;
}

AssetRenderPartPtr asset_render_part(std::string_view name, std::string_view slot,
                                     std::string_view item) {
    auto label = [](std::string_view text) {
        std::string value(ExceptionSummary::prefix(text, 128));
        for (auto& c : value)
            if (static_cast<unsigned char>(c) < 32 || c == '\x7f')
                c = ' ';
        return value;
    };
    return std::make_shared<AssetRenderPart const>(label(name), label(slot), label(item));
}

namespace {
struct PathParts {
    std::string_view basePath;
    std::string_view subPath;
    std::string_view directives;
};

constexpr PathParts split_path(std::string_view path) noexcept {
    auto boundary = path.find_first_of(":?");
    PathParts parts{path.substr(0, boundary), {}, {}};
    if (boundary == std::string_view::npos)
        return parts;
    if (path[boundary] == ':') {
        auto const begin = boundary + 1;
        auto const end = path.find('?', begin);
        parts.subPath =
            path.substr(begin, end == std::string_view::npos ? path.size() - begin : end - begin);
        boundary = end;
    }
    if (boundary != std::string_view::npos)
        parts.directives = path.substr(boundary);
    return parts;
}

constexpr std::string_view base_path(std::string_view path) noexcept {
    return path.substr(0, path.find_first_of(":?"));
}

constexpr std::string_view filename_view(std::string_view path) noexcept {
    auto const base = base_path(path);
    auto const slash = base.rfind('/');
    return slash == std::string_view::npos ? base : base.substr(slash + 1);
}

constexpr std::string_view directory_view(std::string_view path) noexcept {
    auto const base = base_path(path);
    auto const slash = base.rfind('/');
    return slash == std::string_view::npos ? std::string_view{} : base.substr(0, slash + 1);
}

template <typename Output>
concept asset_path_output = requires(Output& output, std::string_view bytes) {
    { output.append(bytes) } -> std::same_as<void>;
};

template <asset_path_output Output>
void append_suffix(Output& output, AssetPath const& path) {
    if (path.subPath) {
        output.append(":");
        output.append(path.subPath->utf8());
    }
    path.directives.for_each([&](Directives::Entry const& entry, Directives const& directives) {
        output.append("?");
        output.append(directives.entry_string(entry).utf8());
    });
}

template <typename Visitor>
concept asset_directive_visitor =
    std::invocable<Visitor&, std::string_view> &&
    std::same_as<std::invoke_result_t<Visitor&, std::string_view>, void>;

template <asset_directive_visitor Visitor>
constexpr void for_each_directive(std::string_view directives, Visitor&& visitor) noexcept(
    std::is_nothrow_invocable_v<Visitor&, std::string_view&>) {
    while (!directives.empty()) {
        auto const end = directives.find('?');
        auto entry = directives.substr(0, end);
        if (!entry.empty())
            std::invoke(visitor, entry);
        if (end == std::string_view::npos)
            break;
        directives.remove_prefix(end + 1);
    }
}

void append_normalized_directives(String& output, std::string_view directives) {
    for_each_directive(directives, [&](std::string_view entry) {
        output.append("?");
        output.append(entry);
    });
}

String with_sub_path(std::string_view path, std::optional<std::string_view> subPath) {
    auto parts = split_path(path);
    String result;
    auto size = parts.basePath.size() + (subPath ? 1 + subPath->size() : 0);
    for_each_directive(parts.directives, [&](std::string_view entry) { size += 1 + entry.size(); });
    result.reserve(size);
    result.append(parts.basePath);
    if (subPath) {
        result.append(":");
        result.append(*subPath);
    }
    append_normalized_directives(result, parts.directives);
    return result;
}
}  // namespace

AssetPath AssetPath::split(String const& path) {
    return AssetPath(std::string_view(path.utf8()));
}

String AssetPath::join(AssetPath const& path) {
    String result = path.basePath;
    append_suffix(result, path);
    return result;
}

bool AssetPath::is_embedded(String const& path) {
    return path.utf8().starts_with("/opensb_data;");
}

bool AssetPath::is_remote(String const& path) {
    return is_embedded(path);
}

String AssetPath::set_sub_path(String const& path, String const& subPath) {
    return with_sub_path(path.utf8(), std::string_view(subPath.utf8()));
}

String AssetPath::remove_sub_path(String const& path) {
    return with_sub_path(path.utf8(), std::nullopt);
}

String AssetPath::get_directives(String const& path) {
    auto bytes = std::string_view(path.utf8());
    auto boundary = bytes.find('?');
    return boundary == std::string_view::npos ? String{} : String(bytes.substr(boundary + 1));
}

String AssetPath::add_directives(String const& path, String const& directives) {
    if (path.empty())
        return directives;
    if (directives.empty())
        return path;
    bool leftJoined = path.utf8().back() == '?';
    bool rightJoined = directives.utf8().front() == '?';
    String result = path;
    if (leftJoined && rightJoined) {
        result.append(std::string_view(directives.utf8()).substr(1));
    } else {
        if (!leftJoined && !rightJoined)
            result.append("?");
        result.append(directives);
    }
    return result;
}

String AssetPath::remove_directives(String const& path) {
    auto bytes = std::string_view(path.utf8());
    return String(bytes.substr(0, bytes.find('?')));
}

String AssetPath::directory(String const& path) {
    return String(directory_view(path.utf8()));
}

String AssetPath::filename(String const& path) {
    return String(filename_view(path.utf8()));
}

String AssetPath::extension(String const& path) {
    auto file = filename_view(path.utf8());
    auto dot = file.rfind('.');
    return dot == std::string_view::npos ? String{} : String(file.substr(dot + 1));
}

String AssetPath::relative_to(String const& sourcePath, String const& givenPath) {
    auto given = std::string_view(givenPath.utf8());
    if (given.starts_with('/'))
        return givenPath;
    auto directory = directory_view(sourcePath.utf8());
    String result;
    result.reserve(directory.size() + given.size());
    result.append(directory);
    result.append(given);
    return result;
}

bool AssetPath::operator==(AssetPath const& other) const {
    return std::tie(basePath, subPath, directives) ==
           std::tie(other.basePath, other.subPath, other.directives);
}

AssetPath::AssetPath(std::string_view path) : script(ImageScriptScope::current()) {
    auto parts = split_path(path);
    basePath = String(parts.basePath);
    if (!parts.subPath.empty())
        subPath.emplace(parts.subPath);
    if (!parts.directives.empty())
        directives = String(parts.directives);
}

AssetPath::AssetPath(String const& path) : AssetPath(std::string_view(path.utf8())) {}

AssetPath::AssetPath(AssetPath&& path) noexcept
    : AssetPath(std::move(path.basePath), std::move(path.subPath), std::move(path.directives)) {
    referrer = std::move(path.referrer);
    render = std::move(path.render);
    script = std::move(path.script);
}

AssetPath& AssetPath::operator=(AssetPath&& path) noexcept {
    if (this != &path) {
        basePath = std::move(path.basePath);
        subPath = std::exchange(path.subPath, std::nullopt);
        directives = std::move(path.directives);
        referrer = std::move(path.referrer);
        render = std::move(path.render);
        script = std::move(path.script);
    }
    return *this;
}

AssetPath::AssetPath(String&& basePath, std::optional<String>&& subPath,
                     DirectivesGroup&& directives) noexcept
    : basePath(std::move(basePath)),
      subPath(std::exchange(subPath, std::nullopt)),
      directives(std::move(directives)) {}

AssetPath::AssetPath(String const& basePath, std::optional<String> const& subPath,
                     DirectivesGroup const& directives)
    : basePath(basePath),
      subPath(subPath),
      directives(directives) {}

void write_text(TextBuffer& buffer, AssetPath const& path) {
    buffer.append(path.basePath.utf8());
    append_suffix(buffer, path);
}

std::size_t ValueHash<AssetPath>::operator()(AssetPath const& path) const {
    return hash_of(path.basePath, path.subPath, path.directives);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& stream,
                                                                            AssetPath& path) {
    String bytes;
    if (auto read = stream.read(bytes); !read)
        return std::unexpected(std::move(read.error()));
    ImageScriptScope wire({});
    path = AssetPath::split(bytes);
    return std::ref(stream);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& stream,
                                                                            AssetPath const& path) {
    if (auto written = stream.write(AssetPath::join(path)); !written)
        return std::unexpected(std::move(written.error()));
    return std::ref(stream);
}
}  // namespace Star
