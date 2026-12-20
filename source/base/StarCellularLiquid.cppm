module;
import std;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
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
import star.simulation_batches;
namespace Star {

namespace liquid_pressure_detail {

using Float4 = float __attribute__((vector_size(16)));
using Int4 = std::int32_t __attribute__((vector_size(16)));

static_assert(sizeof(float) == sizeof(std::int32_t) && sizeof(Float4) == 16 && sizeof(Int4) == 16);

inline Int4 int4(std::int32_t value) noexcept {
    return Int4{value, value, value, value};
}

// Order by the IEEE-754 numeric value, with -0 and +0 equivalent, while keeping
// the first operand for NaN and equal inputs like ordered std::min/std::max.
// Integer keys keep fast-math from replacing these selects with minss/minps,
// whose unordered operand semantics differ.
template <bool MAX>
inline Int4 ordered_bits(Int4 a, Int4 b) noexcept {
    Int4 const magnitudeMask = int4(0x7fffffff);
    Int4 const infinityMagnitude = int4(0x7f800000);
    Int4 const zero = int4(0);
    Int4 const magA = a & magnitudeMask;
    Int4 const magB = b & magnitudeMask;
    Int4 const signA = a < zero;
    Int4 const signB = b < zero;
    Int4 const keyA = (magA ^ signA) - signA;
    Int4 const keyB = (magB ^ signB) - signB;
    Int4 const unordered = (magA > infinityMagnitude) | (magB > infinityMagnitude);
    Int4 const less = [&]() noexcept {
        if constexpr (MAX)
            return keyA < keyB;
        else
            return keyB < keyA;
    }();
    Int4 const second = less & ~unordered;
    return a ^ ((a ^ b) & second);
}

template <bool MAX>
inline std::uint32_t ordered_bits(std::uint32_t a, std::uint32_t b) noexcept {
    constexpr std::uint32_t MAGNITUDE_MASK = 0x7fffffffu;
    constexpr std::uint32_t INFINITY_MAGNITUDE = 0x7f800000u;
    constexpr std::uint32_t SIGN_BIT = 0x80000000u;
    auto const magA = a & MAGNITUDE_MASK;
    auto const magB = b & MAGNITUDE_MASK;
    if (magA > INFINITY_MAGNITUDE || magB > INFINITY_MAGNITUDE)
        return a;
    auto const key = [](std::uint32_t bits, std::uint32_t magnitude) noexcept {
        return (bits & SIGN_BIT) ? -static_cast<std::int32_t>(magnitude)
                                 : static_cast<std::int32_t>(magnitude);
    };
    auto const keyA = key(a, magA);
    auto const keyB = key(b, magB);
    bool second = false;
    if constexpr (MAX)
        second = keyA < keyB;
    else
        second = keyB < keyA;
    return second ? b : a;
}

inline float ordered_min(float a, float b) noexcept {
    return std::bit_cast<float>(
        ordered_bits<false>(std::bit_cast<std::uint32_t>(a), std::bit_cast<std::uint32_t>(b)));
}

inline float ordered_max(float a, float b) noexcept {
    return std::bit_cast<float>(
        ordered_bits<true>(std::bit_cast<std::uint32_t>(a), std::bit_cast<std::uint32_t>(b)));
}

inline Int4 load_bits(float const* source) noexcept {
    Int4 result;
    std::memcpy(&result, source, sizeof(result));
    return result;
}

inline Int4 load_bits(std::int32_t const* source) noexcept {
    Int4 result;
    std::memcpy(&result, source, sizeof(result));
    return result;
}

inline void store_bits(float* destination, Int4 value) noexcept {
    std::memcpy(destination, &value, sizeof(value));
}

inline Float4 load_floats(float const* source) noexcept {
    Float4 result;
    std::memcpy(&result, source, sizeof(result));
    return result;
}

inline Float4 floats_of(Int4 bits) noexcept {
    Float4 result;
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}

inline Int4 bits_of(Float4 floats) noexcept {
    Int4 result;
    std::memcpy(&result, &floats, sizeof(result));
    return result;
}

}  // namespace liquid_pressure_detail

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
    LiquidCellEngine(std::uint64_t randomSeed, LiquidCellEngineParameters parameters,
                     std::shared_ptr<CellularLiquidWorld<LiquidId>> cellWorld,
                     SimulationBatches batches, std::size_t pressureGrain = 16384);

    // Replace the rules between steps, retaining the simulation clock, random
    // stream and active queues. Removed liquid IDs revert to the default rate.
    void reset_parameters(LiquidCellEngineParameters parameters) {
        engineParameters_ = parameters;
        liquidTickDeltas_.clear();
    }

    unsigned liquid_tick_delta(LiquidId const& liquid) const;
    void set_liquid_tick_delta(LiquidId const& liquid, unsigned tickDelta);

    void set_processing_limit(std::optional<unsigned> processingLimit);

    void set_no_processing_limit_regions(List<RectI> noProcessingLimitRegions);

    void visit_location(Vec2I const& location);
    void visit_region(RectI const& region);

    [[nodiscard]] std::expected<void, StarException> update() {
        return update_with_activation(nullptr);
    }

    // A pinned world can read just the liquid identity during activation.
    // The physical phase still needs full cells and the original callbacks.
    template <typename Reader>
    [[nodiscard]] std::expected<void, StarException> update_with_activation(Reader reader);

    std::size_t active_cells() const;
    std::size_t active_cells(LiquidId const& liquid) const;
    bool is_active(Vec2I const& pos) const;

    // Opaque checkpoint used by world replay. Mid-step caches are rejected.
    [[nodiscard]] std::expected<ByteArray, StarException> capture_replay_state() const;
    [[nodiscard]] std::expected<void, StarException> restore_replay_state(ByteArray const& state);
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

    [[nodiscard]] std::expected<void, StarException> step_physics_();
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

    enum class PressurePhase { Apply, Limit };
    // Reused contiguous SoA scratch: full-vector lanes load without repacking,
    // and the scalar tail stays autovectorizable on targets without a fast path.
    struct PressureScratch {
        std::vector<std::size_t> indices;
        std::vector<float> pressures;
        std::vector<float> levels;
        std::vector<float> heads;
        std::vector<std::int32_t> openMasks;

        void clear() noexcept {
            indices.clear();
            pressures.clear();
            levels.clear();
            heads.clear();
            openMasks.clear();
        }

        void reserve(std::size_t count) {
            indices.reserve(count);
            pressures.reserve(count);
            levels.reserve(count);
            heads.reserve(count);
            openMasks.reserve(count);
        }
    };
    PressureScratch pressureScratch_;
    template <PressurePhase phase>
    static float compute_pressure_value_(float pressure, float level, float head,
                                         bool open) noexcept;
    template <PressurePhase phase>
    static void compute_pressure_range_(PressureScratch& scratch, std::size_t first,
                                        std::size_t last) noexcept;
    template <PressurePhase phase>
    [[nodiscard]] std::expected<void, StarException> pressure_phase_();
    [[nodiscard]] std::expected<void, StarException> spread_pressure_();
    [[nodiscard]] std::expected<void, StarException> pressure_move_();
    [[nodiscard]] std::expected<void, StarException> spread_overfill_();
    [[nodiscard]] std::expected<void, StarException> level_move_();
    [[nodiscard]] std::expected<void, StarException> finish_physics_();
    [[nodiscard]] std::expected<void, StarException> write_flows_();
    friend struct LiquidActivationBenchmarkAccess;
    template <typename Profile = std::nullptr_t, typename Reader = std::nullptr_t>
    [[nodiscard]] std::expected<void, StarException> activate_(Profile&& profile = nullptr,
                                                               Reader&& reader = nullptr);
    template <typename Profile, typename Reader>
    [[nodiscard]] std::expected<void, StarException> scan_pending_(Profile& profile,
                                                                   Reader& reader);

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

    // Gathering and publishing pressure samples costs more than the arithmetic
    // for small basins. Keep this separate from the liquid processing budget.
    std::size_t pressureGrain_;

    RandomSource random_;
    LiquidCellEngineParameters engineParameters_;
    std::shared_ptr<CellularLiquidWorld<LiquidId>> cellWorld_;
    SimulationBatches batches_;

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
    // Repeated equal-sized sector activations grow the same initially empty
    // set to the same capacity. Cache the observed capacity, not the keys.
    std::size_t lastDenseReads_ = 0;
    std::size_t lastDenseBuckets_ = 0;
    std::unique_ptr<WorkingCells> workingCells_;
    List<std::reference_wrapper<WorkingCell>> currentActiveCells_;
    HashSet<Vec2I> nextActiveCells_;
    // Only a hint: all cells in this half-open rectangle are already queued.
    RectI queuedRegion_ = RectI::null();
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
    : LiquidCellEngine(randomSeed, parameters, std::move(cellWorld), SimulationBatches{}) {}

template <liquid_id_type LiquidId>
LiquidCellEngine<LiquidId>::LiquidCellEngine(
    std::uint64_t randomSeed, LiquidCellEngineParameters parameters,
    std::shared_ptr<CellularLiquidWorld<LiquidId>> cellWorld, SimulationBatches batches,
    std::size_t pressureGrain)
    : pressureGrain_(pressureGrain),
      random_(randomSeed),
      engineParameters_(parameters),
      cellWorld_(std::move(cellWorld)),
      batches_(batches) {}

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
    if (region.x_min() >= region.x_max() || region.y_min() >= region.y_max())
        return;
    auto const& previous = queuedRegion_;
    if (previous.x_min() <= region.x_min() && previous.x_max() >= region.x_max() &&
        previous.y_min() <= region.y_min() && previous.y_max() >= region.y_max())
        return;
    // Skip overlapping runs without changing the insertion order of new cells.
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        int y = region.y_min();
        if (x >= previous.x_min() && x < previous.x_max()) {
            for (; y < std::min(previous.y_min(), region.y_max()); ++y)
                nextActiveCells_.add({x, y});
            y = std::max(y, previous.y_max());
        }
        for (; y < region.y_max(); ++y)
            nextActiveCells_.add({x, y});
    }
    queuedRegion_ = region;
}

template <liquid_id_type LiquidId>
template <typename Reader>
std::expected<void, StarException>
LiquidCellEngine<LiquidId>::update_with_activation(Reader reader) {
    // A failed physical step can leave a cache even after retiring its last cell.
    if (!activeCells_.empty() || workingCells_) {
        if (auto result = step_physics_(); !result)
            return result;
    }
    if (auto result = activate_(nullptr, reader); !result)
        return result;
    ++step_;
    return {};
}

template <liquid_id_type LiquidId>
std::expected<void, StarException> LiquidCellEngine<LiquidId>::step_physics_() {
    if (auto result = setup_(); !result)
        return result;
    // A queued cell may have changed type. Its replacement still participates
    // in ordered flow writeback even if no cell was selected for simulation.
    if (currentActiveCells_.empty())
        return write_flows_();
    if (auto result = pressure_phase_<PressurePhase::Apply>(); !result)
        return result;
    if (auto result = spread_pressure_(); !result)
        return result;
    if (auto result = pressure_phase_<PressurePhase::Limit>(); !result)
        return result;
    if (auto result = pressure_move_(); !result)
        return result;
    if (auto result = spread_overfill_(); !result)
        return result;
    if (auto result = level_move_(); !result)
        return result;
    return finish_physics_();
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
std::expected<ByteArray, StarException> LiquidCellEngine<LiquidId>::capture_replay_state() const {
    if (workingCells_ || !currentActiveCells_.empty())
        return std::unexpected(
            StarException("Liquid engine mid-step state cannot be captured for replay"));
    DataStreamBuffer ds;
    auto writeCount = [&](std::size_t count) -> std::expected<void, StarException> {
        if (auto written = ds.write_vlq_u(count); !written)
            return std::unexpected(std::move(written.error()));
        return {};
    };
    auto writeQueues = [&](auto const& queues) -> std::expected<void, StarException> {
        if (auto written = writeCount(queues.size()); !written)
            return written;
        for (auto const& [liquid, queue] : queues) {
            if (auto written = ds.write(liquid); !written)
                return std::unexpected(std::move(written.error()));
            if (auto written = writeCount(queue.size()); !written)
                return written;
            for (auto const& position : queue) {
                if (auto written = ds.write(position); !written)
                    return std::unexpected(std::move(written.error()));
            }
        }
        return {};
    };
    auto random = random_.capture_state();
    for (auto word : random.data)
        if (auto written = ds.write(word); !written)
            return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(random.carry); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(random.index); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(step_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write_vlq_u(nextWorkingBucketCount_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(processingLimit_.has_value()); !written)
        return std::unexpected(std::move(written.error()));
    if (processingLimit_) {
        if (auto written = ds.write(*processingLimit_); !written)
            return std::unexpected(std::move(written.error()));
    }
    if (auto written = writeCount(noProcessingLimitRegions_.size()); !written)
        return std::unexpected(std::move(written.error()));
    for (auto const& region : noProcessingLimitRegions_) {
        if (auto written = ds.write(region); !written)
            return std::unexpected(std::move(written.error()));
    }
    if (auto written = writeQueues(activeCells_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = writeQueues(unlimitedActiveCells_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = writeCount(liquidTickDeltas_.size()); !written)
        return std::unexpected(std::move(written.error()));
    // Tick deltas are lookup-only; their hash iteration order is not state.
    auto deltas = liquidTickDeltas_.pairs();
    std::ranges::sort(deltas, {}, [](auto const& entry) { return entry.first; });
    for (auto const& [liquid, delta] : deltas) {
        if (auto written = ds.write(liquid); !written)
            return std::unexpected(std::move(written.error()));
        if (auto written = ds.write(delta); !written)
            return std::unexpected(std::move(written.error()));
    }
    if (auto written = writeCount(nextActiveCells_.size()); !written)
        return std::unexpected(std::move(written.error()));
    for (auto const& position : nextActiveCells_) {
        if (auto written = ds.write(position); !written)
            return std::unexpected(std::move(written.error()));
    }
    return ds.take_data();
}

template <liquid_id_type LiquidId>
std::expected<void, StarException>
LiquidCellEngine<LiquidId>::restore_replay_state(ByteArray const& state) {
    DataStreamBuffer ds(state);
    auto remaining = [&]() -> std::size_t {
        auto position = ds.pos();
        if (!position || *position > ds.size())
            return 0;
        return ds.size() - *position;
    };
    auto readCount = [&](std::size_t minimumBytes,
                         std::uint64_t& count) -> std::expected<void, StarException> {
        if (auto read = ds.read_vlq_u(count); !read)
            return std::unexpected(std::move(read.error()));
        if (minimumBytes && count > remaining() / minimumBytes)
            return std::unexpected(StarException("Liquid checkpoint count exceeds its data"));
        if (count > std::numeric_limits<std::size_t>::max())
            return std::unexpected(StarException("Liquid checkpoint count is too large"));
        return {};
    };
    RandomSourceState random;
    for (auto& word : random.data)
        if (auto read = ds.read(word); !read)
            return std::unexpected(std::move(read.error()));
    if (auto read = ds.read(random.carry); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = ds.read(random.index); !read)
        return std::unexpected(std::move(read.error()));
    std::uint64_t step = 0;
    if (auto read = ds.read(step); !read)
        return std::unexpected(std::move(read.error()));
    std::uint64_t bucketCount = 0;
    if (auto read = ds.read_vlq_u(bucketCount); !read)
        return std::unexpected(std::move(read.error()));
    if (bucketCount > std::numeric_limits<std::size_t>::max())
        return std::unexpected(StarException("Liquid checkpoint bucket count is too large"));
    bool hasLimit = false;
    if (auto read = ds.read(hasLimit); !read)
        return std::unexpected(std::move(read.error()));
    std::optional<unsigned> processingLimit;
    if (hasLimit) {
        unsigned value = 0;
        if (auto read = ds.read(value); !read)
            return std::unexpected(std::move(read.error()));
        processingLimit = value;
    }
    std::uint64_t regionCount = 0;
    if (auto read = readCount(sizeof(int) * 4, regionCount); !read)
        return read;
    List<RectI> regions;
    regions.reserve(static_cast<std::size_t>(regionCount));
    for (std::uint64_t i = 0; i < regionCount; ++i) {
        RectI region;
        if (auto read = ds.read(region); !read)
            return std::unexpected(std::move(read.error()));
        regions.push_back(region);
    }
    ActiveQueues activeCells;
    auto readQueues = [&](auto& queues) -> std::expected<void, StarException> {
        std::uint64_t liquidCount = 0;
        if (auto read = readCount(1, liquidCount); !read)
            return read;
        for (std::uint64_t i = 0; i < liquidCount; ++i) {
            LiquidId liquid;
            if (auto read = ds.read(liquid); !read)
                return std::unexpected(std::move(read.error()));
            std::uint64_t positionCount = 0;
            if (auto read = readCount(sizeof(int) * 2, positionCount); !read)
                return read;
            auto& queue = queues[liquid];
            for (std::uint64_t j = 0; j < positionCount; ++j) {
                Vec2I position;
                if (auto read = ds.read(position); !read)
                    return std::unexpected(std::move(read.error()));
                queue.add(position);
            }
        }
        return {};
    };
    ActiveQueues unlimitedActiveCells;
    if (auto read = readQueues(activeCells); !read)
        return read;
    if (auto read = readQueues(unlimitedActiveCells); !read)
        return read;
    std::uint64_t deltaCount = 0;
    if (auto read = readCount(sizeof(LiquidId) + sizeof(unsigned), deltaCount); !read)
        return read;
    StableHashMap<LiquidId, unsigned, ValueHash<LiquidId>, std::equal_to<LiquidId>,
                  BlockAllocator<std::pair<LiquidId const, unsigned>, 4096>>
        deltas;
    for (std::uint64_t i = 0; i < deltaCount; ++i) {
        LiquidId liquid;
        if (auto read = ds.read(liquid); !read)
            return std::unexpected(std::move(read.error()));
        unsigned delta = 0;
        if (auto read = ds.read(delta); !read)
            return std::unexpected(std::move(read.error()));
        deltas[liquid] = delta;
    }
    std::uint64_t nextCount = 0;
    if (auto read = readCount(sizeof(int) * 2, nextCount); !read)
        return read;
    HashSet<Vec2I> nextActive;
    nextActive.reserve(static_cast<std::size_t>(nextCount));
    for (std::uint64_t i = 0; i < nextCount; ++i) {
        Vec2I position;
        if (auto read = ds.read(position); !read)
            return std::unexpected(std::move(read.error()));
        nextActive.add(position);
    }
    auto ended = ds.at_end();
    if (!ended)
        return std::unexpected(std::move(ended.error()));
    if (!*ended)
        return std::unexpected(StarException("Liquid checkpoint has trailing bytes"));
    random_.restore_state(random);
    step_ = step;
    nextWorkingBucketCount_ = static_cast<std::size_t>(bucketCount);
    processingLimit_ = processingLimit;
    noProcessingLimitRegions_ = std::move(regions);
    activeCells_ = std::move(activeCells);
    unlimitedActiveCells_ = std::move(unlimitedActiveCells);
    liquidTickDeltas_ = std::move(deltas);
    nextActiveCells_ = std::move(nextActive);
    queuedRegion_ = RectI::null();
    workingCells_.reset();
    currentActiveCells_.clear();
    return {};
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
template <typename LiquidCellEngine<LiquidId>::PressurePhase phase>
float LiquidCellEngine<LiquidId>::compute_pressure_value_(float pressure, float level, float head,
                                                          bool open) noexcept {
    using namespace liquid_pressure_detail;
    float const clamped = ordered_min(level, 1.0f);
    if constexpr (phase == PressurePhase::Apply)
        return ordered_max(pressure, head + clamped);
    else
        return open ? clamped : ordered_max(pressure, clamped);
}

template <liquid_id_type LiquidId>
template <typename LiquidCellEngine<LiquidId>::PressurePhase phase>
void LiquidCellEngine<LiquidId>::compute_pressure_range_(PressureScratch& scratch,
                                                         std::size_t first,
                                                         std::size_t last) noexcept {
    using namespace liquid_pressure_detail;
    constexpr std::size_t LANES = 4;
    auto* pressures = scratch.pressures.data();
    auto const* levels = scratch.levels.data();
    Int4 const one = int4(0x3f800000);
    std::size_t i = first;
    if constexpr (phase == PressurePhase::Apply) {
        auto const* heads = scratch.heads.data();
        for (; last - i >= LANES; i += LANES) {
            Int4 const clamped = ordered_bits<false>(load_bits(levels + i), one);
            Float4 const raised = load_floats(heads + i) + floats_of(clamped);
            store_bits(pressures + i,
                       ordered_bits<true>(load_bits(pressures + i), bits_of(raised)));
        }
        for (; i < last; ++i)
            pressures[i] = compute_pressure_value_<phase>(pressures[i], levels[i], heads[i], false);
    } else {
        auto const* openMasks = scratch.openMasks.data();
        for (; last - i >= LANES; i += LANES) {
            Int4 const clamped = ordered_bits<false>(load_bits(levels + i), one);
            Int4 const raised = ordered_bits<true>(load_bits(pressures + i), clamped);
            Int4 const open = load_bits(openMasks + i);
            store_bits(pressures + i, raised ^ ((raised ^ clamped) & open));
        }
        for (; i < last; ++i)
            pressures[i] =
                compute_pressure_value_<phase>(pressures[i], levels[i], 0.0f, openMasks[i] != 0);
    }
}

template <liquid_id_type LiquidId>
template <typename LiquidCellEngine<LiquidId>::PressurePhase phase>
std::expected<void, StarException> LiquidCellEngine<LiquidId>::pressure_phase_() {
    constexpr bool APPLY = phase == PressurePhase::Apply;
    auto& scratch = pressureScratch_;
    scratch.clear();
    auto const count = currentActiveCells_.size();
    bool const parallel = batches_.parallel(count, pressureGrain_);
    if (parallel)
        scratch.reserve(count);
    auto flush = [&]() -> std::expected<void, StarException> {
        if (!scratch.pressures.empty()) {
            auto result = batches_.run(scratch.pressures.size(), pressureGrain_,
                                       [&](std::size_t first, std::size_t last,
                                           std::size_t) -> std::expected<void, StarException> {
                                           compute_pressure_range_<phase>(scratch, first, last);
                                           return {};
                                       });
            if (!result)
                return result;
            for (std::size_t sample = 0; sample < scratch.pressures.size(); ++sample)
                set_pressure_(scratch.pressures[sample],
                              currentActiveCells_[scratch.indices[sample]].get());
        }
        scratch.clear();
        return {};
    };

    for (std::size_t i = 0; i < count; ++i) {
        auto& cell = currentActiveCells_[i].get();
        if constexpr (APPLY) {
            if (!cell.liquid || cell.sourceCell)
                continue;
            auto top = adjacent_cell_(cell, Adjacency::Top);
            if (!top) {
                if (auto prefix = flush(); !prefix)
                    return prefix;
                return std::unexpected(std::move(top.error()));
            }
            if (!*top || cell.liquid != (*top)->get().liquid)
                continue;
            auto const& above = (*top)->get();
            // Active cells are sorted bottom-up. A custom vertical wrap can
            // point back into the prefix, whose pressure must be visible first.
            if (above.position[1] <= cell.position[1] && !scratch.pressures.empty()) {
                if (auto prefix = flush(); !prefix)
                    return prefix;
            }
            if (parallel) {
                scratch.indices.push_back(i);
                scratch.pressures.push_back(cell.pressure);
                scratch.levels.push_back(above.level);
                scratch.heads.push_back(above.pressure);
            } else {
                set_pressure_(compute_pressure_value_<phase>(cell.pressure, above.level,
                                                             above.pressure, false),
                              cell);
            }
        } else {
            auto top = adjacent_cell_(cell, Adjacency::Top);
            if (!top) {
                if (auto prefix = flush(); !prefix)
                    return prefix;
                return std::unexpected(std::move(top.error()));
            }
            bool const open = *top && !(*top)->get().liquid;
            // set_pressure_ ignores source and empty cells; retain the top read
            // above for identical error timing without queueing a dead sample.
            if (!cell.liquid || cell.sourceCell)
                continue;
            if (parallel) {
                scratch.indices.push_back(i);
                scratch.pressures.push_back(cell.pressure);
                scratch.levels.push_back(cell.level);
                scratch.openMasks.push_back(open ? -1 : 0);
            } else {
                set_pressure_(compute_pressure_value_<phase>(cell.pressure, cell.level, 0.0f, open),
                              cell);
            }
        }
    }
    return flush();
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
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::finish_physics_() {
    // Contacts describe this physical step, not a work queue for a later world state.
    HashSet<std::tuple<Vec2I, LiquidId, Vec2I, LiquidId>> interactions;
    HashSet<std::tuple<Vec2I, LiquidId, Vec2I>> collisions;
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
                collisions.add(std::make_tuple(selfCell.position, *selfCell.liquid, adjacentPos));

            } else if (targetCell->get().liquid && *targetCell->get().liquid != *selfCell.liquid) {
                if (targetCell->get().level <= engineParameters_.interactTransformationLevel ||
                    selfCell.level <= engineParameters_.interactTransformationLevel) {
                    if (selfCell.level > targetCell->get().level)
                        targetCell->get().liquid = selfCell.liquid;
                    else
                        selfCell.liquid = targetCell->get().liquid;
                } else {
                    // Make sure to add the point pair in a predictable order so that any
                    // combination of Vec2I points will be unique in the interaction set.
                    if (selfCell.position < targetCell->get().position)
                        interactions.add(std::make_tuple(selfCell.position, *selfCell.liquid,
                                                         targetCell->get().position,
                                                         *targetCell->get().liquid));
                    else
                        interactions.add(std::make_tuple(targetCell->get().position,
                                                         *targetCell->get().liquid,
                                                         selfCell.position, *selfCell.liquid));
                }
            }
        }
    }
    if (auto written = write_flows_(); !written)
        return written;
    for (auto const& [a, aLiquid, b, bLiquid] : interactions) {
        if (auto applied = cellWorld_->liquid_interaction(a, aLiquid, b, bLiquid); !applied)
            return applied;
    }
    for (auto const& [pos, liquid, collision] : collisions) {
        if (auto applied = cellWorld_->liquid_collision(pos, liquid, collision); !applied)
            return applied;
    }
    return {};
}

template <liquid_id_type LiquidId>
[[nodiscard]] std::expected<void, StarException> LiquidCellEngine<LiquidId>::write_flows_() {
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
    return {};
}

template <liquid_id_type LiquidId>
template <typename Profile, typename Reader>
std::expected<void, StarException> LiquidCellEngine<LiquidId>::activate_(Profile&& profile,
                                                                         Reader&& reader) {
    if (nextActiveCells_.empty()) {
        // An empty scan retires the previous halo's bucket order, including
        // after an activation that read only dry cells.
        nextWorkingBucketCount_ = 0;
    } else if (auto result = scan_pending_(profile, reader); !result) {
        return result;
    }

    Star::erase_if(activeCells_, [](auto const& p) { return p.second.empty(); });
    Star::erase_if(unlimitedActiveCells_,
                   [this](auto const& p) { return !activeCells_.contains(p.first); });
    return {};
}

template <liquid_id_type LiquidId>
template <typename Profile, typename Reader>
std::expected<void, StarException> LiquidCellEngine<LiquidId>::scan_pending_(Profile& profile,
                                                                             Reader& reader) {
    constexpr bool PROFILE = !std::is_same_v<Profile, std::nullptr_t>;
    // Callbacks may have replaced a cell. Read fresh ids, once per canonical
    // location, without keeping this phase's arena or physical state alive.
    std::pmr::monotonic_buffer_resource storage;
    // Activation probes each grid point and its four neighbors. Keep nearby
    // rows in nearby buckets instead of scattering each neighbor separately.
    // Only membership is observed here; preserve the normal bucket growth for
    // the next physical write pass, whose iteration order IS observable.
    struct GridHash {
        std::size_t operator()(Vec2I const& p) const noexcept {
            return static_cast<std::size_t>(p[0]) * 0x9e3779b1u + static_cast<std::size_t>(p[1]);
        }
    };
    std::pmr::unordered_set<Vec2I, GridHash> visited(&storage);
    // A newly loaded sector queues every cell. Track input probes and canonical
    // reads separately: a wrapped neighbor can be read before its own probe.
    queuedRegion_ = RectI::null();
    auto pending = std::exchange(nextActiveCells_, {});
    struct Block {
        std::uint64_t probes = 0;
        std::uint64_t reads = 0;
    };
    std::pmr::vector<Block> seen(&storage);
    std::size_t gridReads = 0;
    Vec2I origin;
    std::size_t columns = 0;
    std::size_t height = 0;
    if (pending.size() >= 4096) {
        auto bounds = RectI::null();
        for (auto const& p : pending)
            bounds.combine(p);
        origin = bounds.min();
        auto width = std::int64_t(bounds.x_max()) - origin[0] + 3;
        auto rows = std::int64_t(bounds.y_max()) - origin[1] + 3;
        // Pack columns without padding, including a one-cell halo. Distant
        // islands continue to use the sparse set, not a world-sized bitmap.
        if (std::uint64_t(width) <= pending.size() * 4 / std::uint64_t(rows)) {
            columns = std::size_t(width);
            height = std::size_t(rows);
            seen.resize((columns * height + 63) / 64);
        }
    }
    auto saveBuckets = [&] {
        if constexpr (PROFILE)
            profile.begin_index();
        // Only membership matters during the scan. Insert the actual in-grid
        // keys until the current buckets can hold all distinct reads, even
        // on failure. Insertion within max_load_factor cannot rehash; the
        // remaining nodes would only be allocated and immediately destroyed.
        auto const reads = visited.size() + gridReads;
        bool const dense = gridReads >= 4096 && visited.empty();
        if (dense && reads == lastDenseReads_) {
            nextWorkingBucketCount_ = lastDenseBuckets_;
            if constexpr (PROFILE)
                profile.end_index();
            return;
        }
        for (std::size_t i = 0; i < seen.size(); ++i) {
            if (!visited.empty() && visited.bucket_count() >= reads)
                break;
            for (auto bits = seen[i].reads; bits; bits &= bits - 1) {
                auto index = i * 64 + std::countr_zero(bits);
                visited.insert(
                    Vec2I{int(std::int64_t(origin[0]) + std::int64_t(index / height) - 1),
                          int(std::int64_t(origin[1]) + std::int64_t(index % height) - 1)});
            }
        }
        nextWorkingBucketCount_ = visited.empty() ? 0 : visited.bucket_count();
        if (dense) {
            lastDenseReads_ = reads;
            lastDenseBuckets_ = nextWorkingBucketCount_;
        }
        if constexpr (PROFILE)
            profile.end_index();
    };
    auto mark = [](std::uint64_t& word, std::size_t index) {
        auto bit = std::uint64_t{1} << (index % 64);
        auto old = word;
        word |= bit;
        return !(old & bit);
    };
    auto visit = [&](Vec2I const& p, std::size_t index) -> std::expected<void, StarException> {
        auto position = [&] {
            if constexpr (std::is_same_v<Reader, std::nullptr_t>)
                return cellWorld_->unique_location(p);
            else
                return reader.unique_location(p);
        }();
        if (height && position != p) {
            auto x = std::uint32_t(position[0]) - std::uint32_t(origin[0]) + 1;
            auto y = std::uint32_t(position[1]) - std::uint32_t(origin[1]) + 1;
            index = x < columns && y < height ? x * height + y : columns * height;
        }
        if (index < columns * height) {
            if (!mark(seen[index / 64].reads, index))
                return {};
            ++gridReads;
        } else if (!visited.insert(position).second) {
            return {};
        }
        if constexpr (PROFILE)
            profile.begin_read();
        std::optional<LiquidId> liquid;
        if constexpr (std::is_same_v<Reader, std::nullptr_t>) {
            auto data = cellWorld_->cell(position);
            if constexpr (PROFILE)
                profile.end_read();
            if (!data) {
                saveBuckets();
                return std::unexpected(std::move(data.error()));
            }
            if (auto flow = std::get_if<CellularLiquidFlowCell<LiquidId>>(&*data))
                liquid = std::move(flow->liquid);
            else if (auto source = std::get_if<CellularLiquidSourceCell<LiquidId>>(&*data))
                liquid = std::move(source->liquid);
        } else {
            auto id = reader.liquid(position);
            if constexpr (PROFILE)
                profile.end_read();
            if (!id) {
                saveBuckets();
                return std::unexpected(std::move(id.error()));
            }
            liquid = *id;
        }
        if (liquid && activeCells_[*liquid].add(position)) {
            auto unlimited = unlimitedActiveCells_.find(*liquid);
            if (unlimited != unlimitedActiveCells_.end() &&
                in_no_processing_limit_region_(position))
                unlimited->second.add(position);
        }
        return {};
    };
    if (height) {
        // Compute the halo address once. Reject duplicate probes before
        // constructing coordinates or invoking the world's wrap function.
        for (auto const& c : pending) {
            auto x = std::uint32_t(c[0]) - std::uint32_t(origin[0]) + 1;
            auto y = std::uint32_t(c[1]) - std::uint32_t(origin[1]) + 1;
            auto center = x * height + y;
            if (mark(seen[center / 64].probes, center)) {
                if (auto result = visit(c, center); !result)
                    return result;
            }
            std::array neighbors{center - height, center + height, center - 1, center + 1};
            for (std::size_t j = 0; j < neighbors.size(); ++j) {
                auto index = neighbors[j];
                if (mark(seen[index / 64].probes, index)) {
                    if (auto result = visit(c + OFFSETS[j], index); !result)
                        return result;
                }
            }
        }
    } else {
        for (auto const& c : pending) {
            if (auto result = visit(c, 0); !result)
                return result;
            for (auto const& offset : OFFSETS)
                if (auto result = visit(c + offset, 0); !result)
                    return result;
        }
    }
    saveBuckets();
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
