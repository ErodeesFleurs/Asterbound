import std;
import star.assets;
import star.audio;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.entity_rendering;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.list;
import star.mixer;
import star.net_compatibility;
import star.net_element;
import star.net_packets;
import star.random;
import star.root;
import star.sky;
import star.songbook;
import star.string;
import star.time;
import star.universe_client;
import star.vector;
import star.world;
import star.world_client;
import star.world_template;

using namespace Star;

namespace {

bool check(bool passed, std::string_view message,
           std::source_location at = std::source_location::current()) {
    return GameTest::check(passed, message, at);
}

bool checked(std::expected<void, StarException> const& result, std::string_view operation,
             std::source_location at = std::source_location::current()) {
    return result || check(false, std::format("{}: {}", operation, result.error().what()), at);
}

constexpr unsigned sample_rate = 1000;  // One mono frame per wall-clock millisecond.
constexpr unsigned base_frames = 4000;
constexpr unsigned clear_frames = 4200;
constexpr unsigned amber_frames = 4300;
constexpr unsigned late_frames = 4400;
constexpr unsigned repaired_frames = 4600;
constexpr std::int16_t sample_value = 12000;
constexpr double world_seconds = 34.0;
constexpr std::int64_t world_milliseconds = 34000;
constexpr std::string_view probe_tuning = R"({"fadeout":0,"mapping":{
  "60":{"f":100,"file":"/songprobe/base.wav"}, "61":{"f":200},
  "62":{"f":220,"file":"/songprobe/late.wav"},
  "63":{"f":230,"file":"/songprobe/never.wav"},
  "64":{"f":240,"file":"/songprobe/clear.wav"},
  "65":{"f":250,"file":"/songprobe/clear.wav"},
  "67":{"f":270,"files":["/songprobe/clear.wav","/songprobe/amber.wav"]},
  "68":{"f":280,"file":"/songprobe/amber.wav"},
  "70":{"f":300,"file":"/songprobe/base.wav"}}})";
constexpr std::string_view other_tuning = R"({"fadeout":0,"mapping":{
  "60":{"f":100,"file":"/songprobe/amber.wav"}}})";
constexpr std::string_view keys = R"({"keys":{
  "c":[0,0,0,0,0,0,0],"songalias":"G major","gmaj":[0,0,0,1,0,0,0],
  "cyclea":"cycleb","cycleb":"cyclea"}})";
constexpr std::string_view fixed_keys = R"({"keys":{"c":[0,0,0,0,0,0,0],"cyclea":"c"}})";

Json score(String abc) {
    return JsonObject{{"abc", std::move(abc)}};
}

bool warm_music_assets(Assets const& assets) {
    return check(assets.json("/songbook.config:keys") &&
                     assets.json("/sfx/instruments/songprobe/tuning.config") &&
                     assets.json("/sfx/instruments/songother/tuning.config") &&
                     assets.audio("/songprobe/base.wav") && assets.audio("/songprobe/clear.wav") &&
                     assets.audio("/songprobe/amber.wav"),
                 "warm the fixed tuning and valid PCM samples");
}

struct SongbookFixture {
    String directory;
    String overlay;
    Root::Settings settings;
    std::unique_ptr<Root> root;
    std::shared_ptr<Assets const> assets;
    std::shared_ptr<UniverseClient> universe;
    std::shared_ptr<WorldClient> world;

    ~SongbookFixture() {
        if (world)
            checked(world->close(), "close Songbook client world");
        world.reset();
        universe.reset();
        assets.reset();
        root.reset();
        if (!directory.empty())
            check(bool(File::remove_all(directory)), "remove Songbook asset overlay");
    }

    bool write_text(String const& relative, std::string_view contents) const {
        return checked(File::write_file(String(contents), File::relative_to(overlay, relative)),
                       relative.utf8());
    }

    bool write_wave(String const& relative, unsigned frames) const {
        ByteArray bytes;
        auto text = [&](std::string_view value) { bytes.append(std::span(value)); };
        auto little_endian = [&](std::uint32_t value, unsigned width) {
            for (unsigned i = 0; i < width; ++i)
                bytes.push_back(static_cast<char>(value >> (8 * i)));
        };
        bytes.reserve(44 + frames * 2);
        text("RIFF");
        little_endian(36 + frames * 2, 4);
        text("WAVEfmt ");
        little_endian(16, 4);
        little_endian(1, 2);
        little_endian(1, 2);
        little_endian(sample_rate, 4);
        little_endian(sample_rate * 2, 4);
        little_endian(2, 2);
        little_endian(16, 2);
        text("data");
        little_endian(frames * 2, 4);
        for (unsigned i = 0; i < frames; ++i)
            little_endian(sample_value, 2);
        return checked(File::write_file(bytes, File::relative_to(overlay, relative)),
                       relative.utf8());
    }

    bool initialize(GameTest& fixture) {
        auto temporary = File::temporary_directory(fixture.root().random());
        if (!check(bool(temporary), "create a private Songbook fixture directory"))
            return false;
        directory = std::move(*temporary);
        overlay = File::relative_to(directory, "assets");
        if (!check(bool(File::create_directories(
                       File::relative_to(overlay, "sfx/instruments/songprobe"))) &&
                       bool(File::create_directories(
                           File::relative_to(overlay, "sfx/instruments/songother"))) &&
                       bool(File::create_directories(File::relative_to(overlay, "songprobe"))),
                   "create instrument overlay") ||
            !write_text("sfx/instruments/songprobe/tuning.config", probe_tuning) ||
            !write_text("sfx/instruments/songother/tuning.config", other_tuning) ||
            !write_text("songbook.config", keys) ||
            !write_wave("songprobe/base.wav", base_frames) ||
            !write_wave("songprobe/clear.wav", clear_frames) ||
            !write_wave("songprobe/amber.wav", amber_frames) ||
            !write_text("songprobe/late.wav", "invalid WAV") ||
            !write_text("songprobe/never.wav", "invalid WAV"))
            return false;

        settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.assetsSettings.missingAudio.reset();
        settings.storageDirectory = File::relative_to(directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        settings.mixRandomEntropy = false;
        auto opened = Root::create(settings);
        if (!check(bool(opened), opened ? "open private Songbook Root" : opened.error().what()))
            return false;
        root = std::move(*opened);
        auto loaded = root->assets();
        if (!check(bool(loaded), loaded ? "load isolated Songbook assets" : loaded.error().what()))
            return false;
        assets = std::move(*loaded);
        if (!warm_music_assets(*assets))
            return false;
        auto created =
            UniverseClient::create(*root, {}, {}, File::relative_to(directory, "client"));
        if (!check(bool(created), created ? "create real client universe" : created.error().what()))
            return false;
        universe = std::move(*created);
        auto client = WorldClient::create(*root, MIN_CLIENT_SUB_WORLD_ID, *universe);
        if (!check(bool(client),
                   client ? "create headless native client world" : client.error().what()))
            return false;
        world = std::move(*client);
        auto empty_world = WorldTemplate::create(*root, Vec2U(128, 128));
        if (!check(bool(empty_world), "create native world template"))
            return false;
        auto world_bytes = (*empty_world)->store();
        auto sky = Sky::create(*root, (*empty_world)->sky_parameters(), false);
        if (!check(world_bytes && sky, "prepare WorldStart assets"))
            return false;
        (*sky)->set_epoch_time(world_seconds);
        auto sky_state = (*sky)->write_update();
        if (!check(bool(sky_state), "encode WorldStart sky epoch"))
            return false;
        auto packet = std::make_shared<WorldStartPacket>();
        packet->clientId = MIN_CLIENT_CONNECTION_ID;
        packet->templateData = std::move(*world_bytes);
        packet->skyData = std::move(sky_state->first);
        packet->playerStart = packet->playerRespawn = {64, 64};
        packet->respawnInWorld = true;
        packet->worldProperties = JsonObject{};
        return checked(world->handle_incoming_packets({packet}),
                       "enter real native client world") &&
               check(world->in_world() && world->is_client() &&
                         world->epoch_time() == world_seconds,
                     "Songbook fixture uses a nonzero world epoch distinct from wall time");
    }

    std::shared_ptr<Songbook> songbook() const {
        auto book = Songbook::create(*root, "human");
        if (!check(bool(book), book ? "construct native Songbook" : book.error().what()))
            return {};
        (*book)->keep_alive("songprobe", {7, 11});
        return std::move(*book);
    }
};

struct AudioSink : NullRenderCallback {
    std::vector<std::shared_ptr<AudioInstance>> accepted;
    std::shared_ptr<AudioInstance> refused;
    std::function<void()> on_first;
    unsigned attempts = 0;
    unsigned reject_attempt = 0;

    std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance> audio) override {
        if (++attempts == reject_attempt) {
            refused = std::move(audio);
            return std::unexpected(StarException("test render sink refused one voice"));
        }
        if (on_first) {
            auto reenter = std::exchange(on_first, {});
            reenter();
        }
        accepted.push_back(std::move(audio));
        return {};
    }
};

bool is_sample(std::shared_ptr<AudioInstance> const& voice, unsigned frames) {
    auto length = voice->total_time();
    return length && std::abs(*length * sample_rate - frames) < 0.01 &&
           voice->mixer_group() == MixerGroup::Instruments;
}

bool mix_cancelled(Root& root, std::shared_ptr<AudioInstance> const& voice) {
    Mixer mixer(root.logger(), sample_rate, 1);
    std::array<std::int16_t, 1200> output;
    return checked(mixer.play(voice), "enqueue cancelled voice in the real mixer") &&
           checked(mixer.read(output, output.size()),
                   "render past cancelled voice's scheduled onset") &&
           check(voice->finished() &&
                     std::ranges::all_of(output, [](auto frame) { return frame == 0; }),
                 "cancelled voice retires without emitting PCM");
}

struct EpochBounds {
    std::int64_t first;
    std::int64_t last;
};

bool check_wire_onset(Root& root, std::shared_ptr<AudioInstance> const& voice, EpochBounds epoch) {
    Mixer mixer(root.logger(), sample_rate, 1);
    std::array<std::int16_t, 500> output;
    if (!checked(mixer.play(voice), "enqueue a scheduled voice in the real mixer"))
        return false;
    auto before = time::milliseconds_since_epoch();
    auto mixed = mixer.read(output, output.size());
    auto after = time::milliseconds_since_epoch();
    if (!checked(mixed, "read a window of scheduled PCM"))
        return false;
    auto non_silent = [](auto frame) { return frame != 0; };
    auto first = std::ranges::find_if(output, non_silent) - output.begin();
    return check(first < std::ssize(output) && output[first] == sample_value,
                 "selected sample really mixes nonempty PCM") &&
           check(first >= std::max<std::int64_t>(0, epoch.first - after - 1) &&
                     first <= std::max<std::int64_t>(0, epoch.last - before + 1),
                 std::format("PCM onset {} matches the replica clock", first));
}

bool check_note_window(SongbookFixture const& fixture, std::shared_ptr<AudioInstance> const& voice,
                       std::int64_t start, int duration, float pitch) {
    // Compare the score with an independently scheduled voice in the same callback:
    // both channels see exactly the same wall instant and mixer frame rounding.
    auto clip = fixture.assets->audio("/songprobe/base.wav");
    if (!check(bool(clip), "load PCM reference"))
        return false;
    auto expected = AudioInstance::create(**clip);
    if (!check(bool(expected), "create PCM reference"))
        return false;
    auto& reference = **expected;
    reference.set_mixer_group(MixerGroup::Instruments);
    reference.set_clock_start(start);
    reference.set_clock_stop(start + duration, 0);
    reference.set_pitch_multiplier(pitch);
    reference.set_position(Vec2F(1, 0));
    voice->set_position(Vec2F(0, 0));
    Mixer mixer(fixture.root->logger(), sample_rate, 2);
    auto pan = [](Vec2F position, float,
                  std::span<float> attenuation) -> std::expected<void, StarException> {
        attenuation[0] = position[0];
        attenuation[1] = 1.0f - position[0];
        return {};
    };
    constexpr std::size_t frames = 900;
    std::array<std::int16_t, 2 * frames> output;
    if (!checked(mixer.play(voice), "submit Songbook voice") ||
        !checked(mixer.play(*expected), "submit reference voice") ||
        !checked(mixer.update(0, pan), "isolate mixer channels") ||
        !checked(mixer.read(output, frames), "read both PCM windows together"))
        return false;
    for (std::size_t i = 0; i < frames; ++i) {
        if (output[2 * i] != output[2 * i + 1])
            return check(false,
                         std::format("scheduled PCM differs at frame {} (start {}, duration {} ms)",
                                     i, start, duration));
    }
    auto observed = voice->current_time();
    auto control = reference.current_time();
    return check(voice->finished() && reference.finished() &&
                     std::ranges::contains(output, sample_value),
                 "both scheduled voices are audible and retire") &&
           check(observed && control && *observed == *control,
                 "decoder cursor matches the expected pitch");
}

std::int64_t prime_band(Root& root, String const& band, std::int64_t offset) {
    auto now = time::milliseconds_since_epoch();
    return root.songbook_synchronization().acquire(band, now + offset, now)->epoch;
}

const GameTestRegistration stop_and_bad_score(
    "SongbookTest", "StopBeforeUpdateAndBadScoreDoNotLeaveVoices", [](GameTest& test) {
        SongbookFixture fixture;
        if (!fixture.initialize(test))
            return;
        auto book = fixture.songbook();
        if (!book)
            return;
        AudioSink sink;
        auto tick = [&] { return book->update(EntityMode::Master, *fixture.world); };
        auto collect = [&] {
            return checked(book->collect_render_events(sink), "publish client audio events");
        };
        auto valid = score("Q:300\nC E");
        book->play(valid, "cancel-before-update");
        book->stop();
        if (!checked(tick(), "tick after explicit cancellation") || !collect() ||
            !check(sink.attempts == 0 && !book->active(),
                   "an unparsed cancelled score does not schedule audio"))
            return;

        for (auto const& abc : StringList{"Q:nan\nC", "Q:0\nC", "C/0", "C9999999999999999999999",
                                          "K:cyclea\nC", "[Q:300]C"}) {
            book->play(score(abc), "bad-score");
            if (!checked(tick(), "bad ABC is contained to its playback") || !collect() ||
                !check(sink.attempts == 0 && !book->active(),
                       "invalid ABC leaves no active or queued output") ||
                !checked(tick(), "retired bad ABC is not parsed again"))
                return;
        }
        if (!fixture.write_text("songbook.config", fixed_keys))
            return;
        fixture.assets->hot_reload();
        if (!warm_music_assets(*fixture.assets))
            return;
        book->play(score("K:cyclea\nQ:150\nC E"), "cancel-emitted");
        if (!checked(tick(),
                     "same key alias recovers on the next score after an asset correction") ||
            !collect() ||
            !check(sink.accepted.size() == 2 && is_sample(sink.accepted[0], base_frames) &&
                       is_sample(sink.accepted[1], clear_frames) &&
                       sink.accepted[0]->position() == Vec2F(7, 11),
                   "the good score emits distinct current and scheduled instrument voices"))
            return;
        Mixer playing(fixture.root->logger(), sample_rate, 1);
        std::array<std::int16_t, 20> live;
        if (!checked(playing.play(sink.accepted[0]), "submit the first note to the real mixer") ||
            !checked(playing.read(live, live.size()), "mix the already started voice") ||
            !check(live.front() == sample_value, "the started note is audible before cancellation"))
            return;
        book->stop();
        if (!checked(playing.read(live, live.size()), "mix the explicitly stopped active voice") ||
            !check(sink.accepted[0]->finished() &&
                       std::ranges::all_of(live, [](auto frame) { return frame == 0; }),
                   "stop silences a voice already playing in the mixer"))
            return;
        mix_cancelled(*fixture.root, sink.accepted[1]);
        check(checked(tick(), "tick after stop with scheduled tail") && collect() &&
                  sink.attempts == 2,
              "stopping never republishes the queued tail");
    });

const GameTestRegistration output_retry(
    "SongbookTest", "PartialAudioDeliveryAndReentrantReplacementRetireOnlyOldVoices",
    [](GameTest& test) {
        SongbookFixture fixture;
        if (!fixture.initialize(test))
            return;
        auto book = fixture.songbook();
        if (!book)
            return;
        auto tick = [&] { return book->update(EntityMode::Master, *fixture.world); };
        auto chord = score("Q:300\n[CEG]");
        book->play(chord, "refused-output");
        AudioSink sink;
        sink.reject_attempt = 2;
        if (!checked(tick(), "schedule the three decoded notes") ||
            !check(!book->collect_render_events(sink) && sink.attempts == 2 &&
                       sink.accepted.size() == 1 && sink.refused,
                   "the callback accepts a prefix and rejects the second note") ||
            !checked(book->collect_render_events(sink), "retry refused voice and its suffix") ||
            !check(sink.attempts == 4 && sink.accepted.size() == 3 &&
                       sink.accepted[1] == sink.refused && sink.accepted[0] != sink.accepted[1] &&
                       sink.accepted[1] != sink.accepted[2] &&
                       is_sample(sink.accepted[0], base_frames) &&
                       is_sample(sink.accepted[1], clear_frames),
                   "retry preserves voice identity and never resubmits the accepted prefix") ||
            !checked(book->collect_render_events(sink), "collect after complete delivery") ||
            !check(sink.attempts == 4, "fully delivered notes are not reentrant work"))
            return;

        book->play(chord, "reentrant-stop");
        AudioSink stop_sink;
        stop_sink.on_first = [&] { book->stop(); };
        if (!checked(tick(), "schedule chord before a reentrant stop") ||
            !checked(book->collect_render_events(stop_sink),
                     "stop from inside the render consumer") ||
            !check(stop_sink.attempts == 1 && stop_sink.accepted.size() == 1,
                   "stop prevents the old suffix from escaping") ||
            !mix_cancelled(*fixture.root, stop_sink.accepted[0]))
            return;

        book->play(chord, "reentrant-play-original");
        AudioSink replacement_sink;
        replacement_sink.on_first = [&] {
            book->play(score("Q:300\nE"), "reentrant-play-new");
            checked(tick(), "schedule replacement from inside the callback");
        };
        if (!checked(tick(), "schedule the old generation") ||
            !checked(book->collect_render_events(replacement_sink),
                     "replace score from inside the render consumer") ||
            !checked(book->collect_render_events(replacement_sink),
                     "publish any replacement deferred past reentry") ||
            !check(replacement_sink.attempts == 2 && replacement_sink.accepted.size() == 2 &&
                       replacement_sink.accepted[0] != replacement_sink.accepted[1] &&
                       is_sample(replacement_sink.accepted[1], clear_frames),
                   "the replacement voice survives the obsolete delivery, with no old suffix"))
            return;
        mix_cancelled(*fixture.root, replacement_sink.accepted[0]);
    });

const GameTestRegistration audio_asset_retry(
    "SongbookTest", "MissingVoiceRetriesInPlaceThenExpiresWithoutBlockingGoodSuffix",
    [](GameTest& test) {
        SongbookFixture fixture;
        if (!fixture.initialize(test))
            return;
        auto book = fixture.songbook();
        if (!book)
            return;
        AudioSink sink;
        auto tick = [&] {
            book->keep_alive("songprobe", {7, 11});
            return book->update(EntityMode::Master, *fixture.world);
        };
        auto collect = [&] {
            return checked(book->collect_render_events(sink),
                           "collect sounds around a real sample load error");
        };
        book->play(score("Q:300\nC D E"), "sample-retry");
        if (!check(!tick() && collect() && sink.accepted.size() == 1 &&
                       is_sample(sink.accepted[0], base_frames),
                   "one bad WAV holds its cursor without losing the delivered prefix") ||
            !check(!tick() && collect() && sink.attempts == 1,
                   "an unchanged error retries the same note, not the prefix") ||
            !fixture.write_wave("songprobe/late.wav", late_frames))
            return;
        fixture.assets->hot_reload();
        if (!checked(tick(), "reload the pre-indexed sample and retry it in place") || !collect() ||
            !check(sink.accepted.size() == 3 && is_sample(sink.accepted[1], late_frames) &&
                       is_sample(sink.accepted[2], clear_frames),
                   "repair emits the original failed note exactly once, ahead of the good suffix"))
            return;

        auto old_epoch = prime_band(*fixture.root, "sample-expiry", -850);
        book->play(score("Q:100\n^D E"), "sample-expiry");
        AudioSink expiry_sink;
        auto pull_expiry = [&] {
            return checked(book->collect_render_events(expiry_sink),
                           "collect surviving nonexpired output");
        };
        if (!check(!tick() && pull_expiry() && expiry_sink.attempts == 0,
                   "permanent sample failure initially holds its suffix"))
            return;
        auto remaining = old_epoch + 1020 - time::milliseconds_since_epoch();
        if (remaining > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(remaining));
        if (!checked(tick(), "cross the one-second horizon without retrying the expired sample") ||
            !pull_expiry() ||
            !check(expiry_sink.accepted.size() == 1 &&
                       is_sample(expiry_sink.accepted[0], clear_frames),
                   "expiry consumes only the failed note and publishes the due suffix"))
            return;
        Mixer suffix(fixture.root->logger(), sample_rate, 1);
        std::array<std::int16_t, 20> output;
        if (!checked(suffix.play(expiry_sink.accepted[0]),
                     "enqueue the surviving note in the real mixer") ||
            !checked(suffix.read(output, output.size()), "read the still-audible late note") ||
            !check(output.front() == sample_value, "the surviving suffix actually plays") ||
            !fixture.write_wave("songprobe/never.wav", repaired_frames))
            return;
        fixture.assets->hot_reload();
        check(checked(tick(), "tick after the expired sample becomes readable") && pull_expiry() &&
                  expiry_sink.attempts == 1,
              "expired notes never reappear after an asset is repaired");
    });

const GameTestRegistration abc_schedule(
    "SongbookTest", "AbcSchedulesLegacyPitchTimingOrderAndRandomDraws", [](GameTest& test) {
        SongbookFixture fixture;
        if (!fixture.initialize(test))
            return;
        auto book = fixture.songbook();
        if (!book)
            return;
        constexpr std::uint64_t seed = 0x534f4e47424f4f4b;
        auto& random = fixture.root->random();
        random.seed(seed);
        RandomService control(seed);
        struct NoteWindow {
            int start;
            int length;
            unsigned frames;
            float pitch = 1.0f;
        };
        // Build expectations in ABC encounter order: selection draws precede sorting.
        std::array<NoteWindow, 10> notes{{{0, 60, base_frames, 2},
                                          {90, 30, clear_frames},
                                          {90, 30, base_frames, 2},
                                          {120, 120, amber_frames},
                                          {240, 30, base_frames},
                                          {30, 30, 0},
                                          {60, 32, base_frames, 2},
                                          {92, 32, clear_frames},
                                          {124, 48, clear_frames},
                                          {172, 48, 0}}};
        for (auto& note : notes) {
            if (note.frames == 0) {
                std::array pool{clear_frames, amber_frames};
                auto selected = control.sample_value(pool);
                if (!check(bool(selected),
                           "pick expected variant from the seeded two-file note mapping"))
                    return;
                note.frames = *selected;
            } else {
                auto selected = control.sample_value(std::array{note.frames});
                if (!check(bool(selected), "advance the expected singleton-selection stream"))
                    return;
            }
        }
        std::ranges::stable_sort(notes, {}, &NoteWindow::start);
        auto epoch = prime_band(*fixture.root, "abc-timing", 225);
        // The overfull measure rolls back from 270 ms to its nominal 30 ms boundary.
        // U+FEFF is intentionally present around the key and within the score.
        book->play(score("M:1/4\nL:1/4\nQ:2000\nK:\uFEFF songalias\uFEFF\n%\t Transpose: 1\n% "
                         "Transpose: 9\n"
                         "C-C\uFEFF z [EC] G4 A | F\nQ:1250\n(3:2:2 C E E F\n%  Transpose: "
                         "invalid\nz"),
                   "abc-timing");
        AudioSink sink;
        if (!checked(book->update(EntityMode::Master, *fixture.world),
                     "compile and schedule real ABC") ||
            !checked(book->collect_render_events(sink), "publish all due ABC notes") ||
            !check(sink.accepted.size() == notes.size(),
                   "ties, rests and chord members produce the expected number of voices"))
            return;
        check(random.next_u64() == control.next_u64(),
              "key alias, reorder and sample variants preserve the next RNG draw");
        book->keep_alive("songprobe", {7, 11});
        if (!checked(book->update(EntityMode::Master, *fixture.world),
                     "tick a drained track while its musical tails are held") ||
            !checked(book->collect_render_events(sink), "collect after entering natural tails") ||
            !check(sink.attempts == notes.size(),
                   "held tails neither cancel on track exhaustion nor republish"))
            return;
        for (std::size_t i = 0; i < notes.size(); ++i) {
            auto const& [start, length, frames, pitch] = notes[i];
            if (!check(is_sample(sink.accepted[i], frames),
                       std::format("voice {} has its expected ordered file identity", i)) ||
                !check_note_window(fixture, sink.accepted[i], epoch + start, length, pitch))
                return;
        }
        auto tick_and_prune = [&] {
            book->keep_alive("songprobe", {7, 11});
            return checked(book->update(EntityMode::Master, *fixture.world),
                           "retire naturally finished notes");
        };
        check(tick_and_prune() && tick_and_prune() &&
                  checked(book->collect_render_events(sink), "collect after natural retirement") &&
                  !book->active() && sink.attempts == notes.size(),
              "a completed musical tail is never emitted again");
    });

const GameTestRegistration legacy_and_delta(
    "SongbookTest", "LegacyFiveFieldWireAndSparseChangesReachClientMixer", [](GameTest& test) {
        SongbookFixture fixture;
        if (!fixture.initialize(test))
            return;
        NetElementVersion version;
        auto master = fixture.songbook();
        auto remote_settings = fixture.settings;
        remote_settings.storageDirectory = File::relative_to(fixture.directory, "remote-storage");
        auto remote_root = Root::create(std::move(remote_settings));
        if (!master || !check(bool(remote_root), "isolate publisher and replica Songbook clocks"))
            return;
        auto remote_assets = (*remote_root)->assets();
        if (!check(bool(remote_assets), "load replica assets") ||
            !warm_music_assets(**remote_assets))
            return;
        auto made = Songbook::create(**remote_root, "human");
        if (!check(bool(made), "create replica Songbook"))
            return;
        auto& slave = **made;
        master->init_net_version(std::cref(version));
        constexpr NetCompatibilityRules legacy(LEGACY_VERSION);
        auto const song = score("Q:150\nC");
        auto tick_master = [&] {
            return checked(master->update(EntityMode::Master, *fixture.world),
                           "update publishing Songbook in a client world");
        };
        AudioSink sink;
        auto tick_slave = [&] {
            return checked(slave.update(EntityMode::Slave, *fixture.world),
                           "apply received playback in real WorldClient time") &&
                   checked(slave.collect_render_events(sink), "collect received network voices");
        };
        auto write_delta = [&](DataStreamBuffer& delta) {
            auto from = version.increment();
            delta.set_stream_compatibility_version(legacy);
            auto written = master->write_net_delta(delta, from, legacy);
            return check(written && *written,
                         "write marked fields from the real Songbook delta publisher");
        };
        auto read_delta = [&](DataStreamBuffer const& delta) {
            DataStreamReader reader(delta.span());
            reader.set_stream_compatibility_version(legacy);
            return checked(slave.read_net_delta(reader, 0, legacy),
                           "consume the binary sparse update") &&
                   check(reader.at_end() == true, "the real replica consumes the entire delta");
        };
        auto replica_bounds = [](std::int64_t before, std::int64_t epoch) {
            auto offset = epoch - world_milliseconds;
            return EpochBounds{before + offset, time::milliseconds_since_epoch() + offset};
        };

        auto first_epoch = prime_band(*fixture.root, "wire-alpha", 225);
        master->play(song, "wire-alpha");
        auto master_before = time::milliseconds_since_epoch();
        DataStreamBuffer full;
        full.set_stream_compatibility_version(legacy);
        if (!tick_master() ||
            !checked(master->net_store(full, legacy), "write complete legacy Songbook wire state"))
            return;
        auto master_after = time::milliseconds_since_epoch();
        DataStreamReader fields(full.span());
        fields.set_stream_compatibility_version(legacy);
        Json body;
        std::int64_t epoch = 0;
        String band;
        bool active = false;
        String instrument;
        if (!check(fields.read(body) && fields.viread(epoch) &&
                       (fields >> band >> active >> instrument) && fields.at_end() == true &&
                       body == song && band == "wire-alpha" && active &&
                       instrument == "songprobe" &&
                       epoch >= world_milliseconds + first_epoch - master_after &&
                       epoch <= world_milliseconds + first_epoch - master_before,
                   "legacy full bytes are Json, signed world epoch, band, active, instrument, and "
                   "nothing else"))
            return;
        DataStreamReader replica(full.span());
        replica.set_stream_compatibility_version(legacy);
        auto slave_before = time::milliseconds_since_epoch();
        if (!checked(slave.net_load(replica, legacy), "read full legacy Songbook wire state") ||
            !tick_slave() ||
            !check(sink.accepted.size() == 1 && is_sample(sink.accepted.back(), base_frames),
                   "full sync starts the expected voice") ||
            !check_wire_onset(**remote_root, sink.accepted.back(),
                              replica_bounds(slave_before, epoch)))
            return;

        prime_band(*fixture.root, "wire-beta", 350);
        master->play(song, "wire-beta");
        DataStreamBuffer band_delta;
        if (!tick_master() || !write_delta(band_delta))
            return;
        DataStreamReader band_fields(band_delta.span());
        band_fields.set_stream_compatibility_version(legacy);
        auto band_epoch_index = band_fields.read_vlq_u();
        auto band_epoch = band_fields.read_vlq_i();
        auto band_index = band_fields.read_vlq_u();
        if (!check(band_epoch_index == 2 && band_epoch && *band_epoch != epoch && band_index == 3 &&
                       band_fields.read(band) && band == "wire-beta" &&
                       band_fields.read_vlq_u() == 0 && band_fields.at_end() == true,
                   "equal JSON changing band publishes only epoch (2) and band (3)"))
            return;
        constexpr std::uint64_t retime_seed = 0x524554494d45;
        (*remote_root)->random().seed(retime_seed);
        RandomService retime_control(retime_seed);
        slave_before = time::milliseconds_since_epoch();
        if (!read_delta(band_delta) || !tick_slave() ||
            !check(sink.accepted.size() == 2 && sink.accepted[1] != sink.accepted[0],
                   "band-only score identity change replaces the voice") ||
            !check((*remote_root)->random().next_u64() == retime_control.next_u64(),
                   "re-timing preserves the chosen samples and RNG"))
            return;
        auto beta_bounds = replica_bounds(slave_before, *band_epoch);
        if (!check_wire_onset(**remote_root, sink.accepted[1], beta_bounds) ||
            !mix_cancelled(**remote_root, sink.accepted[0]))
            return;

        master->keep_alive("songother", {});
        DataStreamBuffer tuning_delta;
        if (!tick_master() || !write_delta(tuning_delta))
            return;
        DataStreamReader tuning_fields(tuning_delta.span());
        tuning_fields.set_stream_compatibility_version(legacy);
        if (!check(tuning_fields.read_vlq_u() == 5 && tuning_fields.read(instrument) &&
                       instrument == "songother" && tuning_fields.read_vlq_u() == 0 &&
                       tuning_fields.at_end() == true,
                   "instrument-only change publishes only field 5, without song or clock") ||
            !read_delta(tuning_delta) || !tick_slave() ||
            !check(sink.accepted.size() == 3 && is_sample(sink.accepted[2], amber_frames),
                   "replica switches tuning without new JSON") ||
            !check_wire_onset(**remote_root, sink.accepted[2], beta_bounds) ||
            !mix_cancelled(**remote_root, sink.accepted[1]))
            return;

        // Advance only the registry's idle-check argument, not the test wall clock.
        // A new epoch for the same name must travel without re-sending the JSON.
        auto now = time::milliseconds_since_epoch();
        auto renewed =
            fixture.root->songbook_synchronization().acquire("wire-beta", now + 435, now + 6000);
        if (!check(renewed->epoch == now + 435,
                   "simulate expiry of the publishing clock and register a fresh epoch"))
            return;
        master->play(song, "wire-beta");
        DataStreamBuffer epoch_delta;
        if (!tick_master() || !write_delta(epoch_delta))
            return;
        DataStreamReader epoch_fields(epoch_delta.span());
        epoch_fields.set_stream_compatibility_version(legacy);
        auto epoch_index = epoch_fields.read_vlq_u();
        auto next_epoch = epoch_fields.read_vlq_i();
        if (!check(epoch_index == 2 && next_epoch && *next_epoch != *band_epoch &&
                       epoch_fields.read_vlq_u() == 0 && epoch_fields.at_end() == true,
                   "same JSON, band and tuning send only changed epoch (2)"))
            return;
        slave_before = time::milliseconds_since_epoch();
        if (!read_delta(epoch_delta) || !tick_slave() ||
            !check(sink.accepted.size() == 4 && sink.accepted[3] != sink.accepted[2] &&
                       is_sample(sink.accepted[3], amber_frames),
                   "new epoch restarts playback from the new clock without a song field"))
            return;
        auto next_bounds = replica_bounds(slave_before, *next_epoch);
        if (!check_wire_onset(**remote_root, sink.accepted[3], next_bounds) ||
            !mix_cancelled(**remote_root, sink.accepted[2]))
            return;

        master->stop();
        DataStreamBuffer stop_delta;
        if (!write_delta(stop_delta) || !read_delta(stop_delta) || !tick_slave() ||
            !check(sink.attempts == 4 && !slave.active(),
                   "stop delta emits nothing and retires the active playback") ||
            !mix_cancelled(**remote_root, sink.accepted[3]))
            return;
        master->play(song, "wire-beta");
        DataStreamBuffer restart_delta;
        if (!tick_master() || !write_delta(restart_delta) || !read_delta(restart_delta) ||
            !tick_slave() ||
            !check(sink.accepted.size() == 5 && is_sample(sink.accepted.back(), amber_frames) &&
                       sink.accepted.back() != sink.accepted[3],
                   "restart delta delivers a new audible instance"))
            return;
        if (!check_wire_onset(**remote_root, sink.accepted.back(), next_bounds))
            return;
        AudioSink extra;
        check(checked(slave.collect_render_events(extra), "drain the replica after restart") &&
                  extra.attempts == 0,
              "restart publishes exactly one new voice");
    });

const GameTestRegistration
    named_clock_grace("SongbookTest", "NamedClockGraceAndBackwardTime", [](GameTest&) {
        SongbookSynchronization clocks;
        auto old = clocks.acquire("named", 88000, 10000);
        check(clocks.acquire("named", 0, 5000) == old,
              "backward wall time must not expire a named clock");

        old->heartbeat(4000);
        check(clocks.acquire("named", 0, 9000) == old,
              "five seconds of grace are inclusive after a backward heartbeat");
        auto replacement = clocks.acquire("named", 9100, 9001);
        check(replacement != old && replacement->epoch == 9100 && old->epoch == 88000,
              "expiry must replace the registry entry without mutating an existing timeline");
        old->heartbeat(9100);
        check(clocks.acquire("named", 0, 9190) == replacement,
              "retired owners cannot restore their timeline in the registry");

        auto minimum = std::numeric_limits<std::int64_t>::min();
        auto maximum = std::numeric_limits<std::int64_t>::max();
        auto range_start = clocks.acquire("full range", minimum, minimum);
        check(clocks.acquire("full range", maximum, maximum) != range_start,
              "expiry must not overflow the signed epoch range");
    });

const GameTestRegistration
    remote_clock_generation("SongbookTest", "RemoteWireEpochsAreIndependent", [](GameTest&) {
        SongbookSynchronization clocks;
        auto local = clocks.acquire("named", 1000, 1000);
        check(clocks.acquire_remote("named", 5000, 1001, 1001) == local,
              "an unbound local timeline can bind a remote epoch within one millisecond of the "
              "translated start");
        check(local->wire_epoch_for(5200) == 5000,
              "the first wire epoch binding must survive a later local publication");
        check(clocks.acquire_remote("named", 5000, 1250, 1002) == local,
              "a bound timeline must match by wire identity despite a different translation");
        auto changed = clocks.acquire_remote("named", 5200, 1000, 1003);
        check(changed != local && changed->epoch == 1000 && local->epoch == 1000,
              "a distinct published wire epoch must use its own timeline even for the same "
              "translated start");
        check(clocks.acquire_remote("named", 5200, 1020, 1004) == changed,
              "subsequent members of the authoritative generation must share that timeline");
        check(clocks.acquire("named", 0, 1004) == local,
              "a separate remote generation must not displace an active locally created named "
              "timeline");

        auto first_remote = clocks.acquire_remote("remote only", 6100, 1000, 1005);
        auto second_remote = clocks.acquire_remote("remote only", 6200, 1070, 1006);
        check(clocks.acquire_remote("remote only", 6100, 1080, 1007) == first_remote &&
                  first_remote->epoch == 1000,
              "an older authoritative generation stays usable for peers still playing it");
        check(clocks.acquire("remote only", 0, 1008) == second_remote,
              "the new remote-only generation remains the named default when an older peer joins");
    });

const GameTestRegistration clock_registry_retirement(
    "SongbookTest", "AnonymousJoinAndIncrementalRetirement", [](GameTest&) {
        SongbookSynchronization clocks;
        using WeakClock = std::weak_ptr<SongbookSynchronization::TimeSource>;
        WeakClock anonymous;
        {
            auto first = clocks.acquire_anonymous("19838241", 1000, 1000);
            anonymous = first;
            check(clocks.acquire("19838241", 0, 1001) == first,
                  "the advertised anonymous label must be joinable by name");
            check(first->wire_epoch_for(5000) == 5000 &&
                      clocks.acquire_remote("19838241", 5000, 1090, 1001) == first,
                  "a peer using the advertised label and wire epoch must also find the anonymous "
                  "timeline");
        }
        check(anonymous.expired(),
              "the registry must not own an anonymous timeline after all players leave");
        check(clocks.acquire("19838241", 2100, 1002)->epoch == 2100,
              "a dead anonymous label can select a fresh timeline");

        std::vector<WeakClock> retired;
        for (std::int64_t wire_epoch = 0; wire_epoch != 64; ++wire_epoch)
            retired.emplace_back(clocks.acquire_remote("retire", wire_epoch, wire_epoch, 1000));
        auto expired = [](WeakClock const& clock) { return clock.expired(); };
        check(std::ranges::none_of(retired, expired),
              "named remote generations must retain the five-second grace");
        auto pump = clocks.acquire("sweep", 7000, 7000);
        check(!std::ranges::all_of(retired, expired),
              "a single join must not sweep a whole backlog of generations");
        for (int join = 0; join != 64; ++join)
            check(clocks.acquire("sweep", 0, 7000) == pump,
                  "sweeping must not retire a fresh unrelated generation");
        check(std::ranges::all_of(retired, expired),
              "bounded acquisition sweeps must eventually free expired generations");
    });

}  // namespace
