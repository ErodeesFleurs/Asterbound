import std;
import star.format;
import star.vector;
import star.input_event;
import star.application;
import star.thread;
import star.time;
import star.logging;
import star.string;

namespace Star {

std::expected<void, StarException> Application::startup(StringList const&) {
    return {};
}

std::expected<void, StarException>
Application::initialize_application(std::shared_ptr<ApplicationController> appController) {
    appController_ = std::move(appController);
    return application_init_();
}

std::expected<void, StarException>
Application::initialize_renderer(std::shared_ptr<Renderer> renderer) {
    renderer_ = std::move(renderer);
    return render_init_();
}

std::expected<void, StarException> Application::application_init_() {
    return {};
}

std::expected<void, StarException> Application::render_init_() {
    return {};
}

std::expected<void, StarException> Application::window_changed(WindowMode, Vec2U) {
    return {};
}

std::expected<void, StarException> Application::process_input(InputEvent const&) {
    return {};
}

std::expected<void, StarException> Application::update() {
    return {};
}

unsigned Application::frames_skipped() const {
    return 0;
}

std::expected<void, StarException> Application::render() {
    return {};
}

std::expected<void, StarException> Application::frame_presented() {
    return {};
}

std::expected<void, StarException> Application::get_audio_data(std::span<std::int16_t> samples,
                                                               std::size_t) {
    std::ranges::fill(samples, 0);
    return {};
}

std::expected<void, StarException> Application::shutdown() {
    return {};
}
}  // namespace Star
