import std;
import star.format;
import star.string;
import star.vector;
import star.list;
import star.map;
import star.root;
import star.game_test;
import star.dungeon_generator;
import star.algorithm;
import star.file;
import star.game_types;
import star.json;
import star.liquid_types;
import star.material_types;
import star.micro_dungeon;
import star.random;
import star.rect;
import star.set;
import star.world_generation;
import star.world_server;

using namespace Star;

namespace {

template <typename Value>
bool check_result(GameTest& fixture, std::expected<Value, StarException> const& result,
                  std::string_view operation) {
    if (result)
        return true;
    return fixture.check(false, std::string(operation) + ": " + result.error().what());
}

const GameTestRegistration CONNECTOR_CANDIDATES(
    "DungeonConnectorTest", "PrisonBucketsMatchOrderedFullScan", [](GameTest& fixture) {
        auto definitions = fixture.root().content().get<DungeonDefinitions>();
        if (!check_result(fixture, definitions, "load dungeon definitions"))
            return;
        auto definition = (*definitions)->get("humanprison");
        if (!check_result(fixture, definition, "load humanprison"))
            return;

        struct Entry {
            std::reference_wrapper<dungeon::Connector const> connection;
            bool forwardOnly;
        };
        std::vector<Entry> fullScan;
        for (auto const& [name, part] : (*definition)->parts()) {
            std::size_t index = 0;
            auto visited = part->for_each_tile(
                [&](Vec2I pos, dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                    if (!tile.connector)
                        return false;
                    if (!fixture.check(index < part->connections().size(),
                                       name.utf8() + ": tile has a corresponding part connector"))
                        return true;
                    auto const& connection = *part->connections()[index++];
                    if (pos != connection.offset())
                        fixture.check(false,
                                      name.utf8() + ": connector offset matches tile position");
                    if (tile.connector->value != connection.value())
                        fixture.check(false, name.utf8() + ": connector value matches tile");
                    fullScan.push_back({std::cref(connection), tile.connector->forwardOnly});
                    return false;
                });
            if (!check_result(fixture, visited, "visit part tiles"))
                return;
            if (!fixture.check(index == part->connections().size(),
                               name.utf8() + ": visit every part connector"))
                return;
        }

        bool sawMultipleMatches = false;
        bool sawDirectionMismatch = false;
        dungeon::ConnectorCandidates indexed;
        for (auto source : fullScan) {
            auto const& connector = source.connection.get();
            auto found = (*definition)->find_connectable_parts(connector, indexed);
            if (!check_result(fixture, found, "find ordered connector candidates"))
                return;
            auto sourceStep = connector.position_adjustment();
            std::size_t matched = 0;
            for (auto entry : fullScan) {
                auto const& candidate = entry.connection.get();
                if (candidate.part().does_not_connect_to(connector.part()) || entry.forwardOnly ||
                    candidate.value() != connector.value())
                    continue;
                auto candidateStep = candidate.position_adjustment();
                if (sourceStep != Vec2I(0, 0) && candidateStep != Vec2I(0, 0) &&
                    candidateStep != -sourceStep) {
                    sawDirectionMismatch = true;
                    continue;
                }
                if (!fixture.check(matched < indexed.size(),
                                   "ordered lookup contains each full-scan candidate"))
                    return;
                fixture.check(&indexed[matched++].get() == &candidate,
                              "candidate identity and order match the full scan");
            }
            fixture.check(matched == indexed.size(), "ordered lookup has no extra candidates");
            sawMultipleMatches |= matched > 1;
        }
        fixture.check(sawMultipleMatches, "exercise sources with multiple eligible candidates");
        fixture.check(sawDirectionMismatch, "exercise direction mismatch filtering");
        if (!fixture.check(!fullScan.empty(), "find at least one prison connector"))
            return;
        auto first = fullScan.front().connection;
        dungeon::Connector const missing(first.get().part(), "connector-test-missing-value", false,
                                         dungeon::Direction::Any, {});
        indexed.push_back(first);
        auto found = (*definition)->find_connectable_parts(missing, indexed);
        if (!check_result(fixture, found, "look up missing connector"))
            return;
        fixture.check(indexed.empty(), "a missing bucket clears the reused candidate buffer");
    });

enum class FacadeCall { Probe, Clear, Mark };
using RecordedCall = std::pair<FacadeCall, Vec2I>;

class RecordingConnectorWorld final : public DungeonGeneratorWorld {
public:
    explicit RecordingConnectorWorld(WorldServer& world) : DungeonGeneratorWorld(world, false) {}

    std::expected<DungeonId, StarException> get_dungeon_id_at(Vec2I const& pos) override {
        calls.emplace_back(FacadeCall::Probe, pos);
        return blocked == pos ? 41 : NO_DUNGEON_ID;
    }

    std::expected<void, StarException>
    clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions, bool) override {
        calls.emplace_back(FacadeCall::Clear, bounds.min());
        clearPositions.push_back(positions);
        return {};
    }

    std::expected<void, StarException> mark_region(RectI const& region) override {
        calls.emplace_back(FacadeCall::Mark, region.min());
        return {};
    }

    std::expected<void, StarException> set_foreground_material(Vec2I const& pos, MaterialId,
                                                               MaterialHue,
                                                               MaterialColorVariant) override {
        painted.add(pos);
        return {};
    }

    std::expected<void, StarException> set_liquid(Vec2I const& pos, LiquidStore const&) override {
        liquidsCleared.add(pos);
        return {};
    }

    std::expected<void, StarException> set_dungeon_id_at(Vec2I const& pos, DungeonId) override {
        dungeonIds.add(pos);
        return {};
    }

    std::optional<Vec2I> blocked;
    std::vector<RecordedCall> calls;
    std::vector<Set<Vec2I>> clearPositions;
    Set<Vec2I> painted;
    Set<Vec2I> liquidsCleared;
    Set<Vec2I> dungeonIds;
};

struct ConnectorTile {
    String value;
    Vec2I offset;
    String direction = "any";
    bool outwardOnly = false;
};

const GameTestRegistration CONNECTOR_PLACEMENT(
    "DungeonConnectorTest", "RadiusBoundsAndOverridePlacementOrder", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_result(fixture, directory, "create connector test directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_result(fixture, File::remove_all(*directory), "remove connector test directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!check_result(fixture, File::create_directory(overlay),
                          "create connector asset overlay"))
            return;
        auto put = [&](String const& name, Json const& value) {
            auto written = value.repr().and_then([&](String const& text) {
                return File::write_file(text, File::relative_to(overlay, name));
            });
            return check_result(fixture, written, name.utf8());
        };

        // Tiled layers can sit outside the one-tile nominal rectangle.
        JsonObject tileProperties{{"0", JsonObject{{"front", "dirt"}}},
                                  {"1", JsonObject{{"front", "dirt"},
                                                   {"playerstart", "true"},
                                                   {"allowOverdrawing", "true"}}}};
        auto map = [&](String const& name, std::initializer_list<ConnectorTile> connectors,
                       Vec2I paint = {}, bool overdraw = false,
                       std::initializer_list<Vec2I> extraPaint = {}) {
            auto layer = [](Vec2I pos, std::size_t gid) {
                return JsonObject{{"type", "tilelayer"},
                                  {"name", "front"},
                                  {"width", 1},
                                  {"height", 1},
                                  {"x", pos.x()},
                                  {"y", -static_cast<std::int64_t>(pos.y())},
                                  {"data", JsonArray{gid}}};
            };
            JsonArray layers{layer(paint, overdraw ? 2 : 1)};
            for (auto const& pos : extraPaint)
                layers.push_back(layer(pos, 1));
            for (auto const& connector : connectors) {
                auto const index = tileProperties.size();
                tileProperties[String(std::to_string(index))] =
                    JsonObject{{"connector", connector.value},
                               {"connectDirection", connector.direction},
                               {"connectForwardOnly",
                                std::string_view(connector.outwardOnly ? "true" : "false")}};
                layers.push_back(layer(connector.offset, index + 1));
            }
            return put(name + ".json",
                       JsonObject{{"width", 1},
                                  {"height", 1},
                                  {"tilewidth", 8},
                                  {"tileheight", 8},
                                  {"tilesets",
                                   JsonArray{JsonObject{{"source", "/connector_test_tiles.json"},
                                                        {"firstgid", 1}}}},
                                  {"layers", std::move(layers)}});
        };
        auto part = [](String const& name, bool always = false, bool ignoreMaximum = false) {
            JsonArray rules;
            if (ignoreMaximum)
                rules.push_back(JsonArray{"ignorePartMaximumRule"});
            return JsonObject{{"name", name},
                              {"rules", std::move(rules)},
                              {"overrideAllowAlways", always},
                              {"def", JsonArray{"tmx", name + ".json"}}};
        };
        auto definition = [&](String const& name, int radius, String const& anchor,
                              JsonArray parts) {
            return put(name + ".dungeon",
                       JsonObject{{"metadata", JsonObject{{"name", name},
                                                          {"species", "human"},
                                                          {"anchor", JsonArray{anchor}},
                                                          {"maxRadius", radius}}},
                                  {"parts", std::move(parts)}});
        };

        if (!map("radius_anchor", {{"diagonal", {1, 1}, "any", true},
                                   {"shell", {2, 0}, "any", true},
                                   {"zero", {0, 0}, "any", true}}) ||
            !map("diagonal", {{"diagonal", {0, 0}}}) || !map("shell", {{"shell", {0, 0}}}) ||
            !map("zero", {{"zero", {0, 0}}}, {0, 1}))
            return;
        JsonArray const radiusParts{part("radius_anchor"), part("diagonal"), part("shell"),
                                    part("zero")};
        if (!definition("connector_radius_one", 1, "radius_anchor", radiusParts) ||
            !definition("connector_radius_negative", -1, "radius_anchor", radiusParts))
            return;

        constexpr int FIRST = std::numeric_limits<int>::min();
        constexpr int LAST = std::numeric_limits<int>::max();
        if (!map("limit_anchor", {{"large", {LAST, 1}, "any", true},
                                  {"far", {LAST, 2}, "any", true},
                                  {"sum", {LAST, LAST}, "any", true},
                                  {"source_overflow", {-2, 3}, "any", true},
                                  {"end_overflow", {0, 4}, "right", true},
                                  {"origin_overflow", {0, 5}, "any", true},
                                  {"final_fits", {0, 6}, "left", true}}) ||
            !map("large", {{"large", {0, 0}}}) || !map("far", {{"far", {-LAST, 0}}}) ||
            !map("sum", {{"sum", {0, 0}}}) ||
            !map("source_overflow", {{"source_overflow", {2, 0}}}) ||
            !map("end_overflow", {{"end_overflow", {-3, 0}, "left"}}) ||
            !map("origin_overflow", {{"origin_overflow", {2, 0}}}) ||
            !map("final_fits", {{"final_fits", {1, 0}, "right"}}) ||
            !definition("connector_limits", LAST, "limit_anchor",
                        {part("limit_anchor"), part("large"), part("far"), part("sum"),
                         part("source_overflow", false, true), part("end_overflow", false, true),
                         part("origin_overflow", false, true), part("final_fits", false, true)}))
            return;

        if (!map("override_anchor", {{"vetoed", {1, 0}, "any", true},
                                     {"near", {2, 1}, "any", true},
                                     {"wrapped_near", {130, 1}, "any", true}}) ||
            !map("vetoed", {{"vetoed", {0, 0}}}) || !map("near", {{"near", {0, 0}}}) ||
            !map("wrapped_near", {{"wrapped_near", {0, 0}}}) ||
            !definition("connector_override", 200, "override_anchor",
                        {part("override_anchor", true), part("vetoed", true), part("near"),
                         part("wrapped_near")}) ||
            !definition("connector_blocked", 200, "override_anchor", {part("override_anchor")}))
            return;
        if (!map("edge_anchor", {{"edge", {1, 0}, "any", true}}, {}, true) ||
            !map("edge_child", {{"edge", {0, 0}}}, {2, 0}) ||
            !map("edge_alias", {{"edge", {0, 0}}}, {127, 0}) ||
            !definition("edge_dungeon", 200, "edge_anchor",
                        {part("edge_anchor", true), part("edge_child")}) ||
            !definition("alias_dungeon", 200, "edge_anchor",
                        {part("edge_anchor", true), part("edge_alias")}))
            return;
        if (!map("occupied_anchor", {{"left", {-1, 0}, "any", true},
                                     {"right", {1, 0}, "any", true},
                                     {"backtrack", {2, 0}, "any", true},
                                     {"adjacent", {3, 0}, "any", true}}) ||
            !map("occupied_left", {{"left", {}}}, {}, false, {{1, 0}}) ||
            !map("occupied_right", {{"right", {}}}) ||
            !map("occupied_backtrack", {{"backtrack", {}}}, {}, false, {{-1, 0}}) ||
            !map("occupied_adjacent", {{"adjacent", {}}}) ||
            !definition("connector_occupied", 10, "occupied_anchor",
                        {part("occupied_anchor"), part("occupied_left"), part("occupied_right"),
                         part("occupied_backtrack"), part("occupied_adjacent")}))
            return;
        auto weighted = part("draw_high");
        weighted["chance"] = 2.5f;
        if (!map("draw_anchor", {{"draw", {3, 0}, "any", true}}) ||
            !map("draw_collision", {{"draw", {}}}, {-3, 0}) || !map("draw_low", {{"draw", {}}}) ||
            !map("draw_high", {{"draw", {}}}, {1, 0}) ||
            !definition("connector_equal", 10, "draw_anchor",
                        {part("draw_anchor"), part("draw_collision"), part("draw_low"),
                         part("draw_high")}) ||
            !definition("connector_weighted", 10, "draw_anchor",
                        {part("draw_anchor"), part("draw_collision"), part("draw_low"), weighted}))
            return;
        auto const tileCount = tileProperties.size();
        if (!put("connector_test_tiles.json",
                 JsonObject{{"tilecount", tileCount},
                            {"tileproperties", std::move(tileProperties)}}))
            return;

        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        if (!check_result(fixture, root, "open connector test root"))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!check_result(fixture, storage, "create connector test world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U{128, 128}, std::move(*storage));
        if (!check_result(fixture, world, "create connector test world"))
            return;
        auto closeWorld = make_scope_exit(
            [&] { check_result(fixture, (*world)->close(), "close connector test world"); });
        auto generate =
            [&](RecordingConnectorWorld& facade, String const& name, Vec2I surface,
                bool force =
                    true) -> std::expected<std::optional<DungeonBuildResult>, StarException> {
            auto generator = DungeonGenerator::create(**root, name, 43, 0.0f, 41);
            if (!generator)
                return std::unexpected(std::move(generator.error()));
            return generator->generate(facade, surface, false, force);
        };

        auto expectPainted = [&](String const& name, Vec2I surface, Set<Vec2I> const& expected) {
            RecordingConnectorWorld facade(**world);
            auto result = generate(facade, name, surface);
            if (!check_result(fixture, result, name.utf8()) ||
                !fixture.check(result->has_value(), name.utf8() + ": place a dungeon"))
                return;
            fixture.check((**result).modifiedTiles == expected,
                          name.utf8() + ": return exactly the accepted placement tiles");
            fixture.check(facade.dungeonIds == expected,
                          name.utf8() + ": write raw accepted dungeon ID positions");
        };
        expectPainted("connector_radius_one", {10, 11}, {{10, 10}, {11, 11}, {10, 11}});
        expectPainted("connector_radius_negative", {10, 11}, {{10, 10}});
        expectPainted("connector_limits", {FIRST, 1}, {{FIRST, 0}, {-1, 1}, {FIRST, 6}});
        // A second layer collides first with the anchor at (-1,7), then with
        // the newly placed (0,7). Other tiles in both blocks must remain free.
        expectPainted("connector_occupied", {-1, 8}, {{-1, 7}, {0, 7}, {2, 7}});

        // Compare forced placement against the original ordered roulette,
        // including draws that first select the part overlapping the anchor.
        for (String const& name : std::array<String, 2>{"connector_equal", "connector_weighted"}) {
            bool retried = false;
            for (std::uint64_t seed = 1; seed <= 16; ++seed) {
                auto generator = DungeonGenerator::create(**root, name, seed, 0, 41);
                if (!check_result(fixture, generator, "create draw generator"))
                    return;
                auto graph = generator->definition();
                if (!check_result(fixture, graph, "load draw graph"))
                    return;
                auto const& parts = graph->get().parts();
                auto const& anchor = *parts.find("draw_anchor")->second;
                std::vector<std::reference_wrapper<dungeon::Part const>> remaining;
                for (auto const& [partName, candidate] : parts)
                    if (partName != anchor.name())
                        remaining.push_back(std::cref(*candidate));
                RandomSource random(seed);
                Vec2I const origin{20, 20};
                Vec2I selected;
                do {
                    float distribution = 0;
                    for (auto candidate : remaining)
                        distribution += candidate.get().chance();
                    float pick = random.uniform_float() * distribution;
                    auto choice = remaining.begin();
                    while (choice + 1 != remaining.end() && (pick -= choice->get().chance()) > 0)
                        ++choice;
                    selected = origin + Vec2I{3, 0} + choice->get().occupied_offsets().front();
                    remaining.erase(choice);
                    retried |= selected == origin;
                } while (selected == origin);

                RecordingConnectorWorld facade(**world);
                dungeon::DungeonGeneratorWriter writer(**root, facade, {}, {});
                auto result = generator->build_dungeon(anchor, origin, writer, true);
                if (!check_result(fixture, result, "draw from connector options"))
                    return;
                fixture.check(result->modifiedTiles == Set<Vec2I>{origin, selected},
                              name.utf8() + ": preserve seeded draw order after rejection");
            }
            fixture.check(retried, name.utf8() + ": exercise a rejected first draw");
        }

        RecordingConnectorWorld invalid(**world);
        fixture.check(!generate(invalid, "connector_radius_one", {LAST, 11}),
                      "reject the overflowing exclusive root bound");
        fixture.check(!generate(invalid, "connector_radius_one", {10, FIRST}),
                      "reject the underflowing root vertical shift");
        fixture.check(invalid.calls.empty(), "coordinate errors precede all facade calls");

        using enum FacadeCall;
        Vec2I const base{-1, 20};
        Vec2I const near{1, 21};
        Vec2I const far{129, 21};
        RecordingConnectorWorld blocked(**world);
        blocked.blocked = base;
        auto rejected = generate(blocked, "connector_blocked", {-1, 21}, false);
        if (!check_result(fixture, rejected, "try ordinary anchor on an occupied tile"))
            return;
        fixture.check(!rejected->has_value(),
                      "ordinary anchor cannot overwrite an existing dungeon tile");
        fixture.check(blocked.calls == std::vector<RecordedCall>{{Probe, base}},
                      "ordinary anchor stops at its occupied tile probe");
        for (bool force : {false, true}) {
            RecordingConnectorWorld facade(**world);
            facade.blocked = base;
            auto placed = generate(facade, "connector_override", {-1, 21}, force);
            auto const mode = force ? "forced override placement" : "ordinary override placement";
            if (!check_result(fixture, placed, mode) || !fixture.check(placed->has_value(), mode))
                return;
            std::vector<RecordedCall> expected{{Clear, base}};
            for (auto position : {near, far}) {
                if (!force)
                    expected.insert(expected.end(), {{Probe, position}, {Probe, position}});
                expected.emplace_back(Clear, position);
            }
            expected.insert(expected.end(), {{Mark, base}, {Mark, near}, {Mark, far}});
            fixture.check(facade.calls == expected,
                          force ? "forced placement preserves clear and mark order without probes"
                                : "override anchor skips probes; connected candidates preserve "
                                  "probe, clear and mark order");
            fixture.check((**placed).modifiedTiles == Set<Vec2I>{base, near, far},
                          "override candidate stays rejected and both raw endpoints place");
            fixture.check(facade.dungeonIds == (**placed).modifiedTiles,
                          "dungeon IDs retain raw coordinates");
            fixture.check(facade.clearPositions ==
                              std::vector<Set<Vec2I>>{{{127, 20}}, {near}, {near}},
                          "entity clear positions wrap by world width");
            fixture.check(facade.painted == Set<Vec2I>{{127, 20}, near},
                          "painting wraps by world width");
            fixture.check(facade.liquidsCleared == facade.painted,
                          "solid paint clears liquids at wrapped tiles");
        }

        if (!check_result(fixture, (*world)->generate_region({{126, 116}, {132, 128}}),
                          "generate seam tiles for owner probes"))
            return;
        MicroDungeonFactory factory(**root);
        DungeonGeneratorWorld live(**world, false);
        auto draw = [&](String const& name, RectI bounds,
                        dungeon::PrepareFootprint const& prepare) {
            return factory.generate(bounds, name, {-1, bounds.y_min() + 1}, 43, 0, **world,
                                    prepare);
        };
        RectI const seam{{-1, 120}, {3, 121}};
        RectI const anchorArea{{-1, 120}, {1, 121}};
        RectI const childArea{{0, 120}, {3, 121}};
        std::vector<RectI> prepared;
        auto before = WorldReplayAccess::metadata(**world);
        if (!check_result(fixture, before, "capture player start before probing"))
            return;
        auto failed = draw("edge_dungeon", seam,
                           [&](RectI const& area) -> std::expected<bool, StarException> {
                               prepared.push_back(area);
                               if (area == childArea)
                                   return std::unexpected(StarException("unavailable terrain"));
                               return true;
                           });
        fixture.check(!failed && prepared == std::vector<RectI>{anchorArea, childArea},
                      "prepare unwrapped outlier layers and propagate a connector load failure");
        auto after = WorldReplayAccess::metadata(**world);
        fixture.check(after && *after == *before,
                      "connector failure cannot publish the anchor's player start");
        fixture.check(live.get_dungeon_id_at({127, 120}) == NO_DUNGEON_ID &&
                          live.get_dungeon_id_at({2, 120}) == NO_DUNGEON_ID,
                      "failed connector probing does not flush any piece");

        auto vetoed =
            draw("edge_dungeon", seam, [&](RectI const& area) { return area != childArea; });
        fixture.check(vetoed && *vetoed && (**vetoed).modifiedTiles == Set<Vec2I>{{-1, 120}} &&
                          live.get_dungeon_id_at({2, 120}) == NO_DUNGEON_ID,
                      "a sealed child footprint vetoes that entire option");
        auto allow = [](RectI const&) { return true; };
        if (!check_result(fixture, live.set_dungeon_id_at({127, 120}, CONSTRUCTION_DUNGEON_ID),
                          "mark player construction under an overdrawable brush"))
            return;
        auto protectedTile = draw("edge_dungeon", seam, allow);
        fixture.check(protectedTile && !*protectedTile &&
                          live.get_dungeon_id_at({127, 120}) == CONSTRUCTION_DUNGEON_ID,
                      "override and overdraw cannot replace player construction at the seam");
        auto alias = draw("alias_dungeon", {{-1, 122}, {128, 123}}, allow);
        fixture.check(alias && *alias && (**alias).modifiedTiles == Set<Vec2I>{{-1, 122}},
                      "a connector cannot reach a second copy of the anchor's physical tile");
        auto clipped = draw("edge_dungeon", {{-1, 124}, {2, 125}}, allow);
        fixture.check(clipped && *clipped && (**clipped).modifiedTiles == Set<Vec2I>{{-1, 124}} &&
                          live.get_dungeon_id_at({2, 124}) == NO_DUNGEON_ID,
                      "a child paint offset on the exclusive owner edge cannot slip through");
        prepared.clear();
        auto shifted = draw("edge_dungeon", {{-1, 126}, {3, 132}}, [&](RectI const& area) {
            prepared.push_back(area);
            return area.y_min() != 126;
        });
        fixture.check(shifted && *shifted &&
                          (**shifted).modifiedTiles == Set<Vec2I>{{-1, 127}, {2, 127}} &&
                          live.get_dungeon_id_at({2, 127}) == BIOME_MICRO_DUNGEON_ID,
                      "the next approved shift places both pieces across the seam");
        fixture.check(prepared == std::vector<RectI>{{{-1, 126}, {1, 127}},
                                                     {{-1, 127}, {1, 128}},
                                                     {{0, 127}, {3, 128}}},
                      "do not prepare lanes beyond the world ceiling or pad event bounds");
    });

const GameTestRegistration CONNECTOR_METADATA(
    "DungeonConnectorTest", "DefinitionPlacementIntegersAreCheckedBeforeNarrowing",
    [](GameTest& fixture) {
        constexpr auto FIRST = std::numeric_limits<int>::min();
        constexpr auto LAST = std::numeric_limits<int>::max();
        auto spawnRule = [](std::int64_t count) {
            return dungeon::MaxSpawnCountRule::create(JsonArray{"maxSpawnCount", JsonArray{count}});
        };
        auto limit = spawnRule(LAST);
        fixture.check(limit && (*limit)->allow_spawn_count(LAST - 1) &&
                          !(*limit)->allow_spawn_count(LAST),
                      "preserve maximum spawn count");
        fixture.check(!spawnRule(std::int64_t{LAST} + 1) && !spawnRule(std::int64_t{FIRST} - 1),
                      "reject unrepresentable spawn counts");
        JsonObject const metadata{{"name", "connector_test_integer_limits"},
                                  {"species", "human"},
                                  {"anchor", JsonArray{}},
                                  {"maxRadius", FIRST},
                                  {"maxParts", -1},
                                  {"extendSurfaceFreeSpace", LAST}};
        auto makeDefinition = [&](JsonObject const& fields) {
            return DungeonDefinition::create(fixture.root(),
                                             JsonObject{{"metadata", fields},
                                                        {"parts", JsonArray{}}},
                                             "/");
        };
        auto valid = makeDefinition(metadata);
        if (!check_result(fixture, valid, "load in-range placement metadata"))
            return;
        fixture.check((*valid)->max_radius() == FIRST, "preserve minimum signed radius");
        fixture.check((*valid)->max_parts() == -1, "preserve negative maxParts");
        fixture.check((*valid)->extend_surface_free_space() == LAST,
                      "preserve maximum surface extension");
        for (String const& key :
             std::array<String, 3>{"maxRadius", "maxParts", "extendSurfaceFreeSpace"}) {
            auto fields = metadata;
            for (auto value :
                 {static_cast<std::int64_t>(FIRST) - 1, static_cast<std::int64_t>(LAST) + 1}) {
                fields[key] = value;
                auto invalid = makeDefinition(fields);
                if (!fixture.check(!invalid,
                                   key.utf8() + ": reject out-of-range placement metadata"))
                    return;
                fixture.check(std::string_view(invalid.error().what()).contains(key.utf8()),
                              "metadata error identifies the overflowing field");
            }
        }
    });

}  // namespace
