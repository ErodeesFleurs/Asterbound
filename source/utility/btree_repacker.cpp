#include <cstdio>
import star.algorithm;
import star.set;
import star.io_device;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.data_stream_devices;
import star.thread;
import star.btree_database;
import star.file;
import star.string;
import star.ordered_set;
import star.option_parser;
import std;
import star.format;
import star.output_proxy;
import star.version_option_parser;
import star.logging;
import star.native_runtime;

import star.byte_array;
using namespace Star;

[[nodiscard]]
static std::expected<int, StarException> repack_btree(std::span<String const> argv) {
    Logger logger;
    auto startTime = std::chrono::steady_clock::now();

    auto parser = VersionOptionParser::create();
    if (!parser)
        return std::unexpected(std::move(parser.error()));
    auto& optionParser = *parser;
    optionParser.set_version_name("Btree Repacker");
    optionParser.set_summary("Repacks a Starbound BTree file to shrink its file size");
    optionParser.add_argument("input file path", OptionParser::Required,
                              "Path to the BTree to be repacked");
    optionParser.add_argument("output filename", OptionParser::Optional, "Output BTree file");

    auto parsed = optionParser.command_parse_or_die(argv);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto& opts = *parsed;
    auto inputArgument = opts.arguments.at(0);
    if (!inputArgument)
        return std::unexpected(std::move(inputArgument.error()));
    auto const& bTreePath = inputArgument->get();
    String outputFilename =
        opts.arguments.size() > 1 ? std::move(opts.arguments[1]) : bTreePath + ".repack";

    auto outputDirectory = File::full_path(File::dir_name(outputFilename));
    if (!outputDirectory)
        return std::unexpected(std::move(outputDirectory.error()));
    outputFilename = File::relative_to(*outputDirectory, File::base_name(outputFilename));
    // Open the old database.
    BTreeDatabase db(logger);
    auto inputFile = File::open(bTreePath, IOMode::Read);
    if (!inputFile)
        return std::unexpected(std::move(inputFile.error()));
    if (auto attached = db.set_io_device(std::move(*inputFile)); !attached)
        return std::unexpected(std::move(attached.error()));
    if (auto opened = db.open(); !opened)
        return std::unexpected(std::move(opened.error()));

    // Never open the requested output for writing: it may be the input, or
    // another name for it. Only the process that creates this stage can clean it up.
    String stagePath = outputFilename + ".new";
    auto stage = File::create_new_read_write(stagePath);
    if (!stage)
        return std::unexpected(std::move(stage.error()));
    auto cleanup = make_scope_exit([&] {
        if (auto removed = File::remove(stagePath); !removed)
            EmergencyLog::error("Could not remove repack staging file '{}': {}", stagePath,
                                removed.error().what());
    });

    BTreeDatabase destination(logger, db.content_identifier(), db.key_size());
    if (auto attached = destination.set_io_device(std::move(*stage)); !attached)
        return std::unexpected(std::move(attached.error()));
    if (auto configured = destination.set_block_size(db.block_size()); !configured)
        return std::unexpected(std::move(configured.error()));
    if (auto configured = destination.set_auto_commit(false); !configured)
        return std::unexpected(std::move(configured.error()));
    if (auto opened = destination.open(); !opened)
        return std::unexpected(std::move(opened.error()));
    if (auto written = Star::print("Repacking {}...\n", bTreePath); !written)
        return std::unexpected(std::move(written.error()));

    std::uint64_t count = 0, overwritten = 0;
    bool destinationFailed = false;
    auto visitor = [&](ByteArray const& key,
                       ByteArray const& data) -> std::expected<void, StarException> {
        auto inserted = destination.insert(key, data);
        if (!inserted) {
            destinationFailed = true;
            return std::unexpected(std::move(inserted.error()));
        }
        if (*inserted)
            ++overwritten;
        ++count;
        return {};
    };
    auto errorHandler =
        [&](String const& error,
            ExceptionDiagnostic const& diagnostic) -> std::expected<void, StarException> {
        // recover_all also routes visitor failures here. Only damaged source
        // nodes can be skipped; a failed insert invalidates the entire output.
        if (destinationFailed)
            return std::unexpected(DBException("Error writing destination BTree", diagnostic));
        if (auto written =
                Star::print("{}: {}\n", error, Star::output_exception(diagnostic, false));
            !written)
            return std::unexpected(std::move(written.error()));
        return {};
    };
    auto recovered = db.recover_all(visitor, errorHandler);
    if (!recovered)
        return std::unexpected(std::move(recovered.error()));

    if (auto closed = db.close(true); !closed)
        return std::unexpected(std::move(closed.error()));
    if (auto committed = destination.commit(); !committed)
        return std::unexpected(std::move(committed.error()));
    if (auto closed = destination.close(true); !closed)
        return std::unexpected(std::move(closed.error()));
    if (auto replaced = File::rename(stagePath, outputFilename); !replaced)
        return std::unexpected(std::move(replaced.error()));
    cleanup.release();

    // The replacement has already succeeded. A broken output stream cannot undo it.
    if (auto written =
            Star::print("Repacked BTree to {} in {:.6f}s\n({} inserts, {} overwritten)\n",
                        outputFilename,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime)
                            .count(),
                        count, overwritten);
        !written)
        EmergencyLog::error("Could not report successful repack: {}", written.error().what());
    return 0;
}

int main(int argc, char** argv) {
    auto nativeRuntime = NativeRuntime::create();
    if (!nativeRuntime) {
        if (auto written =
                Star::print(*stderr, "Exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(nativeRuntime.error()),
                                                   true));
            !written)
            return 1;
        return 1;
    }
    auto result = repack_btree(native_arguments(argc, argv));
    if (!result) {
        if (auto written =
                Star::print(*stderr, "Exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(result.error()), true));
            !written)
            return 1;
        return 1;
    }
    return *result;
}
