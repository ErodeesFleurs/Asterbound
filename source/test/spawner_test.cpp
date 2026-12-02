import std;
import star.algorithm;
import star.assets;
import star.casting;
import star.collision_block;
import star.entity;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.liquid_types;
import star.list;
import star.monster;
import star.monster_database;
import star.object;
import star.object_database;
import star.random;
import star.rect;
import star.root;
import star.spawn_type_database;
import star.spawner;
import star.static_random;
import star.string;
import star.vector;
import star.weighted_pool;
import star.world_geometry;
import star.world_server;

using namespace Star;

namespace {

RectF const cell_request(32, 48, 40, 56);
RectF const standing_bounds(-0.25f, -0.25f, 0.25f, 0.25f);
constexpr std::array<Vec2F, 9> placement_grid{
    {{32, 48}, {32, 52}, {32, 56}, {36, 48}, {36, 52}, {36, 56}, {40, 48}, {40, 52}, {40, 56}}};
constexpr std::uint64_t random_seed = 0x5a47cd188eull;
constexpr std::uint64_t world_seed = 417;
constexpr std::uint64_t seed_mix = 47;
constexpr float threat = 3.0f;

Json monster_parameters() {
    return JsonObject{{"scripts", JsonArray{}},
                      {"scale", 1},
                      {"movementSettings",
                       JsonObject{{"standingPoly",
                                   JsonArray{JsonArray{-0.25, -0.25}, JsonArray{0.25, -0.25},
                                             JsonArray{0.25, 0.25}, JsonArray{-0.25, 0.25}}}}}};
}

std::expected<Json, StarException> spawning_config() {
    return Json::parse(R"({
    "defaultActive": true, "debug": false, "spawnGroups": {},
    "spawnCellSize": 8, "spawnCellLifetime": 1, "windowActivationBorder": 0,
    "spawnCellMinimumEmptyTiles": 1, "spawnCellMinimumLiquidTiles": 0,
    "spawnCellMinimumNearSurfaceTiles": 0, "spawnCellMinimumNearCeilingTiles": 0,
    "spawnCellMinimumAirTiles": 0, "spawnCellMinimumExposedTiles": 1,
    "spawnCellNearSurfaceDistance": 2, "spawnCellNearCeilingDistance": 2,
    "minimumDayLevel": 0.5, "minimumLiquidLevel": 0.5,
    "spawnCheckResolution": 4, "spawnSurfaceCheckDistance": 2, "spawnCeilingCheckDistance": 2,
    "spawnProhibitedCheckPadding": 1
  })");
}

std::expected<std::unique_ptr<Root>, StarException>
test_root(GameTest& test, String const& directory, Json const& config) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto result = File::create_directories(overlay); !result)
        return std::unexpected(std::move(result.error()));
    auto write = [&](String const& name, Json const& value) -> std::expected<void, StarException> {
        auto text = value.print_json();
        if (!text)
            return std::unexpected(std::move(text.error()));
        return File::write_file(*text, File::relative_to(overlay, name));
    };
    if (auto result = write("spawning.config", config); !result)
        return std::unexpected(std::move(result.error()));
    auto parameters = monster_parameters();
    auto spawn_type = [&](String name, Json monster, JsonArray areas, int size,
                          JsonArray day = {0.25, 1.25}) -> Json {
        return JsonObject{{"name", std::move(name)},
                          {"monsterType", std::move(monster)},
                          {"monsterParameters", parameters},
                          {"spawnChance", 1},
                          {"groupSize", JsonArray{size, size}},
                          {"seedMix", seed_mix},
                          {"dayLevelAdjustment", std::move(day)},
                          {"spawnParameters", JsonObject{{"areas", std::move(areas)},
                                                         {"time", "all"},
                                                         {"region", "all"}}}};
    };
    if (auto result =
            write("spawner-native-regression.spawntypes",
                  JsonArray{spawn_type("spawner-test-liquid", "poptop", {"liquid"}, 1),
                            spawn_type("spawner-test-solid", "poptop", {"solid"}, 1),
                            spawn_type("spawner-test-ceiling", "poptop", {"surface", "ceiling"}, 1),
                            spawn_type("spawner-test-group", "poptop", {"air"}, 3),
                            spawn_type("spawner-test-zero", "poptop", {"air"}, 0),
                            spawn_type("spawner-test-weighted",
                                       JsonArray{JsonArray{1, "poptop"},
                                                 JsonArray{1, "adultpoptop"}},
                                       {"air"}, 1, {2, 3})});
        !result)
        return std::unexpected(std::move(result.error()));
    auto settings = test.rootSettings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    return Root::create(std::move(settings));
}

template <typename T>
bool check_result(GameTest& test, std::expected<T, StarException> const& result,
                  std::string_view step) {
    return test.check(bool(result),
                      result ? step : Star::format("{}: {}", step, result.error().what()));
}

struct SpawnObservation {
    String type;
    Vec2F position;
    float level;

    bool operator==(SpawnObservation const&) const = default;
};

class NativeSpawnerFacade : public SpawnerFacade {
public:
    enum class Terrain { Air, Water, Solid, Ceiling };
    explicit NativeSpawnerFacade(WorldServer& world) : world(world) {}

    void set_type(String name) {
        set_profile(SpawnProfile(StringSet{std::move(name)}, JsonObject{}));
    }
    void set_profile(SpawnProfile profile) {
        m_profile = std::make_shared<SpawnProfile const>(std::move(profile));
    }

    WorldGeometry geometry() const override {
        return world.geometry();
    }
    List<RectF> client_windows() const override {
        return {};
    }
    std::expected<bool, StarException> signal_region(RectF const&) const override {
        ++signals;
        return true;
    }

    std::expected<CollisionKind, StarException> collision(Vec2I const& position) const override {
        if (terrain == Terrain::Solid || (terrain == Terrain::Ceiling && position[1] == 54))
            return CollisionKind::Block;
        // Supply surface-classified tiles in a column between two placement-grid columns.
        if (terrain == Terrain::Ceiling && position == Vec2I(33, 47))
            return CollisionKind::Platform;
        return CollisionKind::None;
    }

    std::expected<bool, StarException> is_free_space(RectF const& area) const override {
        if (terrain == Terrain::Solid)
            return false;
        return terrain != Terrain::Ceiling || area.y_max() <= 54 || area.y_min() >= 55;
    }

    std::expected<bool, StarException> is_background_empty(Vec2I const&) const override {
        return true;
    }
    LiquidLevel liquid_level(Vec2I const&) const override {
        return terrain == Terrain::Water ? LiquidLevel{1, 1.0f} : LiquidLevel{};
    }

    std::expected<bool, StarException> spawning_prohibited(RectF const& area) const override {
        return std::ranges::any_of(dungeon_tiles, [&](Vec2I tile) {
            return RectF::with_size(Vec2F(tile), {1, 1}).intersects(area, false);
        });
    }

    std::uint64_t spawn_seed() const override {
        return world_seed;
    }
    std::expected<std::shared_ptr<SpawnProfile const>, StarException>
    spawn_profile(Vec2F const&) const override {
        return m_profile;
    }
    float day_level() const override {
        return 1.0f;
    }
    std::expected<float, StarException> threat_level() const override {
        return threat;
    }

    std::expected<EntityId, StarException>
    spawn_entity(std::shared_ptr<Entity> entity) const override {
        auto found = as_ref<Monster>(*entity);
        if (!found)
            return std::unexpected(
                StarException("fixture can only publish monsters through the spawner"));
        auto& monster = found->get();
        auto level = monster.monster_level();
        if (!level)
            return std::unexpected(std::move(level.error()));
        attempts.push_back({monster.type_name(), monster.position(), *level});
        if (collision_on_second_publication && attempts.size() == 2)
            monster.set_unique_id(String("spawner-publication-conflict"));
        if (auto added = world.add_entity(entity); !added)
            return std::unexpected(std::move(added.error()));
        auto id = entity->entity_id();
        published.push_back(id);
        return id;
    }

    std::shared_ptr<Entity> get_entity(EntityId id) const override {
        return world.entity(id);
    }
    std::expected<void, StarException> despawn_entity(EntityId id) override {
        removal_attempts.push_back(id);
        if (fail_second_removal && removal_attempts.size() == 2)
            return std::unexpected(StarException("fixture interrupted second despawn"));
        return world.remove_entity(id, false);
    }

    WorldServer& world;
    Terrain terrain = Terrain::Air;
    std::vector<Vec2I> dungeon_tiles;
    bool collision_on_second_publication = false;
    bool fail_second_removal = false;
    mutable unsigned signals = 0;
    mutable std::vector<SpawnObservation> attempts;
    mutable std::vector<EntityId> published;
    std::vector<EntityId> removal_attempts;
private:
    std::shared_ptr<SpawnProfile const> m_profile;
};

template <typename Body>
void with_spawner_world(GameTest& test, Body body, std::optional<float> resolution = {}) {
    auto directory = File::temporary_directory(test.root().random());
    if (!check_result(test, directory, "create private spawner directory"))
        return;
    auto cleanup = make_scope_exit(
        [&] { check_result(test, File::remove_all(*directory), "remove spawner directory"); });
    auto config = spawning_config();
    if (config && resolution)
        config = config->set("spawnCheckResolution", *resolution);
    if (!check_result(test, config, "parse fixture spawning config"))
        return;
    auto root = test_root(test, *directory, *config);
    if (!check_result(test, root, "open fixture root"))
        return;
    auto storage = File::ephemeral_file((*root)->random());
    if (!check_result(test, storage, "create world storage"))
        return;
    auto world = WorldServer::create(**root, Vec2U(128, 128), *storage);
    if (!check_result(test, world, "create native publication world"))
        return;
    auto close =
        make_scope_exit([&] { check_result(test, (*world)->close(), "close publication world"); });
    auto spawner = Spawner::create(**root);
    if (!check_result(test, spawner, "create test spawner"))
        return;
    auto facade = std::make_shared<NativeSpawnerFacade>(**world);
    (*root)->random().seed(random_seed);
    body(**root, **spawner, facade);
}

std::expected<std::shared_ptr<Object>, StarException>
place_object(Root& root, WorldServer& world, EntityId id, Vec2I position,
             std::optional<String> unique_id = {}) {
    auto objects = root.object_database();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    auto object =
        (*objects)->create_object("stoneteleporter", JsonObject{{"scripts", JsonArray{}}});
    if (!object)
        return std::unexpected(std::move(object.error()));
    (*object)->set_unique_id(std::move(unique_id));
    if (auto placed = (*object)->set_tile_position(position); !placed)
        return std::unexpected(std::move(placed.error()));
    if (auto added = world.add_entity(*object, id); !added)
        return std::unexpected(std::move(added.error()));
    return std::move(*object);
}

const GameTestRegistration dungeon_exclusion(
    "SpawnerTest", "LiquidAndSolidPlacementsHonorDungeonPadding", [](GameTest& test) {
        with_spawner_world(test, [&](Root&, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            spawner.init(facade);
            for (auto const& [terrain, type] :
                 {std::pair{NativeSpawnerFacade::Terrain::Water, String("spawner-test-liquid")},
                  std::pair{NativeSpawnerFacade::Terrain::Solid, String("spawner-test-solid")}}) {
                facade->terrain = terrain;
                facade->set_type(type);
                for (int outset : {0, 1}) {
                    for (auto const& point : placement_grid) {
                        auto tile = Vec2I(point) + Vec2I(outset, 0);
                        auto tile_bounds = RectF::with_size(Vec2F(tile), {1, 1});
                        auto unpadded = standing_bounds.translated(point);
                        test.check(tile_bounds.intersects(unpadded, false) == (outset == 0) &&
                                       tile_bounds.intersects(unpadded.padded(1), false),
                                   "configured dungeon tile overlaps the intended box");
                        facade->dungeon_tiles.push_back(tile);
                    }
                    auto result = spawner.activate_region(cell_request);
                    if (!check_result(test, result, "activate dungeon-adjacent cell"))
                        return;
                    test.check(facade->attempts.empty(),
                               outset ? "padding alone prohibits publication"
                                      : "dungeon overlap prohibits publication");
                    facade->dungeon_tiles.clear();
                    if (!check_result(test, spawner.update(2), "expire the dungeon-adjacent cell"))
                        return;
                }
                if (!check_result(test, spawner.activate_region(cell_request),
                                  "activate matching cell without dungeon") ||
                    !test.check(facade->published.size() == 1,
                                "unprotected control publishes exactly one monster"))
                    return;
                if (!check_result(test, spawner.update(2), "expire successful control placement"))
                    return;
                facade->attempts.clear();
                facade->published.clear();
            }
            check_result(test, spawner.uninit(), "detach after terrain checks");
        });
    });

const GameTestRegistration
    ceiling_fallback("SpawnerTest", "SurfaceAndCeilingTypeFallsBackToCeiling", [](GameTest& test) {
        with_spawner_world(test, [&](Root&, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            facade->terrain = NativeSpawnerFacade::Terrain::Ceiling;
            facade->set_type("spawner-test-ceiling");
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(cell_request),
                              "activate room with a ceiling and off-grid floor") ||
                !test.check(facade->attempts.size() == 1 && facade->published.size() == 1,
                            "publish using the ceiling fallback"))
                return;
            test.check(facade->attempts.front().position[1] == 52,
                       "only the middle candidate row reaches the ceiling from below");
            check_result(test, spawner.uninit(), "detach after ceiling test");
        });
    });

const GameTestRegistration partial_publication(
    "SpawnerTest", "GroupResumesAfterNativeSecondMemberRejection", [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            auto blocker = place_object(root, facade->world, NULL_ENTITY_ID, {64, 64},
                                        String("spawner-publication-conflict"));
            if (!check_result(test, blocker, "publish unique-id blocker"))
                return;
            facade->set_type("spawner-test-group");
            facade->collision_on_second_publication = true;
            spawner.init(facade);
            auto first = spawner.activate_region(cell_request);
            if (!test.check(!first && std::string_view(first.error().what())
                                          .contains("Duplicate entity unique id"),
                            "second member is rejected by the native world entity index") ||
                !test.check(facade->attempts.size() == 2 && facade->published.size() == 1,
                            "only the first of two attempted members was published"))
                return;
            auto first_id = facade->published.front();
            auto first_monster = facade->get_entity(first_id);
            if (!test.check(bool(first_monster), "first publication is still indexed") ||
                !check_result(test, facade->world.remove_entity((*blocker)->entity_id(), false),
                              "remove native publication blocker") ||
                !check_result(test, spawner.activate_region(cell_request),
                              "resume the interrupted group") ||
                !test.check(facade->attempts.size() == 4 && facade->published.size() == 3,
                            "publish the two remaining group members exactly once"))
                return;
            test.check(facade->attempts[1] == facade->attempts[2],
                       "retry preserves the failed member's type, position and level");
            test.check(facade->get_entity(first_id) == first_monster,
                       "retry does not replace the first publication");
            if (!check_result(test, spawner.activate_region(cell_request),
                              "refresh the completed cell"))
                return;
            test.check(facade->attempts.size() == 4 && facade->signals == 3,
                       "active re-entry signals readiness without repeating publication");
            check_result(test, spawner.uninit(), "despawn completed group");
        });
    });

const GameTestRegistration reused_ids(
    "SpawnerTest", "ExpiryAndUninitPreserveSameIdReplacementObjects", [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            facade->set_type("spawner-test-group");
            for (bool expire_first : {true, false}) {
                spawner.init(facade);
                if (!check_result(test, spawner.activate_region(cell_request),
                                  "publish group for identity check") ||
                    !test.check(facade->published.size() == 3,
                                "three group members exist before removal"))
                    return;
                auto const live = facade->published[0];
                auto const expired = facade->published[1];
                auto const owned = facade->published[2];
                auto old_live = facade->get_entity(live);
                std::weak_ptr<Entity> old_expired = facade->get_entity(expired);
                if (!test.check(bool(old_live) && !old_expired.expired(),
                                "both original monsters are alive before removal") ||
                    !check_result(test, facade->world.remove_entity(live, false),
                                  "remove first monster without destroying its owner") ||
                    !check_result(test, facade->world.remove_entity(expired, false),
                                  "remove last owner of second monster") ||
                    !test.check(old_expired.expired(),
                                "tracking does not retain an externally removed monster"))
                    return;
                auto first = place_object(root, facade->world, live, {64, 64});
                auto second = place_object(root, facade->world, expired, {80, 64});
                if (!check_result(test, first, "publish object under live former monster's id") ||
                    !check_result(test, second, "publish object under expired monster's id"))
                    return;
                if (expire_first) {
                    if (!check_result(test, spawner.update(2), "expire the group cell"))
                        return;
                    test.check(facade->removal_attempts == std::vector{owned} &&
                                   !facade->get_entity(owned),
                               "expiry despawns only the still-owned monster");
                }
                if (!check_result(test, spawner.uninit(),
                                  "detach with the replacement objects present"))
                    return;
                test.check(facade->get_entity(live) == *first &&
                               facade->get_entity(expired) == *second &&
                               !facade->get_entity(owned) &&
                               facade->removal_attempts == std::vector{owned},
                           expire_first ? "shutdown after expiry preserves replacement objects"
                                        : "direct shutdown preserves replacement objects");
                if (!check_result(test, facade->world.remove_entity(live, false),
                                  "remove first replacement") ||
                    !check_result(test, facade->world.remove_entity(expired, false),
                                  "remove second replacement"))
                    return;
                facade->published.clear();
                facade->removal_attempts.clear();
            }
        });
    });

const GameTestRegistration partial_uninit(
    "SpawnerTest", "UninitResumesAfterPartialDespawnWithoutTouchingReplacement",
    [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            facade->set_type("spawner-test-group");
            facade->fail_second_removal = true;
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(cell_request),
                              "publish group for shutdown") ||
                !test.check(facade->published.size() == 3,
                            "three group members exist before shutdown"))
                return;
            auto stopped = spawner.uninit();
            if (!test.check(!stopped && std::string_view(stopped.error().what())
                                            .contains("interrupted second despawn"),
                            "uninit reports the second despawn failure") ||
                !test.check(facade->removal_attempts.size() == 2,
                            "shutdown stops immediately on failure"))
                return;
            auto const removed = facade->removal_attempts[0];
            auto const failed = facade->removal_attempts[1];
            if (!test.check(!facade->get_entity(removed) && bool(facade->get_entity(failed)),
                            "successful prefix stays removed and failed monster remains"))
                return;
            auto replacement = place_object(root, facade->world, removed, {64, 64});
            if (!check_result(test, replacement, "reuse successfully despawned id before retry") ||
                !check_result(test, spawner.uninit(), "resume interrupted shutdown") ||
                !check_result(test, spawner.uninit(), "repeat shutdown after successful detach"))
                return;
            test.check(facade->removal_attempts.size() == 4,
                       "retry visits only the failed member and the untouched suffix");
            for (auto id : facade->published) {
                auto calls = std::ranges::count(facade->removal_attempts, id);
                bool correct = id == removed ? facade->get_entity(id) == *replacement
                                             : !facade->get_entity(id);
                test.check(correct && calls == (id == failed ? 2 : 1),
                           "shutdown retires only the matching tracked identity once");
            }
        });
    });

const GameTestRegistration detached_and_seeded(
    "SpawnerTest", "DetachedActivationIsInertAndGeneratedGroupsKeepMonsterOrderAndRandomStream",
    [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            if (!check_result(test, spawner.activate_region(cell_request),
                              "detached activation is inert") ||
                !check_result(test, spawner.activate_empty_region(cell_request),
                              "detached empty activation is inert") ||
                !check_result(test, spawner.update(1), "detached update is inert"))
                return;
            auto assets = root.assets();
            if (!check_result(test, assets, "get generation for native spawner profile"))
                return;
            Json config = JsonObject{
                {"groups",
                 JsonArray{JsonObject{{"select", 4},
                                      {"pool", JsonArray{JsonArray{1, "spawner-test-group"},
                                                         JsonArray{1, "spawner-test-weighted"},
                                                         JsonArray{1, "spawner-test-group"},
                                                         JsonArray{1, "spawner-test-zero"}}}}}}};
            SpawnProfileCache cache;
            auto profile = construct_spawn_profile(*assets, config, world_seed, cache);
            if (!check_result(test, profile,
                              "generate the grouped profile consumed by the native spawner"))
                return;
            facade->set_profile(std::move(*profile));
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(cell_request),
                              "activation after attachment is not skipped") ||
                !test.check(facade->published.size() == 4,
                            "deduplicated groups publish three direct and one weighted monster") ||
                !check_result(test, spawner.uninit(),
                              "warm native monster assets before comparing seeded runs"))
                return;
            auto monsters = root.monster_database();
            if (!check_result(test, monsters, "open monster catalog for legacy RNG oracle"))
                return;
            auto weighted = WeightedPool<String>::from_range(
                std::array<std::pair<double, String>, 2>{{{1, "poptop"}, {1, "adultpoptop"}}});
            if (!check_result(test, weighted, "build reference monster pool"))
                return;
            auto parameters = monster_parameters();
            root.random().seed(random_seed);
            // Replay legacy index ordering and only then deduplicate by name; do not read the generated profile in the oracle.
            StringSet expected_names;
            for (std::string_view name : {"spawner-test-group", "spawner-test-weighted",
                                          "spawner-test-group", "spawner-test-zero"})
                expected_names.add(String(name));
            auto seed = static_random_u64(seed_mix, world_seed);
            facade->attempts.clear();
            facade->published.clear();
            for (auto const& name : expected_names) {
                bool choose_monster = name == "spawner-test-weighted";
                int members = choose_monster ? 1 : name == "spawner-test-zero" ? 0 : 3;
                (void)root.random().uniform_float();
                auto size = root.random().uniform_int(members, members);
                if (!check_result(test, size, "draw legacy group size"))
                    return;
                for (int i = 0; i < *size; ++i) {
                    auto monster_name =
                        choose_monster ? weighted->select(root.random()) : String("poptop");
                    auto variant = (*monsters)->monster_variant(monster_name, seed, parameters);
                    if (!check_result(test, variant, "build legacy monster variant"))
                        return;
                    auto positions = placement_grid;
                    root.random().shuffle(positions);
                    auto adjustment = choose_monster ? root.random().uniform_float(2.0f, 3.0f)
                                                     : root.random().uniform_float(0.25f, 1.25f);
                    if (!check_result(test, adjustment, "draw legacy level adjustment"))
                        return;
                    auto monster = (*monsters)->create_monster(std::move(*variant),
                                                               threat + *adjustment, JsonObject{});
                    if (!check_result(test, monster, "construct native legacy monster"))
                        return;
                    (*monster)->set_position(positions.front());
                    (*monster)->set_keep_alive(true);
                    auto id = facade->spawn_entity(*monster);
                    if (!check_result(test, id, "publish legacy member"))
                        return;
                }
            }
            auto const expected_next = root.random().next_u64();
            auto const legacy = std::exchange(facade->attempts, {});
            for (auto id : facade->published) {
                if (!check_result(test, facade->world.remove_entity(id, false),
                                  "remove oracle member"))
                    return;
            }
            facade->published.clear();
            root.random().seed(random_seed);
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(cell_request),
                              "spawn seeded air group"))
                return;
            test.check(facade->attempts == legacy,
                       "fixed seed preserves monster types, positions, levels and order");
            test.check(root.random().next_u64() == expected_next,
                       "fixed seed preserves the subsequent gameplay RNG draw");
            check_result(test, spawner.uninit(), "detach seeded spawner");
        });
    });

const GameTestRegistration malformed_config(
    "SpawnerTest", "MalformedCellSizeAndResolutionIdentifyResourceFields", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!check_result(test, directory, "create malformed config directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_result(test, File::remove_all(*directory), "remove malformed config directory");
        });
        auto base = spawning_config();
        if (!check_result(test, base, "parse fixture spawning config"))
            return;
        for (auto const& field : {String("spawnCellSize"), String("spawnCheckResolution")}) {
            auto config = base->set(field, 0);
            if (!check_result(test, config, "set invalid spawning field"))
                return;
            auto root = test_root(test, File::relative_to(*directory, field), *config);
            if (!check_result(test, root, "open malformed fixture root"))
                return;
            auto spawner = Spawner::create(**root);
            auto reason = spawner ? std::string_view{} : std::string_view(spawner.error().what());
            test.check(reason.contains("/spawning.config") && reason.contains(field.utf8()),
                       "reject zero spawning configuration and name its resource and field");
        }
    });

const GameTestRegistration oversized_grid(
    "SpawnerTest", "OversizedPlacementGridIsRejectedBeforePublication", [](GameTest& test) {
        with_spawner_world(
            test,
            [&](Root&, Spawner& spawner, std::shared_ptr<NativeSpawnerFacade> const& facade) {
                facade->set_type("spawner-test-group");
                spawner.init(facade);
                auto result = spawner.activate_region(cell_request);
                test.check(!result && std::string_view(result.error().what())
                                          .contains("spawnCheckResolution"),
                           "reject the oversized placement grid and identify the resolution");
                test.check(facade->attempts.empty(),
                           "grid rejection occurs before native publication");
                check_result(test, spawner.uninit(), "detach after grid rejection");
            },
            0.0078125f);  // An inclusive 8-tile axis yields 1025 × 1025 points.
    });

}  // namespace
