import std;
import star.algorithm;
import star.json;
import star.json_extra;
import star.xx_hash;
import star.id_map;
import star.game_types;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.strong_typedef;
import star.rpc_promise;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.random;
import star.weighted_pool;
import star.ordered_set;
import star.byte_array;
import star.data_stream_devices;

typedef struct ZSTD_CCtx_s ZSTD_CCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef struct ZSTD_DCtx_s ZSTD_DCtx;  // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_DCtx ZSTD_DStream;        // NOLINT(readability-identifier-naming): zstd C API.
typedef ZSTD_CCtx ZSTD_CStream;        // NOLINT(readability-identifier-naming): zstd C API.
import star.zstd_compression;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.image;
import star.a_star;
import star.periodic_function;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.renderer;
import star.lua_root;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.pane;
import star.inventory_types;
import star.item_descriptor;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.container_entity;

import star.container_interactor;

import star.game_timers;

import star.inventory;
import star.widget_parsing;
import star.gui_reader;
import star.host_address;
import star.sky_types;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.chat_types;
import star.ai_types;
import star.socket;
import star.tcp;
import star.liquid_types;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.tile_modification;
import star.wiring;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.net_packet_socket;
import star.universe_connection;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe
import star.universe_client;
import star.item;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.item_grid_widget;
import star.button_group;
import star.button_widget;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.portrait_widget;
import star.pane_manager;
import star.label_widget;
import star.image_widget;
import star.interface_cursor;
import star.registered_pane_manager;
import star.main_interface_types;
import star.uuid;
import star.warping;
import star.main_interface;

import star.merchant_interface;
import star.augment_item;
import star.interaction_types;

import star.simple_tooltip;
import star.object_item;
import star.item_tooltip;
import star.player_tech;
import star.tech_database;

import star.player_inventory;
import star.player_companions;
import star.statistics;
import star.optional;

namespace Star {

InventoryPane::InventoryPane(GuiContext& guiContext, MainInterface& parent)
    : Pane(guiContext),
      parent_(parent) {}

std::expected<std::shared_ptr<InventoryPane>, StarException>
InventoryPane::create(GuiContext& guiContext, MainInterface& parent, std::shared_ptr<Player> player,
                      std::shared_ptr<ContainerInteractor> containerInteractor) {
    auto pane = std::shared_ptr<InventoryPane>(new InventoryPane(guiContext, parent));
    auto base = pane->initialize_pane();
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto initialized = pane->initialize_(std::move(player), std::move(containerInteractor));
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException>
InventoryPane::initialize_(std::shared_ptr<Player> player,
                           std::shared_ptr<ContainerInteractor> containerInteractor) {
    player_ = std::move(player);
    containerInteractor_ = std::move(containerInteractor);

    GuiReader invWindowReader(context());
    auto assetsResult1 = context().root().assets();
    if (!assetsResult1)
        return std::unexpected(std::move(assetsResult1.error()));
    auto jsonResult2 =
        std::move(*assetsResult1)->json("/interface/windowconfig/playerinventory.config");
    if (!jsonResult2)
        return std::unexpected(std::move(jsonResult2.error()));
    auto config = std::move(*jsonResult2);

    auto leftClickCallback = [this](String const& bagType,
                                    Widget& widget) -> std::expected<void, StarException> {
        if (!parent_)
            return std::unexpected(StarException("Inventory pane is detached from its interface"));
        auto& parent = parent_->get();
        auto grid = convert_ref<ItemGridWidget>(widget);
        if (!grid)
            return std::unexpected(std::move(grid.error()));
        auto& itemGrid = grid->get();
        auto index = itemGrid.selected_index();
        if (index >= itemGrid.bag_size() || !std::in_range<std::uint8_t>(index))
            return {};
        InventorySlot inventorySlot = BagSlot{bagType, static_cast<std::uint8_t>(index)};

        auto inventory = player_->inventory();
        if (context().shift_held()) {
            {
                auto selectedItemResult4 = itemGrid.selected_item();
                if (!selectedItemResult4)
                    return std::unexpected(std::move(selectedItemResult4.error()));
                if (auto sourceItem = std::move(*selectedItemResult4)) {
                    if (auto activeMerchantPane = parent.active_merchant_pane()) {
                        auto withdrawnItem = inventory->take_slot(inventorySlot);
                        if (!withdrawnItem)
                            return std::unexpected(std::move(withdrawnItem.error()));
                        auto merchantRemainder =
                            activeMerchantPane->add_items(std::move(*withdrawnItem));
                        if (!merchantRemainder)
                            return std::unexpected(std::move(merchantRemainder.error()));
                        auto remainder = std::move(*merchantRemainder);
                        if (remainder && !remainder->empty()) {
                            auto restoredRemainder = inventory->set_item(inventorySlot, remainder);
                            if (!restoredRemainder)
                                return std::unexpected(std::move(restoredRemainder.error()));
                        }
                    } else if (containerInteractor_->container_open()) {
                        auto withdrawnItem = inventory->take_slot(inventorySlot);
                        if (!withdrawnItem)
                            return std::unexpected(std::move(withdrawnItem.error()));
                        auto addToContainerResult9 =
                            containerInteractor_->add_to_container(sourceItem);
                        if (!addToContainerResult9)
                            return std::unexpected(std::move(addToContainerResult9.error()));
                        containerSource_ = inventorySlot;
                        expectingSwap_ = true;
                    } else {
                        for (std::shared_ptr<Pane>& pane : parent.pane_manager().get_all_panes()) {
                            auto itemsToTransfer = inventory->items_at(inventorySlot);
                            if (!itemsToTransfer)
                                return std::unexpected(std::move(itemsToTransfer.error()));
                            auto shiftItemFromInventoryResult11 =
                                pane->shift_item_from_inventory(std::move(*itemsToTransfer));
                            if (!shiftItemFromInventoryResult11)
                                return std::unexpected(
                                    std::move(shiftItemFromInventoryResult11.error()));
                            auto remainder = std::move(*shiftItemFromInventoryResult11);
                            if (remainder.has_value()) {
                                auto storedRemainder =
                                    inventory->set_item(inventorySlot,
                                                        remainder.value_or(
                                                            std::shared_ptr<Item>{}));
                                if (!storedRemainder)
                                    return std::unexpected(std::move(storedRemainder.error()));
                                break;
                            }
                        }
                    }
                }
            }
        } else {
            auto swapped = inventory->shift_swap(inventorySlot);
            if (!swapped)
                return std::unexpected(std::move(swapped.error()));
        }

        return {};
    };

    auto rightClickCallback = [this](InventorySlot slot) -> std::expected<void, StarException> {
        auto inventory = player_->inventory();
        {
            auto slotContents = inventory->items_at(slot);
            if (!slotContents)
                return std::unexpected(std::move(slotContents.error()));
            if (std::shared_ptr<Item> slotItem = std::move(*slotContents)) {
                auto swapItem = inventory->swap_slot_item();
                if (!swapItem || swapItem->empty() ||
                    swapItem->could_stack(optional_ref(slotItem))) {
                    std::uint64_t count = swapItem ? swapItem->could_stack(optional_ref(slotItem))
                                                   : slotItem->max_stack();
                    if (context().shift_held())
                        count =
                            std::max<std::uint64_t>(1,
                                                    std::min<std::uint64_t>(count,
                                                                            slotItem->count() / 2));
                    else
                        count = 1;

                    {
                        auto takeResult15 = slotItem->take(count);
                        if (!takeResult15)
                            return std::unexpected(std::move(takeResult15.error()));
                        if (auto taken = std::move(*takeResult15)) {
                            if (swapItem)
                                swapItem->stack_with(optional_ref(taken));
                            else {
                                auto assignedSwapItem = inventory->set_swap_slot_item(taken);
                                if (!assignedSwapItem)
                                    return std::unexpected(std::move(assignedSwapItem.error()));
                            }
                        }
                    }
                } else if (auto augment = as<AugmentItem>(swapItem)) {
                    {
                        auto applyToResult17 = augment->apply_to(slotItem);
                        if (!applyToResult17)
                            return std::unexpected(std::move(applyToResult17.error()));
                        if (auto augmented = std::move(*applyToResult17)) {
                            auto storedAugmentedItem = inventory->set_item(slot, augmented);
                            if (!storedAugmentedItem)
                                return std::unexpected(std::move(storedAugmentedItem.error()));
                        }
                    }
                }
            } else if (auto swapSlot = inventory->swap_slot_item()) {
                if (std::holds_alternative<EquipmentSlot>(slot)) {
                    if (inventory->item_allowed_as_equipment(swapSlot,
                                                             std::get<EquipmentSlot>(slot))) {
                        auto takeResult19 = swapSlot->take(1);
                        if (!takeResult19)
                            return std::unexpected(std::move(takeResult19.error()));
                        auto equippedItem = inventory->set_item(slot, std::move(*takeResult19));
                        if (!equippedItem)
                            return std::unexpected(std::move(equippedItem.error()));
                    }
                } else if (std::holds_alternative<TrashSlot>(slot)) {
                    auto takeResult21 = swapSlot->take(1);
                    if (!takeResult21)
                        return std::unexpected(std::move(takeResult21.error()));
                    auto trashedItem = inventory->set_item(slot, std::move(*takeResult21));
                    if (!trashedItem)
                        return std::unexpected(std::move(trashedItem.error()));
                } else if (std::holds_alternative<BagSlot>(slot)) {
                    {
                        auto bagAcceptsItem =
                            inventory->item_allowed_in_bag(swapSlot,
                                                           std::get<BagSlot>(slot).bagName);
                        if (!bagAcceptsItem)
                            return std::unexpected(std::move(bagAcceptsItem.error()));
                        if (std::move(*bagAcceptsItem)) {
                            auto takeResult24 = swapSlot->take(1);
                            if (!takeResult24)
                                return std::unexpected(std::move(takeResult24.error()));
                            auto storedBagItem =
                                inventory->set_item(slot, std::move(*takeResult24));
                            if (!storedBagItem)
                                return std::unexpected(std::move(storedBagItem.error()));
                        }
                    }
                }
            }
        }

        return {};
    };

    auto bagGridCallback =
        [rightClickCallback](String const& bagType,
                             Widget& widget) -> std::expected<void, StarException> {
        auto grid = convert_ref<ItemGridWidget>(widget);
        if (!grid)
            return std::unexpected(std::move(grid.error()));
        auto index = grid->get().selected_index();
        if (index >= grid->get().bag_size() || !std::in_range<std::uint8_t>(index))
            return {};
        auto slot = BagSlot{bagType, static_cast<std::uint8_t>(index)};
        auto rightClickCallbackResult27 = rightClickCallback(slot);
        if (!rightClickCallbackResult27)
            return std::unexpected(std::move(rightClickCallbackResult27.error()));

        return {};
    };

    auto middleClick = [this](Widget& widget) -> std::expected<void, StarException> {
        if (!player_->in_world())
            return {};

        auto grid = convert_ref<ItemGridWidget>(widget);
        if (!grid)
            return std::unexpected(std::move(grid.error()));
        auto selected = grid->get().selected_item();
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        if (auto item = as<ObjectItem>(std::move(*selected))) {
            auto configured = item->instance_value("interactAction");
            if (!configured)
                return std::unexpected(std::move(configured.error()));
            if (*configured) {
                auto name = configured->to_string();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto type = parse_interact_action_type(*name);
                if (!type)
                    return std::unexpected(std::move(type.error()));
                if (can_open_from_inventory(*type)) {
                    auto data = item->instance_value("interactData", Json());
                    if (!data)
                        return std::unexpected(std::move(data.error()));
                    if (data->is_type(Json::Type::Object)) {
                        auto updated = data->set("openWithInventory", false);
                        if (!updated)
                            return std::unexpected(std::move(updated.error()));
                        *data = std::move(*updated);
                    }
                    return player_->interact(
                        InteractAction{*type, NULL_ENTITY_ID, std::move(*data)});
                }
            }
        }
        return {};
    };

    auto getResult37 = config.get("bagConfig");
    if (!getResult37)
        return std::unexpected(std::move(getResult37.error()));
    Json itemBagConfig = std::move(*getResult37);
    auto toObjectResult38 = itemBagConfig.to_object();
    if (!toObjectResult38)
        return std::unexpected(std::move(toObjectResult38.error()));
    auto bagOrder = std::move(*toObjectResult38).keys();
    if (bagOrder.empty())
        return std::unexpected(GuiException("Inventory needs at least one item bag"));
    auto sortByComputedValueResult41 =
        sort_by_key(bagOrder,
                    [&itemBagConfig](
                        String const& name) -> std::expected<std::int64_t, StarException> {
                        auto getResult39 = itemBagConfig.get(name);
                        if (!getResult39)
                            return std::unexpected(std::move(getResult39.error()));
                        auto getIntResult40 = std::move(*getResult39).get_int("order", 0);
                        if (!getIntResult40)
                            return std::unexpected(std::move(getIntResult40.error()));
                        return std::move(*getIntResult40);
                    });
    if (!sortByComputedValueResult41)
        return std::unexpected(std::move(sortByComputedValueResult41.error()));
    for (auto const& name : bagOrder) {
        auto getResult42 = itemBagConfig.get(name);
        if (!getResult42)
            return std::unexpected(std::move(getResult42.error()));
        auto getStringResult43 = std::move(*getResult42).get_string("itemGrid");
        if (!getStringResult43)
            return std::unexpected(std::move(getStringResult43.error()));
        auto itemGrid = std::move(*getStringResult43);
        invWindowReader.register_callback(itemGrid,
                                          [leftClickCallback, name](Widget& widget) mutable
                                              -> std::expected<void, StarException> {
                                              return leftClickCallback(name, widget);
                                          });
        invWindowReader.register_callback(itemGrid + ".right",
                                          [bagGridCallback, name](Widget& widget) mutable
                                              -> std::expected<void, StarException> {
                                              return bagGridCallback(name, widget);
                                          });
        invWindowReader.register_callback(itemGrid + ".middle", middleClick);
    }

    invWindowReader.register_callback("close",
                                      [this](Widget&) -> std::expected<void, StarException> {
                                          dismiss();

                                          return {};
                                      });

    invWindowReader
        .register_callback("sort", [this](Widget&) -> std::expected<void, StarException> {
            auto condensedStacks = player_->inventory()->condense_bag_stacks(selectedTab_);
            if (!condensedStacks)
                return std::unexpected(std::move(condensedStacks.error()));
            auto sortedBag = player_->inventory()->sort_bag(selectedTab_);
            if (!sortedBag)
                return std::unexpected(std::move(sortedBag.error()));
            // Don't show sorted items as new items
            auto& grid = *itemGrids_[selectedTab_];
            auto updated = grid.update_item_state();
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            grid.clear_changed_slots();

            return {};
        });

    invWindowReader.register_callback(
        "gridModeSelector", [this](Widget& widget) -> std::expected<void, StarException> {
            if (syncingTabButton_)
                return {};
            auto data = widget.data().string_ref();
            if (!data)
                return std::unexpected(std::move(data.error()));
            for (auto const& [name, value] : tabButtonData_) {
                if (value == data->get())
                    return apply_tab_(name);
            }
            // Modded button data may differ in case; prefer exact names when both exist.
            for (auto const& [name, value] : tabButtonData_) {
                auto matches = value.equals_ignore_case(data->get());
                if (!matches)
                    return std::unexpected(std::move(matches.error()));
                if (*matches)
                    return apply_tab_(name);
            }
            return std::unexpected(
                GuiException::format("Unknown inventory tab data '{}'", data->get()));
        });

    auto registerSlotCallbacks = [&](String name,
                                     InventorySlot slot) -> std::expected<void, StarException> {
        invWindowReader
            .register_callback(name,
                               [this, slot](Widget& paneObj) -> std::expected<void, StarException> {
                                   if (as_ref<ItemSlotWidget>(paneObj)) {
                                       auto swapped = player_->inventory()->shift_swap(slot);
                                       if (!swapped)
                                           return std::unexpected(std::move(swapped.error()));

                                   } else
                                       return std::unexpected(GuiException(
                                           "Invalid object type, expected ItemSlotWidget"));

                                   return {};
                               });
        invWindowReader
            .register_callback(name + ".right",
                               [slot, rightClickCallback](
                                   Widget& paneObj) -> std::expected<void, StarException> {
                                   if (as_ref<ItemSlotWidget>(paneObj)) {
                                       auto rightClickCallbackResult52 = rightClickCallback(slot);
                                       if (!rightClickCallbackResult52)
                                           return std::unexpected(
                                               std::move(rightClickCallbackResult52.error()));

                                   } else
                                       return std::unexpected(GuiException(
                                           "Invalid object type, expected ItemSlotWidget"));

                                   return {};
                               });

        return {};
    };

    {
        for (auto const& p : EQUIPMENT_SLOT_NAMES) {
            EquipmentSlot slot = p.first;
            auto registerSlotCallbacksResult54 = registerSlotCallbacks(p.second, slot);
            if (!registerSlotCallbacksResult54)
                return std::unexpected(std::move(registerSlotCallbacksResult54.error()));
            invWindowReader
                .register_callback(String(p.second) + ".middle",
                                   [slot, this](Widget&) -> std::expected<void, StarException> {
                                       auto inventory = player_->inventory();
                                       inventory
                                           ->set_equipment_visibility(slot,
                                                                      !inventory
                                                                           ->equipment_visibility(
                                                                               slot));

                                       return {};
                                   });
        }
    }
    auto registerSlotCallbacksResult55 = registerSlotCallbacks("trash", TrashSlot());
    if (!registerSlotCallbacksResult55)
        return std::unexpected(std::move(registerSlotCallbacksResult55.error()));

    auto getResult56 = config.get("paneLayout");
    if (!getResult56)
        return std::unexpected(std::move(getResult56.error()));
    auto constructResult57 = invWindowReader.construct(std::move(*getResult56), *this);
    if (!constructResult57)
        return std::unexpected(std::move(constructResult57.error()));

    for (std::size_t i = 0; i < techIcons_.size(); ++i)
        techIcons_[i].widgetName = String("tech") + TECH_TYPE_NAMES[i].second;

    auto fetchChildResult58 = fetch_child<ItemSlotWidget>("trash");
    if (!fetchChildResult58)
        return std::unexpected(std::move(fetchChildResult58.error()));
    trashSlot_ = std::move(*fetchChildResult58);
    auto burnConfig = config.get("trashBurnTimeout");
    if (!burnConfig)
        return std::unexpected(std::move(burnConfig.error()));
    auto burnDuration = std::move(*burnConfig).to_float();
    if (!burnDuration)
        return std::unexpected(std::move(burnDuration.error()));
    trashBurn_ = GameTimer(std::move(*burnDuration));

    auto headOverlay = fetch_child<ImageWidget>("techHeadDisabled");
    if (!headOverlay)
        return std::unexpected(std::move(headOverlay.error()));
    disabledTechOverlays_.push_back(std::move(*headOverlay));
    auto bodyOverlay = fetch_child<ImageWidget>("techBodyDisabled");
    if (!bodyOverlay)
        return std::unexpected(std::move(bodyOverlay.error()));
    disabledTechOverlays_.push_back(std::move(*bodyOverlay));
    auto legsOverlay = fetch_child<ImageWidget>("techLegsDisabled");
    if (!legsOverlay)
        return std::unexpected(std::move(legsOverlay.error()));
    disabledTechOverlays_.push_back(std::move(*legsOverlay));

    {
        for (auto const& p : EQUIPMENT_SLOT_NAMES) {
            {
                auto fetchChildResult65 = fetch_child<ItemSlotWidget>(p.second);
                if (!fetchChildResult65)
                    return std::unexpected(std::move(fetchChildResult65.error()));
                if (auto itemSlot = std::move(*fetchChildResult65)) {
                    auto equippedItem = player_->inventory()->items_at(p.first);
                    if (!equippedItem)
                        return std::unexpected(std::move(equippedItem.error()));
                    itemSlot->set_item(std::move(*equippedItem));
                    {
                        auto findChildResult67 = itemSlot->find_child<ImageWidget>("hidden");
                        if (!findChildResult67)
                            return std::unexpected(std::move(findChildResult67.error()));
                        if (auto indicator = std::move(*findChildResult67)) {
                            auto setVisibilityResult68 = indicator->set_visibility(
                                !player_->inventory()->equipment_visibility(p.first));
                            if (!setVisibilityResult68)
                                return std::unexpected(std::move(setVisibilityResult68.error()));
                        }
                    }
                    if (p.first >= EquipmentSlot::Cosmetic1) {
                        auto hideResult69 = itemSlot->hide();
                        if (!hideResult69)
                            return std::unexpected(std::move(hideResult69.error()));
                    }
                }
            }
        }
    }

    for (auto const& name : bagOrder) {
        auto getResult70 = itemBagConfig.get(name);
        if (!getResult70)
            return std::unexpected(std::move(getResult70.error()));
        auto itemTab = std::move(*getResult70);
        auto getStringResult71 = itemTab.get_string("itemGrid");
        if (!getStringResult71)
            return std::unexpected(std::move(getStringResult71.error()));
        auto fetchChildResult72 = fetch_child<ItemGridWidget>(std::move(*getStringResult71));
        if (!fetchChildResult72)
            return std::unexpected(std::move(fetchChildResult72.error()));
        auto bagSet = (*fetchChildResult72)->set_item_bag(player_->inventory()->bag_contents(name));
        if (!bagSet)
            return std::unexpected(std::move(bagSet.error()));
        itemGrids_[name] = std::move(*fetchChildResult72);
        auto getStringResult75 = itemTab.get_string("newItemMarker");
        if (!getStringResult75)
            return std::unexpected(std::move(getStringResult75.error()));
        auto fetchChildResult76 = fetch_child<Widget>(std::move(*getStringResult75));
        if (!fetchChildResult76)
            return std::unexpected(std::move(fetchChildResult76.error()));
        newItemMarkers_[name] = std::move(*fetchChildResult76);
        auto getStringResult77 = itemTab.get_string("tabButtonData");
        if (!getStringResult77)
            return std::unexpected(std::move(getStringResult77.error()));
        tabButtonData_[name] = std::move(*getStringResult77);
    }
    auto selectTabResult78 = select_tab(bagOrder[0]);
    if (!selectTabResult78)
        return std::unexpected(std::move(selectTabResult78.error()));

    auto fetchChildResult79 = fetch_child<PortraitWidget>("portrait");
    if (!fetchChildResult79)
        return std::unexpected(std::move(fetchChildResult79.error()));
    auto centralPortrait = std::move(*fetchChildResult79);
    auto setEntityResult80 = centralPortrait->set_entity(player_);
    if (!setEntityResult80)
        return std::unexpected(std::move(setEntityResult80.error()));

    auto createResult81 = PortraitWidget::create(context(), player_, PortraitMode::Bust);
    if (!createResult81)
        return std::unexpected(std::move(createResult81.error()));
    auto portrait = std::move(*createResult81);
    auto setIconModeResult82 = portrait->set_icon_mode();
    if (!setIconModeResult82)
        return std::unexpected(std::move(setIconModeResult82.error()));
    auto nameResult83 = player_->name();
    if (!nameResult83)
        return std::unexpected(std::move(nameResult83.error()));
    auto getStringResult84 = config.get_string("subtitle");
    if (!getStringResult84)
        return std::unexpected(std::move(getStringResult84.error()));
    auto setTitleResult85 =
        set_title(portrait, std::move(*nameResult83), std::move(*getStringResult84));
    if (!setTitleResult85)
        return std::unexpected(std::move(setTitleResult85.error()));

    {
        auto getBoolResult86 = config.get_bool("alwaysDisplayCosmetics", false);
        if (!getBoolResult86)
            return std::unexpected(std::move(getBoolResult86.error()));
        if ((displayingCosmetics_ = alwaysDisplayCosmetics_ = std::move(*getBoolResult86))) {
            {
                for (auto const& p : EQUIPMENT_SLOT_NAMES) {
                    if (p.first >= EquipmentSlot::Cosmetic1) {
                        {
                            auto fetchChildResult88 = fetch_child<ItemSlotWidget>(p.second);
                            if (!fetchChildResult88)
                                return std::unexpected(std::move(fetchChildResult88.error()));
                            if (auto itemSlot = std::move(*fetchChildResult88)) {
                                auto setVisibilityResult89 = itemSlot->set_visibility(true);
                                if (!setVisibilityResult89)
                                    return std::unexpected(
                                        std::move(setVisibilityResult89.error()));
                            }
                        }
                    }
                }
            }
        }
    }

    expectingSwap_ = false;

    if (auto item = player_->inventory()->swap_slot_item())
        currentSwapSlotItem_ = item->descriptor();
    auto getResult90 = config.get("sounds");
    if (!getResult90)
        return std::unexpected(std::move(getResult90.error()));
    auto getResult91 = std::move(*getResult90).get("pickup");
    if (!getResult91)
        return std::unexpected(std::move(getResult91.error()));
    auto jsonToStringListResult92 = json_to_string_list(std::move(*getResult91));
    if (!jsonToStringListResult92)
        return std::unexpected(std::move(jsonToStringListResult92.error()));
    pickUpSounds_ = std::move(*jsonToStringListResult92);
    auto getResult93 = config.get("sounds");
    if (!getResult93)
        return std::unexpected(std::move(getResult93.error()));
    auto getResult94 = std::move(*getResult93).get("putdown");
    if (!getResult94)
        return std::unexpected(std::move(getResult94.error()));
    auto jsonToStringListResult95 = json_to_string_list(std::move(*getResult94));
    if (!jsonToStringListResult95)
        return std::unexpected(std::move(jsonToStringListResult95.error()));
    putDownSounds_ = std::move(*jsonToStringListResult95);
    auto getResult96 = config.get("sounds");
    if (!getResult96)
        return std::unexpected(std::move(getResult96.error()));
    auto getResult97 = std::move(*getResult96).get("someup");
    if (!getResult97)
        return std::unexpected(std::move(getResult97.error()));
    auto jsonToStringListResult98 = json_to_string_list(std::move(*getResult97));
    if (!jsonToStringListResult98)
        return std::unexpected(std::move(jsonToStringListResult98.error()));
    someUpSounds_ = std::move(*jsonToStringListResult98);
    auto getResult99 = config.get("sounds");
    if (!getResult99)
        return std::unexpected(std::move(getResult99.error()));
    auto getResult100 = std::move(*getResult99).get("somedown");
    if (!getResult100)
        return std::unexpected(std::move(getResult100.error()));
    auto jsonToStringListResult101 = json_to_string_list(std::move(*getResult100));
    if (!jsonToStringListResult101)
        return std::unexpected(std::move(jsonToStringListResult101.error()));
    someDownSounds_ = std::move(*jsonToStringListResult101);

    return {};
}

std::expected<void, StarException> InventoryPane::displayed() {
    auto displayedResult102 = Pane::displayed();
    if (!displayedResult102)
        return std::unexpected(std::move(displayedResult102.error()));
    expectingSwap_ = false;

    for (auto const& grid : itemGrids_) {
        auto updateItemStateResult103 = grid.second->update_item_state();
        if (!updateItemStateResult103)
            return std::unexpected(std::move(updateItemStateResult103.error()));
    }
    itemGrids_[selectedTab_]->indicate_changed_slots();
    return {};
}

std::expected<std::shared_ptr<Pane>, StarException>
InventoryPane::create_tooltip(Vec2I const& screenPosition) {
    std::shared_ptr<Item> item;
    if (auto child = get_child_at(screenPosition)) {
        if (auto itemSlot = as<ItemSlotWidget>(child)) {
            item = itemSlot->item();
            if (!item) {
                auto widgetData = itemSlot->data();
                if (widgetData && widgetData.type() == Json::Type::Object) {
                    {
                        auto optStringResult104 = widgetData.opt_string("tooltipText");
                        if (!optStringResult104)
                            return std::unexpected(std::move(optStringResult104.error()));
                        if (auto text = std::move(*optStringResult104)) {
                            auto buildTooltipResult105 =
                                simple_tooltip_builder::build_tooltip(context(), *text);
                            if (!buildTooltipResult105)
                                return std::unexpected(std::move(buildTooltipResult105.error()));
                            return std::move(*buildTooltipResult105);
                        }
                    }
                }
            }
        }
        if (auto itemGrid = as<ItemGridWidget>(child)) {
            auto itemAtResult106 = itemGrid->item_at(screenPosition);
            if (!itemAtResult106)
                return std::unexpected(std::move(itemAtResult106.error()));
            item = std::move(*itemAtResult106);
        }
    }
    if (item) {
        auto buildItemTooltipResult107 =
            item_tooltip_builder::build_item_tooltip(context(), item, player_);
        if (!buildItemTooltipResult107)
            return std::unexpected(std::move(buildItemTooltipResult107.error()));
        return std::move(*buildItemTooltipResult107);
    }

    for (std::size_t i = 0; i < techIcons_.size(); ++i) {
        auto widget = tech_icon_widget_(techIcons_[i]);
        if (!widget || !widget->screen_bound_rect().contains(screenPosition))
            continue;

        auto catalog = context().root().tech_database();
        if (!catalog)
            return std::unexpected(std::move(catalog.error()));
        if (auto tech = equipped_tech_config_(**catalog, TECH_TYPE_NAMES[i].first))
            return simple_tooltip_builder::build_tooltip(context(), *tech->get().description);
    }

    return {};
}

std::expected<bool, StarException> InventoryPane::send_event(InputEvent const& event) {
    if (alwaysDisplayCosmetics_) {
        auto sendEventResult113 = Pane::send_event(event);
        if (!sendEventResult113)
            return std::unexpected(std::move(sendEventResult113.error()));
        return std::move(*sendEventResult113);
    }

    if (auto mousePosition = Widget::context().mouse_position(event)) {
        bool displayingCosmetics = false;
        {
            for (auto const& p : EQUIPMENT_SLOT_NAMES) {
                if (p.first >= EquipmentSlot::HeadCosmetic) {
                    {
                        auto fetchChildResult115 = fetch_child<ItemSlotWidget>(p.second);
                        if (!fetchChildResult115)
                            return std::unexpected(std::move(fetchChildResult115.error()));
                        if (auto itemSlot = std::move(*fetchChildResult115)) {
                            if ((displayingCosmetics = itemSlot->in_member(*mousePosition)))
                                break;
                        }
                    }
                }
            }
        }

        if (displayingCosmetics_ != displayingCosmetics) {
            {
                for (auto const& p : EQUIPMENT_SLOT_NAMES) {
                    if (p.first >= EquipmentSlot::Cosmetic1) {
                        {
                            auto fetchChildResult117 = fetch_child<ItemSlotWidget>(p.second);
                            if (!fetchChildResult117)
                                return std::unexpected(std::move(fetchChildResult117.error()));
                            if (auto itemSlot = std::move(*fetchChildResult117)) {
                                auto setVisibilityResult118 =
                                    itemSlot->set_visibility(displayingCosmetics);
                                if (!setVisibilityResult118)
                                    return std::unexpected(
                                        std::move(setVisibilityResult118.error()));
                            }
                        }
                    }
                }
            }
            displayingCosmetics_ = displayingCosmetics;
        }
    }

    auto sendEventResult119 = Pane::send_event(event);
    if (!sendEventResult119)
        return std::unexpected(std::move(sendEventResult119.error()));
    return std::move(*sendEventResult119);
}

std::expected<bool, StarException> InventoryPane::give_container_result(ContainerResult result) {
    if (!expectingSwap_)
        return false;

    for (auto& item : result) {
        auto inv = player_->inventory();
        auto triggerPickupEventsResult120 = player_->trigger_pickup_events(item);
        if (!triggerPickupEventsResult120)
            return std::unexpected(std::move(triggerPickupEventsResult120.error()));

        auto unstackedRemainder = inv->stack_with(containerSource_, item);
        if (!unstackedRemainder)
            return std::unexpected(std::move(unstackedRemainder.error()));
        auto remainder = std::move(*unstackedRemainder);
        if (remainder && !remainder->empty()) {
            auto giveItemResult122 = player_->give_item(remainder);
            if (!giveItemResult122)
                return std::unexpected(std::move(giveItemResult122.error()));
        }
    }

    expectingSwap_ = false;
    return true;
}

std::expected<void, StarException> InventoryPane::update_items() {
    for (auto& p : itemGrids_) {
        auto updateItemStateResult123 = p.second->update_item_state();
        if (!updateItemStateResult123)
            return std::unexpected(std::move(updateItemStateResult123.error()));
    }

    return {};
}

bool InventoryPane::contains_new_items() const {
    for (auto& p : itemGrids_) {
        if (p.second->slots_changed())
            return true;
    }
    return false;
}

std::expected<void, StarException> InventoryPane::clear_changed_slots() {
    for (auto& p : itemGrids_) {
        auto updateItemStateResult124 = p.second->update_item_state();
        if (!updateItemStateResult124)
            return std::unexpected(std::move(updateItemStateResult124.error()));
        p.second->clear_changed_slots();
    }
    return {};
}

std::shared_ptr<ImageWidget> InventoryPane::tech_icon_widget_(TechIconBinding& binding) {
    // These are direct children. Check the current owner without path parsing
    // or recasting an unchanged binding, even if an old widget is still alive.
    auto child = memberHash.find_ref(binding.widgetName);
    if (!child) {
        binding.widget.reset();
        binding.displayedPath.reset();
        return {};
    }

    auto const& owner = child->get();
    if (binding.widget.owner_before(owner) || owner.owner_before(binding.widget)) {
        auto widget = as<ImageWidget>(std::shared_ptr<Widget>(owner));
        binding.widget = widget;
        binding.displayedPath.reset();
        return widget;
    }
    return binding.widget.lock();
}

std::optional<std::reference_wrapper<TechConfig const>>
InventoryPane::equipped_tech_config_(TechDatabase const& catalog, TechType type) const {
    if (auto name = player_->techs().equipped_tech(type))
        return catalog.find_tech(name->get());
    return {};
}

std::expected<void, StarException> InventoryPane::update_tech_icons_() {
    auto catalog = context().root().tech_database();
    if (!catalog)
        return std::unexpected(std::move(catalog.error()));

    // A new catalog may refer to new image bytes at exactly the same path.
    if (techIconCatalog_.owner_before(*catalog) || catalog->owner_before(techIconCatalog_)) {
        techIconCatalog_ = *catalog;
        for (auto& binding : techIcons_)
            binding.displayedPath.reset();
    }

    String const emptyPath;
    for (std::size_t i = 0; i < techIcons_.size(); ++i) {
        auto& binding = techIcons_[i];
        auto widget = tech_icon_widget_(binding);
        if (!widget)
            continue;

        auto tech = equipped_tech_config_(**catalog, TECH_TYPE_NAMES[i].first);
        auto const& path = tech ? tech->get().icon : emptyPath;
        if (binding.displayedPath && *binding.displayedPath == path)
            continue;
        if (!binding.displayedPath && path.empty()) {
            if (auto image = widget->image(); image && image->empty()) {
                binding.displayedPath.emplace();
                continue;
            }
        }

        auto desiredPath = path;
        // A failed transform can mutate the widget, so even the previous path
        // cannot be regarded as displayed until the next successful update.
        binding.displayedPath.reset();
        if (auto set = widget->set_image(desiredPath); !set)
            return std::unexpected(std::move(set.error()));
        binding.displayedPath = std::move(desiredPath);
    }

    return {};
}

std::expected<void, StarException> InventoryPane::update_pet_panel_() {
    auto pet = player_->companions()->first_companion("pets");
    auto portrait = require_child<ImageWidget>("companionSlot");
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));

    auto previousWidget = petPortraitWidget_.lock();
    if (pet && (previousWidget != *portrait || petPortraitCompanion_.lock() != pet)) {
        // An unsuccessful transform can leave new drawables in the widget. Keep
        // it hidden and remember the companion only after a successful upload.
        if (auto hidden = (*portrait)->hide(); !hidden)
            return std::unexpected(std::move(hidden.error()));
        petPortraitWidget_ = *portrait;
        petPortraitCompanion_.reset();
        if (auto uploaded = (*portrait)->set_drawables(pet->portrait()); !uploaded)
            return std::unexpected(std::move(uploaded.error()));
        petPortraitCompanion_ = pet;
    }
    if (auto visible = (*portrait)->set_visibility(bool(pet)); !visible)
        return std::unexpected(std::move(visible.error()));

    if (!pet) {
        petPortraitCompanion_.reset();
        if (previousWidget == *portrait) {
            if (auto cleared = (*portrait)->set_drawables({}); !cleared)
                return std::unexpected(std::move(cleared.error()));
        }
        petPortraitWidget_.reset();
    }

    auto nameLabel = require_child<LabelWidget>("companionName");
    if (!nameLabel)
        return std::unexpected(std::move(nameLabel.error()));
    auto nameText = [&]() -> std::expected<String, StarException> {
        if (pet) {
            auto name = pet->name();
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (*name)
                return (**name).to_upper();
        }
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto config = (*assets)->json("/interface/windowconfig/playerinventory.config");
        if (!config)
            return std::unexpected(std::move(config.error()));
        return config->get_string("defaultPetNameLabel");
    }();
    if (!nameText)
        return std::unexpected(std::move(nameText.error()));
    if (auto labeled = (*nameLabel)->set_text(std::move(*nameText)); !labeled)
        return std::unexpected(std::move(labeled.error()));

    auto updateStat = [&](String const& labelName,
                          String const& statName) -> std::expected<void, StarException> {
        auto label = require_child<LabelWidget>(labelName);
        if (!label)
            return std::unexpected(std::move(label.error()));
        if (pet) {
            auto stat = pet->stat(statName);
            if (!stat)
                return std::unexpected(std::move(stat.error()));
            if (*stat)
                return (*label)->set_text(Star::format("{:.1f}", **stat));
        }
        return (*label)->set_text({});
    };
    if (auto attack = updateStat("companionAttackStat", "attack"); !attack)
        return std::unexpected(std::move(attack.error()));
    if (auto defense = updateStat("companionDefenseStat", "defense"); !defense)
        return std::unexpected(std::move(defense.error()));

    auto healthWidget = fetch_child("companionHealthBar");
    if (!healthWidget)
        return std::unexpected(std::move(healthWidget.error()));
    if (!*healthWidget)
        return {};
    auto healthBar = convert<ProgressWidget>(*healthWidget);
    if (!healthBar)
        return std::unexpected(std::move(healthBar.error()));

    float current = 0;
    float maximum = 1;
    if (pet) {
        auto health = pet->resource("health");
        if (!health)
            return std::unexpected(std::move(health.error()));
        auto healthMax = pet->resource_max("health");
        if (!healthMax)
            return std::unexpected(std::move(healthMax.error()));
        if (*health && *healthMax) {
            current = **health;
            maximum = **healthMax;
        }
    }
    (*healthBar)->set_current_progress_level(current);
    (*healthBar)->set_max_progress_level(maximum);
    return {};
}

std::expected<void, StarException> InventoryPane::update(float dt) {
    auto inventory = player_->inventory();
    auto& context = Widget::context();

    HashSet<std::shared_ptr<Item>> customBarItems;
    for (std::size_t i = 0; i < inventory->custom_bar_indexes(); ++i) {
        {
            auto customBarPrimarySlotResult125 = inventory->custom_bar_primary_slot(i);
            if (!customBarPrimarySlotResult125)
                return std::unexpected(std::move(customBarPrimarySlotResult125.error()));
            if (auto primarySlot = std::move(*customBarPrimarySlotResult125)) {
                {
                    auto primaryContents = inventory->items_at(*primarySlot);
                    if (!primaryContents)
                        return std::unexpected(std::move(primaryContents.error()));
                    if (auto primaryItem = std::move(*primaryContents))
                        customBarItems.add(primaryItem);
                }
            }
        }
        {
            auto customBarSecondarySlotResult127 = inventory->custom_bar_secondary_slot(i);
            if (!customBarSecondarySlotResult127)
                return std::unexpected(std::move(customBarSecondarySlotResult127.error()));
            if (auto secondarySlot = std::move(*customBarSecondarySlotResult127)) {
                {
                    auto secondaryContents = inventory->items_at(*secondarySlot);
                    if (!secondaryContents)
                        return std::unexpected(std::move(secondaryContents.error()));
                    if (auto secondaryItem = std::move(*secondaryContents))
                        customBarItems.add(secondaryItem);
                }
            }
        }
    }

    auto trashContents = inventory->items_at(TrashSlot());
    if (!trashContents)
        return std::unexpected(std::move(trashContents.error()));
    trashSlot_->set_item(std::move(*trashContents));
    trashSlot_->show_link_indicator(customBarItems.contains(trashSlot_->item()));
    if (auto trashItem = trashSlot_->item()) {
        if (trashBurn_.tick(dt) && trashItem->count() > 0) {
            player_->statistics()->record_event("trashItem",
                                                JsonObject{{"itemName", trashItem->name()},
                                                           {"count", trashItem->count()},
                                                           {"category", trashItem->category()}});
            auto takeResult130 = trashItem->take(trashItem->count());
            if (!takeResult130)
                return std::unexpected(std::move(takeResult130.error()));
        }
    } else {
        trashBurn_.reset();
    }
    trashSlot_->set_progress(trashBurn_.remaining_fraction());

    {
        for (auto const& p : EQUIPMENT_SLOT_NAMES) {
            {
                auto fetchChildResult132 = fetch_child<ItemSlotWidget>(p.second);
                if (!fetchChildResult132)
                    return std::unexpected(std::move(fetchChildResult132.error()));
                if (auto itemSlot = std::move(*fetchChildResult132)) {
                    auto slotContents = inventory->items_at(p.first);
                    if (!slotContents)
                        return std::unexpected(std::move(slotContents.error()));
                    itemSlot->set_item(std::move(*slotContents));
                    itemSlot->show_link_indicator(customBarItems.contains(itemSlot->item()));
                    {
                        auto findChildResult134 = itemSlot->find_child<ImageWidget>("hidden");
                        if (!findChildResult134)
                            return std::unexpected(std::move(findChildResult134.error()));
                        if (auto indicator = std::move(*findChildResult134)) {
                            auto setVisibilityResult135 = indicator->set_visibility(
                                !inventory->equipment_visibility(p.first));
                            if (!setVisibilityResult135)
                                return std::unexpected(std::move(setVisibilityResult135.error()));
                        }
                    }
                }
            }
        }
    }

    if (auto icons = update_tech_icons_(); !icons)
        return std::unexpected(std::move(icons.error()));

    if (std::shared_ptr<Item> swapSlot = inventory->swap_slot_item()) {
        {
            auto selectedBagAcceptsItem = inventory->item_allowed_in_bag(swapSlot, selectedTab_);
            if (!selectedBagAcceptsItem)
                return std::unexpected(std::move(selectedBagAcceptsItem.error()));
            if (!std::move(*selectedBagAcceptsItem)) {
                for (auto& pair : itemGrids_) {
                    {
                        bool condition144 = static_cast<bool>(pair.first != selectedTab_);
                        if (condition144) {
                            auto candidateBagAcceptsItem =
                                inventory->item_allowed_in_bag(swapSlot, pair.first);
                            if (!candidateBagAcceptsItem)
                                return std::unexpected(std::move(candidateBagAcceptsItem.error()));
                            condition144 = static_cast<bool>(std::move(*candidateBagAcceptsItem));
                        }
                        if (condition144) {
                            auto selectTabResult145 = select_tab(pair.first);
                            if (!selectTabResult145)
                                return std::unexpected(std::move(selectTabResult145.error()));
                            break;
                        }
                    }
                }
            }
        }
    }

    for (auto const& p : itemGrids_) {
        auto updateItemStateResult146 = p.second->update_item_state();
        if (!updateItemStateResult146)
            return std::unexpected(std::move(updateItemStateResult146.error()));
        for (std::size_t i = 0; i < p.second->item_slots(); ++i) {
            if (auto itemWidget = p.second->item_widget_at(i))
                itemWidget->show_link_indicator(customBarItems.contains(itemWidget->item()));
            else {
                auto warnResult147 =
                    context.root().logger().warn("Could not find item widget {} in item grid {}!",
                                                 i, p.first);
                if (!warnResult147)
                    return std::unexpected(std::move(warnResult147.error()));
            }
        }
    }

    itemGrids_[selectedTab_]->clear_changed_slots();

    for (auto& pair : newItemMarkers_) {
        if (itemGrids_[pair.first]->slots_changed()) {
            auto showResult148 = pair.second->show();
            if (!showResult148)
                return std::unexpected(std::move(showResult148.error()));

        } else {
            auto hideResult149 = pair.second->hide();
            if (!hideResult149)
                return std::unexpected(std::move(hideResult149.error()));
        }
    }

    for (auto& techOverlay : disabledTechOverlays_) {
        auto setVisibilityResult150 = techOverlay->set_visibility(player_->tech_overridden());
        if (!setVisibilityResult150)
            return std::unexpected(std::move(setVisibilityResult150.error()));
    }

    auto fetchChildResult151 = fetch_child<LabelWidget>("healthtext");
    if (!fetchChildResult151)
        return std::unexpected(std::move(fetchChildResult151.error()));
    auto healthLabel = std::move(*fetchChildResult151);
    auto maxHealthResult152 = player_->max_health();
    if (!maxHealthResult152)
        return std::unexpected(std::move(maxHealthResult152.error()));
    auto setTextResult153 =
        healthLabel->set_text(Star::format("{:.1f}", std::move(*maxHealthResult152)));
    if (!setTextResult153)
        return std::unexpected(std::move(setTextResult153.error()));
    auto fetchChildResult154 = fetch_child<LabelWidget>("energytext");
    if (!fetchChildResult154)
        return std::unexpected(std::move(fetchChildResult154.error()));
    auto energyLabel = std::move(*fetchChildResult154);
    auto maxEnergyResult155 = player_->max_energy();
    if (!maxEnergyResult155)
        return std::unexpected(std::move(maxEnergyResult155.error()));
    auto setTextResult156 =
        energyLabel->set_text(Star::format("{:.1f}", std::move(*maxEnergyResult155)));
    if (!setTextResult156)
        return std::unexpected(std::move(setTextResult156.error()));
    auto fetchChildResult157 = fetch_child<LabelWidget>("weapontext");
    if (!fetchChildResult157)
        return std::unexpected(std::move(fetchChildResult157.error()));
    auto weaponLabel = std::move(*fetchChildResult157);
    auto powerMultiplierResult158 = player_->power_multiplier();
    if (!powerMultiplierResult158)
        return std::unexpected(std::move(powerMultiplierResult158.error()));
    auto setTextResult159 =
        weaponLabel->set_text(Star::format("{:.1f}%", std::move(*powerMultiplierResult158) * 100));
    if (!setTextResult159)
        return std::unexpected(std::move(setTextResult159.error()));
    auto fetchChildResult160 = fetch_child<LabelWidget>("defensetext");
    if (!fetchChildResult160)
        return std::unexpected(std::move(fetchChildResult160.error()));
    auto defenseLabel = std::move(*fetchChildResult160);
    if (player_->protection() == 0) {
        auto setTextResult161 = defenseLabel->set_text("--");
        if (!setTextResult161)
            return std::unexpected(std::move(setTextResult161.error()));

    } else {
        auto setTextResult162 =
            defenseLabel->set_text(Star::format("{:.1f}", player_->protection()));
        if (!setTextResult162)
            return std::unexpected(std::move(setTextResult162.error()));
    }

    auto fetchChildResult163 = fetch_child<LabelWidget>("lblMoney");
    if (!fetchChildResult163)
        return std::unexpected(std::move(fetchChildResult163.error()));
    auto moneyLabel = std::move(*fetchChildResult163);
    auto setTextResult164 = moneyLabel->set_text(Star::to_string(player_->currency("money")));
    if (!setTextResult164)
        return std::unexpected(std::move(setTextResult164.error()));

    if (player_->currency("essence") > 0) {
        auto fetchChildResult165 = fetch_child<ImageWidget>("imgEssenceIcon");
        if (!fetchChildResult165)
            return std::unexpected(std::move(fetchChildResult165.error()));
        auto showResult166 = std::move(*fetchChildResult165)->show();
        if (!showResult166)
            return std::unexpected(std::move(showResult166.error()));
        auto fetchChildResult167 = fetch_child<LabelWidget>("lblEssence");
        if (!fetchChildResult167)
            return std::unexpected(std::move(fetchChildResult167.error()));
        auto essenceLabel = std::move(*fetchChildResult167);
        auto showResult168 = essenceLabel->show();
        if (!showResult168)
            return std::unexpected(std::move(showResult168.error()));
        auto setTextResult169 =
            essenceLabel->set_text(Star::to_string(player_->currency("essence")));
        if (!setTextResult169)
            return std::unexpected(std::move(setTextResult169.error()));
    } else {
        auto fetchChildResult170 = fetch_child<ImageWidget>("imgEssenceIcon");
        if (!fetchChildResult170)
            return std::unexpected(std::move(fetchChildResult170.error()));
        auto hideResult171 = std::move(*fetchChildResult170)->hide();
        if (!hideResult171)
            return std::unexpected(std::move(hideResult171.error()));
        auto fetchChildResult172 = fetch_child<LabelWidget>("lblEssence");
        if (!fetchChildResult172)
            return std::unexpected(std::move(fetchChildResult172.error()));
        auto hideResult173 = std::move(*fetchChildResult172)->hide();
        if (!hideResult173)
            return std::unexpected(std::move(hideResult173.error()));
    }

    if (auto petPanel = update_pet_panel_(); !petPanel)
        return std::unexpected(std::move(petPanel.error()));

    if (auto item = inventory->swap_slot_item()) {
        float pitch =
            1.f - (static_cast<float>(item->count()) / static_cast<float>(item->max_stack())) * .2f;
        if (!currentSwapSlotItem_ || !item->matches(*currentSwapSlotItem_, true)) {
            auto randFromResult210 =
                RandomSource(context.root().random().next_u64()).sample_ref(pickUpSounds_);
            if (!randFromResult210)
                return std::unexpected(std::move(randFromResult210.error()));
            auto playAudioResult211 = context.play_audio(randFromResult210->get(), 0, 1.f, pitch);
            if (!playAudioResult211)
                return std::unexpected(std::move(playAudioResult211.error()));

        } else if (item->count() > currentSwapSlotItem_->count()) {
            auto randFromResult212 =
                RandomSource(context.root().random().next_u64()).sample_ref(someUpSounds_);
            if (!randFromResult212)
                return std::unexpected(std::move(randFromResult212.error()));
            auto playAudioResult213 = context.play_audio(randFromResult212->get(), 0, 1.f, pitch);
            if (!playAudioResult213)
                return std::unexpected(std::move(playAudioResult213.error()));

        } else if (item->count() < currentSwapSlotItem_->count()) {
            auto randFromResult214 =
                RandomSource(context.root().random().next_u64()).sample_ref(someDownSounds_);
            if (!randFromResult214)
                return std::unexpected(std::move(randFromResult214.error()));
            auto playAudioResult215 = context.play_audio(randFromResult214->get(), 0, 1.f, pitch);
            if (!playAudioResult215)
                return std::unexpected(std::move(playAudioResult215.error()));
        }

        currentSwapSlotItem_ = item->descriptor();
    } else {
        if (currentSwapSlotItem_) {
            auto randFromResult216 =
                RandomSource(context.root().random().next_u64()).sample_ref(putDownSounds_);
            if (!randFromResult216)
                return std::unexpected(std::move(randFromResult216.error()));
            auto playAudioResult217 = context.play_audio(randFromResult216->get());
            if (!playAudioResult217)
                return std::unexpected(std::move(playAudioResult217.error()));
        }
        currentSwapSlotItem_ = {};
    }

    auto nameResult218 = player_->name();
    if (!nameResult218)
        return std::unexpected(std::move(nameResult218.error()));
    paneTitle = std::move(*nameResult218);

    auto updateResult219 = Pane::update(dt);
    if (!updateResult219)
        return std::unexpected(std::move(updateResult219.error()));

    return {};
}

std::expected<void, StarException> InventoryPane::apply_tab_(String const& selected) {
    auto target = itemGrids_.find(selected);
    if (target == itemGrids_.end())
        return std::unexpected(GuiException::format("Unknown inventory grid '{}'", selected));

    for (auto const& [name, grid] : itemGrids_) {
        if (grid == target->second)
            continue;
        auto hidden = grid->hide();
        if (!hidden)
            return std::unexpected(std::move(hidden.error()));
    }
    auto shown = target->second->show();
    if (!shown)
        return std::unexpected(std::move(shown.error()));
    selectedTab_ = selected;
    target->second->indicate_changed_slots();
    return {};
}

std::expected<void, StarException> InventoryPane::select_tab(String const& selected) {
    auto tab = tabButtonData_.find(selected);
    if (tab == tabButtonData_.end())
        return std::unexpected(GuiException::format("Unknown inventory tab '{}'", selected));
    auto tabs = fetch_child<ButtonGroupWidget>("gridModeSelector");
    if (!tabs)
        return std::unexpected(std::move(tabs.error()));

    std::optional<int> caseInsensitiveMatch;
    auto match = (*tabs)->find_button_id(
        [&](ButtonWidget& button) -> std::expected<bool, StarException> {
            auto data = button.data().string_ref();
            if (!data)
                return std::unexpected(std::move(data.error()));
            if (data->get() == tab->second)
                return true;
            if (!caseInsensitiveMatch) {
                auto matches = data->get().equals_ignore_case(tab->second);
                if (!matches)
                    return std::unexpected(std::move(matches.error()));
                if (*matches)
                    caseInsensitiveMatch = button.button_group_id();
            }
            return false;
        });
    if (!match)
        return std::unexpected(std::move(match.error()));

    auto applied = apply_tab_(selected);
    if (!applied)
        return applied;
    auto id = *match ? *match : caseInsensitiveMatch;
    if (!id)
        return {};

    // select() synchronously notifies gridModeSelector. The requested grid is already shown.
    syncingTabButton_ = true;
    auto result = (*tabs)->select(*id);
    syncingTabButton_ = false;
    return result;
}

}  // namespace Star
