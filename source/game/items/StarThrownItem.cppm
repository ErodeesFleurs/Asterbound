module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.id_map;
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
import star.casting;
import star.vector;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.rpc_promise;
import star.a_star;
import star.set;
import star.ordered_map;
import star.lua;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;

import star.item;
import star.drawable;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
import star.interaction_types;
import star.tile_damage;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.status_effect_item;
import star.lua_components;
import star.fireable_item;
import star.swingable_item;
import star.previewable_item;

import star.scripted_entity;
import star.status_effect_entity;
import star.effect_emitter;
import star.projectile;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;

export module star.thrown_item;
import star.fault_isolation;
import star.inventory_types;
import star.item_database;
import star.item_drop;
import star.player;
import star.player_inventory;
import star.projectile_database;

export namespace Star {

class ThrownItem : public Item, public SwingableItem, public PreviewableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ThrownItem, Item, SwingableItem, PreviewableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ThrownItem>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<ThrownItem>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& itemParameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;
    [[nodiscard]]
    std::expected<List<Drawable>, StarException>
    preview(std::optional<std::reference_wrapper<TileDrawer>>,
            std::shared_ptr<Player> const& viewer = {}) const override;
protected:
    [[nodiscard]]
    std::expected<void, StarException> fire_triggered() override;
private:
    explicit ThrownItem(Root& root) : Item(root) {}
    String projectileType_;
    Json projectileConfig_;
    std::size_t ammoUsage_;
    List<Drawable> drawables_;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<ThrownItem>, StarException>
ThrownItem::create(Root& root, Json const& config, String const& directory,
                   Json const& itemParameters) {
    auto item = std::shared_ptr<ThrownItem>(new ThrownItem(root));
    auto initialized = item->initialize(config, directory, itemParameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto swingable = item->initialize_swingable(config);
    if (!swingable)
        return std::unexpected(std::move(swingable.error()));
    auto projectileType = item->instance_value("projectileType").and_then(&Json::as<String>);
    if (!projectileType)
        return std::unexpected(std::move(projectileType.error()));
    item->projectileType_ = std::move(*projectileType);
    auto projectileConfig = item->instance_value("projectileConfig", JsonObject{});
    if (!projectileConfig)
        return std::unexpected(std::move(projectileConfig.error()));
    item->projectileConfig_ = std::move(*projectileConfig);
    auto ammoUsage = item->instance_value("ammoUsage", 1).and_then(&Json::as<std::uint64_t>);
    if (!ammoUsage)
        return std::unexpected(std::move(ammoUsage.error()));
    item->ammoUsage_ = *ammoUsage;
    auto image = item->instance_value("image").and_then(&Json::as<String>);
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto metadata = root.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable = Drawable::make_image(**metadata, AssetPath::relative_to(directory, *image),
                                         1.0f / TILE_PIXELS, true, Vec2F());
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    item->drawables_ = {std::move(*drawable)};
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> ThrownItem::clone() const {
    return std::make_shared<ThrownItem>(*this);
}

std::expected<List<Drawable>, StarException> ThrownItem::drawables() const {
    return drawables_;
}

std::expected<List<Drawable>, StarException>
ThrownItem::preview(std::optional<std::reference_wrapper<TileDrawer>>,
                    std::shared_ptr<Player> const&) const {
    return icon_drawables();
}

namespace {
// A tool may be held outside the inventory (e.g. by an NPC or as an essential).
std::expected<bool, StarException> managed_throw(PlayerInventory const& inventory, ToolHand hand,
                                                 Item const& item) {
    auto slot =
        hand == ToolHand::Primary ? inventory.primary_held_slot() : inventory.secondary_held_slot();
    if (!slot)
        return std::unexpected(std::move(slot.error()));
    if (!*slot)
        return false;
    auto held = inventory.items_at(**slot);
    if (!held)
        return std::unexpected(std::move(held.error()));
    return held->get() == &item;
}

std::expected<void, StarException>
refund_throw(Item& item, std::uint64_t amount, std::uint64_t originalCount,
             std::optional<std::reference_wrapper<Player>> player) {
    // Init may have consumed or added other units. Undo only our own debit.
    auto const remaining = item.count();
    auto const limit = player ? std::max(originalCount, item.max_stack())
                              : std::numeric_limits<std::uint64_t>::max();
    auto const restored = remaining < limit ? std::min(amount, limit - remaining) : 0;
    item.set_count(remaining + restored, true);
    if (!player || !amount)
        return {};

    // Restore first: queries hide exhausted stacks. Follow a moved stack by
    // identity, but never credit a replacement occupying the old slot.
    bool retained = false;
    auto found = std::as_const(*player->get().inventory())
                     .for_each_item([&](InventorySlot const&, std::shared_ptr<Item> const& current)
                                        -> std::expected<void, StarException> {
                         retained |= current.get() == &item;
                         return {};
                     });
    if (!found)
        return found;
    if (retained)
        amount -= restored;
    else
        item.set_count(remaining, true);
    if (!amount)
        return {};

    // This is restitution, not a pickup: don't replay unlocks, scripts or statistics.
    auto& owner = player->get();
    auto database = owner.root().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto returned = (*database)->item(item.descriptor().with_count(amount));
    if (!returned)
        return std::unexpected(std::move(returned.error()));
    auto spill = owner.inventory()->add_items(std::move(*returned));
    if (!spill)
        return std::unexpected(std::move(spill.error()));
    if (!*spill)
        return {};
    auto world = owner.world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto drop = ItemDrop::create_randomized_drop(owner.root(), *spill, owner.position());
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    return world->get().add_entity(*drop);
}
}  // namespace

std::expected<void, StarException> ThrownItem::fire_triggered() {
    if (!initialized())
        return std::unexpected(
            ItemException("Thrown item not init'd properly, or user not recognized as Tool User."));
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    auto aimPosition = itemOwner->get().aim_position();
    if (!aimPosition)
        return std::unexpected(std::move(aimPosition.error()));
    Vec2F direction =
        itemWorld->get().geometry().diff(*aimPosition, itemOwner->get().position()).normalized();
    auto relativeFirePosition = owner_fire_position();
    if (!relativeFirePosition)
        return std::unexpected(std::move(relativeFirePosition.error()));
    Vec2F firePosition = itemOwner->get().position() + *relativeFirePosition;
    auto collision =
        itemWorld->get().line_tile_collision(itemOwner->get().position(), firePosition);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    if (*collision)
        return {};
    if (count() >= ammoUsage_) {
        auto database = root().content().get<ProjectileDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto reject = [&](StarException error) -> std::expected<void, StarException> {
            if (!recoverable_content_error<ProjectileDatabaseException>(error))
                return std::unexpected(std::move(error));
            cancel_rejected_fire();
            return root().logger().error_exception(
                Star::format("Cancelled throw of '{}' with projectile '{}'", name(), projectileType_),
                ExceptionDiagnostic(error));
        };
        auto projectile = (*database)->create_projectile(projectileType_, projectileConfig_);
        if (!projectile)
            return reject(std::move(projectile.error()));
        (*projectile)->set_initial_position(firePosition);
        (*projectile)->set_initial_direction(direction);
        (*projectile)->set_source_entity(itemOwner->get().entity_id(), false);
        auto multiplier = itemOwner->get().power_multiplier();
        if (!multiplier)
            return std::unexpected(std::move(multiplier.error()));
        (*projectile)->set_power_multiplier(*multiplier);

        auto player = as_ref<Player>(itemOwner->get());
        if (player && ammoUsage_) {
            auto heldHand = hand();
            if (!heldHand)
                return std::unexpected(std::move(heldHand.error()));
            auto managed = managed_throw(*player->get().inventory(), *heldHand, *this);
            if (!managed)
                return std::unexpected(std::move(managed.error()));
            if (!*managed)
                player.reset();
        }

        // Reserve before projectile init can re-enter scripts. Successful insertion
        // commits the debit, even if the subsequent fireTriggered callback fails.
        auto const originalCount = count();
        if (!consume(ammoUsage_))
            return FireableItem::fire_triggered();
        if (auto added = itemWorld->get().add_entity(*projectile); !added) {
            auto error = std::move(added.error());
            if (auto refund = refund_throw(*this, ammoUsage_, originalCount, player); !refund)
                return std::unexpected(
                    std::move(error).with_related(refund.error(), "Error refunding rejected throw"));
            return reject(std::move(error));
        }
    }
    return FireableItem::fire_triggered();
}

}  // namespace Star
