module;
import std;
import star.format;
import star.optional;
import star.list;
import star.set;
import star.hash;
import star.rect;
import star.map;
import star.ordered_set;
import star.random;
import star.block_allocator;
import star.vector;
import star.algorithm;
namespace Star {

struct CellularLiquidCollisionCell {};

template <typename T>
concept liquid_id_type = std::copyable<T> && std::equality_comparable<T> && hashable<T> &&
                         hash_invocable<ValueHash<T> const&, T const&>;

template <liquid_id_type LiquidId>
struct CellularLiquidFlowCell {
    std::optional<LiquidId> liquid;
    float level;
    float pressure;
};

template <liquid_id_type LiquidId>
struct CellularLiquidSourceCell {
    LiquidId liquid;
    float pressure;
};

template <liquid_id_type LiquidId>
using CellularLiquidCell =
    std::variant<CellularLiquidCollisionCell, CellularLiquidFlowCell<LiquidId>,
                 CellularLiquidSourceCell<LiquidId>>;

template <liquid_id_type LiquidId>
struct CellularLiquidWorld {
    virtual ~CellularLiquidWorld();

    virtual Vec2I unique_location(Vec2I const& location) const;

    [[nodiscard]] virtual std::expected<CellularLiquidCell<LiquidId>, StarException>
    cell(Vec2I const& location) const = 0;

    // Should return an amount between 0.0 and 1.0 as a percentage of liquid
    // drain at this position
    [[nodiscard]] virtual std::expected<float, StarException>
    drain_level(Vec2I const& location) const;

    // Only updates locations for which cell() returned a flow cell.
    [[nodiscard]] virtual std::expected<void, StarException>
    set_flow(Vec2I const& location, CellularLiquidFlowCell<LiquidId> const& flow) = 0;

    // Called once for every active liquid <-> liquid interaction of different
    // liquid types each update.  Will be called AFTER pushing all the flow
    // values back out so modifications to liquids are sensible.
    [[nodiscard]] virtual std::expected<void, StarException>
    liquid_interaction(Vec2I const& a, LiquidId aLiquid, Vec2I const& b, LiquidId bLiquid);
    // Called once for every liquid collision each update.  Also called after
    // pushing all the flow values out, so changes to liquids can sensibly be
    // performed here.
    [[nodiscard]] virtual std::expected<void, StarException>
    liquid_collision(Vec2I const& pos, LiquidId liquid, Vec2I const& collisionPos);
};

struct LiquidCellEngineParameters {
    float lateralMoveFactor;
    float spreadOverfillUpFactor;
    float spreadOverfillLateralFactor;
    float spreadOverfillDownFactor;
    float pressureEqualizeFactor;
    float pressureMoveFactor;
    float maximumPressureLevelImbalance;
    float minimumLivenPressureChange;
    float minimumLivenLevelChange;
    float minimumLiquidLevel;
    float interactTransformationLevel;
};

template <liquid_id_type LiquidId>
class LiquidCellEngine {
public:
    LiquidCellEngine(std::uint64_t randomSeed, LiquidCellEngineParameters parameters,
                     std::shared_ptr<CellularLiquidWorld<LiquidId>> cellWorld);

    unsigned liquid_tick_delta(LiquidId const& liquid) const;
    void set_liquid_tick_delta(LiquidId const& liquid, unsigned tickDelta);

    void set_processing_limit(std::optional<unsigned> processingLimit);

    void set_no_processing_limit_regions(List<RectI> noProcessingLimitRegions);

    void visit_location(Vec2I const& location);
    void visit_region(RectI const& region);

    [[nodiscard]] std::expected<void, StarException> update();

    std::size_t active_cells() const;
    std::size_t active_cells(LiquidId const& liquid) const;
    bool is_active(Vec2I const& pos) const;
private:
    enum class Adjacency : std::uint8_t { Left, Right, Bottom, Top };

    // Indexed by Adjacency; interaction and activation each keep their own visit order.
    static constexpr std::array<Vec2I, 4> OFFSETS{Vec2I{-1, 0}, Vec2I{1, 0}, Vec2I{0, -1},
                                                  Vec2I{0, 1}};

    struct WorkingCellState {
        Vec2I position;
        std::optional<LiquidId> liquid;
        bool sourceCell;
        float level;
        float pressure;
    };

    // Neighbors only borrow physical state, not another cell's adjacency cache.
    // Keep that state complete before instantiating its reference wrappers: a
    // self-referential WorkingCell would recursively instantiate its own wrapper
    // when the active-cell list queries the wrapper's construction traits.
    struct WorkingCell : WorkingCellState {
        std::array<std::optional<std::reference_wrapper<WorkingCellState>>, OFFSETS.size()>
            neighbors{};
        std::uint8_t resolved = 0;  // A resolved empty slot is a collision.
    };

    // The cache has phase lifetime: no individual node is reclaimed while its
    // neighbors borrow it. A monotonic resource avoids searching the block
    // allocator's free lists once per node when the entire phase is discarded.
    struct WorkingCells {
        explicit WorkingCells(std::size_t bucketCount) : cells(bucketCount, &storage) {}

        std::pmr::monotonic_buffer_resource storage;
        std::pmr::unordered_map<Vec2I, std::optional<WorkingCell>, ValueHash<Vec2I>> cells;
    };

    using ActiveQueue =
        OrderedHashSet<Vec2I, ValueHash<Vec2I>, std::equal_to<Vec2I>, BlockAllocator<Vec2I, 4096>>;
    using ActiveQueues =
        StableHashMap<LiquidId, ActiveQueue, ValueHash<LiquidId>, std::equal_to<LiquidId>,
                      BlockAllocator<std::pair<LiquidId const, ActiveQueue>, 4096>>;

    [[nodiscard]] std::expected<void, StarException> setup_();
    template <typename Visitor>
    requires requires(Visitor& visit) {
        { visit(Adjacency::Left) } -> std::same_as<std::expected<void, StarException>>;
    }
    [[nodiscard]] std::expected<void, StarException> visit_lateral_(Visitor&& visit) {
        bool leftFirst = random_.next_bool();
        auto first = visit(leftFirst ? Adjacency::Left : Adjacency::Right);
        if (!first)
            return first;
        return visit(leftFirst ? Adjacency::Right : Adjacency::Left);
    }

    [[nodiscard]] std::expected<void, StarException> apply_pressure_();
    [[nodiscard]] std::expected<void, StarException> spread_pressure_();
    [[nodiscard]] std::expected<void, StarException> limit_pressure_();
    [[nodiscard]] std::expected<void, StarException> pressure_move_();
    [[nodiscard]] std::expected<void, StarException> spread_overfill_();
    [[nodiscard]] std::expected<void, StarException> level_move_();
    [[nodiscard]] std::expected<void, StarException> find_interactions_();
    [[nodiscard]] std::expected<void, StarException> finish_();

    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<WorkingCell>>, StarException>
    working_cell_(Vec2I p);
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<WorkingCellState>>,
                                StarException>
    adjacent_cell_(WorkingCell& cell, Adjacency adjacency);
    bool in_no_processing_limit_region_(Vec2I const& position) const;

    void set_pressure_(float pressure, WorkingCellState& cell);
    void transfer_pressure_(float amount, WorkingCellState& source, WorkingCellState& dest);
    void transfer_level_(float amount, WorkingCellState& source, WorkingCellState& dest);
    void set_level_(float level, WorkingCellState& cell);

    RandomSource random_;
    LiquidCellEngineParameters engineParameters_;
    std::shared_ptr<CellularLiquidWorld<LiquidId>> cellWorld_;

    ActiveQueues activeCells_;
    StableHashMap<LiquidId, unsigned, ValueHash<LiquidId>, std::equal_to<LiquidId>,
                  BlockAllocator<std::pair<LiquidId const, unsigned>, 4096>>
        liquidTickDeltas_;
    std::optional<unsigned> processingLimit_;
    List<RectI> noProcessingLimitRegions_;
    // Ordered subsets of the active queues: stable windows only require visiting
    // the ordinary budget prefix and these cells, never the skipped suffix.
    // An existing (even empty) entry is initialized for the current regions.
    // Missing entries are built only when that liquid is due to run.
    ActiveQueues unlimitedActiveCells_;
    std::uint64_t step_ = 0;

    // Only bucket grouping survives a retired cache: it determines the next
    // physical write order, including the prefix observable on write failure.
    std::size_t nextWorkingBucketCount_ = 0;
    std::unique_ptr<WorkingCells> workingCells_;
    List<std::reference_wrapper<WorkingCell>> currentActiveCells_;
    HashSet<Vec2I> nextActiveCells_;
    HashSet<std::tuple<Vec2I, LiquidId, Vec2I, LiquidId>> liquidInteractions_;
    HashSet<std::tuple<Vec2I, LiquidId, Vec2I>> liquidCollisions_;
};

template <liquid_id_type LiquidId>
CellularLiquidWorld<LiquidId>::~CellularLiquidWorld() = default;

template <liquid_id_type LiquidId>
Vec2I CellularLiquidWorld<LiquidId>::unique_location(Vec2I const& location) const {
    return location;
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<float, StarException>
CellularLiquidWorld<LiquidId>::drain_level(Vec2I const&) const {
    return 0.0f;
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException>
CellularLiquidWorld<LiquidId>::liquid_interaction(Vec2I const&, LiquidId, Vec2I const&, LiquidId) {
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException>
CellularLiquidWorld<LiquidId>::liquid_collision(Vec2I const&, LiquidId, Vec2I const&) {
    return {};
}

template <liquid_id_type LiquidId>
LiquidCellEngine<LiquidId>::LiquidCellEngine(
    std::uint64_t randomSeed, LiquidCellEngineParameters parameters,
    std::shared_ptr<CellularLiquidWorld<LiquidId>> cellWorld)
    : random_(randomSeed),
      engineParameters_(parameters),
      cellWorld_(std::move(cellWorld)) {}

template <liquid_id_type LiquidId>
unsigned LiquidCellEngine<LiquidId>::liquid_tick_delta(LiquidId const& liquid) const {
    return liquidTickDeltas_.value(liquid, 1);
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::set_liquid_tick_delta(LiquidId const& liquid, unsigned tickDelta) {
    liquidTickDeltas_[liquid] = tickDelta;
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::set_processing_limit(std::optional<unsigned> processingLimit) {
    processingLimit_ = processingLimit;
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::set_no_processing_limit_regions(
    List<RectI> noProcessingLimitRegions) {
    if (noProcessingLimitRegions_ == noProcessingLimitRegions)
        return;
    noProcessingLimitRegions_ = std::move(noProcessingLimitRegions);
    unlimitedActiveCells_.clear();
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::visit_location(Vec2I const& p) {
    nextActiveCells_.add(p);
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::visit_region(RectI const& region) {
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y)
            nextActiveCells_.add({x, y});
    }
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::update() {
    auto prepared = setup_();
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    auto applied = apply_pressure_();
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    auto spread = spread_pressure_();
    if (!spread)
        return std::unexpected(std::move(spread.error()));
    auto limited = limit_pressure_();
    if (!limited)
        return std::unexpected(std::move(limited.error()));
    auto pressureMoved = pressure_move_();
    if (!pressureMoved)
        return std::unexpected(std::move(pressureMoved.error()));
    auto overfill = spread_overfill_();
    if (!overfill)
        return std::unexpected(std::move(overfill.error()));
    auto moved = level_move_();
    if (!moved)
        return std::unexpected(std::move(moved.error()));
    auto interactions = find_interactions_();
    if (!interactions)
        return std::unexpected(std::move(interactions.error()));
    auto finished = finish_();
    if (!finished)
        return std::unexpected(std::move(finished.error()));
    ++step_;
    return {};
}

template <liquid_id_type LiquidId>
std::size_t LiquidCellEngine<LiquidId>::active_cells() const {
    std::size_t totalSize = 0;
    for (auto const& p : activeCells_)
        totalSize += p.second.size();
    return totalSize;
}

template <liquid_id_type LiquidId>
std::size_t LiquidCellEngine<LiquidId>::active_cells(LiquidId const& liquid) const {
    auto entry = activeCells_.find(liquid);
    return entry == activeCells_.end() ? 0 : entry->second.size();
}

template <liquid_id_type LiquidId>
bool LiquidCellEngine<LiquidId>::is_active(Vec2I const& pos) const {
    for (auto const& p : activeCells_) {
        if (p.second.contains(pos))
            return true;
    }
    return false;
}

template <liquid_id_type LiquidId>
bool LiquidCellEngine<LiquidId>::in_no_processing_limit_region_(Vec2I const& position) const {
    for (auto const& region : noProcessingLimitRegions_) {
        if (region.contains(position))
            return true;
    }
    return false;
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::setup_() {
    currentActiveCells_.clear();
    if (workingCells_) {
        // A failed physical phase, rather than an activation scan, supplied the buckets.
        nextWorkingBucketCount_ = workingCells_->cells.bucket_count();
        workingCells_.reset();
    }

    for (auto& activeCellsPair : activeCells_) {
        unsigned tickDelta = liquid_tick_delta(activeCellsPair.first);
        if (tickDelta == 0 || step_ % tickDelta != 0)
            continue;

        auto unlimited = unlimitedActiveCells_.find(activeCellsPair.first);
        if (processingLimit_ && !noProcessingLimitRegions_.empty() &&
            unlimited == unlimitedActiveCells_.end()) {
            auto& indexed = unlimitedActiveCells_[activeCellsPair.first];
            for (auto const& position : activeCellsPair.second) {
                if (in_no_processing_limit_region_(position))
                    indexed.add(position);
            }
            unlimited = unlimitedActiveCells_.find(activeCellsPair.first);
        }

        auto process = [&](Vec2I const& pos) -> std::expected<void, StarException> {
            auto found = working_cell_(pos);
            if (!found)
                return std::unexpected(std::move(found.error()));
            auto cell = *found;
            if (cell && cell->get().liquid == activeCellsPair.first)
                currentActiveCells_.push_back(*cell);
            activeCellsPair.second.remove(pos);
            if (unlimited != unlimitedActiveCells_.end())
                unlimited->second.remove(pos);
            return {};
        };

        std::size_t limitedCellNumber = 0;
        auto position = activeCellsPair.second.begin();
        while (position != activeCellsPair.second.end() &&
               (!processingLimit_ || limitedCellNumber < *processingLimit_)) {
            // Copy only the current coordinate; advance before erasing its list node.
            auto pos = *position++;
            if (processingLimit_ &&
                (unlimited == unlimitedActiveCells_.end() || !unlimited->second.contains(pos)))
                ++limitedCellNumber;
            auto processed = process(pos);
            if (!processed)
                return std::unexpected(std::move(processed.error()));
        }

        // Cells beyond the ordinary budget still run if monitored. Removing the
        // prefix above also removes it from this ordered subset, preserving the
        // original input order (including equal-Y ties) without scanning skips.
        if (processingLimit_ && unlimited != unlimitedActiveCells_.end()) {
            auto remaining = unlimited->second.begin();
            while (remaining != unlimited->second.end()) {
                auto pos = *remaining++;
                auto processed = process(pos);
                if (!processed)
                    return std::unexpected(std::move(processed.error()));
            }
        }
    }

    std::sort(currentActiveCells_.begin(), currentActiveCells_.end(),
              [](std::reference_wrapper<WorkingCell> lhs, std::reference_wrapper<WorkingCell> rhs) {
                  return lhs.get().position[1] < rhs.get().position[1];
              });
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::apply_pressure_() {
    for (auto const& selfCellRef : currentActiveCells_) {
        auto& selfCell = selfCellRef.get();
        if (!selfCell.liquid || selfCell.sourceCell)
            continue;

        auto found = adjacent_cell_(selfCell, Adjacency::Top);
        if (!found)
            return std::unexpected(std::move(found.error()));
        auto topCell = *found;
        if (topCell && selfCell.liquid == topCell->get().liquid)
            set_pressure_(std::max(selfCell.pressure,
                                   topCell->get().pressure + std::min(topCell->get().level, 1.0f)),
                          selfCell);
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::spread_pressure_() {
    for (auto const& selfCellRef : currentActiveCells_) {
        auto& selfCell = selfCellRef.get();
        if (!selfCell.liquid)
            continue;

        auto spreadPressure = [&](Adjacency adjacency,
                                  float bias) -> std::expected<void, StarException> {
            auto found = adjacent_cell_(selfCell, adjacency);
            if (!found)
                return std::unexpected(std::move(found.error()));
            auto targetCell = *found;
            if (targetCell && !targetCell->get().sourceCell)
                transfer_pressure_((selfCell.pressure + bias - targetCell->get().pressure) *
                                       engineParameters_.pressureEqualizeFactor,
                                   selfCell, targetCell->get());
            return {};
        };

        auto lateral = visit_lateral_([&](Adjacency side) { return spreadPressure(side, 0.0f); });
        if (!lateral)
            return lateral;
        auto bottom = spreadPressure(Adjacency::Bottom, 1.0f);
        if (!bottom)
            return std::unexpected(std::move(bottom.error()));
        auto top = spreadPressure(Adjacency::Top, -1.0f);
        if (!top)
            return std::unexpected(std::move(top.error()));
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::limit_pressure_() {
    for (auto const& selfCellRef : currentActiveCells_) {
        auto& selfCell = selfCellRef.get();
        float level = std::min(selfCell.level, 1.0f);
        auto found = adjacent_cell_(selfCell, Adjacency::Top);
        if (!found)
            return std::unexpected(std::move(found.error()));
        auto topCell = *found;

        // Force the pressure to the cell level if there is empty space above,
        // otherwise simply make sure the pressure is at least the level
        if (topCell && !topCell->get().liquid)
            set_pressure_(level, selfCell);
        else
            set_pressure_(std::max(selfCell.pressure, level), selfCell);
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::pressure_move_() {
    for (auto const& selfCellRef : currentActiveCells_) {
        auto& selfCell = selfCellRef.get();
        if (!selfCell.liquid)
            continue;

        auto pressureMove = [&](Adjacency adjacency) -> std::expected<void, StarException> {
            auto found = adjacent_cell_(selfCell, adjacency);
            if (!found)
                return std::unexpected(std::move(found.error()));
            auto targetCell = *found;
            if (targetCell && !targetCell->get().sourceCell &&
                targetCell->get().level >= selfCell.level) {
                float amount = (selfCell.pressure - targetCell->get().pressure) *
                               engineParameters_.pressureMoveFactor;
                amount =
                    std::min(amount, selfCell.level -
                                         (1.0f - engineParameters_.maximumPressureLevelImbalance));
                amount = std::min(amount, (1.0f + engineParameters_.maximumPressureLevelImbalance) -
                                              targetCell->get().level);
                transfer_level_(amount, selfCell, targetCell->get());
            }
            return {};
        };

        auto lateral = visit_lateral_(pressureMove);
        if (!lateral)
            return lateral;
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::spread_overfill_() {
    for (auto const& selfCellRef : currentActiveCells_) {
        auto& selfCell = selfCellRef.get();
        if (!selfCell.liquid || selfCell.sourceCell)
            continue;

        auto spreadOverfill = [&](Adjacency adjacency,
                                  float factor) -> std::expected<void, StarException> {
            float overfill = selfCell.level - 1.0f;
            if (overfill > 0.0f) {
                auto found = adjacent_cell_(selfCell, adjacency);
                if (!found)
                    return std::unexpected(std::move(found.error()));
                auto targetCell = *found;
                if (targetCell)
                    transfer_level_(std::min(overfill, (selfCell.level - targetCell->get().level)) *
                                        factor,
                                    selfCell, targetCell->get());
            }
            return {};
        };

        auto top = spreadOverfill(Adjacency::Top, engineParameters_.spreadOverfillUpFactor);
        if (!top)
            return std::unexpected(std::move(top.error()));
        auto lateral = visit_lateral_([&](Adjacency side) {
            return spreadOverfill(side, engineParameters_.spreadOverfillLateralFactor);
        });
        if (!lateral)
            return lateral;
        auto bottom = spreadOverfill(Adjacency::Bottom, engineParameters_.spreadOverfillDownFactor);
        if (!bottom)
            return std::unexpected(std::move(bottom.error()));
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::level_move_() {
    for (auto const& selfCellRef : currentActiveCells_) {
        auto& selfCell = selfCellRef.get();
        if (!selfCell.liquid)
            continue;

        auto found = adjacent_cell_(selfCell, Adjacency::Bottom);
        if (!found)
            return std::unexpected(std::move(found.error()));
        auto belowCell = *found;
        if (belowCell)
            transfer_level_(std::min(1.0f - belowCell->get().level, selfCell.level), selfCell,
                            belowCell->get());

        auto drain = cellWorld_->drain_level(selfCell.position);
        if (!drain)
            return std::unexpected(std::move(drain.error()));
        set_level_(selfCell.level * (1.0f - *drain), selfCell);

        auto lateralMove = [&](Adjacency adjacency) -> std::expected<void, StarException> {
            auto found = adjacent_cell_(selfCell, adjacency);
            if (!found)
                return std::unexpected(std::move(found.error()));
            auto targetCell = *found;
            if (targetCell)
                transfer_level_((selfCell.level - targetCell->get().level) *
                                    engineParameters_.lateralMoveFactor,
                                selfCell, targetCell->get());
            return {};
        };

        auto lateral = visit_lateral_(lateralMove);
        if (!lateral)
            return lateral;
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::find_interactions_() {
    for (auto const& selfCellRef : currentActiveCells_) {
        auto& selfCell = selfCellRef.get();
        if (!selfCell.liquid)
            continue;

        for (auto adjacency :
             {Adjacency::Bottom, Adjacency::Top, Adjacency::Left, Adjacency::Right}) {
            auto found = adjacent_cell_(selfCell, adjacency);
            if (!found)
                return std::unexpected(std::move(found.error()));
            auto targetCell = *found;
            if (!targetCell) {
                auto adjacentPos = selfCell.position + OFFSETS[std::to_underlying(adjacency)];
                liquidCollisions_.add(
                    std::make_tuple(selfCell.position, *selfCell.liquid, adjacentPos));

            } else if (targetCell->get().liquid && *targetCell->get().liquid != *selfCell.liquid) {
                if (targetCell->get().level <= engineParameters_.interactTransformationLevel ||
                    selfCell.level <= engineParameters_.interactTransformationLevel) {
                    if (selfCell.level > targetCell->get().level)
                        targetCell->get().liquid = selfCell.liquid;
                    else
                        selfCell.liquid = targetCell->get().liquid;
                } else {
                    // Make sure to add the point pair in a predictable order so that any
                    // combination of Vec2I points will be unique in liquidInteractions_
                    if (selfCell.position < targetCell->get().position)
                        liquidInteractions_.add(std::make_tuple(selfCell.position, *selfCell.liquid,
                                                                targetCell->get().position,
                                                                *targetCell->get().liquid));
                    else
                        liquidInteractions_.add(
                            std::make_tuple(targetCell->get().position, *targetCell->get().liquid,
                                            selfCell.position, *selfCell.liquid));
                }
            }
        }
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::finish_() {
    currentActiveCells_.clear();

    nextWorkingBucketCount_ = 0;
    auto workingCells = std::exchange(workingCells_, {});
    if (workingCells) {
        for (auto& [position, cell] : workingCells->cells) {
            if (!cell || cell->sourceCell)
                continue;
            if (!cell->liquid || cell->level < engineParameters_.minimumLiquidLevel)
                cell->level = 0.0f;
            if (cell->level == 0.0f) {
                cell->liquid = {};
                cell->pressure = 0.0f;
            }
            auto set =
                cellWorld_->set_flow(position,
                                     CellularLiquidFlowCell<LiquidId>{cell->liquid, cell->level,
                                                                      cell->pressure});
            if (!set)
                return set;
        }
    }
    workingCells.reset();

    for (auto const& interaction : std::exchange(liquidInteractions_, {})) {
        auto applied =
            cellWorld_->liquid_interaction(std::get<0>(interaction), std::get<1>(interaction),
                                           std::get<2>(interaction), std::get<3>(interaction));
        if (!applied)
            return std::unexpected(std::move(applied.error()));
    }

    for (auto const& interaction : std::exchange(liquidCollisions_, {})) {
        auto applied =
            cellWorld_->liquid_collision(std::get<0>(interaction), std::get<1>(interaction),
                                         std::get<2>(interaction));
        if (!applied)
            return std::unexpected(std::move(applied.error()));
    }

    // Callbacks may have replaced a cell. Read fresh ids, once per canonical
    // location, without keeping this phase's arena or physical state alive.
    std::pmr::monotonic_buffer_resource storage;
    std::pmr::unordered_map<Vec2I, std::optional<LiquidId>, ValueHash<Vec2I>> liquids(&storage);
    auto visit = [&](Vec2I const& p) -> std::expected<void, StarException> {
        auto position = cellWorld_->unique_location(p);
        auto [entry, inserted] = liquids.try_emplace(position);
        if (inserted) {
            auto data = cellWorld_->cell(position);
            if (!data) {
                // The failed insertion may already have grown the table. Its nodes
                // retire on return, but this count still seeds the next physical phase.
                nextWorkingBucketCount_ = liquids.bucket_count();
                return std::unexpected(std::move(data.error()));
            }
            if (std::holds_alternative<CellularLiquidFlowCell<LiquidId>>(*data))
                entry->second = std::move(std::get<CellularLiquidFlowCell<LiquidId>>(*data).liquid);
            else if (std::holds_alternative<CellularLiquidSourceCell<LiquidId>>(*data))
                entry->second =
                    std::move(std::get<CellularLiquidSourceCell<LiquidId>>(*data).liquid);
        }
        if (entry->second && activeCells_[*entry->second].add(position)) {
            auto unlimited = unlimitedActiveCells_.find(*entry->second);
            if (unlimited != unlimitedActiveCells_.end() &&
                in_no_processing_limit_region_(position))
                unlimited->second.add(position);
        }
        return {};
    };
    for (auto const& c : std::exchange(nextActiveCells_, {})) {
        auto center = visit(c);
        if (!center)
            return center;
        for (auto const& offset : OFFSETS) {
            auto neighbor = visit(c + offset);
            if (!neighbor)
                return neighbor;
        }
    }
    nextWorkingBucketCount_ = liquids.empty() ? 0 : liquids.bucket_count();

    Star::erase_if(activeCells_, [](auto const& p) { return p.second.empty(); });
    Star::erase_if(unlimitedActiveCells_,
                   [this](auto const& p) { return !activeCells_.contains(p.first); });
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<
    std::optional<std::reference_wrapper<typename LiquidCellEngine<LiquidId>::WorkingCell>>,
    StarException>
LiquidCellEngine<LiquidId>::working_cell_(Vec2I p) {
    p = cellWorld_->unique_location(p);

    if (!workingCells_)
        workingCells_ = std::make_unique<WorkingCells>(nextWorkingBucketCount_);
    // try_emplace does not allocate a candidate node on a cache hit.
    auto res = workingCells_->cells.try_emplace(p);
    if (res.second) {
        auto cellData = cellWorld_->cell(p);
        if (!cellData) {
            workingCells_->cells.erase(res.first);
            return std::unexpected(std::move(cellData.error()));
        }
        if (std::holds_alternative<CellularLiquidFlowCell<LiquidId>>(*cellData)) {
            auto const& flowCell = std::get<CellularLiquidFlowCell<LiquidId>>(*cellData);
            res.first->second =
                WorkingCell{{p, flowCell.liquid, false, flowCell.level, flowCell.pressure}};
        } else if (std::holds_alternative<CellularLiquidSourceCell<LiquidId>>(*cellData)) {
            auto const& sourceCell = std::get<CellularLiquidSourceCell<LiquidId>>(*cellData);
            res.first->second =
                WorkingCell{{p, sourceCell.liquid, true, 1.0f, sourceCell.pressure}};
        }
    }
    return optional_ref(res.first->second);
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<
    std::optional<std::reference_wrapper<typename LiquidCellEngine<LiquidId>::WorkingCellState>>,
    StarException>
LiquidCellEngine<LiquidId>::adjacent_cell_(WorkingCell& cell, Adjacency adjacency) {
    auto index = std::to_underlying(adjacency);
    auto mask = static_cast<std::uint8_t>(1u << index);
    auto& neighbor = cell.neighbors[index];
    if (!(cell.resolved & mask)) {
        auto found = working_cell_(cell.position + OFFSETS[index]);
        if (!found)
            return std::unexpected(std::move(found.error()));
        if (*found)
            neighbor = std::ref(static_cast<WorkingCellState&>((*found)->get()));
        cell.resolved |= mask;
    }
    return neighbor;
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::set_pressure_(float pressure, WorkingCellState& cell) {
    if (!cell.liquid || cell.sourceCell)
        return;

    if (std::fabs(cell.pressure - pressure) > engineParameters_.minimumLivenPressureChange)
        nextActiveCells_.add(cell.position);
    cell.pressure = pressure;
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::transfer_pressure_(float amount, WorkingCellState& from,
                                                    WorkingCellState& to) {
    bool reverse = amount < 0.0f;
    if (reverse)
        amount = -amount;
    if (!(amount > 0.0f))
        return;
    auto& source = reverse ? to : from;
    auto& dest = reverse ? from : to;
    if (!source.liquid || (source.sourceCell && dest.sourceCell) ||
        (dest.liquid && dest.liquid != source.liquid))
        return;

    amount = std::min(amount, source.pressure);
    if (!source.sourceCell)
        source.pressure -= amount;
    if (dest.liquid && !dest.sourceCell)
        dest.pressure += amount;

    if (amount > engineParameters_.minimumLivenPressureChange) {
        nextActiveCells_.add(source.position);
        nextActiveCells_.add(dest.position);
    }
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::set_level_(float level, WorkingCellState& cell) {
    if (!cell.liquid || cell.sourceCell)
        return;

    if (std::fabs(cell.level - level) > engineParameters_.minimumLivenLevelChange)
        nextActiveCells_.add(cell.position);

    cell.level = level;

    if (cell.level <= 0.0f) {
        cell.liquid = {};
        cell.level = 0.0f;
    }
}

template <liquid_id_type LiquidId>
void LiquidCellEngine<LiquidId>::transfer_level_(float amount, WorkingCellState& source,
                                                 WorkingCellState& dest) {
    if (!(amount > 0.0f) || !source.liquid || (source.sourceCell && dest.sourceCell) ||
        (dest.liquid && dest.liquid != source.liquid))
        return;

    amount = std::min(amount, source.level);
    if (!source.sourceCell)
        source.level -= amount;
    if (!dest.sourceCell) {
        dest.level += amount;
        dest.liquid = source.liquid;
    }
    if (!source.sourceCell && source.level == 0.0f)
        source.liquid = {};

    if (amount > engineParameters_.minimumLivenLevelChange) {
        nextActiveCells_.add(source.position);
        nextActiveCells_.add(dest.position);
    }
}

}  // namespace Star

export module star.cellular_liquid;

export namespace Star {
using ::Star::liquid_id_type;
using ::Star::CellularLiquidCollisionCell;
using ::Star::CellularLiquidFlowCell;
using ::Star::CellularLiquidSourceCell;
using ::Star::CellularLiquidCell;
using ::Star::CellularLiquidWorld;
using ::Star::LiquidCellEngineParameters;
using ::Star::LiquidCellEngine;
}  // namespace Star
