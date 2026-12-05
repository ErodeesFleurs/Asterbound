module;
import star.item_descriptor;
import std;

namespace Star {
// NOLINTNEXTLINE(readability-identifier-naming): GoogleTest discovers the ItemDescriptor printer by ADL under this exact name.
void PrintTo(ItemDescriptor const& descriptor, std::ostream* stream);
}  // namespace Star

#include "gtest/gtest.h"
import star.root;

namespace Star {

class GameTest;

class GameTestEnvironment : public testing::Environment {
public:
    explicit GameTestEnvironment(Root::Settings settings);
    void SetUp() override;
    void TearDown() override;
private:
    friend class GameTest;
    Root::Settings settings_;
    std::unique_ptr<Root> root_;
    bool ready_ = false;
};

class GameTest : public testing::Test {
public:
    using Body = void (*)(GameTest&);
    GameTest(GameTestEnvironment& environment, Body body);
    Root& root() const;
    Root::Settings const& root_settings() const;
    static bool check(bool passed, std::string_view message,
                      std::source_location at = std::source_location::current()) {
        if (!passed)
            ADD_FAILURE_AT(at.file_name(), static_cast<int>(at.line())) << message;
        return passed;
    }
private:
    void TestBody() override;
    GameTestEnvironment& environment_;
    Body body_;
};

// Static descriptors contain test metadata only. The executable explicitly binds
// its environment owner to each gtest factory before running any tests.
class GameTestRegistration {
public:
    GameTestRegistration(std::string_view suite, std::string_view name, GameTest::Body body,
                         std::source_location location = std::source_location::current());
    void bind(GameTestEnvironment& environment) const;
private:
    std::string_view suite_;
    std::string_view name_;
    GameTest::Body body_;
    std::source_location location_;
};

void register_game_tests(GameTestEnvironment& environment);

}  // namespace Star

export module star.game_test;
export namespace Star {
using ::Star::PrintTo;
using ::Star::GameTest;
using ::Star::GameTestEnvironment;
using ::Star::GameTestRegistration;
using ::Star::register_game_tests;
}  // namespace Star
