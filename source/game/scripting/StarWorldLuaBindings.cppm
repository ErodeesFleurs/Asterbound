module;
import std;
import star.format;
import star.lua;
import star.vector;
import star.entity_rendering_types;

namespace Star {
class World;
class SpatialLogger;
class Entity;
class MovementController;
class Player;
class WorldClient;

namespace lua_bindings {
// Borrows the active frame only during synchronous UI drawing.
class RenderPositionScope {
public:
    RenderPositionScope(WorldClient const* world, Player* player, PresentationContext presentation);
    ~RenderPositionScope();
    RenderPositionScope(RenderPositionScope const&) = delete;
    RenderPositionScope& operator=(RenderPositionScope const&) = delete;

    static Vec2F position(Entity const& entity);
    static Vec2F position(MovementController const& controller);

private:
    RenderPositionScope const* previous_;
    WorldClient const* world_;
    Player* player_;
    PresentationContext presentation_;
};
// The script domain's debug sink and the target world must outlive the callbacks.
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_world_thread_callbacks(SpatialLogger& debug, World& world);
[[nodiscard]] std::expected<LuaCallbacks, StarException> make_world_callbacks(SpatialLogger& debug,
                                                                              World& world);
// Only the main script can spawn projectiles. An observing owner must outlive its callbacks.
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_world_callbacks(World& world, LuaCallbacks callbacks,
                     std::optional<std::reference_wrapper<std::uint64_t>> projectileRevision = {});
}  // namespace lua_bindings
}  // namespace Star

export module star.world_lua_bindings;

export namespace Star::lua_bindings {
using ::Star::lua_bindings::RenderPositionScope;
using ::Star::lua_bindings::make_world_thread_callbacks;
using ::Star::lua_bindings::make_world_callbacks;
}  // namespace Star::lua_bindings
