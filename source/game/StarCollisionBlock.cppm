module;

import star.poly;
import star.format;
import std;
import star.list;
import star.bi_map;

import star.vector;
import star.rect;
import star.algorithm;
namespace Star {

enum class CollisionKind : std::uint8_t {
    // Special collision block that is used for unloaded / un-generated tiles.
    // Collides the same as "Block", but does not tile with it.
    Null,
    None,
    Platform,
    Dynamic,
    Slippery,
    Block
};

enum class TileCollisionOverride : std::uint8_t { None, Empty, Platform, Block };

inline CollisionKind collision_kind_from_override(TileCollisionOverride const& over) {
    switch (over) {
        case TileCollisionOverride::Empty:
            return CollisionKind::None;
        case TileCollisionOverride::Platform:
            return CollisionKind::Platform;
        case TileCollisionOverride::Block:
            return CollisionKind::Block;
        default:
            return CollisionKind::Null;
    }
}

class CollisionSet {
public:
    CollisionSet();
    CollisionSet(std::initializer_list<CollisionKind> kinds);

    void insert(CollisionKind kind);
    void remove(CollisionKind kind);
    bool contains(CollisionKind kind) const;
private:
    static std::uint8_t kind_bit_(CollisionKind kind);

    std::uint8_t kinds_;
};

// The default CollisionSet consists of Null, Slippery, Dynamic and Block
extern CollisionSet const DEFAULT_COLLISION_SET;

// Defines what can be "blocks" e.g. for tile rendering: Block and Slippery
extern CollisionSet const BLOCK_COLLISION_SET;

inline constexpr auto TILE_COLLISION_OVERRIDE_NAMES =
    sorted_enum_names(std::to_array<std::pair<TileCollisionOverride, std::string_view>>(
        {{TileCollisionOverride::None, "None"},
         {TileCollisionOverride::Empty, "Empty"},
         {TileCollisionOverride::Platform, "Platform"},
         {TileCollisionOverride::Block, "Block"}}));

inline constexpr auto COLLISION_KIND_NAMES =
    sorted_enum_names(std::to_array<std::pair<CollisionKind, std::string_view>>(
        {{CollisionKind::Null, "Null"},
         {CollisionKind::None, "None"},
         {CollisionKind::Platform, "Platform"},
         {CollisionKind::Dynamic, "Dynamic"},
         {CollisionKind::Slippery, "Slippery"},
         {CollisionKind::Block, "Block"}}));

bool is_colliding(CollisionKind kind, CollisionSet const& collisionSet);
bool is_solid_colliding(CollisionKind kind);

// Returns the highest priority collision kind, where Block > Slippery >
// Dynamic > Platform > None > Null
CollisionKind max_collision(CollisionKind first, CollisionKind second);

struct CollisionBlock {
    // Make a null collision block for the given space.
    static CollisionBlock null_block(Vec2I const& space);

    CollisionKind kind;
    Vec2I space;
    PolyF poly;
    RectF polyBounds;
};

inline CollisionSet::CollisionSet() : kinds_(0) {}

inline CollisionSet::CollisionSet(std::initializer_list<CollisionKind> kinds) : CollisionSet() {
    for (auto kind : kinds) {
        insert(kind);
    }
}

inline void CollisionSet::insert(CollisionKind kind) {
    kinds_ = kinds_ | kind_bit_(kind);
}

inline void CollisionSet::remove(CollisionKind kind) {
    kinds_ = kinds_ & ~kind_bit_(kind);
}

inline bool CollisionSet::contains(CollisionKind kind) const {
    return kinds_ & kind_bit_(kind);
}

inline std::uint8_t CollisionSet::kind_bit_(CollisionKind kind) {
    return 1 << (static_cast<std::uint8_t>(kind) + 1);
}

inline bool is_colliding(CollisionKind kind, CollisionSet const& collisionSet) {
    return collisionSet.contains(kind);
}

inline bool is_solid_colliding(CollisionKind kind) {
    return is_colliding(kind, DEFAULT_COLLISION_SET);
}

inline CollisionKind max_collision(CollisionKind first, CollisionKind second) {
    return std::max(first, second);
}

inline CollisionBlock CollisionBlock::null_block(Vec2I const& space) {
    Vec2F const origin(space);
    return {CollisionKind::Null,
            space,
            {origin + Vec2F(0, 0), origin + Vec2F(1, 0), origin + Vec2F(1, 1),
             origin + Vec2F(0, 1)},
            RectF::with_size(origin, Vec2F(1, 1))};
}

}  // namespace Star

export module star.collision_block;

export namespace Star {
using ::Star::CollisionKind;
using ::Star::TileCollisionOverride;
using ::Star::collision_kind_from_override;
using ::Star::CollisionSet;
using ::Star::DEFAULT_COLLISION_SET;
using ::Star::BLOCK_COLLISION_SET;
using ::Star::TILE_COLLISION_OVERRIDE_NAMES;
using ::Star::COLLISION_KIND_NAMES;
using ::Star::is_colliding;
using ::Star::is_solid_colliding;
using ::Star::max_collision;
using ::Star::CollisionBlock;
}  // namespace Star
