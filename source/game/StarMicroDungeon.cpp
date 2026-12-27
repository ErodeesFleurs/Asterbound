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

namespace {
using generation::MicroOutcome;
using WidePosition = Vector<std::int64_t, 2>;
using SiteCheck = dungeon::Part::SiteCheck;
using PreparedLayout = std::optional<std::reference_wrapper<MicroDungeonFactory::Layout const>>;

// The common plan is relative to the requested site and can read only the
// completed owner. For a particular anchor all surviving footprints have
// been admitted, so a missing border tile can now be sampled on demand.
std::expected<std::uint32_t, StarException>
search_sites(MicroDungeonFactory::SiteSearch const& sites, std::span<SiteCheck const> checks,
             WidePosition first, std::uint32_t lanes, bool ownerOnly, MicroOutcome& outcome,
             PreparedLayout layout = {}) {
    for (auto const& check : checks) {
        auto const base = first + WidePosition(check.offset);
        auto active = lanes;
        if (layout) {
            active &= layout->get().owner_lanes(check.offset);
        } else if (ownerOnly) {
            if (base.x() < sites.owner.x_min() || base.x() >= sites.owner.x_max())
                continue;
            auto below = [&](int y) {
                return (1u << std::clamp<std::int64_t>(y - base.y(), 0, 7)) - 1;
            };
            active &= below(sites.owner.y_max()) & ~below(sites.owner.y_min());
        }
        if (!active)
            continue;
        DungeonPlacementMap::Rows rows;
        if (ownerOnly) {
            rows = sites.index.rows(Vec2I(base), active);
        } else {
            auto sampled = sites.index.rows(Vec2I(base), active, sites.probe);
            if (!sampled)
                return std::unexpected(std::move(sampled.error()));
            rows = *sampled;
        }
        lanes &= ~(active & rows.dungeon);
        if (!lanes) {
            outcome = MicroOutcome::Conflict;
            break;
        }
        using enum SiteCheck::Kind;
        if (check.kind == Clear)
            continue;
        auto const solid = check.kind == FrontAir || check.kind == FrontSolid
                               ? rows.foreground
                               : rows.background;
        bool support = check.kind == FrontSolid || check.kind == BackSolid;
        lanes &= ~active | (support ? solid : ~solid);
        if (!lanes) {
            outcome = support ? MicroOutcome::Support : MicroOutcome::Space;
            break;
        }
    }
    return lanes;
}
}  // namespace

MicroDungeonFactory::MicroDungeonFactory(Root& root) : root_(root) {}

std::expected<std::optional<DungeonBuildResult>, StarException>
MicroDungeonFactory::generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
                              std::uint64_t seed, float threatLevel,
                              DungeonGeneratorWorldFacade& facade, bool forcePlacement) {
    return generate_(bounds, dungeonName, position, seed, threatLevel, facade, forcePlacement, {}, {}, {});
}

std::expected<std::optional<DungeonBuildResult>, StarException>
MicroDungeonFactory::generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
                              std::uint64_t seed, float threatLevel, WorldServer& world,
                              dungeon::PrepareFootprint const& prepare) {
    DungeonGeneratorWorld facade(world, false, DungeonGeneratorWorld::Actors::Immediate, prepare);
    return generate_(bounds, dungeonName, position, seed, threatLevel, facade, false,
                     std::cref(world), prepare, {});
}

std::expected<std::optional<DungeonBuildResult>, StarException>
MicroDungeonFactory::generate(RectI const& bounds, String const& dungeonName, Vec2I const& position,
                              std::uint64_t seed, float threatLevel, WorldServer& world,
                              SiteSearch const& sites) {
    DungeonGeneratorWorld facade(world, false, DungeonGeneratorWorld::Actors::Immediate, sites.prepare);
    return generate_(bounds, dungeonName, position, seed, threatLevel, facade, false,
                     std::cref(world), sites.prepare, std::cref(sites));
}

std::expected<std::optional<DungeonBuildResult>, StarException> MicroDungeonFactory::generate_(
    RectI const& bounds, String const& dungeonName, Vec2I const& position, std::uint64_t seed,
    float threatLevel, DungeonGeneratorWorldFacade& facade, bool forcePlacement,
    std::optional<std::reference_wrapper<WorldServer const>> placementWorld,
    dungeon::PrepareFootprint const& prepare, Sites sites) {
    if (generating_)
        return std::unexpected(DungeonException("Not reentrant."));
    generating_ = true;
    auto generatingGuard = make_scope_exit([&] { generating_ = false; });
    auto const started =
        generation::gDetails ? generation::Clock::now() : generation::Clock::time_point{};
    auto outcome = MicroOutcome::NoAnchor;
    auto generator =
        DungeonGenerator::create(root_, dungeonName, seed, threatLevel, BIOME_MICRO_DUNGEON_ID);
    if (!generator)
        return std::unexpected(std::move(generator.error()));

    auto generate = [&]() -> std::expected<std::optional<DungeonBuildResult>, StarException> {
        generation::DetailScope profile(generation::Detail::Anchor);
        static constexpr std::array PLACEMENT_SHIFTS{0, 1, 2, 3, -1, -2, -3};
        auto lane = [](int dy) { return 1u << (dy + 3); };
        std::uint32_t suitable = 0x7f;
        PreparedLayout layout;
        if (sites) {
            auto const& hint = sites->get().layout;
            if (hint && prepare && hint->get().matches(bounds, facade.get_world_geometry().size(),
                                                       position, sites->get().owner))
                layout = hint;
            auto common = search_sites(sites->get(), generator->common_site_checks(),
                                       WidePosition(position) - WidePosition{0, 3}, suitable, true,
                                       outcome, layout);
            if (!common)
                return std::unexpected(std::move(common.error()));
            if (generation::gDetails)
                generation::gDetails->commonRejected += std::popcount(suitable ^ *common);
            if (!*common)
                return {};
            suitable = *common;
        }
        auto picked = generator->pick_anchor();
        if (!picked)
            return std::unexpected(std::move(picked.error()));
        if (!*picked) {
            if (auto logged =
                    root_.logger()
                        .debug("No valid anchor piece found for microdungeon at {}, skipping",
                               position);
                !logged)
                return std::unexpected(std::move(logged.error()));
            return {};
        }

        auto const& anchor = (*picked)->get();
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
            Rect<std::int64_t> const wideBounds(bounds);
            auto const anchorLastTile = anchorBase + WidePosition(anchor.size()) - WidePosition{1, 1};
            std::uint32_t candidates = 0;
            std::array<RectI, PLACEMENT_SHIFTS.size()> footprints;
            outcome = MicroOutcome::Bounds;
            if (layout)
                suitable = layout->get().footprints(anchor, suitable, footprints);
            // Loading can run entity callbacks. Admit every footprint before
            // sampling the border. Arbitrary public callbacks keep their order.
            for (int dy : PLACEMENT_SHIFTS) {
                if (!(suitable & lane(dy)))
                    continue;
                auto& footprint = footprints[dy + 3];
                if (!layout) {
                    WidePosition const shift{0, dy};
                    auto const shifted = anchorBase + shift;
                    if (!wideBounds.contains(shifted) || !wideBounds.contains(anchorLastTile + shift))
                        continue;
                    if (scope) {
                        auto region = anchor.worldgen_footprint(Vec2I(shifted), *scope);
                        if (!region)
                            continue;
                        footprint = *region;
                    }
                }
                if (scope) {
                    auto ready = sites ? sites->get().admit(footprint) : prepare(footprint);
                    if (!ready)
                        return std::unexpected(std::move(ready.error()));
                    if (!*ready) {
                        outcome = MicroOutcome::Sealed;
                        continue;
                    }
                }
                candidates |= lane(dy);
            }
            if (!candidates)
                return {};
            if (sites) {
                auto viable = search_sites(sites->get(), anchor.site_checks(),
                                           anchorBase - WidePosition{0, 3}, candidates, false,
                                           outcome);
                if (!viable)
                    return std::unexpected(std::move(viable.error()));
                if (generation::gDetails) {
                    generation::gDetails->siteLanes += std::popcount(candidates);
                    generation::gDetails->siteRejected += std::popcount(candidates ^ *viable);
                    generation::gDetails->siteSurvivors += std::popcount(*viable);
                }
                candidates = *viable;
                // Identical horizontal extents: coalesce only touching vertical
                // intervals. Never fill gaps, expand into sealed sectors or
                // discard a viable shift because a different shift was vetoed.
                for (auto remaining = candidates; remaining;) {
                    auto region = footprints[std::countr_zero(remaining)];
                    auto group = remaining & -remaining;
                    remaining &= remaining - 1;
                    while (remaining) {
                        auto const& next = footprints[std::countr_zero(remaining)];
                        if (next.y_min() > region.y_max())
                            break;
                        region = region.combined(next);
                        group |= remaining & -remaining;
                        remaining &= remaining - 1;
                    }
                    if (generation::gDetails)
                        ++generation::gDetails->siteRegions;
                    auto ready = prepare(region);
                    if (!ready)
                        return std::unexpected(std::move(ready.error()));
                    if (!*ready) {
                        outcome = MicroOutcome::Sealed;
                        candidates &= ~group;
                    }
                }
                if (!candidates)
                    return {};
            }
            outcome = MicroOutcome::Bitmap;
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
                    if (collision) {
                        outcome = MicroOutcome::Collision;
                        continue;
                    }
                    outcome = MicroOutcome::Rules;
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
            if (sites) {
                if (auto result = search(sites->get().index); !result)
                    return std::unexpected(std::move(result.error()));
            } else if (placementWorld) {
                DungeonPlacementMap map(placementWorld->get());
                if (auto result = search(map); !result)
                    return std::unexpected(std::move(result.error()));
            } else if (auto result = search(writer); !result) {
                return std::unexpected(std::move(result.error()));
            }
        }
        if (!placement)
            return {};
        if (sites)
            sites->get().index.invalidate();
        outcome = MicroOutcome::Placed;
        auto built = generator->build_dungeon(anchor, *placement, writer, forcePlacement, scope);
        if (!built)
            return std::unexpected(std::move(built.error()));
        return std::optional<DungeonBuildResult>(std::move(*built));
    };
    auto result = generate();
    if (!result)
        return std::unexpected(
            DungeonException(Star::format("Error generating microdungeon named '{}'", dungeonName),
                             ExceptionDiagnostic(result.error())));
    if (generation::gDetails && sites) {
        auto& trial = generation::gDetails->outcomes[std::size_t(outcome)];
        ++trial.count;
        trial.elapsed += generation::Clock::now() - started;
    }
    return result;
}

}  // namespace Star
