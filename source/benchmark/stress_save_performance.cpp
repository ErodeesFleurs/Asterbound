#include <benchmark/benchmark.h>

import std;
import star.algorithm;
import star.file;
import star.format;
import star.game_types;
import star.io_device;
import star.json;
import star.material_types;
import star.performance_benchmarks;
import star.rect;
import star.root;
import star.stress_benchmarks;
import star.string;
import star.vector;
import star.world_server;
import star.world_storage;
import star.world_template;
import star.world_tiles;

namespace Star {

namespace {

constexpr Vec2U SAVE_WORLD_SIZE{2048, 2048};
constexpr std::uint64_t SAVE_SEED = 0x5354524553534156ULL;
constexpr RectI SAVE_REGION(960, 960, 1024, 1024);
constexpr std::array<Vec2I, 4> SAVE_PROBES{Vec2I{976, 976}, Vec2I{1008, 976}, Vec2I{976, 1008},
                                           Vec2I{1008, 1008}};

std::expected<std::shared_ptr<WorldServer>, StarException>
create_save_world(Root& root, std::unique_ptr<IODevice> storage) {
    auto worldTemplate = WorldTemplate::create(root, SAVE_WORLD_SIZE);
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    auto stored = (*worldTemplate)->store();
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    auto seeded = stored->set("seed", Json(std::uint64_t(SAVE_SEED)));
    if (!seeded)
        return std::unexpected(std::move(seeded.error()));
    auto deterministic = WorldTemplate::create(root, *seeded);
    if (!deterministic)
        return std::unexpected(std::move(deterministic.error()));
    auto world = WorldServer::create(root, *deterministic, std::move(storage));
    if (!world)
        return std::unexpected(std::move(world.error()));
    (*world)->set_spawning_enabled(false);
    (*world)->set_tile_protection_enabled(false);
    auto generated = (*world)->generate_region(SAVE_REGION);
    if (!generated) {
        (void)(*world)->close();
        return std::unexpected(std::move(generated.error()));
    }
    return std::move(*world);
}

struct SaveWorld {
    String path;
    std::shared_ptr<WorldServer> world;
    std::uint64_t syncNs = 0;
    std::string error;
    std::array<MaterialHue, SAVE_PROBES.size()> expectedHues{};
};

std::expected<void, StarException> set_probe_hue(SaveWorld& saved, std::size_t index,
                                                 MaterialHue hue) {
    auto tile = saved.world->modify_server_tile(SAVE_PROBES[index], false);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (!*tile)
        return std::unexpected(StarException("Save benchmark probe tile is not loaded"));
    (*tile)->get().foregroundHueShift = hue;
    saved.expectedHues[index] = hue;
    return {};
}

std::expected<void, StarException> prepare_save_world(Root& root, SaveWorld& saved, String path,
                                                      MaterialHue hue) {
    saved.path = std::move(path);
    auto created = File::create_new_read_write(saved.path);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto world = create_save_world(root, std::move(*created));
    if (!world)
        return std::unexpected(std::move(world.error()));
    saved.world = std::move(*world);
    for (std::size_t i = 0; i < SAVE_PROBES.size(); ++i)
        if (auto edited = set_probe_hue(saved, i, hue); !edited)
            return edited;
    return {};
}

std::expected<void, StarException> verify_saved_world(Root& root, SaveWorld const& saved) {
    // Capture the committed file before close() gets a second chance to persist edits.
    auto chunks = WorldStorage::get_world_chunks_from_file(root.logger(), saved.path);
    if (!chunks)
        return std::unexpected(std::move(chunks.error()));
    auto reopened = WorldServer::create(root, *chunks);
    if (!reopened)
        return std::unexpected(std::move(reopened.error()));
    auto& world = **reopened;
    if (auto loaded = world.generate_region(SAVE_REGION); !loaded)
        return std::unexpected(std::move(loaded.error()));
    for (std::size_t i = 0; i < SAVE_PROBES.size(); ++i) {
        auto tile = world.get_server_tile(SAVE_PROBES[i]);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (tile->get().foregroundHueShift != saved.expectedHues[i])
            return std::unexpected(StarException("Committed save lost a tile hue"));
    }
    return world.close();
}

void benchmark_concurrent_save(benchmark::State& state, PerformanceBenchmarkSession& session,
                               unsigned worldCount) {
    state.SetLabel("real WorldServer::sync() on independent worlds released together by a "
                   "barrier; generation, edits, reopen validation and close untimed");
    std::uint64_t totalNs = 0;
    std::uint64_t minNs = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t maxNs = 0;
    std::uint64_t savedWorlds = 0;
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        auto directory = File::temporary_directory(session.root.random());
        if (!directory) {
            state.ResumeTiming();
            session.fail(state, directory.error());
            break;
        }
        std::string error;
        std::vector<SaveWorld> worlds(worldCount);
        for (unsigned i = 0; i < worldCount && error.empty(); ++i) {
            auto path = File::relative_to(*directory, Star::format("world-{}", i));
            auto prepared = prepare_save_world(session.root, worlds[i], std::move(path),
                                               static_cast<MaterialHue>(i % 7 + 1));
            if (!prepared)
                error = prepared.error().what();
        }
        if (!error.empty()) {
            for (auto& saved : worlds)
                if (saved.world)
                    (void)saved.world->close();
            if (auto removed = File::remove_all(*directory); !removed)
                error += "; " + removed.error().what();
            state.ResumeTiming();
            session.fail(state, error);
            break;
        }

        std::barrier start(static_cast<std::ptrdiff_t>(worldCount + 1));
        std::vector<std::thread> threads;
        threads.reserve(worldCount);
        for (unsigned i = 0; i < worldCount; ++i) {
            threads.emplace_back([&, i] {
                start.arrive_and_wait();
                auto begin = std::chrono::steady_clock::now();
                auto synced = worlds[i].world->sync();
                auto end = std::chrono::steady_clock::now();
                worlds[i].syncNs = static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(end - begin).count());
                if (!synced)
                    worlds[i].error = synced.error().what();
            });
        }
        state.ResumeTiming();
        start.arrive_and_wait();
        for (auto& thread : threads)
            thread.join();
        state.PauseTiming();

        std::uint64_t iterationMax = 0;
        for (auto const& saved : worlds) {
            if (!saved.error.empty() && error.empty())
                error = saved.error;
            iterationMax = std::max(iterationMax, saved.syncNs);
            minNs = std::min(minNs, saved.syncNs);
            totalNs += saved.syncNs;
        }
        maxNs = std::max(maxNs, iterationMax);
        if (error.empty()) {
            for (auto& saved : worlds) {
                auto verified = verify_saved_world(session.root, saved);
                if (!verified) {
                    error = verified.error().what();
                    break;
                }
            }
        }
        for (auto& saved : worlds)
            if (saved.world)
                (void)saved.world->close();
        if (auto removed = File::remove_all(*directory); !removed && error.empty())
            error = removed.error().what();
        state.ResumeTiming();
        if (!error.empty()) {
            session.fail(state, error);
            break;
        }
        savedWorlds += worldCount;
    }
    state.SetItemsProcessed(savedWorlds);
    state.counters["worlds"] = double(worldCount);
    state.counters["saves"] =
        benchmark::Counter(double(savedWorlds), benchmark::Counter::kAvgIterations);
    if (savedWorlds != 0) {
        state.counters["sync_ns_per_world"] = double(totalNs) / double(savedWorlds);
        state.counters["sync_ms_max_world"] = double(maxNs) / 1000000.0;
        state.counters["sync_ms_min_world"] = double(minNs) / 1000000.0;
    }
}

using SaveClock = std::chrono::steady_clock;

struct AutosaveTimes {
    SaveClock::duration request;
    SaveClock::duration completion;
    SaveClock::duration longestPoll;
};

std::expected<AutosaveTimes, StarException> measure_autosave(WorldServer& world) {
    auto start = SaveClock::now();
    auto requested = world.request_save();
    auto submitted = SaveClock::now();
    if (!requested)
        return std::unexpected(std::move(requested.error()));

    auto longestPoll = SaveClock::duration::zero();
    for (;;) {
        auto before = SaveClock::now();
        auto drained = world.poll_save();
        auto after = SaveClock::now();
        if (!drained)
            return std::unexpected(std::move(drained.error()));
        longestPoll = std::max(longestPoll, after - before);
        if (*drained)
            return AutosaveTimes{submitted - start, after - start, longestPoll};
        if (after - start >= std::chrono::seconds(5))
            return std::unexpected(StarException("Autosave did not drain within five seconds"));
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
}

void benchmark_autosave(benchmark::State& state, PerformanceBenchmarkSession& session,
                        bool sparse) {
    state.SetLabel("one warm WorldServer; request through observed completion, including poll "
                   "intervals; edits and committed file readback untimed");
    auto directory = File::temporary_directory(session.root.random());
    if (!directory) {
        session.fail(state, directory.error());
        return;
    }
    SaveWorld saved;
    auto cleanup = make_scope_exit([&] {
        if (saved.world) {
            if (auto closed = saved.world->close(); !closed)
                session.fail(state, closed.error());
            saved.world.reset();
        }
        if (auto removed = File::remove_all(*directory); !removed)
            session.fail(state, removed.error());
    });
    auto prepared =
        prepare_save_world(session.root, saved, File::relative_to(*directory, "world"), 1);
    if (!prepared) {
        session.fail(state, prepared.error());
        return;
    }
    // Commit the generated sectors and start the worker before sampling either workload.
    if (auto warmup = measure_autosave(*saved.world); !warmup) {
        session.fail(state, warmup.error());
        return;
    }

    std::vector<double> requests, completions;
    requests.reserve(static_cast<std::size_t>(state.max_iterations));
    completions.reserve(static_cast<std::size_t>(state.max_iterations));
    auto microseconds = [](SaveClock::duration elapsed) {
        return std::chrono::duration<double, std::micro>(elapsed).count();
    };
    double longestPoll = 0;
    for (auto _ : state) {
        (void)_;
        if (sparse) {
            auto index = requests.size() % SAVE_PROBES.size();
            auto edited =
                set_probe_hue(saved, index, static_cast<MaterialHue>(requests.size() + 2));
            if (!edited) {
                session.fail(state, edited.error());
                return;
            }
        }
        auto sample = measure_autosave(*saved.world);
        if (!sample) {
            session.fail(state, sample.error());
            return;
        }
        state.SetIterationTime(std::chrono::duration<double>(sample->completion).count());
        requests.push_back(microseconds(sample->request));
        completions.push_back(microseconds(sample->completion));
        longestPoll = std::max(longestPoll, microseconds(sample->longestPoll));
    }
    if (auto verified = verify_saved_world(session.root, saved); !verified) {
        session.fail(state, verified.error());
        return;
    }
    std::ranges::sort(requests);
    std::ranges::sort(completions);
    auto p95 = (requests.size() * 95 - 1) / 100;
    state.SetItemsProcessed(state.iterations());
    state.counters["request_us_mean"] =
        std::accumulate(requests.begin(), requests.end(), 0.0) / double(requests.size());
    state.counters["request_us_p95"] = requests[p95];
    state.counters["request_us_max"] = requests.back();
    state.counters["completion_us_p95"] = completions[p95];
    state.counters["completion_us_max"] = completions.back();
    state.counters["poll_us_max"] = longestPoll;
}

}  // namespace

std::expected<void, StarException>
register_stress_save_benchmarks(PerformanceBenchmarkSession& session) {
    benchmark::RegisterBenchmark("Stress/Save/ConcurrentWorlds",
                                 [&session](benchmark::State& state) {
                                     benchmark_concurrent_save(state, session,
                                                               static_cast<unsigned>(
                                                                   state.range(0)));
                                 })
        ->Arg(1)
        ->Arg(4)
        ->Arg(16)
        ->Arg(32)
        ->Iterations(1)
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    for (bool sparse : {false, true}) {
        auto name = sparse ? "Stress/Save/Autosave/Sparse" : "Stress/Save/Autosave/Unchanged";
        benchmark::RegisterBenchmark(name,
                                     [&session, sparse](benchmark::State& state) {
                                         benchmark_autosave(state, session, sparse);
                                     })
            ->Iterations(32)
            ->UseManualTime()
            ->Unit(benchmark::kMicrosecond);
    }
    return {};
}

}  // namespace Star
