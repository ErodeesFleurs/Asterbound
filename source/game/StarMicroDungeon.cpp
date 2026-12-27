module;

import std;
import star.algorithm;
import star.dungeon_generator;
import star.dungeon_placement;
import star.world_generation;
import star.world_geometry;
import star.world_server;
import star.format;
import star.game_types;
import star.generation_profile;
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
    return generate_(bounds, dungeonName, position, seed, threatLevel, facade, forcePlacement, {}, {});
}

std::expected<std::optional<DungeonBuildResult>, StarException>
MicroDungeonFactory::generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
                              std::uint64_t seed, float threatLevel, WorldServer& world,
                              dungeon::PrepareFootprint const& prepare) {
    DungeonGeneratorWorld facade(world, false, DungeonGeneratorWorld::Actors::Immediate, prepare);
    return generate_(bounds, dungeonName, position, seed, threatLevel, facade, false,
                     std::cref(world), prepare);
}

std::expected<std::optional<DungeonBuildResult>, StarException> MicroDungeonFactory::generate_(
    RectI const& bounds, String const& dungeonName, Vec2I const& position, std::uint64_t seed,
    float threatLevel, DungeonGeneratorWorldFacade& facade, bool forcePlacement,
    std::optional<std::reference_wrapper<WorldServer const>> placementWorld,
    dungeon::PrepareFootprint const& prepare) {
    if (generating_)
        return std::unexpected(DungeonException("Not reentrant."));
    generating_ = true;
    auto generatingGuard = make_scope_exit([&] { generating_ = false; });
    auto generator =
        DungeonGenerator::create(root_, dungeonName, seed, threatLevel, BIOME_MICRO_DUNGEON_ID);
    if (!generator)
        return std::unexpected(std::move(generator.error()));

    auto generate = [&]() -> std::expected<std::optional<DungeonBuildResult>, StarException> {
        generation::DetailScope profile(generation::Detail::Anchor);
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
        std::optional<dungeon::PlacementScope> scope;
        if (prepare)
            scope.emplace(bounds, facade.get_world_geometry().size(), prepare);
        std::optional<Vec2I> placement;
        if (forcePlacement) {
            if (!std::in_range<int>(anchorBase[0]) || !std::in_range<int>(anchorBase[1]))
                return std::unexpected(
                    DungeonException("Dungeon anchor position is outside the coordinate range"));
            placement.emplace(anchorBase);
        } else {
            static constexpr std::array PLACEMENT_SHIFTS{0, 1, 2, 3, -1, -2, -3};
            Rect<std::int64_t> const wideBounds(bounds);
            auto const anchorLastTile = anchorBase + WidePosition(anchor.size()) - WidePosition{1, 1};
            auto lane = [](int dy) { return 1u << (dy + 3); };
            std::uint32_t candidates = 0;
            // Loading a neighbor can change previously absent tiles. Complete all
            // preparation before constructing or sampling the read-only bitmap.
            for (int dy : PLACEMENT_SHIFTS) {
                WidePosition const shift{0, dy};
                auto const shifted = anchorBase + shift;
                if (!wideBounds.contains(shifted) || !wideBounds.contains(anchorLastTile + shift))
                    continue;
                if (scope) {
                    auto footprint = anchor.worldgen_footprint(Vec2I(shifted), *scope, RectI::null());
                    if (!footprint)
                        continue;
                    auto ready = prepare(*footprint);
                    if (!ready)
                        return std::unexpected(std::move(ready.error()));
                    if (!*ready)
                        continue;
                }
                candidates |= lane(dy);
            }
            if (!candidates)
                return {};
            auto search = [&](auto& reader) -> std::expected<void, StarException> {
                if constexpr (std::same_as<decltype(reader), DungeonPlacementMap&>) {
                    auto const before = candidates;
                    auto const first = anchorBase - WidePosition{0, 3};
                    if (std::in_range<int>(first[1]))
                        candidates = anchor.filter_shifts(Vec2I(first), candidates, reader);
                    if (generation::gDetails) {
                        generation::gDetails->inBounds += std::popcount(before);
                        generation::gDetails->filtered += std::popcount(before ^ candidates);
                    }
                }
                for (int dy : PLACEMENT_SHIFTS) {
                    if (!(candidates & lane(dy)))
                        continue;
                    auto const shifted = anchorBase + WidePosition{0, dy};
                    Vec2I const pos(shifted);
                    bool collision = false;
                    // Overdrawable brushes still modify the world even when the
                    // part overrides terrain requirements and skips can_place.
                    for (auto offset : scope ? anchor.modified_offsets() : anchor.occupied_offsets()) {
                        auto const occupied = shifted + WidePosition(offset);
                        if (!std::in_range<int>(occupied[0]) || !std::in_range<int>(occupied[1]))
                            return std::unexpected(DungeonException(
                                "Dungeon tile position is outside the coordinate range"));
                        auto blocked = reader.other_dungeon_present(Vec2I(occupied));
                        if (!blocked)
                            return std::unexpected(std::move(blocked.error()));
                        if (*blocked) {
                            collision = true;
                            break;
                        }
                    }
                    if (collision)
                        continue;
                    if constexpr (std::same_as<decltype(reader), DungeonPlacementMap&>) {
                        if (generation::gDetails)
                            ++generation::gDetails->validated;
                    }
                    auto canPlace = anchor.can_place(pos, reader);
                    if (!canPlace)
                        return std::unexpected(std::move(canPlace.error()));
                    if (*canPlace) {
                        placement = pos;
                        break;
                    }
                }
                return {};
            };
            // Only the server's pure probes can share a view. Arbitrary facades
            // may mutate on reads. End the view before any part can write.
            if (placementWorld) {
                DungeonPlacementMap map(placementWorld->get());
                if (auto result = search(map); !result)
                    return std::unexpected(std::move(result.error()));
            } else if (auto result = search(writer); !result) {
                return std::unexpected(std::move(result.error()));
            }
        }
        if (!placement)
            return {};
        auto built = generator->build_dungeon(anchor, *placement, writer, forcePlacement, scope);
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
