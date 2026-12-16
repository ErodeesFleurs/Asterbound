import star.json;
import star.string;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;

#include "gtest/gtest.h"

import star.humanoid;
import star.species_database;
import star.game_test;
import star.algorithm;
import star.file;
import star.name_generator;
import star.random;
import star.game_types;
import star.lua;
import star.lua_root;
import star.root_lua_bindings;
import star.unicode;

using namespace Star;

const GameTestRegistration SPECIES_GENDER_COVERAGE(
    "SpeciesTest", "NameGenAndOuchNoisesMustCoverEveryGender", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto speciesFiles = (*assets)->scan_extension("species");
        ASSERT_TRUE(speciesFiles);
        ASSERT_FALSE(speciesFiles->get().empty());

        auto config = (*assets)->json(speciesFiles->get().begin()->string());
        ASSERT_TRUE(config);
        auto valid = SpeciesDefinition::create(fixture.root().content(), **assets, *config);
        ASSERT_TRUE(valid);

        // Both lists are indexed by Gender, so a species has to provide an entry for
        // every gender.  A shorter list used to be read with operator[], which is out
        // of bounds (upstream #599: an empty ouchNoises array was an access
        // violation).
        for (auto key : {String("nameGen"), String("ouchNoises")}) {
            auto emptyConfig = config->set(key, JsonArray());
            ASSERT_TRUE(emptyConfig);
            auto empty =
                SpeciesDefinition::create(fixture.root().content(), **assets, *emptyConfig);
            ASSERT_FALSE(empty);
            EXPECT_TRUE(empty.error().is<StarException>());
            auto entries = config->get(key);
            ASSERT_TRUE(entries);
            auto first = entries->get(0);
            ASSERT_TRUE(first);
            auto shortConfig = config->set(key, JsonArray{*first});
            ASSERT_TRUE(shortConfig);
            auto shortened =
                SpeciesDefinition::create(fixture.root().content(), **assets, *shortConfig);
            ASSERT_FALSE(shortened);
            EXPECT_TRUE(shortened.error().is<StarException>());
        }
    });

namespace {

template <std::invocable<Root&, String const&> Run>
void with_species_assets(GameTest& fixture, Run&& run) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto const overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directories(File::relative_to(overlay, "names")));
    ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
    ASSERT_TRUE(
        File::write_file(String("[]"), File::relative_to(overlay, "names/profanityfilter.config")));
    ASSERT_TRUE(File::write_file(String(R"(["MaleOne","MaleTwo","MaleThree"])"),
                                 File::relative_to(overlay, "names/male.config")));
    ASSERT_TRUE(File::write_file(String(R"(["FemaleOne","FemaleTwo","FemaleThree"])"),
                                 File::relative_to(overlay, "names/female.config")));
    ASSERT_TRUE(
        File::
            write_file(String(
                           R"({"marker":"old","personalities":[["idle.1","idle.2",[1,2],[3,4]]]})"),
                       File::relative_to(overlay, "test-humanoid.config")));

    auto settings = fixture.root_settings();
    settings.assetDirectories.clear();
    settings.assetSources = {overlay};
    settings.storageDirectory = File::relative_to(*directory, "storage");
    settings.logDirectory = {};
    settings.logFile = {};
    settings.runtimeConfigFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    auto root = Root::create(std::move(settings));
    ASSERT_TRUE(root) << root.error().what();
    run(**root, overlay);
}

JsonObject species_config(String kind, JsonArray genders) {
    return {{"kind", std::move(kind)},
            {"genders", std::move(genders)},
            {"charCreationTooltip", JsonObject{}},
            {"humanoidConfig", "/test-humanoid.config"},
            {"nameGen", JsonArray{"/names/male.config", "/names/female.config"}},
            {"ouchNoises", JsonArray{"/male.ogg", "/female.ogg"}},
            {"HairGroup", "speciesHair"},
            {"hairGroup", "notTheSpeciesKey"},
            {"bodyColor", JsonArray{"?replace;112233=445566", "?replace;112233=778899"}}};
}

std::expected<void, StarException> write_species_config(String const& file, JsonObject config) {
    auto text = Json(std::move(config)).repr();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return File::write_file(*text, file);
}

std::expected<std::shared_ptr<LuaRoot>, StarException> species_lua_root(Root& root) {
    auto lua = LuaRoot::create(root);
    if (!lua)
        return std::unexpected(std::move(lua.error()));
    auto callbacks = lua_bindings::make_root_callbacks(root);
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    (*lua)->add_callbacks("root", *callbacks);
    return lua;
}

const GameTestRegistration SPECIES_CANONICAL_KEYS(
    "SpeciesTest", "CanonicalKeysKeepRawKindAndRejectBothDuplicateOrders", [](GameTest& fixture) {
        with_species_assets(fixture, [](Root& root, String const& overlay) {
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "a.species"),
                                             species_config("HuMaN", {})));
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "b.species"),
                                             species_config("ÉToiLe", {})));
            auto database = root.content().get<SpeciesDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            auto human = (*database)->species("hUmAn");
            ASSERT_TRUE(human) << human.error().what();
            EXPECT_EQ((*human)->kind(), "HuMaN");
            EXPECT_EQ((*human)->options().species, "HuMaN");
            EXPECT_EQ((*human)->config().get_string("kind"), String("HuMaN"));
            auto other = (*database)->species("Étoile");
            ASSERT_TRUE(other) << other.error().what();
            EXPECT_EQ((*other)->kind(), "ÉToiLe");
            auto const& entries = (*database)->all_species();
            EXPECT_EQ(entries.size(), 2u);
            EXPECT_TRUE(entries.contains(String("human")));
            EXPECT_FALSE(entries.contains(String("HuMaN")));
            EXPECT_TRUE(entries.contains(String("Étoile")));

            auto missing = (*database)->species("NotRegistered");
            ASSERT_FALSE(missing);
            EXPECT_NE(missing.error().what().find("NotRegistered"), std::string::npos);
            auto malformed = (*database)->species(String("human\xff"));
            ASSERT_FALSE(malformed);
            EXPECT_TRUE(malformed.error().is<UnicodeException>());

            auto assets = root.assets();
            ASSERT_TRUE(assets) << assets.error().what();
            auto paths = (*assets)->scan_extension("species");
            ASSERT_TRUE(paths) << paths.error().what();
            ASSERT_EQ(paths->get().size(), 2u);
            auto first = paths->get().begin();
            auto const firstPath = first->string();
            auto const secondPath = (++first)->string();
            auto const firstFile = File::relative_to(overlay, String(firstPath.utf8().substr(1)));
            auto const secondFile = File::relative_to(overlay, String(secondPath.utf8().substr(1)));
            for (bool uppercaseFirst : {false, true}) {
                String firstKind = uppercaseFirst ? "Human" : "human";
                String secondKind = uppercaseFirst ? "human" : "Human";
                SCOPED_TRACE(firstKind.utf8());
                ASSERT_TRUE(write_species_config(firstFile, species_config(firstKind, {})));
                ASSERT_TRUE(write_species_config(secondFile, species_config(secondKind, {})));
                auto duplicate = root.reload();
                ASSERT_FALSE(duplicate);
                EXPECT_EQ(root.content().get<SpeciesDatabase>(), *database);
                EXPECT_NE(duplicate.error().what().find("Duplicate species"), std::string::npos);
                EXPECT_EQ(duplicate.error().diagnostic_summary()->asset, secondPath.utf8());
            }

            ASSERT_TRUE(File::write_file(String(R"({"kind":"human)"
                                                "\xff"
                                                R"("})"),
                                         secondFile));
            auto malformedAsset = root.reload();
            ASSERT_FALSE(malformedAsset);
            EXPECT_EQ(root.content().get<SpeciesDatabase>(), *database);
            EXPECT_EQ(malformedAsset.error().diagnostic_summary()->asset, secondPath.utf8());
            EXPECT_NE(malformedAsset.error().what().find("UTF-8"), std::string::npos);
        });
    });

const GameTestRegistration SPECIES_NATIVE_GENDERS(
    "SpeciesTest", "NativeGenderOptionsResolveByNameAndKeepSeededChoices", [](GameTest& fixture) {
        with_species_assets(fixture, [](Root& root, String const& overlay) {
            Json female = JsonObject{{"name", "female"},
                                     {"hair", JsonArray{"femaleHair"}},
                                     {"hairGroup", "optionHair"},
                                     {"shirt", JsonArray{"femaleShirt"}},
                                     {"pants", JsonArray{"femalePants"}}};
            Json male = JsonObject{{"name", "male"},
                                   {"hair", JsonArray{"maleHair"}},
                                   {"shirt", JsonArray{"maleShirt"}},
                                   {"pants", JsonArray{"malePants"}}};
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "reversed.species"),
                                             species_config("Reversed", {female, male})));
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "single.species"),
                                             species_config("Single", {female})));
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "unknown.species"),
                                             species_config("UnknownGender",
                                                            {JsonObject{{"name", "custom"}}})));
            auto database = root.content().get<SpeciesDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            auto reversed = (*database)->species("reversed");
            ASSERT_TRUE(reversed) << reversed.error().what();
            auto const& options = (*reversed)->options().genderOptions;
            ASSERT_EQ(options.size(), 2u);
            EXPECT_EQ(options[0].gender, Gender::Female);
            EXPECT_EQ(options[1].gender, Gender::Male);
            auto unknown = (*database)->species("unknowngender");
            ASSERT_TRUE(unknown) << unknown.error().what();
            EXPECT_FALSE((*unknown)->options().genderOptions[0].gender);
            EXPECT_FALSE((*database)->create_humanoid("Pilot", "unknowngender", 0, 0, 0, 0, 0, 0, 0,
                                                      0, 0, 0));

            auto created =
                (*database)->create_humanoid("Pilot", "rEvErSeD", 0, 1, 0, 0, 0, 0, 4, 0, 8, 0);
            ASSERT_TRUE(created) << created.error().what();
            EXPECT_EQ(created->identity.species, "Reversed");
            EXPECT_EQ(created->identity.gender, Gender::Female);
            EXPECT_EQ(created->identity.hairGroup, "optionHair");
            EXPECT_EQ(created->identity.hairType, "femaleHair");
            EXPECT_EQ(created->identity.bodyDirectives.string(), "?replace;112233=778899");
            EXPECT_EQ(Json(created->armor).query("chest.parameters.colorIndex"), Json(4));
            EXPECT_EQ(Json(created->armor).query("legs.parameters.colorIndex"), Json(8));

            auto generator = root.content().get<PatternedNameGenerator>();
            ASSERT_TRUE(generator) << generator.error().what();
            constexpr std::int64_t SEED = -139;
            for (auto const& kind : {String("reversed"), String("single")}) {
                for (auto requested :
                     {std::optional<Gender>{Gender::Male}, std::optional<Gender>{Gender::Female},
                      std::optional<Gender>{}}) {
                    SCOPED_TRACE(kind.utf8());
                    RandomSource oracle(static_cast<std::uint64_t>(SEED));
                    auto const sampled = oracle.next_bool() ? Gender::Male : Gender::Female;
                    auto const selected =
                        kind == "single" ? Gender::Female : requested.value_or(sampled);
                    auto const maleSelected = selected == Gender::Male;
                    auto const rules = maleSelected ? String("/names/male.config")
                                                    : String("/names/female.config");
                    auto expectedName = (*generator)->generate_name(rules, oracle);
                    ASSERT_TRUE(expectedName) << expectedName.error().what();
                    JsonArray choices{maleSelected ? 1 : 0};
                    for (int draw = 0; draw < 9; ++draw)
                        choices.push_back(oracle.next_u32());
                    auto generated = (*database)->generate_humanoid(kind, SEED, requested);
                    ASSERT_TRUE(generated) << generated.error().what();
                    EXPECT_EQ(generated->identity.name, *expectedName);
                    EXPECT_EQ(generated->identity.gender, selected);
                    EXPECT_EQ(generated->identity.hairType,
                              maleSelected ? String("maleHair") : String("femaleHair"));
                    EXPECT_EQ(generated->identity.hairGroup,
                              maleSelected ? String("speciesHair") : String("optionHair"));
                    auto const armor = Json(generated->armor);
                    EXPECT_EQ(armor.query_string("chest.name"),
                              maleSelected ? String("maleShirt") : String("femaleShirt"));
                    EXPECT_EQ(armor.query_string("legs.name"),
                              maleSelected ? String("malePants") : String("femalePants"));
                    EXPECT_EQ(armor.query("chest.parameters.colorIndex"), choices[6]);
                    EXPECT_EQ(armor.query("legs.parameters.colorIndex"), choices[8]);
                    EXPECT_EQ(Json(generated->humanoidParameters).get("choices"), Json(choices));
                }
            }
        });
    });

const GameTestRegistration SPECIES_LUA_SEED(
    "SpeciesTest", "LuaGenerationAliasesOnlyDrawRootSeedWhenOmitted", [](GameTest& fixture) {
        with_species_assets(fixture, [](Root& root, String const& overlay) {
            auto config = species_config("Native", {JsonObject{{"name", "male"}},
                                                    JsonObject{{"name", "female"}}});
            config.set("shirt", JsonArray{"nativeShirt"});
            config.set("pants", JsonArray{"nativePants"});
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "native.species"),
                                             std::move(config)));
            auto database = root.content().get<SpeciesDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            auto generator = root.content().get<PatternedNameGenerator>();
            ASSERT_TRUE(generator) << generator.error().what();
            auto lua = species_lua_root(root);
            ASSERT_TRUE(lua) << lua.error().what();
            auto context = (*lua)->create_context();
            ASSERT_TRUE(context) << context.error().what();
            using Generated = LuaTupleReturn<Json, JsonObject, JsonObject>;
            auto check = [](std::expected<Generated, StarException> actual,
                            std::expected<CharacterCreationResult, StarException> expected) {
                ASSERT_TRUE(actual) << actual.error().what();
                ASSERT_TRUE(expected) << expected.error().what();
                auto identity = expected->identity.to_json();
                ASSERT_TRUE(identity) << identity.error().what();
                EXPECT_EQ(std::get<0>(*actual), *identity);
                EXPECT_EQ(Json(std::get<1>(*actual)), Json(expected->humanoidParameters));
                EXPECT_EQ(Json(std::get<2>(*actual)), Json(expected->armor));
            };
            for (std::string_view alias :
                 {"root.generateHumanoidIdentity", "root.generateHumanoid"}) {
                SCOPED_TRACE(alias);
                constexpr std::uint64_t ROOT_SEED = 31097;
                RandomService oracle(ROOT_SEED);
                root.random().seed(ROOT_SEED);
                ASSERT_NO_FATAL_FAILURE(
                    check(context->invoke_path<Generated>(alias, String("nAtIvE"), std::uint64_t{0},
                                                          String("female")),
                          (*database)->generate_humanoid("nAtIvE", 0, Gender::Female)));
                EXPECT_EQ(root.random().next_u64(), oracle.next_u64());

                auto const drawnSeed = std::bit_cast<std::int64_t>(oracle.next_u64());
                ASSERT_NO_FATAL_FAILURE(
                    check(context->invoke_path<Generated>(alias, String("nAtIvE")),
                          (*database)->generate_humanoid("nAtIvE", drawnSeed)));
                EXPECT_EQ(root.random().next_u64(), oracle.next_u64());
            }
        });
    });

const GameTestRegistration SPECIES_SCRIPT_CREATION(
    "SpeciesTest", "ScriptedCreationAndBuildKeepIsolatedEnvironmentsAndLuaArguments",
    [](GameTest& fixture) {
        with_species_assets(fixture, [](Root& root, String const& overlay) {
            auto config = species_config("Scripted", {JsonObject{{"name", "custom"}}});
            config.set("createScripts", JsonArray{"/create.lua"});
            config.set("buildScripts", JsonArray{"/build.lua"});
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "scripted.species"),
                                             std::move(config)));
            ASSERT_TRUE(File::write_file(String(R"LUA(
function create(name, species, gender, body, alt, hair, head, shirt, shirtColor, pants, pantsColor, personality, ...)
  calls = (calls or 0) + 1
  assert(root.speciesConfig(species).kind == "Scripted" and type(sb.printJson) == "function")
  local parameters = {calls = calls, option = gender, extras = select("#", ...)}
  if parameters.extras ~= 0 then
    local first, missing, flag, last = ...
    assert(first == 27 and missing == nil and flag == false and last == 1.25)
    assert(body == 1 and alt == 2 and hair == 3 and head == 4 and shirt == 5 and shirtColor == 6
        and pants == 7 and pantsColor == 8 and personality == 9)
  end
  return {name = name, species = species, gender = "female"}, parameters, {chest = {name = "scriptShirt"}}
end
)LUA"),
                                         File::relative_to(overlay, "create.lua")));
            ASSERT_TRUE(File::write_file(String(R"LUA(
function build(identity, parameters, base, config)
  calls = (calls or 0) + 1
  assert(root.speciesConfig(identity.species).kind == "Scripted" and type(sb.printJson) == "function")
  return {calls = calls, marker = base.marker, token = parameters.token, prior = config.prior}
end
)LUA"),
                                         File::relative_to(overlay, "build.lua")));
            auto database = root.content().get<SpeciesDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            auto definition = (*database)->species("scripted");
            ASSERT_TRUE(definition) << definition.error().what();
            auto const& options = (*definition)->options().genderOptions;
            ASSERT_EQ(options.size(), 1u);
            EXPECT_EQ(options[0].name, "custom");
            EXPECT_EQ(options[0].gender, Gender::Male);
            auto lua = species_lua_root(root);
            ASSERT_TRUE(lua) << lua.error().what();
            auto context = (*lua)->create_context();
            ASSERT_TRUE(context) << context.error().what();
            // Callback and species scripts run in different Lua engines; only primitive
            // variadic values can cross that boundary.
            auto rejectedReference = context->eval<bool>(R"LUA(
local ok, err = pcall(root.createHumanoid, "Pilot", "sCrIpTeD", 7, 1, 2, 3, 4, 5, 6, 7, 8, 9, {})
return not ok and string.find(tostring(err), "lua reference values cannot be shared between engines", 1, true) ~= nil
)LUA");
            ASSERT_TRUE(rejectedReference) << rejectedReference.error().what();
            EXPECT_TRUE(*rejectedReference);
            for (int call = 0; call < 2; ++call) {
                auto created = context->eval<bool>(R"LUA(
local identity, parameters, armor = root.createHumanoid(
    "Pilot", "sCrIpTeD", 7, 1, 2, 3, 4, 5, 6, 7, 8, 9, 27, nil, false, 1.25)
return identity.name == "Pilot" and identity.species == "sCrIpTeD" and identity.gender == "female"
    and parameters.calls == 1 and parameters.option == 7 and parameters.extras == 4
    and armor.chest.name == "scriptShirt"
)LUA");
                ASSERT_TRUE(created) << created.error().what();
                EXPECT_TRUE(*created);
                HumanoidIdentity identity;
                identity.species = "sCrIpTeD";
                auto built = (*database)->humanoid_config(identity, {{"token", 17}},
                                                          JsonObject{{"prior", 42}});
                ASSERT_TRUE(built) << built.error().what();
                EXPECT_EQ(*built, Json(JsonObject{{"calls", 1},
                                                  {"marker", "old"},
                                                  {"token", 17},
                                                  {"prior", 42}}));
            }
            auto generator = root.content().get<PatternedNameGenerator>();
            ASSERT_TRUE(generator) << generator.error().what();
            for (auto gender : {Gender::Male, Gender::Female}) {
                RandomSource oracle(42);
                (void)oracle.next_bool();
                auto expectedName =
                    (*generator)->generate_name((*definition)->name_gen(gender), oracle);
                ASSERT_TRUE(expectedName) << expectedName.error().what();
                auto generated = (*database)->generate_humanoid("sCrIpTeD", 42, gender);
                ASSERT_TRUE(generated) << generated.error().what();
                EXPECT_EQ(generated->identity.name, *expectedName);
                EXPECT_EQ(generated->identity.species, "sCrIpTeD");
                EXPECT_EQ(generated->identity.gender, Gender::Female);
                EXPECT_EQ(Json(generated->humanoidParameters).get("option"),
                          Json(static_cast<unsigned>(gender)));
                EXPECT_EQ(Json(generated->humanoidParameters).get("calls"), Json(1));
                EXPECT_EQ(Json(generated->humanoidParameters).get("extras"), Json(0));
            }
        });
    });

const GameTestRegistration SPECIES_HUMANOID_RELOAD(
    "SpeciesTest", "BaseHumanoidReloadsWithoutChangingHeldPersonalitySnapshot",
    [](GameTest& fixture) {
        with_species_assets(fixture, [](Root& root, String const& overlay) {
            auto const humanoidFile = File::relative_to(overlay, "test-humanoid.config");
            auto config = species_config("Reloadable", {});
            config.set("humanoidOverrides", JsonObject{});
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "reloadable.species"),
                                             std::move(config)));
            auto database = root.content().get<SpeciesDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            auto definition = (*database)->species("reloadable");
            ASSERT_TRUE(definition) << definition.error().what();
            auto const& personalities = (*definition)->personalities();
            ASSERT_EQ(personalities.size(), 1u);
            EXPECT_EQ(personalities[0].idle, "idle.1");
            HumanoidIdentity identity;
            identity.species = "reloadable";
            auto oldBase = (*definition)->humanoid_config();
            ASSERT_TRUE(oldBase) << oldBase.error().what();
            EXPECT_EQ((*database)->humanoid_config(identity), *oldBase);
            EXPECT_EQ((*database)->humanoid_config(identity, {}, JsonArray{7}), *oldBase);

            ASSERT_TRUE(File::write_file(
                String(R"({"marker":"new","personalities":[["idle.3","idle.4",[5,6],[7,8]]]})"),
                humanoidFile));
            ASSERT_TRUE(root.reload());
            auto newBase = (*definition)->humanoid_config();
            ASSERT_TRUE(newBase) << newBase.error().what();
            EXPECT_EQ(newBase->get_string("marker"), String("new"));
            EXPECT_EQ(personalities[0].idle, "idle.1");
            EXPECT_EQ((*database)->humanoid_config(identity), *newBase);
            auto merged =
                (*database)->humanoid_config(identity, {{"marker", "parameter"}, {"token", 27}});
            ASSERT_TRUE(merged) << merged.error().what();
            EXPECT_EQ(merged->get_string("marker"), String("parameter"));
            EXPECT_EQ(merged->get("token"), Json(27));
            auto expectedPersonalities = newBase->get("personalities");
            ASSERT_TRUE(expectedPersonalities) << expectedPersonalities.error().what();
            EXPECT_EQ(merged->get("personalities"), *expectedPersonalities);

            auto reloaded = root.content().get<SpeciesDatabase>();
            ASSERT_TRUE(reloaded) << reloaded.error().what();
            auto newDefinition = (*reloaded)->species("reloadable");
            ASSERT_TRUE(newDefinition) << newDefinition.error().what();
            EXPECT_NE(*newDefinition, *definition);
            ASSERT_EQ((*newDefinition)->personalities().size(), 1u);
            EXPECT_EQ((*newDefinition)->personalities()[0].idle, "idle.3");

            // Replacing the live species requires a valid personality list.
            ASSERT_TRUE(File::write_file(String("[]"), humanoidFile));
            EXPECT_FALSE(root.reload());
            EXPECT_EQ(root.content().get<SpeciesDatabase>(), *reloaded);
            EXPECT_EQ((*definition)->humanoid_config(), *newBase);
            EXPECT_EQ(personalities[0].idle, "idle.1");
        });

        // Exercise the lazy base-config parser independently of Root's preflight:
        // a stand-alone database does not register a live catalog with Root.
        with_species_assets(fixture, [](Root& root, String const& overlay) {
            auto const humanoidFile = File::relative_to(overlay, "test-humanoid.config");
            auto config = species_config("Reloadable", {});
            config.set("humanoidOverrides", JsonObject{});
            ASSERT_TRUE(write_species_config(File::relative_to(overlay, "reloadable.species"),
                                             std::move(config)));
            auto database = root.content().construct<SpeciesDatabase>();
            ASSERT_TRUE(database);
            auto definition = (*database)->species("reloadable");
            ASSERT_TRUE(definition);
            HumanoidIdentity identity;
            identity.species = "reloadable";
            ASSERT_TRUE(File::write_file(String("[]"), humanoidFile));
            ASSERT_TRUE(root.reload());
            EXPECT_EQ((*definition)->humanoid_config(), Json(JsonObject{}));
            EXPECT_EQ((*database)->humanoid_config(identity), Json(JsonObject{}));

            // An already-built object bypasses both base asset loading and parameters.
            ASSERT_TRUE(File::write_file(String("not a config"), humanoidFile));
            ASSERT_TRUE(root.reload());
            EXPECT_FALSE((*definition)->humanoid_config());
            Json saved = JsonObject{{"marker", "saved"}};
            EXPECT_EQ((*database)->humanoid_config(identity, {{"marker", "parameter"}}, saved),
                      saved);
            EXPECT_EQ((*database)->humanoid_config(identity, {}, JsonObject{}), Json(JsonObject{}));
        });
    });

}  // namespace

const GameTestRegistration EMOTE_TIMING_CONTRACT(
    "HumanoidTimingTest", "EmoteDomainAndFrameBoundaries", [](GameTest& fixture) {
        JsonArray cycles(EMOTE_SIZE, Json(2.0));
        JsonArray frames(EMOTE_SIZE, Json(4));
        frames[static_cast<std::size_t>(HumanoidEmote::Idle)] = 1;
        frames[static_cast<std::size_t>(HumanoidEmote::Blink)] = std::numeric_limits<int>::max();
        auto load = [&] {
            return Humanoid::HumanoidTiming::create(fixture.root(),
                                                    JsonObject{{"emoteCycle", cycles},
                                                               {"emoteFrames", frames}});
        };
        auto timing = load();
        ASSERT_TRUE(timing) << timing.error().what();
        auto const longest = std::numeric_limits<float>::max();
        EXPECT_EQ(timing->emote_state_seq(longest, HumanoidEmote::Idle), 1);
        EXPECT_EQ(timing->emote_state_seq(longest, HumanoidEmote::Blink),
                  std::numeric_limits<int>::max());
        EXPECT_EQ(timing->emote_state_seq(1.999f, HumanoidEmote::Blabbering), 4);
        EXPECT_EQ(timing->emote_state_seq(2.0f, HumanoidEmote::Blabbering), 1);
        EXPECT_EQ(timing->emote_state_seq(2.5f, HumanoidEmote::Blabbering), 2);
        EXPECT_EQ(timing->emote_state_seq(2.0f, HumanoidEmote::Happy), 4);
        EXPECT_EQ(timing->emote_state_seq(-2.0f, HumanoidEmote::Happy), 1);

        constexpr double NAN = std::numeric_limits<double>::quiet_NaN();
        constexpr double INFINITY = std::numeric_limits<double>::infinity();
        constexpr auto SLOT = static_cast<std::size_t>(HumanoidEmote::Sleep);
        for (double invalid : {0.0, -1.0, INFINITY, NAN, 1e300, 1e-300}) {
            cycles[SLOT] = invalid;
            auto rejected = load();
            ASSERT_FALSE(rejected);
            EXPECT_NE(std::string_view(rejected.error().what()).find("Sleep"),
                      std::string_view::npos);
        }
        cycles[SLOT] = 2.0;
        for (double invalid : {0.0, -1.0, 1.5, 2147483648.0, 4294967297.0, INFINITY, NAN}) {
            frames[SLOT] = invalid;
            auto rejected = load();
            ASSERT_FALSE(rejected);
            EXPECT_NE(std::string_view(rejected.error().what()).find("Sleep"),
                      std::string_view::npos);
        }
    });

TEST(HumanoidEmoteTest, WireAndAssetLayout) {
    struct ExpectedDescription {
        std::string_view name;
        std::string_view frame;
        bool cyclic;
    };
    constexpr ExpectedDescription EXPECTED[] =
        {{"Idle", "idle", false},     {"Blabbering", "blabber", true},
         {"Shouting", "shout", true}, {"Happy", "happy", false},
         {"Sad", "sad", true},        {"NEUTRAL", "neutral", false},
         {"Laugh", "laugh", true},    {"Annoyed", "annoyed", false},
         {"Oh", "oh", false},         {"OOOH", "oooh", false},
         {"Blink", "blink", false},   {"Wink", "wink", false},
         {"Eat", "eat", true},        {"Sleep", "sleep", true}};
    static_assert(std::size(EXPECTED) == EMOTE_SIZE);
    ASSERT_TRUE(HUMANOID_EMOTE_NAMES);
    for (std::size_t i = 0; i < EMOTE_SIZE; ++i) {
        auto emote = static_cast<HumanoidEmote>(i);
        auto name = HUMANOID_EMOTE_NAMES->get_right(emote);
        ASSERT_TRUE(name);
        EXPECT_EQ(name->get().utf8(), EXPECTED[i].name);
        EXPECT_EQ(EMOTE_DESCRIPTIONS[i].frame, EXPECTED[i].frame);
        EXPECT_EQ(Humanoid::HumanoidTiming::cyclic_emote_state(emote), EXPECTED[i].cyclic);
    }
}

const GameTestRegistration
    GENERATOR_CONTRACT("NameGeneratorTest", "RulesFilteringAndSeededMarkov", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto const overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(File::relative_to(overlay, "names")));
        auto write = [&](String const& name, String const& contents) {
            auto result = File::write_file(contents, File::relative_to(overlay, name));
            ASSERT_TRUE(result) << result.error().what();
        };
        ASSERT_NO_FATAL_FAILURE(write("preload.config", "[]"));
        ASSERT_NO_FATAL_FAILURE(write("names/profanityfilter.config", R"(["onq"])"));
        ASSERT_NO_FATAL_FAILURE(write(
            "weighted.namesource",
            R"({"name":"weighted","prefixSize":1,"endSize":2,"sourceNames":["Ax猫","Ax狐","Ax狐","鹿y虎"]})"));
        ASSERT_NO_FATAL_FAILURE(
            write("unavailable.namesource",
                  R"({"name":"unavailable","prefixSize":3,"endSize":2,"sourceNames":["猫狐"]})"));
        ASSERT_NO_FATAL_FAILURE(
            write("cycle.namesource", R"({"name":"cycle","sourceNames":["aaaa"]})"));
        ASSERT_NO_FATAL_FAILURE(
            write("markov.config",
                  R"([{"mode":"markov","source":"weighted","targetLength":[1,3]}])"));
        ASSERT_NO_FATAL_FAILURE(
            write("no-start.config",
                  R"([{"mode":"markov","source":"unavailable","targetLength":[2,3]}])"));
        ASSERT_NO_FATAL_FAILURE(
            write("cycle.config",
                  R"([{"mode":"markov","source":"cycle","targetLength":[5000,5000]}])"));
        ASSERT_NO_FATAL_FAILURE(write(
            "nested.config",
            R"([[{"mode":"serie"},"prefix ",[{"mode":"serie","titleCase":true},"mIXed-case"]],[{"mode":"invalid"}]])"));
        ASSERT_NO_FATAL_FAILURE(write("clean.config", R"([{"mode":"serie"},"xxbad-xxbady"])"));
        ASSERT_NO_FATAL_FAILURE(write("filtered.config", R"([{"mode":"serie"},"ok-ébad"])"));
        ASSERT_NO_FATAL_FAILURE(
            write("filtered-prefix.config", R"([{"mode":"serie"},"ok BADger"])"));
        ASSERT_NO_FATAL_FAILURE(write("empty.config", R"([{"mode":"serie"}])"));
        ASSERT_NO_FATAL_FAILURE(write("separators.config", R"([{"mode":"serie"}," -  - "])"));
        ASSERT_NO_FATAL_FAILURE(write("exhausted.config", R"(["bad",""])"));
        JsonArray attempts(128, Json("bad"));
        attempts.back() = "clean";
        auto retryRules = Json(attempts).repr();
        ASSERT_TRUE(retryRules) << retryRules.error().what();
        ASSERT_NO_FATAL_FAILURE(write("retry.config", *retryRules));

        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources = {overlay};
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.logDirectory = {};
        settings.logFile = {};
        settings.runtimeConfigFile = {};
        settings.includeUGC = false;
        auto root = Root::create(settings);
        ASSERT_TRUE(root) << root.error().what();
        auto generator = (*root)->content().construct<PatternedNameGenerator>();
        ASSERT_TRUE(generator) << generator.error().what();

        for (std::uint64_t seed = 0; seed < 64; ++seed) {
            RandomSource oracle(seed);
            auto target = oracle.uniform_uint(1, 3);
            ASSERT_TRUE(target);
            auto const start = oracle.uniform_uint(3);
            auto const maxSuccessor = start == 3 ? 0 : 2;
            (void)oracle.uniform_uint(maxSuccessor);
            auto const ending = oracle.uniform_uint(maxSuccessor);
            RandomSource random(seed);
            auto name = (*generator)->generate_name("/markov.config", random);
            ASSERT_TRUE(name) << name.error().what();
            EXPECT_EQ(name->utf8(), start == 3 ? "鹿y虎" : ending == 0 ? "ax猫" : "ax狐");
            EXPECT_EQ(random.next_u64(), oracle.next_u64());
        }

        bool usedGoodBranch = false;
        bool usedBadBranch = false;
        for (std::uint64_t seed = 0; seed < 16; ++seed) {
            RandomSource oracle(seed);
            auto const selected = oracle.uniform_uint(1);
            RandomSource random(seed);
            auto name = (*generator)->generate_name("/nested.config", random);
            if (selected == 0) {
                ASSERT_TRUE(name) << name.error().what();
                EXPECT_EQ(name->utf8(), "prefix Mixed-Case");
                usedGoodBranch = true;
            } else {
                EXPECT_FALSE(name);
                usedBadBranch = true;
            }
            EXPECT_EQ(random.next_u64(), oracle.next_u64());
        }
        EXPECT_TRUE(usedGoodBranch && usedBadBranch);

        auto clean = (*generator)->generate_name("/clean.config", 0);
        ASSERT_TRUE(clean) << clean.error().what();
        EXPECT_EQ(clean->utf8(), "xxbad-xxbady");
        for (auto const& rule : {String("/filtered.config"), String("/filtered-prefix.config"),
                                 String("/empty.config")}) {
            SCOPED_TRACE(rule.utf8());
            EXPECT_FALSE((*generator)->generate_name(rule, 0));
        }
        auto noStart = (*generator)->generate_name("/no-start.config", 0);
        ASSERT_FALSE(noStart);
        EXPECT_NE(std::string_view(noStart.error().what()).find("Empty container"),
                  std::string_view::npos);
        RandomSource cycleRandom(0);
        auto cycle = (*generator)->generate_name("/cycle.config", cycleRandom);
        ASSERT_FALSE(cycle);
        EXPECT_NE(std::string_view(cycle.error().what()).find("Markov walk limit"),
                  std::string_view::npos);
        RandomSource cycleOracle(0);
        for (int draw = 0; draw < 4098; ++draw)
            (void)cycleOracle.uniform_uint(0);
        EXPECT_EQ(cycleRandom.next_u64(), cycleOracle.next_u64());
        RandomSource exhaustedRandom(17);
        EXPECT_FALSE((*generator)->generate_name("/exhausted.config", exhaustedRandom));
        RandomSource exhaustedOracle(17);
        for (int draw = 0; draw < 100; ++draw)
            (void)exhaustedOracle.uniform_uint(1);
        EXPECT_EQ(exhaustedRandom.next_u64(), exhaustedOracle.next_u64());

        // Select a seed whose first clean alternative lands on the last legal attempt.
        bool foundLastAttempt = false;
        for (std::uint64_t seed = 0; seed < 10000; ++seed) {
            RandomSource oracle(seed);
            std::size_t firstClean = 0;
            while (firstClean < 100 && oracle.uniform_uint(127) != 127)
                ++firstClean;
            if (firstClean != 99)
                continue;
            RandomSource random(seed);
            auto name = (*generator)->generate_name("/retry.config", random);
            ASSERT_TRUE(name) << name.error().what();
            EXPECT_EQ(name->utf8(), "clean");
            EXPECT_EQ(random.next_u64(), oracle.next_u64());
            foundLastAttempt = true;
            break;
        }
        EXPECT_TRUE(foundLastAttempt) << "No seed selected the clean alternative on attempt 100";

        auto const emptyWordOverlay = File::relative_to(*directory, "empty-word-assets");
        ASSERT_TRUE(File::create_directories(File::relative_to(emptyWordOverlay, "names")));
        ASSERT_TRUE(
            File::write_file(String(R"([""])"),
                             File::relative_to(emptyWordOverlay, "names/profanityfilter.config")));
        settings.assetSources.push_back(emptyWordOverlay);
        settings.storageDirectory = File::relative_to(*directory, "empty-word-storage");
        auto emptyWordRoot = Root::create(std::move(settings));
        ASSERT_TRUE(emptyWordRoot) << emptyWordRoot.error().what();
        auto emptyWordGenerator = (*emptyWordRoot)->content().construct<PatternedNameGenerator>();
        ASSERT_TRUE(emptyWordGenerator) << emptyWordGenerator.error().what();
        EXPECT_FALSE((*emptyWordGenerator)->generate_name("/clean.config", 0));
        auto separators = (*emptyWordGenerator)->generate_name("/separators.config", 0);
        ASSERT_TRUE(separators) << separators.error().what();
        EXPECT_EQ(separators->utf8(), " -  - ");
    });
