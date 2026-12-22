import std;
import star.format;
import star.string;
import star.text;

#include "gtest/gtest.h"

using namespace Star;

TEST(TextReveal, CountsLiteralPrefixesAndRejectsInvalidText) {
    EXPECT_EQ(text::reveal_length(String("^^red;界\x1breset;\r\n\v ^")), 4u);
    EXPECT_EQ(text::reveal_length(String("^red;\x1breset;\r\n\v")), 0u);
    EXPECT_FALSE(text::reveal_length(String(std::string("\xc3^red;\xa9"))));
}
