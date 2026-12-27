#include <cstdio>
import std;
import star.format;
import star.output_proxy;
import star.json;
import star.native_runtime;
import star.string;
import star.list;
import star.set;
import star.map;
import star.logging;
import star.option_parser;
import star.assets;
import star.root;
import star.root_loader;

using namespace Star;

[[nodiscard]]
std::expected<int, StarException> count_words(String const& text) {
    auto words = text.split(" ");
    if (!words)
        return std::unexpected(std::move(words.error()));
    return static_cast<int>(words->size());
}

[[nodiscard]]
std::expected<int, StarException> count_fields(Json const& json,
                                               std::initializer_list<std::string_view> fields) {
    int count = 0;
    for (auto field : fields) {
        auto text = json.get<String>(field, "");
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto words = count_words(*text);
        if (!words)
            return words;
        count += *words;
    }
    return count;
}

[[nodiscard]]
std::expected<int, StarException> count_only_strings(Json const& json) {
    int count = 0;
    if (json.is_type(Json::Type::Object)) {
        auto entries = json.iterate_object();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& entry : *entries) {
            auto words = count_only_strings(entry.second);
            if (!words)
                return words;
            count += *words;
        }
    } else if (json.is_type(Json::Type::Array)) {
        auto entries = json.iterate_array();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& entry : *entries) {
            auto words = count_only_strings(entry);
            if (!words)
                return words;
            count += *words;
        }
    } else if (json.is_type(Json::Type::String)) {
        auto text = json.as<String>();
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto assetPath = text->starts_with("/");
        if (!assetPath)
            return std::unexpected(std::move(assetPath.error()));
        if (!*assetPath)
            return count_words(*text);
    }
    return count;
}

int main(int argc, char** argv) {
    auto run = [&]() -> std::expected<int, StarException> {
        auto nativeRuntime = NativeRuntime::create();
        if (!nativeRuntime)
            return std::unexpected(std::move(nativeRuntime.error()));
        auto rootLoader = RootLoader::create({{}, {}, {}, LogLevel::Error, false, {}});
        if (!rootLoader)
            return std::unexpected(std::move(rootLoader.error()));
        rootLoader->set_summary(
            "Calculate a (very approximate) word count of user-facing text in assets");
        auto initialized = rootLoader->command_init_or_die(native_arguments(argc, argv));
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
        auto& root = initialized->first;
        auto assets = root->assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        StringMap<int> wordCounts;
        using CountFunction = std::function<std::expected<int, StarException>(Json const&)>;
        using FilterFunction = std::function<std::expected<bool, StarException>(String const&)>;
        auto countWordsInType =
            [&](String const& type, CountFunction countFunction,
                std::optional<FilterFunction> filterFunction = {},
                std::optional<String> wordCountKey = {}) -> std::expected<void, StarException> {
            auto scanned = (*assets)->scan_extension(type);
            if (!scanned)
                return std::unexpected(std::move(scanned.error()));
            StringList files;
            for (auto const& key : scanned->get()) {
                auto const& path = key.string();
                if (filterFunction) {
                    auto include = (*filterFunction)(path);
                    if (!include)
                        return std::unexpected(std::move(include.error()));
                    if (!*include)
                        continue;
                }
                files.push_back(path);
            }
            if (auto queued = (*assets)->queue_jsons(files); !queued)
                return queued;
            for (auto const& path : files) {
                auto json = (*assets)->json(path);
                if (!json)
                    return std::unexpected(std::move(json.error()));
                if (json->is_null())
                    continue;
                auto count = countFunction(*json);
                if (!count)
                    return std::unexpected(std::move(count.error()));
                String countKey =
                    wordCountKey ? *wordCountKey : String(Star::format(".{} files", type));
                wordCounts[countKey] += *count;
            }
            return {};
        };

        StringList itemFileTypes = {"tech",        "item",       "liqitem",        "matitem",
                                    "miningtool",  "flashlight", "wiretool",       "beamaxe",
                                    "tillingtool", "painttool",  "harvestingtool", "head",
                                    "chest",       "legs",       "back",           "currencyitem",
                                    "consumable",  "blueprint",  "inspectiontool", "instrument",
                                    "thrownitem",  "unlock",     "activeitem",     "augment"};
        for (auto const& itemFileType : itemFileTypes) {
            if (auto counted = countWordsInType(itemFileType,
                                                [](Json const& json) {
                                                    return count_fields(json, {"shortdescription",
                                                                               "description"});
                                                });
                !counted)
                return std::unexpected(std::move(counted.error()));
        }
        if (auto counted =
                countWordsInType("object",
                                 [](Json const& json) {
                                     return count_fields(json,
                                                         {"shortdescription", "description",
                                                          "apexDescription", "avianDescription",
                                                          "glitchDescription", "floranDescription",
                                                          "humanDescription", "hylotlDescription",
                                                          "novakidDescription"});
                                 });
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted =
                countWordsInType("codex",
                                 [](Json const& json) -> std::expected<int, StarException> {
                                     auto count = count_fields(json, {"title", "description"});
                                     if (!count)
                                         return count;
                                     auto pages = json.get<JsonArray>("contentPages", JsonArray());
                                     if (!pages)
                                         return std::unexpected(std::move(pages.error()));
                                     for (auto const& page : *pages) {
                                         auto text = page.as<String>();
                                         if (!text)
                                             return std::unexpected(std::move(text.error()));
                                         auto words = count_words(*text);
                                         if (!words)
                                             return words;
                                         *count += *words;
                                     }
                                     return *count;
                                 });
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted = countWordsInType("monstertype",
                                            [](Json const& json) {
                                                return count_fields(json, {"description"});
                                            });
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted =
                countWordsInType("radiomessages",
                                 [](Json const& json) -> std::expected<int, StarException> {
                                     auto messages = json.iterate_object();
                                     if (!messages)
                                         return std::unexpected(std::move(messages.error()));
                                     int count = 0;
                                     for (auto const& message : *messages) {
                                         auto words = count_fields(message.second, {"text"});
                                         if (!words)
                                             return words;
                                         count += *words;
                                     }
                                     return count;
                                 });
            !counted)
            return std::unexpected(std::move(counted.error()));
        FilterFunction dialogFilter = [](String const& path) {
            return path.starts_with("/dialog/");
        };
        if (auto counted = countWordsInType("config", count_only_strings, dialogFilter,
                                            String("NPC dialog (.config files)"));
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted = countWordsInType(
                "npctype",
                [](Json const& json) -> std::expected<int, StarException> {
                    auto config = json.get("scriptConfig", Json());
                    if (!config)
                        return std::unexpected(std::move(config.error()));
                    if (!*config)
                        return 0;
                    auto dialog = config->get("dialog", Json());
                    if (!dialog)
                        return std::unexpected(std::move(dialog.error()));
                    return count_only_strings(*dialog);
                },
                {}, String("NPC dialog (.npctype files)"));
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted =
                countWordsInType("questtemplate",
                                 [](Json const& json) -> std::expected<int, StarException> {
                                     auto count =
                                         count_fields(json, {"title", "text", "completionText"});
                                     if (!count)
                                         return count;
                                     auto config = json.get("scriptConfig", Json());
                                     if (!config)
                                         return std::unexpected(std::move(config.error()));
                                     if (*config) {
                                         auto text = config->get("generatedText", Json());
                                         if (!text)
                                             return std::unexpected(std::move(text.error()));
                                         auto words = count_only_strings(*text);
                                         if (!words)
                                             return words;
                                         *count += *words;
                                     }
                                     return *count;
                                 });
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted =
                countWordsInType("collection",
                                 [](Json const& json) -> std::expected<int, StarException> {
                                     auto collectables = json.get("collectables", Json());
                                     if (!collectables)
                                         return std::unexpected(std::move(collectables.error()));
                                     auto entries = collectables->iterate_object();
                                     if (!entries)
                                         return std::unexpected(std::move(entries.error()));
                                     int count = 0;
                                     for (auto const& entry : *entries) {
                                         auto words = count_fields(entry.second, {"description"});
                                         if (!words)
                                             return words;
                                         count += *words;
                                     }
                                     return count;
                                 });
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted =
                countWordsInType("cinematic",
                                 [](Json const& json) -> std::expected<int, StarException> {
                                     auto panels = json.get("panels", Json());
                                     if (!panels)
                                         return std::unexpected(std::move(panels.error()));
                                     auto entries = panels->iterate_array();
                                     if (!entries)
                                         return std::unexpected(std::move(entries.error()));
                                     int count = 0;
                                     for (auto const& panel : *entries) {
                                         auto text = panel.opt<String>("text");
                                         if (!text)
                                             return std::unexpected(std::move(text.error()));
                                         if (!*text)
                                             continue;
                                         // Ignore the pipe-separated lists of backer names in the credits.
                                         auto backerNames = (**text).contains("|");
                                         if (!backerNames)
                                             return std::unexpected(std::move(backerNames.error()));
                                         if (!*backerNames) {
                                             auto words = count_words(**text);
                                             if (!words)
                                                 return words;
                                             count += *words;
                                         }
                                     }
                                     return count;
                                 });
            !counted)
            return std::unexpected(std::move(counted.error()));
        if (auto counted =
                countWordsInType("aimission",
                                 [](Json const& json) -> std::expected<int, StarException> {
                                     auto species = json.get("speciesText", Json());
                                     if (!species)
                                         return std::unexpected(std::move(species.error()));
                                     auto entries = species->iterate_object();
                                     if (!entries)
                                         return std::unexpected(std::move(entries.error()));
                                     int count = 0;
                                     for (auto const& entry : *entries) {
                                         auto words =
                                             count_fields(entry.second,
                                                          {"buttonText", "repeatButtonText"});
                                         if (!words)
                                             return words;
                                         count += *words;
                                         auto speech = entry.second.get("selectSpeech");
                                         if (!speech)
                                             return std::unexpected(std::move(speech.error()));
                                         if (*speech) {
                                             auto speechWords = count_fields(*speech, {"text"});
                                             if (!speechWords)
                                                 return speechWords;
                                             count += *speechWords;
                                         }
                                     }
                                     return count;
                                 });
            !counted)
            return std::unexpected(std::move(counted.error()));
        auto cockpit = (*assets)->json("/interface/cockpit/cockpit.config");
        if (!cockpit)
            return std::unexpected(std::move(cockpit.error()));
        int cockpitCount = 0;
        for (std::string_view field : {"visitableTypeDescription", "worldTypeDescription"}) {
            auto descriptions = cockpit->get(field);
            if (!descriptions)
                return std::unexpected(std::move(descriptions.error()));
            auto words = count_only_strings(*descriptions);
            if (!words)
                return words;
            cockpitCount += *words;
        }
        wordCounts["planet descriptions (cockpit.config)"] = cockpitCount;
        int total = 0;
        for (auto const& count : wordCounts) {
            if (auto written = Star::print("{} words in {}\n", count.second, count.first); !written)
                return std::unexpected(std::move(written.error()));
            total += count.second;
        }
        if (auto written = Star::print("approximately {} words total\n", total); !written)
            return std::unexpected(std::move(written.error()));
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
