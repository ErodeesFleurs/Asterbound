#include <benchmark/benchmark.h>

import std;
import star.algorithm;
import star.asset_source;
import star.btree_database;
import star.byte_array;
import star.benchmark_asset_provider;
import star.file;
import star.format;
import star.io_device;
import star.logging;
import star.random;
import star.string;

namespace {

std::expected<Star::StreamOffset, Star::StarException> asset_length(Star::AssetSource& source,
                                                                    Star::String const& path) {
    return source.file_size(path);
}

using benchmark_fixtures::AssetKind;
using benchmark_fixtures::deterministic_bytes;

void asset_lengths(benchmark::State& state, AssetKind kind) {
    auto count = static_cast<std::size_t>(state.range(0));
    benchmark_fixtures::
        with_asset_provider(state, kind, count, "file-benchmark",
                            "Asset provider indexed an incorrect number of deterministic files",
                            [&](auto const& source, auto const& paths, auto const& payloads) {
                                std::vector<Star::StreamOffset> lengths(count);
                                Star::StreamOffset expectedTotal = 0;
                                for (auto const& payload : payloads)
                                    expectedTotal +=
                                        static_cast<Star::StreamOffset>(payload.size());
                                // Confirm consumer-visible bytes and metadata before sampling. Neither file
                                // creation, packing, scanning nor these reads are part of the length query.
                                Star::StreamOffset verifiedTotal = 0;
                                for (std::size_t i = 0; i != count; ++i) {
                                    auto bytes = source->read(paths[i]);
                                    auto length = asset_length(*source, paths[i]);
                                    if (!bytes || !length) {
                                        state.SkipWithError(!bytes ? bytes.error().what()
                                                                   : length.error().what());
                                        return;
                                    }
                                    if (*bytes != payloads[i] ||
                                        *length !=
                                            static_cast<Star::StreamOffset>(payloads[i].size())) {
                                        state.SkipWithError("Asset provider returned incorrect "
                                                            "bytes or metadata length");
                                        return;
                                    }
                                    verifiedTotal += *length;
                                }
                                if (verifiedTotal != expectedTotal) {
                                    state.SkipWithError(
                                        "Asset provider returned an incorrect total length");
                                    return;
                                }
                                for (auto _ : state) {
                                    (void)_;
                                    bool valid = true;
                                    for (std::size_t i = 0; i != count; ++i) {
                                        auto length = asset_length(*source, paths[i]);
                                        if (!length) {
                                            state.SkipWithError(length.error().what());
                                            valid = false;
                                            break;
                                        }
                                        lengths[i] = *length;
                                    }
                                    if (!valid)
                                        break;
                                    benchmark::ClobberMemory();
                                    state.PauseTiming();
                                    Star::StreamOffset total = 0;
                                    char const* validationError = nullptr;
                                    for (std::size_t i = 0; i != count; ++i) {
                                        if (lengths[i] !=
                                            static_cast<Star::StreamOffset>(payloads[i].size())) {
                                            validationError = "Timed asset length query returned "
                                                              "an incorrect length";
                                            break;
                                        }
                                        total += lengths[i];
                                    }
                                    if (!validationError && total != expectedTotal)
                                        validationError =
                                            "Timed asset length batch returned an incorrect total";
                                    state.ResumeTiming();
                                    if (validationError) {
                                        state.SkipWithError(validationError);
                                        break;
                                    }
                                }
                                state.SetItemsProcessed(state.iterations() *
                                                        static_cast<std::int64_t>(count));
                                state.SetLabel(
                                    "warm deterministic size queries; scan/pack/readback untimed; "
                                    "not whole Assets startup");
                            });
}

constexpr std::size_t BTREE_KEY_COUNT = 64;
constexpr std::size_t BTREE_SEED_COUNT = BTREE_KEY_COUNT / 2;
constexpr std::size_t BTREE_BLOCK_SIZE = 4096;
constexpr std::size_t BTREE_SEED_VALUE_SIZE = 12288;

struct BTreeFixture {
    Star::Logger logger;
    Star::String path;
    std::shared_ptr<Star::File> device;
    std::unique_ptr<Star::BTreeDatabase> database;
    Star::ByteArray seedFile;
    std::array<Star::ByteArray, BTREE_KEY_COUNT> keys;
    std::array<Star::ByteArray, BTREE_KEY_COUNT> seedValues;
    std::array<Star::ByteArray, BTREE_KEY_COUNT> insertedValues;
    std::array<Star::ByteArray, BTREE_KEY_COUNT> overwrittenValues;
    std::array<bool, BTREE_KEY_COUNT * 2> overwriteResults{};

    std::expected<void, Star::StarException> open_database() {
        device = std::make_shared<Star::File>(path);
        database = std::make_unique<Star::BTreeDatabase>(logger, "FileBenchmark", 4);
        if (auto result = database->set_auto_commit(false); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = database->set_block_size(BTREE_BLOCK_SIZE); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = database->set_io_device(device); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = database->open(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }

    std::expected<void, Star::StarException> close_database() {
        if (database && database->is_open()) {
            if (auto result = database->close(true); !result)
                return std::unexpected(std::move(result.error()));
        } else if (device && device->is_open()) {
            if (auto result = device->close(); !result)
                return std::unexpected(std::move(result.error()));
        }
        database.reset();
        device.reset();
        return {};
    }

    std::expected<void, Star::StarException> initialize(Star::String filePath,
                                                        std::size_t valueSize) {
        path = std::move(filePath);
        for (std::size_t i = 0; i != BTREE_KEY_COUNT; ++i) {
            keys[i] = Star::ByteArray(4, '\0');
            for (unsigned byte = 0; byte != 4; ++byte)
                keys[i][byte] = static_cast<char>((i >> ((3 - byte) * 8)) & 255);
            seedValues[i] = deterministic_bytes(BTREE_SEED_VALUE_SIZE, i, 0);
            insertedValues[i] = deterministic_bytes(valueSize, i, 1);
            overwrittenValues[i] = deterministic_bytes(valueSize, i, 2);
        }
        if (auto result = open_database(); !result)
            return result;
        for (std::size_t i = 0; i != BTREE_SEED_COUNT; ++i) {
            auto inserted = database->insert(keys[i], seedValues[i]);
            if (!inserted)
                return std::unexpected(std::move(inserted.error()));
            if (*inserted)
                return std::unexpected(
                    Star::StarException("Fresh BTree fixture unexpectedly overwrote a key"));
        }
        if (auto result = database->commit(); !result)
            return result;
        if (auto result = verify(false); !result)
            return result;
        if (auto result = close_database(); !result)
            return result;
        auto bytes = Star::File::read_file(path);
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        seedFile = std::move(*bytes);
        return reset();
    }

    std::expected<void, Star::StarException> reset() {
        if (auto result = close_database(); !result)
            return result;
        if (auto result = Star::File::write_file(seedFile, path); !result)
            return result;
        if (auto result = open_database(); !result)
            return result;
        // Flush restoration outside timing: the measured commit must not also
        // absorb dirty pages from writing the seed snapshot.
        return device->sync();
    }

    std::expected<void, Star::StarException> reopen() {
        if (auto result = close_database(); !result)
            return result;
        return open_database();
    }

    std::expected<void, Star::StarException> stage_batch() {
        for (std::size_t i = 0; i != BTREE_KEY_COUNT; ++i) {
            auto result = database->insert(keys[i], insertedValues[i]);
            if (!result)
                return std::unexpected(std::move(result.error()));
            overwriteResults[i] = *result;
        }
        for (std::size_t i = 0; i != BTREE_KEY_COUNT; ++i) {
            auto result = database->insert(keys[i], overwrittenValues[i]);
            if (!result)
                return std::unexpected(std::move(result.error()));
            overwriteResults[BTREE_KEY_COUNT + i] = *result;
        }
        return {};
    }

    std::expected<void, Star::StarException> verify_overwrite_results() const {
        for (std::size_t i = 0; i != BTREE_KEY_COUNT; ++i) {
            if (overwriteResults[i] != (i < BTREE_SEED_COUNT) ||
                !overwriteResults[BTREE_KEY_COUNT + i])
                return std::unexpected(Star::StarException(
                    "BTree insert/overwrite status did not match the fixed dataset"));
        }
        return {};
    }

    std::expected<void, Star::StarException> verify(bool staged) {
        auto count = database->record_count();
        if (!count)
            return std::unexpected(std::move(count.error()));
        if (*count != (staged ? BTREE_KEY_COUNT : BTREE_SEED_COUNT))
            return std::unexpected(
                Star::StarException("BTree record count did not match the fixed dataset"));
        for (std::size_t i = 0; i != BTREE_KEY_COUNT; ++i) {
            auto found = database->find(keys[i]);
            if (!found)
                return std::unexpected(std::move(found.error()));
            bool expectedPresent = staged || i < BTREE_SEED_COUNT;
            if (found->has_value() != expectedPresent)
                return std::unexpected(Star::StarException(
                    "BTree key presence did not survive stage/rollback/commit/reopen"));
            if (expectedPresent && **found != (staged ? overwrittenValues[i] : seedValues[i]))
                return std::unexpected(Star::StarException(
                    "BTree value bytes did not survive stage/rollback/commit/reopen"));
        }
        return {};
    }

    std::expected<void, Star::StarException> preflight() {
        if (auto result = stage_batch(); !result)
            return result;
        if (auto result = verify_overwrite_results(); !result)
            return result;
        if (auto result = verify(true); !result)
            return result;
        if (auto result = database->rollback(); !result)
            return result;
        if (auto result = verify(false); !result)
            return result;
        if (auto result = reopen(); !result)
            return result;
        if (auto result = verify(false); !result)
            return result;
        if (auto result = stage_batch(); !result)
            return result;
        if (auto result = verify_overwrite_results(); !result)
            return result;
        if (auto result = database->commit(); !result)
            return result;
        if (auto result = verify(true); !result)
            return result;
        if (auto result = reopen(); !result)
            return result;
        if (auto result = verify(true); !result)
            return result;
        return reset();
    }
};

enum class BTreeOperation { commit, rollback, concurrent_lookup };

void concurrent_lookup(benchmark::State& state, BTreeFixture& fixture) {
    constexpr unsigned SWEEPS = 8;
    auto lookup = [&](std::size_t offset) {
        for (unsigned pass = 0; pass < SWEEPS; ++pass) {
            for (std::size_t i = 0; i < BTREE_KEY_COUNT; ++i) {
                auto index = (i + offset) % BTREE_KEY_COUNT;
                auto found = fixture.database->contains(fixture.keys[index]);
                if (!found || *found != (index < BTREE_SEED_COUNT))
                    return false;
            }
        }
        return true;
    };
    if (!lookup(0)) {
        state.SkipWithError("Incorrect B-tree lookup during cache warmup");
        return;
    }
    std::barrier rendezvous(2);
    bool stop = false;
    bool workerOk = true;
    std::jthread reader([&] {
        for (;;) {
            rendezvous.arrive_and_wait();
            if (stop)
                return;
            workerOk = lookup(BTREE_SEED_COUNT);
            rendezvous.arrive_and_wait();
        }
    });
    for (auto _ : state) {
        rendezvous.arrive_and_wait();
        auto callerOk = lookup(0);
        rendezvous.arrive_and_wait();
        if (!callerOk || !workerOk) {
            state.SkipWithError("Concurrent B-tree lookup returned wrong membership");
            break;
        }
    }
    stop = true;
    rendezvous.arrive_and_wait();
    state.SetItemsProcessed(state.iterations() * 2 * SWEEPS * BTREE_KEY_COUNT);
}

void btree_transactions(benchmark::State& state, BTreeOperation operation) {
    auto random = Star::RandomService::create();
    if (!random) {
        state.SkipWithError(random.error().what());
        return;
    }
    auto temporary = Star::File::temporary_directory(**random);
    if (!temporary) {
        state.SkipWithError(temporary.error().what());
        return;
    }
    auto cleanup = Star::make_scope_exit([&] {
        auto removed = Star::File::remove_all(*temporary);
        if (!removed)
            state.SkipWithError(removed.error().what());
    });
    BTreeFixture fixture;
    auto initialized = fixture.initialize(Star::File::relative_to(*temporary, "database.db"),
                                          static_cast<std::size_t>(state.range(0)));
    if (!initialized) {
        state.SkipWithError(initialized.error().what());
        return;
    }
    if (operation == BTreeOperation::concurrent_lookup) {
        concurrent_lookup(state, fixture);
        if (auto closed = fixture.close_database(); !closed)
            state.SkipWithError(closed.error().what());
        return;
    }
    bool commit = operation == BTreeOperation::commit;
    if (auto result = fixture.preflight(); !result) {
        state.SkipWithError(result.error().what());
        return;
    }
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        // Restore the exact committed file, reopen with empty caches and no staged
        // buffers. Every batch reaches first-unstaged full-block replacement, not
        // just subsequent writes to an already materialized transaction overlay.
        auto result = fixture.reset();
        state.ResumeTiming();
        if (!result) {
            state.SkipWithError(result.error().what());
            break;
        }
        result = fixture.stage_batch();
        state.PauseTiming();
        if (result)
            result = fixture.verify_overwrite_results();
        if (result)
            result = fixture.verify(true);
        state.ResumeTiming();
        if (!result) {
            state.SkipWithError(result.error().what());
            break;
        }
        result = commit ? fixture.database->commit() : fixture.database->rollback();
        state.PauseTiming();
        if (result)
            result = fixture.verify(commit);
        if (result)
            result = fixture.reopen();
        if (result)
            result = fixture.verify(commit);
        state.ResumeTiming();
        if (!result) {
            state.SkipWithError(result.error().what());
            break;
        }
    }
    if (auto result = fixture.close_database(); !result)
        state.SkipWithError(result.error().what());
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(BTREE_KEY_COUNT * 2));
    state.SetLabel(
        commit
            ? "128 mutations: 32 insert + 96 overwrite; real commit/sync timed; 4096-byte blocks; "
              "snapshot "
              "reset/readback/reopen untimed"
            : "128 mutations: 32 insert + 96 overwrite; rollback/root-read/resize timed, no fsync; "
              "4096-byte blocks; snapshot reset/readback/reopen untimed");
}

void asset_lengths_directory(benchmark::State& state) {
    asset_lengths(state, AssetKind::directory);
}
void asset_lengths_packed(benchmark::State& state) {
    asset_lengths(state, AssetKind::packed);
}
void asset_lengths_memory(benchmark::State& state) {
    asset_lengths(state, AssetKind::memory);
}
void btree_stage_rollback(benchmark::State& state) {
    btree_transactions(state, BTreeOperation::rollback);
}
void btree_commit(benchmark::State& state) {
    btree_transactions(state, BTreeOperation::commit);
}
void btree_cache_readers(benchmark::State& state) {
    btree_transactions(state, BTreeOperation::concurrent_lookup);
}

BENCHMARK(asset_lengths_directory)
    ->Name("File/AssetLengths/Directory")
    ->Arg(256)
    ->Arg(4096)
    ->UseRealTime();
BENCHMARK(asset_lengths_packed)
    ->Name("File/AssetLengths/Packed")
    ->Arg(256)
    ->Arg(4096)
    ->UseRealTime();
BENCHMARK(asset_lengths_memory)
    ->Name("File/AssetLengths/Memory")
    ->Arg(256)
    ->Arg(4096)
    ->UseRealTime();
BENCHMARK(btree_stage_rollback)
    ->Name("File/BTree/StageRollback")
    ->Arg(64)
    ->Arg(12288)
    ->UseRealTime();
BENCHMARK(btree_commit)->Name("File/BTree/Commit")->Arg(64)->Arg(12288)->UseRealTime();
BENCHMARK(btree_cache_readers)->Name("File/BTree/ConcurrentLookup")->Arg(64)->UseRealTime();

}  // namespace
