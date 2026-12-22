import std;
import star.format;
import star.game_types;
import star.material_types;
import star.test_check;

#include "gtest/gtest.h"

using namespace Star;

TEST(MaterialHueTest, FiniteDegreesTruncateAndWrap) {
    struct HueCase {
        float degrees;
        unsigned hue;
    };
    HueCase const cases[] = {{0.0f, 0},    {45.0f, 31},  {-45.0f, 225},  {360.0f, 0},
                             {-360.0f, 0}, {405.0f, 31}, {-405.0f, 225}, {359.0f, 254},
                             {-359.0f, 2}, {0.5f, 0},    {-0.5f, 0}};
    for (auto const& test : cases) {
        if (!test_check(material_hue_from_degrees(test.degrees) == test.hue,
                           "truncate signed degrees before wrapping to a byte"))
            return;
    }
    constexpr std::array INVALID{std::numeric_limits<float>::quiet_NaN(),
                                 std::numeric_limits<float>::infinity(),
                                 -std::numeric_limits<float>::infinity()};
    for (float const& angle : INVALID) {
        if (!test_check(!material_hue_from_degrees(angle),
                           "reject nonfinite degrees before integer conversion"))
            return;
    }
    for (unsigned byte = 0; byte <= 255; ++byte) {
        auto decoded = material_hue_to_degrees(static_cast<MaterialHue>(byte));
        if (!test_check(std::abs(static_cast<double>(decoded) - byte * 360.0 / 255.0) <
                               0.00004,
                           "decode all hue bytes on the 255-step scale"))
            return;
    }
    test_check(material_hue_from_degrees(material_hue_to_degrees(255)) == 0,
                  "the final byte decodes to a full turn");
}

TEST(MaterialTypesTest, LegacyIdRangesAndConnectivity) {
    for (unsigned word = 0; word < 65536; ++word) {
        auto id = static_cast<MaterialId>(word);
        if (is_real_material(id) != (word < 65000) || is_real_mod(id) != (word < 65520) ||
            is_connectable_material(id) != (word != 65526 && word < 65534) ||
            is_biome_material(id) != (word >= 65527 && word <= 65532) ||
            is_biome_mod(id) != (word == 65533 || word == 65534)) {
            test_check(false, Star::format("classification changed for stored ID {}", word));
            return;
        }
    }
}
