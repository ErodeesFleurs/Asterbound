import std;
import star.logging;
import star.option_parser;
import star.root_loader;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

TEST(RootLoaderTest, RuntimeConfigRequiresPath) {
    auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, {}});
    ASSERT_TRUE(loader) << loader.error().what();
    String const arguments[] = {"-runtimeconfig"};
    auto parsed = loader->parse_options(arguments);
    ASSERT_TRUE(parsed) << parsed.error().what();
    ASSERT_EQ(parsed->errors.size(), 1u);
    EXPECT_EQ(parsed->errors.front(),
              "Option '-runtimeconfig' must be followed by an argument");
    EXPECT_FALSE(parsed->options.switches.contains("runtimeconfig"));
}
