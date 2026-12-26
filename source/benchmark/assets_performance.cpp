#include <benchmark/benchmark.h>

import std;
import star.algorithm;
import star.assets;
import star.buffer;
import star.byte_array;
import star.content_runtime;
import star.resource_budget;
import star.file;
import star.format;
import star.image;
import star.json;
import star.list;
import star.logging;
import star.lua;
import star.performance_benchmarks;
import star.ref_ptr;
import star.root;
import star.asset_path;
import star.string;
import star.vector;

namespace Star {

struct AssetWorkerBenchmarkAccess {
    static std::size_t queued_count(Assets& assets) {
        std::lock_guard lock(assets.assetsMutex_);
        return assets.queue_.size();
    }

    static auto hold_lua(Assets& assets) {
        return std::unique_lock(assets.luaMutex_);
    }

    static bool await_queue_size(Assets& assets, std::size_t size) {
        std::unique_lock lock(assets.assetsMutex_);
        return assets.assetsDone_.wait_for(lock, std::chrono::seconds(10),
                                           [&] { return assets.queue_.size() == size; });
    }

    static std::expected<std::size_t, StarException> finish(Assets& assets) {
        std::unique_lock lock(assets.assetsMutex_);
        if (!assets.assetsDone_.wait_for(lock, std::chrono::seconds(60), [&] {
                return assets.queue_.empty() || assets.workerError_ ||
                       assets.workerStopSource_.stop_requested();
            }))
            return std::unexpected(
                StarException("Asset worker benchmark did not finish queued work"));
        if (assets.workerError_)
            return std::unexpected(*assets.workerError_);
        if (assets.workerStopSource_.stop_requested())
            return std::unexpected(
                StarException("Asset worker stopped before benchmark completion"));
        lock.unlock();
        std::lock_guard luaLock(assets.luaMutex_);
        return assets.luaEngine_->memory_usage();
    }

    static std::expected<std::size_t, StarException> collect(Assets& assets) {
        std::lock_guard lock(assets.luaMutex_);
        auto& engine = *assets.luaEngine_;
        auto collected = engine.collect_garbage();
        if (!collected)
            return std::unexpected(std::move(collected.error()));
        return engine.memory_usage();
    }
};

namespace {

void asset_workers(benchmark::State& state, PerformanceBenchmarkSession& session,
                   bool mixed = false) {
    auto directory = File::temporary_directory(session.root.random());
    if (!directory) {
        session.fail(state, directory.error());
        return;
    }
    auto cleanup = make_scope_exit([&] {
        auto removed = File::remove_all(*directory);
        if (!removed)
            session.fail(state, removed.error());
    });
    auto count = static_cast<unsigned>(state.range(0));
    StringList paths;
    auto prepared = File::write_file(String("[]"), File::relative_to(*directory, "preload.config"));
    if (!prepared) {
        session.fail(state, prepared.error());
        return;
    }
    for (unsigned i = 0; i != count; ++i) {
        auto name = Star::format("asset{}.json", i);
        auto written = File::write_file(String(Star::format("{{\"index\":{}}}", i)),
                                        File::relative_to(*directory, name));
        if (!written) {
            session.fail(state, written.error());
            return;
        }
        if (!mixed || i % 2 == 0) {
            auto patch = File::write_file(String(R"lua(function patch(asset)
  local garbage = {}
  for i = 1, 256 do
    local node = {value = i, text = "asset-temporary-" .. i}
    node.self = node
    garbage[i] = node
  end
  asset.checksum = garbage[1].value + garbage[256].value + asset.index
  return asset
end
)lua"),
                                          File::relative_to(*directory, name + ".patch.lua"));
            if (!patch) {
                session.fail(state, patch.error());
                return;
            }
        }
        paths.push_back("/" + name);
    }
    Assets::Settings settings{};
    settings.workerPoolSize = static_cast<unsigned>(state.range(1));
    settings.assetTimeToLive = 600;
    std::size_t heapAfterQueue = 0;
    std::size_t heapAfterCollect = 0;
    for (auto _ : state) {
        state.PauseTiming();
        auto assets = Assets::create(session.root.logger(), session.root.random(),
                                     session.root.log_map(), settings, {*directory});
        if (!assets) {
            state.ResumeTiming();
            session.fail(state, assets.error());
            break;
        }
        state.ResumeTiming();
        auto queued = (*assets)->queue_jsons(paths);
        auto completed = queued ? AssetWorkerBenchmarkAccess::finish(**assets)
                                : std::expected<std::size_t, StarException>(
                                      std::unexpected(std::move(queued.error())));
        if (!completed) {
            session.fail(state, completed.error());
            break;
        }
        heapAfterQueue = std::max(heapAfterQueue, *completed);
        bool valid = true;
        for (unsigned i = 0; i != count; ++i) {
            auto json = (*assets)->json(paths[i]);
            if (!json) {
                session.fail(state, json.error());
                valid = false;
                break;
            }
            auto patched = !mixed || i % 2 == 0;
            auto checksum =
                patched ? json->get<std::int64_t>("checksum") : json->get<std::int64_t>("index");
            if (!checksum || *checksum != (patched ? 257 + i : i)) {
                session.fail(state, "Asset worker produced an incorrect JSON result");
                valid = false;
                break;
            }
        }
        auto collected = AssetWorkerBenchmarkAccess::collect(**assets);
        if (!collected) {
            session.fail(state, collected.error());
            valid = false;
        } else {
            heapAfterCollect = std::max(heapAfterCollect, *collected);
        }
        assets->reset();
        if (!valid)
            break;
    }
    state.counters["lua_heap_after_queue_bytes"] = static_cast<double>(heapAfterQueue);
    state.counters["lua_heap_after_full_collect_bytes"] = static_cast<double>(heapAfterCollect);
    state.SetItemsProcessed(state.iterations() * count);
    state.SetLabel(
        mixed ? "256 JSONs, alternating plain/Lua; queue/readback/full-GC/destruction timed; "
                "source/setup untimed; heap is not peak"
              : "real async JSON workers; cyclic Lua patch garbage; "
                "queue/readback/full-GC/destruction timed; source/setup untimed; heap is not peak");
}

// Hold genuine synchronous JSON patches at the Lua VM. A background worker
// must still dispatch newly queued plain JSON and signal completion.
void idle_worker_dispatch(benchmark::State& state, PerformanceBenchmarkSession& session) {
    auto directory = File::temporary_directory(session.root.random());
    if (!directory)
        return session.fail(state, directory.error());
    auto removeFixture = make_scope_exit([&] {
        if (auto result = File::remove_all(*directory); !result)
            session.fail(state, result.error());
    });
    auto store = [&](String const& name, String const& data) {
        return File::write_file(data, File::relative_to(*directory, name));
    };
    if (auto preload = store("preload.config", "[]"); !preload)
        return session.fail(state, preload.error());
    auto inFlight = static_cast<std::size_t>(state.range(0));
    StringList patched, plain;
    for (std::size_t i = 0; i != inFlight; ++i) {
        auto name = String(Star::format("patched{}.json", i));
        if (auto written = store(name, "{}"); !written)
            return session.fail(state, written.error());
        if (auto written =
                store(name + ".patch.lua", "function patch(a) a.ok = true; return a end");
            !written)
            return session.fail(state, written.error());
        patched.push_back("/" + name);
    }
    for (unsigned i = 0; i != 64; ++i) {
        auto name = String(Star::format("plain{}.json", i));
        if (auto written = store(name, R"({"ok":true})"); !written)
            return session.fail(state, written.error());
        plain.push_back("/" + name);
    }
    for (auto _ : state) {
        state.PauseTiming();
        Assets::Settings settings{};
        // One worker may already be collecting Lua when the VM is held.
        settings.workerPoolSize = 2;
        auto assets = Assets::create(session.root.logger(), session.root.random(),
                                     session.root.log_map(), settings, {*directory});
        if (!assets)
            return session.fail(state, assets.error());
        std::vector<std::future<std::expected<Json, StarException>>> readers;
        readers.reserve(inFlight);
        auto luaLock = AssetWorkerBenchmarkAccess::hold_lua(**assets);
        if (inFlight == 0)
            luaLock.unlock();
        for (auto const& path : patched)
            readers.push_back(
                std::async(std::launch::async, [&assets, &path] { return (*assets)->json(path); }));
        // A synchronous load entering Working does not signal the completion CV.
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (AssetWorkerBenchmarkAccess::queued_count(**assets) != inFlight) {
            if (std::chrono::steady_clock::now() >= deadline)
                return session.fail(state, "Synchronous loads did not all enter the queue");
            std::this_thread::yield();
        }
        state.ResumeTiming();
        for (auto const& path : plain) {
            if (auto queued = (*assets)->queue_jsons(StringList{path}); !queued)
                return session.fail(state, queued.error());
            if (!AssetWorkerBenchmarkAccess::await_queue_size(**assets, inFlight))
                return session.fail(state, "Idle worker did not complete a queued plain JSON");
        }
        state.PauseTiming();
        if (luaLock.owns_lock())
            luaLock.unlock();
        for (auto& reader : readers) {
            auto result = reader.get();
            if (!result)
                return session.fail(state, result.error());
            if (result->get<bool>("ok") != true)
                return session.fail(state, "Synchronous Lua patch did not finish");
        }
        for (auto const& path : plain) {
            auto json = (*assets)->json(path);
            if (!json || json->get<bool>("ok") != true)
                return session.fail(state, "Dispatched JSON readback failed");
        }
        assets->reset();
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(plain.size()));
}

// Count formatted Error bytes, not terminal/file latency. Preparse the locators
// outside the timer: the changing prefix must defeat the image cache, not make
// the color error or the caller different.
void media_diagnostics(benchmark::State& state, PerformanceBenchmarkSession& session, bool cached,
                       bool broken) {
    struct Counter : LogSink {
        std::expected<void, StarException> log(std::string_view text, LogLevel) override {
            bytes += text.size();
            ++records;
            return {};
        }
        std::size_t bytes = 0, records = 0;
    };
    Logger logger;
    logger.remove_stdout_sink();
    auto sink = std::make_shared<Counter>();
    sink->set_level(LogLevel::Error);
    logger.add_sink(sink);
    auto directory = File::temporary_directory(session.root.random());
    if (!directory)
        return session.fail(state, directory.error());
    auto cleanup = make_scope_exit([&] {
        if (auto removed = File::remove_all(*directory); !removed)
            session.fail(state, removed.error());
    });
    if (auto saved =
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config"));
        !saved)
        return session.fail(state, saved.error());
    Buffer png;
    if (auto encoded = Image::filled({2, 2}, {255, 255, 255, 255}).write_png(logger, png); !encoded)
        return session.fail(state, encoded.error());
    if (auto saved = File::write_file(png.take_data(), File::relative_to(*directory, "pixel.png"));
        !saved)
        return session.fail(state, saved.error());
    Assets::Settings settings{};
    settings.missingImage = "/pixel.png";
    auto assets = Assets::create(logger, session.root.random(), session.root.log_map(), settings,
                                 {*directory});
    if (!assets)
        return session.fail(state, assets.error());
    std::string prefix = "/pixel.png?replace";
    for (unsigned i = 0; i < 160; ++i)
        prefix += std::format(";{:06x}=110", i);
    std::vector<AssetPath> paths;
    paths.reserve(64);
    for (unsigned i = 0; i < 64; ++i) {
        auto& path =
            paths.emplace_back(String(std::format("{};ffffff={:06x}?replace;110={}", prefix, i,
                                                  broken ? "1c1d1c.2" : "1c1d1c")));
        path.render = {.part = {},
                       .type = "player",
                       .id = 51,
                       .master = false,
                       .layer = 12,
                       .layerName = "Player"};
        auto image = (*assets)->image(path);
        if (!image)
            return session.fail(state, image.error());
    }
    if (broken != (sink->records != 0))
        return session.fail(state, "Unexpected image diagnostic during warmup");
    sink->bytes = sink->records = 0;
    for (auto _ : state) {
        if (!cached) {
            state.PauseTiming();
            (*assets)->hot_reload();
            state.ResumeTiming();
        }
        for (auto const& path : paths) {
            auto image = (*assets)->image(path);
            if (!image)
                return session.fail(state, image.error());
            benchmark::DoNotOptimize(*image);
        }
    }
    if ((broken && !cached) != (sink->records != 0))
        return session.fail(state, "Missing first error or redundant cache-hit diagnostic");
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(paths.size()));
    state.counters["error_bytes"] =
        benchmark::Counter(sink->bytes, benchmark::Counter::kAvgIterations);
    state.counters["records"] =
        benchmark::Counter(sink->records, benchmark::Counter::kAvgIterations);
}

void narrow_catalog_scan(benchmark::State& state, PerformanceBenchmarkSession& session) {
    auto assets = session.root.assets();
    if (!assets)
        return session.fail(state, assets.error());
    String const prefix = "/interface/title/", suffix = ".png";
    auto indexed = (*assets)->scan_extension(suffix);
    if (!indexed)
        return session.fail(state, indexed.error());
    std::size_t expectedCount = 0;
    for (auto const& key : indexed->get()) {
        auto matches = key.string().starts_with(prefix, String::CaseInsensitive);
        if (!matches)
            return session.fail(state, matches.error());
        expectedCount += *matches;
    }
    if (expectedCount == 0 || expectedCount == indexed->get().size())
        return session.fail(state, "Expected a nonempty narrow prefix of the PNG catalog");
    for (auto _ : state) {
        auto matches = (*assets)->scan(prefix, suffix);
        if (!matches)
            return session.fail(state, matches.error());
        if (matches->size() != expectedCount)
            return session.fail(state, "Narrow scan dropped or added paths");
        benchmark::DoNotOptimize(*matches);
    }
    state.counters["indexed"] = static_cast<double>(indexed->get().size());
    state.counters["matched"] = static_cast<double>(expectedCount);
}

enum class ReloadWork { Cold, Warm, FullEdit, SingleEdit, Switch, Repeated, Retained };

void reload_work(benchmark::State& state, PerformanceBenchmarkSession& session, ReloadWork work) {
    auto directory = File::temporary_directory(session.root.random());
    if (!directory)
        return session.fail(state, directory.error());
    auto cleanup = make_scope_exit([&] {
        if (auto removed = File::remove_all(*directory); !removed)
            session.fail(state, removed.error());
    });
    auto settings = session.root.settings();
    settings.storageDirectory = File::relative_to(*directory, "storage");
    settings.runtimeConfigFile.reset();
    settings.logFile.reset();
    settings.logDirectory.reset();
    settings.assetSources.clear();
    settings.assetDirectories.clear();
    settings.includeUGC = false;
    settings.quiet = true;
    settings.mixRandomEntropy = false;
    settings.assetsSettings.autoReload = false;
    settings.assetsSettings.incrementalDiscovery = work != ReloadWork::FullEdit;
    auto count = static_cast<unsigned>(state.range(0));
    StringList mods;
    StringList sources;
    for (unsigned i = 0; i != (work == ReloadWork::Switch ? 2u : 1u); ++i) {
        auto parent = File::relative_to(*directory, Star::format("mods{}", i));
        auto source = File::relative_to(parent, "example");
        if (auto created = File::create_directories(source); !created)
            return session.fail(state, created.error());
        auto write = [&](String const& name, String const& body) {
            return File::write_file(body, File::relative_to(source, name));
        };
        if (auto result = write("preload.config", "[]"); !result)
            return session.fail(state, result.error());
        if (auto result = write("active.json", i ? R"({"id":1})" : R"({"id":0})"); !result)
            return session.fail(state, result.error());
        if (auto result = write("large.bin", String(std::string(1 << 20, 'a'))); !result)
            return session.fail(state, result.error());
        for (unsigned j = 0; j < count; ++j) {
            if (auto result =
                    write(Star::format("entry{}.json", j), Star::format("{{\"entry\":{}}}", j));
                !result)
                return session.fail(state, result.error());
        }
        mods.push_back(std::move(parent));
        sources.push_back(std::move(source));
    }

    auto start = [&]() -> std::expected<std::unique_ptr<Root>, StarException> {
        auto created = Root::create(settings);
        if (!created)
            return std::unexpected(std::move(created.error()));
        if (auto staged = (*created)->load_mods({mods.front()}, false); !staged)
            return std::unexpected(std::move(staged.error()));
        return created;
    };
    auto read = [](Root& root, int value) -> std::expected<void, StarException> {
        auto assets = root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        if ((*assets)->json("/active.json:id") != Json(value) ||
            (*assets)->json("/entry42.json:entry") != Json(42))
            return std::unexpected(StarException("Wrong published mod or stale JSON"));
        return {};
    };
    std::unique_ptr<Root> root;
    if (work != ReloadWork::Cold) {
        auto created = start();
        if (!created)
            return session.fail(state, created.error());
        root = std::move(*created);
        if (auto result = read(*root, 0); !result)
            return session.fail(state, result.error());
    }

    std::deque<ContentSnapshot> retained;
    int value = 0;
    using Clock = std::chrono::steady_clock;
    for (auto _ : state) {
        if (work == ReloadWork::Cold || work == ReloadWork::Warm) {
            root.reset();
            if (work == ReloadWork::Cold) {
                auto cache = File::relative_to(settings.storageDirectory, ".asset-index-v1");
                if (File::is_directory(cache).value_or(false)) {
                    if (auto removed = File::remove_all(cache); !removed)
                        return session.fail(state, removed.error());
                }
            }
        }
        if (work == ReloadWork::Retained) {
            if (retained.size() == 4)
                retained.pop_front();
            retained.push_back(root->content().capture());
        }
        if (work == ReloadWork::FullEdit || work == ReloadWork::SingleEdit ||
            work == ReloadWork::Repeated || work == ReloadWork::Retained) {
            value ^= 1;
            auto result = File::write_file(String(value ? R"({"id":1})" : R"({"id":0})"),
                                           File::relative_to(sources.front(), "active.json"));
            if (!result)
                return session.fail(state, result.error());
        }
        auto begin = Clock::now();
        if (work == ReloadWork::Cold || work == ReloadWork::Warm) {
            auto created = start();
            if (!created)
                return session.fail(state, created.error());
            root = std::move(*created);
        } else {
            if (work == ReloadWork::Switch)
                value ^= 1;
            auto result = work == ReloadWork::Switch     ? root->load_mods({mods[value]})
                          : work == ReloadWork::Repeated ? root->reload()
                                                         : root->reload_changed({});
            if (!result)
                return session.fail(state, result.error());
        }
        if (auto result = read(*root, value); !result)
            return session.fail(state, result.error());
        state.SetIterationTime(std::chrono::duration<double>(Clock::now() - begin).count());
    }
    if (!root)
        return;
    auto usage = root->content().diagnostics();
    auto const& index = usage.current->index;
    state.counters["bytes_read"] = static_cast<double>(index.bytesRead);
    state.counters["bytes_reused"] = static_cast<double>(index.reusedBytes);
    state.counters["files_read"] = static_cast<double>(index.filesRead);
    state.counters["restored_indexes"] = static_cast<double>(index.restoredIndexes);
    state.counters["resident_raw"] = static_cast<double>(index.rawBytes);
    state.counters["retained"] = static_cast<double>(usage.retained.size());
    if (!usage.retained.empty())
        state.counters["shared_oldest"] =
            static_cast<double>(usage.retained.front().sharedWithCurrent);
    if (auto report = root->content().reload_progress().analysis) {
        state.counters["inherited_json"] = static_cast<double>(report->inherited.reusedJson);
        state.counters["incremental"] = report->incremental;
    }
}

enum class CatalogWork { QueueList, QueueSet, SharedFrames, ReferenceCleanup };

void catalog_work(benchmark::State& state, PerformanceBenchmarkSession& session, CatalogWork work) {
    auto directory = File::temporary_directory(session.root.random());
    if (!directory)
        return session.fail(state, directory.error());
    auto removeFixture = make_scope_exit([&] {
        if (auto result = File::remove_all(*directory); !result)
            session.fail(state, result.error());
    });
    if (auto written =
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config"));
        !written)
        return session.fail(state, written.error());
    Buffer png;
    if (auto encoded =
            Image::filled({2, 2}, {255, 255, 255, 255}).write_png(session.root.logger(), png);
        !encoded)
        return session.fail(state, encoded.error());
    auto bytes = png.take_data();
    auto count = static_cast<std::size_t>(state.range(0));
    StringList paths;
    paths.reserve(count);
    for (std::size_t i = 0; i != count; ++i) {
        auto name = String(Star::format("image{}.png", i));
        if (auto stored = File::write_file(bytes, File::relative_to(*directory, name)); !stored)
            return session.fail(state, stored.error());
        paths.push_back("/" + name);
    }
    if (work == CatalogWork::SharedFrames) {
        auto stored = File::write_file(String(R"({"frameGrid":{"size":[2,2],"dimensions":[1,1]}})"),
                                       File::relative_to(*directory, "default.frames"));
        if (!stored)
            return session.fail(state, stored.error());
    }
    Assets::Settings settings{};
    settings.assetTimeToLive = -1;
    settings.referenceImagePixelBudget = 4 * (count / 2);
    auto assets = Assets::create(session.root.logger(), session.root.random(),
                                 session.root.log_map(), settings, {*directory});
    if (!assets)
        return session.fail(state, assets.error());
    auto indexed = (*assets)->scan_extension("png");
    if (!indexed)
        return session.fail(state, indexed.error());
    if (indexed->get().size() != count)
        return session.fail(state, "Fixture PNG catalog count mismatch");
    std::vector<std::shared_ptr<FramesSpecification const>> frames(count);
    std::vector<std::weak_ptr<Image const>> references(count);
    for (auto _ : state) {
        state.PauseTiming();
        (*assets)->hot_reload();
        if (work == CatalogWork::ReferenceCleanup) {
            for (std::size_t i = 0; i != count; ++i) {
                auto image = (*assets)->image(paths[i]);
                if (!image)
                    return session.fail(state, image.error());
                references[i] = *image;
                auto blended = (*assets)->image(paths.front() + "?blendmult=" + paths[i]);
                if (!blended)
                    return session.fail(state, blended.error());
            }
        }
        state.ResumeTiming();
        if (work == CatalogWork::SharedFrames) {
            for (std::size_t i = 0; i != count; ++i) {
                auto spec = (*assets)->image_frames(paths[i]);
                if (!spec)
                    return session.fail(state, spec.error());
                frames[i] = std::move(*spec);
            }
        } else if (work == CatalogWork::ReferenceCleanup) {
            (*assets)->cleanup();
        } else {
            auto queued = work == CatalogWork::QueueSet ? (*assets)->queue_images(indexed->get())
                                                        : (*assets)->queue_images(paths);
            if (!queued)
                return session.fail(state, queued.error());
        }
        state.PauseTiming();
        if (work == CatalogWork::SharedFrames) {
            std::set<std::shared_ptr<FramesSpecification const>> distinct;
            for (auto const& spec : frames) {
                if (!spec || spec->frames.size() != 1)
                    return session.fail(state, "Missing frame grid");
                distinct.insert(spec);
            }
            state.counters["distinct_specs"] = static_cast<double>(distinct.size());
            for (auto& spec : frames)
                spec.reset();
        } else if (work == CatalogWork::ReferenceCleanup) {
            auto alive =
                std::ranges::count_if(references, [](std::weak_ptr<Image const> const& ref) {
                    return !ref.expired();
                });
            if (static_cast<std::size_t>(alive) != count / 2)
                return session.fail(state, "Reference image cleanup did not retain its budget");
        } else if (AssetWorkerBenchmarkAccess::queued_count(**assets) != count) {
            return session.fail(state, "Batch did not enqueue every image");
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(count));
}

}  // namespace

std::expected<void, StarException>
register_assets_performance_benchmarks(PerformanceBenchmarkSession& session) {
    for (auto [name, cached, broken] :
         {std::tuple{"Assets/Media/ValidHits", true, false},
          std::tuple{"Assets/Media/PlaceholderHits", true, true},
          std::tuple{"Assets/Media/ChangingDirectives", false, true}}) {
        benchmark::RegisterBenchmark(name, [&, cached, broken](benchmark::State& state) {
            media_diagnostics(state, session, cached, broken);
        });
    }
    for (auto [name, work] : {std::pair{"Assets/Reload/ColdStart", ReloadWork::Cold},
                              {"Assets/Reload/WarmStart", ReloadWork::Warm},
                              {"Assets/Reload/FullScanEdit", ReloadWork::FullEdit},
                              {"Assets/Reload/SingleEdit", ReloadWork::SingleEdit},
                              {"Assets/Reload/ModSwitch", ReloadWork::Switch},
                              {"Assets/Reload/Repeated", ReloadWork::Repeated},
                              {"Assets/Reload/Retained", ReloadWork::Retained}}) {
        benchmark::RegisterBenchmark(name,
                                     [&, work](benchmark::State& state) {
                                         reload_work(state, session, work);
                                     })
            ->Arg(work == ReloadWork::Switch ? 2048 : 256)
            ->UseManualTime();
    }
    benchmark::RegisterBenchmark("Assets/IdleWorkerDispatch",
                                 [&](benchmark::State& state) {
                                     idle_worker_dispatch(state, session);
                                 })
        ->Arg(0)
        ->Arg(32)
        ->UseRealTime();
    benchmark::RegisterBenchmark("Assets/NarrowPngScan", [&](benchmark::State& state) {
        narrow_catalog_scan(state, session);
    })->UseRealTime();
    for (auto [name, work] :
         {std::pair{"Assets/QueueImageList", CatalogWork::QueueList},
          std::pair{"Assets/QueueImageSet", CatalogWork::QueueSet},
          std::pair{"Assets/SharedDefaultFrames", CatalogWork::SharedFrames},
          std::pair{"Assets/ReferenceBudgetCleanup", CatalogWork::ReferenceCleanup}}) {
        benchmark::RegisterBenchmark(name,
                                     [&, work](benchmark::State& state) {
                                         catalog_work(state, session, work);
                                     })
            ->Arg(128)
            ->UseRealTime();
    }
    benchmark::RegisterBenchmark("Assets/QueuedLuaPatchesAndReclaim",
                                 [&](benchmark::State& state) { asset_workers(state, session); })
        ->Args({64, 1})
        ->Args({256, 1})
        ->Args({256, 4})
        ->UseRealTime();
    benchmark::RegisterBenchmark("Assets/MixedQueuedJsonPatchesAndReclaim",
                                 [&](benchmark::State& state) {
                                     asset_workers(state, session, true);
                                 })
        ->Args({256, 1})
        ->Args({256, 2})
        ->Args({256, 4})
        ->UseRealTime();
    return {};
}

}  // namespace Star
