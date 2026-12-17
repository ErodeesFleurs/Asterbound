#include <cstdio>
import std;
import star.byte_array;
import star.file;
import star.format;
import star.game_types;
import star.io_device;
import star.json;
import star.logging;
import star.native_runtime;
import star.numeric_option;
import star.option_parser;
import star.output_proxy;
import star.random;
import star.root;
import star.root_loader;
import star.string;
import star.vector;
import star.version_option_parser;
import star.world_replay;
import star.world_server;
import star.world_storage;

using namespace Star;
namespace {
std::expected<std::shared_ptr<WorldServer>, StarException>
open_snapshot(Root& root, OptionParser::Options const& options) {
    if (auto input = options.first_parameter("world")) {
        auto chunks = WorldStorage::get_world_chunks_from_file(root.logger(), input->get());
        if (!chunks)
            return std::unexpected(std::move(chunks.error()));
        return WorldServer::create(root, *chunks);
    }
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return WorldServer::create(root, Vec2U(128, 128), std::move(*storage));
}

std::expected<void, StarException> run(std::span<String const> argv) {
    auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, false, {}});
    if (!loader)
        return std::unexpected(std::move(loader.error()));
    using Parameter = std::pair<std::string_view, std::string_view>;
    for (auto [key, help] : {Parameter{"record", "write a new recording"},
                             Parameter{"replay", "verify an existing recording"},
                             Parameter{"world", "read a world into memory for recording"},
                             Parameter{"steps", "number of ticks to record (default 60)"}}) {
        if (auto added = loader->add_parameter(key, key, OptionParser::Optional, help); !added)
            return std::unexpected(std::move(added.error()));
    }
    auto parsed = loader->command_parse_or_die(argv);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto& [settings, options] = *parsed;
    auto record = options.first_parameter("record");
    auto replay = options.first_parameter("replay");
    if (bool(record) == bool(replay) ||
        (replay && (options.first_parameter("world") || options.first_parameter("steps"))))
        return std::unexpected(StarException("Use -record FILE [-world WORLD] [-steps N] or -replay FILE"));
    settings.mixRandomEntropy = false;
    settings.includeUGC = false;
    settings.runtimeConfigFile.reset();
    auto created = Root::create(std::move(settings));
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto& root = **created;
    if (auto loaded = root.fully_load(); !loaded)
        return std::unexpected(std::move(loaded.error()));
    root.random().seed(0);
    if (replay) {
        auto recording = WorldReplayRecording::load(replay->get());
        if (!recording)
            return std::unexpected(std::move(recording.error()));
        auto player = WorldReplayPlayer::create(root, *recording);
        if (!player)
            return std::unexpected(std::move(player.error()));
        auto result = player->run();
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (!result->matched)
            return std::unexpected(StarException(result->diagnostic.utf8()));
        return Star::print("Matched {} ticks\n", result->stepsReplayed);
    }
    auto exists = File::exists(record->get());
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (*exists)
        return std::unexpected(StarException("Recording destination already exists"));
    auto steps = numeric_option<unsigned>(options, "steps", 60, EmptyParameterList::Reject);
    if (!steps)
        return std::unexpected(std::move(steps.error()));
    if (!*steps)
        return std::unexpected(StarException("Expected at least one tick"));
    auto world = open_snapshot(root, options);
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto recorder = WorldReplayRecorder::attach(**world);
    if (!recorder)
        return std::unexpected(std::move(recorder.error()));
    auto const& timing = root.timing();
    for (unsigned i = 0; i < *steps; ++i) {
        if (auto tick = recorder->update(timing.server_time_step() * timing.time_scale()); !tick)
            return std::unexpected(std::move(tick.error()));
    }
    auto recording = std::move(*recorder).finish();
    if (!recording)
        return std::unexpected(std::move(recording.error()));
    if (auto closed = (*world)->close(); !closed)
        return std::unexpected(std::move(closed.error()));
    return recording->save(record->get());
}
}  // namespace

int main(int argc, char** argv) {
    auto runtime = NativeRuntime::create();
    auto result = runtime ? run(native_arguments(argc, argv))
                          : std::unexpected(std::move(runtime.error()));
    if (!result) {
        (void)Star::print(*stderr, "{}\n", result.error().what());
        return 1;
    }
    return 0;
}
