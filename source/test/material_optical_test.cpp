#include "gtest/gtest.h"
import star.json;
import star.material_render_profile;
import star.image_metadata_database;
import gtest;

using namespace Star;

TEST(MaterialOpticalProperties, ParsesOpticalPropertiesWhenPresent) {
    Json spec = Json::parse(R"({
        "renderTemplate": "/tiles/classicmaterialtemplate.config",
        "representativePiece": "test.png:default",
        "lightTransparent": true,
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [0.06, 0.05, 0.05],
            "reflectivity": 0.35,
            "specularity": 0.85,
            "chromaticTransmission": true
        }
    })");

    ImageMetadataDatabase imageMetadata;
    auto profile = parse_material_render_profile(imageMetadata, spec.value());
    ASSERT_TRUE(profile.has_value());

    ASSERT_TRUE(profile->opticalProperties.has_value());
    EXPECT_FLOAT_EQ(profile->opticalProperties->absorption[0], 0.06f);
    EXPECT_FLOAT_EQ(profile->opticalProperties->absorption[1], 0.05f);
    EXPECT_FLOAT_EQ(profile->opticalProperties->absorption[2], 0.05f);
    EXPECT_FLOAT_EQ(profile->opticalProperties->reflectivity, 0.35f);
    EXPECT_FLOAT_EQ(profile->opticalProperties->specularity, 0.85f);
    EXPECT_TRUE(profile->opticalProperties->chromaticTransmission);
}

TEST(MaterialOpticalProperties, AbsentWhenNotSpecified) {
    Json spec = Json::parse(R"({
        "renderTemplate": "/tiles/classicmaterialtemplate.config",
        "representativePiece": "test.png:default",
        "radiantLight": [0, 0, 0]
    })");

    ImageMetadataDatabase imageMetadata;
    auto profile = parse_material_render_profile(imageMetadata, spec.value());
    ASSERT_TRUE(profile.has_value());

    EXPECT_FALSE(profile->opticalProperties.has_value());
}

TEST(MaterialOpticalProperties, UsesDefaultsForOptionalFields) {
    Json spec = Json::parse(R"({
        "renderTemplate": "/tiles/classicmaterialtemplate.config",
        "representativePiece": "test.png:default",
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [1.0, 1.5, 2.0]
        }
    })");

    ImageMetadataDatabase imageMetadata;
    auto profile = parse_material_render_profile(imageMetadata, spec.value());
    ASSERT_TRUE(profile.has_value());

    ASSERT_TRUE(profile->opticalProperties.has_value());
    EXPECT_FLOAT_EQ(profile->opticalProperties->reflectivity, 0.5f);
    EXPECT_FLOAT_EQ(profile->opticalProperties->specularity, 0.25f);
    EXPECT_FALSE(profile->opticalProperties->chromaticTransmission);
}

TEST(MaterialOpticalProperties, RejectsInvalidAbsorption) {
    Json spec = Json::parse(R"({
        "renderTemplate": "/tiles/classicmaterialtemplate.config",
        "representativePiece": "test.png:default",
        "radiantLight": [0, 0, 0],
        "opticalProperties": {
            "absorption": [1.0, 2.0]
        }
    })");

    ImageMetadataDatabase imageMetadata;
    auto profile = parse_material_render_profile(imageMetadata, spec.value());
    EXPECT_FALSE(profile.has_value());
}
