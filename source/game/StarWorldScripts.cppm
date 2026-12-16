module;
import std;
import star.format;
import star.lua;
import star.string;

namespace Star {
class LuaRoot;
class LuaEntityScript;

class WorldScripts final {
public:
    WorldScripts() = default;
    WorldScripts(WorldScripts const&) = delete;
    WorldScripts& operator=(WorldScripts const&) = delete;

    // The main client borrows its universe's VM through shared ownership;
    // server and headless worlds create their own. Contexts retire before it.
    std::shared_ptr<LuaRoot> lua;
    StringMap<LuaCallbacks> callbacks;
    StringMap<std::shared_ptr<LuaEntityScript>> contexts;

    std::shared_ptr<LuaEntityScript> find(String const& name) const;
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    // Keep the registry available through the last uninit hook. The owner
    // combines errors with the other teardown phases in its original order.
    template <typename Record>
    void uninit(Record&& record) {
        for (auto const& entry : contexts)
            record(stop_(*entry.second));
        contexts.clear();
    }
private:
    static std::expected<void, StarException> stop_(LuaEntityScript& script);
};
}  // namespace Star

export module star.world_scripts;
export namespace Star {
using ::Star::WorldScripts;
}  // namespace Star
