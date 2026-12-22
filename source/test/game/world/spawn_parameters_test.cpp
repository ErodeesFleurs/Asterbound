import std;
import star.format;
import star.json;
import star.map;
import star.spawn_type_database;
import star.string;
import star.test_check;
import star.unicode;

#include "gtest/gtest.h"

using namespace Star;

TEST(SpawnTypeDatabase, AreaMaskLegacyCasePriorityAndUtf8) {
    using Area = SpawnParameters::Area;
    using Region = SpawnParameters::Region;
    using Time = SpawnParameters::Time;
    auto config = [](JsonObject fields) {
        fields.insert_or_assign("region", "ExPoSeD");
        fields.insert_or_assign("time", "NiGhT");
        return Json(std::move(fields));
    };
    auto all = SpawnParameters::create(Json{});
    auto wildcard = SpawnParameters::create(config({{"area", "all"}, {"areas", "ignored"}}));
    auto single = SpawnParameters::create(
        config({{"area", "SuRfAcE"}, {"areas", JsonArray{"liquid", "bad"}}}));
    auto multiple = SpawnParameters::create(
        config({{"area", Json{}}, {"areas", JsonArray{"LiQuId", "CeIlInG", "LIQUID"}}}));
    ASSERT_TRUE(all) << "parse null spawnParameters: " << all.error().what();
    ASSERT_TRUE(wildcard) << "parse scalar all with invalid plural: " << wildcard.error().what();
    ASSERT_TRUE(single) << "honor scalar before plural: " << single.error().what();
    ASSERT_TRUE(multiple) << "defer null scalar to plural: " << multiple.error().what();
    std::array const orderedNames{std::pair{Area::Surface, std::string_view("surface")},
                                  std::pair{Area::Ceiling, std::string_view("ceiling")},
                                  std::pair{Area::Air, std::string_view("air")},
                                  std::pair{Area::Liquid, std::string_view("liquid")},
                                  std::pair{Area::Solid, std::string_view("solid")}};
    test_check(std::ranges::equal(SpawnParameters::AREA_NAMES, orderedNames),
               "debug area name order is unchanged");
    for (auto [area, name] : orderedNames) {
        test_check(all->areas.contains(area) && wildcard->areas.contains(area),
                   Star::format("both wildcard masks contain {}", name));
        test_check(single->areas.contains(area) == (area == Area::Surface),
                   Star::format("scalar priority for {}", name));
        test_check(multiple->areas.contains(area) ==
                       (area == Area::Ceiling || area == Area::Liquid),
                   Star::format("plural membership for {}", name));
    }
    test_check(all->region == Region::All && all->time == Time::All &&
                   single->region == Region::Exposed && single->time == Time::Night,
               "null wildcards and case-folded region/time values");
    auto otherRegion = SpawnParameters::create(
        JsonObject{{"area", "surface"}, {"region", "enclosed"}, {"time", "all"}});
    auto otherTime = SpawnParameters::create(
        JsonObject{{"area", "surface"}, {"region", "all"}, {"time", "day"}});
    ASSERT_TRUE(otherRegion) << "parse conflicting region: " << otherRegion.error().what();
    ASSERT_TRUE(otherTime) << "parse conflicting time: " << otherTime.error().what();
    test_check(all->compatible(*single) && single->compatible(*all) &&
                   single->compatible(*wildcard) && !single->compatible(*multiple) &&
                   !single->compatible(*otherRegion) && !single->compatible(*otherTime),
               "compatible requires shared area and matching or wildcard region and time");
    for (JsonObject fields :
         {JsonObject{}, JsonObject{{"areas", JsonArray{}}}, JsonObject{{"areas", Json{}}}}) {
        auto empty = SpawnParameters::create(config(std::move(fields)));
        if (test_check(bool(empty), empty ? "parse omitted, empty, or null areas"
                                          : Star::format("parse omitted, empty, or null areas: {}",
                                                         empty.error().what())))
            test_check(empty->areas.empty() && !empty->compatible(*all) &&
                           !all->compatible(*empty),
                       "non-null parameters with no selected areas do not match even a "
                       "wildcard");
    }
    for (JsonObject fields :
         {JsonObject{{"area", "ALL"}}, JsonObject{{"areas", JsonArray{"all"}}},
          JsonObject{{"area", "日本語"}}}) {
        auto unknown = SpawnParameters::create(config(std::move(fields)));
        test_check(!unknown && unknown.error().is<MapException>(),
                   "uppercase/plural all and valid non-ASCII names are lookup misses");
    }
    String const invalid(std::string_view("sUrFaCe\xff", 8));
    auto malformed =
        SpawnParameters::create(config({{"area", invalid}, {"areas", JsonArray{"surface"}}}));
    test_check(!malformed && malformed.error().is<UnicodeException>(),
               "invalid UTF-8 in the priority field does not fall back to plural");
}
