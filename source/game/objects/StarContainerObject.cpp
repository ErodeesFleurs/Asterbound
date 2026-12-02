import star.output_proxy;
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
    auto object = std::make_shared<ContainerObject>(ConstructionKey{}, rootContext);
    auto operation1 = object->initialize(std::move(config), parameters);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    object->opened_.set(0);
    object->crafting_.set(false);
    object->craftingProgress_.set(0);
    auto slotConfigResult = object->config_value("slotCount");
    if (!slotConfigResult)
        return std::unexpected(std::move(slotConfigResult.error()));
    auto slotConfig = std::move(*slotConfigResult);
    auto slotsResult = slotConfig.to_int();
    if (!slotsResult)
        return std::unexpected(std::move(slotsResult.error()));
    auto slots = std::move(*slotsResult);
    object->items_ = std::make_shared<ItemBag>(rootContext, slots);
    auto operation2 = object->netGroup.add_net_element(object->opened_);
    if (!operation2)
        return std::unexpected(std::move(operation2.error()));
    auto operation3 = object->netGroup.add_net_element(object->crafting_);
    if (!operation3)
        return std::unexpected(std::move(operation3.error()));
    auto operation4 = object->netGroup.add_net_element(object->craftingProgress_);
    if (!operation4)
        return std::unexpected(std::move(operation4.error()));
    auto operation5 = object->netGroup.add_net_element(object->itemsNetState_);
    if (!operation5)
        return std::unexpected(std::move(operation5.error()));
    object->craftingProgress_.set_interpolator(lerp<float, float>);
    return object;
}

std::expected<void, StarException> ContainerObject::init(World& world, EntityId entityId,
                                                         EntityMode mode) {
    if (mode == EntityMode::Master)
        interactive.set(true);
    auto operation1 = Object::init(world, entityId, mode);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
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
            auto seedConfig = std::move(*seedConfigResult);
            auto seedResult = seedConfig.to_uint();
            if (!seedResult)
                return std::unexpected(std::move(seedResult.error()));
            auto seed = std::move(*seedResult);
            auto levelConfigResult = config_value("level", level);
            if (!levelConfigResult)
                return std::unexpected(std::move(levelConfigResult.error()));
            auto levelConfig = std::move(*levelConfigResult);
            auto objectLevelResult = levelConfig.to_float();
            if (!objectLevelResult)
                return std::unexpected(std::move(objectLevelResult.error()));
            auto objectLevel = std::move(*objectLevelResult);
            level = objectLevel;
            auto adjustmentConfigResult = config_value("levelAdjustment", 0);
            if (!adjustmentConfigResult)
                return std::unexpected(std::move(adjustmentConfigResult.error()));
            auto adjustmentConfig = std::move(*adjustmentConfigResult);
            auto adjustmentResult = adjustmentConfig.to_float();
            if (!adjustmentResult)
                return std::unexpected(std::move(adjustmentResult.error()));
            auto adjustment = std::move(*adjustmentResult);
            level += adjustment;
            auto initialItemsResult = config_value("initialItems");
            if (!initialItemsResult)
                return std::unexpected(std::move(initialItemsResult.error()));
            auto initialItems = std::move(*initialItemsResult);
            if (!initialItems.is_null()) {
                auto itemsConfigResult = config_value("initialItems");
                if (!itemsConfigResult)
                    return std::unexpected(std::move(itemsConfigResult.error()));
                auto itemsConfig = std::move(*itemsConfigResult);
                auto itemsResult = itemsConfig.iterate_array();
                if (!itemsResult)
                    return std::unexpected(std::move(itemsResult.error()));
                auto items = std::move(*itemsResult);
                for (auto const& spec : items) {
                    auto itemDatabaseResult = root().item_database();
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
                    auto item = std::move(*itemResult);
                    auto operation2 = items_->add_items(std::move(item));
                    if (!operation2)
                        return std::unexpected(std::move(operation2.error()));
                }
            }
            auto poolConfigResult = config_value("treasurePools");
            if (!poolConfigResult)
                return std::unexpected(std::move(poolConfigResult.error()));
            auto poolConfig = std::move(*poolConfigResult);
            if (!poolConfig.is_null()) {
                auto poolsConfigResult = config_value("treasurePools");
                if (!poolsConfigResult)
                    return std::unexpected(std::move(poolsConfigResult.error()));
                auto poolsConfig = std::move(*poolsConfigResult);
                auto poolsResult = poolsConfig.to_array();
                if (!poolsResult)
                    return std::unexpected(std::move(poolsResult.error()));
                auto pools = std::move(*poolsResult);
                auto poolValueResult = root().random().sample_value(pools);
                if (!poolValueResult)
                    return std::unexpected(std::move(poolValueResult.error()));
                auto poolValue = std::move(*poolValueResult);
                auto poolResult = poolValue.to_string();
                if (!poolResult)
                    return std::unexpected(std::move(poolResult.error()));
                auto pool = std::move(*poolResult);
                auto treasureResult = root().treasure_database();
                if (!treasureResult)
                    return std::unexpected(std::move(treasureResult.error()));
                auto treasure = std::move(*treasureResult);
                auto operation3 = treasure->fill_with_treasure(items_, pool, level, ++seed);
                if (!operation3)
                    return std::unexpected(std::move(operation3.error()));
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
    auto operation1 = Object::update(dt, currentStep);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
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
            auto operation2 = currentWorld.get().add_entity(drop);
            if (!operation2)
                return std::unexpected(std::move(operation2.error()));
        }
        if (crafting_.get()) {
            if (auto ticked = tick_crafting_(dt); !ticked)
                return std::unexpected(std::move(ticked.error()));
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
                    auto cooldownConfig = std::move(*cooldownConfigResult);
                    auto cooldownResult = cooldownConfig.to_int();
                    if (!cooldownResult)
                        return std::unexpected(std::move(cooldownResult.error()));
                    auto cooldown = std::move(*cooldownResult);
                    autoCloseCooldown_ = cooldown;
                }
            }
        }
        ageItemsTimer_.update(currentWorld.get().epoch_time());
        auto interval = config_value("ageItemsEvery", 10).and_then([](Json const& value) {
            return value.to_double();
        });
        if (!interval)
            return std::unexpected(std::move(interval.error()));
        if (ageItemsTimer_.elapsed_time() > *interval) {
            auto multiplier =
                config_value("itemAgeMultiplier", 1.0f).and_then([](Json const& value) {
                    return value.to_double();
                });
            if (!multiplier)
                return std::unexpected(std::move(multiplier.error()));
            double elapsed = ageItemsTimer_.elapsed_time() * *multiplier;
            for (auto& item : items_->items()) {
                auto databaseResult = root().item_database();
                if (!databaseResult)
                    return std::unexpected(std::move(databaseResult.error()));
                auto database = std::move(*databaseResult);
                auto agedResult = database->age_item(item, elapsed);
                if (!agedResult)
                    return std::unexpected(std::move(agedResult.error()));
                auto aged = std::move(*agedResult);
                if (aged)
                    items_updated_();
            }
            ageItemsTimer_.set_elapsed_time(0.0);
        }
        if (std::exchange(runUpdatedCallback_, false)) {
            auto operation4 = recover_lua_script_error(scriptComponent.invoke("containerCallback"));
            if (!operation4)
                return std::unexpected(std::move(operation4.error()));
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
    auto assetsResult = root().assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    if (animationFrameCooldown_ <= 0) {
        if (opened_.get() != currentState_) {
            if (currentState_ == 0) {
                auto openConfigResult = config_value("openSounds");
                if (!openConfigResult)
                    return std::unexpected(std::move(openConfigResult.error()));
                auto openConfig = std::move(*openConfigResult);
                if (!openConfig.is_null()) {
                    auto soundsConfigResult = config_value("openSounds");
                    if (!soundsConfigResult)
                        return std::unexpected(std::move(soundsConfigResult.error()));
                    auto soundsConfig = std::move(*soundsConfigResult);
                    auto soundsResult = soundsConfig.to_array();
                    if (!soundsResult)
                        return std::unexpected(std::move(soundsResult.error()));
                    auto sounds = std::move(*soundsResult);
                    auto soundValueResult = root().random().sample_value(sounds);
                    if (!soundValueResult)
                        return std::unexpected(std::move(soundValueResult.error()));
                    auto soundValue = std::move(*soundValueResult);
                    auto soundNameResult = soundValue.to_string();
                    if (!soundNameResult)
                        return std::unexpected(std::move(soundNameResult.error()));
                    auto soundName = std::move(*soundNameResult);
                    auto audioResult = assets->audio(soundName);
                    if (!audioResult)
                        return std::unexpected(std::move(audioResult.error()));
                    auto audio = std::move(*audioResult);
                    auto instanceResult = AudioInstance::create(*audio);
                    if (!instanceResult)
                        return std::unexpected(std::move(instanceResult.error()));
                    auto instance = std::move(*instanceResult);
                    instance->set_position(position());
                    instance->set_range_multiplier(config()->soundEffectRangeMultiplier);
                    auto operation1 = renderCallback.add_audio(std::move(instance));
                    if (!operation1)
                        return std::unexpected(std::move(operation1.error()));
                }
            }
            auto openFrameConfigResult = config_value("openFrameIndex", 2);
            if (!openFrameConfigResult)
                return std::unexpected(std::move(openFrameConfigResult.error()));
            auto openFrameConfig = std::move(*openFrameConfigResult);
            auto openFrameResult = openFrameConfig.to_int();
            if (!openFrameResult)
                return std::unexpected(std::move(openFrameResult.error()));
            auto openFrame = std::move(*openFrameResult);
            if (currentState_ == openFrame) {
                auto closeConfigResult = config_value("closeSounds");
                if (!closeConfigResult)
                    return std::unexpected(std::move(closeConfigResult.error()));
                auto closeConfig = std::move(*closeConfigResult);
                if (!closeConfig.is_null()) {
                    auto soundsConfigResult = config_value("closeSounds");
                    if (!soundsConfigResult)
                        return std::unexpected(std::move(soundsConfigResult.error()));
                    auto soundsConfig = std::move(*soundsConfigResult);
                    auto soundsResult = soundsConfig.to_array();
                    if (!soundsResult)
                        return std::unexpected(std::move(soundsResult.error()));
                    auto sounds = std::move(*soundsResult);
                    auto soundValueResult = root().random().sample_value(sounds);
                    if (!soundValueResult)
                        return std::unexpected(std::move(soundValueResult.error()));
                    auto soundValue = std::move(*soundValueResult);
                    auto soundNameResult = soundValue.to_string();
                    if (!soundNameResult)
                        return std::unexpected(std::move(soundNameResult.error()));
                    auto soundName = std::move(*soundNameResult);
                    auto audioResult = assets->audio(soundName);
                    if (!audioResult)
                        return std::unexpected(std::move(audioResult.error()));
                    auto audio = std::move(*audioResult);
                    auto instanceResult = AudioInstance::create(*audio);
                    if (!instanceResult)
                        return std::unexpected(std::move(instanceResult.error()));
                    auto instance = std::move(*instanceResult);
                    instance->set_position(position());
                    instance->set_range_multiplier(config()->soundEffectRangeMultiplier);
                    auto operation2 = renderCallback.add_audio(std::move(instance));
                    if (!operation2)
                        return std::unexpected(std::move(operation2.error()));
                }
            }
            if (opened_.get() < currentState_)
                currentState_ -= 1;
            else
                currentState_ += 1;
            auto frameConfigResult = config_value("frameCooldown");
            if (!frameConfigResult)
                return std::unexpected(std::move(frameConfigResult.error()));
            auto frameConfig = std::move(*frameConfigResult);
            auto cooldownResult = frameConfig.to_int();
            if (!cooldownResult)
                return std::unexpected(std::move(cooldownResult.error()));
            auto cooldown = std::move(*cooldownResult);
            animationFrameCooldown_ = cooldown;
        } else {
            animationFrameCooldown_ = 0;
        }
    }
    return Object::collect_render_events(renderCallback);
}

std::expected<void, StarException>
ContainerObject::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    auto operation1 = Object::destroy(renderCallback);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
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
            auto operation2 = currentWorld.get().add_entity(drop);
            if (!operation2)
                return std::unexpected(std::move(operation2.error()));
        }
    }
    return {};
}

MessageResponseResult ContainerObject::receive_message(ConnectionId sendingConnection,
                                                       String const& message,
                                                       JsonArray const& args) {
    auto databaseResult = root().item_database();
    if (!databaseResult)
        return std::unexpected(std::move(databaseResult.error()));
    auto database = std::move(*databaseResult);
    auto start = message.equals_ignore_case("startCrafting");
    if (!start)
        return std::unexpected(std::move(start.error()));
    if (*start) {
        if (auto started = start_crafting(); !started)
            return std::unexpected(std::move(started.error()));
        return ChainableJsonMessageResponse(Json());
    }
    auto stop = message.equals_ignore_case("stopCrafting");
    if (!stop)
        return std::unexpected(std::move(stop.error()));
    if (*stop) {
        if (auto stopped = stop_crafting(); !stopped)
            return std::unexpected(std::move(stopped.error()));
        return ChainableJsonMessageResponse(Json());
    }
    auto matches2Result = message.equals_ignore_case("burnContainerContents");
    if (!matches2Result)
        return std::unexpected(std::move(matches2Result.error()));
    auto matches2 = std::move(*matches2Result);
    if (matches2) {
        auto operation3 = burn_container_contents();
        if (!operation3)
            return std::unexpected(std::move(operation3.error()));
        return ChainableJsonMessageResponse(Json());
    }
    auto matches3Result = message.equals_ignore_case("addItems");
    if (!matches3Result)
        return std::unexpected(std::move(matches3Result.error()));
    auto matches3 = std::move(*matches3Result);
    if (matches3) {
        auto itemArgResult = args.at(0);
        if (!itemArgResult)
            return std::unexpected(std::move(itemArgResult.error()));
        auto itemArg = std::move(*itemArgResult);
        auto itemResult = database->from_json(itemArg.get());
        if (!itemResult)
            return std::unexpected(std::move(itemResult.error()));
        auto item = std::move(*itemResult);
        auto resultResult = do_add_items_(item);
        if (!resultResult)
            return std::unexpected(std::move(resultResult.error()));
        auto result = std::move(*resultResult);
        return ChainableJsonMessageResponse(item_safe_descriptor(result).to_json());
    }
    auto matches4Result = message.equals_ignore_case("putItems");
    if (!matches4Result)
        return std::unexpected(std::move(matches4Result.error()));
    auto matches4 = std::move(*matches4Result);
    if (matches4) {
        auto slotArgResult = args.at(0);
        if (!slotArgResult)
            return std::unexpected(std::move(slotArgResult.error()));
        auto slotArg = std::move(*slotArgResult);
        auto slotResult = slotArg.get().to_uint();
        if (!slotResult)
            return std::unexpected(std::move(slotResult.error()));
        auto slot = std::move(*slotResult);
        auto itemArgResult = args.at(1);
        if (!itemArgResult)
            return std::unexpected(std::move(itemArgResult.error()));
        auto itemArg = std::move(*itemArgResult);
        auto itemResult = database->from_json(itemArg.get());
        if (!itemResult)
            return std::unexpected(std::move(itemResult.error()));
        auto item = std::move(*itemResult);
        auto resultResult = do_put_items_(slot, item);
        if (!resultResult)
            return std::unexpected(std::move(resultResult.error()));
        auto result = std::move(*resultResult);
        return ChainableJsonMessageResponse(item_safe_descriptor(result).to_json());
    }
    auto matches5Result = message.equals_ignore_case("takeItems");
    if (!matches5Result)
        return std::unexpected(std::move(matches5Result.error()));
    auto matches5 = std::move(*matches5Result);
    if (matches5) {
        auto slotArgResult = args.at(0);
        if (!slotArgResult)
            return std::unexpected(std::move(slotArgResult.error()));
        auto slotArg = std::move(*slotArgResult);
        auto slotResult = slotArg.get().to_uint();
        if (!slotResult)
            return std::unexpected(std::move(slotResult.error()));
        auto slot = std::move(*slotResult);
        auto countArgResult = args.at(1);
        if (!countArgResult)
            return std::unexpected(std::move(countArgResult.error()));
        auto countArg = std::move(*countArgResult);
        auto countResult = countArg.get().to_uint();
        if (!countResult)
            return std::unexpected(std::move(countResult.error()));
        auto count = std::move(*countResult);
        auto resultResult = do_take_items_(slot, count);
        if (!resultResult)
            return std::unexpected(std::move(resultResult.error()));
        auto result = std::move(*resultResult);
        return ChainableJsonMessageResponse(item_safe_descriptor(result).to_json());
    }
    auto matches6Result = message.equals_ignore_case("swapItems");
    if (!matches6Result)
        return std::unexpected(std::move(matches6Result.error()));
    auto matches6 = std::move(*matches6Result);
    if (matches6) {
        auto slotArgResult = args.at(0);
        if (!slotArgResult)
            return std::unexpected(std::move(slotArgResult.error()));
        auto slotArg = std::move(*slotArgResult);
        auto slotResult = slotArg.get().to_uint();
        if (!slotResult)
            return std::unexpected(std::move(slotResult.error()));
        auto slot = std::move(*slotResult);
        auto itemArgResult = args.at(1);
        if (!itemArgResult)
            return std::unexpected(std::move(itemArgResult.error()));
        auto itemArg = std::move(*itemArgResult);
        auto itemResult = database->from_json(itemArg.get());
        if (!itemResult)
            return std::unexpected(std::move(itemResult.error()));
        auto item = std::move(*itemResult);
        auto combineArg = args.get(2);
        auto combineResult = combineArg.opt_bool();
        if (!combineResult)
            return std::unexpected(std::move(combineResult.error()));
        auto combine = std::move(*combineResult);
        auto resultResult = do_swap_items_(slot, item, combine.value_or(true));
        if (!resultResult)
            return std::unexpected(std::move(resultResult.error()));
        auto result = std::move(*resultResult);
        return ChainableJsonMessageResponse(item_safe_descriptor(result).to_json());
    }
    auto matches7Result = message.equals_ignore_case("applyAugment");
    if (!matches7Result)
        return std::unexpected(std::move(matches7Result.error()));
    auto matches7 = std::move(*matches7Result);
    if (matches7) {
        auto slotArgResult = args.at(0);
        if (!slotArgResult)
            return std::unexpected(std::move(slotArgResult.error()));
        auto slotArg = std::move(*slotArgResult);
        auto slotResult = slotArg.get().to_uint();
        if (!slotResult)
            return std::unexpected(std::move(slotResult.error()));
        auto slot = std::move(*slotResult);
        auto itemArgResult = args.at(1);
        if (!itemArgResult)
            return std::unexpected(std::move(itemArgResult.error()));
        auto itemArg = std::move(*itemArgResult);
        auto itemResult = database->from_json(itemArg.get());
        if (!itemResult)
            return std::unexpected(std::move(itemResult.error()));
        auto item = std::move(*itemResult);
        auto resultResult = do_apply_augment_(slot, item);
        if (!resultResult)
            return std::unexpected(std::move(resultResult.error()));
        auto result = std::move(*resultResult);
        return ChainableJsonMessageResponse(item_safe_descriptor(result).to_json());
    }
    auto matches8Result = message.equals_ignore_case("consumeItems");
    if (!matches8Result)
        return std::unexpected(std::move(matches8Result.error()));
    auto matches8 = std::move(*matches8Result);
    if (matches8) {
        auto descriptorArgResult = args.at(0);
        if (!descriptorArgResult)
            return std::unexpected(std::move(descriptorArgResult.error()));
        auto descriptorArg = std::move(*descriptorArgResult);
        auto descriptorResult = ItemDescriptor::create(descriptorArg.get());
        if (!descriptorResult)
            return std::unexpected(std::move(descriptorResult.error()));
        auto descriptor = std::move(*descriptorResult);
        auto resultResult = do_consume_items_(descriptor);
        if (!resultResult)
            return std::unexpected(std::move(resultResult.error()));
        auto result = std::move(*resultResult);
        return ChainableJsonMessageResponse(Json(result));
    }
    auto matches9Result = message.equals_ignore_case("consumeItemsAt");
    if (!matches9Result)
        return std::unexpected(std::move(matches9Result.error()));
    auto matches9 = std::move(*matches9Result);
    if (matches9) {
        auto slotArgResult = args.at(0);
        if (!slotArgResult)
            return std::unexpected(std::move(slotArgResult.error()));
        auto slotArg = std::move(*slotArgResult);
        auto slotResult = slotArg.get().to_uint();
        if (!slotResult)
            return std::unexpected(std::move(slotResult.error()));
        auto slot = std::move(*slotResult);
        auto countArgResult = args.at(1);
        if (!countArgResult)
            return std::unexpected(std::move(countArgResult.error()));
        auto countArg = std::move(*countArgResult);
        auto countResult = countArg.get().to_uint();
        if (!countResult)
            return std::unexpected(std::move(countResult.error()));
        auto count = std::move(*countResult);
        auto resultResult = do_consume_items_(slot, count);
        if (!resultResult)
            return std::unexpected(std::move(resultResult.error()));
        auto result = std::move(*resultResult);
        return ChainableJsonMessageResponse(Json(result));
    }
    auto matches10Result = message.equals_ignore_case("clearContainer");
    if (!matches10Result)
        return std::unexpected(std::move(matches10Result.error()));
    auto matches10 = std::move(*matches10Result);
    if (matches10) {
        auto itemsResult = do_clear_container_();
        if (!itemsResult)
            return std::unexpected(std::move(itemsResult.error()));
        auto items = std::move(*itemsResult);
        JsonArray result;
        for (auto const& item : items)
            result.push_back(item_safe_descriptor(item).to_json());
        return ChainableJsonMessageResponse(std::move(result));
    }
    return Object::receive_message(sendingConnection, message, args);
}

std::expected<InteractAction, StarException> ContainerObject::interact(InteractRequest const&) {
    return InteractAction(InteractActionType::OpenContainer, entity_id(), Json());
}

std::expected<Json, StarException> ContainerObject::container_gui_config() const {
    auto assetsResult = root().assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    auto configResult = config_value("uiConfig");
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);
    auto pathResult = config.to_string();
    if (!pathResult)
        return std::unexpected(std::move(pathResult.error()));
    auto path = std::move(*pathResult);
    auto resolvedResult = path.replace("<slots>", Star::to_string(items_->size()));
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
    auto assets = std::move(*assetsResult);
    auto categoriesResult = assets->json("/items/categories.config:labels");
    if (!categoriesResult)
        return std::unexpected(std::move(categoriesResult.error()));
    auto categories = std::move(*categoriesResult);
    return categories.get_string(Object::category(), Object::category());
}

std::expected<ItemDescriptor, StarException> ContainerObject::icon_item() const {
    auto configResult = config_value("hasWindowIcon", true);
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto config = std::move(*configResult);
    auto hasIconResult = config.to_bool();
    if (!hasIconResult)
        return std::unexpected(std::move(hasIconResult.error()));
    auto hasIcon = std::move(*hasIconResult);
    if (hasIcon) {
        auto objectNameResult = name();
        if (!objectNameResult)
            return std::unexpected(std::move(objectNameResult.error()));
        auto objectName = std::move(*objectNameResult);
        return ItemDescriptor::create(objectName, 1);
    }
    return ItemDescriptor();
}

std::shared_ptr<ItemBag const> ContainerObject::item_bag() const {
    return items_;
}

std::expected<void, StarException> ContainerObject::container_open() {
    auto frameConfigResult = config_value("openFrameIndex", 2);
    if (!frameConfigResult)
        return std::unexpected(std::move(frameConfigResult.error()));
    auto frameConfig = std::move(*frameConfigResult);
    auto frameResult = frameConfig.to_int();
    if (!frameResult)
        return std::unexpected(std::move(frameResult.error()));
    auto frame = std::move(*frameResult);
    opened_.set(frame);
    count_++;
    auto cooldownConfigResult = config_value("autoCloseCooldown");
    if (!cooldownConfigResult)
        return std::unexpected(std::move(cooldownConfigResult.error()));
    auto cooldownConfig = std::move(*cooldownConfigResult);
    auto cooldownResult = cooldownConfig.to_int();
    if (!cooldownResult)
        return std::unexpected(std::move(cooldownResult.error()));
    auto cooldown = std::move(*cooldownResult);
    autoCloseCooldown_ = cooldown;
    return {};
}

std::expected<void, StarException> ContainerObject::container_close() {
    --count_;
    if (count_ <= 0) {
        count_ = 0;
        opened_.set(0);
    }
    return {};
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::add_items(std::shared_ptr<Item> const& items) {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult =
            currentWorld.get().send_entity_message(entity_id(), "addItems",
                                                   {item_safe_descriptor(items).to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([owner = std::ref(root())](
                                Json res) -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().item_database();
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
    auto result = std::move(*resultResult);
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(result));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::put_items(std::size_t pos, std::shared_ptr<Item> const& items) {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult =
            currentWorld.get().send_entity_message(entity_id(), "putItems",
                                                   {item_safe_descriptor(items).to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([owner = std::ref(root())](
                                Json res) -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().item_database();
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
    auto result = std::move(*resultResult);
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(result));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::take_items(std::size_t slot, std::size_t count) {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult =
            currentWorld.get().send_entity_message(entity_id(), "takeItems", {slot, count});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([owner = std::ref(root())](
                                Json res) -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().item_database();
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
    auto result = std::move(*resultResult);
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(result));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::swap_items(std::size_t slot, std::shared_ptr<Item> const& items, bool tryCombine) {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult =
            currentWorld.get().send_entity_message(entity_id(), "swapItems",
                                                   {slot, item_safe_descriptor(items).to_json(),
                                                    tryCombine});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([owner = std::ref(root())](
                                Json res) -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().item_database();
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
    auto result = std::move(*resultResult);
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(result));
}

std::expected<RpcPromise<std::shared_ptr<Item>>, StarException>
ContainerObject::apply_augment(std::size_t slot, std::shared_ptr<Item> const& augment) {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult =
            currentWorld.get().send_entity_message(entity_id(), "applyAugment",
                                                   {slot, item_safe_descriptor(augment).to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([owner = std::ref(root())](
                                Json res) -> std::expected<std::shared_ptr<Item>, StarException> {
            auto databaseResult = owner.get().item_database();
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
    auto result = std::move(*resultResult);
    return RpcPromise<std::shared_ptr<Item>>::make_fulfilled(std::move(result));
}

std::expected<RpcPromise<bool>, StarException>
ContainerObject::consume_items(ItemDescriptor const& descriptor) {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult = currentWorld.get().send_entity_message(entity_id(), "consumeItems",
                                                                    {descriptor.to_json()});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([](Json res) { return res.to_bool(); });
    }
    auto resultResult = do_consume_items_(descriptor);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    auto result = std::move(*resultResult);
    return RpcPromise<bool>::make_fulfilled(result);
}

std::expected<RpcPromise<bool>, StarException> ContainerObject::consume_items(std::size_t pos,
                                                                              std::size_t count) {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult =
            currentWorld.get().send_entity_message(entity_id(), "consumeItemsAt", {pos, count});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([](Json res) { return res.to_bool(); });
    }
    auto resultResult = do_consume_items_(pos, count);
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    auto result = std::move(*resultResult);
    return RpcPromise<bool>::make_fulfilled(result);
}

std::expected<RpcPromise<List<std::shared_ptr<Item>>>, StarException>
ContainerObject::clear_container() {
    if (is_slave()) {
        auto currentWorldResult = world();
        if (!currentWorldResult)
            return std::unexpected(std::move(currentWorldResult.error()));
        auto currentWorld = std::move(*currentWorldResult);
        auto promiseResult =
            currentWorld.get().send_entity_message(entity_id(), "clearContainer", {});
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.wrap([owner = std::ref(root())](Json res)
                                -> std::expected<List<std::shared_ptr<Item>>, StarException> {
            auto databaseResult = owner.get().item_database();
            if (!databaseResult)
                return std::unexpected(std::move(databaseResult.error()));
            auto database = std::move(*databaseResult);
            auto entriesResult = res.to_array();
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
                auto item = std::move(*itemResult);
                items.push_back(std::move(item));
            }
            return items;
        });
    }
    auto resultResult = do_clear_container_();
    if (!resultResult)
        return std::unexpected(std::move(resultResult.error()));
    auto result = std::move(*resultResult);
    return RpcPromise<List<std::shared_ptr<Item>>>::make_fulfilled(std::move(result));
}

bool ContainerObject::is_crafting() const {
    return crafting_.get();
}

std::expected<void, StarException> ContainerObject::start_crafting() {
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
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto currentWorld = std::move(*currentWorldResult);
    if (is_slave()) {
        auto operation1 =
            currentWorld.get().send_entity_message(entity_id(), "burnContainerContents");
        if (!operation1)
            return std::unexpected(std::move(operation1.error()));
    } else {
        if (auto stopped = stop_crafting(); !stopped)
            return std::unexpected(std::move(stopped.error()));
        auto fuelConfigResult = currentWorld.get().get_property("ship.fuel", 0);
        if (!fuelConfigResult)
            return std::unexpected(std::move(fuelConfigResult.error()));
        auto fuelConfig = std::move(*fuelConfigResult);
        auto levelResult = fuelConfig.to_uint();
        if (!levelResult)
            return std::unexpected(std::move(levelResult.error()));
        auto level = std::move(*levelResult);
        auto maxConfigResult = currentWorld.get().get_property("ship.maxFuel", 0);
        if (!maxConfigResult)
            return std::unexpected(std::move(maxConfigResult.error()));
        auto maxConfig = std::move(*maxConfigResult);
        auto maxLevelResult = maxConfig.to_uint();
        if (!maxLevelResult)
            return std::unexpected(std::move(maxLevelResult.error()));
        auto maxLevel = std::move(*maxLevelResult);
        for (auto& item : items_->items()) {
            if (level > maxLevel)
                level = maxLevel;
            if (maxLevel == level)
                break;
            auto leftToFill = maxLevel - level;
            if (item) {
                auto itemFuelConfigResult = item->instance_value("fuelAmount", 0);
                if (!itemFuelConfigResult)
                    return std::unexpected(std::move(itemFuelConfigResult.error()));
                auto itemFuelConfig = std::move(*itemFuelConfigResult);
                auto fuelSingleResult = itemFuelConfig.to_uint();
                if (!fuelSingleResult)
                    return std::unexpected(std::move(fuelSingleResult.error()));
                auto fuelSingle = std::move(*fuelSingleResult);
                if (fuelSingle > 0) {
                    auto count = std::min<std::uint64_t>((leftToFill + fuelSingle - 1) / fuelSingle,
                                                         item->count());
                    level = std::min(maxLevel, level + fuelSingle * count);
                    auto consumed = item->consume(count);
                    if constexpr (Star::DEBUG_ENABLED) {
                        Star::star_assert_failed((consumed));
                    }
                    ((void)(consumed));
                }
            }
        }
        items_updated_();
        auto operation3 = currentWorld.get().set_property("ship.fuel", level);
        if (!operation3)
            return std::unexpected(std::move(operation3.error()));
    }
    return {};
}

std::expected<void, StarException> ContainerObject::get_net_states(bool initial) {
    auto operation1 = Object::get_net_states(initial);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    if (itemsNetState_.pull_updated()) {
        DataStreamReader ds(itemsNetState_.get().span());
        auto operation2 = items_->read(ds);
        if (!operation2)
            return std::unexpected(std::move(operation2.error()));
        items_updated_();
    }
    return {};
}

std::expected<void, StarException> ContainerObject::set_net_states() {
    auto operation1 = Object::set_net_states();
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    if (std::exchange(itemsUpdated_, false)) {
        DataStreamBuffer ds;
        auto operation2 = items_->write(ds);
        if (!operation2)
            return std::unexpected(std::move(operation2.error()));
        itemsNetState_.set(ds.take_data());
    }
    return {};
}

std::expected<void, StarException> ContainerObject::read_stored_data(Json const& diskStore) {
    auto operation1 = Object::read_stored_data(diskStore);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    auto openedResult = diskStore.get_int("opened");
    if (!openedResult)
        return std::unexpected(std::move(openedResult.error()));
    auto opened = std::move(*openedResult);
    opened_.set(opened);
    auto currentStateResult = diskStore.get_int("currentState");
    if (!currentStateResult)
        return std::unexpected(std::move(currentStateResult.error()));
    auto currentState = std::move(*currentStateResult);
    currentState_ = currentState;
    auto crafting = diskStore.get_bool("crafting");
    if (!crafting)
        return std::unexpected(std::move(crafting.error()));
    crafting_.set(*crafting);
    auto progress = diskStore.get_float("craftingProgress");
    if (!progress)
        return std::unexpected(std::move(progress.error()));
    craftingProgress_.set(*progress);
    auto initializedResult = diskStore.get_bool("initialized");
    if (!initializedResult)
        return std::unexpected(std::move(initializedResult.error()));
    auto initialized = std::move(*initializedResult);
    initialized_ = initialized;
    auto itemsConfigResult = diskStore.get("items");
    if (!itemsConfigResult)
        return std::unexpected(std::move(itemsConfigResult.error()));
    auto itemsConfig = std::move(*itemsConfigResult);
    auto itemsResult = ItemBag::load_store(root(), itemsConfig);
    if (!itemsResult)
        return std::unexpected(std::move(itemsResult.error()));
    auto items = std::move(*itemsResult);
    items_ = std::make_shared<ItemBag>(std::move(items));
    auto timer = diskStore.get("ageItemsTimer").and_then(EpochTimer::from_json);
    if (!timer)
        return std::unexpected(std::move(timer.error()));
    ageItemsTimer_ = *timer;
    auto slotsConfigResult = config_value("slotCount");
    if (!slotsConfigResult)
        return std::unexpected(std::move(slotsConfigResult.error()));
    auto slotsConfig = std::move(*slotsConfigResult);
    auto slotsResult = slotsConfig.to_uint();
    if (!slotsResult)
        return std::unexpected(std::move(slotsResult.error()));
    auto slots = std::move(*slotsResult);
    auto overflowResult = items_->resize(slots);
    if (!overflowResult)
        return std::unexpected(std::move(overflowResult.error()));
    auto overflow = std::move(*overflowResult);
    lostItems_.append_range(std::move(overflow));
    return {};
}

std::expected<Json, StarException> ContainerObject::write_stored_data() const {
    auto storedResult = Object::write_stored_data();
    if (!storedResult)
        return std::unexpected(std::move(storedResult.error()));
    auto stored = std::move(*storedResult);
    auto itemsResult = items_->disk_store();
    if (!itemsResult)
        return std::unexpected(std::move(itemsResult.error()));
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
    auto database = root().item_database();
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
        auto group = recipeGroup->to_string();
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

    auto database = root().item_database();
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
            return std::unexpected(std::move(added.error()));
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
                return std::unexpected(std::move(resultResult.error()));
            auto result = std::move(*resultResult);
            auto operation1 = items_->set_item(slot, std::move(result));
            if (!operation1)
                return std::unexpected(std::move(operation1.error()));
        }
    }
    return item;
}

std::expected<bool, StarException>
ContainerObject::do_consume_items_(ItemDescriptor const& descriptor) {
    if (items_->consume_items(descriptor)) {
        items_updated_();
        return true;
    }
    return false;
}

std::expected<bool, StarException> ContainerObject::do_consume_items_(std::size_t slot,
                                                                      std::size_t count) {
    auto consumedResult = items_->consume_items(slot, count);
    if (!consumedResult)
        return std::unexpected(std::move(consumedResult.error()));
    auto consumed = std::move(*consumedResult);
    if (consumed) {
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
