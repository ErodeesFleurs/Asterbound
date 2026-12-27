#include <cstdio>
import std;
import star.json;
import star.native_runtime;
import star.file;
import star.logging;
import star.string;
import star.list;
import star.format;
import star.output_proxy;
import star.vector;
import star.option_parser;
import star.root;
import star.root_loader;
import star.tileset_database;
import star.dungeon_generator;
import star.dungeon_tmx_part;

using namespace Star;
using namespace Star::dungeon;

using TileName = String;
using TileProperty = std::pair<String, String>;
using MatchCriteria = std::variant<TileName, TileProperty>;
struct SearchParameters {
    MatchCriteria criteria;
};
using MatchReporter =
    std::function<std::expected<void, StarException>(String const&, Vec2I const&)>;
String const MAP_FILENAME_SUFFIX = ".json";

[[nodiscard]]
std::expected<std::optional<String>, StarException> match_tile(SearchParameters const& search,
                                                               tiled::Tile const& tile) {
    auto const& properties = tile.properties;
    if (std::holds_alternative<TileName>(search.criteria)) {
        auto const& namePattern = std::get<TileName>(search.criteria);
        auto tileName = properties.opt<String>("//name");
        if (!tileName)
            return tileName;
        if (*tileName) {
            auto matches = (**tileName).regex_match(namePattern);
            if (!matches)
                return std::unexpected(std::move(matches.error()));
            if (*matches)
                return std::move(*tileName);
        }
    } else if (std::holds_alternative<TileProperty>(search.criteria)) {
        auto const& property = std::get<TileProperty>(search.criteria);
        auto value = properties.opt<String>(property.first);
        if (!value)
            return value;
        if (*value) {
            auto matches = (**value).regex_match(property.second);
            if (!matches)
                return std::unexpected(std::move(matches.error()));
            if (*matches) {
                auto name = properties.opt<String>("//name");
                if (!name)
                    return name;
                return std::optional<String>{name->value_or("?")};
            }
        }
    }
    return std::optional<String>{};
}

[[nodiscard]]
std::expected<void, StarException> grep_tile_layer(SearchParameters const& search,
                                                   TmxMap const& map, TmxTileLayer const& tileLayer,
                                                   MatchReporter const& callback) {
    if (auto visited =
            tileLayer.for_each_tile(map,
                                    [&](Vec2I pos,
                                        Tile const& tile) -> std::expected<bool, StarException> {
                                        auto name =
                                            match_tile(search,
                                                       static_cast<tiled::Tile const&>(tile));
                                        if (!name)
                                            return std::unexpected(std::move(name.error()));
                                        if (*name) {
                                            if (auto reported = callback(**name, pos); !reported)
                                                return std::unexpected(std::move(reported.error()));
                                        }
                                        return false;
                                    });
        !visited)
        return std::unexpected(std::move(visited.error()));
    return {};
}

[[nodiscard]]
std::expected<void, StarException> grep_object_group(SearchParameters const& search,
                                                     TmxObjectGroup const& group,
                                                     MatchReporter const& callback) {
    for (auto const& object : group.objects()) {
        auto name = match_tile(search, object.tile());
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (*name) {
            if (auto reported = callback(**name, object.pos()); !reported)
                return reported;
        }
    }
    return {};
}

[[nodiscard]]
std::expected<void, StarException> grep_map(Root& root, SearchParameters const& search,
                                            String const& file) {
    auto contents = File::read_file_string(file);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    auto json = Json::parse_json(*contents);
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto map = TmxMap::create(root, *json);
    if (!map)
        return std::unexpected(std::move(map.error()));
    for (auto const& layer : map->tile_layers()) {
        if (auto searched = grep_tile_layer(search, *map, layer,
                                            [&](String const& name, Vec2I const& pos) {
                                                return Star::print("{}: {}: {} @ {}\n", file,
                                                                   layer.name(), name, pos);
                                            });
            !searched)
            return searched;
    }
    for (auto const& group : map->object_groups()) {
        if (auto searched = grep_object_group(search, group,
                                              [&](String const& name, Vec2I const& pos) {
                                                  return Star::print("{}: {}: {} @ {}\n", file,
                                                                     group.name(), name, pos);
                                              });
            !searched)
            return searched;
    }
    return {};
}

[[nodiscard]]
std::expected<void, StarException> grep_directory(Root& root, SearchParameters const& search,
                                                  String const& directory) {
    auto entries = File::directory_entries(directory);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        String path = File::relative_to(directory, entry.first);
        // A symlinked directory may escape the tree or revisit a parent.
        if (entry.second) {
            auto symlink = File::is_symlink(path);
            if (!symlink)
                return std::unexpected(std::move(symlink.error()));
            if (*symlink) {
                if (auto logged =
                        root.logger()
                            .warn("map_grep: Not descending into '{}' because it is a symlink",
                                  path);
                    !logged)
                    return logged;
                continue;
            }
        }
        if (entry.second) {
            if (auto searched = grep_directory(root, search, path); !searched)
                return searched;
        } else {
            auto matches = entry.first.ends_with(MAP_FILENAME_SUFFIX);
            if (!matches)
                return std::unexpected(std::move(matches.error()));
            if (*matches) {
                if (auto searched = grep_map(root, search, path); !searched)
                    return searched;
            }
        }
    }
    return {};
}

[[nodiscard]]
std::expected<void, StarException> grep_path(Root& root, SearchParameters const& search,
                                             String const& path) {
    auto file = File::is_regular_file(path);
    if (!file)
        return std::unexpected(std::move(file.error()));
    if (*file)
        return grep_map(root, search, path);
    auto directory = File::is_directory(path);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    if (*directory)
        return grep_directory(root, search, path);
    return {};
}

[[nodiscard]]
std::expected<MatchCriteria, StarException> parse_match_criteria(String const& text) {
    auto property = text.contains("=");
    if (!property)
        return std::unexpected(std::move(property.error()));
    if (*property) {
        auto parts = text.split('=', 1);
        if (!parts)
            return std::unexpected(std::move(parts.error()));
        return MatchCriteria{TileProperty{(*parts)[0], (*parts)[1]}};
    }
    return MatchCriteria{TileName(text)};
}

int main(int argc, char* argv[]) {
    auto run = [&]() -> std::expected<int, StarException> {
        auto nativeRuntime = NativeRuntime::create();
        if (!nativeRuntime)
            return std::unexpected(std::move(nativeRuntime.error()));
        auto rootLoader = RootLoader::create({{}, {}, {}, LogLevel::Warn, false, {}});
        if (!rootLoader)
            return std::unexpected(std::move(rootLoader.error()));
        rootLoader->set_summary("Search Tiled map files for specific materials or objects.");
        rootLoader->add_argument("MaterialId|ObjectName|Property=Value", OptionParser::Required);
        rootLoader->add_argument("JsonMapFile", OptionParser::Multiple);
        auto initialized = rootLoader->command_init_or_die(native_arguments(argc, argv));
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
        auto const& files = initialized->second.arguments;
        auto criteria = parse_match_criteria(files[0]);
        if (!criteria)
            return std::unexpected(std::move(criteria.error()));
        SearchParameters search{std::move(*criteria)};
        for (std::size_t i = 1; i < files.size(); ++i) {
            if (auto searched = grep_path(*initialized->first, search, files[i]); !searched)
                return std::unexpected(std::move(searched.error()));
        }
        return 0;
    };
    auto result = run();
    if (!result) {
        if (auto written =
                Star::print(*stderr, "exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(result.error()), true));
            !written)
            return 1;
        return 1;
    }
    return *result;
}
