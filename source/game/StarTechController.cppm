module;
import star.format;
import std;
import star.lua;
import star.json;
import star.net_compatibility;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.vector;
import star.audio;
import star.map;
import star.set;

import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.lua_components;
import star.lua_actor_movement_component;

import star.tech_database;

import star.game_types;
import star.message_types;
import star.net_element;
import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_dynamic_group;
import star.net_element_group;

namespace Star {

class Root;

class StatusController;
class Entity;
class ActorMovementController;

// Class that acts as a movement controller for the parent entity that supports
// a variety scriptable "Tech" that the entity can use that affect movement,
// physics, sounds, particles, damage regions, etc.  Network capable, and all
// flags are sensibly set on both the client and server.
class TechController : public NetElementGroup {
public:
    enum class ParentState { Stand, Fly, Fall, Sit, Lay, Duck, Walk, Run, Swim, SwimIdle };
    inline static constexpr auto PARENT_STATE_NAMES =
        sorted_enum_names(std::to_array<std::pair<ParentState, std::string_view>>({
            {ParentState::Stand, "Stand"},
            {ParentState::Fly, "Fly"},
            {ParentState::Fall, "Fall"},
            {ParentState::Sit, "Sit"},
            {ParentState::Lay, "Lay"},
            {ParentState::Duck, "Duck"},
            {ParentState::Walk, "Walk"},
            {ParentState::Run, "Run"},
            {ParentState::Swim, "Swim"},
            {ParentState::SwimIdle, "SwimIdle"},
        }));

    [[nodiscard]] static std::expected<std::shared_ptr<TechController>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<Json, StarException> disk_store();
    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& store);

    [[nodiscard]] std::expected<void, StarException>
    init(Entity& parentEntity, ActorMovementController& movementController,
         StatusController& statusController);
    [[nodiscard]] std::expected<void, StarException> uninit();

    [[nodiscard]] std::expected<void, StarException>
    sync_equipped_tech(HashMap<TechType, String> const& equipped);
    [[nodiscard]] std::expected<void, StarException> reload_tech();

    bool tech_overridden() const;
    [[nodiscard]] std::expected<void, StarException>
    set_override_tech(StringList const& techModules);
    [[nodiscard]] std::expected<void, StarException> clear_override_tech();

    void set_should_run(bool shouldRun);

    void begin_primary_fire();
    void begin_alt_fire();
    void end_primary_fire();
    void end_alt_fire();

    void move_up();
    void move_down();
    void move_left();
    void move_right();
    void jump();
    void special(int specialKey);
    void reset_moves();

    void set_aim_position(Vec2F const& aimPosition);

    [[nodiscard]] std::expected<void, StarException> tick_master(float dt);
    [[nodiscard]] std::expected<void, StarException> tick_slave(float dt);

    std::optional<ParentState> parent_state() const;
    DirectivesGroup const& parent_directives() const;
    Vec2F parent_offset() const;
    bool tool_usage_suppressed() const;

    bool parent_hidden() const;

    struct LayeredDrawables {
        List<Drawable> back;
        List<Drawable> front;
    };
    [[nodiscard]] std::expected<LayeredDrawables, StarException>
    layered_drawables(float interpolation = 1.0f) const;

    [[nodiscard]] std::expected<void, StarException>
    append_light_sources(List<LightSource>& lights, float interpolation = 1.0f) const;

    List<std::shared_ptr<AudioInstance>> pull_new_audios();
    List<Particle> pull_new_particles();

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args = {});
private:
    explicit TechController(Root& root);
    Root& root_;
    struct TechAnimator : public NetElement {
        TechAnimator(Root& root);
        [[nodiscard]] static std::expected<std::shared_ptr<TechAnimator>, StarException>
        create(Root& root, std::optional<String> animationConfig = {});

        void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>>
                                  version = std::nullopt) override;

        [[nodiscard]] std::expected<void, StarException>
        net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
        [[nodiscard]] std::expected<void, StarException>
        net_load(DataStream& ds, NetCompatibilityRules rules) override;

        [[nodiscard]] std::expected<void, StarException>
        enable_net_interpolation(float extrapolationHint = 0.0f) override;
        [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
        [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

        [[nodiscard]] std::expected<bool, StarException>
        write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                        NetCompatibilityRules rules = {}) const override;
        [[nodiscard]] std::expected<void, StarException>
        read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                       NetCompatibilityRules rules = {}) override;
        [[nodiscard]] std::expected<void, StarException>
        blank_net_delta(float interpolationTime) override;

        // If setting invisible, stops all playing audio
        void set_visible(bool visible);
        bool is_visible() const;

        Root& root;
        std::optional<String> animationConfig;
        std::shared_ptr<NetworkedAnimator> animator;
        NetworkedAnimator::DynamicTarget dynamicTarget;
        NetElementBool visible;
        NetElementGroup netGroup;
    };

    using TechAnimatorGroup = NetElementDynamicGroup<TechAnimator>;

    struct TechModule {
        TechModule(Root& root, String const& techName, Json const& techParameters)
            : name(techName),
              parameters(techParameters),
              scriptComponent(root) {}

        String name;
        Json parameters;
        LuaActorScript scriptComponent;
        bool visible = true;
        bool toolUsageSuppressed = false;
        Directives parentDirectives;
        TechAnimatorGroup::ElementId animatorId = TechAnimatorGroup::NULL_ELEMENT_ID;
    };

    struct PreparedTechModules {
        LinkedList<TechModule> modules;
        List<std::shared_ptr<TechAnimator>> animators;
    };

    template <std::ranges::input_range Names>
    requires std::convertible_to<std::ranges::range_reference_t<Names>, String const&>
    [[nodiscard]] std::expected<void, StarException> load_tech_names_(Names&& names);

    [[nodiscard]] std::expected<void, StarException>
    prepare_tech_module_(PreparedTechModules& prepared, TechDatabase const& database,
                         String const& name, JsonObject storage);
    [[nodiscard]] std::expected<void, StarException>
    install_tech_modules_(PreparedTechModules&& prepared, bool initializeScripts);

    [[nodiscard]] std::expected<void, StarException> unload_module_(TechModule& techModule);
    [[nodiscard]] std::expected<void, StarException> unload_modules_();

    [[nodiscard]] std::expected<void, StarException> initialize_modules_();

    [[nodiscard]] std::expected<void, StarException> update_animators_(float dt);

    [[nodiscard]] std::expected<LuaCallbacks, StarException>
    make_tech_callbacks_(TechModule& techModule);

    std::optional<StringList> overriddenTech_;
    bool techSyncPending_ = false;
    bool switchingTech_ = false;
    LinkedList<TechModule> techModules_;
    TechAnimatorGroup techAnimators_;

    std::optional<std::reference_wrapper<Entity>> parentEntity_;
    std::optional<std::reference_wrapper<ActorMovementController>> movementController_;
    std::optional<std::reference_wrapper<StatusController>> statusController_;

    enum MoveFlag : unsigned {
        MOVE_RUN = 1u << 0,
        MOVE_UP = 1u << 1,
        MOVE_DOWN = 1u << 2,
        MOVE_LEFT = 1u << 3,
        MOVE_RIGHT = 1u << 4,
        MOVE_JUMP = 1u << 5,
        MOVE_SPECIAL_1 = 1u << 6,
        MOVE_SPECIAL_2 = 1u << 7,
        MOVE_SPECIAL_3 = 1u << 8,
        MOVE_PRIMARY_FIRE = 1u << 9,
        MOVE_ALT_FIRE = 1u << 10,
    };
    unsigned transientMoves_ = 0;
    unsigned heldFire_ = 0;

    Vec2F aimPosition_;

    NetElementData<std::optional<ParentState>> parentState_;
    NetElementData<DirectivesGroup> parentDirectives_;
    NetElementFloat xParentOffset_;
    NetElementFloat yParentOffset_;
    NetElementBool parentHidden_;
    NetElementBool toolUsageSuppressed_;
};

}  // namespace Star

export module star.tech_controller;

export namespace Star {
using ::Star::TechController;
using ::Star::StatusController;
}  // namespace Star
