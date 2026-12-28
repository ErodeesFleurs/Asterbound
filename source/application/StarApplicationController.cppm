module;
import std;
import star.format;
import star.byte_array;

import star.string;
import star.input_event;
import star.application;
import star.map;
import star.rect;

import star.vector;
namespace Star {

class StatisticsService;
class P2PNetworkingService;
class UserGeneratedContentService;
class DesktopService;
class Image;

// Audio format is always 16 bit signed integer samples
struct AudioFormat {
    unsigned sampleRate;
    unsigned channels;
};

enum class StandaloneUpdateState { Unsupported, Ready, Preparing, Cancelling, Failed, Restarting };

struct WindowModeRejectedTag {
    static constexpr std::string_view name() {
        return "WindowModeRejected";
    }
};
using WindowModeRejected = StarError<WindowModeRejectedTag, ApplicationException>;

enum class WindowTransition { Interactive, Startup };

struct FullscreenModes {
    Vec2U desktop{};
    std::vector<Vec2U> resolutions;
};

// Window size defaults to 800x600, fixed updates to 60hz, rendering to uncapped,
// maximized and fullscreen are false, vsync is on, the cursor is visible, and
// audio and text input are disabled.
class ApplicationController {
public:
    virtual ~ApplicationController() = default;

    // Fixed simulation frequency; changing it discards old timing debt.
    // Invalid (non-finite or non-positive) rates are ignored.
    virtual void set_target_update_rate(float targetUpdateRate) = 0;
    // Independent render cap, preserving the logic deadline when changed.
    // Zero is unlimited; VSync may still block present.
    // Invalid (non-finite or negative) rates are ignored.
    virtual void set_target_render_rate(float rate) = 0;
    // Previous-to-current fixed-step presentation fraction, stable for a render.
    // Starts at 1 after reset, until the first scheduled simulation update.
    virtual float render_interpolation() const = 0;
    // Changes whenever timing resynchronizes or overdue logic debt is discarded.
    virtual std::uint64_t render_epoch() const = 0;
    // Maximum extra updates in one outer-loop batch. Excess overdue whole ticks
    // are discarded instead of allowing unbounded catch-up to starve rendering.
    virtual void set_max_frame_skip(unsigned maxFrameSkip) = 0;

    virtual void set_application_title(String title) = 0;
    [[nodiscard]] virtual FullscreenModes fullscreen_modes() = 0;
    // Publish the settled native mode through window_changed. Only WindowModeRejected
    // guarantees a usable window after an interactive failure.
    [[nodiscard]] virtual std::expected<void, StarException>
    set_window_mode(WindowMode mode, Vec2U size = {},
                    WindowTransition transition = WindowTransition::Interactive) = 0;
#ifdef STAR_SYSTEM_WINDOWS
    virtual void set_borderless_workaround(bool active) = 0;
#endif
    [[nodiscard]] virtual std::expected<void, StarException> set_v_sync_enabled(bool vSync) = 0;
    virtual void set_cursor_visible(bool cursorVisible) = 0;
    virtual void set_cursor_position(Vec2I cursorPosition) = 0;
    virtual void set_cursor_hardware(bool cursorHardware) = 0;
    // Offset is the hotspot in source-image pixels, from the top-left.
    [[nodiscard]] virtual std::expected<bool, StarException>
    set_cursor_image(const String& id, const std::shared_ptr<Image const>& image, float scale,
                     const Vec2I& offset) = 0;
    virtual void set_accepting_text_input(bool acceptingTextInput) = 0;
    virtual void set_text_area(std::optional<std::pair<RectI, int>> area = {}) = 0;

    virtual AudioFormat enable_audio() = 0;
    virtual void disable_audio() = 0;

    using AudioCallback = std::function<void(std::span<std::uint8_t>)>;
    [[nodiscard]] virtual std::expected<bool, StarException>
    open_audio_input_device(std::uint32_t deviceId, int freq, int channels,
                            AudioCallback callback) = 0;
    virtual bool close_audio_input_device() = 0;

    virtual bool has_clipboard() = 0;
    virtual bool set_clipboard(String text) = 0;
    virtual bool set_clipboard_data(StringMap<ByteArray>) = 0;
    [[nodiscard]] virtual std::expected<bool, StarException> set_clipboard_image(
        Image const& image, std::optional<std::reference_wrapper<ByteArray>> png = std::nullopt,
        std::optional<std::reference_wrapper<String const>> path = std::nullopt) = 0;
    [[nodiscard]] virtual std::expected<bool, StarException>
    set_clipboard_file(String const& path) = 0;
    virtual std::optional<String> get_clipboard() = 0;
    virtual std::optional<std::string> get_clipboard_image_bytes() = 0;
    virtual std::optional<std::string> get_clipboard_audio_bytes() = 0;
    virtual std::optional<std::string> get_clipboard_file_reference() = 0;

    virtual bool is_focused() const = 0;

    // Returns the latest actual measured update and render rate, which may be
    // different than the target update rate.
    virtual float update_rate() const = 0;
    virtual float render_fps() const = 0;

    virtual float get_display_scale() const = 0;

    virtual std::shared_ptr<StatisticsService> statistics_service() const = 0;
    virtual std::shared_ptr<P2PNetworkingService> p2p_networking_service() const = 0;
    virtual std::shared_ptr<UserGeneratedContentService> user_generated_content_service() const = 0;
    virtual std::shared_ptr<DesktopService> desktop_service() const = 0;
    // Open only the official Asterbound release page in the system browser.
    [[nodiscard]] virtual bool open_release_page() = 0;
    virtual StandaloneUpdateState standalone_update_state() const = 0;
    virtual void start_standalone_update(String const& targetVersion) = 0;
    virtual void cancel_standalone_update() = 0;
    virtual bool steam_is_flatpak() const = 0;

    // Signals the application to quit
    virtual void quit() = 0;
};

}  // namespace Star

export module star.application_controller;

export namespace Star {
using ::Star::ApplicationController;
using ::Star::AudioFormat;
using ::Star::StandaloneUpdateState;
using ::Star::FullscreenModes;
using ::Star::WindowModeRejected;
using ::Star::WindowTransition;
}  // namespace Star
