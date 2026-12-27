#include <cstdio>
import std;
import star.celestial_coordinate;
import star.celestial_database;
import star.celestial_parameters;
import star.file;
import star.format;
import star.generation_profile;
import star.io_device;
import star.json;
import star.logging;
import star.material_types;
import star.native_runtime;
import star.numeric_option;
import star.option_parser;
import star.output_proxy;
import star.random;
import star.rect;
import star.root;
import star.root_loader;
import star.sky_parameters;
import star.string;
import star.vector;
import star.version_option_parser;
import star.world_parameters;
import star.world_server;
import star.world_template;

using namespace Star;

namespace {
using generation::Clock;

double ms(Clock::duration elapsed) {
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

// Compare the same serialized planet on both sampling versions. Do this
// instead of creating a server: it must not warm a timed generation run.
std::expected<void, StarException> check_terrain(Root& root, WorldTemplate const& planet) {
    auto store = planet.store();
    if (!store)
        return std::unexpected(std::move(store.error()));
    auto previous = store->set("terrainSamplingVersion", 0);
    if (!previous)
        return std::unexpected(std::move(previous.error()));
    auto legacy = WorldTemplate::create(root, *previous);
    auto current = WorldTemplate::create(root, *store);
    if (!legacy || !current)
        return std::unexpected(!legacy ? std::move(legacy.error()) : std::move(current.error()));

    (*current)->enable_sampling_profile();
    auto size = planet.size();
    int surface = static_cast<int>(planet.surface_level());
    int low = std::max(0, surface - 128);
    int high = std::min(static_cast<int>(size[1]), surface + 128);
    unsigned width = std::min(32u, size[0] / 8);
    if (!width || low >= high)
        return std::unexpected(StarException("No terrain comparison window"));
    std::size_t tiles = 0, changed = 0, biomeChanges = 0, materialChanges = 0;
    std::size_t oldCaves = 0, newCaves = 0, oldOres = 0, newOres = 0;
    std::size_t caveChanges = 0, oreChanges = 0;
    int maxHeightDelta = 0;
    auto ores = [](WorldTemplate::BlockInfo const& block) {
        return int(block.foregroundMod != NO_MOD_ID) + int(block.backgroundMod != NO_MOD_ID);
    };
    for (int band = 0; band != 8; ++band) {
        WorldTemplate::BlockSampler before(**legacy), after(**current);
        int start = static_cast<int>(std::uint64_t(size[0]) * band / 8) - int(width / 2);
        for (int x = start; x < start + int(width); ++x) {
            int oldTop = low - 1, newTop = low - 1;
            for (int y = low; y < high; ++y) {
                auto a = before.block_info(x, y);
                auto b = after.block_info(x, y);
                if (!a || !b)
                    return std::unexpected(!a ? std::move(a.error()) : std::move(b.error()));
                ++tiles;
                if (a->terrain)
                    oldTop = y;
                if (b->terrain)
                    newTop = y;
                changed += a->terrain != b->terrain;
                biomeChanges += a->blockBiomeIndex != b->blockBiomeIndex ||
                                a->environmentBiomeIndex != b->environmentBiomeIndex ||
                                a->biomeTransition != b->biomeTransition;
                materialChanges += a->foreground != b->foreground || a->background != b->background;
                caveChanges += a->foregroundCave != b->foregroundCave ||
                               a->backgroundCave != b->backgroundCave;
                oreChanges += a->foregroundMod != b->foregroundMod ||
                              a->backgroundMod != b->backgroundMod;
                oldCaves += a->foregroundCave;
                newCaves += b->foregroundCave;
                oldOres += ores(*a);
                newOres += ores(*b);
            }
            maxHeightDelta = std::max(maxHeightDelta, std::abs(newTop - oldTop));
        }
    }
    auto stats = (*current)->take_sampling_stats();
    return Star::print(
        "terrain_check,tiles,{},terrain_changes,{},biome_changes,{},material_changes,{},"
        "max_top_delta,{},old_caves,{},new_caves,{},old_ores,{},new_ores,{},"
        "cave_changes,{},ore_changes,{},sparse_contributions,{},nodes,{}\n",
        tiles, changed, biomeChanges, materialChanges, maxHeightDelta, oldCaves, newCaves,
        oldOres, newOres, caveChanges, oreChanges, stats.density8 + stats.density4 + stats.density2,
        stats.densityNodes);
}

std::expected<void, StarException> report(std::string_view phase, Clock::duration elapsed,
                                          WorldTemplate& world) {
    auto const& profile = *generation::gProfile;
    constexpr std::array NAMES{"dungeons", "spawn_search", "spawn_region", "base",
                               "micro",    "liquid",       "finalize",     "population"};
    static_assert(NAMES.size() == std::size_t(generation::Stage::Count));
    if (auto written = Star::print("phase,{},total_ms,{},other_ms,{},attempts,{},placed,{}\n",
                                   phase, ms(elapsed), ms(elapsed - profile.accounted),
                                   profile.attempts, profile.placed);
        !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = Star::print(
            "footprint,{},base_tiles,{},border_tiles,{},liquid_sources,{},liquid_skipped,{},"
            "base_runs,{}\n",
            phase, profile.baseTiles, profile.borderTiles, profile.liquidSources,
            profile.liquidSkipped, profile.baseRuns);
        !written)
        return std::unexpected(std::move(written.error()));
    for (std::size_t i = 0; i < NAMES.size(); ++i) {
        auto const& timing = profile.timings[i];
        if (auto written = Star::print("stage,{},{},{},{},{}\n", phase, NAMES[i], timing.calls,
                                       ms(timing.inclusive), ms(timing.self));
            !written)
            return std::unexpected(std::move(written.error()));
    }
    if (generation::gDetails) {
        auto terrain = world.take_sampling_stats();
        if (auto written = Star::
                print("terrain_cache,{},requests,{},hits,{},lookups,{},allocations,{},contended,{},"
                      "wait_ms,{},resident_bytes,{},capacity_bytes,{}\n",
                      phase, terrain.requests, terrain.hits, terrain.lookups, terrain.allocations,
                      terrain.contended, ms(terrain.wait), terrain.residentBytes,
                      terrain.capacityBytes);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::
                print("terrain_samples,{},weighting_ms,{},terrain_ms,{},caves_ms,{},materials_ms,{}"
                      ","
                      "weighting_calls,{},weighting_hits,{},vertical_hits,{},horizontal_hits,{}\n",
                      phase, ms(terrain.weighting), ms(terrain.terrain), ms(terrain.caves),
                      ms(terrain.materials), terrain.weightingCalls, terrain.weightingHits,
                      terrain.verticalHits, terrain.horizontalHits);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::print(
                "terrain_density,{},stride8,{},stride4,{},stride2,{},exact,{},nodes,{},"
                "air,{},rock,{},rechecks,{}\n",
                phase, terrain.density8, terrain.density4, terrain.density2, terrain.density1,
                terrain.densityNodes, terrain.airTiles, terrain.rockTiles, terrain.densityRechecks);
            !written)
            return std::unexpected(std::move(written.error()));
        constexpr std::array DETAILS{"lookup",
                                     "read",
                                     "parse",
                                     "anchor",
                                     "assembly",
                                     "collision",
                                     "rules",
                                     "part",
                                     "paint",
                                     "flush",
                                     "region",
                                     "blend",
                                     "cache_clear",
                                     "background_mods",
                                     "foreground",
                                     "objects",
                                     "actors",
                                     "container_create",
                                     "container_init",
                                     "register",
                                     "lua",
                                     "tile_ids",
                                     "sample",
                                     "sort",
                                     "trials",
                                     "replace",
                                     "world_bindings",
                                     "actor_decode",
                                     "actor_create"};
        constexpr std::array LUA_DETAILS{"context", "scripts",  "cache", "cache_miss", "inherited",
                                         "setup",   "explicit", "world", "sb",         "root",
                                         "threads", "init",     "absent"};
        static_assert(DETAILS.size() == std::size_t(generation::Detail::LuaContext));
        static_assert(DETAILS.size() + LUA_DETAILS.size() ==
                      std::size_t(generation::Detail::Count));
        auto& details = *generation::gDetails;
        for (auto stage : generation::Details::STAGES) {
            auto const& timings = details.timings(stage);
            auto name = NAMES[std::size_t(stage)];
            auto other = profile.timings[std::size_t(stage)].self;
            for (std::size_t i = 0; i < DETAILS.size(); ++i) {
                auto const& timing = timings[i];
                if (!timing.calls)
                    continue;
                auto self = timing.self;
                if (i == std::size_t(generation::Detail::Lua)) {
                    // Preserve the component subtotal used by existing stage reports.
                    for (std::size_t j = 0; j < LUA_DETAILS.size(); ++j) {
                        auto const& child = timings[DETAILS.size() + j];
                        if (!child.calls)
                            continue;
                        self += child.self;
                        if (auto written = Star::print("lua_detail,{},{},{},{},{},{}\n", phase,
                                                       name, LUA_DETAILS[j], child.calls,
                                                       ms(child.inclusive), ms(child.self));
                            !written)
                            return std::unexpected(std::move(written.error()));
                    }
                    if (auto written =
                            Star::print("lua_other,{},{},{}\n", phase, name, ms(timing.self));
                        !written)
                        return std::unexpected(std::move(written.error()));
                }
                other -= self;
                if (auto written =
                        Star::print("detail,{},{},{},{},{},{}\n", phase, name, DETAILS[i],
                                    timing.calls, ms(timing.inclusive), ms(self));
                    !written)
                    return std::unexpected(std::move(written.error()));
            }
            if (auto written = Star::print("detail_other,{},{},{}\n", phase, name, ms(other));
                !written)
                return std::unexpected(std::move(written.error()));
        }
        if (auto written = Star::print("micro_trials,{},candidates,{},attempts,{},placed,{}\n",
                                       phase, details.candidates, details.attempts, details.placed);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written =
                Star::print("micro_shifts,{},in_bounds,{},filtered,{},validated,{}\n", phase,
                            details.inBounds, details.filtered, details.validated);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::print("decoration_candidates,{},{}\n", phase, details.decorations);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = Star::print("dungeon_actors,{},deferred,{},activated,{}\n", phase,
                                       details.deferredActors, details.activatedActors);
            !written)
            return std::unexpected(std::move(written.error()));
        if (auto written =
                Star::print("dungeon_actor_peaks,{},self_ms,{},create_ms,{},lua_ms,{}\n", phase,
                            ms(details.actorPeak), ms(details.actorCreatePeak),
                            ms(details.actorLuaPeak));
            !written)
            return std::unexpected(std::move(written.error()));
        generation::gDetails.reset();
    }
    generation::gProfile.reset();
    return {};
}
}  // namespace

[[nodiscard]]
static std::expected<void, StarException> run(std::span<String const> argv) {
    auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, false, {}});
    if (!loader)
        return std::unexpected(std::move(loader.error()));
    auto& rootLoader = *loader;
    using Parameter = std::pair<std::string_view, std::string_view>;
    for (auto [key, help] : {Parameter{"coordinate", "celestial coordinate instead of a fixture"},
                             {"planet", "small terrestrial planet type (default garden)"},
                             {"seed", "fixture seed (default 1234)"},
                             {"route", "surface or random (default surface)"},
                             {"detail", "terrain and dungeon breakdown: 0 (default) or 1"},
                             {"terraincheck", "compare legacy and current surface bands instead: 0 or 1"},
                             {"regions", "number of requests (default 16, zero for creation only)"},
                             {"regionsize", "request width and height (default 32)"},
                             {"reportevery", "requests per progress report (default 20)"}}) {
        if (auto added = rootLoader.add_parameter(key, key, OptionParser::Optional, help); !added)
            return std::unexpected(std::move(added.error()));
    }
    auto initialized = rootLoader.command_init_or_die(argv);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto& [root, options] = *initialized;

    if (auto written = Star::print("Fully loading root..."); !written)
        return std::unexpected(std::move(written.error()));
    auto loaded = root->fully_load();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto written = Star::print(" done\n"); !written)
        return std::unexpected(std::move(written.error()));

    auto detail = numeric_option(options, "detail", 0u, EmptyParameterList::Reject);
    if (!detail || *detail > 1)
        return std::unexpected(StarException("Expected -detail 0 or 1"));
    auto terrainCheck = numeric_option(options, "terraincheck", 0u, EmptyParameterList::Reject);
    if (!terrainCheck || *terrainCheck > 1)
        return std::unexpected(StarException("Expected -terraincheck 0 or 1"));
    auto regions = numeric_option(options, "regions", 16u, EmptyParameterList::Reject);
    auto size = numeric_option(options, "regionsize", 32u, EmptyParameterList::Reject);
    auto interval = numeric_option(options, "reportevery", 20u, EmptyParameterList::Reject);
    auto seed = numeric_option(options, "seed", std::uint64_t{1234}, EmptyParameterList::Reject);
    if (!regions || !size || !interval || !seed)
        return std::unexpected(!regions    ? regions.error()
                               : !size     ? size.error()
                               : !interval ? interval.error()
                                           : seed.error());
    if (!*size || !*interval)
        return std::unexpected(StarException("regionsize and reportevery must be positive"));
    auto route = options.first_parameter("route");
    bool random = route && route->get() == "random";
    if (route && !random && route->get() != "surface")
        return std::unexpected(StarException("Expected -route surface or random"));

    auto storage = File::ephemeral_file(root->random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto planet = options.first_parameter("planet");
    auto coordinate = options.first_parameter("coordinate");
    if (coordinate && (planet || options.first_parameter("seed")))
        return std::unexpected(StarException("-coordinate supplies its own planet and seed"));
    auto parametersStart = Clock::now();
    std::shared_ptr<VisitableWorldParameters const> parameters;
    if (coordinate) {
        auto parsed = CelestialCoordinate::create(Json(coordinate->get()));
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        auto database = CelestialMasterDatabase::create(*root);
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto body = (*database)->parameters(*parsed);
        if (!body)
            return std::unexpected(std::move(body.error()));
        if (!*body || !(**body).is_visitable())
            return std::unexpected(StarException("Coordinate is not a visitable world"));
        parameters = (**body).visitable_parameters();
        *seed = (**body).seed();
    } else {
        root->random().seed(*seed);
        auto generated =
            generate_terrestrial_world_parameters(*root, planet ? planet->get() : String("garden"),
                                                  "small", *seed);
        if (!generated)
            return std::unexpected(std::move(generated.error()));
        parameters = std::move(*generated);
    }
    root->random().seed(*seed);
    auto templateStart = Clock::now();
    auto world = WorldTemplate::create(*root, parameters, SkyParameters(), *seed);
    if (!world)
        return std::unexpected(std::move(world.error()));
    if (*terrainCheck)
        return check_terrain(*root, **world);
    generation::gProfile.emplace();
    if (*detail) {
        generation::gDetails.emplace();
        (*world)->enable_sampling_profile();
    }
    auto serverStart = Clock::now();
    auto server = WorldServer::create(*root, *world, std::move(*storage));
    auto ready = Clock::now();
    if (!server)
        return std::unexpected(std::move(server.error()));
    auto dimensions = (*world)->size();
    if (auto written = Star::print("world,{},seed,{},width,{},height,{},parameters_ms,{},"
                                   "template_ms,{},creation_ms,{}\n",
                                   parameters->typeName, *seed, dimensions[0], dimensions[1],
                                   ms(templateStart - parametersStart),
                                   ms(serverStart - templateStart), ms(ready - parametersStart));
        !written)
        return std::unexpected(std::move(written.error()));
    if (auto result = report("server", ready - serverStart, **world); !result)
        return result;

    if (*size > std::min(dimensions[0], dimensions[1]))
        return std::unexpected(StarException("Region exceeds world dimensions"));
    RandomSource rng(*seed);
    auto y = static_cast<int>((*world)->surface_level());
    std::vector<Clock::duration> samples;
    Clock::duration total{};
    generation::gProfile.emplace();
    if (*detail)
        generation::gDetails.emplace();
    for (unsigned i = 0; i < *regions; ++i) {
        Vec2I center{int((std::uint64_t(i) * *size + *size / 2) % dimensions[0]), y};
        if (random) {
            auto rx = rng.uniform_int(0, dimensions[0] - 1);
            auto ry = rng.uniform_int(0, dimensions[1] - 1);
            if (!rx || !ry)
                return std::unexpected(!rx ? rx.error() : ry.error());
            center = Vec2I(*rx, *ry);
        }
        auto region = RectI::with_size(center - Vec2I::filled(*size / 2), Vec2I::filled(*size));
        auto start = Clock::now();
        auto generated = (*server)->generate_region(region);
        auto elapsed = Clock::now() - start;
        if (!generated)
            return std::unexpected(std::move(generated.error()));
        samples.push_back(elapsed);
        total += elapsed;
        if ((i + 1) % *interval == 0) {
            if (auto written = Star::print("progress,{},total_ms,{}\n", i + 1, ms(total)); !written)
                return std::unexpected(std::move(written.error()));
        }
    }
    auto phase = random ? "random" : "surface";
    if (auto result = report(phase, total, **world); !result)
        return result;
    if (!samples.empty()) {
        std::ranges::sort(samples);
        auto percentile = [&](unsigned p) { return ms(samples[(samples.size() * p - 1) / 100]); };
        if (auto written =
                Star::print("requests,{},size,{},surface_y,{},mean_ms,{},p50_ms,{},p95_ms,{},"
                            "max_ms,{}\n",
                            samples.size(), *size, y, ms(total) / samples.size(), percentile(50),
                            percentile(95), ms(samples.back()));
            !written)
            return std::unexpected(std::move(written.error()));
    }
    return (*server)->close();
}

int main(int argc, char** argv) {
    auto runtime = NativeRuntime::create();
    auto result =
        runtime ? run(native_arguments(argc, argv)) : std::unexpected(std::move(runtime.error()));
    if (!result) {
        if (auto written =
                Star::print(*stderr, "Exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(result.error()), true));
            !written)
            return 1;
        return 1;
    }
    return 0;
}
