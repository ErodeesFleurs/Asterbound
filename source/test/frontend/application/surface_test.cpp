#if defined(__linux__)
import std;
import star.test_universe;
import star.universe_client;
import star.warping;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.list;
import star.rect;
import star.vector;
import star.string;
import star.root;
import star.image_metadata_database;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.button_group;
import star.text_box_widget;
import star.map;
import star.pane;
import star.pane_manager;
import star.assets;
import star.asset_path;
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.player;
import star.player_factory;
import star.progress_widget;
import star.item;
import star.item_database;
import star.item_slot_widget;
import star.color;
import star.drawable;
import star.cinematic;
import star.interface_cursor;
import star.logging;
import star.world_camera;
import star.entity_rendering_types;
import star.nameplate_painter;
import star.json_extra;
import star.voice;
import star.image;
import star.text;
import star.ref_ptr;
import star.renderer;
import star.mixer;
#include <SDL3/SDL.h>
#include "StarTestDisplay.hpp"
import star.application;
import star.application_controller;
import star.input;
import star.options_menu;
import star.graphics_menu;
import star.label_widget;
import star.main_application;
import star.player_types;
import star.gui_types;
import star.asset_texture_group;
import star.char_creation;
import star.humanoid;
import star.portrait_entity;
import star.portrait_widget;
import star.world_geometry;
import star.frontend_test;
#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

using namespace Star;
using namespace Star::frontend_test;

// Fatal platform errors are already logged. Never wait for someone to click a
// modal dialog on a private test display.
extern "C" bool SDLCALL __wrap_SDL_ShowSimpleMessageBox(SDL_MessageBoxFlags, char const* title,
                                                        char const* message, SDL_Window*) {
    ADD_FAILURE() << title << ": " << message;
    return false;
}

namespace {

class SurfaceTestApplication final : public Application {
public:
    SurfaceTestApplication(GameTest& fixture, SurfaceScenario& scenario, bool& presented)
        : fixture_(fixture),
          scenario_(scenario),
          presented_(presented) {}
    Logger& logger() const override {
        return fixture_.root().logger();
    }
    std::expected<void, StarException> render() override {
        if (!ran_) {
            scenario_(fixture_, *this);
            ran_ = true;
        }
        return {};
    }
    std::expected<void, StarException> frame_presented() override {
        presented_ = true;
        app_controller()->quit();
        return {};
    }
private:
    GameTest& fixture_;
    std::reference_wrapper<SurfaceScenario> scenario_;
    bool& presented_;
    bool ran_ = false;
};

template <typename Create>
void run_surface_application(Create create, char const* audioDriver) {
    auto lease = std::getenv("ASTERBOUND_RENDER_TEST_DISPLAY");
    if (!lease)
        GTEST_SKIP() << "Requires scripts/ci/linux/with-test-display.py";
    ASSERT_TRUE(matches_test_display(lease)) << "Stale or invalid isolated test display: " << lease;
    // The native application owns process-wide signal registration for its
    // lifetime. Re-exec this selected case rather than starting SDL twice.
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
        {
            bool presented = false;
            EXPECT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE));
            EXPECT_TRUE(
                SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, audioDriver, SDL_HINT_OVERRIDE));
            if (std::string_view(audioDriver) == "disk") {
                EXPECT_TRUE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, "/dev/null",
                                                    SDL_HINT_OVERRIDE));
                EXPECT_TRUE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE,
                                                    "/dev/null/microphone", SDL_HINT_OVERRIDE));
            }
            if (!testing::Test::HasFailure()) {
                EXPECT_EQ(run_main_application(create(presented), {"frontend_tests"}), 0);
                EXPECT_TRUE(presented)
                    << "Application exited before presenting the surface scenario";
            }
            auto const& result = *testing::UnitTest::GetInstance()->current_test_info()->result();
            for (int i = 0; i < result.total_part_count(); ++i) {
                auto const& part = result.GetTestPartResult(i);
                if (part.failed())
                    std::fprintf(stderr, "%s:%d: %s\n", part.file_name(), part.line_number(),
                                 part.message());
            }
            std::_Exit(testing::Test::HasFailure() ? 1 : 0);
        },
        testing::ExitedWithCode(0), "");
}

}  // namespace

namespace Star::frontend_test {

void run_surface_scenario(GameTest& fixture, SurfaceScenario& scenario, char const* audioDriver) {
    run_surface_application(
        [&](bool& presented) {
            return std::make_unique<SurfaceTestApplication>(fixture, scenario, presented);
        },
        audioDriver);
}

}  // namespace Star::frontend_test

namespace {

class PacedInputApplication final : public Application {
public:
    PacedInputApplication(Logger& logger, bool& completed)
        : logger_(logger),
          completed_(completed) {}
    Logger& logger() const override {
        return logger_;
    }

    std::expected<void, StarException> application_init() override {
        app_controller()->set_target_render_rate(15);
        return {};
    }

    std::expected<void, StarException> update() override {
        ++updates_;
        return {};
    }

    std::expected<void, StarException> render() override {
        EXPECT_EQ(rendered_, presented_);
        ++rendered_;
        updatesAtSeal_ = std::exchange(updates_, 0u);
        if (rendered_ == 1)
            push_key_(true);
        return {};
    }

    std::expected<void, StarException> process_input(InputEvent const& event) override {
        if (std::holds_alternative<KeyDownEvent>(event) &&
            std::get<KeyDownEvent>(event).key == Key::A) {
            EXPECT_EQ(presented_, 0u);
            ++presses_;
        } else if (std::holds_alternative<KeyUpEvent>(event) &&
                   std::get<KeyUpEvent>(event).key == Key::A) {
            EXPECT_EQ(presented_, 1u);
            ++releases_;
        }
        return {};
    }

    std::expected<void, StarException> frame_presented() override {
        EXPECT_EQ(frame_timings().updateCount, updatesAtSeal_);
        EXPECT_EQ(presses_, 1u);
        if (++presented_ == 1) {
            EXPECT_EQ(releases_, 0u);
            push_key_(false);
        } else {
            EXPECT_EQ(releases_, 1u);
            completed_ = true;
            app_controller()->quit();
        }
        return {};
    }
private:
    void push_key_(bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = SDLK_A;
        event.key.scancode = SDL_SCANCODE_A;
        event.key.down = down;
        EXPECT_TRUE(SDL_PushEvent(&event));
        // A native barrier guarantees a pump between this push and consumption
        // of the next frame, even when the producer and consumer run concurrently.
        app_controller()->set_application_title(down ? String("pressed") : String("released"));
    }

    Logger& logger_;
    bool& completed_;
    unsigned rendered_ = 0;
    unsigned presented_ = 0;
    unsigned presses_ = 0;
    unsigned releases_ = 0;
    unsigned updates_ = 0;
    unsigned updatesAtSeal_ = 0;
};

const GameTestRegistration
    PACED_INPUT("ApplicationPacing", "InputUsesDisplayedFrameAndAccountsForAllInterveningTicks",
                [](GameTest& fixture) {
                    run_surface_application(
                        [&](bool& completed) {
                            return std::make_unique<PacedInputApplication>(fixture.root().logger(),
                                                                           completed);
                        },
                        "dummy");
                });

class RestoreWindowApplication final : public Application {
public:
    RestoreWindowApplication(Logger& logger, bool& completed)
        : logger_(logger),
          completed_(completed) {}
    Logger& logger() const override {
        return logger_;
    }

    std::expected<void, StarException> frame_presented() override {
        if (!initialSize_) {
            initialSize_ = renderer()->screen_size();
            if (auto changed = app_controller()->set_window_mode(WindowMode::Fullscreen, *initialSize_);
                !changed)
                return changed;
            if (auto restored = app_controller()->set_window_mode(WindowMode::Normal, *initialSize_);
                !restored)
                return restored;
            // The owner has not processed queued resize events between requests.
            // The next draw must already use the windowed viewport.
            EXPECT_EQ(renderer()->screen_size(), *initialSize_);
        } else {
            EXPECT_EQ(renderer()->screen_size(), *initialSize_);
            completed_ = true;
            app_controller()->quit();
        }
        return {};
    }
private:
    Logger& logger_;
    bool& completed_;
    std::optional<Vec2U> initialSize_;
};

const GameTestRegistration RESTORE_VIEWPORT(
    "ApplicationPacing", "FullscreenRoundTripRestoresViewportWithoutAResize",
    [](GameTest& fixture) {
        run_surface_application(
            [&](bool& completed) {
                return std::make_unique<RestoreWindowApplication>(fixture.root().logger(),
                                                                  completed);
            },
            "dummy");
    });

class WindowRecoveryApplication final : public Application {
public:
    WindowRecoveryApplication(Logger& logger, bool& completed)
        : logger_(logger), completed_(completed) {}
    Logger& logger() const override {
        return logger_;
    }

    std::expected<void, StarException> window_changed(WindowMode mode, Vec2U size) override {
        mode_ = mode;
        size_ = size;
        return {};
    }

    std::expected<void, StarException> application_init() override {
        auto modes = app_controller()->fullscreen_modes();
        desktop_ = modes.desktop;
        EXPECT_NE(desktop_, Vec2U{});
        EXPECT_NE(std::ranges::find(modes.resolutions, desktop_), modes.resolutions.end());
        // An old monitor's resolution cannot be matched by the isolated X server.
        return app_controller()->set_window_mode(WindowMode::Fullscreen, {32768, 16384},
                                                 WindowTransition::Startup);
    }

    std::expected<void, StarException> frame_presented() override {
        auto const& controller = app_controller();
        if (frame_++ == 0) {
            EXPECT_EQ(mode_, WindowMode::Fullscreen);
            EXPECT_EQ(size_, desktop_);
            EXPECT_EQ(renderer()->screen_size(), desktop_);
            auto rejected = controller->set_window_mode(WindowMode::Fullscreen, {32768, 16384});
            EXPECT_FALSE(rejected);
            if (!rejected)
                EXPECT_TRUE(rejected.error().is<WindowModeRejected>());
            EXPECT_EQ(mode_, WindowMode::Fullscreen);
            EXPECT_EQ(size_, desktop_);
            if (auto result = controller->set_window_mode(WindowMode::Borderless); !result)
                return result;
            EXPECT_EQ(mode_, WindowMode::Borderless);
            for (int i = 0; i < 3; ++i) {
                if (auto result = controller->set_window_mode(WindowMode::Normal, {960, 540}); !result)
                    return result;
                EXPECT_EQ(mode_, WindowMode::Normal);
                EXPECT_EQ(size_, Vec2U(960, 540));
                if (auto result = controller->set_window_mode(WindowMode::Fullscreen, desktop_); !result)
                    return result;
                EXPECT_EQ(mode_, WindowMode::Fullscreen);
            }
        } else {
            EXPECT_EQ(mode_, WindowMode::Fullscreen);
            EXPECT_EQ(size_, desktop_);
            EXPECT_EQ(renderer()->screen_size(), desktop_);
            if (auto result = controller->set_window_mode(WindowMode::Normal, {960, 540}); !result)
                return result;
            auto rejected = controller->set_window_mode(WindowMode::Fullscreen, {0, 0});
            EXPECT_FALSE(rejected);
            EXPECT_EQ(mode_, WindowMode::Normal);
            EXPECT_EQ(renderer()->screen_size(), Vec2U(960, 540));
            completed_ = true;
            controller->quit();
        }
        return {};
    }
private:
    Logger& logger_;
    bool& completed_;
    unsigned frame_ = 0;
    WindowMode mode_ = WindowMode::Normal;
    Vec2U desktop_{};
    Vec2U size_{};
};

const GameTestRegistration WINDOW_RECOVERY(
    "ApplicationPacing", "RecoversStaleFullscreenAndPreservesInteractiveMode",
    [](GameTest& fixture) {
        run_surface_application(
            [&](bool& completed) {
                return std::make_unique<WindowRecoveryApplication>(fixture.root().logger(), completed);
            },
            "dummy");
    });

class FailingBindingApplication final : public Application {
public:
    enum class Event { Controller, Renderer, Update, Shutdown, Destroy };

    FailingBindingApplication(std::vector<Event>& events, bool failController)
        : events_(events),
          failController_(failController) {}
    ~FailingBindingApplication() override {
        events_.push_back(Event::Destroy);
    }
    Logger& logger() const override {
        return logger_;
    }
private:
    std::expected<void, StarException> application_init() override {
        events_.push_back(Event::Controller);
        EXPECT_TRUE(app_controller());
        EXPECT_FALSE(renderer());
        if (failController_)
            return std::unexpected(StarException("expected controller initialization failure"));
        return {};
    }
    std::expected<void, StarException> render_init() override {
        events_.push_back(Event::Renderer);
        EXPECT_TRUE(app_controller());
        EXPECT_TRUE(renderer());
        boundRenderer_ = renderer().get();
        return std::unexpected(StarException("expected renderer initialization failure"));
    }
    std::expected<void, StarException> update() override {
        events_.push_back(Event::Update);
        app_controller()->quit();
        return {};
    }
    std::expected<void, StarException> shutdown() override {
        events_.push_back(Event::Shutdown);
        EXPECT_TRUE(app_controller());
        EXPECT_EQ(renderer().get(), boundRenderer_);
        return std::unexpected(StarException("secondary shutdown failure"));
    }

    mutable Logger logger_;
    std::vector<Event>& events_;
    bool failController_;
    Renderer const* boundRenderer_ = nullptr;
};

void run_binding_failure(bool failController) {
    auto lease = std::getenv("ASTERBOUND_RENDER_TEST_DISPLAY");
    if (!lease)
        GTEST_SKIP() << "Requires scripts/ci/linux/with-test-display.py";
    ASSERT_TRUE(matches_test_display(lease)) << "Stale or invalid isolated test display: " << lease;
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
        {
            ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE));
            ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
            using Event = FailingBindingApplication::Event;
            std::vector<Event> events;
            int exitCode;
            EXPECT_NONFATAL_FAILURE(exitCode = run_main_application(
                                        std::make_unique<FailingBindingApplication>(events,
                                                                                    failController),
                                        {"frontend_tests"}),
                                    failController ? "expected controller initialization failure"
                                                   : "expected renderer initialization failure");
            EXPECT_EQ(exitCode, 1);
            std::vector<Event> expected{Event::Controller};
            if (!failController)
                expected.push_back(Event::Renderer);
            expected.push_back(Event::Shutdown);
            expected.push_back(Event::Destroy);
            EXPECT_EQ(events, expected);
            std::_Exit(testing::Test::HasFailure() ? 1 : 0);
        },
        testing::ExitedWithCode(0), "");
}

TEST(ApplicationBinding, ControllerFailureSkipsRendererAndShutsDown) {
    run_binding_failure(true);
}

TEST(ApplicationBinding, RendererFailureShutsDownWithBinding) {
    run_binding_failure(false);
}

void exercise_world_nameplates(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::write_file(String(R"([{"op":"replace","path":"/nametag/showMasterNames",
                                             "value":true}])"),
                                 File::relative_to(overlay, "interface.config.patch")));
    auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                             "nameplates.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto config = root.configuration();
    ASSERT_TRUE(config);
    ASSERT_TRUE((*config)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto tags = NameplatePainter::create(**context);
    ASSERT_TRUE(tags) << tags.error().what();
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
    auto player = (*universe)->client()->main_player();
    player->log().set_intro_complete(true);
    auto uuid = player->uuid();
    ASSERT_TRUE(uuid);
    ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
    for (int i = 0; i < 300 && player->is_teleporting(); ++i)
        ASSERT_TRUE((*universe)->update());
    ASSERT_FALSE(player->is_teleporting());
    auto world = (*universe)->world_client();
    auto& renderer = *application.renderer();
    WorldCamera camera;
    camera.set_screen_size(renderer.screen_size());
    camera.set_world_geometry(world->geometry());
    camera.set_center_world_position(player->position(), true);
    auto glyphs = [&](String name, std::size_t& count) {
        ASSERT_TRUE(player->set_nametag(std::move(name)));
        ASSERT_TRUE((*tags)->update(1.f / 60, world, camera, true));
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*tags)->render(*world, camera, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        count = renderer.immediate_primitives().size();
    };
    std::size_t none{}, one{}, two{};
    glyphs("", none);
    glyphs("A", one);
    glyphs("AA", two);
    ASSERT_GT(one, none);
    EXPECT_EQ(two - one, one - none);
}

const GameTestRegistration WORLD_NAMEPLATES("NameplatePainter", "DisplaysTheLivePlayerNameInTheHud",
                                            [](GameTest& fixture) {
                                                run_surface_scenario(fixture,
                                                                     exercise_world_nameplates);
                                            });

std::expected<void, StarException> release_creation_button(CharCreationPane& pane,
                                                           String const& name) {
    auto button = pane.require_child<ButtonWidget>(name);
    if (!button)
        return std::unexpected(std::move(button.error()));
    if (auto pressed = (*button)->set_pressed(true); !pressed)
        return std::unexpected(std::move(pressed.error()));
    return (*button)->set_pressed(false);
}

void exercise_stock_creation_preview(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    std::shared_ptr<Player> saved;
    auto pane = CharCreationPane::create(**context,
                                         [&](std::shared_ptr<Player> player)
                                             -> std::expected<void, StarException> {
                                             saved = std::move(player);
                                             return {};
                                         });
    ASSERT_TRUE(pane) << pane.error().what();
    ASSERT_TRUE((*pane)->displayed());
    ASSERT_TRUE(release_creation_button(**pane, "species.0"));
    ASSERT_TRUE(release_creation_button(**pane, "gender.0"));

    auto portrait = (*pane)->require_child<PortraitWidget>("charPreview");
    ASSERT_TRUE(portrait) << portrait.error().what();
    auto& renderer = *application.renderer();
    auto capturePortrait = [&](std::vector<TexturePtr>& textures) {
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*portrait)->render((*portrait)->screen_bound_rect());
        ASSERT_TRUE(rendered) << rendered.error().what();
        for (auto const& primitive : renderer.immediate_primitives()) {
            auto quad = std::get_if<RenderQuad>(&primitive);
            ASSERT_TRUE(quad && quad->texture);
            textures.push_back(quad->texture);
        }
        ASSERT_FALSE(textures.empty());
    };
    std::vector<TexturePtr> before;
    ASSERT_NO_FATAL_FAILURE(capturePortrait(before));
    auto changed = release_creation_button(**pane, "mainSkinColor.up");
    ASSERT_TRUE(changed) << changed.error().what();
    std::vector<TexturePtr> after;
    ASSERT_NO_FATAL_FAILURE(capturePortrait(after));
    EXPECT_NE(before, after);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(release_creation_button(**pane, "gender.1"));
    ASSERT_TRUE(release_creation_button(**pane, "saveChar"));
    ASSERT_TRUE(saved);
    EXPECT_EQ(saved->identity().species, "human");
    EXPECT_EQ(saved->identity().gender, Gender::Female);
}

const GameTestRegistration STOCK_CREATION_PREVIEW(
    "CharCreationPreview", "StockButtonsRefreshPortrait",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_stock_creation_preview); });

void exercise_ordered_creation_species(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    auto layoutDirectory = File::relative_to(overlay, "interface/windowconfig");
    auto speciesDirectory = File::relative_to(overlay, "species");
    ASSERT_TRUE(File::create_directories(layoutDirectory));
    ASSERT_TRUE(File::create_directories(speciesDirectory));
    ASSERT_TRUE(File::write_file(
        String(
            R"({"speciesOrdering":["human","avian","human","Human","glitch","novakid","floran"]})"),
        File::relative_to(layoutDirectory, "charcreation.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"([
      {"op":"move","from":"/genders/0","path":"/genders/1"},
      {"op":"replace","path":"/nameGen","value":["/species/previewnames.config:male","/species/previewnames.config:female"]}
    ])"),
                                 File::relative_to(speciesDirectory, "human.species.patch")));
    ASSERT_TRUE(File::write_file(String(R"([
      {"op":"remove","path":"/genders/0"},
      {"op":"replace","path":"/nameGen","value":["/species/previewnames.config:male","/species/previewnames.config:female"]}
    ])"),
                                 File::relative_to(speciesDirectory, "avian.species.patch")));
    ASSERT_TRUE(File::write_file(String(R"({"male":["Aldren"],"female":["Elinora"]})"),
                                 File::relative_to(speciesDirectory, "previewnames.config")));
    auto privateRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                   "creation-preview.config");
    ASSERT_TRUE(privateRoot) << privateRoot.error().what();
    auto& root = **privateRoot;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    std::shared_ptr<Player> saved;
    auto pane = CharCreationPane::create(**context,
                                         [&](std::shared_ptr<Player> player)
                                             -> std::expected<void, StarException> {
                                             saved = std::move(player);
                                             return {};
                                         });
    ASSERT_TRUE(pane) << pane.error().what();
    ASSERT_TRUE((*pane)->displayed());
    auto name = (*pane)->require_child<TextBoxWidget>("name");
    auto firstGender = (*pane)->require_child<ButtonWidget>("gender.0");
    auto secondGender = (*pane)->require_child<ButtonWidget>("gender.1");
    ASSERT_TRUE(name && firstGender && secondGender);
    auto& renderer = *application.renderer();
    auto textures = (*context)->asset_texture_group();
    ASSERT_TRUE(textures);
    auto expectOverlay = [&](String const& buttonName, String const& image) {
        SCOPED_TRACE(buttonName.utf8());
        auto button = (*pane)->require_child<ButtonWidget>(buttonName);
        ASSERT_TRUE(button) << button.error().what();
        auto bounds = (*button)->screen_bound_rect();
        // Texture creation submits pending primitives. Warm both widget parts
        // before inspecting the complete draw list.
        ASSERT_TRUE((*button)->render(bounds));
        TexturePtr expectedTexture;
        if (!image.empty()) {
            auto loaded = textures->get().load_texture(image);
            ASSERT_TRUE(loaded) << loaded.error().what();
            expectedTexture = std::move(*loaded);
        }
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*button)->render(bounds);
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto const& primitives = renderer.immediate_primitives();
        ASSERT_EQ(primitives.size(), image.empty() ? 1u : 2u);
        if (!image.empty()) {
            auto quad = std::get_if<RenderQuad>(&primitives.back());
            ASSERT_TRUE(quad);
            EXPECT_EQ(quad->texture, expectedTexture);
        }
    };

    ASSERT_TRUE(release_creation_button(**pane, "species.0"));
    ASSERT_TRUE(release_creation_button(**pane, "gender.0"));
    ASSERT_TRUE(release_creation_button(**pane, "randomName"));
    EXPECT_EQ((*name)->get_text(), "Elinora");
    expectOverlay("species.0", "/interface/title/humanfemale.png");
    ASSERT_TRUE(release_creation_button(**pane, "gender.1"));
    ASSERT_TRUE(release_creation_button(**pane, "randomName"));
    EXPECT_EQ((*name)->get_text(), "Aldren");
    expectOverlay("species.0", "/interface/title/humanmale.png");
    expectOverlay("species.1", "/interface/title/avianfemale.png");
    expectOverlay("species.2", "");
    expectOverlay("species.3", "");

    auto singleOption = release_creation_button(**pane, "species.1");
    ASSERT_TRUE(singleOption) << singleOption.error().what();
    EXPECT_TRUE((*firstGender)->is_checked());
    EXPECT_FALSE((*secondGender)->is_checked());
    EXPECT_EQ((*name)->get_text(), "Elinora");
    expectOverlay("species.0", "/interface/title/humanmale.png");
    ASSERT_TRUE(release_creation_button(**pane, "species.3"));
    EXPECT_EQ((*name)->get_text(), "Aldren");
    ASSERT_TRUE(release_creation_button(**pane, "species.1"));
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(release_creation_button(**pane, "saveChar"));
    ASSERT_TRUE(saved);
    EXPECT_EQ(saved->identity().species, "avian");
    EXPECT_EQ(saved->identity().gender, Gender::Female);
}

const GameTestRegistration ORDERED_CREATION_SPECIES(
    "CharCreationPreview", "OrderedSpeciesWrapOptions",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_ordered_creation_species); });

void exercise_head_rotation_options(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);

    auto settings =
        private_root_settings(fixture.root_settings(), *directory, {}, "options.config");
    settings.defaultConfiguration =
        json_merge(settings.defaultConfiguration,
                   JsonObject{{"bindings", JsonObject{}},
                              {"instrumentVol", 100},
                              {"sfxVol", 100},
                              {"musicVol", 100},
                              {"tutorialMessages", true},
                              {"allowAssetsMismatch", false},
                              // Options constructs its Graphics pane even when it is never opened.
                              {"fullscreenResolution", JsonArray{800, 600}},
                              {"fullscreen", false},
                              {"borderless", false},
                              {"speechBubbles", true}});
    auto created = Root::create(std::move(settings));
    ASSERT_TRUE(created) << created.error().what();
    auto& root = **created;
    auto config = root.configuration();
    ASSERT_TRUE(config) << config.error().what();
    String const setting = "humanoidHeadRotation";
    ASSERT_TRUE((*config)->set(setting, {}));

    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto voice = Voice::create(root, application.app_controller());
    ASSERT_TRUE(voice) << voice.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto panes = PaneManager::create(**context);
    ASSERT_TRUE(panes) << panes.error().what();
    auto menu = OptionsMenu::create(**context, **panes, {});
    ASSERT_TRUE(menu) << menu.error().what();
    auto checkbox = (*menu)->require_child<ButtonWidget>("headRotationCheckbox");
    ASSERT_TRUE(checkbox) << checkbox.error().what();
    ASSERT_TRUE((*menu)->show());
    EXPECT_TRUE((*checkbox)->is_checked());
    auto focusMute = (*menu)->require_child<ButtonWidget>("muteWhenUnfocusedCheckbox");
    ASSERT_TRUE(focusMute);
    EXPECT_FALSE((*focusMute)->is_checked());
    ASSERT_TRUE((*focusMute)->set_pressed(true));
    ASSERT_TRUE((*focusMute)->set_pressed(false));
    EXPECT_EQ((*config)->get("muteWhenUnfocused"), Json(true));

    ASSERT_TRUE((*checkbox)->set_pressed(true));
    ASSERT_TRUE((*checkbox)->set_pressed(false));
    EXPECT_FALSE((*checkbox)->is_checked());
    EXPECT_EQ((*config)->get(setting), Json(false));
    EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);

    ASSERT_TRUE(root.reload());
    auto reloaded = root.configuration();
    ASSERT_TRUE(reloaded) << reloaded.error().what();
    ASSERT_NE(*reloaded, *config);
    ASSERT_TRUE((*menu)->show());
    EXPECT_FALSE((*checkbox)->is_checked());
    EXPECT_EQ((*reloaded)->get(setting), Json(false));
    EXPECT_TRUE((*focusMute)->is_checked());
    ASSERT_TRUE((*reloaded)->set("muteWhenUnfocused", false));
    ASSERT_TRUE((*menu)->show());
    EXPECT_FALSE((*focusMute)->is_checked());

    ASSERT_TRUE((*reloaded)->set_path(setting, "not a boolean"));
    EXPECT_FALSE((*menu)->show());
    ASSERT_TRUE((*reloaded)->set_path(setting, {}));
    ASSERT_TRUE((*menu)->show());
    EXPECT_TRUE((*checkbox)->is_checked());
    EXPECT_EQ(root.humanoid_head_rotation_enabled(), true);
}

const GameTestRegistration HEAD_ROTATION_OPTIONS(
    "OptionsMenuTest", "HeadRotationTracksConfigAcrossReload",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_head_rotation_options); });

void exercise_surface_optics_options(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto settings =
        private_root_settings(fixture.root_settings(), *directory, {}, "surface-options.config");
    settings.defaultConfiguration =
        json_merge(settings.defaultConfiguration,
                   JsonObject{{"bindings", JsonObject{}},
                              {"fullscreenResolution", JsonArray{800, 600}},
                              {"windowedResolution", JsonArray{800, 600}},
                              {"fullscreen", false},
                              {"borderless", false},
                              {"maximized", false},
                              {"speechBubbles", true}});
    auto created = Root::create(std::move(settings));
    ASSERT_TRUE(created) << created.error().what();
    auto& root = **created;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto manager = PaneManager::create(**context);
    ASSERT_TRUE(manager) << manager.error().what();
    auto menu = GraphicsMenu::create(**context, **manager, {});
    ASSERT_TRUE(menu) << menu.error().what();
    auto displayed = (*manager)->display_pane(PaneLayer::Window, *menu, {});
    ASSERT_TRUE(displayed) << displayed.error().what();
    auto material = (*menu)->require_child<ButtonWidget>("enhancedLightingCheckbox");
    auto water = (*menu)->require_child<ButtonWidget>("waterEffectsCheckbox");
    auto shadows = (*menu)->require_child<ButtonWidget>("terrainShadowsCheckbox");
    auto bounce = (*menu)->require_child<ButtonWidget>("terrainBounceCheckbox");
    auto reflection = (*menu)->require_child<ButtonWidget>("materialReflectionCheckbox");
    ASSERT_TRUE(material && water && shadows && bounce && reflection);
    auto quality = (*menu)->require_child<LabelWidget>("terrainShadowQualityLabel");
    ASSERT_TRUE(quality);
    auto const panel = (*menu)->screen_bound_rect();
    ASSERT_TRUE((*menu)->render(panel));
    // Measure the actual text and hit boxes, including their nearest output controls.
    constexpr std::array NAMES{"hdrPeakSlider.grid",         "renderOutputStatusLabel",
                               "enhancedLightingCheckbox",   "enhancedLightingLabel",
                               "waterEffectsCheckbox",       "waterEffectsLabel",
                               "terrainShadowsCheckbox",     "terrainShadowsLabel",
                               "terrainBounceCheckbox",      "terrainBounceLabel",
                               "materialReflectionCheckbox", "materialReflectionLabel",
                               "terrainShadowQuality.down",  "terrainShadowQualityLabel",
                               "terrainShadowQuality.up"};
    std::array<RectI, NAMES.size()> bounds;
    for (std::size_t i = 0; i < NAMES.size(); ++i) {
        auto child = (*menu)->require_child(String(std::string_view(NAMES[i])));
        ASSERT_TRUE(child) << NAMES[i];
        bounds[i] = (*child)->screen_bound_rect();
        // Slider containers have no size. The thumb can extend beyond the track.
        if (i == 0) {
            auto thumb = (*menu)->require_child("hdrPeakSlider.jog");
            ASSERT_TRUE(thumb);
            bounds[i].combine((*thumb)->screen_bound_rect());
        }
        EXPECT_FALSE(bounds[i].is_empty()) << NAMES[i];
        EXPECT_TRUE(panel.contains(bounds[i]))
            << NAMES[i] << " at " << (bounds[i].min() - panel.min()).x() << ","
            << (bounds[i].min() - panel.min()).y() << " size " << bounds[i].size().x() << "x"
            << bounds[i].size().y() << " in " << panel.size().x() << "x" << panel.size().y();
        for (std::size_t j = 0; j < i; ++j)
            EXPECT_FALSE(bounds[i].intersects(bounds[j], false)) << NAMES[i] << " / " << NAMES[j];
    }

    EXPECT_EQ(bounds[10].min().x(), bounds[6].min().x());
    EXPECT_EQ(bounds[11].min().x(), bounds[7].min().x());
    EXPECT_LT(bounds[12].max().x(), bounds[13].min().x());
    EXPECT_LT(bounds[13].max().x(), bounds[14].min().x());

    auto press = [&](std::string_view name) {
        auto button = (*menu)->require_child<ButtonWidget>(String(name));
        ASSERT_TRUE(button) << name;
        auto pixel = Vec2F((*button)->screen_bound_rect().center()) * (*context)->interface_scale();
        ASSERT_TRUE((*menu)->send_event(MouseButtonDownEvent{MouseButton::Left, pixel})) << name;
        ASSERT_TRUE((*menu)->send_event(MouseButtonUpEvent{MouseButton::Left, pixel})) << name;
    };
    auto backAndReopen = [&] {
        press("cancel");
        ASSERT_TRUE((*manager)->update(0));
        ASSERT_FALSE((*manager)->is_displayed(*menu));
        ASSERT_TRUE((*manager)->display_pane(PaneLayer::Window, *menu, {}));
        ASSERT_TRUE((*menu)->render((*menu)->screen_bound_rect()));
    };

    // An old config has no individual preferences. Off gates input, not stored choices.
    EXPECT_FALSE((*material)->is_checked());
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: MED");
    press("terrainShadowQuality.up");
    EXPECT_EQ((*quality)->text(), "SHADOW: MED");
    press("terrainShadowsCheckbox");
    EXPECT_TRUE((*shadows)->is_checked());
    EXPECT_TRUE((*bounce)->is_checked());
    EXPECT_TRUE((*reflection)->is_checked());
    press("enhancedLightingCheckbox");
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: HIGH");
    press("terrainShadowQuality.up");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    EXPECT_EQ((*configuration)->get("terrainShadowQuality", 1), Json(1));
    press("waterEffectsCheckbox");
    press("terrainShadowsCheckbox");
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    press("terrainShadowQuality.up");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    press("terrainBounceCheckbox");
    press("materialReflectionCheckbox");
    EXPECT_TRUE((*material)->is_checked());
    EXPECT_TRUE((*water)->is_checked());
    EXPECT_FALSE((*shadows)->is_checked());
    EXPECT_FALSE((*bounce)->is_checked());
    EXPECT_FALSE((*reflection)->is_checked());
    EXPECT_EQ((*configuration)->get("enhancedLighting", false), Json(false));
    EXPECT_EQ((*configuration)->get("waterEffects", false), Json(false));
    backAndReopen();
    EXPECT_FALSE((*material)->is_checked());
    EXPECT_FALSE((*water)->is_checked());
    EXPECT_TRUE((*shadows)->is_checked());
    EXPECT_TRUE((*bounce)->is_checked());
    EXPECT_TRUE((*reflection)->is_checked());

    EXPECT_EQ((*quality)->text(), "SHADOW: MED");
    press("enhancedLightingCheckbox");
    press("terrainShadowQuality.up");
    press("terrainShadowsCheckbox");
    press("materialReflectionCheckbox");
    press("accept");
    EXPECT_EQ((*configuration)->get("terrainShadowQuality"), Json(2));
    EXPECT_EQ((*configuration)->get("enhancedLighting"), Json(true));
    EXPECT_EQ((*configuration)->get("terrainShadows"), Json(false));
    EXPECT_EQ((*configuration)->get("terrainBounce"), Json(true));
    EXPECT_EQ((*configuration)->get("materialReflection"), Json(false));

    // Water remains independently selectable while the master is off.
    press("enhancedLightingCheckbox");
    press("waterEffectsCheckbox");
    press("accept");
    ASSERT_TRUE(root.reload());
    configuration = root.configuration();
    ASSERT_TRUE(configuration);
    EXPECT_EQ((*configuration)->get("enhancedLighting"), Json(false));
    EXPECT_EQ((*configuration)->get("waterEffects"), Json(true));
    backAndReopen();
    EXPECT_EQ((*configuration)->get("terrainShadowQuality"), Json(2));
    EXPECT_EQ((*quality)->text(), "SHADOW: HIGH");
    EXPECT_FALSE((*material)->is_checked());
    EXPECT_TRUE((*water)->is_checked());
    press("enhancedLightingCheckbox");
    EXPECT_FALSE((*shadows)->is_checked());
    EXPECT_TRUE((*bounce)->is_checked());
    EXPECT_FALSE((*reflection)->is_checked());
    press("terrainShadowsCheckbox");
    press("terrainShadowQuality.up");
    press("terrainBounceCheckbox");
    press("waterEffectsCheckbox");
    press("accept");
    EXPECT_EQ((*configuration)->get("terrainShadowQuality"), Json(0));
    EXPECT_EQ((*configuration)->get("terrainShadows"), Json(true));
    EXPECT_EQ((*configuration)->get("terrainBounce"), Json(false));
    EXPECT_EQ((*configuration)->get("materialReflection"), Json(false));
    EXPECT_EQ((*configuration)->get("waterEffects"), Json(false));
    ASSERT_TRUE((*configuration)->set("terrainShadowQuality", -1));
    backAndReopen();
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    ASSERT_TRUE((*configuration)->set("terrainShadowQuality", 3));
    backAndReopen();
    EXPECT_EQ((*quality)->text(), "SHADOW: HIGH");
}

const GameTestRegistration SURFACE_OPTICS_OPTIONS(
    "GraphicsMenuTest", "SurfaceOpticsApplyAndCancel",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_surface_optics_options); });

void exercise_unavailable_audio(GameTest& fixture, Application const& application) {
    ASSERT_FALSE(SDL_WasInit(SDL_INIT_AUDIO));
    auto const& controller = application.app_controller();
    controller->enable_audio();
    controller->disable_audio();
    auto created = Voice::create(fixture.root(), controller);
    ASSERT_TRUE(created) << created.error().what();
    auto& voice = **created;
    ASSERT_TRUE(voice.available_devices().empty());
    Json settings =
        JsonObject{{"enabled", true}, {"inputEnabled", true}, {"deviceName", "absent microphone"}};
    ASSERT_TRUE(voice.load_json(settings, true));
    ASSERT_TRUE(voice.init());
    ASSERT_TRUE(voice.update(0));
    auto saved = voice.save_json();
    EXPECT_TRUE(saved.get<bool>("enabled").value_or(false));
    EXPECT_TRUE(saved.get<bool>("inputEnabled").value_or(false));
    EXPECT_EQ(saved.get<String>("deviceName").value_or(String()), "absent microphone");
    EXPECT_FALSE(controller->close_audio_input_device());
}

const GameTestRegistration UNAVAILABLE_AUDIO(
    "OptionalDevices", "NoAudioDriverKeepsClientAndVoiceSettings", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_unavailable_audio, "asterbound-nonexistent-driver");
    });

void exercise_unavailable_microphone(GameTest& fixture, Application const& application) {
    ASSERT_TRUE(SDL_WasInit(SDL_INIT_AUDIO));
    auto const& controller = application.app_controller();
    auto created = Voice::create(fixture.root(), controller);
    ASSERT_TRUE(created) << created.error().what();
    auto& voice = **created;
    auto devices = voice.available_devices();
    ASSERT_FALSE(devices.empty());
    Json prefs = JsonObject{{"inputEnabled", true}, {"deviceName", devices.front()}};
    ASSERT_TRUE(voice.load_json(prefs, true));
    ASSERT_TRUE(voice.init());
    EXPECT_FALSE(controller->close_audio_input_device());
    auto saved = voice.save_json();
    EXPECT_TRUE(saved.get<bool>("inputEnabled").value_or(false));
    EXPECT_EQ(saved.get<String>("deviceName").value_or(String()), devices.front());

    ASSERT_TRUE(
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE, "/dev/zero", SDL_HINT_OVERRIDE));
    ASSERT_TRUE(voice.load_json(saved, true));
    ASSERT_TRUE(voice.update(0));
    EXPECT_FALSE(controller->close_audio_input_device());
    ASSERT_TRUE(voice.set_device_name(std::nullopt));
    EXPECT_TRUE(controller->close_audio_input_device());
}

const GameTestRegistration UNAVAILABLE_MICROPHONE(
    "OptionalDevices", "MissingMicrophoneRetriesOnlyOnPreferenceChange", [](GameTest& fixture) {
        for (int i = 0; i < SDL_GetNumAudioDrivers(); ++i) {
            if (std::string_view(SDL_GetAudioDriver(i)) == "disk") {
                run_surface_scenario(fixture, exercise_unavailable_microphone, "disk");
                return;
            }
        }
        GTEST_SKIP() << "SDL disk audio driver is not compiled in";
    });

void exercise_optional_ui_content(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(
        File::write_file(String(
                             R"({"buttonClickSound":["bad/path"],"buttonReleaseSound":["bad/path"],
      "buttonHoverSound":["bad/path"],"buttonHoverOffSound":["bad/hover-off"]})"),
                         File::relative_to(overlay, "interface.config.patch")));
    auto created = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                               "optional-ui.config");
    ASSERT_TRUE(created) << created.error().what();
    auto& root = **created;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context);
    (*context)->bind_input(**input);

    class CursorWarnings : public LogSink {
    public:
        std::expected<void, StarException> log(std::string_view message, LogLevel) override {
            if (message.contains("Ignoring invalid cursor override"))
                ++count;
            if (message.contains("bad/hover-off") && failHoverOff)
                return std::unexpected(StarException("hover-off warning failed"));
            return {};
        }
        std::atomic<unsigned> count{};
        std::atomic<bool> failHoverOff{};
    };
    auto warnings = std::make_shared<CursorWarnings>();
    warnings->set_level(LogLevel::Warn);
    root.logger().add_sink(warnings);
    auto cursor = InterfaceCursor::create(**context);
    ASSERT_TRUE(cursor);
    auto size = (*cursor)->size();
    ASSERT_TRUE((*cursor)->set_cursor("invalid/path"));
    ASSERT_TRUE((*cursor)->set_cursor("invalid/path"));
    EXPECT_EQ(warnings->count.load(), 1u);
    EXPECT_EQ((*cursor)->size(), size);
    ASSERT_TRUE((*cursor)->drawable());

    auto overlayPlayer = Cinematic::create(**context);
    ASSERT_TRUE(overlayPlayer);
    auto& cinema = **overlayPlayer;
    Json panel = JsonObject{{"drawables", JsonArray{JsonObject{{"image", 17}}}},
                            {"startTime", 5},
                            {"keyframes", JsonArray{JsonObject{{"timecode", 0}, {"alpha", 1}},
                                                    JsonObject{{"timecode", 100}}}}};
    Json definition = JsonObject{{"panels", JsonArray{panel}},
                                 {"audio", JsonArray{}},
                                 {"letterbox", false},
                                 {"muteSfx", true},
                                 {"muteMusic", true}};
    ASSERT_TRUE(cinema.load(definition));
    cinema.set_time(0);
    EXPECT_FALSE(cinema.render());  // Missing renderer is not a content failure.
    ASSERT_FALSE(cinema.completed());
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    ASSERT_TRUE(cinema.render());
    ASSERT_TRUE(cinema.suppress_input());
    std::optional<RectI> clip = RectI(5, 5, 25, 25);
    ASSERT_TRUE(application.renderer()->set_scissor_rect(clip));
    cinema.set_time(6);
    ASSERT_TRUE(cinema.render());
    EXPECT_EQ(application.renderer()->scissor_rect(), clip);
    EXPECT_TRUE(cinema.completed());
    EXPECT_FALSE(cinema.suppress_input());
    EXPECT_FALSE(cinema.mute_music());
    EXPECT_FALSE(cinema.mute_sfx());
    ASSERT_TRUE(application.renderer()->set_scissor_rect({}));
    auto database = root.content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    auto item =
        (*database)->from_json(JsonObject{{"name", "perfectlygenericitem"},
                                          {"count", 2},
                                          {"parameters", JsonObject{{"rarityBorder", 17}}}});
    ASSERT_TRUE(item && *item);
    struct SlotItem : Item {
        explicit SlotItem(Item const& source) : Item(source) {}
        using Item::set_instance_value;
        using Item::set_rarity;
        std::expected<std::shared_ptr<Item>, StarException> clone() const override {
            return std::make_shared<SlotItem>(*this);
        }
    };
    auto current = std::make_shared<SlotItem>(**item);
    auto slot = ItemSlotWidget::create(**context, current, {});
    ASSERT_TRUE(slot) << slot.error().what();
    // Visibility is updated after the border and icon are submitted. A
    // successful but prematurely skipped render would leave this bar visible.
    auto durability = (*slot)->require_child<ProgressWidget>("durabilityBar");
    ASSERT_TRUE(durability);
    ASSERT_TRUE((*durability)->show());
    (*slot)->show_durability(true);
    auto textures = (*context)->asset_texture_group();
    ASSERT_TRUE(textures);
    auto expectBorder = [&](Rarity rarity, AssetPath const& path) {
        SCOPED_TRACE(AssetPath::join(path).utf8());
        current->set_rarity(rarity);
        auto expected = textures->get().load_texture(path);
        ASSERT_TRUE(expected) << expected.error().what();
        auto& renderer = *application.renderer();
        ASSERT_TRUE(renderer.flush());
        ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
        auto const& draws = renderer.immediate_primitives();
        ASSERT_FALSE(draws.empty());
        auto border = std::get_if<RenderQuad>(&draws.front());
        ASSERT_TRUE(border);
        EXPECT_EQ(border->texture, *expected) << "submitted primitives: " << draws.size();
    };
    // Initial icon and glyph uploads may flush earlier quads. Check the first
    // render's state transition, then inspect the warmed primitive list.
    ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
    EXPECT_FALSE((*durability)->active());
    expectBorder(Rarity::Common, "/interface/inventory/itembordercommon.png");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", ""));
    expectBorder(Rarity::Uncommon, "/interface/inventory/itemborderuncommon.png");
    expectBorder(Rarity::Rare, "/interface/inventory/itemborderrare.png");
    expectBorder(Rarity::Legendary, "/interface/inventory/itemborderlegendary.png");
    expectBorder(Rarity::Essential, "/interface/inventory/itemborderessential.png");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", "RaRe"));
    expectBorder(Rarity::Common, "/interface/inventory/itemborderrare.png");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", "/INTERFACE/COOLDOWN.PNG:3?FLIPX"));
    expectBorder(Rarity::Common, "/interface/cooldown.png:3?flipx");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", false));
    expectBorder(Rarity::Common, "/interface/inventory/itembordercommon.png");
    (*slot)->show_durability(false);
    ASSERT_TRUE((*durability)->show());
    ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
    EXPECT_FALSE((*durability)->active());
    (*slot)->show_count(false);
    auto checkFrame = [&](float progress, int frame) {
        auto expected = textures->get().load_texture(
            AssetPath(String(Star::format("/interface/cooldown.png:{}", frame))));
        ASSERT_TRUE(expected);
        (*slot)->set_progress(progress);
        auto& renderer = *application.renderer();
        ASSERT_TRUE(renderer.flush());
        ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
        auto const& draws = renderer.immediate_primitives();
        ASSERT_FALSE(draws.empty());
        auto quad = std::get_if<RenderQuad>(&draws.back());
        ASSERT_TRUE(quad);
        EXPECT_EQ(quad->texture, *expected);
    };
    checkFrame(-1, 0);
    checkFrame(0.5f, 9);
    // Supply runtime bit patterns so fast-math cannot fold nonfinite arguments.
    volatile std::uint32_t infinityBits{0x7f800000u};
    auto const infinity = std::bit_cast<float>(std::uint32_t{infinityBits});
    checkFrame(std::bit_cast<float>(infinityBits | 0x400000u), 9);
    checkFrame(infinity, 9);
    checkFrame(2, 18);
    auto invalidClick = MouseButtonDownEvent{MouseButton::Left, {infinity, 0}};
    EXPECT_EQ((*slot)->send_event(invalidClick), false);
    ASSERT_TRUE(cinema.load(definition));
    ASSERT_TRUE(cinema.load_optional(std::unexpected(StarException("invalid cinematic asset"))));
    EXPECT_TRUE(cinema.completed());
    EXPECT_FALSE(cinema.suppress_input());

    auto button = ButtonWidget::create(**context);
    ASSERT_TRUE(button);
    ASSERT_TRUE((*button)->set_images("/interface/title/joinserverUp.png"));
    ASSERT_TRUE((*button)->render((*button)->screen_bound_rect()));
    int releases = 0;
    (*button)->set_callback([&](Widget&) -> std::expected<void, StarException> {
        if (++releases == 2)
            return std::unexpected(StarException("callback failed"));
        return {};
    });
    ASSERT_TRUE((*button)->mouse_over());
    ASSERT_TRUE((*button)->mouse_out());
    auto cancelled = (*button)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}});
    ASSERT_TRUE(cancelled && *cancelled);
    ASSERT_TRUE((*button)->cancel_pointer_input());
    EXPECT_FALSE((*button)->is_pressed());
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 0);

    for (int n = 1; n <= 2; ++n) {
        auto down = (*button)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}});
        ASSERT_TRUE(down && *down);
        ASSERT_TRUE((*button)->is_pressed());
        ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Right, {1, 1}}));
        EXPECT_TRUE((*button)->is_pressed());
        EXPECT_EQ(releases, n - 1);
        auto up = (*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}});
        EXPECT_EQ(up.has_value(), n == 1);
        EXPECT_EQ(releases, n);
        EXPECT_FALSE((*button)->is_pressed());
    }

    auto pane = Pane::create(**context);
    ASSERT_TRUE(pane);
    ASSERT_TRUE((*pane)->show());
    (*pane)->set_size((*button)->size());
    (*pane)->lock_position();
    ASSERT_TRUE((*pane)->add_child("button", *button));
    (*button)->set_pressed_offset({});
    (*button)->set_sustain_callback_on_down_hold(true);
    (*button)->disable();
    // Pane sends mouse_return_still_down before the first raw down on a new target.
    ASSERT_TRUE((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}}));
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());
    ASSERT_TRUE((*button)->render((*button)->screen_bound_rect()));
    (*button)->enable();
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 2);

    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->is_hovered());
    ASSERT_TRUE((*button)->is_pressed());
    (*button)->set_enabled(false);
    (*button)->set_enabled(true);
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());
    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->toggle_visibility());
    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->show());
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());

    ASSERT_TRUE((*button)->mouse_return_still_down());
    warnings->failHoverOff = true;
    EXPECT_FALSE((*button)->mouse_out());
    warnings->failHoverOff = false;
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 2);

    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->render(RectI(500, 500, 510, 510)));
    EXPECT_EQ(releases, 2);
    ASSERT_TRUE((*button)->render((*button)->screen_bound_rect()));
    EXPECT_EQ(releases, 3);
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 4);

    (*button)->set_callback([&](Widget&) -> std::expected<void, StarException> {
        ++releases;
        EXPECT_TRUE((*button)->is_pressed());
        return (*button)->set_pressed(true);
    });
    ASSERT_TRUE((*button)->mouse_return_still_down());
    auto const press = (*button)->press_id();
    ASSERT_TRUE((*button)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ((*button)->press_id(), press);
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 5);
    EXPECT_NE((*button)->press_id(), press);
    EXPECT_TRUE((*button)->is_pressed());
    ASSERT_TRUE((*button)->cancel_pointer_input());

    Widget tree(**context);
    tree.set_size({32, 32});
    auto makeHeld = [&](WidgetCallbackFunc callback) -> std::shared_ptr<ButtonWidget> {
        auto held = ButtonWidget::create(**context);
        if (!held || !(*held)->set_pressed(true))
            return {};
        (*held)->set_invisible(true);
        (*held)->set_size(tree.size());
        (*held)->set_sustain_callback_on_down_hold(true);
        (*held)->set_callback(std::move(callback));
        return *held;
    };
    std::string order;
    auto record = [&](Widget& child) -> std::expected<void, StarException> {
        order += child.name().utf8();
        return {};
    };
    auto survivor = makeHeld(record);
    auto skipped = makeHeld(record);
    auto added = makeHeld(record);
    auto removed = makeHeld([&](Widget& self) -> std::expected<void, StarException> {
        order += "A";
        EXPECT_TRUE(tree.remove_child(self));
        EXPECT_TRUE(tree.remove_child("B"));
        return tree.add_child_at("D", added, 0);
    });
    ASSERT_TRUE(survivor && skipped && added && removed);
    std::weak_ptr<Widget> lifetime = removed;
    auto nested = makeHeld(record);
    ASSERT_TRUE(nested);
    ASSERT_TRUE(removed->add_child("nested", nested));
    ASSERT_TRUE(tree.add_child("A", std::move(removed)));
    ASSERT_TRUE(tree.add_child("B", skipped));
    ASSERT_TRUE(tree.add_child("C", survivor));
    ASSERT_TRUE(tree.render(tree.screen_bound_rect()));
    EXPECT_EQ(order, "AC");
    EXPECT_TRUE(lifetime.expired());

    // A release propagates in reverse order even if the releasing button removes itself.
    order.clear();
    survivor->set_callback([&](Widget& self) -> std::expected<void, StarException> {
        order += "C";
        EXPECT_TRUE(tree.remove_child_at(1));
        EXPECT_FALSE(self.parent());
        return tree.add_child_at("B", skipped, 0);
    });
    survivor.reset();
    ASSERT_TRUE(tree.send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(order, "CD");
    EXPECT_TRUE(skipped->is_pressed());

    // Hiding an ancestor stops the current branch, including unvisited siblings.
    order.clear();
    skipped->set_callback([&](Widget&) -> std::expected<void, StarException> {
        order += "B";
        return tree.hide();
    });
    ASSERT_TRUE(skipped->add_child("nested", nested));
    ASSERT_TRUE(added->set_pressed(true));
    ASSERT_TRUE(tree.render(tree.screen_bound_rect()));
    EXPECT_EQ(order, "B");
}

const GameTestRegistration OPTIONAL_UI_CONTENT(
    "OptionalUiContent", "BadMediaDoesNotInterruptInputOrEscapeOverlay",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_optional_ui_content); });

const GameTestRegistration
    CURSOR_UI_SCALE("InterfaceCursor", "SwitchingToAReticlePreservesLogicalSizeAndHotspot",
                    [](GameTest& fixture) {
                        auto configuration = fixture.root().configuration();
                        ASSERT_TRUE(configuration);
                        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                        auto context = GuiContext::create(fixture.root(), {}, {});
                        ASSERT_TRUE(context) << context.error().what();
                        auto cursor = InterfaceCursor::create(**context);
                        ASSERT_TRUE(cursor) << cursor.error().what();
                        for (float ui : {1.0f, 2.5f, 3.0f}) {
                            ASSERT_TRUE((*cursor)->reset_cursor());
                            auto scale = (*cursor)->scale(ui);
                            EXPECT_EQ(Vec2F((*cursor)->size()) * scale, Vec2F(16, 16) * ui);
                            EXPECT_EQ(Vec2F((*cursor)->offset()) * scale, Vec2F(2, 0) * ui);
                            ASSERT_TRUE((*cursor)->set_cursor("/cursors/reticle0.cursor"));
                            scale = (*cursor)->scale(ui);
                            EXPECT_EQ(Vec2F((*cursor)->size()) * scale, Vec2F(30, 30) * ui);
                            EXPECT_EQ(Vec2F((*cursor)->offset()) * scale, Vec2F(15, 15) * ui);
                        }
                    });

}  // namespace
#endif
