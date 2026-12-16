#include "gtest/gtest.h"
import star.json;
import star.material_render_profile;
import star.image_metadata_database;
import star.game_test;
import star.root;

using namespace Star;

namespace {

const GameTestRegistration
    OPTICAL_PRESENT("MaterialOpticalProperties", "ParsesOpticalPropertiesWhenPresent",
                    [](GameTest& fixture) {
                        auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [0.06, 0.05, 0.05],
            "reflectivity": 0.35,
            "specularity": 0.85,
            "chromaticTransmission": true
        }
    })");
                        ASSERT_TRUE(spec) << spec.error().what();

                        auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
                        ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
                        auto profile = parse_material_render_profile(**imageMetadata, *spec);
                        ASSERT_TRUE(profile) << profile.error().what();

                        ASSERT_TRUE(profile->opticalProperties.has_value());
                        EXPECT_FLOAT_EQ(profile->opticalProperties->absorption[0], 0.06f);
                        EXPECT_FLOAT_EQ(profile->opticalProperties->absorption[1], 0.05f);
                        EXPECT_FLOAT_EQ(profile->opticalProperties->absorption[2], 0.05f);
                        EXPECT_FLOAT_EQ(profile->opticalProperties->reflectivity, 0.35f);
                        EXPECT_FLOAT_EQ(profile->opticalProperties->specularity, 0.85f);
                        EXPECT_TRUE(profile->opticalProperties->chromaticTransmission);
                    });

const GameTestRegistration
    OPTICAL_ABSENT("MaterialOpticalProperties", "AbsentWhenNotSpecified", [](GameTest& fixture) {
        auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0]
    })");
        ASSERT_TRUE(spec) << spec.error().what();

        auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
        auto profile = parse_material_render_profile(**imageMetadata, *spec);
        ASSERT_TRUE(profile) << profile.error().what();

        EXPECT_FALSE(profile->opticalProperties.has_value());
    });

const GameTestRegistration
    OPTICAL_DEFAULTS("MaterialOpticalProperties", "UsesDefaultsForOptionalFields",
                     [](GameTest& fixture) {
                         auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [1.0, 1.5, 2.0]
        }
    })");
                         ASSERT_TRUE(spec) << spec.error().what();

                         auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
                         ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
                         auto profile = parse_material_render_profile(**imageMetadata, *spec);
                         ASSERT_TRUE(profile) << profile.error().what();

                         ASSERT_TRUE(profile->opticalProperties.has_value());
                         EXPECT_FLOAT_EQ(profile->opticalProperties->reflectivity, 0.5f);
                         EXPECT_FLOAT_EQ(profile->opticalProperties->specularity, 0.25f);
                         EXPECT_FALSE(profile->opticalProperties->chromaticTransmission);
                     });

const GameTestRegistration OPTICAL_INVALID_ABSORPTION(
    "MaterialOpticalProperties", "RejectsInvalidAbsorption", [](GameTest& fixture) {
        auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [1.0, 2.0]
        }
    })");
        ASSERT_TRUE(spec) << spec.error().what();

        auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
        auto profile = parse_material_render_profile(**imageMetadata, *spec);
        EXPECT_FALSE(profile.has_value());
    });

const GameTestRegistration OPTICAL_NEGATIVE_ABSORPTION(
    "MaterialOpticalProperties", "RejectsNegativeAbsorption", [](GameTest& fixture) {
        auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [0.1, -0.1, 0.1]
        }
    })");
        ASSERT_TRUE(spec) << spec.error().what();
        auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
        EXPECT_FALSE(parse_material_render_profile(**imageMetadata, *spec).has_value());
    });

const GameTestRegistration OPTICAL_NONFINITE_ABSORPTION(
    "MaterialOpticalProperties", "RejectsNonFiniteAbsorption", [](GameTest& fixture) {
        auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [1e100, 0, 0]
        }
    })");
        ASSERT_TRUE(spec) << spec.error().what();
        auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
        EXPECT_FALSE(parse_material_render_profile(**imageMetadata, *spec).has_value());
    });

const GameTestRegistration OPTICAL_REFLECTIVITY_RANGE(
    "MaterialOpticalProperties", "RejectsReflectivityOutsideUnitRange", [](GameTest& fixture) {
        auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [0, 0, 0],
            "reflectivity": 1.25
        }
    })");
        ASSERT_TRUE(spec) << spec.error().what();
        auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
        EXPECT_FALSE(parse_material_render_profile(**imageMetadata, *spec).has_value());
    });

const GameTestRegistration OPTICAL_SPECULARITY_RANGE(
    "MaterialOpticalProperties", "RejectsNonFiniteSpecularity", [](GameTest& fixture) {
        auto spec = Json::parse(R"({
        "representativePiece": "",
        "rules": {},
        "pieces": {},
        "matches": [["main", []]],
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [0, 0, 0],
            "specularity": -1e100
        }
    })");
        ASSERT_TRUE(spec) << spec.error().what();
        auto imageMetadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(imageMetadata) << imageMetadata.error().what();
        EXPECT_FALSE(parse_material_render_profile(**imageMetadata, *spec).has_value());
    });

}  // namespace
