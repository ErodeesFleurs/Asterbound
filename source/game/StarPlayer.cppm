module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.net_compatibility;
import star.byte_array;
import star.id_map;
import star.data_stream;
import star.bi_map;
import star.casting;
import star.rpc_promise;
import star.strong_typedef;
import star.game_types;
import star.message_types;
import star.vector;
import star.rect;
import star.a_star;
import star.ordered_set;
import star.poly;
import star.audio;
import star.thread;
import star.list;
import star.map;
import star.set;
import star.color;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.random;
import star.periodic_function;
import star.ordered_map;

import star.uuid;
import star.item_descriptor;
import star.drawable;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inspection_tool;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.dance_database;
import star.actor_movement_controller;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.player_log;
import star.player_tech;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_containers;
import star.net_element_dynamic_group;
import star.net_element_system;

namespace Star {

class ArmorItem;
class ArmorWearer;
class ToolUser;
class EffectEmitter;

struct PlayerConfig;
class Songbook;
class WireConnector;
class PlayerInventory;
class PlayerBlueprints;
class PlayerCompanions;
class PlayerDeployment;
class TechController;
class ClientContext;
class Statistics;
class StatusController;
class PlayerCodexes;
class QuestManager;
class Quest;
class InteractiveEntity;
class PlayerUniverseMap;
class UniverseClient;
class Root;
class Input;

class Player : public virtual ToolUserEntity,
               public virtual LoungingEntity,
               public virtual ChattyEntity,
               public virtual InspectableEntity,
               public virtual DamageBarEntity,
               public virtual PortraitEntity,
               public virtual NametagEntity,
               public virtual PhysicsEntity,
               public virtual EmoteEntity {
public:
    ~Player() override;
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Player, ToolUserEntity, LoungingEntity, ChattyEntity, InspectableEntity,
                      DamageBarEntity, NametagEntity, PhysicsEntity, EmoteEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Player>();
    }

    enum class State {
        Idle,
        Walk,
        Run,
        Jump,
        Fall,
        Swim,
        SwimIdle,
        TeleportIn,
        TeleportOut,
        Crouch,
        Lounge
    };
    inline static constexpr auto STATE_NAMES =
        sorted_enum_names(std::to_array<std::pair<State, std::string_view>>({
            {State::Idle, "idle"},
            {State::Walk, "walk"},
            {State::Run, "run"},
            {State::Jump, "jump"},
            {State::Fall, "fall"},
            {State::Swim, "swim"},
            {State::SwimIdle, "swimIdle"},
            {State::TeleportIn, "teleportIn"},
            {State::TeleportOut, "teleportOut"},
            {State::Crouch, "crouch"},
            {State::Lounge, "lounge"},
        }));

    [[nodiscard]] static std::expected<std::shared_ptr<Player>, StarException>
    create(Root& root, std::shared_ptr<PlayerConfig const> config,
           std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts = {});
    [[nodiscard]] static std::expected<std::shared_ptr<Player>, StarException>
    create(Root& root, std::shared_ptr<PlayerConfig const> config, Uuid uuid,
           std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts = {});
    [[nodiscard]] static std::expected<std::shared_ptr<Player>, StarException>
    create(Root& root, std::shared_ptr<PlayerConfig const> config, ByteArray const& netStore,
           NetCompatibilityRules rules = {});
    [[nodiscard]] static std::expected<std::shared_ptr<Player>, StarException>
    create(Root& root, std::shared_ptr<PlayerConfig const> config, Json const& diskStore);

    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& diskStore);

    std::optional<std::reference_wrapper<Input>> input() const override {
        return input_;
    }
    void set_input(std::optional<std::reference_wrapper<Input>> input) {
        input_ = input;
    }

    std::shared_ptr<ClientContext> client_context() const;
    void set_client_context(std::shared_ptr<ClientContext> clientContext);

    std::shared_ptr<Statistics> statistics() const;
    void set_statistics(std::shared_ptr<Statistics> statistics);

    void set_universe_client(std::optional<std::reference_wrapper<UniverseClient>> universeClient);
    std::optional<std::reference_wrapper<UniverseClient>> universe_client() const;

    // Session-only ownership; neither disk nor wire data can assign this flag.
    bool is_temporary() const noexcept {
        return temporary_;
    }

    std::shared_ptr<QuestManager> quest_manager() const;

    [[nodiscard]] std::expected<Json, StarException> disk_store();
    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules = {});
    // Uncompressed creation records, excluding packet framing. Does not publish a version.
    [[nodiscard]] std::expected<Json, StarException> sync_size(NetCompatibilityRules rules);

    EntityType entity_type() const override;
    ClientEntityMode client_entity_mode() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    Vec2F position() const override;
    Vec2F velocity() const override;

    [[nodiscard]] std::expected<Vec2F, StarException> mouth_position() const override;
    [[nodiscard]] std::expected<Vec2F, StarException>
    mouth_position(bool ignoreAdjustments) const override;
    [[nodiscard]] std::expected<Vec2F, StarException>
    mouth_offset(bool ignoreAdjustments = true) const;
    [[nodiscard]] std::expected<Vec2F, StarException> feet_offset() const;
    [[nodiscard]] std::expected<Vec2F, StarException> head_armor_offset() const;
    [[nodiscard]] std::expected<Vec2F, StarException> chest_armor_offset() const;
    [[nodiscard]] std::expected<Vec2F, StarException> legs_armor_offset() const;
    [[nodiscard]] std::expected<Vec2F, StarException> back_armor_offset() const;

    // relative to current position
    RectF meta_bound_box() const override;

    // relative to current position
    RectF collision_area() const override;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_interpolation() override;

    [[nodiscard]] std::expected<std::optional<HitType>, StarException>
    query_hit(DamageSource const& source) const override;
    [[nodiscard]] std::expected<std::optional<PolyF>, StarException> hit_poly() const override;

    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    apply_damage(DamageRequest const& damage) override;
    [[nodiscard]] std::expected<List<DamageNotification>, StarException>
    self_damage_notifications() override;

    [[nodiscard]] std::expected<void, StarException>
    hit_other(EntityId targetEntityId, DamageRequest const& damageRequest) override;
    [[nodiscard]] std::expected<void, StarException>
    damaged_other(DamageNotification const& damage) override;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const override;

    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;
    [[nodiscard]] std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) override;

    std::optional<EntityAnchorState> lounging_in() const override;
    [[nodiscard]] std::expected<bool, StarException> lounge(EntityId loungeableEntityId,
                                                            std::size_t anchorIndex);
    [[nodiscard]] std::expected<void, StarException> stop_lounging();

    [[nodiscard]] std::expected<void, StarException> revive(Vec2F const& footPosition);

    [[nodiscard]] std::expected<List<Drawable>, StarException>
    portrait(PortraitMode mode) const override;
    bool underwater() const;

    bool shifting() const;
    void set_shifting(bool shifting);
    [[nodiscard]] std::expected<void, StarException> special(int specialKey);

    void set_move_vector(Vec2F const& vec);
    void move_left();
    void move_right();
    void move_up();
    void move_down();
    void jump();

    // Presentation-only idle/walk/run/jump/fall/duck request, refreshed each generic script update.
    [[nodiscard]] std::expected<void, StarException>
    control_movement_state(std::optional<String> const& state);

    [[nodiscard]] std::expected<void, StarException> drop_item();

    [[nodiscard]] std::expected<float, StarException> tool_radius() const;
    [[nodiscard]] std::expected<float, StarException> interact_radius() const override;
    void set_interact_radius(float interactRadius);
    void queue_interact_action(RpcPromise<InteractAction> action);
    [[nodiscard]] std::expected<List<InteractAction>, StarException> pull_interact_actions();
    // Drain gameplay actions for an in-world secondary without opening the controlled player's UI.
    [[nodiscard]] std::expected<void, StarException> process_secondary_interactions();

    std::uint64_t currency(String const& currencyType) const;

    float health() const override;
    [[nodiscard]] std::expected<float, StarException> max_health() const override;
    DamageBarType damage_bar() const override;
    [[nodiscard]] std::expected<float, StarException> health_percentage() const;

    [[nodiscard]] std::expected<float, StarException> energy() const override;
    [[nodiscard]] std::expected<float, StarException> max_energy() const;
    [[nodiscard]] std::expected<float, StarException> energy_percentage() const;

    [[nodiscard]] std::expected<float, StarException> energy_regen_block_percent() const;

    [[nodiscard]] std::expected<bool, StarException> energy_locked() const override;
    [[nodiscard]] std::expected<bool, StarException> full_energy() const override;
    [[nodiscard]] std::expected<bool, StarException> consume_energy(float energy) override;

    [[nodiscard]] std::expected<float, StarException> food_percentage() const;

    float breath() const;
    [[nodiscard]] std::expected<float, StarException> max_breath() const;

    float protection() const;

    bool force_nude() const;

    [[nodiscard]] std::expected<String, StarException> description() const override;
    void set_description(String const& description);

    [[nodiscard]] std::expected<List<LightSource>, StarException> light_sources() const override;

    Direction walking_direction() const override;
    Direction facing_direction() const override;

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sendingConnection,
                                                        String const& message,
                                                        JsonArray const& args = {}) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;

    std::uint64_t presentation_epoch() const override;
    std::uint64_t equipment_revision() const noexcept override;

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    render_light_sources(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    set_render_layer(std::optional<EntityRenderLayer> layer);

    Json get_generic_property(String const& name, Json const& defaultValue = Json()) const;
    void set_generic_property(String const& name, Json const& value);

    std::shared_ptr<PlayerInventory> inventory() const;
    // Returns the number of items from this stack that could be
    // picked up from the world, using inventory tab filtering
    [[nodiscard]] std::expected<std::uint64_t, StarException>
    items_can_hold(std::shared_ptr<Item> const& items) const;
    // Adds items to the inventory, returning the overflow.
    // The items parameter is invalid after use.
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    pickup_items(std::shared_ptr<Item> const& items, bool silent = false);
    // Pick up all of the given items as possible, dropping the overflow.
    // The item parameter is invalid after use.
    [[nodiscard]] std::expected<void, StarException> give_item(std::shared_ptr<Item> const& item);

    [[nodiscard]] std::expected<void, StarException>
    trigger_pickup_events(std::shared_ptr<Item> const& item);

    std::shared_ptr<Item> essential_item(EssentialItem essentialItem) const;
    bool has_item(ItemDescriptor const& descriptor, bool exactMatch = false) const;
    std::uint64_t has_count_of_item(ItemDescriptor const& descriptor,
                                    bool exactMatch = false) const;
    // altough multiple entries may match, they might have different
    // serializations
    [[nodiscard]] std::expected<ItemDescriptor, StarException>
    take_item(ItemDescriptor const& descriptor, bool consumePartial = false,
              bool exactMatch = false);
    [[nodiscard]] std::expected<void, StarException> give_item(ItemDescriptor const& descriptor);

    // Clear the item swap slot.
    [[nodiscard]] std::expected<void, StarException> clear_swap();

    [[nodiscard]] std::expected<void, StarException> refresh_items();
    [[nodiscard]] std::expected<void, StarException> refresh_armor();
    [[nodiscard]] std::expected<void, StarException> refresh_humanoid() const;
    // Refresh worn equipment from the inventory
    [[nodiscard]] std::expected<void, StarException> refresh_equipment();

    std::shared_ptr<PlayerBlueprints> blueprints() const;
    [[nodiscard]] std::expected<bool, StarException> add_blueprint(ItemDescriptor const& descriptor,
                                                                   bool showFailure = false);
    bool blueprint_known(ItemDescriptor const& descriptor) const;

    [[nodiscard]] std::expected<bool, StarException> add_collectable(String const& collectionName,
                                                                     String const& collectableName);

    std::shared_ptr<PlayerUniverseMap> universe_map() const;

    std::shared_ptr<PlayerCodexes> const& codexes() const&;
    std::shared_ptr<PlayerCodexes> const& codexes() const&& = delete;

    PlayerTech& techs() &;
    PlayerTech const& techs() const&;
    PlayerTech const& techs() const&& = delete;
    [[nodiscard]] std::expected<void, StarException>
    override_tech(std::optional<StringList> const& techModules);
    bool tech_overridden() const;

    std::shared_ptr<PlayerCompanions> companions() const;

    PlayerLog& log() &;
    PlayerLog const& log() const&;
    PlayerLog const& log() const&& = delete;

    [[nodiscard]] std::expected<std::shared_ptr<InteractiveEntity>, StarException>
    best_interaction_entity(bool includeNearby);

    // Aim this player's target at the given world position.
    void aim(Vec2F const& position);
    [[nodiscard]] std::expected<Vec2F, StarException> aim_position() const override;

    [[nodiscard]] std::expected<Vec2F, StarException>
    arm_position(ToolHand hand, Direction facingDirection, float armAngle,
                 Vec2F offset = {}) const override;
    [[nodiscard]] std::expected<Vec2F, StarException>
    hand_offset(ToolHand hand, Direction facingDirection) const override;

    [[nodiscard]] std::expected<Vec2F, StarException>
    hand_position(ToolHand hand, Vec2F const& handOffset = {}) const override;
    std::shared_ptr<Item> hand_item(ToolHand hand) const override;

    [[nodiscard]] std::expected<Vec2F, StarException> arm_adjustment() const override;

    void set_camera_focus_entity(std::optional<EntityId> const& cameraFocusEntity) override;

    [[nodiscard]] std::expected<void, StarException> play_emote(HumanoidEmote emote) override;

    bool can_use_tool() const;

    // "Fires" whatever is in the primary (left) item slot, or the primary fire
    // of the 2H item, at whatever the current aim position is.  Will auto-repeat
    // depending on the item auto repeat setting.
    void begin_primary_fire();
    // "Fires" whatever is in the alternate (right) item slot, or the alt fire of
    // the 2H item, at whatever the current aim position is.  Will auto-repeat
    // depending on the item auto repeat setting.
    void begin_alt_fire();

    void end_primary_fire();
    void end_alt_fire();

    // Triggered whenever the use key is pressed
    void begin_trigger();
    void end_trigger();
    void clear_local_controls();

    std::shared_ptr<Item> primary_hand_item() const;
    std::shared_ptr<Item> alt_hand_item() const;

    [[nodiscard]] std::expected<Uuid, StarException> uuid() const;

    PlayerMode mode_type() const;
    [[nodiscard]] std::expected<void, StarException> set_mode_type(PlayerMode mode);
    PlayerModeConfig const& mode_config() const&;
    PlayerModeConfig const& mode_config() const&& = delete;

    ShipUpgrades const& ship_upgrades() const&;
    void set_ship_upgrades(ShipUpgrades const& shipUpgrades);
    [[nodiscard]] std::expected<void, StarException> apply_ship_upgrades(Json upgrades);
    void set_ship_species(String species);
    String ship_species() const;

    [[nodiscard]] std::expected<String, StarException> name() const override;
    [[nodiscard]] std::expected<void, StarException> set_name(String const& name);

    std::optional<String> status_text() const override;
    bool display_nametag() const override;
    [[nodiscard]] std::expected<Vec3B, StarException> nametag_color() const override;
    [[nodiscard]] std::expected<Vec2F, StarException> nametag_origin() const override;
    [[nodiscard]] std::expected<String, StarException> nametag() const override;
    [[nodiscard]] std::expected<void, StarException> set_nametag(std::optional<String> nametag);

    [[nodiscard]] std::expected<void, StarException> update_identity();

    [[nodiscard]] std::expected<void, StarException>
    set_humanoid_parameter(String key, std::optional<Json> value);
    std::optional<Json> get_humanoid_parameter(String key);
    [[nodiscard]] std::expected<void, StarException> set_humanoid_parameters(JsonObject parameters);
    JsonObject get_humanoid_parameters();
    [[nodiscard]] std::expected<void, StarException> refresh_humanoid_parameters();
    void set_death_particle_burst(std::optional<String> const& emitter);

    [[nodiscard]] std::expected<void, StarException> set_body_directives(String const& directives);
    [[nodiscard]] std::expected<void, StarException> set_emote_directives(String const& directives);

    [[nodiscard]] std::expected<void, StarException> set_hair_group(String const& group);
    [[nodiscard]] std::expected<void, StarException> set_hair_type(String const& type);
    [[nodiscard]] std::expected<void, StarException> set_hair_directives(String const& directives);

    [[nodiscard]] std::expected<void, StarException> set_facial_hair_group(String const& group);
    [[nodiscard]] std::expected<void, StarException> set_facial_hair_type(String const& type);
    [[nodiscard]] std::expected<void, StarException>
    set_facial_hair_directives(String const& directives);

    [[nodiscard]] std::expected<void, StarException> set_facial_mask_group(String const& group);
    [[nodiscard]] std::expected<void, StarException> set_facial_mask_type(String const& type);
    [[nodiscard]] std::expected<void, StarException>
    set_facial_mask_directives(String const& directives);

    [[nodiscard]] std::expected<void, StarException>
    set_hair(String const& group, String const& type, String const& directives);
    [[nodiscard]] std::expected<void, StarException>
    set_facial_hair(String const& group, String const& type, String const& directives);
    [[nodiscard]] std::expected<void, StarException>
    set_facial_mask(String const& group, String const& type, String const& directives);

    String species() const override;
    [[nodiscard]] std::expected<void, StarException> set_species(String const& species);
    Gender gender() const;
    [[nodiscard]] std::expected<void, StarException> set_gender(Gender const& gender);
    [[nodiscard]] std::expected<void, StarException>
    set_personality(Personality const& personality);
    [[nodiscard]] std::expected<void, StarException>
    set_image_path(std::optional<String> const& imagePath);

    std::shared_ptr<Humanoid> humanoid();
    std::shared_ptr<Humanoid> humanoid() const;
    HumanoidIdentity const& identity() const;

    [[nodiscard]] std::expected<void, StarException> set_identity(HumanoidIdentity identity);

    void set_admin(bool isAdmin);
    bool is_admin() const override;

    [[nodiscard]] std::expected<bool, StarException> in_tool_range() const override;
    [[nodiscard]] std::expected<bool, StarException>
    in_tool_range(Vec2F const& aimPos) const override;
    [[nodiscard]] std::expected<bool, StarException> in_interaction_range() const;
    [[nodiscard]] std::expected<bool, StarException> in_interaction_range(Vec2F aimPos) const;

    [[nodiscard]] std::expected<void, StarException>
    add_particles(List<Particle> const& particles) override;
    [[nodiscard]] std::expected<void, StarException>
    add_sound(String const& sound, float volume = 1.0f, float pitch = 1.0f) override;

    bool wire_tool_in_use() const;
    void
    set_wire_connector(std::optional<std::reference_wrapper<WireConnector>> wireConnector) const;

    [[nodiscard]] std::expected<void, StarException>
    add_ephemeral_status_effects(List<EphemeralStatusEffect> const& statusEffects) override;
    [[nodiscard]] std::expected<ActiveUniqueStatusEffectSummary, StarException>
    active_unique_status_effect_summary() const override;

    [[nodiscard]] std::expected<float, StarException> power_multiplier() const override;

    bool is_dead() const;
    [[nodiscard]] std::expected<void, StarException> kill();

    [[nodiscard]] std::expected<void, StarException> set_favorite_color(Color color);
    Color favorite_color() const override;

    // Starts the teleport animation sequence, locking player movement and
    // preventing some update code
    [[nodiscard]] std::expected<void, StarException>
    teleport_out(String const& animationType = "default", bool deploy = false);
    [[nodiscard]] std::expected<void, StarException> teleport_in();
    [[nodiscard]] std::expected<void, StarException> teleport_abort();

    bool is_teleporting() const;
    bool is_teleporting_out() const;
    [[nodiscard]] std::expected<bool, StarException> can_deploy();
    void deploy_abort(String const& animationType = "default");
    bool is_deploying() const;
    bool is_deployed() const;

    PlayerBusyState busy_state() const;
    bool busy_state_active(PlayerBusyState state) const;
    bool busy_indicator_hidden(PlayerBusyState state) const;
    [[nodiscard]] std::expected<void, StarException> set_busy_states(bool menu, bool chatting);
    [[nodiscard]] std::expected<void, StarException>
    set_busy_indicator_hidden(PlayerBusyState state, bool hidden);

    std::optional<String> const& team_name() const {
        return teamName_;
    }
    Json const& team_portrait() const {
        return teamPortrait_;
    }
    std::uint64_t team_appearance_revision() const {
        return teamAppearanceRevision_;
    }
    [[nodiscard]] std::expected<void, StarException> set_team_name(std::optional<String> name);
    [[nodiscard]] std::expected<void, StarException> set_team_portrait(Json const& portrait);

    // A hard move to a specified location
    [[nodiscard]] std::expected<void, StarException> move_to(Vec2F const& footPosition);

    List<String> pull_queued_messages();
    List<std::shared_ptr<Item>> pull_queued_item_drops();

    [[nodiscard]] std::expected<void, StarException>
    queue_ui_message(String const& message) override;
    void queue_item_pickup_message(std::shared_ptr<Item> const& item);

    [[nodiscard]] std::expected<void, StarException> add_chat_message(String const& message,
                                                                      Json const& config = {});
    void add_emote(HumanoidEmote const& emote, std::optional<float> emoteCooldown = {});
    [[nodiscard]] std::expected<void, StarException>
    set_dance(std::optional<String> const& danceName);
    std::pair<HumanoidEmote, float> current_emote() const;

    State current_state() const;

    List<ChatAction> pull_pending_chat_actions() override;

    [[nodiscard]] std::expected<std::optional<String>, StarException>
    inspection_log_name() const override;
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    inspection_description(String const& species) const override;

    [[nodiscard]] std::expected<float, StarException> beam_gun_radius() const override;

    [[nodiscard]] std::expected<bool, StarException> instrument_playing() override;
    [[nodiscard]] std::expected<void, StarException>
    instrument_equipped(String const& instrumentKind) override;
    [[nodiscard]] std::expected<void, StarException> interact(InteractAction action) override;
    [[nodiscard]] std::expected<void, StarException>
    add_effect_emitters(StringSet const& emitters) override;
    [[nodiscard]] std::expected<void, StarException> request_emote(String const& emote) override;

    ActorMovementController& movement_controller() override;
    StatusController& status_controller() override;

    [[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException>
    force_regions() const override;

    std::shared_ptr<StatusController> status_controller_ptr();
    std::shared_ptr<ActorMovementController> movement_controller_ptr();

    std::shared_ptr<PlayerConfig const> config() const;

    std::shared_ptr<Songbook> songbook() const;

    [[nodiscard]] std::expected<void, StarException> finalize_creation();

    float time_since_last_gave_damage() const;
    EntityId last_damaged_target() const;

    bool invisible() const;

    [[nodiscard]] std::expected<void, StarException> animate_portrait(float dt);

    [[nodiscard]] std::expected<bool, StarException> is_outside();

    [[nodiscard]] std::expected<void, StarException> drop_selected_items(
        std::function<std::expected<bool, StarException>(std::shared_ptr<Item>)> filter);
    [[nodiscard]] std::expected<void, StarException> drop_everything();

    bool is_perma_dead() const;

    bool interrupt_radio_message();
    [[nodiscard]] std::expected<std::optional<RadioMessage>, StarException>
    pull_pending_radio_message();
    [[nodiscard]] std::expected<void, StarException> queue_radio_message(Json const& messageConfig,
                                                                         float delay = 0);

    // If a cinematic should play, returns it and clears it.  May stop cinematics
    // by returning a null Json.
    [[nodiscard]] std::expected<std::optional<Json>, StarException> pull_pending_cinematic();
    [[nodiscard]] std::expected<void, StarException> set_pending_cinematic(Json const& cinematic,
                                                                           bool unique = false);

    [[nodiscard]] std::expected<void, StarException> set_in_cinematic(bool inCinematic);

    enum class PresentationMessage { Cinematic, PlayMusic, StopMusic };
    static std::optional<PresentationMessage> presentation_message(String const& message);
    // Without a recipient the relay checks the same arguments without publishing a request.
    // A returned reason rejects only this message; unexpected denotes a native failure.
    [[nodiscard]] static std::expected<std::optional<String>, StarException>
    process_presentation_message(Root& root, PresentationMessage message, JsonArray const& args,
                                 std::optional<std::reference_wrapper<Player>> recipient = {});

    struct AltMusicRequest {
        std::optional<StringList> tracks;  // A disengaged list requests a stop.
        float fadeTime = 0;
        int loops = -1;
    };
    std::optional<AltMusicRequest> pull_pending_alt_music();

    std::optional<PlayerWarpRequest> pull_pending_warp();
    void set_pending_warp(String const& action, std::optional<String> const& animation = {},
                          bool deploy = false);

    [[nodiscard]] std::expected<std::optional<std::pair<Json, RpcPromiseKeeper<Json>>>,
                                StarException>
    pull_pending_confirmation();
    void queue_confirmation(Json const& dialogConfig, RpcPromiseKeeper<Json> const& resultPromise);

    AiState const& ai_state() const;
    AiState& ai_state();

    // In inspection mode, scannable, scanned, and interesting objects will be
    // rendered with special highlighting.
    bool inspecting() const;

    // Will return the highlight effect to give an inspectable entity when inspecting
    [[nodiscard]] std::expected<EntityHighlightEffect, StarException>
    inspection_highlight(std::shared_ptr<InspectableEntity> const& inspectableEntity) const;

    [[nodiscard]] std::expected<Vec2F, StarException> camera_position();

    using Entity::set_team;

    std::shared_ptr<NetworkedAnimator> effects_animator();

    // We need to store ephemeral/large/always-changing networked properties that other clients can read. Candidates:
    // genericProperties:
    //   Non-starter, is not networked.
    // statusProperties:
    //   Nope! Changes to the status properties aren't networked efficiently - one change resends the whole map.
    //   We can't fix that because it would break compatibility with vanilla servers.
    // effectsAnimator's globalTags:
    //   Cursed, but viable.
    //   Efficient networking due to using a NetElementMapWrapper.
    //   Unfortunately values are Strings, so to work with Json we need to serialize/deserialize. Whatever.
    //   Additionally, this is compatible with vanilla networking.
    // I call this a 'secret property'.

    // If the secret property exists as a serialized Json string, returns a view to it without deserializing.
    std::optional<StringView> get_secret_property_view(String const& name) const;
    std::optional<std::reference_wrapper<String const>>
    get_secret_property_ref(String const& name) const;
    // Gets a secret Json property. It will be de-serialized.
    [[nodiscard]] std::expected<Json, StarException>
    get_secret_property(String const& name, Json defaultValue = Json()) const;
    // Sets a secret Json property. It will be serialized.
    [[nodiscard]] std::expected<void, StarException> set_secret_property(String const& name,
                                                                         Json const& value);

    [[nodiscard]] std::expected<void, StarException> set_animation_parameter(String name,
                                                                             Json value);
private:
    friend class UniverseClient;
    friend class Quest;
    friend class ActorSystem;
    [[nodiscard]] std::expected<void, StarException> update_busy_indicator_(std::uint8_t active,
                                                                            std::uint8_t hidden);
    void reset_team_appearance_();
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    pickup_items_impl_(std::shared_ptr<Item> const& items, bool silent,
                       std::optional<std::reference_wrapper<bool>> effectsStarted);
    [[nodiscard]] std::expected<void, StarException> drop_item_(ItemDescriptor const& item);
    explicit Player(Root& root);
    [[nodiscard]] std::expected<std::shared_ptr<PlayerConfig const>, StarException>
    live_config_() const;
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    process_radio_message_(Json const& config, float delay);
    void enqueue_radio_message_(RadioMessage&& message);
    [[nodiscard]] std::expected<void, StarException>
    initialize_(std::shared_ptr<PlayerConfig const> config, Uuid uuid,
                std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts);
    [[nodiscard]] std::expected<void, StarException>
    write_store_(DataStream& ds, NetCompatibilityRules rules) const;
    [[nodiscard]] std::expected<void, StarException> net_load_(ByteArray const& store,
                                                               NetCompatibilityRules rules);
    [[nodiscard]] std::expected<void, StarException> install_humanoid_();
    [[nodiscard]] std::expected<ActorMovementParameters, StarException>
    decode_humanoid_movement_parameters_() const;
    [[nodiscard]] std::expected<void, StarException> reset_humanoid_movement_parameters_() const;
    using GenericScriptComponent = LuaActorScript;

    [[nodiscard]] std::expected<void, StarException>
    dispatch_use_interaction_(std::shared_ptr<InteractiveEntity> const& entity);

    bool movement_pose_allowed_() const;

    [[nodiscard]] std::expected<void, StarException> get_net_states_(bool initial);
    [[nodiscard]] std::expected<void, StarException> set_net_states_();
    [[nodiscard]] std::expected<void, StarException> apply_net_armor_secrets_();
    [[nodiscard]] std::expected<void, StarException>
    set_net_armor_secret_(EquipmentSlot slot, std::shared_ptr<ArmorItem> const& armor,
                          bool visible = true);
    [[nodiscard]] std::expected<void, StarException>
    set_net_armor_secrets_(bool includeEmpty = false);

    [[nodiscard]] std::expected<List<Drawable>, StarException>
    drawables_(float interpolation = 1.0f) const;
    [[nodiscard]] std::expected<List<LightSource>, StarException> presentation_light_sources_(
        std::optional<std::reference_wrapper<RenderCallback>> renderer) const;
    [[nodiscard]] std::expected<void, StarException> update_humanoid_directives_();
    [[nodiscard]] std::expected<List<Particle>, StarException> particles_();
    [[nodiscard]] std::expected<String, StarException>
    get_footstep_sound_(Vec2I const& sensor) const;

    NetElementDynamicGroup<NetHumanoid> netHumanoid_;
    std::shared_ptr<NetHumanoid> currentNetHumanoid_;
    NetElementData<std::optional<String>> deathParticleBurst_;
    LuaAnimationScript scriptedAnimator_;
    NetElementHashMap<String, Json> scriptedAnimationParameters_;
    NetworkedAnimator::DynamicTarget humanoidDynamicTarget_;

    std::optional<std::reference_wrapper<Input>> input_;
    std::shared_ptr<PlayerConfig const> config_;
    // Creation settings stay fixed; only formerly dynamic fields follow the bound publication.
    mutable std::shared_ptr<PlayerConfig const> liveConfig_;

    NetElementTopGroup netGroup_;

    std::shared_ptr<ClientContext> clientContext_;
    std::shared_ptr<Statistics> statistics_;
    std::shared_ptr<QuestManager> questManager_;

    std::shared_ptr<PlayerInventory> inventory_;
    std::shared_ptr<PlayerBlueprints> blueprints_;
    std::shared_ptr<PlayerUniverseMap> universeMap_;
    std::shared_ptr<PlayerCodexes> codexes_;
    PlayerTech techs_;
    std::shared_ptr<PlayerCompanions> companions_;
    std::unique_ptr<PlayerDeployment> deployment_;
    PlayerLog log_;

    std::optional<std::reference_wrapper<UniverseClient>>
        client_;  // local client services for player scripts
    bool temporary_ = false;
    std::uint8_t busyStates_ = 0;
    std::uint8_t hiddenBusyIndicators_ = 0;
    std::optional<String> teamName_;
    Json teamPortrait_;
    std::uint64_t teamAppearanceRevision_ = 0;
    StringMap<std::shared_ptr<Player::GenericScriptComponent>> genericScriptContexts_;
    JsonObject genericProperties_;

    State state_;
    HumanoidEmote emoteState_;
    // Resolved for presentation and the legacy state field, never for physics.
    std::optional<State> movementAnimationState_;

    TimedDance dance_;

    float footstepTimer_;
    float teleportTimer_;
    GameTimer emoteCooldownTimer_;
    GameTimer blinkCooldownTimer_;
    float lastDamagedOtherTimer_;
    EntityId lastDamagedTarget_;
    GameTimer ageItemsTimer_;

    float footstepVolumeVariance_;
    float landingVolume_;
    bool landingNoisePending_;
    bool footstepPending_;

    String teleportAnimationType_;
    std::shared_ptr<NetworkedAnimator> effectsAnimator_;
    NetworkedAnimator::DynamicTarget effectsAnimatorDynamicTarget_;

    // Each locally owned player has its own queue, including unfocused ones.
    // Aim remains a world position across focus changes, not a held control.
    struct InputIntent {
        std::uint8_t pending = 0;
        HashSet<MoveControlType> moves;
        Vec2F axis{};
        bool shifting = false;
        bool useDown = false;
        bool usePending = false;
        bool useReady = false;
        std::optional<State> pose;

        void queue(MoveControlType move);
        void begin_tick();
        void admit_use();
        void clear();
    } controls_;

    List<DamageSource> damageSources_;

    String description_;

    PlayerMode modeType_;
    PlayerModeConfig modeConfig_;
    ShipUpgrades shipUpgrades_;
    String shipSpecies_;

    std::shared_ptr<ToolUser> tools_;
    std::shared_ptr<ArmorWearer> armor_;
    HashMap<EquipmentSlot, std::uint64_t> armorSecretNetVersions_;

    Vec2F aimPosition_;

    std::optional<EntityId> cameraFocusEntity_;

    std::shared_ptr<ActorMovementController> movementController_;
    std::shared_ptr<TechController> techController_;
    std::shared_ptr<StatusController> statusController_;

    HumanoidIdentity identity_;
    bool identityUpdated_;

    bool isAdmin_;
    float interactRadius_;  // hand interact radius
    List<RpcPromise<InteractAction>> pendingInteractActions_;

    List<Particle> callbackParticles_;
    List<std::tuple<String, float, float>> callbackSounds_;
    List<std::shared_ptr<AudioInstance>> hiddenLoopAudios_;
    std::variant<std::monostate, List<Particle>, List<std::shared_ptr<AudioInstance>>>
        rejectedEvents_;
    List<OverheadBar> presentationBars_;
    DirectivesGroup presentationHumanoidDirectives_;

    List<String> queuedMessages_;
    List<std::shared_ptr<Item>> queuedItemPickups_;

    List<ChatAction> pendingChatActions_;

    StringSet missionRadioMessages_;
    bool interruptRadioMessage_;
    List<std::pair<GameTimer, RadioMessage>> delayedRadioMessages_;
    Deque<RadioMessage> pendingRadioMessages_;
    std::optional<Json> pendingCinematic_;
    std::optional<AltMusicRequest> pendingAltMusic_;
    std::optional<PlayerWarpRequest> pendingWarp_;
    Deque<std::pair<Json, RpcPromiseKeeper<Json>>> pendingConfirmations_;

    AiState aiState_;

    String chatMessage_;
    bool chatMessageChanged_;
    bool chatMessageUpdated_;

    std::shared_ptr<EffectEmitter> effectEmitter_;

    std::shared_ptr<Songbook> songbook_;

    int hitDamageNotificationLimiter_;
    int hitDamageNotificationLimit_;

    StringSet interestingObjects_;
    InspectionDelivery inspectionDelivery_;

    NetElementUInt stateNetState_;
    NetElementBool shiftingNetState_;
    NetElementFloat xAimPositionNetState_;
    NetElementFloat yAimPositionNetState_;
    NetElementData<HumanoidIdentity> identityNetState_;
    NetElementEvent refreshedHumanoidParameters_;
    JsonObject humanoidParameters_ = JsonObject();
    NetElementData<EntityDamageTeam> teamNetState_;
    NetElementEvent landedNetState_;
    NetElementString chatMessageNetState_;
    NetElementEvent newChatMessageNetState_;
    NetElementString emoteNetState_;
    NetElementData<std::optional<String>> humanoidDanceNetState_;
};

}  // namespace Star

export module star.player;

export namespace Star {
using ::Star::ArmorItem;
using ::Star::ArmorWearer;
using ::Star::ToolUser;
using ::Star::EffectEmitter;
using ::Star::PlayerConfig;
using ::Star::Songbook;
using ::Star::WireConnector;
using ::Star::PlayerInventory;
using ::Star::PlayerBlueprints;
using ::Star::PlayerCompanions;
using ::Star::PlayerDeployment;
using ::Star::PlayerLog;
using ::Star::TechController;
using ::Star::ClientContext;
using ::Star::Statistics;
using ::Star::StatusController;
using ::Star::PlayerCodexes;
using ::Star::QuestManager;
using ::Star::InteractiveEntity;
using ::Star::PlayerUniverseMap;
using ::Star::UniverseClient;
using ::Star::Player;
}  // namespace Star
