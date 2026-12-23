module;
import star.format;
import star.game_timers;
import std;
import star.type_identity;
import star.memory;
import star.json;
import star.id_map;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.list;
import star.rpc_promise;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.message_types;
import star.periodic;
import star.periodic_function;
import star.set;
import star.color;
import star.lua;
import star.audio;
import star.thread;
import star.map;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ordered_map;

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
import star.quest_descriptor;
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
import star.object;
import star.container_entity;
import star.item_recipe;

import star.net_element_basic_fields;
import star.net_element_float_fields;

namespace Star {
class Root;

class ContainerObject : public Object, public virtual ContainerEntity {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ContainerObject(ConstructionKey, Root& root);

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ContainerObject, Object, ContainerEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ContainerObject>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ContainerObject>, StarException>
    create(Root& rootContext, std::shared_ptr<ObjectConfig const> config, Json const& parameters);

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;
    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) override;
    [[nodiscard]] std::expected<InteractAction, StarException>
    interact(InteractRequest const& request) override;

    [[nodiscard]] MessageResponseResult receive_message(ConnectionId sendingConnection,
                                                        String const& message,
                                                        JsonArray const& args) override;
    // A denied transfer must still settle the sender's inventory transaction.
    // Unrelated messages have no built-in reply.
    [[nodiscard]] static std::expected<std::optional<Json>, StarException>
    denied_message(String const& message, JsonArray const& args);

    [[nodiscard]] std::expected<Json, StarException> container_gui_config() const override;
    [[nodiscard]] std::expected<String, StarException> container_description() const override;
    [[nodiscard]] std::expected<String, StarException> container_sub_title() const override;
    [[nodiscard]] std::expected<ItemDescriptor, StarException> icon_item() const override;

    std::shared_ptr<ItemBag const> item_bag() const override;

    [[nodiscard]] std::expected<void, StarException> container_open() override;
    [[nodiscard]] std::expected<void, StarException> container_close() override;

    [[nodiscard]] std::expected<void, StarException> start_crafting() override;
    [[nodiscard]] std::expected<void, StarException> stop_crafting() override;
    bool is_crafting() const override;
    float crafting_progress() const override;

    [[nodiscard]] std::expected<void, StarException> burn_container_contents() override;

    [[nodiscard]] std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    add_items(std::shared_ptr<Item> const& items) override;
    [[nodiscard]] std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    put_items(std::size_t slot, std::shared_ptr<Item> const& items) override;
    [[nodiscard]] std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    take_items(std::size_t slot, std::size_t count = npos) override;
    [[nodiscard]] std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    swap_items(std::size_t slot, std::shared_ptr<Item> const& items,
               bool tryCombine = true) override;
    [[nodiscard]] std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
    apply_augment(std::size_t slot, std::shared_ptr<Item> const& augment) override;
    [[nodiscard]] std::expected<RpcPromise<bool>, StarException>
    consume_items(ItemDescriptor const& descriptor) override;
    [[nodiscard]] std::expected<RpcPromise<bool>, StarException>
    consume_items(std::size_t slot, std::size_t count) override;
    [[nodiscard]] std::expected<RpcPromise<List<std::shared_ptr<Item>>>, StarException>
    clear_container() override;
protected:
    [[nodiscard]] std::expected<void, StarException> get_net_states(bool initial) override;
    [[nodiscard]] std::expected<void, StarException> set_net_states() override;

    [[nodiscard]] std::expected<void, StarException>
    read_stored_data(Json const& diskStore) override;
    [[nodiscard]] std::expected<Json, StarException> write_stored_data() const override;
private:
    using ContainerCallback = std::function<void(ContainerObject&)>;

    enum class CraftResolution { Idle, Resolving, Cancelled };

    [[nodiscard]] std::expected<ItemRecipe, StarException> recipe_for_materials_();
    [[nodiscard]] std::expected<void, StarException> tick_crafting_(float dt);
    bool output_slot_accepts_(ItemDescriptor const& output) const;

    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    do_add_items_(std::shared_ptr<Item> const& items);
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    do_put_items_(std::size_t slot, std::shared_ptr<Item> const& items);
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    do_take_items_(std::size_t slot, std::size_t count = npos);
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    do_swap_items_(std::size_t slot, std::shared_ptr<Item> const& items, bool tryCombine = true);
    [[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
    do_apply_augment_(std::size_t slot, std::shared_ptr<Item> const& augment);
    [[nodiscard]] std::expected<bool, StarException>
    do_consume_items_(ItemDescriptor const& descriptor);
    [[nodiscard]] std::expected<bool, StarException> do_consume_items_(std::size_t slot,
                                                                       std::size_t count);
    [[nodiscard]] std::expected<List<std::shared_ptr<Item>>, StarException> do_clear_container_();

    void items_updated_();

    NetElementInt opened_;

    NetElementBool crafting_;
    NetElementFloat craftingProgress_;

    std::shared_ptr<ItemBag> items_;
    NetElementBytes itemsNetState_;

    // master only

    bool initialized_;
    int count_;
    int currentState_;
    std::int64_t animationFrameCooldown_;
    std::int64_t autoCloseCooldown_;

    ItemRecipe goalRecipe_;
    CraftResolution craftResolution_ = CraftResolution::Idle;

    bool itemsUpdated_;
    bool runUpdatedCallback_;

    ContainerCallback containerCallback_;

    EpochTimer ageItemsTimer_;

    List<std::shared_ptr<Item>> lostItems_;
};

}  // namespace Star

export module star.container_object;

export namespace Star {
using ::Star::ContainerObject;
}
