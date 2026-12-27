import std;
import star.json;
import star.ordered_map;
import star.io_device;
import star.list;
import star.hash;
import star.string_view;
import star.asset_path;
import star.logging;
import star.listener;
import star.format;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.ai_database;
import star.behavior_database;
import star.damage_database;
import star.effect_source_database;
import star.emote_processor;
import star.entity_factory;
import star.particle_database;
import star.projectile_database;
import star.spawn_type_database;
import star.stagehand_database;
import star.tenant_database;
import star.terrain_database;
import star.treasure;
import star.content_runtime;
import star.task;
import star.resource_loader;
import star.resource_graph;
import star.liquids_database;
import star.asset_graph;
import star.algorithm;
import star.file;
import star.game_test;
import star.random;
import star.string;
import star.tech_database;
import star.map;
import star.biome_database;
import star.material_database;
import star.material_types;
import star.codex;
import star.codex_database;
import star.vector;
import star.object_database;
import star.image_metadata_database;
import star.dungeon_generator;
import star.set;
import star.item_database;
import star.player_factory;
import star.npc_database;
import star.name_generator;
import star.species_database;
import star.plant_database;
import star.quest_template_database;
import star.monster_database;
import star.stored_functions;
import star.status_effect_database;
import star.dance_database;
import star.versioning_database;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

const GameTestRegistration DUNGEON_PART_OFFSETS(
    "DungeonPartTest", "OutpostOffsetsMatchOrderedTileEvents", [](GameTest& fixture) {
        auto definitions = fixture.root().content().get<DungeonDefinitions>();
        ASSERT_TRUE(definitions) << definitions.error().what();
        auto definition = (*definitions)->get("outpost");
        ASSERT_TRUE(definition) << definition.error().what();
        std::size_t occupiedCount = 0;
        for (auto const& [name, part] : (*definition)->parts()) {
            SCOPED_TRACE(name.utf8());
            List<Vec2I> occupied;
            List<Vec2I> modified;
            auto visited = part->for_each_tile(
                [&](Vec2I pos, dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                    if (tile.uses_places())
                        occupied.push_back(pos);
                    if (tile.modifies_places())
                        modified.push_back(pos);
                    return false;
                });
            ASSERT_TRUE(visited) << visited.error().what();
            EXPECT_TRUE(std::ranges::equal(occupied, part->occupied_offsets()));
            EXPECT_TRUE(std::ranges::equal(modified, part->modified_offsets()));
            occupiedCount += occupied.size();
        }
        EXPECT_GT(occupiedCount, 0u);
    });

const GameTestRegistration ROOT_ALL("RootTest", "All", [](GameTest& fixture) {
    auto& root = fixture.root();

    auto expectCatalogs = [&](char const* phase) {
        SCOPED_TRACE(phase);
        auto expectCatalog = [](char const* name, auto result) {
            SCOPED_TRACE(name);
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_TRUE(*result);
        };
        ASSERT_NO_FATAL_FAILURE(expectCatalog("assets", root.assets()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("objectDatabase", root.content().get<ObjectDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("plant_database", root.content().get<PlantDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("projectileDatabase", root.content().get<ProjectileDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("monsterDatabase", root.content().get<MonsterDatabase>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("npcDatabase", root.content().get<NpcDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("player_factory", root.content().get<PlayerFactory>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("entity_factory", root.content().get<EntityFactory>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("nameGenerator", root.content().get<PatternedNameGenerator>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("itemDatabase", root.content().get<ItemDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("materialDatabase", root.content().get<MaterialDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("terrainDatabase", root.content().get<TerrainDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("biome_database", root.content().get<BiomeDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("liquids_database", root.content().get<LiquidsDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("statusEffectDatabase", root.content().get<StatusEffectDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("damageDatabase", root.content().get<DamageDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("particle_database", root.content().get<ParticleDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("effect_source_database", root.content().get<EffectSourceDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("functionDatabase", root.content().get<FunctionDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("treasureDatabase", root.content().get<TreasureDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("dungeonDefinitions", root.content().get<DungeonDefinitions>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("emote_processor", root.content().get<EmoteProcessor>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("species_database", root.content().get<SpeciesDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("image_metadata_database", root.content().get<ImageMetadataDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("versioningDatabase", root.content().get<VersioningDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("questTemplateDatabase", root.content().get<QuestTemplateDatabase>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("aiDatabase", root.content().get<AiDatabase>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("techDatabase", root.content().get<TechDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("codexDatabase", root.content().get<CodexDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("stagehand_database", root.content().get<StagehandDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("behavior_database", root.content().get<BehaviorDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("tenantDatabase", root.content().get<TenantDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("dance_database", root.content().get<DanceDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("spawn_type_database", root.content().get<SpawnTypeDatabase>()));
    };
    ASSERT_NO_FATAL_FAILURE(expectCatalogs("before reload"));

    ASSERT_TRUE(root.reload());

    ASSERT_NO_FATAL_FAILURE(expectCatalogs("after reload"));
});

const GameTestRegistration CODEX_CATALOG(
    "CodexCatalog", "EmptyDefaultsRelativeIconsAndDuplicateSource", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto path = [&](String const& name) { return File::relative_to(*directory, name); };
        ASSERT_TRUE(File::create_directories(path("books")));
        ASSERT_TRUE(File::write_file(String("[]"), path("preload.config")));
        ASSERT_TRUE(File::write_file(String("{}"), path("codex.config")));
        Logger logger;
        auto loadCatalog = [&]() -> std::expected<std::shared_ptr<CodexDatabase>, StarException> {
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {*directory});
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            return CodexDatabase::create(**assets);
        };
        auto empty = loadCatalog();
        ASSERT_TRUE(empty) << empty.error().what();
        EXPECT_TRUE((*empty)->entries().empty());

        String book(R"({"id":"sample","title":"Sample","contentPages":["one","two"]})");
        ASSERT_TRUE(File::write_file(book, path("books/first.codex")));
        auto missingDefault = loadCatalog();
        ASSERT_FALSE(missingDefault);
        EXPECT_NE(std::string_view(missingDefault.error().what()).find("/codex.config"),
                  std::string_view::npos);
        ASSERT_TRUE(
            File::write_file(String(R"({"defaultIcon":"images/book.png"})"), path("codex.config")));
        auto catalog = loadCatalog();
        ASSERT_TRUE(catalog) << catalog.error().what();
        auto held = (*catalog)->find("sample");
        ASSERT_TRUE(held);
        EXPECT_EQ(held->icon(), String("/books/images/book.png"));
        EXPECT_EQ(held->page(1), String("two"));

        ASSERT_TRUE(File::write_file(book, path("books/duplicate.codex")));
        auto duplicate = loadCatalog();
        ASSERT_FALSE(duplicate);
        auto message = std::string_view(duplicate.error().what());
        EXPECT_NE(message.find("sample"), std::string_view::npos);
        EXPECT_NE(message.find(".codex"), std::string_view::npos);
    });

const GameTestRegistration CONTENT_PUBLICATION(
    "ContentRuntime", "SnapshotsPinMatchingProvidersAndReleaseRetiredCatalogs",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        std::array<String, 2> const names{"first", "second"};
        std::array<String, 2> mods;
        for (unsigned i = 0; i < mods.size(); ++i) {
            auto const& name = names[i];
            mods[i] = File::relative_to(*directory, name);
            auto source = File::relative_to(mods[i], "source");
            ASSERT_TRUE(File::create_directory(mods[i]));
            ASSERT_TRUE(File::create_directory(source));
            ASSERT_TRUE(
                File::write_file(String("[]"), File::relative_to(source, "preload.config")));
            ASSERT_TRUE(write_isolation_assets(source, name));
            ASSERT_TRUE(File::write_file(
                String(R"({"name":")") + name +
                    R"(","states":[],"steps":[],"duration":2,"cycle":1,"cyclic":false})",
                File::relative_to(source, "pose.dance")));
        }
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories.clear();
        settings.assetSources.clear();
        auto created = Root::create(std::move(settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        ASSERT_TRUE(root.load_mods({mods[0]}, false));

        auto capture = [&] { return root.content().snapshot<TechDatabase, DanceDatabase>(); };
        auto check = [&](ResourceSnapshot<TechDatabase, DanceDatabase> const& snapshot) {
            auto const& expected = names[snapshot.generation().publication % names.size()];
            auto owner = snapshot.assets().json("/root-isolation.config:owner");
            ASSERT_TRUE(owner) << owner.error().what();
            EXPECT_EQ(*owner, Json(expected));
            auto const& tech = snapshot.get<TechDatabase>();
            EXPECT_EQ(tech.generation(), snapshot.generation());
            auto entry = tech.get().require_tech("root-isolation");
            ASSERT_TRUE(entry) << entry.error().what();
            EXPECT_EQ(*entry->get().description, expected);
            auto pose = snapshot.get<DanceDatabase>().get().get_dance(expected);
            EXPECT_TRUE(pose) << pose.error().what();
        };

        std::weak_ptr<TechDatabase const> retired;
        std::optional<ResourceHandle<TechDatabase>> retained;
        {
            auto original = root.content().capture();
            auto first = capture();
            ASSERT_TRUE(first) << first.error().what();
            check(*first);
            retained = first->get<TechDatabase>();
            retired = retained->owner();
            EXPECT_EQ(root.content().get<TechDatabase>(), retained->owner());
            ASSERT_TRUE(root.load_mods({mods[1]}));
            auto second = capture();
            ASSERT_TRUE(second) << second.error().what();
            check(*second);
            check(*first);
            EXPECT_FALSE(first->graph().same_contents(second->graph()));
            // A transferred view wins over a different ambient generation,
            // without changing the receiving thread's bindings.
            auto reader = std::async(std::launch::async, [original, &root] {
                auto current = root.content().pin();
                auto previous = original.snapshot<TechDatabase, DanceDatabase>();
                return std::pair{std::move(previous), root.content().get<TechDatabase>()};
            });
            auto [previous, current] = reader.get();
            ASSERT_TRUE(previous) << previous.error().what();
            check(*previous);
            EXPECT_EQ(previous->get<TechDatabase>().owner(), retained->owner());
            EXPECT_EQ(current, second->get<TechDatabase>().owner());
        }
        auto oldTech = retained->get().require_tech("root-isolation");
        ASSERT_TRUE(oldTech);
        EXPECT_EQ(*oldTech->get().description, "first");
        retained.reset();
        EXPECT_TRUE(retired.expired());

        for (unsigned i = 0; i != 6; ++i) {
            std::barrier start(2);
            auto reader = std::async(std::launch::async, [&] {
                start.arrive_and_wait();
                return capture();
            });
            start.arrive_and_wait();
            auto switched = root.load_mods({mods[i % 2]});
            auto view = reader.get();
            ASSERT_TRUE(switched) << switched.error().what();
            ASSERT_TRUE(view) << view.error().what();
            check(*view);
        }
    });

const GameTestRegistration
    CONTENT_GRAPH("ContentRuntime", "CycleExcludesBlockedConsumersAndInvalidKeysAreRejected",
                  [](GameTest& fixture) {
                      using K = ResourceKey;
                      auto graph = RESOURCE_DESCRIPTORS;
                      graph[resource_index(K::ParticleDatabase)].dependencies |=
                          resource_bit(K::MaterialDatabase);
                      auto cycle = plan_resources(graph);
                      EXPECT_FALSE(cycle.valid);
                      EXPECT_EQ(cycle.cycle, resource_bit(K::ParticleDatabase) |
                                                 resource_bit(K::MaterialDatabase));
                      graph = RESOURCE_DESCRIPTORS;
                      graph[resource_index(K::Assets)].dependencies |= resource_bit(K::Count);
                      EXPECT_FALSE(plan_resources(graph).valid);
                      EXPECT_FALSE(fixture.root().content().load(K::Count));
                  });

const GameTestRegistration DUNGEON_DEFERRED_RELOAD(
    "ContentRuntime", "DungeonPlansBindSelectedPartsAndRetireLayoutsOnReload",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "first");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        auto write = [&](String const& path, String const& data) {
            return File::write_file(data, File::relative_to(source, path));
        };
        ASSERT_TRUE(write("preload.config", "[]"));
        ASSERT_TRUE(write("tiles.json", R"({"tilecount":1,"tileproperties":{"0":{"dungeonid":"7"}}})"));
        ASSERT_TRUE(write("anchor.json", R"({"width":1,"height":1,"tilewidth":8,"tileheight":8,
            "tilesets":[{"source":"/tiles.json","firstgid":1}],
            "layers":[{"type":"tilelayer","name":"front","width":1,"height":1,"data":[1]}]})"));
        ASSERT_TRUE(write("trial.dungeon", R"({
            "metadata":{"name":"trial","species":"human","anchor":["near","far","near"]},
            "parts":[{"name":"near","maximumThreatLevel":2,"rules":[],"def":["tmx","anchor.json"]},
                     {"name":"far","minimumThreatLevel":3,"rules":[],"def":["tmx","absent.json"]}]})"));
        ASSERT_TRUE(write("other.dungeon", R"({
            "metadata":{"name":"other","species":"human","anchor":["only"]},
            "parts":[{"name":"only","rules":[],"def":["tmx","anchor.json"]}]})"));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto catalog = root.content().get<DungeonDefinitions>();
        ASSERT_TRUE(catalog);
        std::array<String, 4> names{"other", "trial", "trial", "unused"};
        ASSERT_TRUE((*catalog)->prefetch(names));
        ASSERT_TRUE((*catalog)->get_metadata("trial"));
        auto near = DungeonGenerator::create(root, "trial", 42, 2, {});
        ASSERT_TRUE(near);
        auto chosen = near->pick_anchor();
        ASSERT_TRUE(chosen && *chosen);
        EXPECT_EQ((*chosen)->get().name(), "near");
        EXPECT_EQ((*chosen)->get().modified_offsets().size(), 1u);
        auto far = DungeonGenerator::create(root, "trial", 42, 3, {});
        ASSERT_TRUE(far);
        EXPECT_FALSE(far->pick_anchor());
        EXPECT_FALSE(near->definition());
        auto retained = DungeonGenerator::create(root, "other", 42, 1, {});
        ASSERT_TRUE(retained);
        ASSERT_TRUE(write("tiles.json", R"({"tilecount":1,"tileproperties":{"0":{}}})"));
        ASSERT_TRUE(root.reload_changed({"/tiles.json"}));
        auto current = DungeonGenerator::create(root, "other", 42, 1, {});
        ASSERT_TRUE(current);
        auto after = current->pick_anchor();
        ASSERT_TRUE(after && *after);
        EXPECT_TRUE((*after)->get().modified_offsets().empty());
        // First demand from an older generator must still use the old tileset.
        auto before = retained->pick_anchor();
        ASSERT_TRUE(before && *before);
        EXPECT_EQ((*before)->get().modified_offsets().size(), 1u);
        ASSERT_TRUE(write("absent.json", R"({"width":2,"height":1,"tilewidth":8,"tileheight":8,
            "tilesets":[],"layers":[]})"));
        ASSERT_TRUE(root.reload_changed({}));
        auto repaired = DungeonGenerator::create(root, "trial", 42, 3, {});
        ASSERT_TRUE(repaired);
        auto selected = repaired->pick_anchor();
        ASSERT_TRUE(selected && *selected);
        EXPECT_EQ((*selected)->get().name(), "far");
        EXPECT_EQ((*selected)->get().size(), Vec2U(2, 1));
        ASSERT_TRUE(repaired->definition());
    });

const GameTestRegistration CONTENT_PATCH_DELTA(
    "ContentRuntime", "SelectiveReloadTracksWarmPatchesScansMissesAndOverrides",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "first");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        auto overlay = File::relative_to(*directory, "overlay");
        ASSERT_TRUE(File::create_directory(overlay));
        settings->assetDirectories.clear();
        settings->assetSources = {source, overlay};
        auto write = [&](String const& path, String const& data) {
            return File::write_file(data, File::relative_to(source, path));
        };
        ASSERT_TRUE(write("preload.config", "[]"));
        ASSERT_TRUE(write("suffix.json", R"({"label":"A"})"));
        auto patch = File::relative_to(overlay, "root-isolation.tech.patch.lua");
        ASSERT_TRUE(File::write_file(String(R"(
            function patch(data)
                local label = assets.json("/suffix.json").label
                if assets.exists("/special.flag") then label = label .. "!" end
                data.description = data.description .. label .. #assets.scan("/levels/", ".entry")
                return data
            end
        )"),
                                     patch));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto cached = (*assets)->json("/root-isolation.tech:description");
        ASSERT_TRUE(cached) << cached.error().what();
        EXPECT_EQ(*cached, Json("firstA0"));
        auto capture = [&] { return root.content().snapshot<TechDatabase, DanceDatabase>(); };
        auto check = [](auto const& snapshot, String const& text) {
            auto entry = snapshot.template get<TechDatabase>().get().require_tech("root-isolation");
            ASSERT_TRUE(entry) << entry.error().what();
            EXPECT_EQ(*entry->get().description, text);
        };
        auto before = capture();
        ASSERT_TRUE(before) << before.error().what();
        auto dance = before->get<DanceDatabase>().owner();
        auto tech = before->get<TechDatabase>().owner();
        ASSERT_TRUE(write("outside.entry", "{}"));
        ASSERT_TRUE(root.reload_changed({}));
        EXPECT_EQ(root.content().get<TechDatabase>(), tech);
        ASSERT_TRUE(write("suffix.json", R"({"label":"B"})"));
        ASSERT_TRUE(root.reload_changed({"/SUFFIX.json:label"}));
        auto updated = capture();
        ASSERT_TRUE(updated) << updated.error().what();
        check(*updated, "firstB0");
        check(*before, "firstA0");
        EXPECT_NE(updated->get<TechDatabase>().owner(), tech);
        EXPECT_NE(updated->graph().owner(), before->graph().owner());
        ASSERT_TRUE(write("special.flag", "1"));
        ASSERT_TRUE(root.reload_changed({}));
        auto flagged = capture();
        ASSERT_TRUE(flagged);
        check(*flagged, "firstB!0");
        ASSERT_TRUE(File::create_directory(File::relative_to(source, "levels")));
        ASSERT_TRUE(write("levels/one.entry", "{}"));
        ASSERT_TRUE(root.reload_changed({}));
        auto added = capture();
        ASSERT_TRUE(added);
        check(*added, "firstB!1");
        auto overridePath = File::relative_to(overlay, "suffix.json");
        ASSERT_TRUE(File::write_file(String(R"({"label":"C"})"), overridePath));
        ASSERT_TRUE(root.reload_changed({}));
        auto overridden = capture();
        ASSERT_TRUE(overridden);
        check(*overridden, "firstC!1");
        ASSERT_TRUE(File::remove(overridePath));
        ASSERT_TRUE(File::remove(File::relative_to(source, "levels/one.entry")));
        ASSERT_TRUE(root.reload_changed({}));
        auto removed = capture();
        ASSERT_TRUE(removed);
        check(*removed, "firstB!0");
        ASSERT_TRUE(
            File::write_file(String("function patch(data) data.description='new' return data end"),
                             patch));
        ASSERT_TRUE(root.reload_changed({"/root-isolation.tech.patch.lua"}));
        auto amended = capture();
        ASSERT_TRUE(amended);
        check(*amended, "new");
        // A replacement must remove obsolete reverse edges, not only append new reads.
        ASSERT_TRUE(write("suffix.json", R"({"label":"D"})"));
        ASSERT_TRUE(root.reload_changed({"/suffix.json"}));
        EXPECT_EQ(root.content().get<TechDatabase>(), amended->get<TechDatabase>().owner());
        ASSERT_TRUE(File::remove(patch));
        ASSERT_TRUE(root.reload_changed({}));
        auto plain = capture();
        ASSERT_TRUE(plain);
        check(*plain, "first");
        EXPECT_EQ(root.content().get<DanceDatabase>(), dance);
        auto publication = root.assets_generation();
        EXPECT_FALSE(root.reload_changed({"not-a-virtual-path"}));
        EXPECT_EQ(root.assets_generation(), publication);
        EXPECT_EQ(root.content().get<TechDatabase>(), plain->get<TechDatabase>().owner());
        ASSERT_TRUE(root.reload());
        auto replaced = root.content().get<DanceDatabase>();
        ASSERT_TRUE(replaced);
        EXPECT_NE(*replaced, dance);
    });

const GameTestRegistration CONTENT_MATERIAL_DELTA(
    "ContentRuntime", "MaterialEditsPropagateToLiquidsWithoutRetiringOtherCatalogs",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "unchanged");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        auto write = [&](String const& path, String const& data) {
            return File::write_file(data, File::relative_to(source, path));
        };
        ASSERT_TRUE(File::create_directory(File::relative_to(source, "tiles")));
        ASSERT_TRUE(write("preload.config", "[]"));
        ASSERT_TRUE(write("metamaterials.config", "[]"));
        ASSERT_TRUE(write("client.config", R"({"defaultFootstepSound":"/fixture.ogg"})"));
        ASSERT_TRUE(
            write("tiles/defaultDamage.config", R"({"damageFactors":{},"damageRecovery":0})"));
        ASSERT_TRUE(write("fixture.material",
                          R"({"materialId":1,"materialName":"before","category":"fixture"})"));
        ASSERT_TRUE(write("liquids.config", R"({"backgroundDrain":12,"liquidEngineParameters":{
            "lateralMoveFactor":1,"spreadOverfillUpFactor":2,"spreadOverfillLateralFactor":3,
            "spreadOverfillDownFactor":4,"pressureEqualizeFactor":5,"pressureMoveFactor":6,
            "maximumPressureLevelImbalance":7,"minimumLivenPressureChange":8,
            "minimumLivenLevelChange":9,"minimumLiquidLevel":10,"interactTransformationLevel":11}})"));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto capture = [&] {
            return root.content().snapshot<LiquidsDatabase, MaterialDatabase, TechDatabase>();
        };
        auto before = capture();
        ASSERT_TRUE(before) << before.error().what();
        auto config = root.configuration();
        ASSERT_TRUE(config);
        ASSERT_TRUE(write("fixture.material",
                          R"({"materialId":1,"materialName":"after","category":"fixture"})"));
        ASSERT_TRUE(root.reload_changed({"/fixture.material"}));
        std::barrier start(3);
        auto read = [&] {
            start.arrive_and_wait();
            return capture();
        };
        auto a = std::async(std::launch::async, read);
        auto b = std::async(std::launch::async, read);
        auto after = read();
        ASSERT_TRUE(after) << after.error().what();
        for (auto& reader : {std::ref(a), std::ref(b)}) {
            auto view = reader.get().get();
            ASSERT_TRUE(view);
            EXPECT_EQ(view->get<LiquidsDatabase>().owner(), after->get<LiquidsDatabase>().owner());
            EXPECT_EQ(view->get<MaterialDatabase>().owner(),
                      after->get<MaterialDatabase>().owner());
        }
        EXPECT_TRUE(before->get<MaterialDatabase>().get().is_material_name("before"));
        EXPECT_TRUE(after->get<MaterialDatabase>().get().is_material_name("after"));
        EXPECT_NE(before->get<LiquidsDatabase>().owner(), after->get<LiquidsDatabase>().owner());
        EXPECT_EQ(before->get<TechDatabase>().owner(), after->get<TechDatabase>().owner());
        EXPECT_EQ(root.configuration(), *config);
    });

const GameTestRegistration CONTENT_ROLLBACK(
    "ContentRuntime", "RejectedCandidateKeepsFrozenBytesCatalogAndNotifications",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created);
        auto& root = **created;
        auto before = root.content().snapshot<TechDatabase>();
        ASSERT_TRUE(before);
        auto listener = std::make_shared<TrackerListener>();
        auto subscription = root.subscribe_reload(listener);
        ASSERT_TRUE(write_isolation_assets(source, "broken"));
        ASSERT_TRUE(
            File::write_file(String("{}"), File::relative_to(source, "root-isolation.tech")));
        TaskFuture failed(root.reload_async(StringList{}));
        auto result = failed.get();
        ASSERT_FALSE(result);
        auto progress = root.content().reload_progress();
        EXPECT_EQ(progress.phase, ReloadPhase::Failed);
        ASSERT_TRUE(progress.failure);
        ASSERT_TRUE(progress.report);
        EXPECT_EQ((*progress.report)[ResourceKey::TechDatabase].status, ResourceLoadStatus::Failed);
        EXPECT_FALSE(listener->consume());
        EXPECT_EQ(root.assets_generation(), before->generation().publication);
        EXPECT_EQ(root.content().get<TechDatabase>(), before->get<TechDatabase>().owner());
        EXPECT_EQ(before->assets().json("/root-isolation.config:owner"), Json("before"));
        EXPECT_FALSE(root.hot_reload());
        EXPECT_FALSE(root.reload());
        EXPECT_FALSE(listener->consume());
        ASSERT_TRUE(write_isolation_assets(source, "after"));
        auto retained = root.content().capture();
        {
            auto pin = root.content().pin();
            ASSERT_TRUE(root.reload_changed({}));
            EXPECT_TRUE(listener->consume());
            EXPECT_EQ(root.assets_generation(), retained.publication());
        }
        EXPECT_GT(root.assets_generation(), progress.candidate);
        auto old =
            std::async(std::launch::async, [retained] { return retained.get<TechDatabase>(); });
        EXPECT_EQ(old.get(), before->get<TechDatabase>().owner());
        auto now = root.content().get<TechDatabase>();
        ASSERT_TRUE(now);
        auto tech = (*now)->require_tech("root-isolation");
        ASSERT_TRUE(tech);
        EXPECT_EQ(*tech->get().description, "after");
    });

const GameTestRegistration CONTENT_ASYNC(
    "ContentRuntime", "SupersededRequestsMergeCancelAndDrainWithoutLatePublication",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created);
        auto& root = **created;
        ASSERT_TRUE(root.content().get<TechDatabase>());
        auto cold = root.reload_async();
        std::binary_semaphore entered(0), release(0);
        std::atomic<bool> block = true;
        auto gate = std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
            if (!root.content().validating())
                return std::unexpected(StarException("Validator observed live content"));
            if (block.exchange(false)) {
                entered.release();
                release.acquire();
            }
            return {};
        });
        auto validator = root.subscribe_validation(gate);
        unsigned notifications = 0;
        auto listener =
            std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
                ++notifications;
                return {};
            });
        auto subscription = root.subscribe_reload(listener);
        TaskFuture first(root.reload_async(StringList{"/root-isolation.tech"}));
        ASSERT_TRUE(entered.try_acquire_for(std::chrono::seconds(5)));
        auto progress = root.content().reload_progress();
        EXPECT_EQ(progress.phase, ReloadPhase::Validating);
        EXPECT_EQ(progress.completed, resource_bit(ResourceKey::TechDatabase));
        TaskFuture second(root.reload_async(StringList{"/root-isolation.config"}));
        release.release();
        auto a = first.get();
        auto b = second.get();
        ASSERT_TRUE(a);
        ASSERT_TRUE(b);
        EXPECT_EQ(a->get().publication, b->get().publication);
        EXPECT_GT(a->get().publication, progress.candidate);
        EXPECT_EQ(a->get().rebuilt, resource_bit(ResourceKey::TechDatabase));
        ASSERT_TRUE(a->get().analysis);
        EXPECT_EQ(a->get().analysis->direct, resource_bit(ResourceKey::TechDatabase));
        EXPECT_EQ(a->get().analysis->changedPaths, 2u);
        EXPECT_EQ(a->get().analysis->affected & a->get().rebuilt, a->get().rebuilt);
        EXPECT_EQ(notifications, 1u);
        block = true;
        TaskFuture cancelled(root.reload_async());
        ASSERT_TRUE(entered.try_acquire_for(std::chrono::seconds(5)));
        root.content().cancel_reload();
        release.release();
        EXPECT_FALSE(cancelled.get());
        validator.disconnect();
        subscription.disconnect();
        created->reset();
        EXPECT_EQ(notifications, 1u);
        TaskFuture orphan(std::move(cold));
        EXPECT_FALSE(orphan.get());
    });

const GameTestRegistration CONTENT_LAZY_RETRY(
    "ContentRuntime", "LazyFailureRetriesOnNewGenerationAndOldSourcesStayFrozen",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        ASSERT_TRUE(
            File::write_file(String("{}"), File::relative_to(source, "root-isolation.tech")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto before = root.content().snapshot();
        ASSERT_TRUE(before) << before.error().what();
        EXPECT_FALSE(root.content().snapshot<TechDatabase>());
        ASSERT_TRUE(write_isolation_assets(source, "fixed"));
        ASSERT_TRUE(root.hot_reload());
        auto fixed = root.content().snapshot<TechDatabase>();
        ASSERT_TRUE(fixed) << fixed.error().what();
        EXPECT_NE(before->graph().owner(), fixed->graph().owner());
        EXPECT_LT(before->generation().publication, fixed->generation().publication);
        EXPECT_EQ(before->generation().reloadEpoch, fixed->generation().reloadEpoch);
        EXPECT_FALSE(before->graph().same_contents(fixed->graph()));
        auto tech = fixed->get<TechDatabase>().get().require_tech("root-isolation");
        ASSERT_TRUE(tech);
        EXPECT_EQ(*tech->get().description, "fixed");
        auto binding = before->bind();
        EXPECT_FALSE(root.content().get<TechDatabase>());
        EXPECT_EQ(root.assets_generation(), before->generation().publication);
    });

const GameTestRegistration CONTENT_RELOAD_CONFIGURATION_CONFLICT(
    "ContentRuntime", "ConfigurationRevisionConflictRejectsReloadAndKeepsPublishedGeneration",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto before = root.content().snapshot<TechDatabase>();
        ASSERT_TRUE(before) << before.error().what();

        std::atomic<bool> conflict{true};
        auto gate = std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
            if (!conflict.exchange(false))
                return {};
            // A different thread binds the published generation, then advances
            // its configuration revision while validation is preparing the candidate.
            auto mutated =
                std::async(std::launch::async, [&]() -> std::expected<void, StarException> {
                    auto config = root.configuration();
                    if (!config)
                        return std::unexpected(std::move(config.error()));
                    return (*config)->set("reloadConflictProbe", 1);
                });
            return mutated.get();
        });
        auto validator = root.subscribe_validation(gate);
        ASSERT_TRUE(write_isolation_assets(source, "after"));
        TaskFuture requested(root.reload_async(StringList{}));
        auto failed = requested.get();
        ASSERT_FALSE(failed);
        EXPECT_NE(std::string_view(failed.error().what())
                      .find("Configuration changed during content reload"),
                  std::string_view::npos);
        auto progress = root.content().reload_progress();
        EXPECT_EQ(progress.phase, ReloadPhase::Failed);
        EXPECT_EQ(root.content().get<TechDatabase>(), before->get<TechDatabase>().owner());
        EXPECT_EQ(root.assets_generation(), before->generation().publication);
        auto mutation = root.configuration();
        ASSERT_TRUE(mutation) << mutation.error().what();
        EXPECT_EQ((*mutation)->get("reloadConflictProbe"), Json(1));

        // The independent configuration change stays committed; a later reload
        // with a stable revision publishes the mod changes.
        ASSERT_TRUE(root.reload_changed({}));
        auto after = root.content().get<TechDatabase>();
        ASSERT_TRUE(after);
        auto tech = (*after)->require_tech("root-isolation");
        ASSERT_TRUE(tech);
        EXPECT_EQ(*tech->get().description, "after");
        EXPECT_NE(root.content().get<TechDatabase>(), before->get<TechDatabase>().owner());
        validator.disconnect();
    });

const GameTestRegistration STORED_FUNCTION_DUPLICATE(
    "StoredFunctionCatalog", "DuplicateWinsBeforeDescriptorParsing", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create duplicate fixture directory"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove duplicate fixture directory");
        });
        auto path = [&](String const& name) { return File::relative_to(*directory, name); };
        if (!fixture.check(bool(File::write_file(String("[]"), path("preload.config"))),
                           "write empty preload list"))
            return;
        if (!fixture.check(bool(File::write_file(String(
                                                     R"({"name":"stored-function-test-provider"})"),
                                                 path("_metadata"))),
                           "write duplicate fixture provider metadata"))
            return;
        String const valid(R"({"sample":["Linear","Clamp",[0,4],[1,8]]})");
        if (!fixture.check(bool(File::write_file(valid, path("a.functions"))),
                           "write first candidate catalog file"))
            return;
        if (!fixture.check(bool(File::write_file(valid, path("b.functions"))),
                           "write second candidate catalog file"))
            return;

        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto loadAssets = [&] {
            return Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                  settings, {*directory});
        };
        auto assets = loadAssets();
        if (!fixture.check(bool(assets),
                           assets ? "load duplicate fixture assets" : assets.error().what()))
            return;
        auto files = (*assets)->scan_extension("functions");
        if (!fixture.check(bool(files),
                           files ? "scan duplicate fixture assets" : files.error().what()))
            return;
        if (!fixture.check(files->get().size() == 2,
                           "extension index contains both candidate catalog files"))
            return;
        // The catalog traverses the extension index, not sorted filenames.
        String const second = std::next(files->get().begin())->string();
        auto secondFile = path(File::base_name(second));
        if (!fixture.check(bool(File::write_file(String(R"({"sample":["Linear","Clamp",[0]]})"),
                                                 secondFile)),
                           "make the second declaration malformed"))
            return;

        auto duplicate = FunctionDatabase::create(**assets);
        if (!fixture.check(!duplicate, "duplicate name must reject catalog creation"))
            return;
        auto const& duplicateSummary = *duplicate.error().diagnostic_summary();
        auto duplicateText = std::string_view(duplicate.error().what());
        fixture.check(duplicateSummary.asset == second.utf8(),
                      "duplicate identifies the second declaration's asset");
        fixture.check(duplicateSummary.assetProvider.contains("stored-function-test-provider"),
                      "duplicate identifies its provider");
        fixture.check(duplicateText.contains("'sample' defined twice"), duplicateText);
        fixture.check(!duplicateText.contains("Each point must be a list of size 2"),
                      "duplicate is detected before parsing its descriptor");

        assets->reset();
        if (!fixture.check(bool(File::write_file(String(R"({"invalid":["Linear","Clamp",[0]]})"),
                                                 secondFile)),
                           "write the same malformed descriptor under a unique name"))
            return;
        assets = loadAssets();
        if (!fixture.check(bool(assets), assets ? "reload descriptor error fixture assets"
                                                : assets.error().what()))
            return;
        auto invalid = FunctionDatabase::create(**assets);
        if (!fixture.check(!invalid, "a malformed descriptor must reject catalog creation"))
            return;
        auto const& invalidSummary = *invalid.error().diagnostic_summary();
        auto invalidText = std::string_view(invalid.error().what());
        fixture.check(invalidSummary.asset == second.utf8(),
                      "descriptor error identifies the defining asset");
        fixture.check(invalidSummary.assetProvider.contains("stored-function-test-provider"),
                      "descriptor error identifies its provider");
        fixture.check(invalidText.contains("'invalid'"), invalidText);
        fixture.check(invalidText.contains("Each point must be a list of size 2"),
                      "descriptor error preserves the parser's cause");
    });

const GameTestRegistration STORED_FUNCTION_GENERATIONS(
    "StoredFunctionCatalog", "NamespacesAndOwnedLookupsSurviveReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create generation fixture directory"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)),
                          "remove generation fixture directory");
        });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "stored-function-generations");
        if (!fixture.check(bool(settings), settings ? "prepare generation fixture settings"
                                                    : settings.error().what()))
            return;
        auto path = [&](String const& name) {
            return File::relative_to(*directory, "assets/" + name);
        };
        auto curveFile = path("registry.functions");
        auto gridFile = path("registry.2functions");
        auto configFile = path("registry.configfunctions");
        if (!fixture.check(
                bool(File::write_file(
                    String(R"({"stored-function-registry-shared":["Linear","Clamp",[0,4],[1,8]]})"),
                    curveFile)),
                "write first-generation curve"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":["Linear","Clamp",[[null,0,2],[0,[10,14]],[2,[16,20]]]]})"),
                    gridFile)),
                "write first-generation grid"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":[[1,{"generation":"first"}],[2,false],[3,true]]})"),
                    configFile)),
                "write first-generation config table"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-ores":[[1,[["copperore",1]]],[2,[["ironore",1]]],[3,[["goldore",1]]]]})"),
                    path("registry-ores.configfunctions"))),
                "write named biome ore bins"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"name":"stored-function-registry-biome","ores":"stored-function-registry-ores"})"),
                    path("registry.biome"))),
                "write biome using the named ore table"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), root ? "create isolated root" : root.error().what()))
            return;
        auto first = (*root)->content().get<FunctionDatabase>();
        if (!fixture.check(bool(first),
                           first ? "load first function catalog generation" : first.error().what()))
            return;

        auto biomes = (*root)->content().get<BiomeDatabase>();
        if (!fixture.check(bool(biomes), biomes ? "load the biome catalog" : biomes.error().what()))
            return;
        auto ores = (*biomes)->biome_ores("stored-function-registry-biome", 2.9f);
        fixture.check(ores == StringList{"copperore"},
                      ores ? "biome threat 2.9 selects the bin before truncated key 2"
                           : ores.error().what());
        ores = (*biomes)->biome_ores("stored-function-registry-biome", 3.0f);
        fixture.check(ores == StringList{"ironore"},
                      ores ? "biome threat 3 selects the strict predecessor bin"
                           : ores.error().what());

        String const name = "stored-function-registry-shared";
        Json const firstConfig = JsonObject{{"generation", "first"}};
        Json const secondConfig = JsonObject{{"generation", "second"}};
        for (auto const& names : {(*first)->named_functions(), (*first)->named_functions_2d(),
                                  (*first)->named_config_functions()})
            fixture.check(std::ranges::count(names, name) == 1,
                          "each namespace contains the shared name exactly once");
        fixture.check((*first)->evaluate(name, 0.5) == 6.0,
                      "first-generation direct curve evaluation");
        fixture.check((*first)->evaluate_2d(name, 1.0, 1.0) == 15.0,
                      "first-generation direct grid evaluation");
        fixture.check(!(*first)->evaluate("stored-function-registry-missing", 0.5),
                      "missing curve name reports an error");
        fixture.check(!(*first)->evaluate_2d("stored-function-registry-missing", 1.0, 1.0),
                      "missing grid name reports an error");
        auto curve = (*first)->named_function(name);
        auto grid = (*first)->function_2d(Json(name));
        auto config = (*first)->config_function(Json(name));
        if (!fixture.check(bool(curve), curve ? "hold the named curve" : curve.error().what()))
            return;
        if (!fixture.check(bool(grid), grid ? "hold the named grid" : grid.error().what()))
            return;
        if (!fixture.check(bool(config),
                           config ? "hold the named config table" : config.error().what()))
            return;
        fixture.check((*first)->function(Json(name)) == *curve,
                      "JSON string and direct name resolve the same curve");
        auto inlineCurve =
            (*first)->function(JsonArray{"Linear", "Clamp", JsonArray{0, 3}, JsonArray{1, 7}});
        auto inlineGrid = (*first)->function_2d(
            JsonArray{"Linear", "Clamp",
                      JsonArray{JsonArray{Json(), 0, 2}, JsonArray{0, JsonArray{8, 12}},
                                JsonArray{2, JsonArray{14, 18}}}});
        auto inlineConfig = (*first)->config_function(JsonArray{JsonArray{1, firstConfig}});
        if (!fixture.check(bool(inlineCurve),
                           inlineCurve ? "build inline curve" : inlineCurve.error().what()))
            return;
        if (!fixture.check(bool(inlineGrid),
                           inlineGrid ? "build inline grid" : inlineGrid.error().what()))
            return;
        if (!fixture.check(bool(inlineConfig), inlineConfig ? "build inline config table"
                                                            : inlineConfig.error().what()))
            return;

        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":["Linear","Clamp",[0,8],[1,12]]})"),
                    curveFile)),
                "write second-generation curve"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":["Linear","Clamp",[[null,0,2],[0,[20,24]],[2,[26,30]]]]})"),
                    gridFile)),
                "write second-generation grid"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":[[1,{"generation":"second"}],[2,false],[3,true]]})"),
                    configFile)),
                "write second-generation config table"))
            return;
        auto reloaded = (*root)->reload();
        if (!fixture.check(bool(reloaded),
                           reloaded ? "reload isolated root" : reloaded.error().what()))
            return;
        auto second = (*root)->content().get<FunctionDatabase>();
        if (!fixture.check(bool(second), second ? "load second function catalog generation"
                                                : second.error().what()))
            return;
        fixture.check(*first != *second, "reload publishes a new catalog generation");
        fixture.check((*first)->evaluate(name, 0.5) == 6.0, "retired catalog retains its curve");
        fixture.check((*first)->evaluate_2d(name, 1.0, 1.0) == 15.0,
                      "retired catalog retains its grid");
        fixture.check((*second)->evaluate(name, 0.5) == 10.0,
                      "reloaded catalog evaluates the new curve");
        fixture.check((*second)->evaluate_2d(name, 1.0, 1.0) == 25.0,
                      "reloaded catalog evaluates the new grid");
        auto reloadedConfig = (*second)->config_function(Json(name));
        if (!fixture.check(bool(reloadedConfig), reloadedConfig ? "get the reloaded config table"
                                                                : reloadedConfig.error().what()))
            return;
        fixture.check((*reloadedConfig)->get(2.9) == secondConfig,
                      "reloaded config table selects its first bin");

        first->reset();
        fixture.check((*curve)->evaluate(0.5) == 6.0,
                      "named curve survives retirement of its catalog");
        fixture.check((*grid)->evaluate(1.0, 1.0) == 15.0,
                      "named grid survives retirement of its catalog");
        fixture.check((*config)->get(2.9) == firstConfig,
                      "named config table survives retirement of its catalog");
        fixture.check((*inlineCurve)->evaluate(0.5) == 5.0,
                      "inline curve owns its descriptor data");
        fixture.check((*inlineGrid)->evaluate(1.0, 1.0) == 13.0,
                      "inline grid owns its descriptor data");
        fixture.check((*inlineConfig)->get(2.9) == firstConfig,
                      "inline config table owns its descriptor data");
    });

}  // namespace
