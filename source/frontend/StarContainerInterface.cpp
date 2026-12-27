import star.json_extra;
import std;
import star.json;
import star.json_codec;
import star.xx_hash;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.strong_typedef;
import star.rpc_promise;
import star.vector;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.lua;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.image;
import star.weighted_pool;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.periodic_function;
import star.periodic;

import star.lua_root;

import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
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

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.renderer;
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

import star.container_entity;

import star.container_interactor;
import star.widget_parsing;
import star.gui_reader;

import star.container_interface;
import star.liquid_types;
import star.tile_sector_array;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.warping;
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
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.entity_rendering;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.item_grid_widget;
import star.label_widget;
import star.image_widget;
import star.pane_manager;
import star.fuel_widget;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.ai_types;
import star.radio_message_database;
import star.player;
import star.status_effect_entity;
import star.scripted_entity;
import star.wire_entity;
import star.object;
import star.widget_lua_bindings;
import star.augment_item;
import star.input;

import star.player_lua_bindings;
import star.item_tooltip;
import star.config_lua_bindings;
import star.status_controller_lua_bindings;

import star.player_inventory;
import star.item_bag;
import star.optional;

namespace Star {

ContainerPane::ContainerPane(GuiContext& guiContext) : Pane(guiContext), reader_(guiContext) {}

std::expected<std::shared_ptr<ContainerPane>, StarException>
ContainerPane::create(GuiContext& guiContext, std::shared_ptr<WorldClient> worldClient,
                      std::shared_ptr<Player> player,
                      std::shared_ptr<ContainerInteractor> containerInteractor) {
    auto pane = std::shared_ptr<ContainerPane>(new ContainerPane(guiContext));
    if (auto base = pane->initialize_pane(); !base)
        return std::unexpected(std::move(base.error()));
    if (auto initialized = pane->initialize_(std::move(worldClient), std::move(player),
                                             std::move(containerInteractor));
        !initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException>
ContainerPane::initialize_(std::shared_ptr<WorldClient> worldClient, std::shared_ptr<Player> player,
                           std::shared_ptr<ContainerInteractor> containerInteractor) {
    worldClient_ = std::move(worldClient);
    player_ = std::move(player);
    containerInteractor_ = std::move(containerInteractor);

    auto container = containerInteractor_->open_container();

    if (!container)
        return std::unexpected(
            StarException("Tried to instantiate a ContainerPane with no opened container!"));

    auto guiConfigResult = container->container_gui_config();
    if (!guiConfigResult)
        return std::unexpected(std::move(guiConfigResult.error()));
    auto guiConfig = std::move(*guiConfigResult);

    auto scriptsSetting = guiConfig.opt("scripts");
    if (!scriptsSetting)
        return std::unexpected(std::move(scriptsSetting.error()));
    auto scriptsJson = std::move(*scriptsSetting);
    if (scriptsJson) {
        auto scriptPaths = scriptsJson->as<StringList>();
        if (!scriptPaths)
            return std::unexpected(std::move(scriptPaths.error()));
        auto scripts = std::move(*scriptPaths);
        if (!script_) {
            script_.emplace(context().root());
            if (auto configured = script_->set_scripts(scripts); !configured)
                return configured;
        }
        auto widgetCallbacks = lua_bindings::make_widget_callbacks(context(), *this);
        if (!widgetCallbacks)
            return std::unexpected(std::move(widgetCallbacks.error()));
        if (auto installed = script_->add_callbacks("widget", std::move(*widgetCallbacks));
            !installed)
            return installed;
        auto configCallbacks = lua_bindings::make_config_callbacks(
            [guiConfig](String const& name, Json const& def) -> std::expected<Json, StarException> {
                return guiConfig.query(name, def);
            });
        if (!configCallbacks)
            return std::unexpected(std::move(configCallbacks.error()));
        if (auto installed = script_->add_callbacks("config", std::move(*configCallbacks));
            !installed)
            return installed;
        auto playerCallbacksResult =
            lua_bindings::make_player_callbacks(context().root(), *player_);
        if (!playerCallbacksResult)
            return std::unexpected(std::move(playerCallbacksResult.error()));
        if (auto installed = script_->add_callbacks("player", std::move(*playerCallbacksResult));
            !installed)
            return installed;
        auto statusCallbacksResult =
            lua_bindings::make_status_controller_callbacks(player_->status_controller());
        if (!statusCallbacksResult)
            return std::unexpected(std::move(statusCallbacksResult.error()));
        if (auto installed = script_->add_callbacks("status", std::move(*statusCallbacksResult));
            !installed)
            return installed;

        LuaCallbacks containerPaneCallbacks;
        if (auto registered =
                containerPaneCallbacks.register_callback("containerEntityId",
                                                         [this]() -> std::optional<EntityId> {
                                                             return containerInteractor_
                                                                 ->open_container_id();
                                                         });
            !registered)
            return registered;
        if (auto registered =
                containerPaneCallbacks.register_callback("playerEntityId",
                                                         [this]() { return player_->entity_id(); });
            !registered)
            return registered;
        if (auto registered =
                containerPaneCallbacks.register_callback("dismiss",
                                                         [this]()
                                                             -> std::expected<void, StarException> {
                                                             dismiss();
                                                             return {};
                                                         });
            !registered)
            return registered;
        if (auto installed = script_->add_callbacks("pane", containerPaneCallbacks); !installed)
            return installed;

        auto scriptDeltaResult = guiConfig.get<std::uint64_t>("scriptDelta", 1);
        if (!scriptDeltaResult)
            return std::unexpected(std::move(scriptDeltaResult.error()));
        script_->set_update_delta(std::move(*scriptDeltaResult));
    }

    auto rightClickCallback = [this](std::size_t index) -> std::expected<void, StarException> {
        if (expectingSwap_ != ExpectingSwap::None)
            return {};

        auto callbackContainer = containerInteractor_->open_container();

        if (!callbackContainer)
            return {};

        {
            auto slotEntry = callbackContainer->item_bag()->at(index);
            if (!slotEntry)
                return std::unexpected(std::move(slotEntry.error()));
            if (std::shared_ptr<Item> slotItem = std::move(*slotEntry)) {
                auto swapItem = player_->inventory()->swap_slot_item();
                if (!swapItem || swapItem->empty() ||
                    swapItem->could_stack(optional_ref(slotItem))) {
                    std::size_t count = swapItem ? swapItem->could_stack(optional_ref(slotItem))
                                                 : slotItem->max_stack();
                    if (context().shift_held())
                        count =
                            std::max<std::uint64_t>(1,
                                                    std::min<std::uint64_t>(count,
                                                                            slotItem->count() / 2));
                    else
                        count = 1;

                    if (auto removedItems =
                            containerInteractor_->take_from_container_slot(index, count);
                        !removedItems)
                        return removedItems;
                    expectingSwap_ = ExpectingSwap::SwapSlotStack;
                } else if (is<AugmentItem>(swapItem)) {
                    if (auto applied =
                            containerInteractor_->apply_augment_in_container(index, swapItem);
                        !applied)
                        return applied;
                    if (auto clearedSwapSlot = player_->inventory()->set_swap_slot_item({});
                        !clearedSwapSlot)
                        return clearedSwapSlot;
                    expectingSwap_ = ExpectingSwap::SwapSlot;
                }
            }
        }

        return {};
    };

    reader_.register_callback("close", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });
    reader_.register_callback("itemGrid",
                              [this](Widget& paneObj) -> std::expected<void, StarException> {
                                  if (auto itemGrid = as_ref<ItemGridWidget>(paneObj)) {
                                      if (auto swapped = swap_slot_(itemGrid->get()); !swapped)
                                          return swapped;

                                  } else
                                      return std::unexpected(GuiException(
                                          "Invalid object type, expected ItemGridWidget."));

                                  return {};
                              });
    reader_.register_callback("itemGrid.right",
                              [rightClickCallback](
                                  Widget& paneObj) -> std::expected<void, StarException> {
                                  if (auto itemGrid = as_ref<ItemGridWidget>(paneObj)) {
                                      if (auto invoked =
                                              rightClickCallback(itemGrid->get().selected_index());
                                          !invoked)
                                          return invoked;

                                  } else
                                      return std::unexpected(GuiException(
                                          "Invalid object type, expected ItemGridWidget."));

                                  return {};
                              });

    reader_.register_callback("itemGrid2",
                              [this](Widget& paneObj) -> std::expected<void, StarException> {
                                  if (auto itemGrid = as_ref<ItemGridWidget>(paneObj)) {
                                      if (auto swapped = swap_slot_(itemGrid->get()); !swapped)
                                          return swapped;

                                  } else
                                      return std::unexpected(GuiException(
                                          "Invalid object type, expected ItemGridWidget."));

                                  return {};
                              });
    reader_.register_callback("itemGrid2.right",
                              [rightClickCallback](
                                  Widget& paneObj) -> std::expected<void, StarException> {
                                  if (auto itemGrid = as_ref<ItemGridWidget>(paneObj)) {
                                      if (auto invoked =
                                              rightClickCallback(itemGrid->get().selected_index());
                                          !invoked)
                                          return invoked;

                                  } else
                                      return std::unexpected(GuiException(
                                          "Invalid object type, expected ItemGridWidget."));

                                  return {};
                              });

    reader_.register_callback("outputItemGrid",
                              [this](Widget& paneObj) -> std::expected<void, StarException> {
                                  if (auto itemGrid = as_ref<ItemGridWidget>(paneObj)) {
                                      if (auto swapped = swap_slot_(itemGrid->get()); !swapped)
                                          return swapped;

                                  } else
                                      return std::unexpected(GuiException(
                                          "Invalid object type, expected ItemGridWidget."));

                                  return {};
                              });
    reader_.register_callback("outputItemGrid.right",
                              [rightClickCallback](
                                  Widget& paneObj) -> std::expected<void, StarException> {
                                  if (auto itemGrid = as_ref<ItemGridWidget>(paneObj)) {
                                      if (auto invoked =
                                              rightClickCallback(itemGrid->get().selected_index());
                                          !invoked)
                                          return invoked;

                                  } else
                                      return std::unexpected(GuiException(
                                          "Invalid object type, expected ItemGridWidget."));

                                  return {};
                              });

    reader_.register_callback("toggleCrafting", [this](Widget&) { return toggle_crafting_(); });

    reader_.register_callback("clear",
                              [this](Widget&) { return containerInteractor_->clear_container(); });
    reader_.register_callback("burn",
                              [this](Widget&) { return containerInteractor_->burn_container(); });

    {
        auto callbackConfig = guiConfig.get("scriptWidgetCallbacks", JsonArray{});
        if (!callbackConfig)
            return std::unexpected(std::move(callbackConfig.error()));
        auto callbackNames = callbackConfig->as<StringList>();
        if (!callbackNames)
            return std::unexpected(std::move(callbackNames.error()));
        for (auto const& callbackName : std::move(*callbackNames)) {
            reader_.register_callback(callbackName,
                                      [this, callbackName](
                                          Widget& widget) -> std::expected<void, StarException> {
                                          auto invoked = recover_lua_script_error(
                                              script_->invoke(callbackName, widget.name(),
                                                              widget.data()));
                                          if (!invoked)
                                              return std::unexpected(std::move(invoked.error()));

                                          return {};
                                      });
        }
    }

    auto layout = guiConfig.get("gui");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    if (auto built = reader_.construct(std::move(*layout), *this); !built)
        return built;

    {
        auto countLabel = fetch_child<LabelWidget>("count");
        if (!countLabel)
            return std::unexpected(std::move(countLabel.error()));
        if (auto countWidget = std::move(*countLabel)) {
            auto countText =
                countWidget->text().replace("<slots>",
                                            Star::to_string(container->container_size()));
            if (!countText)
                return std::unexpected(std::move(countText.error()));
            if (auto updated = countWidget->set_text(std::move(*countText)); !updated)
                return updated;
        }
    }

    itemBag_ = std::make_shared<ItemBag>(context().root(), container->container_size());
    auto mainGrid = require_child<ItemGridWidget>("itemGrid");
    if (!mainGrid)
        return std::unexpected(std::move(mainGrid.error()));
    if (auto result = (*mainGrid)->set_item_bag(itemBag_); !result)
        return result;
    for (auto const& name : {String("itemGrid2"), String("outputItemGrid")}) {
        auto child = fetch_child(name);
        if (!child)
            return std::unexpected(std::move(child.error()));
        if (!*child)
            continue;
        auto grid = as_ref<ItemGridWidget>(**child);
        if (!grid)
            return std::unexpected(GuiException::format("Expected ItemGridWidget '{}'", name));
        if (auto result = grid->get().set_item_bag(itemBag_); !result)
            return result;
    }

    {
        auto hasIcon = container->icon_item();
        if (!hasIcon)
            return std::unexpected(std::move(hasIcon.error()));
        if (std::move(*hasIcon)) {
            auto binding = context().content().pin();
            auto database = binding.snapshot().get<ItemDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto itemDatabase = std::move(*database);
            auto iconDescriptor = container->icon_item();
            if (!iconDescriptor)
                return std::unexpected(std::move(iconDescriptor.error()));
            auto iconItemResult = itemDatabase->item_shared(std::move(*iconDescriptor));
            if (!iconItemResult)
                return std::unexpected(std::move(iconItemResult.error()));
            auto iconItem = std::move(*iconItemResult);
            auto iconSlot =
                ItemSlotWidget::create(context(), iconItem, "/interface/inventory/portrait.png");
            if (!iconSlot)
                return std::unexpected(std::move(iconSlot.error()));
            auto icon = std::move(*iconSlot);
            icon->show_durability(false);
            icon->show_rarity(false);
            icon->set_backing_image_affinity(true, true);
            auto description = container->container_description();
            if (!description)
                return std::unexpected(std::move(description.error()));
            auto subtitle = container->container_sub_title();
            if (!subtitle)
                return std::unexpected(std::move(subtitle.error()));
            if (auto updated = set_title(icon, std::move(*description), std::move(*subtitle));
                !updated)
                return updated;
        }
    }

    {
        auto hasObjectImage = contains_child("objectImage");
        if (!hasObjectImage)
            return std::unexpected(std::move(hasObjectImage.error()));
        if (std::move(*hasObjectImage))
            if (auto containerObject = as<Object>(container)) {
                auto objectImageResult = fetch_child<ImageWidget>("objectImage");
                if (!objectImageResult)
                    return std::unexpected(std::move(objectImageResult.error()));
                auto cursorDrawables = containerObject->cursor_hint_drawables();
                if (!cursorDrawables)
                    return std::unexpected(std::move(cursorDrawables.error()));
                if (auto updated =
                        std::move(*objectImageResult)->set_drawables(std::move(*cursorDrawables));
                    !updated)
                    return updated;
            }
    }

    expectingSwap_ = ExpectingSwap::None;
    return {};
}

std::expected<void, StarException> ContainerPane::displayed() {
    if (auto shown = Pane::displayed(); !shown)
        return shown;

    expectingSwap_ = ExpectingSwap::None;

    if (script_) {
        if (worldClient_ && worldClient_->in_world()) {
            if (auto invoked = recover_lua_script_error(script_->init(*worldClient_)); !invoked)
                return invoked;
        }

        auto invoked = recover_lua_script_error(script_->invoke("displayed"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    return {};
}

std::expected<void, StarException> ContainerPane::dismissed() {
    if (auto hidden = Pane::dismissed(); !hidden)
        return hidden;

    if (script_) {
        auto invoked = recover_lua_script_error(script_->invoke("dismissed"));
        if (!invoked)
            return std::unexpected(std::move(invoked.error()));
        if (auto invokedResult = recover_lua_script_error(script_->uninit()); !invokedResult)
            return invokedResult;
    }
    return {};
}

std::expected<bool, StarException> ContainerPane::give_container_result(ContainerResult result) {
    if (expectingSwap_ == ExpectingSwap::None)
        return false;

    for (auto item : result) {
        auto inv = player_->inventory();
        if (auto result = player_->trigger_pickup_events(item); !result)
            return std::unexpected(std::move(result.error()));

        if (expectingSwap_ == ExpectingSwap::SwapSlot) {
            if (auto clearedSwap = player_->clear_swap(); !clearedSwap)
                return std::unexpected(std::move(clearedSwap.error()));
            if (auto assignedSwapItem = inv->set_swap_slot_item(item); !assignedSwapItem)
                return std::unexpected(std::move(assignedSwapItem.error()));
        } else if (expectingSwap_ == ExpectingSwap::SwapSlotStack) {
            auto swapItem = inv->swap_slot_item();
            if (swapItem && swapItem->stack_with(optional_ref(item))) {
                continue;
            } else {
                if (auto clearedSwap = inv->clear_swap(); !clearedSwap)
                    return clearedSwap;
                if (auto assignedSwapItem = inv->set_swap_slot_item(item); !assignedSwapItem)
                    return std::unexpected(std::move(assignedSwapItem.error()));
            }
        } else {
            auto inventoryRemainder = inv->add_items(item);
            if (!inventoryRemainder)
                return std::unexpected(std::move(inventoryRemainder.error()));
            if (auto added = containerInteractor_->add_to_container(std::move(*inventoryRemainder));
                !added)
                return std::unexpected(std::move(added.error()));
        }
    }

    expectingSwap_ = ExpectingSwap::None;
    return true;
}

std::expected<std::shared_ptr<Pane>, StarException>
ContainerPane::create_tooltip(Vec2I const& screenPosition) {
    std::shared_ptr<Item> item;
    if (auto child = get_child_at(screenPosition)) {
        if (auto itemSlot = as<ItemSlotWidget>(child))
            item = itemSlot->item();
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
    return {};
}

std::expected<void, StarException> ContainerPane::swap_slot_(ItemGridWidget& grid) {
    if (!containerInteractor_->container_open())
        return {};
    auto inv = player_->inventory();
    if (context().shift_held()) {
        auto selectedItem = grid.selected_item();
        if (!selectedItem)
            return std::unexpected(std::move(selectedItem.error()));
        auto containerItem = std::move(*selectedItem);
        {
            bool fitsInventory = static_cast<bool>(containerItem);
            if (fitsInventory) {
                auto availableCapacity = inv->items_can_fit(containerItem);
                if (!availableCapacity)
                    return std::unexpected(std::move(availableCapacity.error()));
                fitsInventory =
                    static_cast<bool>(std::move(*availableCapacity) >= containerItem->count());
            }
            if (fitsInventory) {
                if (auto swapped =
                        containerInteractor_->swap_in_container(grid.selected_index(), {});
                    !swapped)
                    return swapped;
                expectingSwap_ = ExpectingSwap::Inventory;
            }
        }
    } else {
        if (auto swapped = containerInteractor_->swap_in_container(grid.selected_index(),
                                                                   inv->swap_slot_item());
            !swapped)
            return swapped;
        if (auto clearedSwapSlot = inv->set_swap_slot_item({}); !clearedSwapSlot)
            return clearedSwapSlot;
        expectingSwap_ = ExpectingSwap::SwapSlot;
    }
    return {};
}

std::expected<void, StarException> ContainerPane::toggle_crafting_() {
    if (auto container = containerInteractor_->open_container())
        return container->is_crafting() ? container->stop_crafting() : container->start_crafting();
    return context().root().logger().warn("Cannot toggle crafting without an open container");
}

std::expected<void, StarException> ContainerPane::update_fuel_() {
    auto gauge = fetch_child<FuelWidget>("fuelGauge");
    if (!gauge)
        return std::unexpected(std::move(gauge.error()));
    if (!*gauge)
        return {};

    auto current = worldClient_->get_property("ship.fuel", 0).and_then(fuel_value);
    if (!current)
        return std::unexpected(std::move(current.error()));
    auto capacity = worldClient_->get_property("ship.maxFuel", 0).and_then(fuel_value);
    if (!capacity)
        return std::unexpected(std::move(capacity.error()));

    auto preview = std::min(*current, *capacity);
    FuelStacks stacks;
    // Validate all slots before publishing, including those beyond a full tank.
    for (auto const& item : itemBag_->item_slots()) {
        if (!item)
            continue;
        auto amount = item->instance_value("fuelAmount", 0).and_then(fuel_value);
        if (!amount)
            return std::unexpected(std::move(amount.error()));
        if (*amount && preview < *capacity && stacks.insert(item))
            preview += fuel_contribution(*capacity - preview, *amount, item->count()).added;
    }
    (*gauge)->set_fuel(*current, *capacity, preview);
    return {};
}

std::expected<void, StarException> ContainerPane::update(float dt) {
    if (auto updated = Pane::update(dt); !updated)
        return updated;
    if (script_) {
        auto updated = recover_lua_script_error(script_->update(script_->update_dt(dt)));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    auto input = context().input();
    if (!input)
        return std::unexpected(std::move(input.error()));
    if (!containerInteractor_->container_open()) {
        itemBag_->clear_items();
        dismiss();
        return {};
    }

    auto container = containerInteractor_->open_container();
    {
        // Keep the source alive while borrowing slots. Replacing, never stacking,
        // preserves in-place changes without mutating the container's items.
        auto const source = container->item_bag();
        auto const& items = source->items();
        if (items.size() != itemBag_->size())
            return std::unexpected(GuiException("Container size changed while open"));
        auto& display = itemBag_->items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (display[i] != items[i])
                display[i] = items[i];
        }
    }

    if (!container->is_interactive())
        return {};

    auto const progress = container->crafting_progress();
    for (String const& name : {String("itemGrid"), String("itemGrid2")}) {
        auto grid = fetch_child<ItemGridWidget>(name);
        if (!grid)
            return std::unexpected(std::move(grid.error()));
        if (!*grid)
            continue;
        if (auto result = (*grid)->update_all_item_slots(progress); !result)
            return result;
    }
    if (auto updated = update_fuel_(); !updated)
        return updated;
    if (input->get().bind_down("asterbound", "takeAll"))
        return containerInteractor_->clear_container();
    return {};
}

}  // namespace Star
