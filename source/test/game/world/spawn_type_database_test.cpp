import std;
import star.algorithm;
import star.assets;
import star.biome;
import star.biome_database;
import star.file;
import star.format;
import star.game_test;
import star.json;
import star.logging;
import star.map;
import star.random;
import star.root;
import star.material_database;
import star.spawn_type_database;
import star.string;
import star.unicode;
import star.vector;
import star.weighted_pool;

using namespace Star;

namespace {

template <typename T>
bool checked(GameTest& test, std::expected<T, StarException> const& result, std::string_view step,
             std::source_location at = std::source_location::current()) {
    return test.check(bool(result),
                      result ? step : Star::format("{}: {}", step, result.error().what()), at);
}

std::expected<void, StarException> write_asset(String const& directory, String const& name,
                                               String const& text) {
    return File::write_file(text, File::relative_to(directory, name));
}

template <typename Body>
void with_catalog_assets(GameTest& test, std::initializer_list<String> paths, Body body) {
    auto directory = File::temporary_directory(test.root().random());
    if (!checked(test, directory, "create temporary spawn asset directory"))
        return;
    auto cleanup = make_scope_exit(
        [&] { checked(test, File::remove_all(*directory), "remove spawn asset directory"); });
    if (!checked(test, write_asset(*directory, "preload.config", "[]"),
                 "write isolated preload list"))
        return;
    for (auto const& path : paths)
        if (!checked(test, write_asset(*directory, path, "[]"), "write indexed spawn fixture file"))
            return;
    Assets::Settings settings{};
    settings.workerPoolSize = 1;
    settings.assetTimeToLive = 10;
    Logger logger;
    auto assets =
        Assets::create(logger, test.root().random(), test.root().log_map(), settings, {*directory});
    if (checked(test, assets, "open isolated spawn assets"))
        body(**assets, *directory);
}

const GameTestRegistration CATALOG_BOUNDS(
    "SpawnTypeDatabase", "ResourceNumericBoundsAndConcreteCandidates", [](GameTest& test) {
        with_catalog_assets(test, {"bounds.spawntypes"},
                            [&](Assets& assets, String const& directory) {
                                using namespace std::string_view_literals;
                                std::array const
                                    rejected{std::pair{"groupSize"sv, "[-1,0]"sv},
                                             std::pair{"groupSize"sv, "[2,1]"sv},
                                             std::pair{"groupSize"sv, "[0,2147483648]"sv},
                                             std::pair{"groupSize"sv, "[0,0.5]"sv},
                                             std::pair{"dayLevelAdjustment"sv, "[0,1e39]"sv},
                                             std::pair{"nightLevelAdjustment"sv, "[-1e99999,0]"sv},
                                             std::pair{"spawnChance"sv, "1e99999"sv},
                                             std::pair{"spawnChance"sv, "1e39"sv},
                                             std::pair{"monsterType"sv, "\"\""sv},
                                             std::pair{"monsterType"sv, "[]"sv},
                                             std::pair{"monsterType"sv,
                                                       "[[0,\"poptop\"],[-1,\"poptop\"]]"sv},
                                             std::pair{"monsterType"sv,
                                                       "[[1,\"poptop\"],[2,\"\"]]"sv}};
                                for (auto const& [field, literal] : rejected) {
                                    auto fixedField =
                                        field == "monsterType" ? R"("spawnChance":1)"
                                        : field == "spawnChance"
                                            ? R"("monsterType":"poptop")"
                                            : R"("spawnChance":1,"monsterType":"poptop")";
                                    auto config =
                                        Star::format(R"([{{"name":"bounds-probe", {}, "{}":{}}}])",
                                                     fixedField, field, literal);
                                    if (!checked(test,
                                                 write_asset(directory, "bounds.spawntypes",
                                                             config),
                                                 "write malformed catalog entry"))
                                        return;
                                    assets.hot_reload();
                                    auto rejectedCatalog = SpawnTypeDatabase::create(assets);
                                    auto reason =
                                        rejectedCatalog
                                            ? std::string_view{}
                                            : std::string_view(rejectedCatalog.error().what());
                                    test.check(reason.contains("/bounds.spawntypes") &&
                                                   reason.contains("bounds-probe") &&
                                                   reason.contains(field),
                                               Star::format("reject {}={} with resource, entry and "
                                                            "field context: {}",
                                                            field, literal, reason));
                                }

                                if (!checked(test, write_asset(directory, "bounds.spawntypes", R"([
      {"name":"zero", "monsterType":"poptop", "groupSize":[0,0], "spawnChance":0},
      {"name":"finite", "monsterType":[[0,""],[2,"poptop"]], "groupSize":[0.0,2147483647], "spawnChance":1.5,
       "dayLevelAdjustment":[-1.25,2.5], "nightLevelAdjustment":[-5,-1]},
      {"name":"negativeChance", "monsterType":"poptop", "spawnChance":-0.5}
    ])"),
                                             "repair catalog data"))
                                    return;
                                assets.hot_reload();
                                auto database = SpawnTypeDatabase::create(assets);
                                if (!checked(test, database,
                                             "load zero-size and finite legacy entries"))
                                    return;
                                auto zero = (*database)->spawn_type("zero");
                                auto finite = (*database)->spawn_type("finite");
                                auto negative = (*database)->spawn_type("negativeChance");
                                if (!checked(test, zero, "find zero-size entry") ||
                                    !checked(test, finite, "find finite entry") ||
                                    !checked(test, negative, "find negative finite chance"))
                                    return;
                                test.check(zero->get().groupSize == Vec2I(0, 0) &&
                                               zero->get().spawnChance == 0.0f,
                                           "zero group size and zero chance are valid");
                                auto const& value = finite->get();
                                test.check(value.groupSize ==
                                                   Vec2I(0, std::numeric_limits<int>::max()) &&
                                               value.spawnChance == 1.5f &&
                                               value.dayLevelAdjustment == Vec2F(-1.25f, 2.5f) &&
                                               value.nightLevelAdjustment == Vec2F(-5, -1) &&
                                               negative->get().spawnChance == -0.5f,
                                           "finite chances and adjustments retain their values");
                            });
    });

const GameTestRegistration CATALOG_IDENTITY(
    "SpawnTypeDatabase", "CrossFileSeedOrderAndBorrowedGeneration", [](GameTest& test) {
        with_catalog_assets(
            test, {"alpha.spawntypes", "omega.spawntypes"},
            [&](Assets& assets, String const& directory) {
                auto paths = assets.scan_extension("spawntypes");
                if (!checked(test, paths, "scan fixture spawn files") ||
                    !test.check(paths->get().size() == 2, "scan exactly two files"))
                    return;
                // The extension index is a hash set: assert catalog order against its actual traversal, not alphabetic order.
                auto first = paths->get().begin()->string();
                auto second = std::next(paths->get().begin())->string();
                auto put = [&](String const& path, String const& text) {
                    return checked(test,
                                   write_asset(directory,
                                               String(std::string_view(path.utf8()).substr(1)),
                                               text),
                                   "write cross-file spawn entries");
                };
                if (!put(first, R"([
      {"name":"firstImplicit", "monsterType":"poptop", "spawnChance":1},
      {"name":"explicitZero", "monsterType":"poptop", "spawnChance":1, "seedMix":0}
    ])") || !put(second, R"([
      {"name":"secondImplicit", "monsterType":"poptop", "spawnChance":1},
      {"name":"explicitNull", "monsterType":"poptop", "spawnChance":1, "seedMix":null},
      {"name":"thirdImplicit", "monsterType":"poptop", "spawnChance":1}
    ])"))
                    return;
                assets.hot_reload();
                auto generation = SpawnTypeDatabase::create(assets);
                if (!checked(test, generation, "load spawn types across files"))
                    return;
                for (auto const& [name, seed] :
                     std::array<std::pair<std::string_view, std::uint64_t>, 5>{
                         {{"firstImplicit", 1},
                          {"explicitZero", 0},
                          {"secondImplicit", 2},
                          {"explicitNull", 0},
                          {"thirdImplicit", 3}}}) {
                    auto found = (*generation)->spawn_type(String(name));
                    if (!checked(test, found, "look up assigned seedMix"))
                        return;
                    test.check(found->get().seedMix == seed,
                               Star::format("seedMix of {} is {}", name, seed));
                }
                auto original = (*generation)->spawn_type("firstImplicit");
                if (!checked(test, original, "borrow first generation spawn type"))
                    return;

                if (!put(second,
                         R"([{"name":"firstImplicit", "monsterType":"poptop", "spawnChance":0}])"))
                    return;
                assets.hot_reload();
                auto duplicate = SpawnTypeDatabase::create(assets);
                auto reason =
                    duplicate ? std::string_view{} : std::string_view(duplicate.error().what());
                test.check(reason.contains("Duplicate") && reason.contains("firstImplicit") &&
                               reason.contains(second.utf8()),
                           Star::format("duplicate reports exact identity and the second path: {}",
                                        reason));

                if (!put(
                        first,
                        R"([{"name":"firstImplicit", "monsterType":"poptop", "spawnChance":0, "seedMix":44}])") ||
                    !put(second, "[]"))
                    return;
                assets.hot_reload();
                auto replacement = SpawnTypeDatabase::create(assets);
                if (!checked(test, replacement, "load repaired catalog generation"))
                    return;
                auto current = (*replacement)->spawn_type("firstImplicit");
                auto previous = (*generation)->spawn_type("firstImplicit");
                if (!checked(test, current, "look up replacement type") ||
                    !checked(test, previous, "look up retained type"))
                    return;
                test.check(std::addressof(original->get()) == std::addressof(previous->get()) &&
                               std::addressof(original->get()) != std::addressof(current->get()) &&
                               original->get().seedMix == 1 &&
                               original->get().spawnChance == 1.0f &&
                               current->get().seedMix == 44 && current->get().spawnChance == 0.0f,
                           "retained type borrow still denotes exactly the old catalog entry after "
                           "repair");
                test.check(!(*replacement)->spawn_type("thirdImplicit"),
                           "removed type does not leak into the replacement catalog");
            });
    });

const GameTestRegistration
    AREA_MASK("SpawnTypeDatabase", "AreaMaskLegacyCasePriorityAndUtf8", [](GameTest& test) {
        using Area = SpawnParameters::Area;
        using Region = SpawnParameters::Region;
        using Time = SpawnParameters::Time;
        auto config = [](JsonObject fields) {
            fields.insert_or_assign("region", "ExPoSeD");
            fields.insert_or_assign("time", "NiGhT");
            return Json(std::move(fields));
        };
        auto all = SpawnParameters::create(Json{});
        auto wildcard = SpawnParameters::create(config({{"area", "all"}, {"areas", "ignored"}}));
        auto single = SpawnParameters::create(
            config({{"area", "SuRfAcE"}, {"areas", JsonArray{"liquid", "bad"}}}));
        auto multiple = SpawnParameters::create(
            config({{"area", Json{}}, {"areas", JsonArray{"LiQuId", "CeIlInG", "LIQUID"}}}));
        if (!checked(test, all, "parse null spawnParameters") ||
            !checked(test, wildcard, "parse scalar all with invalid plural") ||
            !checked(test, single, "honor scalar before plural") ||
            !checked(test, multiple, "defer null scalar to plural"))
            return;
        std::array const orderedNames{std::pair{Area::Surface, std::string_view("surface")},
                                      std::pair{Area::Ceiling, std::string_view("ceiling")},
                                      std::pair{Area::Air, std::string_view("air")},
                                      std::pair{Area::Liquid, std::string_view("liquid")},
                                      std::pair{Area::Solid, std::string_view("solid")}};
        test.check(std::ranges::equal(SpawnParameters::AREA_NAMES, orderedNames),
                   "debug area name order is unchanged");
        for (auto [area, name] : orderedNames) {
            test.check(all->areas.contains(area) && wildcard->areas.contains(area),
                       Star::format("both wildcard masks contain {}", name));
            test.check(single->areas.contains(area) == (area == Area::Surface),
                       Star::format("scalar priority for {}", name));
            test.check(multiple->areas.contains(area) ==
                           (area == Area::Ceiling || area == Area::Liquid),
                       Star::format("plural membership for {}", name));
        }
        test.check(all->region == Region::All && all->time == Time::All &&
                       single->region == Region::Exposed && single->time == Time::Night,
                   "null wildcards and case-folded region/time values");
        auto otherRegion = SpawnParameters::create(
            JsonObject{{"area", "surface"}, {"region", "enclosed"}, {"time", "all"}});
        auto otherTime = SpawnParameters::create(
            JsonObject{{"area", "surface"}, {"region", "all"}, {"time", "day"}});
        if (!checked(test, otherRegion, "parse conflicting region") ||
            !checked(test, otherTime, "parse conflicting time"))
            return;
        test.check(all->compatible(*single) && single->compatible(*all) &&
                       single->compatible(*wildcard) && !single->compatible(*multiple) &&
                       !single->compatible(*otherRegion) && !single->compatible(*otherTime),
                   "compatible requires shared area and matching or wildcard region and time");
        for (JsonObject fields :
             {JsonObject{}, JsonObject{{"areas", JsonArray{}}}, JsonObject{{"areas", Json{}}}}) {
            auto empty = SpawnParameters::create(config(std::move(fields)));
            if (checked(test, empty, "parse omitted, empty, or null areas"))
                test.check(empty->areas.empty() && !empty->compatible(*all) &&
                               !all->compatible(*empty),
                           "non-null parameters with no selected areas do not match even a "
                           "wildcard");
        }
        for (JsonObject fields :
             {JsonObject{{"area", "ALL"}}, JsonObject{{"areas", JsonArray{"all"}}},
              JsonObject{{"area", "日本語"}}}) {
            auto unknown = SpawnParameters::create(config(std::move(fields)));
            test.check(!unknown && unknown.error().is<MapException>(),
                       "uppercase/plural all and valid non-ASCII names are lookup misses");
        }
        String const invalid(std::string_view("sUrFaCe\xff", 8));
        auto malformed =
            SpawnParameters::create(config({{"area", invalid}, {"areas", JsonArray{"surface"}}}));
        test.check(!malformed && malformed.error().is<UnicodeException>(),
                   "invalid UTF-8 in the priority field does not fall back to plural");
    });

const GameTestRegistration BIOME_GROUPS(
    "SpawnTypeDatabase", "BiomeGroupSelectionStorageAndAssetRepair", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!checked(test, directory, "create private biome fixture directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { checked(test, File::remove_all(*directory), "remove private biome fixture"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!checked(test, File::create_directory(overlay), "create biome asset overlay"))
            return;
        auto put = [&](String const& name, String const& text) {
            return checked(test, write_asset(overlay, name, text), "write biome fixture asset");
        };
        if (!put("spawning.config", R"({"spawnGroups":{"spawn-audit-common":false}})") ||
            !put("spawn-audit-common.biome", R"({"name":"spawn-audit-common", "spawnProfile":{
           "groups":[{"select":1,"pool":"spawn-audit-common"}]}})") ||
            !put("spawn-audit-inline.biome",
                 R"({"name":"spawn-audit-inline", "spawnProfile":{"groups":[
           {"select":2,"pool":[[4,"repeat"],[3,"middle"],[5,"repeat"],[2,"end"]]},
           {"select":0,"pool":[[1,"not-selected"]]},
           {"select":1,"pool":[[1,"left"],[1,"right"]]},
           {"select":5,"pool":[]}
         ]}})"))
            return;
        auto settings = test.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.mixRandomEntropy = false;
        auto root = Root::create(std::move(settings));
        if (!checked(test, root, "open root with biome fixtures"))
            return;
        auto biomes = (*root)->content().get<BiomeDatabase>();
        if (!checked(test, biomes, "load native biome catalog"))
            return;
        if (!checked(test, (*root)->content().get<MaterialDatabase>(),
                     "warm material dependencies before checking gameplay RNG"))
            return;

        auto duplicatePool =
            WeightedPool<String>::from_range(std::array<std::pair<double, String>, 4>{
                {{4, "repeat"}, {3, "middle"}, {5, "repeat"}, {2, "end"}}});
        auto finalPool = WeightedPool<String>::from_range(
            std::array<std::pair<double, String>, 2>{{{1, "left"}, {1, "right"}}});
        if (!checked(test, duplicatePool, "build reference index pool") ||
            !checked(test, finalPool, "build reference final pool"))
            return;
        bool duplicateIndicesSelected = false;
        bool zeroAdvancementObserved = false;
        constexpr std::uint64_t RANDOM_SEED = 137;
        (*root)->random().seed(RANDOM_SEED);
        auto referenceRandom = RandomSource(RANDOM_SEED);
        for (std::uint64_t seed :
             {0ull, 1ull, 2ull, 3ull, 4ull, 10ull, 73ull, 0xffffffffffffffffull}) {
            auto biome = (*biomes)->create_biome("spawn-audit-inline", seed, 32, 1);
            if (!checked(test, biome,
                         "generate inline biome despite malformed unused common group"))
                return;
            auto selectedEntries = duplicatePool->select_unique(2, seed + 1);
            auto finalEntry = finalPool->select_unique(1, seed + 3);
            duplicateIndicesSelected |= std::ranges::count(selectedEntries, String("repeat")) == 2;
            zeroAdvancementObserved |= finalEntry != finalPool->select_unique(1, seed + 2);
            StringSet expected;
            expected.insert_range(selectedEntries);
            expected.insert_range(finalEntry);
            auto const& generated = (*biome)->spawnProfile;
            test.check(std::ranges::equal(generated.spawnTypes, expected) &&
                           !generated.spawnTypes.contains("not-selected"),
                       Star::format("seed {} preserves pool-index selection, final deduplication "
                                    "and name traversal",
                                    seed));
            test.check(generated.monsterParameters == Json(JsonObject{}),
                       "generated default monster parameters are an object");

            if (seed == 0) {
                auto stored = (*biome)->to_json();
                if (!checked(test, stored, "write generated biome"))
                    return;
                auto generatedRoundTrip = Biome::create(**root, *stored);
                if (!checked(test, generatedRoundTrip, "read generated biome store"))
                    return;
                auto generatedSave = generatedRoundTrip->to_json();
                if (!checked(test, generatedSave, "save round-tripped generated biome"))
                    return;
                auto generatedParameters =
                    generatedSave->get("spawnProfile").and_then([](Json const& profile) {
                        return profile.get("monsterParameters");
                    });
                test.check(generatedParameters && *generatedParameters == Json(JsonObject{}) &&
                               generatedRoundTrip->spawnProfile.spawnTypes == generated.spawnTypes,
                           "generated object and spawn names survive biome store round-trip");
                auto names = generated.to_json().get("spawnTypes");
                if (!checked(test, names, "read stored spawn names"))
                    return;
                auto legacy = stored->set("spawnProfile", JsonObject{{"spawnTypes", *names}});
                if (!checked(test, legacy, "remove monsterParameters from legacy store"))
                    return;
                auto legacyRoundTrip = Biome::create(**root, *legacy);
                if (!checked(test, legacyRoundTrip, "read old biome store"))
                    return;
                auto legacySave = legacyRoundTrip->to_json();
                if (!checked(test, legacySave, "save old biome store"))
                    return;
                auto savedParameters =
                    legacySave->get("spawnProfile").and_then([](Json const& profile) {
                        return profile.get("monsterParameters");
                    });
                test.check(savedParameters && savedParameters->is_null() &&
                               legacyRoundTrip->spawnProfile.monsterParameters.is_null() &&
                               legacyRoundTrip->spawnProfile.spawnTypes == generated.spawnTypes,
                           "legacy omission retains null, not the generated empty object, and "
                           "preserves spawn names");
            }
        }
        test.check(duplicateIndicesSelected && zeroAdvancementObserved,
                   "seed cases exercise duplicate indices and advancement through select=0");
        test.check((*root)->random().next_u64() == referenceRandom.next_u64(),
                   "biome profile generation leaves the gameplay RNG untouched");

        auto broken = (*biomes)->create_biome("spawn-audit-common", 42, 32, 1);
        auto reason = broken ? std::string_view{} : std::string_view(broken.error().what());
        if (!test.check(reason.contains("/spawning.config"),
                        Star::format("used malformed group reports its asset: {}", reason)))
            return;
        auto expectCommon = [&](String const& name) {
            biomes = (*root)->content().get<BiomeDatabase>();
            if (!checked(test, biomes, "acquire current biome catalog"))
                return;
            auto generated = (*biomes)->create_biome("spawn-audit-common", 42, 32, 1);
            if (!checked(test, generated, "generate named group after asset reload"))
                return;
            auto const& group = (*generated)->spawnProfile.spawnTypes;
            test.check(group.size() == 1 && group.contains(name),
                       Star::format("named pool yields only {}", name));
        };
        if (!put("spawning.config", R"({"spawnGroups":{"spawn-audit-common":[[1,"repaired"]]}})") ||
            !checked(test, (*root)->hot_reload(),
                     "repair common pool in replacement asset generation"))
            return;
        expectCommon("repaired");
        if (!put("spawning.config",
                 R"({"spawnGroups":{"spawn-audit-common":[[1,"replacement"]]}})") ||
            !checked(test, (*root)->hot_reload(), "replace previously cached common pool"))
            return;
        expectCommon("replacement");
    });

}  // namespace
