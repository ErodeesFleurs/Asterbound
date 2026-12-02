module;
import std;
import star.byte_array;
import star.entity;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.lua;
import star.lua_components;
import star.message_types;
import star.net_compatibility;
import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_system;
import star.rect;
import star.scripted_entity;
import star.string;
import star.type_identity;
import star.vector;

namespace Star {
class Root;

class BehaviorState;

class Stagehand : public virtual ScriptedEntity {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    enum class ConfigSource { Local, Network };
public:
    Stagehand(ConstructionKey, Root& root);

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Stagehand, ScriptedEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Stagehand>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<Stagehand>, StarException>
    create(Root& root, Json config);
    [[nodiscard]] static std::expected<std::shared_ptr<Stagehand>, StarException>
    create(Root& root, ByteArray const& store_data, NetCompatibilityRules rules = {});

    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules = {}) const;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entity_id,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    EntityType entity_type() const override;

    void set_position(Vec2F const& position);

    Vec2F position() const override;

    RectF meta_bound_box() const override;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t from_version = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolation_time = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<String, StarException> name() const override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t current_step) override;

    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;

    ClientEntityMode client_entity_mode() const override;

    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& function, LuaVariadic<LuaValue> const& args) override;
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    eval_script(String const& code) override;

    [[nodiscard]] std::expected<String, StarException> type_name() const;

    [[nodiscard]] std::expected<Json, StarException> config_value(String const& name,
                                                                  Json const& def = Json()) const;

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sending_connection,
                                                        String const& message,
                                                        JsonArray const& args) override;

    using Entity::set_unique_id;
private:
    [[nodiscard]] static std::expected<std::shared_ptr<Stagehand>, StarException>
    create_from_config(Root& root, Json&& config, ConfigSource source);
    [[nodiscard]] std::expected<void, StarException> read_config();

    struct ScriptHost final : LuaStoredEntityScript {
        using LuaStoredEntityScript::LuaStoredEntityScript;
        using LuaStoredEntityScript::take_saved_storage;
        using LuaBaseComponent::take_scripts;

        List<std::shared_ptr<BehaviorState>> behaviors;
    protected:
        [[nodiscard]] std::expected<void, StarException> context_shutdown() override;
    };

    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_stagehand_callbacks();
    [[nodiscard]] std::expected<void, StarException> init_script(World& world);
    [[nodiscard]] std::expected<void, StarException> finish_script_uninit();

    template <typename Function>
    requires std::invocable<Function&> &&
             std::same_as<typename std::invoke_result_t<Function&>::error_type, StarException>
    [[nodiscard]] auto run_script(Function&& function) -> std::invoke_result_t<Function&>;

    Json m_config;

    RectF m_bound_box;

    bool m_dead = false;

    ClientEntityMode m_client_entity_mode;

    NetElementTopGroup m_net_group;

    NetElementFloat m_x_position;
    NetElementFloat m_y_position;

    NetElementData<std::optional<String>> m_unique_id_net_state;

    bool m_scripted = false;
    StringList m_scripts;
    unsigned m_script_delta = 5;
    std::optional<JsonObject> m_script_storage;
    std::optional<ScriptHost> m_script;
    bool m_executing_script = false;
    bool m_script_uninit_pending = false;
};

}  // namespace Star

export module star.stagehand;

export namespace Star {
using ::Star::Stagehand;
using ::Star::BehaviorState;
}  // namespace Star
