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
import star.logging;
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

RectF const CELL_REQUEST(32, 48, 40, 56);
RectF const STANDING_BOUNDS(-0.25f, -0.25f, 0.25f, 0.25f);
constexpr std::array<Vec2F, 9> PLACEMENT_GRID{
    {{32, 48}, {32, 52}, {32, 56}, {36, 48}, {36, 52}, {36, 56}, {40, 48}, {40, 52}, {40, 56}}};
constexpr std::uint64_t RANDOM_SEED = 0x5a47cd188eull;
constexpr std::uint64_t WORLD_SEED = 417;
constexpr std::uint64_t SEED_MIX = 47;
constexpr float THREAT = 3.0f;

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
    auto spawnType = [&](String name, Json monster, JsonArray areas, int size,
                         JsonArray day = {0.25, 1.25}) -> Json {
        return JsonObject{{"name", std::move(name)},
                          {"monsterType", std::move(monster)},
                          {"monsterParameters", parameters},
                          {"spawnChance", 1},
                          {"groupSize", JsonArray{size, size}},
                          {"seedMix", SEED_MIX},
                          {"dayLevelAdjustment", std::move(day)},
                          {"spawnParameters", JsonObject{{"areas", std::move(areas)},
                                                         {"time", "all"},
                                                         {"region", "all"}}}};
    };
    auto badTeam = spawnType("spawner-test-bad-team", "poptop", {"air"}, 3);
    auto invalid = parameters.set("damageTeam", 256);
    if (!invalid)
        return std::unexpected(std::move(invalid.error()));
    auto badVariant = badTeam.set("monsterParameters", *invalid);
    if (!badVariant)
        return std::unexpected(std::move(badVariant.error()));
    if (auto result =
            write("spawner-native-regression.spawntypes",
                  JsonArray{spawnType("spawner-test-liquid", "poptop", {"liquid"}, 1),
                            spawnType("spawner-test-solid", "poptop", {"solid"}, 1),
                            spawnType("spawner-test-ceiling", "poptop", {"surface", "ceiling"}, 1),
                            spawnType("spawner-test-group", "poptop", {"air"}, 3),
                            spawnType("spawner-test-zero", "poptop", {"air"}, 0),
                            std::move(*badVariant),
                            spawnType("spawner-test-mixed",
                                      JsonArray{JsonArray{1, "spawner-test-missing-monster"},
                                                JsonArray{1, "poptop"}},
                                      {"air"}, 16),
                            spawnType("spawner-test-weighted",
                                      JsonArray{JsonArray{1, "poptop"},
                                                JsonArray{1, "adultpoptop"}},
                                      {"air"}, 1, {2, 3})});
        !result)
        return std::unexpected(std::move(result.error()));
    auto settings = private_root_settings(test.root_settings(), directory, overlay);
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
        profile_ = std::make_shared<SpawnProfile const>(std::move(profile));
    }

    WorldGeometry geometry() const override {
        return world.geometry();
    }
    std::expected<bool, StarException> signal_region(RectF const& region) const override {
        ++signals;
        if (onlyReady) {
            visited.push_back(region.min());
            return region == *onlyReady;
        }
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
        return std::ranges::any_of(dungeonTiles, [&](Vec2I tile) {
            return RectF::with_size(Vec2F(tile), {1, 1}).intersects(area, false);
        });
    }

    std::uint64_t spawn_seed() const override {
        return WORLD_SEED;
    }
    std::expected<std::shared_ptr<SpawnProfile const>, StarException>
    spawn_profile(Vec2F const&) const override {
        if (interruptLandings) {
            // The first query picks the cell profile, the rest are per-member landings.
            ++profileReads;
            if (profileReads == 2)
                return std::make_shared<SpawnProfile const>(StringSet{},
                                                            JsonObject{{"damageTeam", -1}});
            if (profileReads == 3)
                return std::unexpected(MonsterException("interrupted landing profile lookup"));
        }
        return profile_;
    }
    float day_level() const override {
        return 1.0f;
    }
    std::expected<float, StarException> threat_level() const override {
        return THREAT;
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
        if (collisionOnSecondPublication && attempts.size() == 2)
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
        removalAttempts.push_back(id);
        if (failSecondRemoval && removalAttempts.size() == 2)
            return std::unexpected(StarException("fixture interrupted second despawn"));
        return world.remove_entity(id, false);
    }

    WorldServer& world;
    Terrain terrain = Terrain::Air;
    std::vector<Vec2I> dungeonTiles;
    bool interruptLandings = false;
    mutable unsigned profileReads = 0;
    bool collisionOnSecondPublication = false;
    bool failSecondRemoval = false;
    mutable unsigned signals = 0;
    std::optional<RectF> onlyReady;
    mutable std::vector<Vec2F> visited;
    mutable std::vector<SpawnObservation> attempts;
    mutable std::vector<EntityId> published;
    std::vector<EntityId> removalAttempts;
private:
    std::shared_ptr<SpawnProfile const> profile_;
};

template <typename Body>
void with_spawner_world(GameTest& test, Body body, std::optional<float> resolution = {},
                        unsigned border = 0) {
    auto directory = File::temporary_directory(test.root().random());
    if (!check_result(test, directory, "create private spawner directory"))
        return;
    auto cleanup = make_scope_exit(
        [&] { check_result(test, File::remove_all(*directory), "remove spawner directory"); });
    auto config = spawning_config();
    if (config && resolution)
        config = config->set("spawnCheckResolution", *resolution);
    if (config && border)
        config = config->set("windowActivationBorder", border);
    if (!check_result(test, config, "parse fixture spawning config"))
        return;
    auto root = test_root(test, *directory, *config);
    if (!check_result(test, root, "open fixture root"))
        return;
    auto storage = File::ephemeral_file((*root)->random());
    if (!check_result(test, storage, "create world storage"))
        return;
    auto world = WorldServer::create(**root, Vec2U(128, 128), std::move(*storage));
    if (!check_result(test, world, "create native publication world"))
        return;
    auto close =
        make_scope_exit([&] { check_result(test, (*world)->close(), "close publication world"); });
    auto spawner = Spawner::create(**root);
    if (!check_result(test, spawner, "create test spawner"))
        return;
    auto facade = std::make_shared<NativeSpawnerFacade>(**world);
    (*root)->random().seed(RANDOM_SEED);
    body(**root, **spawner, facade);
}

std::expected<std::shared_ptr<Object>, StarException>
place_object(Root& root, WorldServer& world, EntityId id, Vec2I position,
             std::optional<String> uniqueId = {}) {
    auto objects = root.content().get<ObjectDatabase>();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    auto object =
        (*objects)->create_object("stoneteleporter", JsonObject{{"scripts", JsonArray{}}});
    if (!object)
        return std::unexpected(std::move(object.error()));
    (*object)->set_unique_id(std::move(uniqueId));
    if (auto placed = (*object)->set_tile_position(position); !placed)
        return std::unexpected(std::move(placed.error()));
    if (auto added = world.add_entity(*object, id); !added)
        return std::unexpected(std::move(added.error()));
    return std::move(*object);
}

const GameTestRegistration MOVING_SPAWN_WINDOWS(
    "SpawnerTest", "FlightKeepsLeadingCellsAndOtherViewersCanActivateTheRear", [](GameTest& test) {
        with_spawner_world(
            test,
            [&](Root&, Spawner& spawner, std::shared_ptr<NativeSpawnerFacade> const& facade) {
                facade->set_type("spawner-test-group");
                facade->onlyReady = CELL_REQUEST;
                spawner.init(facade);
                using Window = Spawner::Window;
                Window flight{RectF(48, 48, 56, 56), {240, 0}};
                auto step = [&](std::initializer_list<Window> windows) {
                    facade->visited.clear();
                    return check_result(test, spawner.update(1.f / 60, windows),
                                        "visit spawn windows");
                };
                if (!step({flight}))
                    return;
                test.check(facade->visited == std::vector<Vec2F>{{48, 48}, {56, 48}, {64, 48}} &&
                               facade->published.empty(),
                           "fast flight keeps visible cells and only the forward border");
                if (!step({{RectF(120, 48, 128, 56), {240, 0}}}))
                    return;
                test.check(std::ranges::find(facade->visited, Vec2F{8, 48}) !=
                               facade->visited.end(),
                           "the leading edge wraps across the seam");
                if (!step({{flight.bounds, {0, -240}}}))
                    return;
                test.check(facade->visited == std::vector<Vec2F>{{48, 32}, {48, 40}, {48, 48}},
                           "falling preserves the lower activation border");
                if (!step({flight, {flight.bounds, {8, 0}}}))
                    return;
                test.check(facade->published.size() == 3, "a slower viewer still gets the group");
                if (!step({{flight.bounds, {-240, 0}}}))
                    return;
                test.check(facade->visited == std::vector<Vec2F>{{32, 48}, {40, 48}, {48, 48}} &&
                               facade->published.size() == 3,
                           "reversing refreshes the existing group without duplicating it");
                if (!step({{flight.bounds, {}}}))
                    return;
                test.check(facade->visited.size() == 25 && facade->published.size() == 3,
                           "stopping restores all sides and keeps the live group");
                check_result(test, spawner.uninit(), "release flight group");
                spawner.init(facade);
                facade->published.clear();
                spawner.set_active(false);
                if (!step({flight}))
                    return;
                spawner.set_active(true);
                if (!step({{flight.bounds, {}}}))
                    return;
                test.check(facade->published.empty(),
                           "disabled spawning suppresses the entire border even during flight");
                check_result(test, spawner.uninit(), "release suppressed cells");
            },
            {}, 16);
    });

const GameTestRegistration WRAPPED_SPAWN_REGION(
    "SpawnerTest", "FullWidthAndOversizedRegionsVisitEachColumnOnce", [](GameTest& test) {
        with_spawner_world(test, [&](Root&, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            spawner.init(facade);
            spawner.set_active(false);
            for (auto region : {RectF(3, 48, 131, 56), RectF(-192, 48, 320, 56)}) {
                facade->signals = 0;
                if (!check_result(test, spawner.activate_region(region), "activate wrapped row"))
                    return;
                test.check(facade->signals == 16, "visit all sixteen cells exactly once");
            }
            facade->signals = 0;
            if (check_result(test, spawner.activate_region(RectF(120, 48, 136, 56)),
                             "activate a short interval crossing the seam"))
                test.check(facade->signals == 2, "keep both ends of a partial row");
            check_result(test, spawner.uninit(), "release wrapped row");
        });
    });

const GameTestRegistration DUNGEON_EXCLUSION(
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
                    for (auto const& point : PLACEMENT_GRID) {
                        auto tile = Vec2I(point) + Vec2I(outset, 0);
                        auto tileBounds = RectF::with_size(Vec2F(tile), {1, 1});
                        auto unpadded = STANDING_BOUNDS.translated(point);
                        test.check(tileBounds.intersects(unpadded, false) == (outset == 0) &&
                                       tileBounds.intersects(unpadded.padded(1), false),
                                   "configured dungeon tile overlaps the intended box");
                        facade->dungeonTiles.push_back(tile);
                    }
                    auto result = spawner.activate_region(CELL_REQUEST);
                    if (!check_result(test, result, "activate dungeon-adjacent cell"))
                        return;
                    test.check(facade->attempts.empty(),
                               outset ? "padding alone prohibits publication"
                                      : "dungeon overlap prohibits publication");
                    facade->dungeonTiles.clear();
                    if (!check_result(test, spawner.update(2), "expire the dungeon-adjacent cell"))
                        return;
                }
                if (!check_result(test, spawner.activate_region(CELL_REQUEST),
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
    CEILING_FALLBACK("SpawnerTest", "SurfaceAndCeilingTypeFallsBackToCeiling", [](GameTest& test) {
        with_spawner_world(test, [&](Root&, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            facade->terrain = NativeSpawnerFacade::Terrain::Ceiling;
            facade->set_type("spawner-test-ceiling");
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(CELL_REQUEST),
                              "activate room with a ceiling and off-grid floor") ||
                !test.check(facade->attempts.size() == 1 && facade->published.size() == 1,
                            "publish using the ceiling fallback"))
                return;
            test.check(facade->attempts.front().position[1] == 52,
                       "only the middle candidate row reaches the ceiling from below");
            check_result(test, spawner.uninit(), "detach after ceiling test");
        });
    });

class SpawnWarnings : public LogSink {
public:
    std::expected<void, StarException> log(std::string_view message, LogLevel level) override {
        if (level == LogLevel::Warn && message.contains("spawner-test-")) {
            messages.emplace_back(message);
            if (std::exchange(interrupt, false))
                return std::unexpected(StarException("interrupted spawn warning"));
        }
        return {};
    }
    std::vector<std::string> messages;
    bool interrupt = false;
};

const GameTestRegistration BROKEN_TYPES(
    "SpawnerTest", "BrokenTypesLeaveHealthyGroupsAndCompleteTheCell", [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            auto warnings = std::make_shared<SpawnWarnings>();
            warnings->set_level(LogLevel::Warn);
            root.logger().add_sink(warnings);
            facade->set_profile(
                SpawnProfile(StringSet{"spawner-test-missing-type", "spawner-test-bad-team",
                                       "spawner-test-group"},
                             JsonObject{}));
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(CELL_REQUEST), "spawn mixed profile") ||
                !check_result(test, spawner.activate_region(CELL_REQUEST), "refresh active cell"))
                return;
            test.check(facade->published.size() == 3 && facade->attempts.size() == 3,
                       "only the healthy group publishes, once");
            test.check(warnings->messages.size() == 2 &&
                           std::ranges::any_of(warnings->messages,
                                               [](auto const& warning) {
                                                   return warning.contains(
                                                       "spawner-test-missing-type");
                                               }) &&
                           std::ranges::any_of(warnings->messages,
                                               [](auto const& warning) {
                                                   return warning.contains(
                                                              "spawner-test-bad-team") &&
                                                          warning.contains("damageTeam");
                                               }),
                       "report missing type and bad variant once, not per member or refresh");
            check_result(test, spawner.uninit(), "detach after mixed profile");
        });
    });

const GameTestRegistration
    MIXED_POOL("SpawnerTest", "WeightedBadVariantDoesNotDiscardLaterDraws", [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            auto warnings = std::make_shared<SpawnWarnings>();
            warnings->set_level(LogLevel::Warn);
            warnings->interrupt = true;
            root.logger().add_sink(warnings);
            facade->set_type("spawner-test-mixed");
            spawner.init(facade);
            auto first = spawner.activate_region(CELL_REQUEST);
            if (!test.check(!first && std::string_view(first.error().what())
                                          .contains("interrupted spawn warning"),
                            "diagnostic failure interrupts the weighted group"))
                return;
            auto prefix = facade->published.size();
            if (!check_result(test, spawner.activate_region(CELL_REQUEST), "resume mixed pool"))
                return;
            test.check(facade->published.size() > prefix && facade->published.size() < 16,
                       "later healthy draws publish without replacing invalid draws");
            test.check(warnings->messages.size() == 2 &&
                           warnings->messages.back().contains("spawner-test-missing-monster"),
                       "retry the interrupted warning, not every draw of the same bad variant");
            check_result(test, spawner.uninit(), "detach after mixed pool");
        });
    });

const GameTestRegistration LANDING_FAILURE(
    "SpawnerTest", "BadLandingSkipsOnlyOneMemberAndWorldLookupRemainsRetryable",
    [](GameTest& test) {
        with_spawner_world(test, [&](Root&, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            facade->set_type("spawner-test-group");
            facade->interruptLandings = true;
            spawner.init(facade);
            auto first = spawner.activate_region(CELL_REQUEST);
            if (!test.check(!first &&
                                std::string_view(first.error().what())
                                    .contains("interrupted landing profile lookup") &&
                                facade->attempts.empty(),
                            "skip invalid creation but propagate a same-typed world read "
                            "failure") ||
                !check_result(test, spawner.activate_region(CELL_REQUEST), "retry world lookup"))
                return;
            test.check(facade->profileReads == 5 && facade->published.size() == 2,
                       "resume at the interrupted landing and publish both healthy siblings");
            check_result(test, spawner.uninit(), "detach after landing failure");
        });
    });

const GameTestRegistration PARTIAL_PUBLICATION(
    "SpawnerTest", "GroupResumesAfterNativeSecondMemberRejection", [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            auto blocker = place_object(root, facade->world, NULL_ENTITY_ID, {64, 64},
                                        String("spawner-publication-conflict"));
            if (!check_result(test, blocker, "publish unique-id blocker"))
                return;
            facade->set_type("spawner-test-group");
            facade->collisionOnSecondPublication = true;
            spawner.init(facade);
            auto first = spawner.activate_region(CELL_REQUEST);
            if (!test.check(!first && std::string_view(first.error().what())
                                          .contains("Duplicate entity unique id"),
                            "second member is rejected by the native world entity index") ||
                !test.check(facade->attempts.size() == 2 && facade->published.size() == 1,
                            "only the first of two attempted members was published"))
                return;
            auto firstId = facade->published.front();
            auto firstMonster = facade->get_entity(firstId);
            if (!test.check(bool(firstMonster), "first publication is still indexed") ||
                !check_result(test, facade->world.remove_entity((*blocker)->entity_id(), false),
                              "remove native publication blocker") ||
                !check_result(test, spawner.activate_region(CELL_REQUEST),
                              "resume the interrupted group") ||
                !test.check(facade->attempts.size() == 4 && facade->published.size() == 3,
                            "publish the two remaining group members exactly once"))
                return;
            test.check(facade->attempts[1] == facade->attempts[2],
                       "retry preserves the failed member's type, position and level");
            test.check(facade->get_entity(firstId) == firstMonster,
                       "retry does not replace the first publication");
            if (!check_result(test, spawner.activate_region(CELL_REQUEST),
                              "refresh the completed cell"))
                return;
            test.check(facade->attempts.size() == 4 && facade->signals == 3,
                       "active re-entry signals readiness without repeating publication");
            check_result(test, spawner.uninit(), "despawn completed group");
        });
    });

const GameTestRegistration REUSED_IDS(
    "SpawnerTest", "ExpiryAndUninitPreserveSameIdReplacementObjects", [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            facade->set_type("spawner-test-group");
            for (bool expireFirst : {true, false}) {
                spawner.init(facade);
                if (!check_result(test, spawner.activate_region(CELL_REQUEST),
                                  "publish group for identity check") ||
                    !test.check(facade->published.size() == 3,
                                "three group members exist before removal"))
                    return;
                auto const live = facade->published[0];
                auto const expired = facade->published[1];
                auto const owned = facade->published[2];
                auto oldLive = facade->get_entity(live);
                std::weak_ptr<Entity> oldExpired = facade->get_entity(expired);
                if (!test.check(bool(oldLive) && !oldExpired.expired(),
                                "both original monsters are alive before removal") ||
                    !check_result(test, facade->world.remove_entity(live, false),
                                  "remove first monster without destroying its owner") ||
                    !check_result(test, facade->world.remove_entity(expired, false),
                                  "remove last owner of second monster") ||
                    !test.check(oldExpired.expired(),
                                "tracking does not retain an externally removed monster"))
                    return;
                auto first = place_object(root, facade->world, live, {64, 64});
                auto second = place_object(root, facade->world, expired, {80, 64});
                if (!check_result(test, first, "publish object under live former monster's id") ||
                    !check_result(test, second, "publish object under expired monster's id"))
                    return;
                if (expireFirst) {
                    if (!check_result(test, spawner.update(2), "expire the group cell"))
                        return;
                    test.check(facade->removalAttempts == std::vector{owned} &&
                                   !facade->get_entity(owned),
                               "expiry despawns only the still-owned monster");
                }
                if (!check_result(test, spawner.uninit(),
                                  "detach with the replacement objects present"))
                    return;
                test.check(facade->get_entity(live) == *first &&
                               facade->get_entity(expired) == *second &&
                               !facade->get_entity(owned) &&
                               facade->removalAttempts == std::vector{owned},
                           expireFirst ? "shutdown after expiry preserves replacement objects"
                                       : "direct shutdown preserves replacement objects");
                if (!check_result(test, facade->world.remove_entity(live, false),
                                  "remove first replacement") ||
                    !check_result(test, facade->world.remove_entity(expired, false),
                                  "remove second replacement"))
                    return;
                facade->published.clear();
                facade->removalAttempts.clear();
            }
        });
    });

const GameTestRegistration PARTIAL_UNINIT(
    "SpawnerTest", "UninitResumesAfterPartialDespawnWithoutTouchingReplacement",
    [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            facade->set_type("spawner-test-group");
            facade->failSecondRemoval = true;
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(CELL_REQUEST),
                              "publish group for shutdown") ||
                !test.check(facade->published.size() == 3,
                            "three group members exist before shutdown"))
                return;
            auto stopped = spawner.uninit();
            if (!test.check(!stopped && std::string_view(stopped.error().what())
                                            .contains("interrupted second despawn"),
                            "uninit reports the second despawn failure") ||
                !test.check(facade->removalAttempts.size() == 2,
                            "shutdown stops immediately on failure"))
                return;
            auto const removed = facade->removalAttempts[0];
            auto const failed = facade->removalAttempts[1];
            if (!test.check(!facade->get_entity(removed) && bool(facade->get_entity(failed)),
                            "successful prefix stays removed and failed monster remains"))
                return;
            auto replacement = place_object(root, facade->world, removed, {64, 64});
            if (!check_result(test, replacement, "reuse successfully despawned id before retry") ||
                !check_result(test, spawner.uninit(), "resume interrupted shutdown") ||
                !check_result(test, spawner.uninit(), "repeat shutdown after successful detach"))
                return;
            test.check(facade->removalAttempts.size() == 4,
                       "retry visits only the failed member and the untouched suffix");
            for (auto id : facade->published) {
                auto calls = std::ranges::count(facade->removalAttempts, id);
                bool correct = id == removed ? facade->get_entity(id) == *replacement
                                             : !facade->get_entity(id);
                test.check(correct && calls == (id == failed ? 2 : 1),
                           "shutdown retires only the matching tracked identity once");
            }
        });
    });

const GameTestRegistration DETACHED_AND_SEEDED(
    "SpawnerTest", "DetachedActivationIsInertAndGeneratedGroupsKeepMonsterOrderAndRandomStream",
    [](GameTest& test) {
        with_spawner_world(test, [&](Root& root, Spawner& spawner,
                                     std::shared_ptr<NativeSpawnerFacade> const& facade) {
            if (!check_result(test, spawner.activate_region(CELL_REQUEST),
                              "detached activation is inert") ||
                !check_result(test, spawner.activate_empty_region(CELL_REQUEST),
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
            auto profile = construct_spawn_profile(*assets, config, WORLD_SEED, cache);
            if (!check_result(test, profile,
                              "generate the grouped profile consumed by the native spawner"))
                return;
            facade->set_profile(std::move(*profile));
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(CELL_REQUEST),
                              "activation after attachment is not skipped") ||
                !test.check(facade->published.size() == 4,
                            "deduplicated groups publish three direct and one weighted monster") ||
                !check_result(test, spawner.uninit(),
                              "warm native monster assets before comparing seeded runs"))
                return;
            auto monsters = root.content().get<MonsterDatabase>();
            if (!check_result(test, monsters, "open monster catalog for legacy RNG oracle"))
                return;
            auto weighted = WeightedPool<String>::from_range(
                std::array<std::pair<double, String>, 2>{{{1, "poptop"}, {1, "adultpoptop"}}});
            if (!check_result(test, weighted, "build reference monster pool"))
                return;
            auto parameters = monster_parameters();
            root.random().seed(RANDOM_SEED);
            // Replay legacy index ordering and only then deduplicate by name; do not read the generated profile in the oracle.
            StringSet expectedNames;
            for (std::string_view name : {"spawner-test-group", "spawner-test-weighted",
                                          "spawner-test-group", "spawner-test-zero"})
                expectedNames.add(String(name));
            auto seed = static_random_u64(SEED_MIX, WORLD_SEED);
            facade->attempts.clear();
            facade->published.clear();
            for (auto const& name : expectedNames) {
                bool chooseMonster = name == "spawner-test-weighted";
                int members = chooseMonster ? 1 : name == "spawner-test-zero" ? 0 : 3;
                (void)root.random().uniform_float();
                auto size = root.random().uniform_int(members, members);
                if (!check_result(test, size, "draw legacy group size"))
                    return;
                for (int i = 0; i < *size; ++i) {
                    auto monsterName =
                        chooseMonster ? weighted->select(root.random()) : String("poptop");
                    auto variant = (*monsters)->monster_variant(monsterName, seed, parameters);
                    if (!check_result(test, variant, "build legacy monster variant"))
                        return;
                    auto positions = PLACEMENT_GRID;
                    root.random().shuffle(positions);
                    auto adjustment = chooseMonster ? root.random().uniform_float(2.0f, 3.0f)
                                                    : root.random().uniform_float(0.25f, 1.25f);
                    if (!check_result(test, adjustment, "draw legacy level adjustment"))
                        return;
                    auto monster = (*monsters)->create_monster(std::move(*variant),
                                                               THREAT + *adjustment, JsonObject{});
                    if (!check_result(test, monster, "construct native legacy monster"))
                        return;
                    (*monster)->set_position(positions.front());
                    (*monster)->set_keep_alive(true);
                    auto id = facade->spawn_entity(*monster);
                    if (!check_result(test, id, "publish legacy member"))
                        return;
                }
            }
            auto const expectedNext = root.random().next_u64();
            auto const legacy = std::exchange(facade->attempts, {});
            for (auto id : facade->published) {
                if (!check_result(test, facade->world.remove_entity(id, false),
                                  "remove oracle member"))
                    return;
            }
            facade->published.clear();
            root.random().seed(RANDOM_SEED);
            spawner.init(facade);
            if (!check_result(test, spawner.activate_region(CELL_REQUEST),
                              "spawn seeded air group"))
                return;
            test.check(facade->attempts == legacy,
                       "fixed seed preserves monster types, positions, levels and order");
            test.check(root.random().next_u64() == expectedNext,
                       "fixed seed preserves the subsequent gameplay RNG draw");
            check_result(test, spawner.uninit(), "detach seeded spawner");
        });
    });

const GameTestRegistration MALFORMED_CONFIG(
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

const GameTestRegistration OVERSIZED_GRID(
    "SpawnerTest", "OversizedPlacementGridIsRejectedBeforePublication", [](GameTest& test) {
        with_spawner_world(
            test,
            [&](Root&, Spawner& spawner, std::shared_ptr<NativeSpawnerFacade> const& facade) {
                facade->set_type("spawner-test-group");
                spawner.init(facade);
                auto result = spawner.activate_region(CELL_REQUEST);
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
