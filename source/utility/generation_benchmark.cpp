#include <cstdio>
import std;
import star.celestial_coordinate;
import star.celestial_database;
import star.celestial_parameters;
import star.file;
import star.format;
import star.generation_profile;
import star.engine_kernel;
import star.execution;
import star.simulation_batches;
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

std::expected<void, StarException> report_caves(std::string_view phase,
                                                WorldTemplate::SamplingStats const& stats) {
    auto const& cave = stats.cave;
    return Star::print("cave_samples,{},foreground,{},background,{},shared,{},worm,{},karst,{},"
                       "sector_hits,{},sector_builds,{},noise,{},batches,{},nodes,{},coarse,{},"
                       "refined,{},exact,{}\n",
                       phase, cave.foreground, cave.background, cave.shared, cave.worm, cave.karst,
                       cave.sectorHits, cave.sectorBuilds, cave.noise, cave.batches, cave.nodes,
                       cave.coarse, cave.refined, cave.exact);
}

struct CaveCell {
    bool inside{};
    bool cave{};
    bool ore{};
    bool seen{};
};

struct CaveMetrics {
    std::size_t caves{}, components{}, largest{}, small{}, thin{}, ores{}, exposed{};

    // A one-cell empty rim lets us walk across the internal world seam, but
    // never into another band or around the ends of a sampled column.
    void measure(std::span<CaveCell> cells, std::size_t stride, std::vector<std::size_t>& queue) {
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (cells[i].ore) {
                ++ores;
                exposed += cells[i - 1].cave || cells[i + 1].cave || cells[i - stride].cave ||
                           cells[i + stride].cave;
            }
            if (!cells[i].cave || cells[i].seen)
                continue;

            queue.clear();
            queue.push_back(i);
            cells[i].seen = true;
            bool clipped = false;
            for (std::size_t j = 0; j < queue.size(); ++j) {
                auto p = queue[j];
                bool edge = false;
                for (auto n : {p - 1, p + 1, p - stride, p + stride}) {
                    auto& neighbor = cells[n];
                    edge |= !neighbor.inside;
                    if (neighbor.cave && !neighbor.seen) {
                        neighbor.seen = true;
                        queue.push_back(n);
                    }
                }
                clipped |= edge;
                if (!edge) {
                    bool vertical = cells[p - 1].cave && cells[p + 1].cave;
                    bool horizontal = cells[p - stride].cave && cells[p + stride].cave;
                    thin += (vertical && !cells[p - stride].cave && !cells[p + stride].cave) ||
                            (horizontal && !cells[p - 1].cave && !cells[p + 1].cave);
                }
            }
            ++components;
            caves += queue.size();
            largest = std::max(largest, queue.size());
            small += !clipped && queue.size() <= 4;
        }
    }
};

std::expected<void, StarException> check_caves(WorldTemplate const& previous,
                                               WorldTemplate& current) {
    constexpr int BANDS = 4;
    auto size = current.size();
    int width = std::min(96u, size[0] / BANDS);
    int surface = static_cast<int>(current.surface_level());
    int low = std::max(0, surface - 768);
    int high = std::min(static_cast<int>(size[1]), surface + 128);
    if (width < 2 || low >= high)
        return std::unexpected(StarException("No cave comparison window"));

    auto stride = std::size_t(high - low + 2);
    std::vector<CaveCell> oldCells((width + 2) * stride), newCells(oldCells.size());
    std::vector<std::size_t> queue;
    auto cell = [](WorldTemplate::BlockInfo const& block) {
        return CaveCell{true, block.foregroundCave, block.foregroundMod != NO_MOD_ID};
    };
    CaveMetrics oldMetrics, newMetrics;
    std::size_t terrainChanges{}, foregroundChanges{}, backgroundChanges{}, oreChanges{};
    for (int band = 0; band < BANDS; ++band) {
        WorldTemplate::BlockSampler before(previous), after(current);
        int start = static_cast<int>(std::uint64_t(size[0]) * band / BANDS) - width / 2;
        for (int x = start; x < start + width; ++x) {
            auto i = (x - start + 1) * stride + 1;
            for (int y = low; y < high; ++y, ++i) {
                auto a = before.block_info(x, y);
                auto b = after.block_info(x, y);
                if (!a || !b)
                    return std::unexpected(!a ? std::move(a.error()) : std::move(b.error()));
                oldCells[i] = cell(*a);
                newCells[i] = cell(*b);
                terrainChanges += a->terrain != b->terrain;
                foregroundChanges += a->foregroundCave != b->foregroundCave;
                backgroundChanges += a->backgroundCave != b->backgroundCave;
                oreChanges += a->foregroundMod != b->foregroundMod;
            }
        }
        oldMetrics.measure(oldCells, stride, queue);
        newMetrics.measure(newCells, stride, queue);
    }
    if (auto written = Star::
            print("cave_check,tiles,{},bands,{},width,{},bottom,{},top_exclusive,{},surface_y,{},"
                  "old_caves,{},new_caves,{},old_components,{},new_components,{},"
                  "old_largest,{},new_largest,{},old_small,{},new_small,{},old_thin,{},new_thin,{},"
                  "old_ores,{},new_ores,{},old_exposed,{},new_exposed,{},terrain_changes,{},"
                  "foreground_changes,{},background_changes,{},ore_changes,{}\n",
                  BANDS * width * (high - low), BANDS, width, low, high, surface, oldMetrics.caves,
                  newMetrics.caves, oldMetrics.components, newMetrics.components,
                  oldMetrics.largest, newMetrics.largest, oldMetrics.small, newMetrics.small,
                  oldMetrics.thin, newMetrics.thin, oldMetrics.ores, newMetrics.ores,
                  oldMetrics.exposed, newMetrics.exposed, terrainChanges, foregroundChanges,
                  backgroundChanges, oreChanges);
        !written)
        return written;
    return report_caves("check", current.take_sampling_stats());
}

// Compare the same serialized planet on both sampling versions. Do this
// instead of creating a server: it must not warm a timed generation run.
std::expected<void, StarException> check_terrain(Root& root, WorldTemplate const& planet,
                                                 bool caves) {
    auto store = planet.store();
    if (!store)
        return std::unexpected(std::move(store.error()));
    if (caves) {
        auto version = store->get("terrainSamplingVersion", Json(0));
        if (!version)
            return std::unexpected(std::move(version.error()));
        if (*version != 2)
            return std::unexpected(
                StarException("Expected terrain sampling version 2 for -cavecheck"));
    }
    auto previous = store->set("terrainSamplingVersion", caves ? 1 : 0);
    if (!previous)
        return std::unexpected(std::move(previous.error()));
    auto legacy = WorldTemplate::create(root, *previous);
    auto current = WorldTemplate::create(root, *store);
    if (!legacy || !current)
        return std::unexpected(!legacy ? std::move(legacy.error()) : std::move(current.error()));

    (*current)->enable_sampling_profile();
    if (caves)
        return check_caves(**legacy, **current);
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
                oreChanges +=
                    a->foregroundMod != b->foregroundMod || a->backgroundMod != b->backgroundMod;
                oldCaves += a->foregroundCave;
                newCaves += b->foregroundCave;
                oldOres += ores(*a);
                newOres += ores(*b);
            }
            maxHeightDelta = std::max(maxHeightDelta, std::abs(newTop - oldTop));
        }
    }
    auto stats = (*current)->take_sampling_stats();
    return Star::
        print("terrain_check,tiles,{},terrain_changes,{},biome_changes,{},material_changes,{},"
              "max_top_delta,{},old_caves,{},new_caves,{},old_ores,{},new_ores,{},"
              "cave_changes,{},ore_changes,{},sparse_contributions,{},nodes,{}\n",
              tiles, changed, biomeChanges, materialChanges, maxHeightDelta, oldCaves, newCaves,
              oldOres, newOres, caveChanges, oreChanges,
              stats.density8 + stats.density4 + stats.density2, stats.densityNodes);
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
        return written;
    if (auto written = Star::
            print("footprint,{},base_tiles,{},border_tiles,{},liquid_sources,{},liquid_skipped,{},"
                  "base_runs,{}\n",
                  phase, profile.baseTiles, profile.borderTiles, profile.liquidSources,
                  profile.liquidSkipped, profile.baseRuns);
        !written)
        return written;
    for (std::size_t i = 0; i < NAMES.size(); ++i) {
        auto const& timing = profile.timings[i];
        if (auto written = Star::print("stage,{},{},{},{},{}\n", phase, NAMES[i], timing.calls,
                                       ms(timing.inclusive), ms(timing.self));
            !written)
            return written;
    }
    if (generation::gDetails) {
        if (auto written = Star::
                print("generation_waves,{},waves,{},sectors,{},tasks,{},peak_lanes,{},join_ms,{},"
                      "busy_ms,{},busiest_ms,{},micro_hits,{},decoration_hits,{}\n",
                      phase, profile.waves, profile.waveSectors, profile.waveTasks,
                      profile.peakLanes, ms(profile.waveTime), ms(profile.busy),
                      ms(profile.busiest), profile.microHits, profile.decorationHits);
            !written)
            return written;
        if (auto written = Star::
                print("base_work,{},tasks,{},serial_batches,{},warm_sectors,{},reused_buffers,{},"
                      "run_bytes,{},commit_ms,{}\n",
                      phase, profile.baseTasks, profile.serialBatches, profile.warmSectors,
                      profile.reusedRuns, profile.runBytes, ms(profile.baseCommit));
            !written)
            return written;
        auto terrain = world.take_sampling_stats();
        if (auto written = Star::
                print("terrain_cache,{},requests,{},hits,{},lookups,{},allocations,{},contended,{},"
                      "wait_ms,{},resident_bytes,{},capacity_bytes,{}\n",
                      phase, terrain.requests, terrain.hits, terrain.lookups, terrain.allocations,
                      terrain.contended, ms(terrain.wait), terrain.residentBytes,
                      terrain.capacityBytes);
            !written)
            return written;
        if (auto written = Star::
                print("terrain_samples,{},weighting_ms,{},terrain_ms,{},caves_ms,{},materials_ms,{}"
                      ","
                      "weighting_calls,{},weighting_hits,{},vertical_hits,{},horizontal_hits,{}\n",
                      phase, ms(terrain.weighting), ms(terrain.terrain), ms(terrain.caves),
                      ms(terrain.materials), terrain.weightingCalls, terrain.weightingHits,
                      terrain.verticalHits, terrain.horizontalHits);
            !written)
            return written;
        if (auto written =
                Star::print("terrain_density,{},stride8,{},stride4,{},stride2,{},exact,{},nodes,{},"
                            "air,{},rock,{},rechecks,{}\n",
                            phase, terrain.density8, terrain.density4, terrain.density2,
                            terrain.density1, terrain.densityNodes, terrain.airTiles,
                            terrain.rockTiles, terrain.densityRechecks);
            !written)
            return written;
        if (auto written = report_caves(phase, terrain); !written)
            return written;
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
                                     "actor_create",
                                     "dungeon_json",
                                     "tmx",
                                     "tileset",
                                     "brush",
                                     "part_scan",
                                     "prefetch",
                                     "layout",
                                     "clear",
                                     "wiring",
                                     "drops",
                                     "liquids",
                                     "variant",
                                     "resident_save",
                                     "audit"};
        constexpr std::array LUA_DETAILS{"context", "scripts",  "cache", "cache_miss", "inherited",
                                         "setup",   "explicit", "world", "sb",         "root",
                                         "threads", "init",     "absent"};
        static_assert(DETAILS.size() == std::size_t(generation::Detail::LuaContext));
        static_assert(DETAILS.size() + LUA_DETAILS.size() ==
                      std::size_t(generation::Detail::Count));
        auto& details = *generation::gDetails;
        if (auto written =
                Star::print("cave_liquid,{},seeds,{},probes,{},repeated,{},candidates,{},leaked,{},"
                            "pools,{},filled,{},source_hits,{},source_misses,{}\n",
                            phase, details.liquidSeeds, details.liquidProbes,
                            details.liquidRepeated, details.liquidCandidates, details.liquidLeaked,
                            details.liquidPools, details.liquidFilled, details.liquidSourceHits,
                            details.liquidSourceMisses);
            !written)
            return written;
        if (auto written = Star::
                print("dungeon_load,{},declared,{},compiled,{},layout_hits,{},layout_builds,{},"
                      "layer_cells,{},layer_bytes,{},tile_reuses,{},groups,{},prefetched,{},work_"
                      "ms,{}\n",
                      phase, details.declaredParts, details.compiledParts, details.layoutHits,
                      details.layoutBuilds, details.denseGids, details.layerBytes,
                      details.tileReuses, details.prefetchGroups, details.prefetched,
                      ms(details.prefetchWork));
            !written)
            return written;
        if (auto written =
                Star::print("building_layout,{},groups,{},parts,{},helper_parts,{},work_ms,{},"
                            "tuned_residents,{}\n",
                            phase, details.layoutGroups, details.layoutParts, details.helperParts,
                            ms(details.layoutWork), details.tunedResidents);
            !written)
            return written;
        for (auto& building : details.buildings) {
            auto& name = building.name;
            for (auto i = name.find('"'); i != std::string::npos; i = name.find('"', i + 2))
                name.insert(i, 1, '"');
            if (auto written = Star::
                    print("building,{},dungeon,\"{}\",x,{},y,{},parts,{},modified,{},marked,{},"
                          "front,{},back,{},tile_digest,{}\n",
                          phase, name, building.x, building.y, building.parts, building.modified,
                          building.marked, building.front, building.back, building.digest);
                !written)
                return written;
        }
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
                            return written;
                    }
                    if (auto written =
                            Star::print("lua_other,{},{},{}\n", phase, name, ms(timing.self));
                        !written)
                        return written;
                }
                other -= self;
                if (auto written =
                        Star::print("detail,{},{},{},{},{},{}\n", phase, name, DETAILS[i],
                                    timing.calls, ms(timing.inclusive), ms(self));
                    !written)
                    return written;
            }
            if (auto written = Star::print("detail_other,{},{},{}\n", phase, name, ms(other));
                !written)
                return written;
        }
        if (auto written = Star::print("micro_trials,{},candidates,{},attempts,{},placed,{}\n",
                                       phase, details.candidates, details.attempts, details.placed);
            !written)
            return written;
        if (auto written =
                Star::print("micro_shifts,{},in_bounds,{},filtered,{},validated,{}\n", phase,
                            details.inBounds, details.filtered, details.validated);
            !written)
            return written;
        constexpr std::array OUTCOMES{"no_anchor", "bounds", "sealed",    "conflict", "support",
                                      "space",     "bitmap", "collision", "rules",    "placed"};
        static_assert(OUTCOMES.size() == std::size_t(generation::MicroOutcome::Count));
        for (auto const& [i, trial] : std::views::enumerate(details.outcomes)) {
            if (!trial.count)
                continue;
            if (auto written = Star::print("micro_outcome,{},{},count,{},ms,{}\n", phase,
                                           OUTCOMES[i], trial.count, ms(trial.elapsed));
                !written)
                return written;
        }
        if (auto written =
                Star::print("micro_sites,{},common_rejected,{},admitted,{},rejected,{},"
                            "survivors,{},regions,{}\n",
                            phase, details.commonRejected, details.siteLanes, details.siteRejected,
                            details.siteSurvivors, details.siteRegions);
            !written)
            return written;
        for (auto& placement : details.microPlacements) {
            auto& name = placement.dungeon;
            for (auto i = name.find('"'); i != std::string::npos; i = name.find('"', i + 2))
                name.insert(i, 1, '"');
            if (auto written = Star::
                    print("micro_placement,{},dungeon,\"{}\",trial_x,{},trial_y,{},block_biome,{},"
                          "bounds,{},modified,{},seam,{},outside_owner,{},tile_digest,{}\n",
                          phase, name, placement.trialX, placement.trialY, placement.blockBiome,
                          placement.bounds, placement.modified, int(placement.seam),
                          int(placement.outsideOwner), placement.tileDigest);
                !written)
                return written;
        }
        if (auto written = Star::print("decoration_candidates,{},{}\n", phase, details.decorations);
            !written)
            return written;
        if (auto written = Star::print("dungeon_actors,{},deferred,{},activated,{}\n", phase,
                                       details.deferredActors, details.activatedActors);
            !written)
            return written;
        if (auto written = Star::print("dungeon_actor_peaks,{},self_ms,{},create_ms,{},lua_ms,{}\n",
                                       phase, ms(details.actorPeak), ms(details.actorCreatePeak),
                                       ms(details.actorLuaPeak));
            !written)
            return written;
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
    for (auto [key, help] :
         {Parameter{"coordinate", "celestial coordinate instead of a fixture"},
          {"planet", "small terrestrial planet type (default garden)"},
          {"seed", "fixture seed (default 1234)"},
          {"route", "surface or random (default surface)"},
          {"detail", "terrain and dungeon breakdown: 0 (default) or 1"},
          {"lanes", "cap shared world computation including owner (1-8)"},
          {"terraincheck", "compare legacy and current surface bands instead: 0 or 1"},
          {"cavecheck", "compare cave sampling versions 1 and 2 instead: 0 or 1"},
          {"regions", "number of requests (default 16, zero for creation only)"},
          {"regionsize", "request width and height (default 32)"},
          {"reportevery", "requests per progress report (default 20)"}}) {
        if (auto added = rootLoader.add_parameter(key, key, OptionParser::Optional, help); !added)
            return added;
    }
    auto parsedOptions = rootLoader.command_parse_or_die(argv);
    if (!parsedOptions)
        return std::unexpected(std::move(parsedOptions.error()));
    auto& [settings, options] = *parsedOptions;
    // Slow and contended runs can cross a maintenance tick during placement.
    settings.mixRandomEntropy = false;
    auto initialized = Root::create(std::move(settings));
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto& root = *initialized;

    if (auto written = Star::print("Fully loading root..."); !written)
        return written;
    if (auto loaded = root->fully_load(); !loaded)
        return loaded;
    if (auto written = Star::print(" done\n"); !written)
        return written;

    auto detail = numeric_option(options, "detail", 0u, EmptyParameterList::Reject);
    if (!detail || *detail > 1)
        return std::unexpected(StarException("Expected -detail 0 or 1"));
    auto terrainCheck = numeric_option(options, "terraincheck", 0u, EmptyParameterList::Reject);
    if (!terrainCheck || *terrainCheck > 1)
        return std::unexpected(StarException("Expected -terraincheck 0 or 1"));
    auto caveCheck = numeric_option(options, "cavecheck", 0u, EmptyParameterList::Reject);
    if (!caveCheck || *caveCheck > 1)
        return std::unexpected(StarException("Expected -cavecheck 0 or 1"));
    if (*terrainCheck && *caveCheck)
        return std::unexpected(
            StarException("-terraincheck and -cavecheck are mutually exclusive"));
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

    // Model contention through the normal world budget; leave the asset
    // workers and IO pools unchanged. The owner always supplies one lane.
    std::optional<WorldBudget::Helpers> reserved;
    if (options.first_parameter("lanes")) {
        auto lanes = numeric_option(options, "lanes", 0u, EmptyParameterList::Reject);
        if (!lanes || !*lanes || *lanes > SimulationBatches::MAX_PARTITIONS)
            return std::unexpected(StarException("Expected -lanes 1 to 8"));
        reserved.emplace(root->kernel().execution().world_budget(),
                         std::numeric_limits<std::size_t>::max());
        auto helpers = std::min<std::size_t>(*lanes - 1, reserved->count());
        reserved->retain(reserved->count() - helpers);
    }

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
    if (*terrainCheck || *caveCheck)
        return check_terrain(*root, **world, *caveCheck != 0);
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
        return written;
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
                return written;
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
            return written;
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
