import std;
import star.format;
import star.game_types;
import star.json;
import star.material_types;
import star.string;
import star.test_check;
import star.world_structure;

#include "gtest/gtest.h"

using namespace Star;

namespace {

Json structure_store(Json background, Json foreground) {
    return JsonObject{{"region", JsonArray{0, 0, 2, 1}},
                      {"anchorPosition", JsonArray{0, 0}},
                      {"config", JsonObject{}},
                      {"backgroundOverlays", JsonArray{}},
                      {"foregroundOverlays", JsonArray{}},
                      {"backgroundBlocks", JsonArray{std::move(background)}},
                      {"foregroundBlocks", JsonArray{std::move(foreground)}},
                      {"objects", JsonArray{}},
                      {"flaggedBlocks", JsonObject{}}};
}

TEST(WorldStructureMaterialInput, StoredFieldsCheckWidthAndPreserveLayout) {
    Json legacy = JsonObject{{"position", JsonArray{0, 0}},
                             {"materialId", STRUCTURE_MATERIAL_ID},
                             {"residual", false}};
    Json explicitDefaults = JsonObject{{"position", JsonArray{0, 0}},
                                       {"materialId", STRUCTURE_MATERIAL_ID},
                                       {"residual", false},
                                       {"materialColor", 0},
                                       {"materialHue", 0},
                                       {"modId", NO_MOD_ID}};
    Json extended = JsonObject{{"position", JsonArray{1, 0}},
                               {"materialId", 65499},
                               {"residual", true},
                               {"materialColor", 255},
                               {"materialHue", 255.0},
                               {"modId", BIOME_MOD_ID}};
    auto restored = WorldStructure::create(structure_store(legacy, extended));
    ASSERT_TRUE(restored) << "read a legacy save: " << restored.error().what();
    auto stored = restored->store();
    test_check(stored && *stored == structure_store(explicitDefaults, extended),
          "legacy defaults, forward ID and byte extrema round-trip");

    for (std::string_view field : {"materialId", "modId", "materialColor", "materialHue"}) {
        int overflow = field.ends_with("Id") ? 65536 : 256;
        for (Json const& value :
             std::array<Json, 5>{-1, overflow, 0.5, std::int64_t{1} << 32, "0"}) {
            auto invalid = extended.set(field, value);
            if (!test_check(invalid.has_value(), "prepare invalid stored field"))
                return;
            test_check(!WorldStructure::create(structure_store(legacy, *invalid)),
                  Star::format("reject invalid stored {}", field));
        }
        auto nullable = explicitDefaults.set(field, Json());
        if (!test_check(nullable.has_value(), "prepare explicit null"))
            return;
        auto parsed = WorldStructure::create(structure_store(*nullable, extended));
        if (field == "materialId") {
            test_check(!parsed && parsed.error().is<JsonException>(),
                  "required material ID rejects explicit null");
        } else if (test_check(parsed.has_value(), "optional fields accept explicit null")) {
            auto canonical = parsed->store();
            test_check(canonical && *canonical == structure_store(explicitDefaults, extended),
                  "null uses the legacy default");
        }
    }
    Json missing = JsonObject{{"position", JsonArray{0, 0}}, {"residual", false}};
    auto noId = WorldStructure::create(structure_store(missing, extended));
    test_check(!noId && noId.error().is<JsonException>(),
          "required material ID rejects missing field");
}

}  // namespace
