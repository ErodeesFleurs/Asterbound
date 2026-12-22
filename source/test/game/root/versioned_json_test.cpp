#include "gtest/gtest.h"

import std;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.io_device;
import star.json;
import star.map;
import star.string;
import star.versioning_database;

using namespace Star;

namespace {

TEST(VersionedJson, ValidatesEnvelopeVersions) {
    constexpr auto MAX_VERSION = std::numeric_limits<VersionNumber>::max();
    const Json overflow{std::uint64_t{MAX_VERSION} + 1};
    const Json payload{JsonObject{{"value", 7}}};
    const Json metadata{JsonObject{{"zero", 0}, {"max", MAX_VERSION}}};

    auto legacy = VersionedJson::from_json(JsonObject{{"id", Json()},
                                                      {"__id", "Legacy"},
                                                      {"version", Json()},
                                                      {"__version", 0},
                                                      {"__content", payload},
                                                      {"subVersions", Json()}});
    ASSERT_TRUE(legacy) << legacy.error().what();
    EXPECT_EQ(legacy->identifier, "Legacy");
    EXPECT_EQ(legacy->version, 0u);
    EXPECT_EQ(legacy->content, payload);
    EXPECT_TRUE(legacy->subVersions.empty());

    auto modern = VersionedJson::from_json(JsonObject{{"id", "Modern"},
                                                      {"__id", "Legacy"},
                                                      {"version", static_cast<double>(MAX_VERSION)},
                                                      {"__version", 0},
                                                      {"content", payload},
                                                      {"__content", JsonArray{}},
                                                      {"subVersions", metadata}});
    ASSERT_TRUE(modern) << modern.error().what();
    EXPECT_EQ(modern->to_json(), Json(JsonObject{{"id", "Modern"},
                                                 {"version", MAX_VERSION},
                                                 {"content", payload},
                                                 {"subVersions", metadata}}));

    for (auto const& invalid :
         {overflow, Json(std::ldexp(1.0, 32)), Json(-1), Json(1.5), Json("1")}) {
        SCOPED_TRACE(invalid.repr().value().utf8());
        EXPECT_FALSE(VersionedJson::from_json(
            JsonObject{{"id", "Modern"}, {"version", invalid}, {"content", payload}}));
        // The unused legacy field is still validated when a modern version is present.
        EXPECT_FALSE(VersionedJson::from_json(JsonObject{{"id", "Modern"},
                                                         {"version", 1},
                                                         {"__version", invalid},
                                                         {"content", payload}}));
        EXPECT_FALSE(VersionedJson::from_json(
            JsonObject{{"id", "Modern"},
                       {"version", 1},
                       {"content", payload},
                       {"subVersions", JsonObject{{"invalid", invalid}}}}));
    }
}

TEST(VersionedJson, ReadsBodyAndOptionalTrailer) {
    constexpr auto MAX_VERSION = std::numeric_limits<VersionNumber>::max();
    const Json content{JsonObject{{"value", 7}}};
    const VersionedJson embedded{"Wire",
                                 0,
                                 JsonObject{{"value", 7},
                                            {"subVersions",
                                             JsonObject{{"shared", 0}, {"body", 2}}}},
                                 {}};
    DataStreamBuffer wire;
    ASSERT_TRUE(wire.write(embedded));
    auto const bodySize = wire.size();
    ASSERT_TRUE(wire.write(VersionNumber{1}));
    ASSERT_TRUE(
        wire.write(JsonObject{{"subVersions", JsonObject{{"shared", MAX_VERSION}, {"tail", 0}}}}));

    ASSERT_TRUE(wire.seek(0));
    auto body = wire.read<VersionedJson>();
    ASSERT_TRUE(body) << body.error().what();
    EXPECT_EQ(wire.pos(), bodySize);
    EXPECT_EQ(body->content, content);
    EXPECT_EQ(body->subVersions.size(), 2u);
    EXPECT_EQ(body->subVersions.value("shared"), 0u);
    EXPECT_EQ(body->subVersions.value("body"), 2u);

    ASSERT_TRUE(wire.seek(0));
    auto full = VersionedJson::read_record(wire);
    ASSERT_TRUE(full) << full.error().what();
    EXPECT_EQ(full->to_json(),
              Json(JsonObject{{"id", "Wire"},
                              {"version", 0},
                              {"content", content},
                              {"subVersions",
                               JsonObject{{"shared", MAX_VERSION}, {"body", 2}, {"tail", 0}}}}));
    EXPECT_EQ(wire.at_end(), true);

    ASSERT_TRUE(wire.resize(bodySize));
    ASSERT_TRUE(wire.seek(0));
    auto absent = VersionedJson::read_record(wire);
    ASSERT_TRUE(absent) << absent.error().what();
    EXPECT_EQ(absent->to_json(), body->to_json());

    // Some old files have only part of the optional trailer discriminator.
    ASSERT_TRUE(wire.write(std::uint8_t{1}));
    ASSERT_TRUE(wire.seek(0));
    auto partial = VersionedJson::read_record(wire);
    ASSERT_TRUE(partial) << partial.error().what();
    EXPECT_EQ(partial->to_json(), body->to_json());

    wire.clear();
    const VersionedJson legacyNull{"Wire",
                                   0,
                                   JsonObject{{"value", 7}, {"subVersions", Json()}},
                                   {}};
    ASSERT_TRUE(wire.write(legacyNull));
    ASSERT_TRUE(wire.write(VersionNumber{2}));  // Unknown optional trailer format.
    ASSERT_TRUE(wire.seek(0));
    auto unknown = VersionedJson::read_record(wire);
    ASSERT_TRUE(unknown) << unknown.error().what();
    EXPECT_EQ(unknown->content, content);
    EXPECT_TRUE(unknown->subVersions.empty());

    wire.clear();
    ASSERT_TRUE(full->write_record(wire));
    ASSERT_TRUE(wire.seek(0));
    auto roundTrip = VersionedJson::read_record(wire);
    ASSERT_TRUE(roundTrip) << roundTrip.error().what();
    EXPECT_EQ(roundTrip->to_json(), full->to_json());
    EXPECT_EQ(wire.at_end(), true);
}

TEST(VersionedJson, RejectsInvalidTrailerAndEmbeddedVersions) {
    const Json overflow{std::uint64_t{std::numeric_limits<VersionNumber>::max()} + 1};
    const VersionedJson body{"Wire", 0, JsonObject{}, {}};
    for (auto const& trailer : {JsonObject{}, JsonObject{{"subVersions", Json()}},
                                JsonObject{{"subVersions", JsonArray{}}},
                                JsonObject{{"subVersions", JsonObject{{"invalid", overflow}}}}}) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write(body));
        ASSERT_TRUE(wire.write(VersionNumber{1}));
        ASSERT_TRUE(wire.write(trailer));
        ASSERT_TRUE(wire.seek(0));
        EXPECT_FALSE(VersionedJson::read_record(wire));
    }

    DataStreamBuffer wire;
    const VersionedJson embedded{"Wire",
                                 0,
                                 JsonObject{{"subVersions", JsonObject{{"shared", overflow}}}},
                                 {}};
    ASSERT_TRUE(wire.write(embedded));
    ASSERT_TRUE(wire.write(VersionNumber{1}));
    ASSERT_TRUE(wire.write(JsonObject{{"subVersions", JsonObject{{"shared", 1}}}}));
    ASSERT_TRUE(wire.seek(0));
    EXPECT_FALSE(VersionedJson::read_record(wire));
}

}  // namespace
