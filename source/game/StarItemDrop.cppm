module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.game_types;
import star.casting;
import star.vector;
import star.rect;
import star.list;
import star.rpc_promise;
import star.data_stream;
import star.bi_map;
import star.lua;
import star.string;
import star.lua_components;
import star.entity;
import star.world;
import star.movement_controller;
import star.item_descriptor;
import star.mobile_entity;
import star.scripted_entity;
import star.drawable;
import star.game_timers;

import star.net_element_basic_fields;
import star.net_element_system;

import star.net_compatibility;
import star.byte_array;
namespace Star {
class Root;

class Item;
class EntityMap;

class ItemDrop : public virtual MobileEntity, public virtual ScriptedEntity {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ItemDrop(ConstructionKey, Root& rootContext);

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ItemDrop, MobileEntity, ScriptedEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ItemDrop>();
    }
    TickActivity tick_activity() const noexcept override {
        return {.damage = false, .renderEvents = false, .hitTarget = false};
    }

    [[nodiscard]] static std::expected<void, StarException>
    drop_treasure(Entity const& source, List<std::shared_ptr<Item>> const& treasure);

    // Randomizes the creation position and initial velocity using itemdrop.config.
    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDrop>, StarException>
    create_randomized_drop(Root& rootContext, std::shared_ptr<Item> const& item,
                           Vec2F const& position, bool eternal = false);
    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDrop>, StarException>
    create_randomized_drop(Root& rootContext, ItemDescriptor const& itemDescriptor,
                           Vec2F const& position, bool eternal = false);

    // Throw speed and the delay before pickup come from itemdrop.config.
    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDrop>, StarException>
    throw_drop(Root& rootContext, std::shared_ptr<Item> const& item, Vec2F const& position,
               Vec2F const& velocity, Vec2F const& direction, bool eternal = false);
    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDrop>, StarException>
    throw_drop(Root& rootContext, ItemDescriptor const& itemDescriptor, Vec2F const& position,
               Vec2F const& velocity, Vec2F const& direction, bool eternal = false);

    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDrop>, StarException>
    create(Root& rootContext, std::shared_ptr<Item> item);
    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDrop>, StarException> create(Root& rootContext,
                                                                          Json const& diskStore);
    [[nodiscard]]
    static std::expected<std::shared_ptr<ItemDrop>, StarException>
    create(Root& rootContext, ByteArray netStore, NetCompatibilityRules rules = {});

    [[nodiscard]]
    std::expected<Json, StarException> disk_store() const;
    [[nodiscard]]
    std::expected<ByteArray, StarException> net_store(NetCompatibilityRules rules = {}) const;

    EntityType entity_type() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;
    std::string_view trace_name() const noexcept override;

    [[nodiscard]]
    std::expected<void, StarException> init(World& world, EntityId entityId,
                                            EntityMode mode) override;
    [[nodiscard]]
    std::expected<void, StarException> uninit() override;

    [[nodiscard]]
    std::expected<String, StarException> name() const override;
    [[nodiscard]]
    std::expected<String, StarException> description() const override;

    [[nodiscard]]
    std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]]
    std::expected<void, StarException> read_net_state(ByteArray const& data,
                                                      float interpolationTime = 0.0f,
                                                      NetCompatibilityRules rules = {}) override;

    [[nodiscard]]
    std::expected<void, StarException>
    enable_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]]
    std::expected<void, StarException> disable_interpolation() override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;
    std::uint64_t spatial_version() const noexcept override {
        return movementController_->position_version();
    }

    bool ephemeral() const override;

    RectF collision_area() const override;

    [[nodiscard]]
    std::expected<void, StarException> update(float dt, std::uint64_t currentStep) override;

    [[nodiscard]]
    std::expected<bool, StarException> should_destroy() const override;

    std::uint64_t presentation_epoch() const override;

    [[nodiscard]]
    std::expected<void, StarException> render(RenderCallback& renderCallback) override;
    [[nodiscard]]
    std::expected<void, StarException>
    render_light_sources(RenderCallback& renderCallback) override;

    MovementController& movement_controller() override;

    // The item that this drop contains
    std::shared_ptr<Item> item() const;

    void set_eternal(bool eternal);

    // Delay pickup by the given amount of game time.
    void set_intangible_time(float intangibleTime);

    // Mark this drop as taken by the given entity.  The drop will animate
    // towards them for a while and then disappear.
    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> take_by(EntityId entityId,
                                                                float timeOffset = 0.0f);

    // Mark this drop as taken, but do not animate it towards a player simply
    // disappear next step.
    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> take();

    // Native preflight does not run scripts; the final pickup checks Lua permission.
    bool pickup_available() const;
    [[nodiscard]]
    std::expected<bool, StarException> can_take() const;

    void set_position(Vec2F const& position);

    Vec2F velocity() const;
    void set_velocity(Vec2F const& velocity);

    [[nodiscard]]
    std::expected<Json, StarException> config_value(String const& name,
                                                    Json const& def = Json()) const;

    [[nodiscard]]
    std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& func, LuaVariadic<LuaValue> const& args) override;
    [[nodiscard]]
    std::expected<std::optional<LuaValue>, StarException> eval_script(String const& code) override;

    ClientEntityMode client_entity_mode() const override;
private:
    friend class EntityMap;
    [[nodiscard]] std::expected<void, StarException>
    tick_(float dt, std::optional<std::reference_wrapper<EntityMap const>> native);
    [[nodiscard]] std::expected<bool, StarException> try_merge_(World& world, ItemDrop& source);
    [[nodiscard]] std::expected<void, StarException> advance_lifetime_(float dt, double epoch);
    static constexpr auto disk_timers_();
    bool expired_() const;
    enum class Mode { Intangible, Available, Taken, Dead };
    inline static constexpr auto MODE_NAMES =
        sorted_enum_names(std::to_array<std::pair<Mode, std::string_view>>({
            {Mode::Intangible, "Intangible"},
            {Mode::Available, "Available"},
            {Mode::Taken, "Taken"},
            {Mode::Dead, "Dead"},
        }));

    [[nodiscard]]
    std::expected<void, StarException> initialize_();
    [[nodiscard]]
    std::expected<void, StarException> initialize_item_(std::shared_ptr<Item> item);
    void replace_item_(std::shared_ptr<Item> replacement);
    [[nodiscard]]
    std::expected<void, StarException> update_taken_(bool master);

    [[nodiscard]]
    std::expected<LuaCallbacks, StarException> make_item_drop_callbacks_();

    Json config_;
    Json parameters_;
    std::shared_ptr<Item> item_;
    RectF boundBox_;
    float afterTakenLife_;
    float overheadTime_;
    float pickupDistance_;
    float velocity_;
    float velocityApproach_;
    float overheadApproach_;
    Vec2F overheadOffset_;

    float combineChance_;
    float combineRadius_;
    double ageItemsEvery_;

    NetElementTopGroup netGroup_;
    NetElementEnum<Mode> mode_;
    NetElementIntegral<EntityId> owningEntity_;
    NetElementData<ItemDescriptor> itemDescriptor_;
    bool itemDescriptorPending_ = false;
    std::shared_ptr<MovementController> movementController_;

    // Only updated on master
    bool eternal_;
    EpochTimer dropAge_;
    GameTimer intangibleTimer_;
    EpochTimer ageItemsTimer_;

    bool drawRarityBeam_;
    bool overForeground_;
    std::optional<List<Drawable>> drawables_;

    ClientEntityMode clientEntityMode_;

    mutable LuaEntityScript scriptComponent_;
    mutable bool checkingPickup_ = false;
    std::optional<Mode> overrideMode_;
};

}  // namespace Star

export module star.item_drop;

export namespace Star {
using ::Star::Item;
using ::Star::ItemDrop;
}  // namespace Star
