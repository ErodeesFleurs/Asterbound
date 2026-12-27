module;
import star.format;
import star.game_timers;
import star.json_extra;
import std;
import star.type_identity;
import star.json;
import star.id_map;
import star.random;
import star.periodic;
import star.periodic_function;
import star.casting;
import star.strong_typedef;
import star.set;
import star.color;
import star.lua;
import star.vector;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.audio;
import star.thread;
import star.list;
import star.map;
import star.bi_map;
import star.string;
import star.poly;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ordered_map;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_containers;
import star.net_element_system;

import star.net_compatibility;
import star.byte_array;
namespace Star {
class Root;
class AudioInstance;
class ObjectDatabase;
struct ObjectConfig;
struct ObjectOrientation;
class Object;
}  // namespace Star

import star.lua_root;
import star.lua_components;
import star.lua_animation_component;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.damage_types;
import star.entity_rendering_types;
import star.entity_rendering;

namespace Star {

class Object : public virtual TileEntity,
               public virtual StatusEffectEntity,
               public virtual ScriptedEntity,
               public virtual ChattyEntity,
               public virtual InspectableEntity,
               public virtual WireEntity {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Object, StatusEffectEntity, ScriptedEntity, ChattyEntity, InspectableEntity,
                      WireEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Object>();
    }

    Object(ConstructionKey, Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<Object>, StarException>
    create(Root& rootContext, std::shared_ptr<ObjectConfig const> config,
           Json const& parameters = JsonObject());
    ~Object() override;

    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules = {});

    EntityType entity_type() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;
    std::string_view trace_name() const noexcept override;
    ClientEntityMode client_entity_mode() const override;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<String, StarException> name() const override;
    [[nodiscard]] std::expected<String, StarException> description() const override;

    bool inspectable() const override;
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    inspection_log_name() const override;
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    inspection_description(String const& species) const override;

    [[nodiscard]] std::expected<List<LightSource>, StarException> light_sources() const override;

    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;
    [[nodiscard]] std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<bool, StarException> check_broken() override;

    Vec2I tile_position() const override;

    List<Vec2I> spaces() const override;
    List<MaterialSpace> material_spaces() const override;
    List<Vec2I> roots() const override;

    Direction direction() const;
    void set_direction(Direction direction);

    // Updates tile position and calls updateOrientation
    [[nodiscard]] std::expected<void, StarException> set_tile_position(Vec2I const& pos) override;

    // Find a new valid orientation for the object
    [[nodiscard]] std::expected<void, StarException> update_orientation();
    List<Vec2I> anchor_positions() const;

    [[nodiscard]] virtual std::expected<List<Drawable>, StarException>
    cursor_hint_drawables() const;

    [[nodiscard]] std::expected<String, StarException> short_description() const;
    String category() const;

    virtual std::shared_ptr<ObjectOrientation> current_orientation() const;

    bool can_apply_status_effects() const override;
    [[nodiscard]] std::expected<List<PersistentStatusEffect>, StarException>
    status_effects() const override;
    PolyF status_effect_area() const override;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const override;

    [[nodiscard]] std::expected<std::optional<HitType>, StarException>
    query_hit(DamageSource const& source) const override;
    [[nodiscard]] std::expected<std::optional<PolyF>, StarException> hit_poly() const override;

    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    apply_damage(DamageRequest const& damage) override;

    [[nodiscard]] std::expected<bool, StarException>
    damage_tiles(List<Vec2I> const& position, Vec2F const& sourcePosition,
                 TileDamage const& tileDamage) override;
    [[nodiscard]] std::expected<bool, StarException> can_be_damaged() const override;

    RectF interactive_bound_box() const override;

    bool is_interactive() const override;
    [[nodiscard]] std::expected<InteractAction, StarException>
    interact(InteractRequest const& request) override;
    List<Vec2I> interactive_spaces() const override;

    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& func, LuaVariadic<LuaValue> const& args) override;
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    eval_script(String const& code) override;

    [[nodiscard]] std::expected<Vec2F, StarException> mouth_position() const override;
    [[nodiscard]] std::expected<Vec2F, StarException>
    mouth_position(bool ignoreAdjustments) const override;
    List<ChatAction> pull_pending_chat_actions() override;

    [[nodiscard]] std::expected<void, StarException> break_object(bool smash = true);

    std::size_t node_count(WireDirection direction) const override;
    [[nodiscard]] std::expected<Vec2I, StarException>
    node_position(WireNode wireNode) const override;
    [[nodiscard]] std::expected<List<WireConnection>, StarException>
    connections_for_node(WireNode wireNode) const override;
    [[nodiscard]] std::expected<bool, StarException>
    node_connected(WireNode wireNode) const override;
    [[nodiscard]] std::expected<bool, StarException> node_state(WireNode wireNode) const override;

    [[nodiscard]] std::expected<String, StarException> node_icon(WireNode wireNode) const override;
    [[nodiscard]] std::expected<Color, StarException> node_color(WireNode wireNode) const override;

    [[nodiscard]] std::expected<void, StarException>
    add_node_connection(WireNode wireNode, WireConnection nodeConnection) override;
    [[nodiscard]] std::expected<void, StarException>
    remove_node_connection(WireNode wireNode, WireConnection nodeConnection) override;

    [[nodiscard]] std::expected<void, StarException>
    evaluate(WireCoordinator& coordinator) override;

    [[nodiscard]] QuestOfferSnapshot offered_quests() const noexcept override;
    [[nodiscard]] std::expected<StringSet, StarException> turn_in_quests() const override;
    [[nodiscard]] std::expected<Vec2F, StarException> quest_indicator_position() const override;

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sendingConnection,
                                                        String const& message,
                                                        JsonArray const& args = {}) override;

    // Check, in order, the passed in object parameters, the config parameters,
    // and then the orientation parameters for the given key.  Returns 'def' if
    // no value is found.
    [[nodiscard]] std::expected<Json, StarException> config_value(String const& name,
                                                                  Json const& def = Json()) const;

    std::shared_ptr<ObjectConfig const> config() const;

    [[nodiscard]] std::expected<float, StarException> liquid_fill_level() const;

    bool biome_placed() const;

    using Entity::set_unique_id;
protected:
    friend class ObjectDatabase;
    explicit Object(Root& rootContext);
    // Opt in only in factories whose concrete type inherits both tick hooks.
    bool nativeTile = false;
    [[nodiscard]] std::expected<void, StarException>
    initialize(std::shared_ptr<ObjectConfig const> config, Json const& parameters);

    // Will be automatically called at appropriate times.  Derived classes must
    // call base class versions.
    [[nodiscard]] virtual std::expected<void, StarException> get_net_states(bool initial);
    [[nodiscard]] virtual std::expected<void, StarException> set_net_states();

    [[nodiscard]] virtual std::expected<void, StarException>
    read_stored_data(Json const& diskStore);
    [[nodiscard]] virtual std::expected<Json, StarException> write_stored_data() const;

    void set_image_key(String const& name, String const& value);

    std::size_t orientation_index() const;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_orientation_index(std::size_t orientationIndex);

    PolyF volume() const;

    LuaStoredEntityScript scriptComponent;
    mutable LuaAnimationScript scriptedAnimator;

    NetElementTopGroup netGroup;
    InteractionField interactive{InteractionFlag{*this}};
private:
    friend class EntityMap;
    friend class WorldServer;
    bool native_tile_ready_() const;
    [[nodiscard]] std::expected<void, StarException> tick_master_(float dt, bool native);
    bool multiFrame_ = false;
    NetElementData<List<MaterialSpace>> materialSpaces_;
    void set_material_spaces_(List<MaterialSpace> const& spaces);
    struct Node {
        [[nodiscard]] static std::expected<Node, StarException>
        create(Json const& positionConfig, Json const& config, WireDirection direction);
        Vec2I position;
        NetElementData<List<WireConnection>> connections;
        NetElementBool state;
        Color color;
        String icon;
    };
    List<Node>& nodes_(WireDirection direction);
    List<Node> const& nodes_(WireDirection direction) const;
    [[nodiscard]] std::expected<std::reference_wrapper<Node>, StarException>
    node_(WireNode wireNode);
    [[nodiscard]] std::expected<std::reference_wrapper<Node const>, StarException>
    node_(WireNode wireNode) const;
    [[nodiscard]] std::expected<LuaTable, StarException> node_ids_(LuaEngine& engine,
                                                                   WireNode wireNode) const;

    [[nodiscard]] std::expected<void, StarException> init_master_script_(World& world);
    [[nodiscard]] std::expected<void, StarException> wake_master_script_();
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_object_callbacks_();
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_animator_object_callbacks_();

    using DrawableLayers = SmallList<Drawable, 1>;
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    orientation_drawables_(std::size_t orientationIndex) const;
    [[nodiscard]] std::expected<std::shared_ptr<DrawableLayers const>, StarException>
    orientation_layers_(std::size_t orientationIndex) const;

    [[nodiscard]] std::expected<void, StarException>
    add_chat_message_(String const& message, Json const& config, String const& portrait = "");

    EntityRenderLayer render_layer_() const;

    // Lights are sampled for display; emissions are collected once per logic tick.
    void append_configured_light_source_(List<LightSource>& lights) const;
    struct RenderEventCollection;
    [[nodiscard]] std::expected<void, StarException>
    collect_particles_(RenderCallback& renderCallback, RenderEventCollection& events);
    [[nodiscard]] std::expected<void, StarException> collect_sounds_(RenderCallback& renderCallback,
                                                                     RenderEventCollection& events);
    std::unique_ptr<RenderEventCollection> renderEventCollection_;

    List<std::shared_ptr<ObjectOrientation>> const& get_orientations_() const;

    [[nodiscard]] std::expected<Vec2F, StarException> compute_damage_shake_() const;
    Vec2F presentationDamageShake_;

    [[nodiscard]] std::expected<void, StarException> check_liquid_broken_();
    GameTimer liquidCheckTimer_;

    std::shared_ptr<ObjectConfig const> config_;
    std::optional<List<std::shared_ptr<ObjectOrientation>>> orientations_;
    NetElementHashMap<String, Json> parameters_;

    NetElementData<std::optional<String>> uniqueIdNetState_;

    NetElementInt xTilePosition_;
    NetElementInt yTilePosition_;
    NetElementEnum<Direction> direction_;
    float animationTimer_;
    int currentFrame_;
    bool frameClockActive_ = false;

    Directives colorDirectives_;
    String colorSuffix_;

    std::shared_ptr<EntityTileDamageStatus> tileDamageStatus_;

    bool broken_;
    bool unbreakable_;
    NetElementFloat health_;

    std::size_t orientationIndex_;
    // Only the synchronous dungeon placement path can reuse a live world probe.
    std::size_t placementOrientation_;
    NetElementSize orientationIndexNetState_;
    NetElementHashMap<String, String> netImageKeys_;
    StringMap<String> imageKeys_;

    void reset_emission_timers_();
    // Local clocks and the playing loop are independent of tile publication
    // and of the network fields controlling light color and sound.
    struct ObjectEmission {
        std::optional<PeriodicFunction<float>> flicker;
        // A missing timer denotes infinite cooldown until orientation reset.
        List<std::optional<GameTimer>> timers;
        bool cooling = false;
        bool loopFailed = false;
        void arm(std::size_t index, std::optional<GameTimer> cooldown) {
            timers[index] = cooldown;
            cooling |= cooldown && !cooldown->ready();
        }
        std::size_t revision = 0;
        std::shared_ptr<AudioInstance> loop;
        void advance(float dt);
    } emission_;

    NetElementBool soundEffectEnabled_;

    NetElementData<Color> lightSourceColor_;

    Vec2F animationPosition_;
    float animationCenterLine_;
    std::shared_ptr<NetworkedAnimator> networkedAnimator_;
    NetworkedAnimator::DynamicTarget networkedAnimatorDynamicTarget_;

    List<ChatAction> pendingChatActions_;
    NetElementEvent newChatMessageEvent_;
    NetElementString chatMessage_;
    NetElementString chatPortrait_;
    NetElementData<Json> chatConfig_;

    mutable std::optional<std::pair<std::size_t, std::shared_ptr<DrawableLayers const>>>
        orientationDrawablesCache_;

    List<Node> inputNodes_;
    List<Node> outputNodes_;

    QuestOfferField offeredQuests_;
    NetElementData<StringSet> turnInQuests_;

    NetElementHashMap<String, Json> scriptedAnimationParameters_;

    void refresh_damage_emitter_();
    NetElementData<List<DamageSource>> damageSources_;
    // Only successfully parsed templates are cached, by effective orientation index.
    mutable HashMap<std::size_t, DamageSource> touchDamageTemplates_;

    ClientEntityMode clientEntityMode_;
};

}  // namespace Star

export module star.object;

export namespace Star {
using ::Star::AudioInstance;
using ::Star::ObjectDatabase;
using ::Star::ObjectConfig;
using ::Star::ObjectOrientation;
using ::Star::Object;
}  // namespace Star
