module;

import star.list;
import star.format;
import star.collision_block;
import star.multi_array;

import std;

import star.vector;
import star.rect;
namespace Star {

// Turns cell geometry into "smoothed" polygonal geometry.  Used by World to
// generate ramps and slopes based on tiles.
class CollisionGenerator {
public:
    // The maximum number of spaces away from a block that can influence the
    // collision geometry of a given block.
    static constexpr int BLOCK_INFLUENCE_RADIUS = 2;

    // Only marching masks 13 and 14 can emit two solids. Both require the
    // current tile to be solid (bit 8). A platform can instead have at most
    // one marching polygon and two platform segments at its generation space.
    static constexpr std::size_t MAXIMUM_COLLISIONS_PER_SPACE = 3;

    // Callback function to tell what kind of collision geometry is in a cell.
    // Will be called up to block_influence_radius outside of the given query
    // region.
    using CollisionKindAccessor =
        std::function<std::expected<CollisionKind, StarException>(int, int)>;

    void init(CollisionKindAccessor accessor);

    // Get collision geometry for the given block region.
    [[nodiscard]] std::expected<List<CollisionBlock>, StarException>
    get_blocks(RectI const& region) const;
private:
    void append_platforms_(List<CollisionBlock>& output, RectI const& region) const;
    void append_marching_squares_(List<CollisionBlock>& output, RectI const& region) const;

    [[nodiscard]] std::expected<void, StarException>
    populate_collision_buffer_(RectI const& region) const;
    CollisionKind collision_kind_(int x, int y) const;

    CollisionKindAccessor accessor_;

    mutable Vec2I bufferCorner_;
    mutable MultiArray<CollisionKind, 2> collisionBuffer_;
};

}  // namespace Star

export module star.collision_generator;

export namespace Star {
using ::Star::CollisionGenerator;
}
