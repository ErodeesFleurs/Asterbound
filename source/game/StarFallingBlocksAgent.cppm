module;
import std;
import star.format;
import star.list;
import star.byte_array;
import star.material_types;
import star.random;
import star.rect;
import star.set;
import star.vector;

namespace Star {
class Root;

enum class BlockMoveResult { Unchanged, Changed };

struct BlockMoveError {
    StarException cause;
    BlockMoveResult result = BlockMoveResult::Unchanged;
};

class FallingBlocksFacade {
public:
    virtual ~FallingBlocksFacade() = default;

    [[nodiscard]] virtual std::expected<FallingBehavior, StarException>
    source_behavior(Vec2I const& pos) = 0;
    [[nodiscard]] virtual std::expected<bool, StarException> target_open(Vec2I const& pos) = 0;
    [[nodiscard]] virtual std::expected<BlockMoveResult, BlockMoveError>
    move_block(Vec2I const& from, Vec2I const& to) = 0;
};

class FallingBlocksAgent {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    FallingBlocksAgent(ConstructionKey, std::shared_ptr<FallingBlocksFacade> facade,
                       std::uint64_t seed, float probability);
    [[nodiscard]] static std::expected<std::shared_ptr<FallingBlocksAgent>, StarException>
    create(Root& root, std::shared_ptr<FallingBlocksFacade> facade);
    [[nodiscard]] static std::expected<std::shared_ptr<FallingBlocksAgent>, StarException>
    create(std::shared_ptr<FallingBlocksFacade> facade, std::uint64_t seed, double probability);

    [[nodiscard]] std::expected<void, StarException> update();

    void visit_location(Vec2I const& location);
    void visit_region(RectI const& region);

    // Opaque deterministic checkpoint of the pending work and internal stream.
    [[nodiscard]] std::expected<ByteArray, StarException> capture_replay_state() const;
    [[nodiscard]] std::expected<void, StarException>
    restore_replay_state(ByteArray const& state);
private:
    void begin_wave_(HashSet<Vec2I>& candidates);
    [[nodiscard]] std::expected<std::optional<Vec2I>, StarException>
    choose_target_(Vec2I const& pos);
    void schedule_change_(Vec2I const& from, Vec2I const& to);

    std::shared_ptr<FallingBlocksFacade> facade_;
    float propagateProbability_;
    HashSet<Vec2I> pending_;
    HashSet<Vec2I> nextWave_;
    List<Vec2I> positions_;
    std::size_t cursor_ = 0;
    std::optional<bool> preferLeft_;
    RandomSource random_;
};

}  // namespace Star

export module star.falling_blocks_agent;

export namespace Star {
using ::Star::BlockMoveResult;
using ::Star::BlockMoveError;
using ::Star::FallingBlocksFacade;
using ::Star::FallingBlocksAgent;
}  // namespace Star
