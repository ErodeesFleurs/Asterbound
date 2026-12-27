module;
import std;
import star.format;
import star.set;
import star.json;
import star.net_compatibility;
import star.id_map;
import star.game_types;
import star.message_types;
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
import star.strong_typedef;
import star.vector;
import star.casting;

import star.drawable;
import star.item_descriptor;
import star.status_types;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.entity_rendering_types;
import star.entity;
import star.collision_block;
import star.force_regions;
import star.physics_entity;

import star.light_source;

import star.data_stream_devices;
import star.net_element;
import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_sync_group;

namespace Star {

class Humanoid;

class ToolUserEntity;
class Item;
class SwingableItem;
class PointableItem;
class ActiveItem;
class BeamItem;
class NonRotatedDrawablesItem;
class World;
class EffectEmitter;
class Root;

class ToolUser : public NetElementSyncGroup {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<ToolUser>, StarException> create(Root& root);

    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& diskStore);

    [[nodiscard]] std::expected<void, StarException> init(ToolUserEntity& user);
    [[nodiscard]] std::expected<void, StarException> uninit();

    std::shared_ptr<Item> primary_hand_item() const;
    std::shared_ptr<Item> alt_hand_item() const;
    ItemDescriptor primary_hand_item_descriptor() const;
    ItemDescriptor alt_hand_item_descriptor() const;
    std::uint64_t equipment_revision() const noexcept {
        return primaryHandItem_.revision() + altHandItem_.revision();
    }

    [[nodiscard]] std::expected<void, StarException>
    append_light_sources(List<LightSource>& lights,
                         std::optional<std::reference_wrapper<RenderCallback>> renderer = {}) const;
    [[nodiscard]] std::expected<void, StarException> effects(EffectEmitter& emitter) const;
    [[nodiscard]] std::expected<List<PersistentStatusEffect>, StarException> status_effects() const;

    [[nodiscard]] std::expected<std::optional<float>, StarException> tool_radius() const;
    // FIXME: There is a render method in ToolUser, why can't this be rendered
    // with the rest of everything else, there are TILE previews and OBJECT
    // previews, but of course one has to go through the render method and the
    // other has to be rendered separately.
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    render_object_previews(Vec2F aimPosition, Direction walkingDirection, bool inToolRange,
                           Color favoriteColor);
    // Returns the facing override direction if there is one.
    [[nodiscard]] std::expected<std::optional<Direction>, StarException>
    setup_humanoid_hand_items(Humanoid& humanoid, Vec2F position, Vec2F aimPosition) const;
    [[nodiscard]] std::expected<void, StarException>
    setup_humanoid_hand_item_drawables(Humanoid& humanoid, float interpolation = 1.0f) const;

    [[nodiscard]] std::expected<bool, StarException>
    query_shield_hit(DamageSource const& source) const;

    [[nodiscard]] std::expected<void, StarException> tick(float dt, bool shifting,
                                                          HashSet<MoveControlType> const& moves);

    void begin_primary_fire();
    void begin_alt_fire();
    void end_primary_fire();
    void end_alt_fire();
    void cancel_firing();

    bool firing_primary() const;
    bool firing_alt() const;

    [[nodiscard]] std::expected<List<DamageSource>, StarException> damage_sources() const;
    [[nodiscard]] std::expected<List<PhysicsForceRegion>, StarException> force_regions() const;

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback);

    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& renderCallback, bool shifting, EntityRenderLayer renderLayer);

    [[nodiscard]] std::expected<void, StarException>
    set_items(std::shared_ptr<Item> primaryHandItem, std::shared_ptr<Item> altHandItem);

    void suppress_items(bool suppress);

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args = {});

    [[nodiscard]] std::expected<float, StarException> beam_gun_radius() const;
private:
    template <std::derived_from<NetElement>>
    friend class NetElementTop;
    explicit ToolUser(Root& root);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    void setup_humanoid_hand_item_pose_(Humanoid& humanoid) const;

    // Only the interface selection is stable. Frame, grip, angle and drawable
    // queries still run on the live item at their respective tick/display turns.
    struct HandPresentation {
        std::variant<std::monostate, std::reference_wrapper<SwingableItem>,
                     std::reference_wrapper<PointableItem>, std::reference_wrapper<ActiveItem>,
                     std::reference_wrapper<BeamItem>>
            grip;
        std::optional<std::reference_wrapper<NonRotatedDrawablesItem>> nonRotated;

        template <typename T>
        std::optional<std::reference_wrapper<T>> get() const {
            if (std::holds_alternative<std::reference_wrapper<T>>(grip))
                return std::get<std::reference_wrapper<T>>(grip);
            return {};
        }
    };

    class NetItem : public NetElement {
    public:
        NetItem(Root& root, ToolHand hand);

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

        std::shared_ptr<Item> const& get() const;
        std::uint64_t revision() const noexcept {
            return revision_;
        }
        AssetRenderPartPtr const& render_part() const {
            return renderPart_;
        }
        // Pin just this hand across callbacks that can replace either slot.
        std::pair<std::shared_ptr<Item>, HandPresentation> presentation() const;
        [[nodiscard]] std::expected<void, StarException> set(std::shared_ptr<Item> item);

        bool pull_new_item();
    private:
        void update_item_descriptor_();
        void item_changed_();
        [[nodiscard]] std::expected<void, StarException> load_descriptor_();

        std::reference_wrapper<Root> root_;
        NetElementData<ItemDescriptor> itemDescriptor_;
        std::shared_ptr<Item> item_;
        HandPresentation presentation_;
        ToolHand hand_;
        AssetRenderPartPtr renderPart_;
        std::optional<std::reference_wrapper<NetElementVersion const>> netVersion_;
        bool netInterpolationEnabled_ = false;
        float netExtrapolationHint_ = 0;
        bool newItem_ = false;
        std::uint64_t revision_ = 0;
        mutable DataStreamBuffer buffer_;
    };

    [[nodiscard]] std::expected<void, StarException> init_primary_hand_item_();
    [[nodiscard]] std::expected<void, StarException> init_alt_hand_item_();
    [[nodiscard]] std::expected<void, StarException>
    uninit_item_(std::shared_ptr<Item> const& item);

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    // Borrowed for this tool user's lifetime; catalog lookups remain reload-aware.
    std::reference_wrapper<Root> root_;

    float beamGunRadius_;
    unsigned beamGunGlowBorder_;
    float objectPreviewInnerAlpha_;
    float objectPreviewOuterAlpha_;

    std::optional<std::reference_wrapper<ToolUserEntity>> user_;

    NetItem primaryHandItem_;
    NetItem altHandItem_;

    bool fireMain_;
    bool fireAlt_;
    bool edgeTriggeredMain_;
    bool edgeTriggeredAlt_;
    bool edgeSuppressedMain_;
    bool edgeSuppressedAlt_;

    NetElementBool suppress_;

    NetElementFloat primaryFireTimerNetState_;
    NetElementFloat altFireTimerNetState_;
    NetElementFloat primaryTimeFiringNetState_;
    NetElementFloat altTimeFiringNetState_;
    NetElementBool primaryItemActiveNetState_;
    NetElementBool altItemActiveNetState_;
};

}  // namespace Star

export module star.tool_user;

export namespace Star {
using ::Star::ToolUserEntity;
using ::Star::Item;
using ::Star::World;
using ::Star::EffectEmitter;
using ::Star::ToolUser;
}  // namespace Star
