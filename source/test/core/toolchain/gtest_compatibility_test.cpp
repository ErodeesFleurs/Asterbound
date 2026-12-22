#include <gtest/gtest.h>

static_assert(!GTEST_HAS_RTTI && !GTEST_HAS_EXCEPTIONS);

TEST(GoogleTestCompatibility, PrintsUtf8CharacterAndString) {
    EXPECT_EQ(testing::PrintToString(u8'A'), "U+0041");
    // This overload needs the C++20-and-newer printer in the linked archive.
    EXPECT_EQ(testing::PrintToString(std::u8string(u8"UTF-8")), R"(u8"UTF-8")");
}
