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

constexpr unsigned SAMPLE_RATE = 1000;  // One mono frame per wall-clock millisecond.
constexpr unsigned BASE_FRAMES = 4000;
constexpr unsigned CLEAR_FRAMES = 4200;
constexpr unsigned AMBER_FRAMES = 4300;
constexpr unsigned LATE_FRAMES = 4400;
constexpr unsigned REPAIRED_FRAMES = 4600;
constexpr std::int16_t SAMPLE_VALUE = 12000;
constexpr double WORLD_SECONDS = 34.0;
constexpr std::int64_t WORLD_MILLISECONDS = 34000;
constexpr std::string_view PROBE_TUNING = R"({"fadeout":0,"mapping":{
  "60":{"f":100,"file":"/songprobe/base.wav"}, "61":{"f":200},
  "62":{"f":220,"file":"/songprobe/late.wav"},
  "63":{"f":230,"file":"/songprobe/never.wav"},
  "64":{"f":240,"file":"/songprobe/clear.wav"},
  "65":{"f":250,"file":"/songprobe/clear.wav"},
  "67":{"f":270,"files":["/songprobe/clear.wav","/songprobe/amber.wav"]},
  "68":{"f":280,"file":"/songprobe/amber.wav"},
  "70":{"f":300,"file":"/songprobe/base.wav"}}})";
constexpr std::string_view OTHER_TUNING = R"({"fadeout":0,"mapping":{
  "60":{"f":100,"file":"/songprobe/amber.wav"}}})";
constexpr std::string_view KEYS = R"({"keys":{
  "c":[0,0,0,0,0,0,0],"songalias":"G major","gmaj":[0,0,0,1,0,0,0],
  "cyclea":"cycleb","cycleb":"cyclea"}})";
constexpr std::string_view FIXED_KEYS = R"({"keys":{"c":[0,0,0,0,0,0,0],"cyclea":"c"}})";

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

    bool reload() {
        if (!checked(root->hot_reload(), "publish repaired song assets"))
            return false;
        auto current = root->assets();
        if (!check(bool(current), current ? "acquire current song assets" : current.error().what()))
            return false;
        assets = std::move(*current);
        return true;
    }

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
        auto littleEndian = [&](std::uint32_t value, unsigned width) {
            for (unsigned i = 0; i < width; ++i)
                bytes.push_back(static_cast<char>(value >> (8 * i)));
        };
        bytes.reserve(44 + frames * 2);
        text("RIFF");
        littleEndian(36 + frames * 2, 4);
        text("WAVEfmt ");
        littleEndian(16, 4);
        littleEndian(1, 2);
        littleEndian(1, 2);
        littleEndian(SAMPLE_RATE, 4);
        littleEndian(SAMPLE_RATE * 2, 4);
        littleEndian(2, 2);
        littleEndian(16, 2);
        text("data");
        littleEndian(frames * 2, 4);
        for (unsigned i = 0; i < frames; ++i)
            littleEndian(SAMPLE_VALUE, 2);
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
            !write_text("sfx/instruments/songprobe/tuning.config", PROBE_TUNING) ||
            !write_text("sfx/instruments/songother/tuning.config", OTHER_TUNING) ||
            !write_text("songbook.config", KEYS) ||
            !write_wave("songprobe/base.wav", BASE_FRAMES) ||
            !write_wave("songprobe/clear.wav", CLEAR_FRAMES) ||
            !write_wave("songprobe/amber.wav", AMBER_FRAMES) ||
            !write_text("songprobe/late.wav", "invalid WAV") ||
            !write_text("songprobe/never.wav", "invalid WAV"))
            return false;

        settings = fixture.root_settings();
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
        auto emptyWorld = WorldTemplate::create(*root, Vec2U(128, 128));
        if (!check(bool(emptyWorld), "create native world template"))
            return false;
        auto worldBytes = (*emptyWorld)->store();
        auto sky = Sky::create(*root, (*emptyWorld)->sky_parameters(), false);
        if (!check(worldBytes && sky, "prepare WorldStart assets"))
            return false;
        (*sky)->set_epoch_time(WORLD_SECONDS);
        auto skyState = (*sky)->write_update();
        if (!check(bool(skyState), "encode WorldStart sky epoch"))
            return false;
        auto packet = std::make_shared<WorldStartPacket>();
        packet->clientId = MIN_CLIENT_CONNECTION_ID;
        packet->templateData = std::move(*worldBytes);
        packet->skyData = std::move(skyState->first);
        packet->playerStart = packet->playerRespawn = {64, 64};
        packet->respawnInWorld = true;
        packet->worldProperties = JsonObject{};
        return checked(world->handle_incoming_packets({packet}),
                       "enter real native client world") &&
               check(world->in_world() && world->is_client() &&
                         world->epoch_time() == WORLD_SECONDS,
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
    std::function<void()> onFirst;
    unsigned attempts = 0;
    unsigned rejectAttempt = 0;

    std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance> audio) override {
        if (++attempts == rejectAttempt) {
            refused = std::move(audio);
            return std::unexpected(StarException("test render sink refused one voice"));
        }
        if (onFirst) {
            auto reenter = std::exchange(onFirst, {});
            reenter();
        }
        accepted.push_back(std::move(audio));
        return {};
    }
};

bool is_sample(std::shared_ptr<AudioInstance> const& voice, unsigned frames) {
    auto length = voice->total_time();
    return length && std::abs(*length * SAMPLE_RATE - frames) < 0.01 &&
           voice->mixer_group() == MixerGroup::Instruments;
}

bool mix_cancelled(Root& root, std::shared_ptr<AudioInstance> const& voice) {
    Mixer mixer(root.logger(), SAMPLE_RATE, 1);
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
    Mixer mixer(root.logger(), SAMPLE_RATE, 1);
    std::array<std::int16_t, 500> output;
    if (!checked(mixer.play(voice), "enqueue a scheduled voice in the real mixer"))
        return false;
    auto before = time::milliseconds_since_epoch();
    auto mixed = mixer.read(output, output.size());
    auto after = time::milliseconds_since_epoch();
    if (!checked(mixed, "read a window of scheduled PCM"))
        return false;
    auto nonSilent = [](auto frame) { return frame != 0; };
    auto first = std::ranges::find_if(output, nonSilent) - output.begin();
    return check(first < std::ssize(output) && output[first] == SAMPLE_VALUE,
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
    Mixer mixer(fixture.root->logger(), SAMPLE_RATE, 2);
    auto pan = [](Vec2F position, float,
                  std::span<float> attenuation) -> std::expected<void, StarException> {
        attenuation[0] = position[0];
        attenuation[1] = 1.0f - position[0];
        return {};
    };
    constexpr std::size_t FRAMES = 900;
    std::array<std::int16_t, 2 * FRAMES> output;
    if (!checked(mixer.play(voice), "submit Songbook voice") ||
        !checked(mixer.play(*expected), "submit reference voice") ||
        !checked(mixer.update(0, pan), "isolate mixer channels") ||
        !checked(mixer.read(output, FRAMES), "read both PCM windows together"))
        return false;
    for (std::size_t i = 0; i < FRAMES; ++i) {
        if (output[2 * i] != output[2 * i + 1])
            return check(false,
                         std::format("scheduled PCM differs at frame {} (start {}, duration {} ms)",
                                     i, start, duration));
    }
    auto observed = voice->current_time();
    auto control = reference.current_time();
    return check(voice->finished() && reference.finished() &&
                     std::ranges::contains(output, SAMPLE_VALUE),
                 "both scheduled voices are audible and retire") &&
           check(observed && control && *observed == *control,
                 "decoder cursor matches the expected pitch");
}

std::int64_t prime_band(Root& root, String const& band, std::int64_t offset) {
    auto now = time::milliseconds_since_epoch();
    return root.songbook_synchronization().acquire(band, now + offset, now)->epoch;
}

const GameTestRegistration STOP_AND_BAD_SCORE(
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
        if (!fixture.write_text("songbook.config", FIXED_KEYS))
            return;
        if (!fixture.reload())
            return;
        if (!warm_music_assets(*fixture.assets))
            return;
        book->play(score("K:cyclea\nQ:150\nC E"), "cancel-emitted");
        if (!checked(tick(),
                     "same key alias recovers on the next score after an asset correction") ||
            !collect() ||
            !check(sink.accepted.size() == 2 && is_sample(sink.accepted[0], BASE_FRAMES) &&
                       is_sample(sink.accepted[1], CLEAR_FRAMES) &&
                       sink.accepted[0]->position() == Vec2F(7, 11),
                   "the good score emits distinct current and scheduled instrument voices"))
            return;
        Mixer playing(fixture.root->logger(), SAMPLE_RATE, 1);
        std::array<std::int16_t, 20> live;
        if (!checked(playing.play(sink.accepted[0]), "submit the first note to the real mixer") ||
            !checked(playing.read(live, live.size()), "mix the already started voice") ||
            !check(live.front() == SAMPLE_VALUE, "the started note is audible before cancellation"))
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

const GameTestRegistration OUTPUT_RETRY(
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
        sink.rejectAttempt = 2;
        if (!checked(tick(), "schedule the three decoded notes") ||
            !check(!book->collect_render_events(sink) && sink.attempts == 2 &&
                       sink.accepted.size() == 1 && sink.refused,
                   "the callback accepts a prefix and rejects the second note") ||
            !checked(book->collect_render_events(sink), "retry refused voice and its suffix") ||
            !check(sink.attempts == 4 && sink.accepted.size() == 3 &&
                       sink.accepted[1] == sink.refused && sink.accepted[0] != sink.accepted[1] &&
                       sink.accepted[1] != sink.accepted[2] &&
                       is_sample(sink.accepted[0], BASE_FRAMES) &&
                       is_sample(sink.accepted[1], CLEAR_FRAMES),
                   "retry preserves voice identity and never resubmits the accepted prefix") ||
            !checked(book->collect_render_events(sink), "collect after complete delivery") ||
            !check(sink.attempts == 4, "fully delivered notes are not reentrant work"))
            return;

        book->play(chord, "reentrant-stop");
        AudioSink stopSink;
        stopSink.onFirst = [&] { book->stop(); };
        if (!checked(tick(), "schedule chord before a reentrant stop") ||
            !checked(book->collect_render_events(stopSink),
                     "stop from inside the render consumer") ||
            !check(stopSink.attempts == 1 && stopSink.accepted.size() == 1,
                   "stop prevents the old suffix from escaping") ||
            !mix_cancelled(*fixture.root, stopSink.accepted[0]))
            return;

        book->play(chord, "reentrant-play-original");
        AudioSink replacementSink;
        replacementSink.onFirst = [&] {
            book->play(score("Q:300\nE"), "reentrant-play-new");
            checked(tick(), "schedule replacement from inside the callback");
        };
        if (!checked(tick(), "schedule the old generation") ||
            !checked(book->collect_render_events(replacementSink),
                     "replace score from inside the render consumer") ||
            !checked(book->collect_render_events(replacementSink),
                     "publish any replacement deferred past reentry") ||
            !check(replacementSink.attempts == 2 && replacementSink.accepted.size() == 2 &&
                       replacementSink.accepted[0] != replacementSink.accepted[1] &&
                       is_sample(replacementSink.accepted[1], CLEAR_FRAMES),
                   "the replacement voice survives the obsolete delivery, with no old suffix"))
            return;
        mix_cancelled(*fixture.root, replacementSink.accepted[0]);
    });

const GameTestRegistration AUDIO_ASSET_RETRY(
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
                       is_sample(sink.accepted[0], BASE_FRAMES),
                   "one bad WAV holds its cursor without losing the delivered prefix") ||
            !check(!tick() && collect() && sink.attempts == 1,
                   "an unchanged error retries the same note, not the prefix") ||
            !fixture.write_wave("songprobe/late.wav", LATE_FRAMES))
            return;
        if (!fixture.reload())
            return;
        if (!checked(tick(), "reload the pre-indexed sample and retry it in place") || !collect() ||
            !check(sink.accepted.size() == 3 && is_sample(sink.accepted[1], LATE_FRAMES) &&
                       is_sample(sink.accepted[2], CLEAR_FRAMES),
                   "repair emits the original failed note exactly once, ahead of the good suffix"))
            return;

        auto oldEpoch = prime_band(*fixture.root, "sample-expiry", -850);
        book->play(score("Q:100\n^D E"), "sample-expiry");
        AudioSink expirySink;
        auto pullExpiry = [&] {
            return checked(book->collect_render_events(expirySink),
                           "collect surviving nonexpired output");
        };
        if (!check(!tick() && pullExpiry() && expirySink.attempts == 0,
                   "permanent sample failure initially holds its suffix"))
            return;
        auto remaining = oldEpoch + 1020 - time::milliseconds_since_epoch();
        if (remaining > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(remaining));
        if (!checked(tick(), "cross the one-second horizon without retrying the expired sample") ||
            !pullExpiry() ||
            !check(expirySink.accepted.size() == 1 &&
                       is_sample(expirySink.accepted[0], CLEAR_FRAMES),
                   "expiry consumes only the failed note and publishes the due suffix"))
            return;
        Mixer suffix(fixture.root->logger(), SAMPLE_RATE, 1);
        std::array<std::int16_t, 20> output;
        if (!checked(suffix.play(expirySink.accepted[0]),
                     "enqueue the surviving note in the real mixer") ||
            !checked(suffix.read(output, output.size()), "read the still-audible late note") ||
            !check(output.front() == SAMPLE_VALUE, "the surviving suffix actually plays") ||
            !fixture.write_wave("songprobe/never.wav", REPAIRED_FRAMES))
            return;
        if (!fixture.reload())
            return;
        check(checked(tick(), "tick after the expired sample becomes readable") && pullExpiry() &&
                  expirySink.attempts == 1,
              "expired notes never reappear after an asset is repaired");
    });

const GameTestRegistration ABC_SCHEDULE(
    "SongbookTest", "AbcSchedulesLegacyPitchTimingOrderAndRandomDraws", [](GameTest& test) {
        SongbookFixture fixture;
        if (!fixture.initialize(test))
            return;
        auto book = fixture.songbook();
        if (!book)
            return;
        constexpr std::uint64_t SEED = 0x534f4e47424f4f4b;
        auto& random = fixture.root->random();
        random.seed(SEED);
        RandomService control(SEED);
        struct NoteWindow {
            int start;
            int length;
            unsigned frames;
            float pitch = 1.0f;
        };
        // Build expectations in ABC encounter order: selection draws precede sorting.
        std::array<NoteWindow, 10> notes{{{0, 60, BASE_FRAMES, 2},
                                          {90, 30, CLEAR_FRAMES},
                                          {90, 30, BASE_FRAMES, 2},
                                          {120, 120, AMBER_FRAMES},
                                          {240, 30, BASE_FRAMES},
                                          {30, 30, 0},
                                          {60, 32, BASE_FRAMES, 2},
                                          {92, 32, CLEAR_FRAMES},
                                          {124, 48, CLEAR_FRAMES},
                                          {172, 48, 0}}};
        for (auto& note : notes) {
            if (note.frames == 0) {
                std::array pool{CLEAR_FRAMES, AMBER_FRAMES};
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
        auto tickAndPrune = [&] {
            book->keep_alive("songprobe", {7, 11});
            return checked(book->update(EntityMode::Master, *fixture.world),
                           "retire naturally finished notes");
        };
        check(tickAndPrune() && tickAndPrune() &&
                  checked(book->collect_render_events(sink), "collect after natural retirement") &&
                  !book->active() && sink.attempts == notes.size(),
              "a completed musical tail is never emitted again");
    });

const GameTestRegistration LEGACY_AND_DELTA(
    "SongbookTest", "LegacyFiveFieldWireAndSparseChangesReachClientMixer", [](GameTest& test) {
        SongbookFixture fixture;
        if (!fixture.initialize(test))
            return;
        NetElementVersion version;
        auto master = fixture.songbook();
        auto remoteSettings = fixture.settings;
        remoteSettings.storageDirectory = File::relative_to(fixture.directory, "remote-storage");
        auto remoteRoot = Root::create(std::move(remoteSettings));
        if (!master || !check(bool(remoteRoot), "isolate publisher and replica Songbook clocks"))
            return;
        auto remoteAssets = (*remoteRoot)->assets();
        if (!check(bool(remoteAssets), "load replica assets") || !warm_music_assets(**remoteAssets))
            return;
        auto made = Songbook::create(**remoteRoot, "human");
        if (!check(bool(made), "create replica Songbook"))
            return;
        auto& slave = **made;
        master->init_net_version(std::cref(version));
        constexpr NetCompatibilityRules LEGACY(LEGACY_VERSION);
        auto const song = score("Q:150\nC");
        auto tickMaster = [&] {
            return checked(master->update(EntityMode::Master, *fixture.world),
                           "update publishing Songbook in a client world");
        };
        AudioSink sink;
        auto tickSlave = [&] {
            return checked(slave.update(EntityMode::Slave, *fixture.world),
                           "apply received playback in real WorldClient time") &&
                   checked(slave.collect_render_events(sink), "collect received network voices");
        };
        auto writeDelta = [&](DataStreamBuffer& delta) {
            auto from = version.increment();
            delta.set_stream_compatibility_version(LEGACY);
            auto written = master->write_net_delta(delta, from, LEGACY);
            return check(written && *written,
                         "write marked fields from the real Songbook delta publisher");
        };
        auto readDelta = [&](DataStreamBuffer const& delta) {
            DataStreamReader reader(delta.span());
            reader.set_stream_compatibility_version(LEGACY);
            return checked(slave.read_net_delta(reader, 0, LEGACY),
                           "consume the binary sparse update") &&
                   check(reader.at_end() == true, "the real replica consumes the entire delta");
        };
        auto replicaBounds = [](std::int64_t before, std::int64_t epoch) {
            auto offset = epoch - WORLD_MILLISECONDS;
            return EpochBounds{before + offset, time::milliseconds_since_epoch() + offset};
        };

        auto firstEpoch = prime_band(*fixture.root, "wire-alpha", 225);
        master->play(song, "wire-alpha");
        auto masterBefore = time::milliseconds_since_epoch();
        DataStreamBuffer full;
        full.set_stream_compatibility_version(LEGACY);
        if (!tickMaster() ||
            !checked(master->net_store(full, LEGACY), "write complete legacy Songbook wire state"))
            return;
        auto masterAfter = time::milliseconds_since_epoch();
        DataStreamReader fields(full.span());
        fields.set_stream_compatibility_version(LEGACY);
        Json body;
        std::int64_t epoch = 0;
        String band;
        bool active = false;
        String instrument;
        if (!check(fields.read(body) && fields.viread(epoch) &&
                       (fields >> band >> active >> instrument) && fields.at_end() == true &&
                       body == song && band == "wire-alpha" && active &&
                       instrument == "songprobe" &&
                       epoch >= WORLD_MILLISECONDS + firstEpoch - masterAfter &&
                       epoch <= WORLD_MILLISECONDS + firstEpoch - masterBefore,
                   "legacy full bytes are Json, signed world epoch, band, active, instrument, and "
                   "nothing else"))
            return;
        DataStreamReader replica(full.span());
        replica.set_stream_compatibility_version(LEGACY);
        auto slaveBefore = time::milliseconds_since_epoch();
        if (!checked(slave.net_load(replica, LEGACY), "read full legacy Songbook wire state") ||
            !tickSlave() ||
            !check(sink.accepted.size() == 1 && is_sample(sink.accepted.back(), BASE_FRAMES),
                   "full sync starts the expected voice") ||
            !check_wire_onset(**remoteRoot, sink.accepted.back(),
                              replicaBounds(slaveBefore, epoch)))
            return;

        prime_band(*fixture.root, "wire-beta", 350);
        master->play(song, "wire-beta");
        DataStreamBuffer bandDelta;
        if (!tickMaster() || !writeDelta(bandDelta))
            return;
        DataStreamReader bandFields(bandDelta.span());
        bandFields.set_stream_compatibility_version(LEGACY);
        auto bandEpochIndex = bandFields.read_vlq_u();
        auto bandEpoch = bandFields.read_vlq_i();
        auto bandIndex = bandFields.read_vlq_u();
        if (!check(bandEpochIndex == 2 && bandEpoch && *bandEpoch != epoch && bandIndex == 3 &&
                       bandFields.read(band) && band == "wire-beta" &&
                       bandFields.read_vlq_u() == 0 && bandFields.at_end() == true,
                   "equal JSON changing band publishes only epoch (2) and band (3)"))
            return;
        constexpr std::uint64_t RETIME_SEED = 0x524554494d45;
        (*remoteRoot)->random().seed(RETIME_SEED);
        RandomService retimeControl(RETIME_SEED);
        slaveBefore = time::milliseconds_since_epoch();
        if (!readDelta(bandDelta) || !tickSlave() ||
            !check(sink.accepted.size() == 2 && sink.accepted[1] != sink.accepted[0],
                   "band-only score identity change replaces the voice") ||
            !check((*remoteRoot)->random().next_u64() == retimeControl.next_u64(),
                   "re-timing preserves the chosen samples and RNG"))
            return;
        auto betaBounds = replicaBounds(slaveBefore, *bandEpoch);
        if (!check_wire_onset(**remoteRoot, sink.accepted[1], betaBounds) ||
            !mix_cancelled(**remoteRoot, sink.accepted[0]))
            return;

        master->keep_alive("songother", {});
        DataStreamBuffer tuningDelta;
        if (!tickMaster() || !writeDelta(tuningDelta))
            return;
        DataStreamReader tuningFields(tuningDelta.span());
        tuningFields.set_stream_compatibility_version(LEGACY);
        if (!check(tuningFields.read_vlq_u() == 5 && tuningFields.read(instrument) &&
                       instrument == "songother" && tuningFields.read_vlq_u() == 0 &&
                       tuningFields.at_end() == true,
                   "instrument-only change publishes only field 5, without song or clock") ||
            !readDelta(tuningDelta) || !tickSlave() ||
            !check(sink.accepted.size() == 3 && is_sample(sink.accepted[2], AMBER_FRAMES),
                   "replica switches tuning without new JSON") ||
            !check_wire_onset(**remoteRoot, sink.accepted[2], betaBounds) ||
            !mix_cancelled(**remoteRoot, sink.accepted[1]))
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
        DataStreamBuffer epochDelta;
        if (!tickMaster() || !writeDelta(epochDelta))
            return;
        DataStreamReader epochFields(epochDelta.span());
        epochFields.set_stream_compatibility_version(LEGACY);
        auto epochIndex = epochFields.read_vlq_u();
        auto nextEpoch = epochFields.read_vlq_i();
        if (!check(epochIndex == 2 && nextEpoch && *nextEpoch != *bandEpoch &&
                       epochFields.read_vlq_u() == 0 && epochFields.at_end() == true,
                   "same JSON, band and tuning send only changed epoch (2)"))
            return;
        slaveBefore = time::milliseconds_since_epoch();
        if (!readDelta(epochDelta) || !tickSlave() ||
            !check(sink.accepted.size() == 4 && sink.accepted[3] != sink.accepted[2] &&
                       is_sample(sink.accepted[3], AMBER_FRAMES),
                   "new epoch restarts playback from the new clock without a song field"))
            return;
        auto nextBounds = replicaBounds(slaveBefore, *nextEpoch);
        if (!check_wire_onset(**remoteRoot, sink.accepted[3], nextBounds) ||
            !mix_cancelled(**remoteRoot, sink.accepted[2]))
            return;

        master->stop();
        DataStreamBuffer stopDelta;
        if (!writeDelta(stopDelta) || !readDelta(stopDelta) || !tickSlave() ||
            !check(sink.attempts == 4 && !slave.active(),
                   "stop delta emits nothing and retires the active playback") ||
            !mix_cancelled(**remoteRoot, sink.accepted[3]))
            return;
        master->play(song, "wire-beta");
        DataStreamBuffer restartDelta;
        if (!tickMaster() || !writeDelta(restartDelta) || !readDelta(restartDelta) ||
            !tickSlave() ||
            !check(sink.accepted.size() == 5 && is_sample(sink.accepted.back(), AMBER_FRAMES) &&
                       sink.accepted.back() != sink.accepted[3],
                   "restart delta delivers a new audible instance"))
            return;
        if (!check_wire_onset(**remoteRoot, sink.accepted.back(), nextBounds))
            return;
        AudioSink extra;
        check(checked(slave.collect_render_events(extra), "drain the replica after restart") &&
                  extra.attempts == 0,
              "restart publishes exactly one new voice");
    });

const GameTestRegistration
    NAMED_CLOCK_GRACE("SongbookTest", "NamedClockGraceAndBackwardTime", [](GameTest&) {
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
        auto rangeStart = clocks.acquire("full range", minimum, minimum);
        check(clocks.acquire("full range", maximum, maximum) != rangeStart,
              "expiry must not overflow the signed epoch range");
    });

const GameTestRegistration
    REMOTE_CLOCK_GENERATION("SongbookTest", "RemoteWireEpochsAreIndependent", [](GameTest&) {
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

        auto firstRemote = clocks.acquire_remote("remote only", 6100, 1000, 1005);
        auto secondRemote = clocks.acquire_remote("remote only", 6200, 1070, 1006);
        check(clocks.acquire_remote("remote only", 6100, 1080, 1007) == firstRemote &&
                  firstRemote->epoch == 1000,
              "an older authoritative generation stays usable for peers still playing it");
        check(clocks.acquire("remote only", 0, 1008) == secondRemote,
              "the new remote-only generation remains the named default when an older peer joins");
    });

const GameTestRegistration CLOCK_REGISTRY_RETIREMENT(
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
        for (std::int64_t wireEpoch = 0; wireEpoch != 64; ++wireEpoch)
            retired.emplace_back(clocks.acquire_remote("retire", wireEpoch, wireEpoch, 1000));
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
