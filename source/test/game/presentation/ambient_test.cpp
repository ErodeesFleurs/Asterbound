import std;
import star.string;
import star.list;
import star.assets;
import star.file;
import star.format;
import star.logging;
import star.random;
import star.test_assets;
import star.mixer;
import star.root;
import star.ambient;
import star.game_test;

#include "gtest/gtest.h"

using namespace Star;

const GameTestRegistration AMBIENT_TRACK_FAILURE(
    "AmbientTest", "FailedTrackDoesNotBlockNextSelection", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        String const healthy = "/sfx/interface/voice_on.ogg";
        ASSERT_TRUE((*assets)->audio(healthy));
        // A sub-path isn't an audio asset. This is a terminal error rather than an
        // asynchronous load still waiting for the asset worker.
        StringList tracks{healthy + ":frame", healthy};
        AmbientManager manager(root);
        std::size_t failed = 2;
        std::span<String const> playlist(tracks);
        EXPECT_FALSE(manager.update_tracks(playlist.first(1), 0, std::ref(failed)));
        ASSERT_EQ(failed, 0u);
        tracks.erase(tracks.begin() + failed);
        auto sample = manager.update_tracks(tracks, 0, std::ref(failed));
        ASSERT_TRUE(sample && *sample);
        EXPECT_EQ((*sample)->loops(), 0);
    });

const GameTestRegistration AMBIENT_BAD_CHOICES(
    "AmbientTest", "SkipsFailedPathsUntilReloadWithoutBlockingSiblings", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(fixture, *directory, {{"broken.wav", "invalid audio"}});
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        ASSERT_TRUE((*assets)->audio("/loop.wav"));
        ASSERT_FALSE((*assets)->audio("/broken.wav"));
        AmbientManager manager(**root);
        StringList broken{"/broken.wav", "/broken.wav"};
        auto description = std::make_shared<AmbientNoisesDescription const>(
            AmbientTrackGroup({"/broken.wav", "/loop.wav"}), AmbientTrackGroup(broken), 3);
        auto night = manager.update_ambient(description, false);
        ASSERT_TRUE(night) << night.error().what();
        EXPECT_FALSE(*night);
        auto& random = (*root)->random();
        auto state = random.capture_state();
        auto retry = manager.update_ambient(description, false);
        ASSERT_TRUE(retry);
        EXPECT_FALSE(*retry);
        EXPECT_EQ(random.capture_state(), state);
        std::size_t failed = broken.size();
        EXPECT_FALSE(manager.update_tracks(broken, 0, std::ref(failed)));
        EXPECT_LT(failed, broken.size());
        auto day = manager.update_ambient(description, true);
        ASSERT_TRUE(day && *day);
        EXPECT_EQ((*day)->loops(), 3);

        // Place another bad choice at the first draw, requiring a usable sibling
        // in the same weather update rather than another frame.
        StringList weather{"/loop.wav", "/loop.wav"};
        state = random.capture_state();
        weather[random.uniform_uint(1)] = "/loop.wav:frame";
        random.restore_state(state);
        auto rain = manager.update_weather(weather);
        ASSERT_TRUE(rain && *rain);
        EXPECT_EQ((*rain)->loops(), -1);
        StringList badWeather{"/loop.wav:frame"};
        state = random.capture_state();
        auto stopped = manager.update_weather(badWeather);
        ASSERT_TRUE(stopped);
        EXPECT_FALSE(*stopped);
        EXPECT_EQ(random.capture_state(), state);

        auto wave = std::bit_cast<std::array<char, PCM_TEST_WAVE.size()>>(PCM_TEST_WAVE);
        ASSERT_TRUE(File::write_file(std::span<char const>(wave),
                                     File::relative_to(*directory, "assets/broken.wav")));
        ASSERT_TRUE((*root)->hot_reload());
        auto repaired = (*root)->assets();
        ASSERT_TRUE(repaired);
        ASSERT_TRUE((*repaired)->audio("/broken.wav"));
        auto resumed = manager.update_ambient(description, false);
        ASSERT_TRUE(resumed && *resumed);
        EXPECT_NE(*resumed, *day);
        EXPECT_EQ((*resumed)->loops(), 3);
    });

const GameTestRegistration AMBIENT_WARNING_FAILURE(
    "AmbientTest", "FailedWarningDoesNotConsumeTheChoice", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = effect_test_root(fixture, *directory, {});
        ASSERT_TRUE(root);
        class WarningSink : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view message, LogLevel level) override {
                if (level == LogLevel::Warn && message.contains("/loop.wav:frame") && ++calls == 1)
                    return std::unexpected(StarException("rejected ambient warning"));
                return {};
            }
            unsigned calls = 0;
        };
        auto sink = std::make_shared<WarningSink>();
        sink->set_level(LogLevel::Warn);
        (*root)->logger().add_sink(sink);
        AmbientManager manager(**root);
        StringList tracks{"/loop.wav:frame"};
        auto failed = manager.update_weather(tracks);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(std::string_view(failed.error().what()).contains("rejected ambient warning"));
        auto skipped = manager.update_weather(tracks);
        ASSERT_TRUE(skipped);
        EXPECT_FALSE(*skipped);
        EXPECT_EQ(sink->calls, 2u);
    });

const GameTestRegistration
    AMBIENT_VOICE_LIFECYCLE("AmbientTest", "VoiceLifecycle", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        StringList tracks{"/sfx/interface/voice_on.ogg"};
        // Synchronous preload: manager selection deliberately uses the nonblocking asset lookup.
        ASSERT_TRUE((*assets)->audio(tracks.front()));
        auto description =
            std::make_shared<AmbientNoisesDescription const>(AmbientTrackGroup(tracks),
                                                             AmbientTrackGroup{}, 0);
        Mixer mixer(root.logger(), 8192, 1);
        mixer.set_speed(0);  // Advance fades without touching EOF on the short test clip.
        AmbientManager manager(root);
        manager.set_track_switch_grace(100);
        auto first = manager.update_ambient(description, true);
        ASSERT_TRUE(first && *first);
        EXPECT_EQ((*first)->loops(), 0);
        ASSERT_TRUE(mixer.play(*first));
        auto stable = manager.update_ambient(description, true);
        ASSERT_TRUE(stable);
        EXPECT_FALSE(*stable);
        auto night = manager.update_ambient(description, false);
        ASSERT_TRUE(night);
        EXPECT_FALSE(*night);
        auto day = manager.update_ambient(description, true);
        ASSERT_TRUE(day);
        EXPECT_FALSE(*day);  // The matching day voice survived the grace period.
        auto weather = manager.update_weather(tracks);
        ASSERT_TRUE(weather && *weather);
        EXPECT_EQ((*weather)->loops(), -1);
        ASSERT_TRUE(mixer.play(*weather));
        manager.stop_ambient(0.5f);
        auto silent = manager.update_ambient({}, true);
        ASSERT_TRUE(silent);
        EXPECT_FALSE(*silent);
        auto stableWeather = manager.update_weather(tracks);
        ASSERT_TRUE(stableWeather);
        EXPECT_FALSE(*stableWeather);
        std::array<std::int16_t, 2048> samples{};
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_FALSE((*first)->finished());
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_TRUE((*first)->finished());
        EXPECT_FALSE((*weather)->finished());
        auto restarted = manager.update_ambient(description, true);
        ASSERT_TRUE(restarted && *restarted);
        EXPECT_NE(*first, *restarted);
        ASSERT_TRUE(mixer.play(*restarted));
        manager.cancel_all();
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_TRUE((*restarted)->finished());
        EXPECT_TRUE((*weather)->finished());
        auto clearWeather = manager.update_weather({});
        ASSERT_TRUE(clearWeather);
        EXPECT_FALSE(*clearWeather);
    });
