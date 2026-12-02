module;

import std;
import star.algorithm;
import star.dungeon_generator;
import star.format;
import star.game_types;
import star.logging;
import star.rect;
import star.root;
import star.string;
import star.vector;

module star.micro_dungeon;

namespace Star {

MicroDungeonFactory::MicroDungeonFactory(Root& root) : root_(root) {}

std::expected<std::optional<DungeonBuildResult>, StarException>
MicroDungeonFactory::generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
                              std::uint64_t seed, float threatLevel,
                              DungeonGeneratorWorldFacade& facade, bool forcePlacement) {
    if (generating_)
        return std::unexpected(DungeonException("Not reentrant."));
    generating_ = true;
    auto generatingGuard = make_scope_exit([&] { generating_ = false; });
    auto generator =
        DungeonGenerator::create(root_, dungeonName, seed, threatLevel, BIOME_MICRO_DUNGEON_ID);
    if (!generator)
        return std::unexpected(std::move(generator.error()));

    auto generate = [&]() -> std::expected<std::optional<DungeonBuildResult>, StarException> {
        auto picked = generator->pick_anchor();
        if (!picked)
            return std::unexpected(std::move(picked.error()));
        if (!*picked) {
            auto logged =
                root_.logger().debug("No valid anchor piece found for microdungeon at {}, skipping",
                                     position);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return {};
        }

        auto const& anchor = (*picked)->get();
        using WidePosition = Vector<std::int64_t, 2>;
        auto const anchorBase = WidePosition(position) - WidePosition(anchor.anchor_point());
        dungeon::DungeonGeneratorWriter writer(root_, facade, {}, {});
        std::optional<Vec2I> placement;
        if (forcePlacement) {
            if (!std::in_range<int>(anchorBase[0]) || !std::in_range<int>(anchorBase[1]))
                return std::unexpected(
                    DungeonException("Dungeon anchor position is outside the coordinate range"));
            placement.emplace(anchorBase);
        } else {
            static constexpr std::array PLACEMENT_SHIFTS{0, 1, 2, 3, -1, -2, -3};
            Rect<std::int64_t> const wideBounds(bounds);
            auto const anchorLastTile =
                anchorBase + WidePosition(anchor.size()) - WidePosition{1, 1};
            for (int dy : PLACEMENT_SHIFTS) {
                WidePosition const shift{0, dy};
                auto const shifted = anchorBase + shift;
                if (!wideBounds.contains(shifted) || !wideBounds.contains(anchorLastTile + shift))
                    continue;
                Vec2I const pos(shifted);
                bool collision = false;
                for (auto offset : anchor.occupied_offsets()) {
                    auto const occupied = shifted + WidePosition(offset);
                    if (!std::in_range<int>(occupied[0]) || !std::in_range<int>(occupied[1]))
                        return std::unexpected(DungeonException(
                            "Dungeon tile position is outside the coordinate range"));
                    auto dungeonId = facade.get_dungeon_id_at(Vec2I(occupied));
                    if (!dungeonId)
                        return std::unexpected(std::move(dungeonId.error()));
                    if (*dungeonId != NO_DUNGEON_ID) {
                        collision = true;
                        break;
                    }
                }
                if (collision)
                    continue;
                auto canPlace = anchor.can_place(pos, writer);
                if (!canPlace)
                    return std::unexpected(std::move(canPlace.error()));
                if (*canPlace) {
                    placement = pos;
                    break;
                }
            }
        }
        if (!placement)
            return {};
        auto built = generator->build_dungeon(anchor, *placement, writer, forcePlacement);
        if (!built)
            return std::unexpected(std::move(built.error()));
        return std::optional<DungeonBuildResult>(std::move(*built));
    };
    auto result = generate();
    if (!result)
        return std::unexpected(
            DungeonException(Star::format("Error generating microdungeon named '{}'",
                                          generator->definition().name()),
                             ExceptionDiagnostic(result.error())));
    return result;
}

}  // namespace Star
