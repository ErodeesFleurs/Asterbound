module;
import std;
import star.format;
import star.json;
import star.lua_animation_component;
import star.message_types;
import star.string;
import star.vector;

namespace Star {

class Root;
class Player;
class World;
class DeploymentConfig;
class RenderCallback;

class PlayerDeployment {
public:
    // The shared PlayerConfig that owns config must outlive this component.
    PlayerDeployment(Root& root, DeploymentConfig const& config);

    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& disk_store);
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;

    [[nodiscard]] std::expected<bool, StarException> can_deploy();
    void set_deploying(bool deploying);
    bool is_deploying() const;
    bool is_deployed() const;

    [[nodiscard]] std::expected<void, StarException> init(Player& player, World& world);
    [[nodiscard]] std::expected<void, StarException> uninit();

    [[nodiscard]] std::expected<void, StarException> teleport_out();
    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool local_message,
                                                        JsonArray const& args = {});
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& render_callback, Vec2F const& position);

    [[nodiscard]] std::expected<void, StarException> render(RenderCallback& render_callback,
                                                            Vec2F const& position);

    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& render_callback);
private:
    DeploymentConfig const& m_config;

    bool m_deploying = false;
    bool m_deployed = false;
    LuaDeploymentScript m_script_component;
};

}  // namespace Star

export module star.player_deployment;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::PlayerDeployment;
}  // namespace Star
