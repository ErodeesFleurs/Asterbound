#include "gtest/gtest.h"
import std;
import star.format;
import star.game_test;
import star.root;
import star.configuration;
import star.logging;
import star.item_descriptor;
import star.text_formatter;

namespace Star {

void PrintTo(ItemDescriptor const& descriptor, std::ostream* stream) {
    TextBuffer output;
    auto printed = write_text(output, descriptor);
    if (!printed)
        *stream << "<ItemDescriptor rendering failed: " << printed.error().what() << ">";
    else
        *stream << output.view();
}

namespace {

class ErrorLogSink : public LogSink {
public:
    ErrorLogSink() {
        set_level(LogLevel::Error);
    }
    [[nodiscard]] std::expected<void, StarException> log(std::string_view message,
                                                         LogLevel) override {
        ADD_FAILURE() << "Error was logged: " << message;
        return {};
    }
};

std::vector<std::reference_wrapper<GameTestRegistration const>>& game_test_registrations() {
    static std::vector<std::reference_wrapper<GameTestRegistration const>> registrations;
    return registrations;
}

}  // namespace

GameTestEnvironment::GameTestEnvironment(Root::Settings settings)
    : settings_(std::move(settings)) {}

void GameTestEnvironment::SetUp() {
    auto root = Root::create(settings_);
    ASSERT_TRUE(root) << root.error().what();
    root_ = std::move(*root);
    root_->logger().add_sink(std::make_shared<ErrorLogSink>());
    auto configuration = root_->configuration();
    ASSERT_TRUE(configuration) << configuration.error().what();
    auto clearUniverse = (*configuration)->set("clearUniverseFiles", true);
    ASSERT_TRUE(clearUniverse) << clearUniverse.error().what();
    auto clearPlayer = (*configuration)->set("clearPlayerFiles", true);
    ASSERT_TRUE(clearPlayer) << clearPlayer.error().what();
    ready_ = true;
}

void GameTestEnvironment::TearDown() {
    root_.reset();
    ready_ = false;
}

GameTest::GameTest(GameTestEnvironment& environment, Body body)
    : environment_(environment),
      body_(body) {}

Root& GameTest::root() const {
    return *environment_.root_;
}

Root::Settings const& GameTest::root_settings() const {
    return environment_.settings_;
}

void GameTest::TestBody() {
    if (!environment_.ready_)
        GTEST_SKIP() << "Game test environment setup failed";
    body_(*this);
}

GameTestRegistration::GameTestRegistration(std::string_view suite, std::string_view name,
                                           GameTest::Body body, std::source_location location)
    : suite_(suite),
      name_(name),
      body_(body),
      location_(location) {
    game_test_registrations().push_back(std::cref(*this));
}

void GameTestRegistration::bind(GameTestEnvironment& environment) const {
    testing::RegisterTest(suite_.data(), name_.data(), nullptr, nullptr, location_.file_name(),
                          static_cast<int>(location_.line()), [&environment, body = body_]() {
                              return new GameTest(environment, body);
                          });
}

void register_game_tests(GameTestEnvironment& environment) {
    for (auto const& registration : game_test_registrations())
        registration.get().bind(environment);
}

}  // namespace Star
