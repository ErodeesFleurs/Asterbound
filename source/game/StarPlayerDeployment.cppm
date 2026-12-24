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

    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& diskStore);
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;

    [[nodiscard]] std::expected<bool, StarException> can_deploy();
    void set_deploying(bool deploying);
    bool is_deploying() const;
    bool is_deployed() const;

    [[nodiscard]] std::expected<void, StarException> init(Player& player, World& world);
    [[nodiscard]] std::expected<void, StarException> uninit();

    [[nodiscard]] std::expected<void, StarException> teleport_out();
    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args = {});
    [[nodiscard]] std::expected<void, StarException> update(float dt, Vec2F const& position);

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback, Vec2F const& position);

    [[nodiscard]] std::expected<void, StarException> render(RenderCallback& renderCallback,
                                                            Vec2F const& position);

    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& renderCallback);
private:
    DeploymentConfig const& config_;

    bool deploying_ = false;
    bool deployed_ = false;
    std::optional<Vec2F> scriptPosition_;
    std::optional<Vec2F> originOffset_;
    Vec2F previousOriginOffset_{};
    LuaDeploymentScript scriptComponent_;
};

}  // namespace Star

export module star.player_deployment;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::PlayerDeployment;
}  // namespace Star
