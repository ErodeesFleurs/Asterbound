module;

import std;
import star.dungeon_generator;
import star.dungeon_placement;
import star.format;
import star.rect;
import star.string;
import star.vector;

namespace Star {
class Root;
class WorldServer;
}  // namespace Star

export module star.micro_dungeon;

export namespace Star {

class MicroDungeonFactory {
    Root& root_;
public:
    explicit MicroDungeonFactory(Root& root);

    using Layout = dungeon::Part::AnchorLayout;
    [[nodiscard]] static Layout prepare_layout(RectI const& bounds, Vec2U worldSize,
                                               Vec2I position) {
        return Layout(bounds, worldSize, position);
    }

    // A successful empty optional means no placement; errors retain the dungeon
    // generation context and never become a skipped placement.
    [[nodiscard]] std::expected<std::optional<DungeonBuildResult>, StarException>
    generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
             std::uint64_t seed, float threatLevel, DungeonGeneratorWorldFacade& facade,
             bool forcePlacement = false);
    // Only the generation owner can separate loading from materializing borders.
    struct SiteSearch {
        RectI owner;
        DungeonPlacementMap& index;
        dungeon::PrepareFootprint const& prepare;
        dungeon::PrepareFootprint admit;
        std::function<std::expected<void, StarException>(Vec2I)> probe;
        std::optional<std::reference_wrapper<Layout const>> layout{};
    };
    [[nodiscard]] std::expected<std::optional<DungeonBuildResult>, StarException>
    generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
             std::uint64_t seed, float threatLevel, WorldServer& world, SiteSearch const& sites);
    // With prepare, bounds and each requested footprint are unwrapped [min,max).
    // False vetoes only this shift/connector; an error aborts before drawing.
    [[nodiscard]] std::expected<std::optional<DungeonBuildResult>, StarException>
    generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
             std::uint64_t seed, float threatLevel, WorldServer& world,
             dungeon::PrepareFootprint const& prepare = {});
private:
    using Sites = std::optional<std::reference_wrapper<SiteSearch const>>;
    [[nodiscard]] std::expected<std::optional<DungeonBuildResult>, StarException>
    generate_(RectI const& bounds, String const& dungeonName, Vec2I const& position,
              std::uint64_t seed, float threatLevel, DungeonGeneratorWorldFacade& facade,
              bool forcePlacement,
              std::optional<std::reference_wrapper<WorldServer const>> placementWorld,
              dungeon::PrepareFootprint const& prepare, Sites sites);
    bool generating_ = false;
};

}  // namespace Star
