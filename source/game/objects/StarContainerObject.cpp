import star.output_proxy;
import star.generation_profile;
import star.json_extra;
import star.json;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.message_types;
import star.strong_typedef;
import star.rpc_promise;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.lexical_cast;
import star.weighted_pool;
import star.interpolation;
import star.parametric_function;
import star.logging;
import star.audio;
import star.event_isolation;
import star.list;
import star.small_vector;
import star.map;
import star.set;
import star.color;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.math_common;
import star.periodic;
import star.periodic_function;
import star.lua;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.format;

import star.lua_root;
import star.lua_components;
import star.lua_animation_component;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_recipe;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.networked_animator;
import star.object;
import star.container_entity;
import star.container_object;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.mobile_entity;
import star.item_drop;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;

import star.light_source;
import star.entity_rendering;
import star.augment_item;
import star.treasure;

import star.object_database;

import star.item_bag;

import star.data_stream_devices;

import star.algorithm;
namespace Star {

namespace {

enum class ContainerCommand {
    StartCrafting,
    StopCrafting,
    Burn,
    Add,
    Put,
    Take,
    Swap,
    Apply,
    Consume,
    ConsumeAt,
    Clear
};

constexpr auto CONTAINER_COMMANDS = std::to_array<std::pair<ContainerCommand, std::string_view>>(
    {{ContainerCommand::StartCrafting, "startCrafting"},
     {ContainerCommand::StopCrafting, "stopCrafting"},
     {ContainerCommand::Burn, "burnContainerContents"},
     {ContainerCommand::Add, "addItems"},
     {ContainerCommand::Put, "putItems"},
     {ContainerCommand::Take, "takeItems"},
     {ContainerCommand::Swap, "swapItems"},
     {ContainerCommand::Apply, "applyAugment"},
     {ContainerCommand::Consume, "consumeItems"},
     {ContainerCommand::ConsumeAt, "consumeItemsAt"},
     {ContainerCommand::Clear, "clearContainer"}});

Json denied_reply(ContainerCommand command, JsonArray const& args) {
    // Do not run item builders or touch the bag to refund the original descriptor.
    switch (command) {
        case ContainerCommand::Add:
            return args.get(0);
        case ContainerCommand::Put:
            // Older clients sent only the item, omitting the destination slot.
            if (args.size() == 1 && !args[0].is_type(Json::Type::Int))
                return args[0];
            [[fallthrough]];
        case ContainerCommand::Swap:
        case ContainerCommand::Apply:
            return args.get(1);
        case ContainerCommand::Consume:
        case ContainerCommand::ConsumeAt:
            return Json(false);
        case ContainerCommand::Clear:
            return JsonArray{};
        case ContainerCommand::Take:
        case ContainerCommand::StartCrafting:
        case ContainerCommand::StopCrafting:
        case ContainerCommand::Burn:
            return {};
    }
    std::unreachable();
}

bool can_access_container(Entity const& entity) {
    auto current = entity.maybe_world();
    return !current || current->get().has_world_permission(WorldPermissionType::Containers);
}

bool is_container_recipe(ItemRecipe const& recipe) {
    if (recipe.output.is_empty())
        return false;
    // A container has no wallet. Zero-valued entries require no payment.
    for (auto const& [name, amount] : recipe.currencyInputs) {
        if (amount)
            return false;
    }
    return true;
}

}  // namespace

ContainerObject::ContainerObject(ConstructionKey, Root& root)
    : Entity(root),
      Object(root),
      initialized_(false),
      count_(0),
      currentState_(0),
      animationFrameCooldown_(0),
      autoCloseCooldown_(0),
      itemsUpdated_(true),
      runUpdatedCallback_(true) {}

std::expected<std::shared_ptr<ContainerObject>, StarException>
ContainerObject::create(Root& rootContext, std::shared_ptr<ObjectConfig const> config,
                        Json const& parameters) {
    generation::DetailScope profile(generation::Detail::ContainerCreate);
    auto object = std::make_shared<ContainerObject>(ConstructionKey{}, rootContext);
    if (auto initialized = object->initialize(std::move(config), parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    object->opened_.set(0);
    object->crafting_.set(false);
    object->craftingProgress_.set(0);
    auto slotConfigResult = object->config_value("slotCount");
    if (!slotConfigResult)
        return std::unexpected(std::move(slotConfigResult.error()));
    auto slotsResult = slotConfigResult->as<std::int64_t>();
    if (!slotsResult)
        return std::unexpected(std::move(slotsResult.error()));
    object->items_ = std::make_shared<ItemBag>(rootContext, *slotsResult);
    if (auto added =
            object->netGroup.add_net_elements({object->opened_, object->crafting_,
                                               object->craftingProgress_, object->itemsNetState_});
        !added)
        return std::unexpected(std::move(added.error()));
    object->craftingProgress_.set_interpolator(lerp<float, float>);
    return object;
}

std::expected<void, StarException> ContainerObject::init(World& world, EntityId entityId,
                                                         EntityMode mode) {
    generation::DetailScope profile(generation::Detail::ContainerInit);
    if (mode == EntityMode::Master)
        interactive.set(true);
    if (auto initialized = Object::init(world, entityId, mode); !initialized)
        return initialized;
    auto initialized = [&]() -> std::expected<void, StarException> {
        if (mode == EntityMode::Master && !initialized_) {
            initialized_ = true;
            auto levelResult = world.threat_level();
            if (!levelResult)
                return std::unexpected(std::move(levelResult.error()));
            auto level = std::move(*levelResult);
            auto seedConfigResult = config_value("treasureSeed", root().random().next_u64());
            if (!seedConfigResult)
                return std::unexpected(std::move(seedConfigResult.error()));
            auto seedResult = seedConfigResult->as<std::uint64_t>();
            if (!seedResult)
                return std::unexpected(std::move(seedResult.error()));
            auto seed = std::move(*seedResult);
            auto levelConfigResult = config_value("level", level);
            if (!levelConfigResult)
                return std::unexpected(std::move(levelConfigResult.error()));
            auto objectLevelResult = levelConfigResult->as<float>();
            if (!objectLevelResult)
                return std::unexpected(std::move(objectLevelResult.error()));
            level = *objectLevelResult;
            auto adjustmentConfigResult = config_value("levelAdjustment", 0);
            if (!adjustmentConfigResult)
                return std::unexpected(std::move(adjustmentConfigResult.error()));
            auto adjustmentResult = adjustmentConfigResult->as<float>();
            if (!adjustmentResult)
                return std::unexpected(std::move(adjustmentResult.error()));
            level += *adjustmentResult;
            auto initialItems = config_value("initialItems");
            if (!initialItems)
                return std::unexpected(std::move(initialItems.error()));
            if (!initialItems->is_null()) {
                auto items = initialItems->array_ref();
                if (!items)
                    return std::unexpected(std::move(items.error()));
                for (auto const& spec : items->get()) {
                    auto itemDatabaseResult = root().content().get<ItemDatabase>();
                    if (!itemDatabaseResult)
                        return std::unexpected(std::move(itemDatabaseResult.error()));
                    auto itemDatabase = std::move(*itemDatabaseResult);
                    auto descriptorResult = ItemDescriptor::create(spec);
                    if (!descriptorResult)
                        return std::unexpected(std::move(descriptorResult.error()));
                    auto descriptor = std::move(*descriptorResult);
                    auto itemResult = itemDatabase->item(descriptor, level, ++seed);
                    if (!itemResult)
                        return std::unexpected(std::move(itemResult.error()));
                    auto added = items_->add_items(std::move(*itemResult));
                    if (!added)
                        return std::unexpected(std::move(added.error()));
                }
            }
            auto poolConfig = config_value("treasurePools");
            if (!poolConfig)
                return std::unexpected(std::move(poolConfig.error()));
            if (!poolConfig->is_null()) {
                auto pools = poolConfig->array_ref();
                if (!pools)
                    return std::unexpected(std::move(pools.error()));
                auto poolValue = root().random().sample_value(pools->get());
                if (!poolValue)
                    return std::unexpected(std::move(poolValue.error()));
                auto pool = poolValue->string_ref();
                if (!pool)
                    return std::unexpected(std::move(pool.error()));
                auto treasureResult = root().content().get<TreasureDatabase>();
                if (!treasureResult)
                    return std::unexpected(std::move(treasureResult.error()));
                auto checked =
                    (*treasureResult)->fill_with_treasure(items_, pool->get(), level, ++seed);
                if (!checked)
                    return std::unexpected(std::move(checked.error()));
            }
            items_updated_();
        }
        return {};
    }();
    if (!initialized) {
        auto cleaned = Object::uninit();
        if (!cleaned)
            return std::unexpected(initialized.error().with_context(
                Star::format("Container initialization cleanup failed: {}",
                             Star::output_exception(cleaned.error(), false))));
        return std::unexpected(std::move(initialized.error()));
    }
    return {};
}

std::expected<void, StarException> ContainerObject::update(float dt, std::uint64_t currentStep) {
    if (auto updated = Object::update(dt, currentStep); !updated)
        return updated;
    if (is_master()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        for (auto const& item : std::exchange(lostItems_, {})) {
            auto dropResult = ItemDrop::create_randomized_drop(root(), item, position());
            if (!dropResult)
                return std::unexpected(std::move(dropResult.error()));
            auto drop = std::move(*dropResult);
            if (auto added = currentWorld.get().add_entity(drop); !added)
                return added;
        }
        if (crafting_.get()) {
            if (auto ticked = tick_crafting_(dt); !ticked)
                return ticked;
        }
        if (autoCloseCooldown_ > 0) {
            autoCloseCooldown_ -= 1;
            if (autoCloseCooldown_ <= 0) {
                --count_;
                if (count_ <= 0) {
                    count_ = 0;
                    opened_.set(0);
                } else {
                    auto cooldownConfigResult = config_value("autoCloseCooldown");
                    if (!cooldownConfigResult)
                        return std::unexpected(std::move(cooldownConfigResult.error()));
                    auto cooldownResult = cooldownConfigResult->as<std::int64_t>();
                    if (!cooldownResult)
                        return std::unexpected(std::move(cooldownResult.error()));
                    autoCloseCooldown_ = *cooldownResult;
                }
            }
        }
        ageItemsTimer_.update(currentWorld.get().epoch_time());
        auto interval = config_value("ageItemsEvery", 10).and_then(&Json::as<double>);
        if (!interval)
            return std::unexpected(std::move(interval.error()));
        if (ageItemsTimer_.elapsed_time() > *interval) {
            auto multiplier = config_value("itemAgeMultiplier", 1.0f).and_then(&Json::as<double>);
            if (!multiplier)
                return std::unexpected(std::move(multiplier.error()));
            double elapsed = ageItemsTimer_.elapsed_time() * *multiplier;
            for (auto& item : items_->items()) {
                auto databaseResult = root().content().get<ItemDatabase>();
                if (!databaseResult)
                    return std::unexpected(std::move(databaseResult.error()));
                auto agedResult = (*databaseResult)->age_item(item, elapsed);
                if (!agedResult)
                    return std::unexpected(std::move(agedResult.error()));
                if (*agedResult)
                    items_updated_();
            }
            ageItemsTimer_.set_elapsed_time(0.0);
        }
        if (std::exchange(runUpdatedCallback_, false)) {
            auto invoked = recover_lua_script_error(scriptComponent.invoke("containerCallback"));
            if (!invoked)
                return std::unexpected(std::move(invoked.error()));
        }
    } else {
        set_image_key("key", Star::to_string(currentState_));
        set_image_key("state", crafting_.get() ? String("crafting") : String("idle"));
        animationFrameCooldown_ -= 1;
    }
    return {};
}

std::expected<void, StarException>
ContainerObject::collect_render_events(RenderCallback& renderCallback) {
    if (animationFrameCooldown_ <= 0) {
        if (opened_.get() != currentState_) {
            auto play = [&](String const& key) -> std::expected<void, StarException> {
                auto configEntry = config_value(key);
                if (!configEntry)
                    return std::unexpected(std::move(configEntry.error()));
                if (configEntry->is_null())
                    return {};
                auto pool = configEntry->array_ref();
                if (!pool)
                    return recover_event_error(root().logger(), "Invalid container sound pool",
                                               std::move(pool.error()));
                if (pool->get().empty())
                    return {};
                auto choice = root().random().sample_ref(pool->get());
                if (!choice)
                    return std::unexpected(std::move(choice.error()));
                auto assets = root().assets();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto sound = choice->get().as<String>()
                                 .and_then([&](String const& path) { return (*assets)->audio(path); })
                                 .and_then([](auto const& audio) { return AudioInstance::create(*audio); });
                if (!sound)
                    return recover_event_error(root().logger(), "Skipping container sound",
                                               std::move(sound.error()).with_context(key.utf8()));
                (*sound)->set_position(position());
                (*sound)->set_range_multiplier(config()->soundEffectRangeMultiplier);
                return renderCallback.add_audio(std::move(*sound));
            };
            auto openFrame = config_value("openFrameIndex", 2).and_then(
                [](Json const& frame) { return frame.as<std::int64_t>(); });
            if (!openFrame)
                return std::unexpected(std::move(openFrame.error()));
            if (currentState_ == 0) {
                if (auto played = play("openSounds"); !played)
                    return played;
            } else if (currentState_ == *openFrame) {
                if (auto played = play("closeSounds"); !played)
                    return played;
            }
            if (opened_.get() < currentState_)
                currentState_ -= 1;
            else
                currentState_ += 1;
            auto frameConfigResult = config_value("frameCooldown");
            if (!frameConfigResult)
                return std::unexpected(std::move(frameConfigResult.error()));
            auto cooldownResult = frameConfigResult->as<std::int64_t>();
            if (!cooldownResult)
                return std::unexpected(std::move(cooldownResult.error()));
            animationFrameCooldown_ = *cooldownResult;
        } else {
            animationFrameCooldown_ = 0;
        }
    }
    return Object::collect_render_events(renderCallback);
}

std::expected<void, StarException>
ContainerObject::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    if (auto result = Object::destroy(renderCallback); !result)
        return result;
    if (is_master()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        for (auto const& item : items_->items()) {
            auto dropResult = ItemDrop::create_randomized_drop(root(), item, position());
            if (!dropResult)
                return std::unexpected(std::move(dropResult.error()));
            auto drop = std::move(*dropResult);
            if (auto added = currentWorld.get().add_entity(drop); !added)
                return added;
        }
    }
    return {};
}

std::expected<std::optional<Json>, StarException>
ContainerObject::denied_message(String const& message, JsonArray const& args) {
    auto command = maybe_enum_value<CONTAINER_COMMANDS>(message);
    if (!command)
        return std::unexpected(std::move(command.error()));
    if (!*command)
        return {};
    return denied_reply(**command, args);
}

MessageResponseResult ContainerObject::receive_message(ConnectionId sendingConnection,
                                                       String const& message,
                                                       JsonArray const& args) {
    auto command = PerfectEnumMap<CONTAINER_COMMANDS>::find_value(message.utf8());
    auto denied = [&]() -> MessageResponseResult {
        if (!command)
            return {};
        return ChainableJsonMessageResponse(denied_reply(*command, args));
    };
    auto current = maybe_world();
    if (!current)
        return denied();
    auto& host = current->get();
    // Packets already carry the admission and actor. For direct remote dispatch,
    // bind a live sender, but never replace a stale or different client origin.
    std::optional<OperationScope> sender;
    if (sendingConnection != SERVER_CONNECTION_ID && host.is_server()) {
        auto caller = host.operation_origin().connection();
        if (caller == SERVER_CONNECTION_ID) {
            auto origin = host.connection_origin(sendingConnection);
            if (origin.connection() != sendingConnection)
                return denied();
            sender.emplace(host, std::move(origin));
        } else if (caller != sendingConnection) {
            return denied();
        }
    }
    if (!command)
        return Object::receive_message(sendingConnection, message, args);
    if (!host.has_world_permission(WorldPermissionType::Containers))
        return denied();

    auto slot = [&]() -> std::optional<std::size_t> {
        if (args.empty())
            return {};
        auto index = args[0].as<std::uint64_t>();
        if (!index || *index >= items_->size())
            return {};
        return *index;
    };
    switch (*command) {
        case ContainerCommand::StartCrafting:
        case ContainerCommand::StopCrafting:
        case ContainerCommand::Burn:
            {
                std::expected<void, StarException> result;
                if (*command == ContainerCommand::StartCrafting)
                    result = start_crafting();
                else if (*command == ContainerCommand::StopCrafting)
                    result = stop_crafting();
                else
                    result = burn_container_contents();
                if (!result)
                    return std::unexpected(std::move(result.error()));
                return ChainableJsonMessageResponse(Json());
            }
        case ContainerCommand::Add:
        case ContainerCommand::Put:
        case ContainerCommand::Swap:
        case ContainerCommand::Apply:
            {
                auto const add = *command == ContainerCommand::Add;
                auto index = add ? std::optional<std::size_t>{} : slot();
                if (args.size() < (add ? 1u : 2u) || (!add && !index))
                    return denied();
                auto descriptor = ItemDescriptor::create(args[add ? 0 : 1]);
                if (!descriptor)
                    return denied();
                auto database = root().content().get<ItemDatabase>();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto item = (*database)->item(std::move(*descriptor));
                if (!item)
                    return std::unexpected(std::move(item.error()));
                std::expected<std::shared_ptr<Item>, StarException> result;
                if (add) {
                    result = do_add_items_(*item);
                } else if (*command == ContainerCommand::Put) {
                    result = do_put_items_(*index, *item);
                } else if (*command == ContainerCommand::Apply) {
                    result = do_apply_augment_(*index, *item);
                } else {
                    auto combine = args.get(2).opt<bool>();
                    if (!combine)
                        return denied();
                    result = do_swap_items_(*index, *item, combine->value_or(true));
                }
                if (!result)
                    return std::unexpected(std::move(result.error()));
                return ChainableJsonMessageResponse(item_safe_descriptor(*result).to_json());
            }
        case ContainerCommand::Take:
        case ContainerCommand::ConsumeAt:
            {
                auto index = slot();
                if (!index || args.size() < 2)
                    return denied();
                auto count = args[1].as<std::uint64_t>();
                if (!count)
                    return denied();
                if (*command == ContainerCommand::ConsumeAt) {
                    auto consumed = do_consume_items_(*index, *count);
                    if (!consumed)
                        return std::unexpected(std::move(consumed.error()));
                    return ChainableJsonMessageResponse(Json(*consumed));
                }
                auto taken = do_take_items_(*index, *count);
                if (!taken)
                    return std::unexpected(std::move(taken.error()));
                return ChainableJsonMessageResponse(item_safe_descriptor(*taken).to_json());
            }
        case ContainerCommand::Consume:
            {
                if (args.empty())
                    return denied();
                auto descriptor = ItemDescriptor::create(args[0]);
                if (!descriptor)
                    return denied();
                return ChainableJsonMessageResponse(Json(do_consume_items_(*descriptor)));
            }
        case ContainerCommand::Clear:
            {
                auto items = do_clear_container_();
                if (!items)
                    return std::unexpected(std::move(items.error()));
                JsonArray result;
                result.reserve(items->size());
                for (auto const& item : *items)
                    result.push_back(item_safe_descriptor(item).to_json());
                return ChainableJsonMessageResponse(std::move(result));
            }
    }
    std::unreachable();
}

std::expected<InteractAction, StarException> ContainerObject::interact(InteractRequest const&) {
    if (!can_access_container(*this))
        return InteractAction{};
    return InteractAction(InteractActionType::OpenContainer, entity_id(), Json());
}

std::expected<Json, StarException> ContainerObject::container_gui_config() const {
    auto assetsResult = root().assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    auto configResult = config_value("uiConfig");
    if (!configResult)
        return configResult;
    auto pathResult = configResult->as<String>();
    if (!pathResult)
        return std::unexpected(std::move(pathResult.error()));
    auto resolvedResult = pathResult->replace("<slots>", Star::to_string(items_->size()));
    if (!resolvedResult)
        return std::unexpected(std::move(resolvedResult.error()));
    auto resolved = std::move(*resolvedResult);
    return assets->json(resolved);
}

std::expected<String, StarException> ContainerObject::container_description() const {
    return Object::short_description();
}

std::expected<String, StarException> ContainerObject::container_sub_title() const {
    auto assetsResult = root().assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto categoriesResult = (*assetsResult)->json("/items/categories.config:labels");
    if (!categoriesResult)
        return std::unexpected(std::move(categoriesResult.error()));
    return categoriesResult->get<String>(Object::category(), Object::category());
}

std::expected<ItemDescriptor, StarException> ContainerObject::icon_item() const {
    auto configResult = config_value("hasWindowIcon", true);
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto hasIconResult = configResult->as<bool>();
    if (!hasIconResult)
        return std::unexpected(std::move(hasIconResult.error()));
    if (*hasIconResult) {
        auto objectNameResult = name();
        if (!objectNameResult)
            return std::unexpected(std::move(objectNameResult.error()));
        auto objectName = std::move(*objectNameResult);
        return ItemDescriptor::create(objectName, 1);
    }
    return ItemDescriptor();
}

std::shared_ptr<ItemBag const> ContainerObject::item_bag() const {
    // A pane can still hold its original grid during the revocation frame.
    if (!can_access_container(*this))
        return std::make_shared<ItemBag>(root(), items_->size());
    return items_;
}

std::expected<void, StarException> ContainerObject::container_open() {
    if (!can_access_container(*this))
        return {};
    auto frameConfigResult = config_value("openFrameIndex", 2);
    if (!frameConfigResult)
        return std::unexpected(std::move(frameConfigResult.error()));
    auto frameResult = frameConfigResult->as<std::int64_t>();
    if (!frameResult)
        return std::unexpected(std::move(frameResult.error()));
    opened_.set(*frameResult);
    count_++;
    auto cooldownConfigResult = config_value("autoCloseCooldown");
    if (!cooldownConfigResult)
        return std::unexpected(std::move(cooldownConfigResult.error()));
    auto cooldownResult = cooldownConfigResult->as<std::int64_t>();
    if (!cooldownResult)
        return std::unexpected(std::move(cooldownResult.error()));
    autoCloseCooldown_ = *cooldownResult;
    return {};
}

std::expected<void, StarException> ContainerObject::container_close() {
    // Lua closes require access. The local pane must still release an existing
    // open after permissions change; this only affects its local animation.
    if (auto current = maybe_world();
        current && current->get().is_server() &&
        !current->get().has_world_permission(WorldPermissionType::Containers))
        return {};
    --count_;
    if (count_ <= 0) {
        count_ = 0;
        opened_.set(0);
    }
    return {};
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::add_items(std::shared_ptr<Item> const& items) {
    if (!can_access_container(*this))
        return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(items);
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get().send_entity_message(entity_id(), "addItems",
                                                          {item_safe_descriptor(items).to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap([owner = std::ref(root())](Json res)
                                       -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().content().get<ItemDatabase>();
            if (!databaseResult)
                return std::unexpected(std::move(databaseResult.error()));
            auto database = std::move(*databaseResult);
            auto descriptorResult = ItemDescriptor::create(res);
            if (!descriptorResult)
                return std::unexpected(std::move(descriptorResult.error()));
            auto descriptor = std::move(*descriptorResult);
            return database->item(descriptor);
        });
    }
    auto resultResult = do_add_items_(items);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(*resultResult));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::put_items(std::size_t pos, std::shared_ptr<Item> const& items) {
    if (!can_access_container(*this))
        return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(items);
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get().send_entity_message(entity_id(), "putItems",
                                                          {pos,
                                                           item_safe_descriptor(items).to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap([owner = std::ref(root())](Json res)
                                       -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().content().get<ItemDatabase>();
            if (!databaseResult)
                return std::unexpected(std::move(databaseResult.error()));
            auto database = std::move(*databaseResult);
            auto descriptorResult = ItemDescriptor::create(res);
            if (!descriptorResult)
                return std::unexpected(std::move(descriptorResult.error()));
            auto descriptor = std::move(*descriptorResult);
            return database->item(descriptor);
        });
    }
    auto resultResult = do_put_items_(pos, items);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(*resultResult));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::take_items(std::size_t slot, std::size_t count) {
    if (!can_access_container(*this))
        return RpcPromise<std::shared_ptr<Item>>::make_fulfilled({});
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get().send_entity_message(entity_id(), "takeItems", {slot, count});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap([owner = std::ref(root())](Json res)
                                       -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().content().get<ItemDatabase>();
            if (!databaseResult)
                return std::unexpected(std::move(databaseResult.error()));
            auto database = std::move(*databaseResult);
            auto descriptorResult = ItemDescriptor::create(res);
            if (!descriptorResult)
                return std::unexpected(std::move(descriptorResult.error()));
            auto descriptor = std::move(*descriptorResult);
            return database->item(descriptor);
        });
    }
    auto resultResult = do_take_items_(slot, count);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(*resultResult));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::swap_items(std::size_t slot, std::shared_ptr<Item> const& items, bool tryCombine) {
    if (!can_access_container(*this))
        return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(items);
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get().send_entity_message(entity_id(), "swapItems",
                                                          {slot,
                                                           item_safe_descriptor(items).to_json(),
                                                           tryCombine});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap([owner = std::ref(root())](Json res)
                                       -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().content().get<ItemDatabase>();
            if (!databaseResult)
                return std::unexpected(std::move(databaseResult.error()));
            auto database = std::move(*databaseResult);
            auto descriptorResult = ItemDescriptor::create(res);
            if (!descriptorResult)
                return std::unexpected(std::move(descriptorResult.error()));
            auto descriptor = std::move(*descriptorResult);
            return database->item(descriptor);
        });
    }
    auto resultResult = do_swap_items_(slot, items, tryCombine);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(*resultResult));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::apply_augment(std::size_t slot, std::shared_ptr<Item> const& augment) {
    if (!can_access_container(*this))
        return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(augment);
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get()
                .send_entity_message(entity_id(), "applyAugment",
                                     {slot, item_safe_descriptor(augment).to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap([owner = std::ref(root())](Json res)
                                       -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().content().get<ItemDatabase>();
            if (!databaseResult)
                return std::unexpected(std::move(databaseResult.error()));
            auto database = std::move(*databaseResult);
            auto descriptorResult = ItemDescriptor::create(res);
            if (!descriptorResult)
                return std::unexpected(std::move(descriptorResult.error()));
            auto descriptor = std::move(*descriptorResult);
            return database->item(descriptor);
        });
    }
    auto resultResult = do_apply_augment_(slot, augment);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(*resultResult));
}

std::expected<RpcPromise<bool>, StarException>
ContainerObject::consume_items(ItemDescriptor const& descriptor) {
    if (!can_access_container(*this))
        return RpcPromise<bool>::make_fulfilled(false);
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get().send_entity_message(entity_id(), "consumeItems",
                                                          {descriptor.to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap([](Json res) { return res.as<bool>(); });
    }
    return RpcPromise<bool>::make_fulfilled(do_consume_items_(descriptor));
}

std::expected<RpcPromise<bool>, StarException> ContainerObject::consume_items(std::size_t pos,
                                                                              std::size_t count) {
    if (!can_access_container(*this))
        return RpcPromise<bool>::make_fulfilled(false);
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get().send_entity_message(entity_id(), "consumeItemsAt",
                                                          {pos, count});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap([](Json res) { return res.as<bool>(); });
    }
    auto resultResult = do_consume_items_(pos, count);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    return RpcPromise<bool>::make_fulfilled(*resultResult);
}

std::expected<RpcPromise<List<std::shared_ptr<Item>>>, StarException>
ContainerObject::clear_container() {
    if (!can_access_container(*this))
        return RpcPromise<List<std::shared_ptr<Item>>>::make_fulfilled({});
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto promiseResult =
            currentWorldResult->get().send_entity_message(entity_id(), "clearContainer", {});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        return promiseResult->wrap(
            [owner = std::ref(root())](
                Json res) -> std::expected<List<std::shared_ptr<Item>>, StarException> {
                auto databaseResult = owner.get().content().get<ItemDatabase>();
                if (!databaseResult)
                    return std::unexpected(std::move(databaseResult.error()));
                auto database = std::move(*databaseResult);
                auto entriesResult = res.as<JsonArray>();
                if (!entriesResult)
                    return std::unexpected(std::move(entriesResult.error()));
                auto entries = std::move(*entriesResult);
                List<std::shared_ptr<Item>> items;
                for (auto const& entry : entries) {
                    auto descriptorResult = ItemDescriptor::create(entry);
                    if (!descriptorResult)
                        return std::unexpected(std::move(descriptorResult.error()));
                    auto descriptor = std::move(*descriptorResult);
                    auto itemResult = database->item(descriptor);
                    if (!itemResult)
                        return std::unexpected(std::move(itemResult.error()));
                    items.push_back(std::move(*itemResult));
                }
                return items;
            });
    }
    auto resultResult = do_clear_container_();
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    return RpcPromise<List<std::shared_ptr<Item>>>::make_fulfilled(std::move(*resultResult));
}

bool ContainerObject::is_crafting() const {
    return crafting_.get() && can_access_container(*this);
}

std::expected<void, StarException> ContainerObject::start_crafting() {
    if (!can_access_container(*this))
        return {};
    if (is_slave()) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (auto sent = currentWorld->get().send_entity_message(entity_id(), "startCrafting");
            !sent)
            return std::unexpected(std::move(sent.error()));
        return {};
    }
    if (is_crafting() || craftResolution_ != CraftResolution::Idle || !items_->size())
        return {};

    craftResolution_ = CraftResolution::Resolving;
    auto resetResolution = make_scope_exit([this] { craftResolution_ = CraftResolution::Idle; });
    auto recipe = recipe_for_materials_();
    if (!recipe)
        return std::unexpected(std::move(recipe.error()));
    if (craftResolution_ == CraftResolution::Cancelled || !is_container_recipe(*recipe))
        return {};

    goalRecipe_ = std::move(*recipe);
    crafting_.set(true);
    items_updated_();
    return {};
}

std::expected<void, StarException> ContainerObject::stop_crafting() {
    if (!can_access_container(*this))
        return {};
    if (is_slave()) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (auto sent = currentWorld->get().send_entity_message(entity_id(), "stopCrafting"); !sent)
            return std::unexpected(std::move(sent.error()));
        return {};
    }

    if (craftResolution_ == CraftResolution::Resolving)
        craftResolution_ = CraftResolution::Cancelled;
    if (is_crafting()) {
        crafting_.set(false);
        craftingProgress_.set(0);
        goalRecipe_ = ItemRecipe{};
    }
    return {};
}

float ContainerObject::crafting_progress() const {
    if (!is_crafting())
        return 1;
    return std::clamp(craftingProgress_.get(), 0.0f, 1.0f);
}

std::expected<void, StarException> ContainerObject::burn_container_contents() {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto& ship = currentWorld->get();
    // Crediting ship.fuel is a world property write. A container-only grant
    // must not let the deduction succeed while that write is denied.
    if (!ship.has_world_permission(WorldPermissionType::Containers) ||
        !ship.has_world_permission(WorldPermissionType::Build))
        return {};
    if (is_slave()) {
        if (auto sent = ship.send_entity_message(entity_id(), "burnContainerContents"); !sent)
            return std::unexpected(std::move(sent.error()));
        return {};
    }

    auto current = ship.get_property("ship.fuel", 0).and_then(fuel_value);
    if (!current)
        return std::unexpected(std::move(current.error()));
    auto capacity = ship.get_property("ship.maxFuel", 0).and_then(fuel_value);
    if (!capacity)
        return std::unexpected(std::move(capacity.error()));

    // Validate the entire contributing prefix before changing any stack.
    struct Deduction {
        std::reference_wrapper<Item> item;
        std::uint64_t remainder;
    };
    SmallVector<Deduction, 8> deductions;
    FuelStacks stacks;
    auto level = std::min(*current, *capacity);
    for (auto const& item : items_->item_slots()) {
        if (level == *capacity)
            break;
        if (!item || item->empty())
            continue;
        auto amount = item->instance_value("fuelAmount", 0).and_then(fuel_value);
        if (!amount)
            return std::unexpected(std::move(amount.error()));
        if (!*amount || !stacks.insert(item))
            continue;
        auto const count = item->count();
        auto const contribution = fuel_contribution(*capacity - level, *amount, count);
        deductions.push_back({std::ref(*item), count - contribution.consumed});
        level += contribution.added;
    }

    // JSON integers are signed. A larger level must round-trip as a double.
    Json stored;
    if (std::in_range<std::int64_t>(level)) {
        stored = level;
    } else {
        stored = static_cast<double>(level);
        if (stored.as<std::uint64_t>() != level)
            return std::unexpected(
                JsonException("Cannot store ship fuel without losing precision"));
    }

    if (auto stopped = stop_crafting(); !stopped)
        return stopped;
    for (auto const& deduction : deductions)
        deduction.item.get().set_count(deduction.remainder, true);
    items_updated_();
    return ship.set_property("ship.fuel", stored);
}

std::expected<void, StarException> ContainerObject::get_net_states(bool initial) {
    if (auto loaded = Object::get_net_states(initial); !loaded)
        return loaded;
    if (itemsNetState_.pull_updated()) {
        DataStreamReader ds(itemsNetState_.get().span());
        if (auto read = items_->read(ds); !read)
            return read;
        items_updated_();
    }
    return {};
}

std::expected<void, StarException> ContainerObject::set_net_states() {
    if (auto configured = Object::set_net_states(); !configured)
        return configured;
    if (std::exchange(itemsUpdated_, false)) {
        DataStreamBuffer ds;
        if (auto written = items_->write(ds); !written)
            return written;
        itemsNetState_.set(ds.take_data());
    }
    return {};
}

std::expected<void, StarException> ContainerObject::read_stored_data(Json const& diskStore) {
    if (auto read = Object::read_stored_data(diskStore); !read)
        return read;
    auto openedResult = diskStore.get<std::int64_t>("opened");
    if (!openedResult)
        return std::unexpected(std::move(openedResult.error()));
    opened_.set(*openedResult);
    auto currentStateResult = diskStore.get<std::int64_t>("currentState");
    if (!currentStateResult)
        return std::unexpected(std::move(currentStateResult.error()));
    currentState_ = *currentStateResult;
    auto crafting = diskStore.get<bool>("crafting");
    if (!crafting)
        return std::unexpected(std::move(crafting.error()));
    crafting_.set(*crafting);
    auto progress = diskStore.get<float>("craftingProgress");
    if (!progress)
        return std::unexpected(std::move(progress.error()));
    craftingProgress_.set(*progress);
    auto initializedResult = diskStore.get<bool>("initialized");
    if (!initializedResult)
        return std::unexpected(std::move(initializedResult.error()));
    initialized_ = *initializedResult;
    auto itemsConfigResult = diskStore.get("items");
    if (!itemsConfigResult)
        return std::unexpected(std::move(itemsConfigResult.error()));
    auto itemsConfig = std::move(*itemsConfigResult);
    auto itemsResult = ItemBag::load_store(root(), itemsConfig);
    if (!itemsResult)
        return std::unexpected(std::move(itemsResult.error()));
    items_ = std::make_shared<ItemBag>(std::move(*itemsResult));
    auto timer = diskStore.get("ageItemsTimer").and_then(EpochTimer::from_json);
    if (!timer)
        return std::unexpected(std::move(timer.error()));
    ageItemsTimer_ = *timer;
    auto slotsConfigResult = config_value("slotCount");
    if (!slotsConfigResult)
        return std::unexpected(std::move(slotsConfigResult.error()));
    auto slotsResult = slotsConfigResult->as<std::uint64_t>();
    if (!slotsResult)
        return std::unexpected(std::move(slotsResult.error()));
    auto overflowResult = items_->resize(*slotsResult);
    if (!overflowResult)
        return std::unexpected(std::move(overflowResult.error()));
    lostItems_.append_range(std::move(*overflowResult));
    return {};
}

std::expected<Json, StarException> ContainerObject::write_stored_data() const {
    auto storedResult = Object::write_stored_data();
    if (!storedResult)
        return storedResult;
    auto stored = std::move(*storedResult);
    auto itemsResult = items_->disk_store();
    if (!itemsResult)
        return itemsResult;
    auto items = std::move(*itemsResult);
    return stored.set_all({{"opened", opened_.get()},
                           {"currentState", currentState_},
                           {"crafting", crafting_.get()},
                           {"craftingProgress", craftingProgress_.get()},
                           {"initialized", initialized_},
                           {"items", std::move(items)},
                           {"ageItemsTimer", ageItemsTimer_.to_json()}});
}

std::expected<ItemRecipe, StarException> ContainerObject::recipe_for_materials_() {
    auto database = root().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto recipeGroup = config_value("recipeGroup");
    if (!recipeGroup)
        return std::unexpected(std::move(recipeGroup.error()));
    auto inputSlots = [this] {
        auto slots = items_->item_slots();
        return slots.empty() ? slots : slots.first(slots.size() - 1);
    };
    if (!recipeGroup->is_null()) {
        auto group = recipeGroup->as<String>();
        if (!group)
            return std::unexpected(std::move(group.error()));
        return (*database)->get_precise_recipe_for_materials(*group, inputSlots(), {});
    }

    JsonArray materials;
    {
        auto inputs = inputSlots();
        materials.reserve(inputs.size());
        for (auto const& item : inputs) {
            if (item && !item->empty())
                materials.push_back(item->descriptor().to_json());
        }
    }
    auto result =
        recover_lua_script_error(scriptComponent.invoke<Json>("craftingRecipe", materials));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!*result || (*result)->is_null())
        return ItemRecipe{};
    return (*database)->parse_recipe(**result);
}

bool ContainerObject::output_slot_accepts_(ItemDescriptor const& output) const {
    auto slots = items_->item_slots();
    if (slots.empty())
        return false;
    auto const& target = slots.back();
    if (!target || target->empty())
        return true;
    if (!target->matches(output, true) || target->count() > target->max_stack() ||
        output.count() > target->max_stack() - target->count())
        return false;
    auto inputs = slots.first(slots.size() - 1);
    // Stacking a product into an input alias would also change that input.
    return std::ranges::find(inputs, target) == inputs.end();
}

std::expected<void, StarException> ContainerObject::tick_crafting_(float dt) {
    if (!is_crafting() || craftResolution_ != CraftResolution::Idle)
        return {};

    craftResolution_ = CraftResolution::Resolving;
    auto resetResolution = make_scope_exit([this] { craftResolution_ = CraftResolution::Idle; });
    auto recipe = recipe_for_materials_();
    if (!recipe)
        return std::unexpected(std::move(recipe.error()));
    if (craftResolution_ == CraftResolution::Cancelled)
        return {};
    if (!is_container_recipe(*recipe) || goalRecipe_ != *recipe ||
        !output_slot_accepts_(recipe->output))
        return stop_crafting();

    auto progress =
        goalRecipe_.duration > 0 ? craftingProgress_.get() + dt / goalRecipe_.duration : 1.0f;
    if (!(progress >= 1.0f)) {
        craftingProgress_.set(progress);
        return {};
    }

    auto database = root().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto output = (*database)->item(recipe->output);
    if (!output)
        return std::unexpected(std::move(output.error()));
    if (craftResolution_ == CraftResolution::Cancelled)
        return {};
    if (!*output || (*output)->empty() || !output_slot_accepts_(recipe->output))
        return stop_crafting();

    // A recipe callback or the output builder may have changed the slots.
    // Plan and commit against the current inputs only, after both calls return.
    auto outputSlot = items_->size() - 1;
    if (!items_->consume_items(recipe->inputs, outputSlot, recipe->matchInputParameters))
        return stop_crafting();

    auto overflow = items_->put_items(outputSlot, std::move(*output));
    if (!overflow)
        return std::unexpected(std::move(overflow.error()));
    craftingProgress_.set(0);
    items_updated_();
    if (*overflow) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        auto drop = ItemDrop::create_randomized_drop(root(), *overflow, position());
        if (!drop)
            return std::unexpected(std::move(drop.error()));
        if (auto added = currentWorld->get().add_entity(*drop); !added)
            return added;
    }
    return {};
}

std::expected<std::shared_ptr<Item>, StarException>
ContainerObject::do_add_items_(std::shared_ptr<Item> const& items) {
    items_updated_();
    return items_->add_items(items);
}

std::expected<std::shared_ptr<Item>, StarException>
ContainerObject::do_put_items_(std::size_t slot, std::shared_ptr<Item> const& items) {
    items_updated_();
    return items_->put_items(slot, items);
}

std::expected<std::shared_ptr<Item>, StarException>
ContainerObject::do_take_items_(std::size_t slot, std::size_t count) {
    items_updated_();
    return items_->take_items(slot, count);
}

std::expected<std::shared_ptr<Item>, StarException>
ContainerObject::do_swap_items_(std::size_t slot, std::shared_ptr<Item> const& items,
                                bool tryCombine) {
    items_updated_();
    return items_->swap_items(slot, items, tryCombine);
}

std::expected<std::shared_ptr<Item>, StarException>
ContainerObject::do_apply_augment_(std::size_t slot, std::shared_ptr<Item> const& item) {
    items_updated_();
    if (auto augment = item ? as_ref<AugmentItem>(*item) : std::nullopt) {
        auto slotItemResult = items_->at(slot);
        if (!slotItemResult)
            return std::unexpected(std::move(slotItemResult.error()));
        auto slotItem = std::move(*slotItemResult);
        if (slotItem.get()) {
            auto resultResult = augment->get().apply_to(slotItem.get());
            if (!resultResult)
                return resultResult;
            if (auto assigned = items_->set_item(slot, std::move(*resultResult)); !assigned)
                return std::unexpected(std::move(assigned.error()));
        }
    }
    return item;
}

bool ContainerObject::do_consume_items_(ItemDescriptor const& descriptor) {
    bool consumed = items_->consume_items(descriptor);
    if (consumed)
        items_updated_();
    return consumed;
}

std::expected<bool, StarException> ContainerObject::do_consume_items_(std::size_t slot,
                                                                      std::size_t count) {
    auto consumedResult = items_->consume_items(slot, count);
    if (!consumedResult)
        return consumedResult;
    if (*consumedResult) {
        items_updated_();
        return true;
    }
    return false;
}

std::expected<List<std::shared_ptr<Item>>, StarException> ContainerObject::do_clear_container_() {
    if (auto stopped = stop_crafting(); !stopped)
        return std::unexpected(std::move(stopped.error()));
    auto result = items_->take_all();
    items_->clear_items();
    items_updated_();
    return result;
}

void ContainerObject::items_updated_() {
    itemsUpdated_ = true;
    runUpdatedCallback_ = true;
}

}  // namespace Star
