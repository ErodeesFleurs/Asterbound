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

const GameTestRegistration connector_candidates(
    "DungeonConnectorTest", "PrisonBucketsMatchOrderedFullScan", [](GameTest& fixture) {
        auto definitions = fixture.root().dungeon_definitions();
        if (!check_result(fixture, definitions, "load dungeon definitions"))
            return;
        auto definition = (*definitions)->get("humanprison");
        if (!check_result(fixture, definition, "load humanprison"))
            return;

        struct Entry {
            std::reference_wrapper<Dungeon::Connector const> connection;
            bool forward_only;
        };
        std::vector<Entry> full_scan;
        for (auto const& [name, part] : (*definition)->parts()) {
            std::size_t index = 0;
            auto visited = part->for_each_tile(
                [&](Vec2I pos, Dungeon::Tile const& tile) -> std::expected<bool, StarException> {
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
                    full_scan.push_back({std::cref(connection), tile.connector->forward_only});
                    return false;
                });
            if (!check_result(fixture, visited, "visit part tiles"))
                return;
            if (!fixture.check(index == part->connections().size(),
                               name.utf8() + ": visit every part connector"))
                return;
        }

        bool saw_multiple_matches = false;
        bool saw_direction_mismatch = false;
        Dungeon::ConnectorCandidates indexed;
        for (auto source : full_scan) {
            auto const& connector = source.connection.get();
            auto found = (*definition)->find_connectable_parts(connector, indexed);
            if (!check_result(fixture, found, "find ordered connector candidates"))
                return;
            auto source_step = connector.position_adjustment();
            std::size_t matched = 0;
            for (auto entry : full_scan) {
                auto const& candidate = entry.connection.get();
                if (candidate.part().does_not_connect_to(connector.part()) || entry.forward_only ||
                    candidate.value() != connector.value())
                    continue;
                auto candidate_step = candidate.position_adjustment();
                if (source_step != Vec2I(0, 0) && candidate_step != Vec2I(0, 0) &&
                    candidate_step != -source_step) {
                    saw_direction_mismatch = true;
                    continue;
                }
                if (!fixture.check(matched < indexed.size(),
                                   "ordered lookup contains each full-scan candidate"))
                    return;
                fixture.check(&indexed[matched++].get() == &candidate,
                              "candidate identity and order match the full scan");
            }
            fixture.check(matched == indexed.size(), "ordered lookup has no extra candidates");
            saw_multiple_matches |= matched > 1;
        }
        fixture.check(saw_multiple_matches, "exercise sources with multiple eligible candidates");
        fixture.check(saw_direction_mismatch, "exercise direction mismatch filtering");
        if (!fixture.check(!full_scan.empty(), "find at least one prison connector"))
            return;
        auto first = full_scan.front().connection;
        Dungeon::Connector const missing(first.get().part(), "connector-test-missing-value", false,
                                         Dungeon::Direction::Any, {});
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
        return blocked == pos ? 41 : no_dungeon_id;
    }

    std::expected<void, StarException>
    clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions, bool) override {
        calls.emplace_back(FacadeCall::Clear, bounds.min());
        clear_positions.push_back(positions);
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
        liquids_cleared.add(pos);
        return {};
    }

    std::expected<void, StarException> set_dungeon_id_at(Vec2I const& pos, DungeonId) override {
        dungeon_ids.add(pos);
        return {};
    }

    std::optional<Vec2I> blocked;
    std::vector<RecordedCall> calls;
    std::vector<Set<Vec2I>> clear_positions;
    Set<Vec2I> painted;
    Set<Vec2I> liquids_cleared;
    Set<Vec2I> dungeon_ids;
};

struct ConnectorTile {
    String value;
    Vec2I offset;
    String direction = "any";
    bool outward_only = false;
};

const GameTestRegistration connector_placement(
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
        JsonObject tile_properties{{"0", JsonObject{{"front", "dirt"}}}};
        auto map = [&](String const& name, std::initializer_list<ConnectorTile> connectors,
                       Vec2I paint = {}) {
            auto layer = [](Vec2I pos, std::size_t gid) {
                return JsonObject{{"type", "tilelayer"},
                                  {"name", "front"},
                                  {"width", 1},
                                  {"height", 1},
                                  {"x", pos.x()},
                                  {"y", -static_cast<std::int64_t>(pos.y())},
                                  {"data", JsonArray{gid}}};
            };
            JsonArray layers{layer(paint, 1)};
            for (auto const& connector : connectors) {
                auto const index = tile_properties.size();
                tile_properties[String(std::to_string(index))] =
                    JsonObject{{"connector", connector.value},
                               {"connectDirection", connector.direction},
                               {"connectForwardOnly",
                                std::string_view(connector.outward_only ? "true" : "false")}};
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
        auto part = [](String const& name, bool always = false, bool ignore_maximum = false) {
            JsonArray rules;
            if (ignore_maximum)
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
        JsonArray const radius_parts{part("radius_anchor"), part("diagonal"), part("shell"),
                                     part("zero")};
        if (!definition("connector_radius_one", 1, "radius_anchor", radius_parts) ||
            !definition("connector_radius_negative", -1, "radius_anchor", radius_parts))
            return;

        constexpr int first = std::numeric_limits<int>::min();
        constexpr int last = std::numeric_limits<int>::max();
        if (!map("limit_anchor", {{"large", {last, 1}, "any", true},
                                  {"far", {last, 2}, "any", true},
                                  {"sum", {last, last}, "any", true},
                                  {"source_overflow", {-2, 3}, "any", true},
                                  {"end_overflow", {0, 4}, "right", true},
                                  {"origin_overflow", {0, 5}, "any", true},
                                  {"final_fits", {0, 6}, "left", true}}) ||
            !map("large", {{"large", {0, 0}}}) || !map("far", {{"far", {-last, 0}}}) ||
            !map("sum", {{"sum", {0, 0}}}) ||
            !map("source_overflow", {{"source_overflow", {2, 0}}}) ||
            !map("end_overflow", {{"end_overflow", {-3, 0}, "left"}}) ||
            !map("origin_overflow", {{"origin_overflow", {2, 0}}}) ||
            !map("final_fits", {{"final_fits", {1, 0}, "right"}}) ||
            !definition("connector_limits", last, "limit_anchor",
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
        auto const tile_count = tile_properties.size();
        if (!put("connector_test_tiles.json",
                 JsonObject{{"tilecount", tile_count},
                            {"tileproperties", std::move(tile_properties)}}))
            return;

        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile.reset();
        settings.logDirectory.reset();
        settings.logFile.reset();
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!check_result(fixture, root, "open connector test root"))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!check_result(fixture, storage, "create connector test world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U{128, 128}, *storage);
        if (!check_result(fixture, world, "create connector test world"))
            return;
        auto close_world = make_scope_exit(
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

        auto expect_painted = [&](String const& name, Vec2I surface, Set<Vec2I> const& expected) {
            RecordingConnectorWorld facade(**world);
            auto result = generate(facade, name, surface);
            if (!check_result(fixture, result, name.utf8()) ||
                !fixture.check(result->has_value(), name.utf8() + ": place a dungeon"))
                return;
            fixture.check((**result).modified_tiles == expected,
                          name.utf8() + ": return exactly the accepted placement tiles");
            fixture.check(facade.dungeon_ids == expected,
                          name.utf8() + ": write raw accepted dungeon ID positions");
        };
        expect_painted("connector_radius_one", {10, 11}, {{10, 10}, {11, 11}, {10, 11}});
        expect_painted("connector_radius_negative", {10, 11}, {{10, 10}});
        expect_painted("connector_limits", {first, 1}, {{first, 0}, {-1, 1}, {first, 6}});

        RecordingConnectorWorld invalid(**world);
        fixture.check(!generate(invalid, "connector_radius_one", {last, 11}),
                      "reject the overflowing exclusive root bound");
        fixture.check(!generate(invalid, "connector_radius_one", {10, first}),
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
            fixture.check((**placed).modified_tiles == Set<Vec2I>{base, near, far},
                          "override candidate stays rejected and both raw endpoints place");
            fixture.check(facade.dungeon_ids == (**placed).modified_tiles,
                          "dungeon IDs retain raw coordinates");
            fixture.check(facade.clear_positions ==
                              std::vector<Set<Vec2I>>{{{127, 20}}, {near}, {near}},
                          "entity clear positions wrap by world width");
            fixture.check(facade.painted == Set<Vec2I>{{127, 20}, near},
                          "painting wraps by world width");
            fixture.check(facade.liquids_cleared == facade.painted,
                          "solid paint clears liquids at wrapped tiles");
        }
    });

const GameTestRegistration connector_metadata(
    "DungeonConnectorTest", "DefinitionPlacementIntegersAreCheckedBeforeNarrowing",
    [](GameTest& fixture) {
        constexpr auto first = std::numeric_limits<int>::min();
        constexpr auto last = std::numeric_limits<int>::max();
        JsonObject const metadata{{"name", "connector_test_integer_limits"},
                                  {"species", "human"},
                                  {"anchor", JsonArray{}},
                                  {"maxRadius", first},
                                  {"maxParts", -1},
                                  {"extendSurfaceFreeSpace", last}};
        auto make_definition = [&](JsonObject const& fields) {
            return DungeonDefinition::create(fixture.root(),
                                             JsonObject{{"metadata", fields},
                                                        {"parts", JsonArray{}}},
                                             "/");
        };
        auto valid = make_definition(metadata);
        if (!check_result(fixture, valid, "load in-range placement metadata"))
            return;
        fixture.check((*valid)->max_radius() == first, "preserve minimum signed radius");
        fixture.check((*valid)->max_parts() == -1, "preserve negative maxParts");
        fixture.check((*valid)->extend_surface_free_space() == last,
                      "preserve maximum surface extension");
        for (String const& key :
             std::array<String, 3>{"maxRadius", "maxParts", "extendSurfaceFreeSpace"}) {
            auto fields = metadata;
            for (auto value :
                 {static_cast<std::int64_t>(first) - 1, static_cast<std::int64_t>(last) + 1}) {
                fields[key] = value;
                auto invalid = make_definition(fields);
                if (!fixture.check(!invalid,
                                   key.utf8() + ": reject out-of-range placement metadata"))
                    return;
                fixture.check(std::string_view(invalid.error().what()).contains(key.utf8()),
                              "metadata error identifies the overflowing field");
            }
        }
    });

}  // namespace
