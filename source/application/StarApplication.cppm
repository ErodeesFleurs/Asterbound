module;

import std;
import star.format;
import star.string;
import star.vector;
import star.input_event;
import star.logging;

namespace Star {

class ApplicationController;
class Renderer;

struct ApplicationExceptionTag {
    static constexpr std::string_view name() {
        return "ApplicationException";
    }
};
using ApplicationException = StarError<ApplicationExceptionTag, StarException>;

enum class WindowMode { Normal, Maximized, Fullscreen, Borderless };

// Lifecycle, input, simulation and presentation preparation have one application
// owner (ClientLogic), separate from the SDL/Vulkan main thread. Audio callbacks
// are the explicit exception below. Never share live UI/Lua/world state with
// the graphics consumer.
class Application {
public:
    struct FrameTimings {
        std::int64_t events = 0;
        std::int64_t updates = 0;
        std::int64_t render = 0;
        std::int64_t finish = 0;
        std::int64_t gui = 0;
        std::int64_t present = 0;
        std::int64_t throttle = 0;
        std::int64_t total = 0;
        unsigned updateCount = 0;
    };

    virtual ~Application() = default;

    // Called once on application startup, before any other methods.
    [[nodiscard]] virtual std::expected<void, StarException> startup(StringList const& cmdLineArgs);

    // Available after startup and until this application is destroyed.
    virtual Logger& logger() const = 0;

    // Called before rendering initialization. The controller remains bound
    // even if the initialization hook fails, including during shutdown.
    [[nodiscard]] std::expected<void, StarException>
    initialize_application(std::shared_ptr<ApplicationController> appController);

    // Called at startup and whenever the renderer is recreated. The hook
    // and subsequent shutdown see the newly bound renderer even on failure.
    [[nodiscard]] std::expected<void, StarException>
    initialize_renderer(std::shared_ptr<Renderer> renderer);

    // Called when the window mode or size is changed.
    [[nodiscard]] virtual std::expected<void, StarException> window_changed(WindowMode windowMode,
                                                                            Vec2U screenSize);
    [[nodiscard]] virtual std::expected<void, StarException> window_focus_lost() { return {}; }

    // Called before update, once for every pending event.
    [[nodiscard]] virtual std::expected<void, StarException> process_input(InputEvent const& event);

    // Fixed simulation updates, zero or more times between renders. No ImGui
    // frame is active here; immediate-mode UI submission belongs in render().
    [[nodiscard]] virtual std::expected<void, StarException> update();

    // Returns how many frames have been skipped.
    virtual unsigned frames_skipped() const;

    // Independently paced by the render cap and VSync, with one active ImGui
    // frame per call. May run without a simulation update, or after several.
    [[nodiscard]] virtual std::expected<void, StarException> render();

    // A prepared frame has actually been presented. Runs on the application
    // owner before preparing another frame, never on the graphics consumer.
    [[nodiscard]] virtual std::expected<void, StarException> frame_presented();

    // Will be called *from a different thread* to retrieve audio data (if audio
    // is playing). Default implementation simply fills the buffer with silence.
    [[nodiscard]] virtual std::expected<void, StarException>
    get_audio_data(std::span<std::int16_t> sampleData, std::size_t frameCount);

    // Called once after audio callbacks stop, including on failure. Release all
    // retained platform services and sockets here: main joins SDK callbacks and
    // releases graphics resources before Application destruction and logger death.
    [[nodiscard]] virtual std::expected<void, StarException> shutdown();

    std::shared_ptr<ApplicationController> const& app_controller() const;
    std::shared_ptr<Renderer> const& renderer() const;
    // Previous completed pipeline iteration, in wall-clock microseconds.
    // Accessed on the application owner only. CPU preparation, backend submission
    // and waiting may overlap; these are not GPU execution timers.
    FrameTimings const& frame_timings() const {
        return frameTimings_;
    }
    void record_frame_timings(FrameTimings timings) {
        frameTimings_ = timings;
    }
protected:
    [[nodiscard]] virtual std::expected<void, StarException> application_init_();
    [[nodiscard]] virtual std::expected<void, StarException> render_init_();

private:
    std::shared_ptr<ApplicationController> appController_;
    std::shared_ptr<Renderer> renderer_;
    FrameTimings frameTimings_;
};

inline std::shared_ptr<ApplicationController> const& Application::app_controller() const {
    return appController_;
}

inline std::shared_ptr<Renderer> const& Application::renderer() const {
    return renderer_;
}

}  // namespace Star

export module star.application;

export namespace Star {
using ::Star::ApplicationController;
using ::Star::Renderer;
using ::Star::Application;
using ::Star::ApplicationExceptionTag;
using ::Star::ApplicationException;
using ::Star::WindowMode;
}  // namespace Star
