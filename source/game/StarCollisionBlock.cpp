import star.format;
import std;
import star.list;
import star.bi_map;
import star.collision_block;

namespace Star {

extern CollisionSet const DEFAULT_COLLISION_SET({CollisionKind::Null, CollisionKind::Slippery,
                                                 CollisionKind::Dynamic, CollisionKind::Block});
extern CollisionSet const BLOCK_COLLISION_SET({CollisionKind::Block, CollisionKind::Slippery});

}  // namespace Star
