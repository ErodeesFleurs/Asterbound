import std;
import star.algorithm;
import star.json;
import star.json_codec;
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
import star.content_runtime;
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
    if (auto base = pane->initialize_pane(); !base)
        return std::unexpected(std::move(base.error()));
    if (auto initialized = pane->initialize_(std::move(player), std::move(containerInteractor));
        !initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException>
InventoryPane::initialize_(std::shared_ptr<Player> player,
                           std::shared_ptr<ContainerInteractor> containerInteractor) {
    player_ = std::move(player);
    containerInteractor_ = std::move(containerInteractor);

    GuiReader invWindowReader(context());
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto inventoryConfig = (*assets)->json("/interface/windowconfig/playerinventory.config");
    if (!inventoryConfig)
        return std::unexpected(std::move(inventoryConfig.error()));
    auto config = std::move(*inventoryConfig);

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
                auto selection = itemGrid.selected_item();
                if (!selection)
                    return std::unexpected(std::move(selection.error()));
                if (auto sourceItem = std::move(*selection)) {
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
                            if (auto restoredRemainder =
                                    inventory->set_item(inventorySlot, remainder);
                                !restoredRemainder)
                                return std::unexpected(std::move(restoredRemainder.error()));
                        }
                    } else if (containerInteractor_->container_open()) {
                        auto withdrawnItem = inventory->take_slot(inventorySlot);
                        if (!withdrawnItem)
                            return std::unexpected(std::move(withdrawnItem.error()));
                        if (auto added = containerInteractor_->add_to_container(sourceItem); !added)
                            return added;
                        containerSource_ = inventorySlot;
                        expectingSwap_ = true;
                    } else {
                        for (std::shared_ptr<Pane>& pane : parent.pane_manager().get_all_panes()) {
                            auto itemsToTransfer = inventory->items_at(inventorySlot);
                            if (!itemsToTransfer)
                                return std::unexpected(std::move(itemsToTransfer.error()));
                            auto transfer =
                                pane->shift_item_from_inventory(std::move(*itemsToTransfer));
                            if (!transfer)
                                return std::unexpected(std::move(transfer.error()));
                            auto remainder = std::move(*transfer);
                            if (remainder.has_value()) {
                                if (auto storedRemainder =
                                        inventory->set_item(inventorySlot,
                                                            remainder.value_or(
                                                                std::shared_ptr<Item>{}));
                                    !storedRemainder)
                                    return std::unexpected(std::move(storedRemainder.error()));
                                break;
                            }
                        }
                    }
                }
            }
        } else {
            if (auto swapped = inventory->shift_swap(inventorySlot); !swapped)
                return swapped;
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
                        auto takenResult = slotItem->take(count);
                        if (!takenResult)
                            return std::unexpected(std::move(takenResult.error()));
                        if (auto taken = std::move(*takenResult)) {
                            if (swapItem)
                                swapItem->stack_with(optional_ref(taken));
                            else {
                                if (auto assignedSwapItem = inventory->set_swap_slot_item(taken);
                                    !assignedSwapItem)
                                    return assignedSwapItem;
                            }
                        }
                    }
                } else if (auto augment = as<AugmentItem>(swapItem)) {
                    {
                        auto applied = augment->apply_to(slotItem);
                        if (!applied)
                            return std::unexpected(std::move(applied.error()));
                        if (auto augmented = std::move(*applied)) {
                            if (auto storedAugmentedItem = inventory->set_item(slot, augmented);
                                !storedAugmentedItem)
                                return std::unexpected(std::move(storedAugmentedItem.error()));
                        }
                    }
                }
            } else if (auto swapSlot = inventory->swap_slot_item()) {
                if (std::holds_alternative<EquipmentSlot>(slot)) {
                    if (inventory->item_allowed_as_equipment(swapSlot,
                                                             std::get<EquipmentSlot>(slot))) {
                        auto consumed = swapSlot->take(1);
                        if (!consumed)
                            return std::unexpected(std::move(consumed.error()));
                        if (auto equippedItem = inventory->set_item(slot, std::move(*consumed));
                            !equippedItem)
                            return std::unexpected(std::move(equippedItem.error()));
                    }
                } else if (std::holds_alternative<TrashSlot>(slot)) {
                    auto consumed = swapSlot->take(1);
                    if (!consumed)
                        return std::unexpected(std::move(consumed.error()));
                    if (auto trashedItem = inventory->set_item(slot, std::move(*consumed));
                        !trashedItem)
                        return std::unexpected(std::move(trashedItem.error()));
                } else if (std::holds_alternative<BagSlot>(slot)) {
                    {
                        auto bagAcceptsItem =
                            inventory->item_allowed_in_bag(swapSlot,
                                                           std::get<BagSlot>(slot).bagName);
                        if (!bagAcceptsItem)
                            return std::unexpected(std::move(bagAcceptsItem.error()));
                        if (std::move(*bagAcceptsItem)) {
                            auto consumed = swapSlot->take(1);
                            if (!consumed)
                                return std::unexpected(std::move(consumed.error()));
                            if (auto storedBagItem =
                                    inventory->set_item(slot, std::move(*consumed));
                                !storedBagItem)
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
        return rightClickCallback(slot);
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
                auto name = configured->as<String>();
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

    auto bagSettings = config.get("bagConfig");
    if (!bagSettings)
        return std::unexpected(std::move(bagSettings.error()));
    Json itemBagConfig = std::move(*bagSettings);
    auto bagDefinitions = itemBagConfig.as<JsonObject>();
    if (!bagDefinitions)
        return std::unexpected(std::move(bagDefinitions.error()));
    auto bagOrder = std::move(*bagDefinitions).keys();
    if (bagOrder.empty())
        return std::unexpected(GuiException("Inventory needs at least one item bag"));
    if (auto sorted = sort_by_key(bagOrder,
                                  [&itemBagConfig](String const& name)
                                      -> std::expected<std::int64_t, StarException> {
                                      auto bagEntry = itemBagConfig.get(name);
                                      if (!bagEntry)
                                          return std::unexpected(std::move(bagEntry.error()));
                                      return std::move(*bagEntry).get<std::int64_t>("order", 0);
                                  });
        !sorted)
        return std::unexpected(std::move(sorted.error()));
    for (auto const& name : bagOrder) {
        auto bagSettingsResult = itemBagConfig.get(name);
        if (!bagSettingsResult)
            return std::unexpected(std::move(bagSettingsResult.error()));
        auto gridName = std::move(*bagSettingsResult).get<String>("itemGrid");
        if (!gridName)
            return std::unexpected(std::move(gridName.error()));
        auto itemGrid = std::move(*gridName);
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
            if (auto condensedStacks = player_->inventory()->condense_bag_stacks(selectedTab_);
                !condensedStacks)
                return condensedStacks;
            if (auto sortedBag = player_->inventory()->sort_bag(selectedTab_); !sortedBag)
                return sortedBag;
            // Don't show sorted items as new items
            auto& grid = *itemGrids_[selectedTab_];
            if (auto updated = grid.update_item_state(); !updated)
                return updated;
            grid.clear_changed_slots();

            return {};
        });

    invWindowReader
        .register_callback("gridModeSelector",
                           [this](Widget& widget) -> std::expected<void, StarException> {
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
                                   GuiException::format("Unknown inventory tab data '{}'",
                                                        data->get()));
                           });

    auto registerSlotCallbacks = [&](String name,
                                     InventorySlot slot) -> std::expected<void, StarException> {
        invWindowReader
            .register_callback(name,
                               [this, slot](Widget& paneObj) -> std::expected<void, StarException> {
                                   if (as_ref<ItemSlotWidget>(paneObj)) {
                                       if (auto swapped = player_->inventory()->shift_swap(slot);
                                           !swapped)
                                           return swapped;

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
                                       if (auto invoked = rightClickCallback(slot); !invoked)
                                           return invoked;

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
            if (auto registered = registerSlotCallbacks(p.second, slot); !registered)
                return registered;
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
    if (auto registered = registerSlotCallbacks("trash", TrashSlot()); !registered)
        return registered;

    auto layout = config.get("paneLayout");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    if (auto built = invWindowReader.construct(std::move(*layout), *this); !built)
        return built;

    for (std::size_t i = 0; i < techIcons_.size(); ++i)
        techIcons_[i].widgetName = String("tech") + TECH_TYPE_NAMES[i].second;

    auto trashSlot = fetch_child<ItemSlotWidget>("trash");
    if (!trashSlot)
        return std::unexpected(std::move(trashSlot.error()));
    trashSlot_ = std::move(*trashSlot);
    auto burnDuration = config.get("trashBurnTimeout").and_then(&Json::as<float>);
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
                auto slotWidget = fetch_child<ItemSlotWidget>(p.second);
                if (!slotWidget)
                    return std::unexpected(std::move(slotWidget.error()));
                if (auto itemSlot = std::move(*slotWidget)) {
                    auto equippedItem = player_->inventory()->items_at(p.first);
                    if (!equippedItem)
                        return std::unexpected(std::move(equippedItem.error()));
                    itemSlot->set_item(std::move(*equippedItem));
                    {
                        auto hiddenMarker = itemSlot->find_child<ImageWidget>("hidden");
                        if (!hiddenMarker)
                            return std::unexpected(std::move(hiddenMarker.error()));
                        if (auto indicator = std::move(*hiddenMarker)) {
                            if (auto updated = indicator->set_visibility(
                                    !player_->inventory()->equipment_visibility(p.first));
                                !updated)
                                return updated;
                        }
                    }
                    if (p.first >= EquipmentSlot::Cosmetic1) {
                        if (auto hidden = itemSlot->hide(); !hidden)
                            return hidden;
                    }
                }
            }
        }
    }

    for (auto const& name : bagOrder) {
        auto tabConfig = itemBagConfig.get(name);
        if (!tabConfig)
            return std::unexpected(std::move(tabConfig.error()));
        auto itemTab = std::move(*tabConfig);
        auto gridName = itemTab.get<String>("itemGrid");
        if (!gridName)
            return std::unexpected(std::move(gridName.error()));
        auto gridWidget = fetch_child<ItemGridWidget>(std::move(*gridName));
        if (!gridWidget)
            return std::unexpected(std::move(gridWidget.error()));
        if (auto bagSet = (*gridWidget)->set_item_bag(player_->inventory()->bag_contents(name));
            !bagSet)
            return bagSet;
        itemGrids_[name] = std::move(*gridWidget);
        auto markerName = itemTab.get<String>("newItemMarker");
        if (!markerName)
            return std::unexpected(std::move(markerName.error()));
        auto markerWidget = fetch_child<Widget>(std::move(*markerName));
        if (!markerWidget)
            return std::unexpected(std::move(markerWidget.error()));
        newItemMarkers_[name] = std::move(*markerWidget);
        auto tabData = itemTab.get<String>("tabButtonData");
        if (!tabData)
            return std::unexpected(std::move(tabData.error()));
        tabButtonData_[name] = std::move(*tabData);
    }
    if (auto selected = select_tab(bagOrder[0]); !selected)
        return selected;

    auto centralPortrait = require_child<PortraitWidget>("portrait");
    if (!centralPortrait)
        return std::unexpected(std::move(centralPortrait.error()));
    if (auto bound = (*centralPortrait)->set_entity(player_); !bound)
        return bound;

    auto portrait =
        PortraitWidget::create(context(), player_, {.mode = PortraitMode::Bust, .icon = true});
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto playerName = player_->name();
    if (!playerName)
        return std::unexpected(std::move(playerName.error()));
    auto subtitleResult = config.get<String>("subtitle");
    if (!subtitleResult)
        return std::unexpected(std::move(subtitleResult.error()));
    if (auto updated =
            set_title(std::move(*portrait), std::move(*playerName), std::move(*subtitleResult));
        !updated)
        return updated;

    {
        auto showCosmetics = config.get<bool>("alwaysDisplayCosmetics", false);
        if (!showCosmetics)
            return std::unexpected(std::move(showCosmetics.error()));
        if ((displayingCosmetics_ = alwaysDisplayCosmetics_ = std::move(*showCosmetics))) {
            {
                for (auto const& p : EQUIPMENT_SLOT_NAMES) {
                    if (p.first >= EquipmentSlot::Cosmetic1) {
                        {
                            auto slotWidget = fetch_child<ItemSlotWidget>(p.second);
                            if (!slotWidget)
                                return std::unexpected(std::move(slotWidget.error()));
                            if (auto itemSlot = std::move(*slotWidget)) {
                                if (auto updated = itemSlot->set_visibility(true); !updated)
                                    return updated;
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
    auto sounds = config.get("sounds");
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    auto pickup = sounds->get("pickup").and_then(&Json::as<StringList>);
    if (!pickup)
        return std::unexpected(std::move(pickup.error()));
    pickUpSounds_ = std::move(*pickup);
    auto putdown = sounds->get("putdown").and_then(&Json::as<StringList>);
    if (!putdown)
        return std::unexpected(std::move(putdown.error()));
    putDownSounds_ = std::move(*putdown);
    auto someUp = sounds->get("someup").and_then(&Json::as<StringList>);
    if (!someUp)
        return std::unexpected(std::move(someUp.error()));
    someUpSounds_ = std::move(*someUp);
    auto someDown = sounds->get("somedown").and_then(&Json::as<StringList>);
    if (!someDown)
        return std::unexpected(std::move(someDown.error()));
    someDownSounds_ = std::move(*someDown);

    return {};
}

std::expected<void, StarException> InventoryPane::displayed() {
    if (auto shown = Pane::displayed(); !shown)
        return shown;
    expectingSwap_ = false;

    if (auto updated = update_items(); !updated)
        return updated;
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
                        auto tooltipTextResult = widgetData.opt<String>("tooltipText");
                        if (!tooltipTextResult)
                            return std::unexpected(std::move(tooltipTextResult.error()));
                        if (auto text = std::move(*tooltipTextResult)) {
                            return simple_tooltip_builder::build_tooltip(context(), *text);
                        }
                    }
                }
            }
        }
        if (auto itemGrid = as<ItemGridWidget>(child)) {
            auto hoveredItem = itemGrid->item_at(screenPosition);
            if (!hoveredItem)
                return std::unexpected(std::move(hoveredItem.error()));
            item = std::move(*hoveredItem);
        }
    }
    if (item) {
        return item_tooltip_builder::build_item_tooltip(context(), item, player_);
    }

    for (std::size_t i = 0; i < techIcons_.size(); ++i) {
        auto widget = tech_icon_widget_(techIcons_[i]);
        if (!widget || !widget->screen_bound_rect().contains(screenPosition))
            continue;

        auto lease = context().content().pin();
        auto catalog = lease.snapshot().get<TechDatabase>();
        if (!catalog)
            return std::unexpected(std::move(catalog.error()));
        if (auto tech = equipped_tech_config_(**catalog, TECH_TYPE_NAMES[i].first))
            return simple_tooltip_builder::build_tooltip(context(), *tech->get().description);
    }

    return {};
}

std::expected<bool, StarException> InventoryPane::send_event(InputEvent const& event) {
    if (alwaysDisplayCosmetics_) {
        return Pane::send_event(event);
    }

    if (auto mousePosition = Widget::context().mouse_position(event)) {
        bool displayingCosmetics = false;
        {
            for (auto const& p : EQUIPMENT_SLOT_NAMES) {
                if (p.first >= EquipmentSlot::HeadCosmetic) {
                    {
                        auto slotWidget = fetch_child<ItemSlotWidget>(p.second);
                        if (!slotWidget)
                            return std::unexpected(std::move(slotWidget.error()));
                        if (auto itemSlot = std::move(*slotWidget)) {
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
                            auto slotWidget = fetch_child<ItemSlotWidget>(p.second);
                            if (!slotWidget)
                                return std::unexpected(std::move(slotWidget.error()));
                            if (auto itemSlot = std::move(*slotWidget)) {
                                if (auto updated = itemSlot->set_visibility(displayingCosmetics);
                                    !updated)
                                    return std::unexpected(std::move(updated.error()));
                            }
                        }
                    }
                }
            }
            displayingCosmetics_ = displayingCosmetics;
        }
    }

    return Pane::send_event(event);
}

std::expected<bool, StarException> InventoryPane::give_container_result(ContainerResult result) {
    if (!expectingSwap_)
        return false;

    for (auto& item : result) {
        auto inv = player_->inventory();
        if (auto result = player_->trigger_pickup_events(item); !result)
            return std::unexpected(std::move(result.error()));

        auto unstackedRemainder = inv->stack_with(containerSource_, item);
        if (!unstackedRemainder)
            return std::unexpected(std::move(unstackedRemainder.error()));
        auto remainder = std::move(*unstackedRemainder);
        if (remainder && !remainder->empty()) {
            if (auto assigned = player_->give_item(remainder); !assigned)
                return std::unexpected(std::move(assigned.error()));
        }
    }

    expectingSwap_ = false;
    return true;
}

std::expected<void, StarException> InventoryPane::update_items() {
    for (auto& p : itemGrids_) {
        if (auto updated = p.second->update_item_state(); !updated)
            return updated;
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
        if (auto updated = p.second->update_item_state(); !updated)
            return updated;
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
    auto lease = context().content().pin();
    auto const& content = lease.snapshot();
    auto catalog = content.get<TechDatabase>();
    if (!catalog)
        return std::unexpected(std::move(catalog.error()));

    // An image-only publication can reuse the catalog and all its icon paths.
    if (techIconPublication_ != content.publication()) {
        techIconPublication_ = content.publication();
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

        // A failed replacement leaves both the displayed icon and its binding intact.
        if (auto set = widget->set_image(path); !set)
            return set;
        binding.displayedPath = path;
    }

    return {};
}

// Cache only the formatted value. A script may edit or replace the label between updates.
String const& InventoryPane::StatText::format(float value) {
    // Signed zeros compare equal but format differently.
    auto const key = std::bit_cast<std::uint32_t>(value);
    if (text.empty() || bits != key) {
        if (style == Style::Percentage)
            text = Star::format("{:.1f}%", value * 100);
        else if (style == Style::Protection && value == 0)
            text = "--";
        else
            text = Star::format("{:.1f}", value);
        bits = key;
    }
    return text;
}

String const& InventoryPane::CurrencyText::format(std::uint64_t value) {
    if (text.empty() || amount != value) {
        text = Star::to_string(value);
        amount = value;
    }
    return text;
}

std::expected<void, StarException> InventoryPane::update_stats_() {
    auto updateStat =
        [&](String const& name, StatText& cache,
            std::expected<float, StarException> value) -> std::expected<void, StarException> {
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto label = require_child<LabelWidget>(name);
        if (!label)
            return std::unexpected(std::move(label.error()));
        return (*label)->set_text(cache.format(*value));
    };
    if (auto health = updateStat("healthtext", healthText_, player_->max_health()); !health)
        return health;
    if (auto energy = updateStat("energytext", energyText_, player_->max_energy()); !energy)
        return energy;
    if (auto weapon = updateStat("weapontext", weaponText_, player_->power_multiplier()); !weapon)
        return weapon;
    if (auto defense = updateStat("defensetext", defenseText_, player_->protection()); !defense)
        return defense;

    auto money = require_child<LabelWidget>("lblMoney");
    if (!money)
        return std::unexpected(std::move(money.error()));
    if (auto set = (*money)->set_text(moneyText_.format(player_->currency("money"))); !set)
        return set;

    auto const essence = player_->currency("essence");
    auto icon = require_child<ImageWidget>("imgEssenceIcon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    if (auto shown = (*icon)->set_visibility(essence > 0); !shown)
        return shown;
    auto label = require_child<LabelWidget>("lblEssence");
    if (!label)
        return std::unexpected(std::move(label.error()));
    if (auto shown = (*label)->set_visibility(essence > 0); !shown)
        return shown;
    if (essence > 0)
        return (*label)->set_text(essenceText_.format(essence));
    return {};
}

std::expected<void, StarException> InventoryPane::update_pet_panel_() {
    auto pet = player_->companions()->first_companion("pets");
    auto portrait = require_child<ImageWidget>("companionSlot");
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));

    auto previousWidget = petPortraitWidget_.lock();
    if (pet && (previousWidget != *portrait || petPortraitCompanion_.lock() != pet)) {
        if (auto uploaded = (*portrait)->set_drawables(pet->portrait()); !uploaded) {
            // The previous portrait is intact but belongs to a different binding.
            // Hide it and retry the new binding on the next update.
            if (auto hidden = (*portrait)->hide(); !hidden)
                return hidden;
            return uploaded;
        }
        petPortraitWidget_ = *portrait;
        petPortraitCompanion_ = pet;
    }
    if (auto visible = (*portrait)->set_visibility(bool(pet)); !visible)
        return visible;

    if (!pet) {
        if (previousWidget == *portrait) {
            if (auto cleared = (*portrait)->set_drawables({}); !cleared)
                return cleared;
        }
        petPortraitCompanion_.reset();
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
        return config->get<String>("defaultPetNameLabel");
    }();
    if (!nameText)
        return std::unexpected(std::move(nameText.error()));
    if (auto labeled = (*nameLabel)->set_text(std::move(*nameText)); !labeled)
        return labeled;

    auto updateStat = [&](String const& labelName, String const& statName,
                          StatText& cache) -> std::expected<void, StarException> {
        auto label = require_child<LabelWidget>(labelName);
        if (!label)
            return std::unexpected(std::move(label.error()));
        if (pet) {
            auto stat = pet->stat(statName);
            if (!stat)
                return std::unexpected(std::move(stat.error()));
            if (*stat)
                return (*label)->set_text(cache.format(**stat));
        }
        return (*label)->set_text({});
    };
    if (auto attack = updateStat("companionAttackStat", "attack", petAttackText_); !attack)
        return attack;
    if (auto defense = updateStat("companionDefenseStat", "defense", petDefenseText_); !defense)
        return defense;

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
            auto primarySlotResult = inventory->custom_bar_primary_slot(i);
            if (!primarySlotResult)
                return std::unexpected(std::move(primarySlotResult.error()));
            if (auto primarySlot = std::move(*primarySlotResult)) {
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
            auto secondarySlotResult = inventory->custom_bar_secondary_slot(i);
            if (!secondarySlotResult)
                return std::unexpected(std::move(secondarySlotResult.error()));
            if (auto secondarySlot = std::move(*secondarySlotResult)) {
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
            auto removedItems = trashItem->take(trashItem->count());
            if (!removedItems)
                return std::unexpected(std::move(removedItems.error()));
        }
    } else {
        trashBurn_.reset();
    }
    trashSlot_->set_progress(trashBurn_.remaining_fraction());

    {
        for (auto const& p : EQUIPMENT_SLOT_NAMES) {
            {
                auto slotWidget = fetch_child<ItemSlotWidget>(p.second);
                if (!slotWidget)
                    return std::unexpected(std::move(slotWidget.error()));
                if (auto itemSlot = std::move(*slotWidget)) {
                    auto slotContents = inventory->items_at(p.first);
                    if (!slotContents)
                        return std::unexpected(std::move(slotContents.error()));
                    itemSlot->set_item(std::move(*slotContents));
                    itemSlot->show_link_indicator(customBarItems.contains(itemSlot->item()));
                    {
                        auto hiddenMarker = itemSlot->find_child<ImageWidget>("hidden");
                        if (!hiddenMarker)
                            return std::unexpected(std::move(hiddenMarker.error()));
                        if (auto indicator = std::move(*hiddenMarker)) {
                            if (auto updated = indicator->set_visibility(
                                    !inventory->equipment_visibility(p.first));
                                !updated)
                                return updated;
                        }
                    }
                }
            }
        }
    }

    if (auto icons = update_tech_icons_(); !icons)
        return icons;

    if (std::shared_ptr<Item> swapSlot = inventory->swap_slot_item()) {
        {
            auto selectedBagAcceptsItem = inventory->item_allowed_in_bag(swapSlot, selectedTab_);
            if (!selectedBagAcceptsItem)
                return std::unexpected(std::move(selectedBagAcceptsItem.error()));
            if (!std::move(*selectedBagAcceptsItem)) {
                for (auto& pair : itemGrids_) {
                    {
                        bool canSelectBag = static_cast<bool>(pair.first != selectedTab_);
                        if (canSelectBag) {
                            auto candidateBagAcceptsItem =
                                inventory->item_allowed_in_bag(swapSlot, pair.first);
                            if (!candidateBagAcceptsItem)
                                return std::unexpected(std::move(candidateBagAcceptsItem.error()));
                            canSelectBag = static_cast<bool>(std::move(*candidateBagAcceptsItem));
                        }
                        if (canSelectBag) {
                            if (auto selected = select_tab(pair.first); !selected)
                                return selected;
                            break;
                        }
                    }
                }
            }
        }
    }

    for (auto const& [name, grid] : itemGrids_) {
        if (auto updated = grid->update_item_state(customBarItems); !updated)
            return updated;
    }

    itemGrids_[selectedTab_]->clear_changed_slots();

    for (auto& pair : newItemMarkers_) {
        if (itemGrids_[pair.first]->slots_changed()) {
            if (auto shown = pair.second->show(); !shown)
                return shown;

        } else {
            if (auto hidden = pair.second->hide(); !hidden)
                return hidden;
        }
    }

    for (auto& techOverlay : disabledTechOverlays_) {
        if (auto updated = techOverlay->set_visibility(player_->tech_overridden()); !updated)
            return updated;
    }

    if (auto stats = update_stats_(); !stats)
        return stats;

    if (auto petPanel = update_pet_panel_(); !petPanel)
        return petPanel;

    if (auto item = inventory->swap_slot_item()) {
        float pitch =
            1.f - (static_cast<float>(item->count()) / static_cast<float>(item->max_stack())) * .2f;
        if (!currentSwapSlotItem_ || !item->matches(*currentSwapSlotItem_, true)) {
            auto pickupSound =
                RandomSource(context.root().random().next_u64()).sample_ref(pickUpSounds_);
            if (!pickupSound)
                return std::unexpected(std::move(pickupSound.error()));
            auto played = context.play_audio(pickupSound->get(), 0, 1.f, pitch);
            if (!played)
                return std::unexpected(std::move(played.error()));

        } else if (item->count() > currentSwapSlotItem_->count()) {
            auto someUpSound =
                RandomSource(context.root().random().next_u64()).sample_ref(someUpSounds_);
            if (!someUpSound)
                return std::unexpected(std::move(someUpSound.error()));
            auto played = context.play_audio(someUpSound->get(), 0, 1.f, pitch);
            if (!played)
                return std::unexpected(std::move(played.error()));

        } else if (item->count() < currentSwapSlotItem_->count()) {
            auto someDownSound =
                RandomSource(context.root().random().next_u64()).sample_ref(someDownSounds_);
            if (!someDownSound)
                return std::unexpected(std::move(someDownSound.error()));
            auto played = context.play_audio(someDownSound->get(), 0, 1.f, pitch);
            if (!played)
                return std::unexpected(std::move(played.error()));
        }

        currentSwapSlotItem_ = item->descriptor();
    } else {
        if (currentSwapSlotItem_) {
            auto putdownSound =
                RandomSource(context.root().random().next_u64()).sample_ref(putDownSounds_);
            if (!putdownSound)
                return std::unexpected(std::move(putdownSound.error()));
            auto played = context.play_audio(putdownSound->get());
            if (!played)
                return std::unexpected(std::move(played.error()));
        }
        currentSwapSlotItem_ = {};
    }

    auto playerName = player_->name();
    if (!playerName)
        return std::unexpected(std::move(playerName.error()));
    paneTitle = std::move(*playerName);

    return Pane::update(dt);
}

std::expected<void, StarException> InventoryPane::apply_tab_(String const& selected) {
    auto target = itemGrids_.find(selected);
    if (target == itemGrids_.end())
        return std::unexpected(GuiException::format("Unknown inventory grid '{}'", selected));

    for (auto const& [name, grid] : itemGrids_) {
        if (grid == target->second)
            continue;
        if (auto hidden = grid->hide(); !hidden)
            return hidden;
    }
    if (auto shown = target->second->show(); !shown)
        return shown;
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
    auto match =
        (*tabs)->find_button_id([&](ButtonWidget& button) -> std::expected<bool, StarException> {
            auto data = button.data().string_ref();
            if (!data)
                return std::unexpected(std::move(data.error()));
            if (data->get() == tab->second)
                return true;
            if (!caseInsensitiveMatch) {
                auto matches = data->get().equals_ignore_case(tab->second);
                if (!matches)
                    return matches;
                if (*matches)
                    caseInsensitiveMatch = button.button_group_id();
            }
            return false;
        });
    if (!match)
        return std::unexpected(std::move(match.error()));

    if (auto applied = apply_tab_(selected); !applied)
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
