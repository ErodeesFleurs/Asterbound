#include "gtest/gtest.h"
import std;
import star.game_test;
import star.image_metadata_database;
import star.json;
import star.material_render_profile;
import star.root;
import star.string;

using namespace Star;

namespace {

// A malformed fixture or missing database must never count as a rejected profile.
void check_profile(GameTest& fixture, String const& properties, auto verify) {
    SCOPED_TRACE(properties.utf8());
    JsonObject spec{{"representativePiece", ""},
                    {"rules", JsonObject{}},
                    {"pieces", JsonObject{}},
                    {"matches", JsonArray{JsonArray{"main", JsonArray{}}}},
                    {"radiantLight", JsonArray{0, 0, 0}}};
    if (!properties.empty()) {
        auto parsed = Json::parse(properties);
        ASSERT_TRUE(parsed) << parsed.error().what();
        spec["opticalProperties"] = std::move(*parsed);
    }
    auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
    ASSERT_TRUE(metadata) << metadata.error().what();
    verify(parse_material_render_profile(**metadata, Json(std::move(spec))));
}

const GameTestRegistration
    OPTICAL_PRESENT("MaterialOpticalProperties", "ParsesOpticalPropertiesWhenPresent",
                    [](GameTest& fixture) {
                        check_profile(fixture, R"({
            "absorption": [0.06, 0.05, 0.05],
            "reflectivity": 0.35,
            "specularity": 0.85,
            "chromaticTransmission": true
        })",
                                      [](auto const& profile) {
                                          ASSERT_TRUE(profile) << profile.error().what();
                                          ASSERT_TRUE(profile->opticalProperties.has_value());
                                          auto const& optics = *profile->opticalProperties;
                                          EXPECT_FLOAT_EQ(optics.absorption[0], 0.06f);
                                          EXPECT_FLOAT_EQ(optics.absorption[1], 0.05f);
                                          EXPECT_FLOAT_EQ(optics.absorption[2], 0.05f);
                                          EXPECT_FLOAT_EQ(optics.reflectivity, 0.35f);
                                          EXPECT_FLOAT_EQ(optics.specularity, 0.85f);
                                          EXPECT_TRUE(optics.chromaticTransmission);
                                      });
                    });

const GameTestRegistration
    OPTICAL_DEFAULTS("MaterialOpticalProperties",
                     "DistinguishesAbsentOpticsFromOptionalFieldDefaults", [](GameTest& fixture) {
                         check_profile(fixture, {}, [](auto const& profile) {
                             ASSERT_TRUE(profile) << profile.error().what();
                             EXPECT_FALSE(profile->opticalProperties.has_value());
                         });
                         check_profile(fixture, R"({"absorption":[1.0,1.5,2.0]})",
                                       [](auto const& profile) {
                                           ASSERT_TRUE(profile) << profile.error().what();
                                           ASSERT_TRUE(profile->opticalProperties.has_value());
                                           auto const& optics = *profile->opticalProperties;
                                           EXPECT_FLOAT_EQ(optics.reflectivity, 0.5f);
                                           EXPECT_FLOAT_EQ(optics.specularity, 0.25f);
                                           EXPECT_FALSE(optics.chromaticTransmission);
                                       });
                     });

const GameTestRegistration OPTICAL_INVALID(
    "MaterialOpticalProperties", "RejectsMalformedAndOutOfRangeFields", [](GameTest& fixture) {
        check_profile(fixture, R"({"absorption":[1.0,2.0]})", [](auto const& profile) {
            ASSERT_FALSE(profile);
            EXPECT_TRUE(profile.error().template is<JsonException>());
        });
        for (std::string_view properties : {
                 R"({"absorption":[0.1,-0.1,0.1]})",
                 R"({"absorption":[1e100,0,0]})",
                 R"({"absorption":[0,0,0],"reflectivity":1.25})",
                 R"({"absorption":[0,0,0],"specularity":-1e100})",
             }) {
            check_profile(fixture, String(properties), [](auto const& profile) {
                ASSERT_FALSE(profile);
                EXPECT_TRUE(profile.error().template is<MaterialRenderProfileException>());
            });
        }
    });

}  // namespace
