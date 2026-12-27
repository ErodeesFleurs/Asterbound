module;
import std;
import star.format;
import star.lua;
import star.vector;
import star.world_camera;

namespace Star {
class World;
class SpatialLogger;
class Entity;
class MovementController;
class Player;
class WorldClient;
struct WorldFrameView;

namespace lua_bindings {
// Only synchronous gameplay drawing can observe the borrowed frame.
class RenderFrameScope {
public:
    RenderFrameScope(WorldFrameView const& view, std::shared_ptr<WorldClient> const& world,
                     std::shared_ptr<Player> const& player);
    ~RenderFrameScope();
    RenderFrameScope(RenderFrameScope const&) = delete;
    RenderFrameScope& operator=(RenderFrameScope const&) = delete;

    static double time();
    static double delta();
    static float interpolation();
    static WorldCamera const& camera(WorldCamera const& live);
    static Vec2F position(Entity const& entity);
    static Vec2F position(MovementController const& controller);

private:
    RenderFrameScope const* previous_;
    WorldFrameView const& view_;
    WorldCamera camera_;
    WorldClient const* world_;
    Player* player_;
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
using ::Star::lua_bindings::RenderFrameScope;
using ::Star::lua_bindings::make_world_thread_callbacks;
using ::Star::lua_bindings::make_world_callbacks;
}  // namespace Star::lua_bindings
