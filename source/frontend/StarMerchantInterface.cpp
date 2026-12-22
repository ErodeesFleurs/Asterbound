import std;
import star.memory;
import star.json;
import star.xx_hash;
import star.json_extra;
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
import star.lexical_cast;
import star.image;
import star.math_common;
import star.format;
import star.weighted_pool;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.periodic_function;

import star.lua_root;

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
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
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

import star.merchant_interface;
import star.widget_parsing;
import star.gui_reader;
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
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.button_group;
import star.button_widget;
import star.label_widget;
import star.text_box_widget;
import star.image_widget;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.item_grid_widget;
import star.list_widget;
import star.tab_set;

import star.item_tooltip;

import star.player_inventory;
import star.item_bag;

import star.quest_manager;

import star.algorithm;
namespace Star {

namespace {

// Both counts and totals must remain positive integers in the onBuy JSON.
constexpr auto MAX_PURCHASE_VALUE =
    static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

std::uint64_t purchase_total(std::uint64_t perBundle, int bundles) {
    if (bundles <= 0 || perBundle > MAX_PURCHASE_VALUE / static_cast<std::uint64_t>(bundles))
        return 0;
    return perBundle * static_cast<std::uint64_t>(bundles);
}

}  // namespace

MerchantPane::MerchantPane(GuiContext& guiContext) : Pane(guiContext) {}

std::expected<std::shared_ptr<MerchantPane>, StarException>
MerchantPane::create(GuiContext& guiContext, std::shared_ptr<WorldClient> worldClient,
                     std::shared_ptr<Player> player, Json const& settings,
                     EntityId sourceEntityId) {
    auto pane = std::shared_ptr<MerchantPane>(new MerchantPane(guiContext));
    auto base = pane->initialize_pane();
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto initialized =
        pane->initialize_(std::move(worldClient), std::move(player), settings, sourceEntityId);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException>
MerchantPane::initialize_(std::shared_ptr<WorldClient> worldClient, std::shared_ptr<Player> player,
                          Json const& settings, EntityId sourceEntityId) {
    worldClient_ = std::move(worldClient);
    player_ = std::move(player);
    sourceEntityId_ = sourceEntityId;

    auto assetsResult568 = context().root().assets();
    if (!assetsResult568)
        return std::unexpected(std::move(assetsResult568.error()));
    auto assets = std::move(*assetsResult568);
    auto getResult569 = settings.get("config", "/interface/windowconfig/merchant.config");
    if (!getResult569)
        return std::unexpected(std::move(getResult569.error()));
    auto baseConfig = std::move(*getResult569);
    auto fetchJsonResult570 = assets->fetch_json(baseConfig);
    if (!fetchJsonResult570)
        return std::unexpected(std::move(fetchJsonResult570.error()));
    settings_ = json_merge(std::move(*fetchJsonResult570), settings);

    auto refreshConfig = assets->json("/merchant.config:autoRefreshRate");
    if (!refreshConfig)
        return std::unexpected(std::move(refreshConfig.error()));
    auto refreshDuration = std::move(*refreshConfig).as<float>();
    if (!refreshDuration)
        return std::unexpected(std::move(refreshDuration.error()));
    refreshTimer_ = GameTimer(std::move(*refreshDuration));

    auto jsonResult573 = assets->json("/merchant.config:defaultBuyFactor");
    if (!jsonResult573)
        return std::unexpected(std::move(jsonResult573.error()));
    auto toFloatResult574 = std::move(*jsonResult573).as<float>();
    if (!toFloatResult574)
        return std::unexpected(std::move(toFloatResult574.error()));
    auto getFloatResult575 = settings_.get<float>("buyFactor", std::move(*toFloatResult574));
    if (!getFloatResult575)
        return std::unexpected(std::move(getFloatResult575.error()));
    buyFactor_ = std::move(*getFloatResult575);
    auto jsonResult576 = assets->json("/merchant.config:defaultSellFactor");
    if (!jsonResult576)
        return std::unexpected(std::move(jsonResult576.error()));
    auto toFloatResult577 = std::move(*jsonResult576).as<float>();
    if (!toFloatResult577)
        return std::unexpected(std::move(toFloatResult577.error()));
    auto getFloatResult578 = settings_.get<float>("sellFactor", std::move(*toFloatResult577));
    if (!getFloatResult578)
        return std::unexpected(std::move(getFloatResult578.error()));
    sellFactor_ = std::move(*getFloatResult578);

    auto getUIntResult579 = settings_.get<std::uint64_t>("sellContainerSize");
    if (!getUIntResult579)
        return std::unexpected(std::move(getUIntResult579.error()));
    itemBag_ = std::make_shared<ItemBag>(context().root(), std::move(*getUIntResult579));

    auto jsonResult580 = assets->json("/interface/windowconfig/crafting.config:default");
    if (!jsonResult580)
        return std::unexpected(std::move(jsonResult580.error()));
    auto defaultMaxBuyCount = std::move(*jsonResult580).get<std::int64_t>("maxSpinCount", 1000);
    if (!defaultMaxBuyCount)
        return std::unexpected(std::move(defaultMaxBuyCount.error()));
    auto maxBuyCountSetting = settings_.get<std::int64_t>("maxSpinCount", *defaultMaxBuyCount);
    if (!maxBuyCountSetting)
        return std::unexpected(std::move(maxBuyCountSetting.error()));
    maxBuyCount_ = static_cast<int>(
        std::clamp<std::int64_t>(*maxBuyCountSetting, 0, std::numeric_limits<int>::max()));

    GuiReader reader(context());
    reader.register_callback("spinCount.up", [this](Widget&) -> std::expected<void, StarException> {
        auto maximum = max_buy_count_();
        if (!maximum)
            return std::unexpected(std::move(maximum.error()));
        if (selectedIndex_ == npos || maxBuyCount_ == 0)
            buyCount_ = 0;
        else if (buyCount_ < *maximum)
            ++buyCount_;
        else
            buyCount_ = 1;
        return count_changed_();
    });

    reader.register_callback("spinCount.down",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 if (selectedIndex_ == npos || maxBuyCount_ == 0) {
                                     buyCount_ = 0;
                                 } else if (buyCount_ > 1) {
                                     --buyCount_;
                                 } else {
                                     auto maximum = max_buy_count_();
                                     if (!maximum)
                                         return std::unexpected(std::move(maximum.error()));
                                     buyCount_ = std::max(*maximum, 1);
                                 }
                                 return count_changed_();
                             });

    reader.register_callback("countChanged", [this](Widget&) { return count_changed_(); });
    reader.register_callback("parseCountText", [this](Widget&) { return count_text_changed_(); });
    reader.register_callback("buy", [this](Widget&) { return buy_(); });

    reader.register_callback("sell", [this](Widget&) -> std::expected<void, StarException> {
        auto sellResult590 = sell_();
        if (!sellResult590)
            return std::unexpected(std::move(sellResult590.error()));
        return {};
    });

    reader.register_callback("close", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });

    reader.register_callback("itemGrid", [this](Widget&) -> std::expected<void, StarException> {
        auto swapSlotResult591 = swap_slot_();
        if (!swapSlotResult591)
            return std::unexpected(std::move(swapSlotResult591.error()));
        auto updateSellTotalResult592 = update_sell_total_();
        if (!updateSellTotalResult592)
            return std::unexpected(std::move(updateSellTotalResult592.error()));

        return {};
    });

    auto getResult593 = settings_.get("paneLayout");
    if (!getResult593)
        return std::unexpected(std::move(getResult593.error()));
    Json paneLayout = std::move(*getResult593);
    auto getResult594 = settings_.get("paneLayoutOverride", {});
    if (!getResult594)
        return std::unexpected(std::move(getResult594.error()));
    paneLayout = json_merge(paneLayout, std::move(*getResult594));
    auto constructResult595 = reader.construct(paneLayout, *this);
    if (!constructResult595)
        return std::unexpected(std::move(constructResult595.error()));

    auto findChildResult596 = find_child<TabSetWidget>("buySellTabs");
    if (!findChildResult596)
        return std::unexpected(std::move(findChildResult596.error()));
    if (!*findChildResult596)
        return std::unexpected(GuiException("Merchant requires a buySellTabs tab set"));
    tabSet_ = std::move(*findChildResult596);
    tabSet_->set_callback([owner = std::weak_ptr(as<MerchantPane>(shared_from_this()))](
                              Widget&) -> std::expected<void, StarException> {
        auto pane = owner.lock();
        if (!pane)
            return std::unexpected(GuiException("Merchant tab owner no longer exists"));
        auto body = pane->tabSet_->selected_tab() == 0 ? pane->settings_.get<String>("buyBody")
                                                       : pane->settings_.get<String>("sellBody");
        if (!body)
            return std::unexpected(std::move(body.error()));
        auto background = pane->get_bg();
        background.body = std::move(*body);
        return pane->set_bg(background);
    });
    auto findChildResult600 = find_child<ListWidget>("itemList");
    if (!findChildResult600)
        return std::unexpected(std::move(findChildResult600.error()));
    itemGuiList_ = std::move(*findChildResult600);
    auto findChildResult601 = find_child<TextBoxWidget>("tbCount");
    if (!findChildResult601)
        return std::unexpected(std::move(findChildResult601.error()));
    countTextBox_ = std::move(*findChildResult601);
    auto findChildResult602 = find_child<LabelWidget>("lblBuyTotal");
    if (!findChildResult602)
        return std::unexpected(std::move(findChildResult602.error()));
    buyTotalLabel_ = std::move(*findChildResult602);
    auto findChildResult603 = find_child<ButtonWidget>("btnBuy");
    if (!findChildResult603)
        return std::unexpected(std::move(findChildResult603.error()));
    buyButton_ = std::move(*findChildResult603);
    buyButton_->disable();
    auto findChildResult604 = find_child<LabelWidget>("lblSellTotal");
    if (!findChildResult604)
        return std::unexpected(std::move(findChildResult604.error()));
    sellTotalLabel_ = std::move(*findChildResult604);
    auto findChildResult605 = find_child<ButtonWidget>("btnSell");
    if (!findChildResult605)
        return std::unexpected(std::move(findChildResult605.error()));
    sellButton_ = std::move(*findChildResult605);

    auto findChildResult606 = find_child<ItemGridWidget>("itemGrid");
    if (!findChildResult606)
        return std::unexpected(std::move(findChildResult606.error()));
    itemGrid_ = std::move(*findChildResult606);
    auto setItemBagResult607 = itemGrid_->set_item_bag(itemBag_);
    if (!setItemBagResult607)
        return std::unexpected(std::move(setItemBagResult607.error()));

    auto buildItemListResult608 = build_item_list_();
    if (!buildItemListResult608)
        return std::unexpected(std::move(buildItemListResult608.error()));

    auto updateSelectionResult609 = update_selection_();
    if (!updateSelectionResult609)
        return std::unexpected(std::move(updateSelectionResult609.error()));

    auto updateSellTotalResult610 = update_sell_total_();
    if (!updateSellTotalResult610)
        return std::unexpected(std::move(updateSellTotalResult610.error()));

    return {};
}

std::expected<void, StarException> MerchantPane::displayed() {
    auto displayedResult611 = Pane::displayed();
    if (!displayedResult611)
        return std::unexpected(std::move(displayedResult611.error()));

    return {};
}

std::expected<void, StarException> MerchantPane::dismissed() {
    auto dismissedResult612 = Pane::dismissed();
    if (!dismissedResult612)
        return std::unexpected(std::move(dismissedResult612.error()));

    for (auto unsold : itemBag_->take_all()) {
        auto giveItemResult613 = player_->give_item(unsold);
        if (!giveItemResult613)
            return std::unexpected(std::move(giveItemResult613.error()));
    }

    if (sourceEntityId_ != NULL_ENTITY_ID) {
        auto sendEntityMessageResult614 =
            worldClient_->send_entity_message(sourceEntityId_, "onMerchantClosed");
        if (!sendEntityMessageResult614)
            return std::unexpected(std::move(sendEntityMessageResult614.error()));
    }

    return {};
}

std::expected<std::shared_ptr<Pane>, StarException>
MerchantPane::create_tooltip(Vec2I const& screenPosition) {
    if (tabSet_->selected_tab() == 0) {
        for (std::size_t i = 0; i < itemGuiList_->num_children(); ++i) {
            auto entry = itemGuiList_->item_at(i);
            if (entry->get_child_at(screenPosition)) {
                auto itemConfig = itemList_.get(i);
                auto binding = context().content().pin();
                auto itemDatabaseResult615 = binding.snapshot().get<ItemDatabase>();
                if (!itemDatabaseResult615)
                    return std::unexpected(std::move(itemDatabaseResult615.error()));
                auto getResult616 = itemConfig.get("item");
                if (!getResult616)
                    return std::unexpected(std::move(getResult616.error()));
                auto createResult617 = ItemDescriptor::create(std::move(*getResult616));
                if (!createResult617)
                    return std::unexpected(std::move(createResult617.error()));
                auto listedItem =
                    std::move(*itemDatabaseResult615)->item_shared(std::move(*createResult617));
                if (!listedItem)
                    return std::unexpected(std::move(listedItem.error()));
                std::shared_ptr<Item> item = std::move(*listedItem);
                auto buildItemTooltipResult619 =
                    item_tooltip_builder::build_item_tooltip(context(), item, player_);
                if (!buildItemTooltipResult619)
                    return std::unexpected(std::move(buildItemTooltipResult619.error()));
                return std::move(*buildItemTooltipResult619);
            }
        }
    } else {
        {
            auto itemAtResult620 = itemGrid_->item_at(screenPosition);
            if (!itemAtResult620)
                return std::unexpected(std::move(itemAtResult620.error()));
            if (auto item = std::move(*itemAtResult620)) {
                auto buildItemTooltipResult621 =
                    item_tooltip_builder::build_item_tooltip(context(), item, player_);
                if (!buildItemTooltipResult621)
                    return std::unexpected(std::move(buildItemTooltipResult621.error()));
                return std::move(*buildItemTooltipResult621);
            }
        }
    }
    return {};
}

std::expected<void, StarException> MerchantPane::update(float dt) {
    auto updateResult622 = Pane::update(dt);
    if (!updateResult622)
        return std::unexpected(std::move(updateResult622.error()));

    {
        bool condition624 = static_cast<bool>(sourceEntityId_ != NULL_ENTITY_ID);
        if (condition624) {
            auto playerCanReachEntityResult623 =
                worldClient_->player_can_reach_entity(sourceEntityId_);
            if (!playerCanReachEntityResult623)
                return std::unexpected(std::move(playerCanReachEntityResult623.error()));
            condition624 = static_cast<bool>(!std::move(*playerCanReachEntityResult623));
        }
        if (condition624)
            dismiss();
    }

    if (refreshTimer_.wrap_tick(context().root().timing().time_step())) {
        if (!itemList_.empty()) {
            auto view = context().content().snapshot<ItemDatabase>();
            if (!view)
                return std::unexpected(std::move(view.error()));
            auto binding = view->bind();
            auto const& database = view->get<ItemDatabase>().get();
            for (std::size_t i = 0; i < itemList_.size(); ++i) {
                auto itemConfig = itemList_.get(i);
                auto itemWidget = itemGuiList_->item_at(i);
                if (auto setup = setup_widget_(itemWidget, itemConfig, database); !setup)
                    return setup;
            }
        }
        if (auto updated = update_buy_total_(); !updated)
            return std::unexpected(std::move(updated.error()));
    }

    auto updateSelectionResult627 = update_selection_();
    if (!updateSelectionResult627)
        return std::unexpected(std::move(updateSelectionResult627.error()));

    auto updateAllItemSlotsResult628 = itemGrid_->update_all_item_slots();
    if (!updateAllItemSlotsResult628)
        return std::unexpected(std::move(updateAllItemSlotsResult628.error()));

    return {};
}

EntityId MerchantPane::source_entity_id() const {
    return sourceEntityId_;
}

std::expected<std::shared_ptr<Item>, StarException>
MerchantPane::add_items(std::shared_ptr<Item> const& items) {
    if (tabSet_->selected_tab() == 1) {
        auto unsoldRemainder = itemBag_->add_items(items);
        if (!unsoldRemainder)
            return std::unexpected(std::move(unsoldRemainder.error()));
        auto remainder = std::move(*unsoldRemainder);
        auto updateSellTotalResult630 = update_sell_total_();
        if (!updateSellTotalResult630)
            return std::unexpected(std::move(updateSellTotalResult630.error()));
        return remainder;
    } else {
        return items;
    }
}

std::expected<void, StarException> MerchantPane::swap_slot_() {
    std::shared_ptr<Item> source = player_->inventory()->swap_slot_item();
    auto inv = player_->inventory();
    if (context().shift_held()) {
        {
            auto selectedItemResult631 = itemGrid_->selected_item();
            if (!selectedItemResult631)
                return std::unexpected(std::move(selectedItemResult631.error()));
            if (std::move(*selectedItemResult631)) {
                auto withdrawnItem = itemBag_->take_items(itemGrid_->selected_index());
                if (!withdrawnItem)
                    return std::unexpected(std::move(withdrawnItem.error()));
                auto inventoryRemainder = inv->add_items(std::move(*withdrawnItem));
                if (!inventoryRemainder)
                    return std::unexpected(std::move(inventoryRemainder.error()));
                auto remainder = std::move(*inventoryRemainder);
                if (remainder && !remainder->empty()) {
                    auto restoredRemainder =
                        itemBag_->set_item(itemGrid_->selected_index(), remainder);
                    if (!restoredRemainder)
                        return std::unexpected(std::move(restoredRemainder.error()));
                }
            }
        }
    } else {
        if (auto heldItem = player_->inventory()->swap_slot_item()) {
            auto swapItemsResult635 = itemBag_->swap_items(itemGrid_->selected_index(), heldItem);
            if (!swapItemsResult635)
                return std::unexpected(std::move(swapItemsResult635.error()));
            auto assignedSwapItem = inv->set_swap_slot_item(std::move(*swapItemsResult635));
            if (!assignedSwapItem)
                return std::unexpected(std::move(assignedSwapItem.error()));

        } else {
            auto withdrawnItem = itemBag_->take_items(itemGrid_->selected_index());
            if (!withdrawnItem)
                return std::unexpected(std::move(withdrawnItem.error()));
            auto assignedSwapItem = inv->set_swap_slot_item(std::move(*withdrawnItem));
            if (!assignedSwapItem)
                return std::unexpected(std::move(assignedSwapItem.error()));
        }
    }
    return {};
}

std::expected<void, StarException> MerchantPane::build_item_list_() {
    auto clearResult639 = itemGuiList_->clear();
    if (!clearResult639)
        return std::unexpected(std::move(clearResult639.error()));
    auto getArrayResult640 = settings_.get<JsonArray>("items");
    if (!getArrayResult640)
        return std::unexpected(std::move(getArrayResult640.error()));
    itemList_ = std::move(*getArrayResult640);

    auto binding = context().content().pin();
    auto itemDatabaseResult641 = binding.snapshot().get<ItemDatabase>();
    if (!itemDatabaseResult641)
        return std::unexpected(std::move(itemDatabaseResult641.error()));
    auto itemDatabase = std::move(*itemDatabaseResult641);
    JsonArray availableItems;
    for (auto const& itemConfig : itemList_) {
        auto available = [&]() -> std::expected<bool, StarException> {
            {
                auto getResult642 = itemConfig.get("item");
                if (!getResult642)
                    return std::unexpected(std::move(getResult642.error()));
                auto createResult643 = ItemDescriptor::create(std::move(*getResult642));
                if (!createResult643)
                    return std::unexpected(std::move(createResult643.error()));
                if (!itemDatabase->has_item(std::move(*createResult643).name()))
                    return false;
            }

            {
                auto optStringResult644 = itemConfig.opt<String>("prerequisiteQuest");
                if (!optStringResult644)
                    return std::unexpected(std::move(optStringResult644.error()));
                if (auto prerequisite = std::move(*optStringResult644)) {
                    if (!player_->quest_manager()->has_completed(*prerequisite))
                        return false;
                }
            }

            {
                auto optArrayResult645 = itemConfig.opt<JsonArray>("exclusiveQuests");
                if (!optArrayResult645)
                    return std::unexpected(std::move(optArrayResult645.error()));
                if (auto quests = std::move(*optArrayResult645)) {
                    for (auto const& quest : *quests) {
                        {
                            auto toStringResult646 = quest.as<String>();
                            if (!toStringResult646)
                                return std::unexpected(std::move(toStringResult646.error()));
                            if (player_->quest_manager()->has_quest(*toStringResult646))
                                return false;
                        }
                    }
                }
            }

            {
                auto optUIntResult647 = itemConfig.opt<std::uint64_t>("prerequisiteShipLevel");
                if (!optUIntResult647)
                    return std::unexpected(std::move(optUIntResult647.error()));
                if (auto prerequisite = std::move(*optUIntResult647)) {
                    if (player_->ship_upgrades().shipLevel < *prerequisite)
                        return false;
                }
            }

            {
                auto optUIntResult648 = itemConfig.opt<std::uint64_t>("maxShipLevel");
                if (!optUIntResult648)
                    return std::unexpected(std::move(optUIntResult648.error()));
                if (auto maxLevel = std::move(*optUIntResult648)) {
                    if (player_->ship_upgrades().shipLevel > *maxLevel)
                        return false;
                }
            }

            return true;
        }();
        if (!available)
            return std::unexpected(std::move(available.error()));
        if (*available)
            availableItems.push_back(itemConfig);
    }
    itemList_ = std::move(availableItems);

    std::vector<std::shared_ptr<Widget>> rows;
    rows.reserve(itemList_.size());
    ListWidget::RowDefaults defaults;
    for (auto const& itemConfig : itemList_) {
        auto widget = itemGuiList_->construct_widget(defaults);
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        if (auto setup = setup_widget_(*widget, itemConfig, *itemDatabase); !setup)
            return setup;
        rows.push_back(std::move(*widget));
    }
    return itemGuiList_->add_items(rows);
}

std::expected<void, StarException>
MerchantPane::setup_widget_(std::shared_ptr<Widget> const& widget, Json const& itemConfig,
                            ItemDatabase const& database) {
    auto getResult653 = itemConfig.get("item");
    if (!getResult653)
        return std::unexpected(std::move(getResult653.error()));
    auto createResult654 = ItemDescriptor::create(std::move(*getResult653));
    if (!createResult654)
        return std::unexpected(std::move(createResult654.error()));
    auto listedItem = database.item_shared(std::move(*createResult654));
    if (!listedItem)
        return std::unexpected(std::move(listedItem.error()));
    std::shared_ptr<Item> item = std::move(*listedItem);

    String name = item->friendly_name();
    if (item->count() > 1)
        name = Star::format("{} (x{})", name, item->count());

    auto fetchChildResult656 = widget->fetch_child<LabelWidget>("itemName");
    if (!fetchChildResult656)
        return std::unexpected(std::move(fetchChildResult656.error()));
    auto itemName = std::move(*fetchChildResult656);
    auto setTextResult657 = itemName->set_text(name);
    if (!setTextResult657)
        return std::unexpected(std::move(setTextResult657.error()));

    auto bundlePrice = itemConfig.get<std::int64_t>("price", item->price());
    if (!bundlePrice)
        return std::unexpected(std::move(bundlePrice.error()));
    std::uint64_t price = 0;
    if (*bundlePrice > 0) {
        if (buyFactor_ == 1.0f) {
            price = static_cast<std::uint64_t>(*bundlePrice);
        } else {
            auto scaledPrice = std::ceil(*bundlePrice * buyFactor_);
            if (is_finite(scaledPrice) && scaledPrice > 0.0f && scaledPrice < 0x1p63f)
                price = static_cast<std::uint64_t>(scaledPrice);
        }
    }
    auto setLabelResult659 = widget->set_label("priceLabel", Star::to_string(price));
    if (!setLabelResult659)
        return std::unexpected(std::move(setLabelResult659.error()));
    widget->set_data(price);

    bool unavailable =
        price == 0 || price > player_->currency("money") || item->empty() || item->max_stack() == 0;
    auto fetchChildResult660 = widget->fetch_child<ImageWidget>("unavailableoverlay");
    if (!fetchChildResult660)
        return std::unexpected(std::move(fetchChildResult660.error()));
    auto unavailableoverlay = std::move(*fetchChildResult660);
    if (unavailable) {
        itemName->set_color(Color::PALETTE_GRAY);
        auto showResult661 = unavailableoverlay->show();
        if (!showResult661)
            return std::unexpected(std::move(showResult661.error()));
    } else {
        itemName->set_color(Color::PALETTE_WHITE);
        auto hideResult662 = unavailableoverlay->hide();
        if (!hideResult662)
            return std::unexpected(std::move(hideResult662.error()));
    }

    auto fetchChildResult663 = widget->fetch_child<ItemSlotWidget>("itemIcon");
    if (!fetchChildResult663)
        return std::unexpected(std::move(fetchChildResult663.error()));
    std::move(*fetchChildResult663)->set_item(item);
    auto showResult664 = widget->show();
    if (!showResult664)
        return std::unexpected(std::move(showResult664.error()));

    return {};
}

std::expected<void, StarException> MerchantPane::update_selection_() {
    if (selectedIndex_ != itemGuiList_->selected_item()) {
        selectedIndex_ = itemGuiList_->selected_item();

        if (selectedIndex_ != npos) {
            auto itemConfig = itemList_.get(selectedIndex_);
            auto binding = context().content().pin();
            auto itemDatabaseResult665 = binding.snapshot().get<ItemDatabase>();
            if (!itemDatabaseResult665)
                return std::unexpected(std::move(itemDatabaseResult665.error()));
            auto getResult666 = itemConfig.get("item");
            if (!getResult666)
                return std::unexpected(std::move(getResult666.error()));
            auto createResult667 = ItemDescriptor::create(std::move(*getResult666));
            if (!createResult667)
                return std::unexpected(std::move(createResult667.error()));
            auto selectedItemResult =
                std::move(*itemDatabaseResult665)->item_shared(std::move(*createResult667));
            if (!selectedItemResult)
                return std::unexpected(std::move(selectedItemResult.error()));
            selectedItem_ = std::move(*selectedItemResult);
            auto findChildResult669 = find_child<ButtonWidget>("spinCount.up");
            if (!findChildResult669)
                return std::unexpected(std::move(findChildResult669.error()));
            std::move(*findChildResult669)->enable();
            auto findChildResult670 = find_child<ButtonWidget>("spinCount.down");
            if (!findChildResult670)
                return std::unexpected(std::move(findChildResult670.error()));
            std::move(*findChildResult670)->enable();
            countTextBox_->set_color(Color::PALETTE_WHITE);
            buyCount_ = std::min(maxBuyCount_, 1);
        } else {
            auto findChildResult671 = find_child<ButtonWidget>("spinCount.up");
            if (!findChildResult671)
                return std::unexpected(std::move(findChildResult671.error()));
            std::move(*findChildResult671)->disable();
            auto findChildResult672 = find_child<ButtonWidget>("spinCount.down");
            if (!findChildResult672)
                return std::unexpected(std::move(findChildResult672.error()));
            std::move(*findChildResult672)->disable();
            countTextBox_->set_color(Color::PALETTE_GRAY);
            selectedItem_.reset();
            buyCount_ = 0;
        }

        return count_changed_();
    }
    return {};
}

std::expected<void, StarException> MerchantPane::update_buy_total_() {
    buyTotal_ = 0;
    if (auto selected = itemGuiList_->selected_widget()) {
        auto bundlePrice = selected->data().as<std::uint64_t>();
        if (!bundlePrice)
            return std::unexpected(std::move(bundlePrice.error()));
        buyTotal_ = purchase_total(*bundlePrice, buyCount_);
    }

    auto label = buyTotalLabel_->set_text(Star::to_string(buyTotal_));
    if (!label)
        return std::unexpected(std::move(label.error()));

    bool unaffordable = buyTotal_ > player_->currency("money");
    buyTotalLabel_->set_color(unaffordable ? Color::PALETTE_RED : Color::PALETTE_WHITE);
    buyButton_->set_enabled(buyTotal_ != 0 && !unaffordable && selectedItem_ &&
                            selectedItem_->max_stack() != 0 &&
                            purchase_total(selectedItem_->count(), buyCount_) != 0);
    return {};
}

std::expected<void, StarException> MerchantPane::buy_() {
    if (!selectedItem_ || selectedIndex_ != itemGuiList_->selected_item() || buyTotal_ == 0 ||
        selectedItem_->max_stack() == 0)
        return {};
    auto totalItems = purchase_total(selectedItem_->count(), buyCount_);
    if (totalItems == 0 || !player_->inventory()->consume_currency("money", buyTotal_))
        return {};

    auto remainingItems = totalItems;
    while (remainingItems != 0) {
        auto stack = selectedItem_->clone();
        if (!stack)
            return std::unexpected(std::move(stack.error()));
        if (!*stack)
            return std::unexpected(ItemException("Could not clone merchant purchase item"));
        auto overflow = (*stack)->set_count(remainingItems);
        if (overflow == remainingItems)
            return std::unexpected(ItemException("Merchant purchase item has no stack capacity"));
        if (auto given = player_->give_item(*stack); !given)
            return std::unexpected(std::move(given.error()));
        remainingItems = overflow;
    }

    if (sourceEntityId_ != NULL_ENTITY_ID) {
        auto descriptor = selectedItem_->descriptor().with_count(totalItems);
        auto summary = JsonObject{{"item", descriptor.to_json()}, {"total", buyTotal_}};
        auto sent =
            worldClient_->send_entity_message(sourceEntityId_, "onBuy", {std::move(summary)});
        if (!sent)
            return std::unexpected(std::move(sent.error()));
    }

    auto& guiContext = context();
    auto assets = guiContext.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto sound = (*assets)->json("/merchant.config:buySound").and_then(&Json::as<String>);
    if (!sound)
        return std::unexpected(std::move(sound.error()));
    if (auto played = guiContext.play_audio(std::move(*sound)); !played)
        return std::unexpected(std::move(played.error()));

    if (auto rebuilt = build_item_list_(); !rebuilt)
        return std::unexpected(std::move(rebuilt.error()));
    return update_selection_();
}

std::expected<void, StarException> MerchantPane::update_sell_total_() {
    sellTotal_ = 0;
    for (auto item : itemBag_->items()) {
        if (item)
            sellTotal_ += std::round(item->price() * sellFactor_);
    }
    auto setTextResult686 = sellTotalLabel_->set_text(Star::to_string(sellTotal_));
    if (!setTextResult686)
        return std::unexpected(std::move(setTextResult686.error()));
    if (sellTotal_ > 0)
        sellButton_->enable();
    else
        sellButton_->disable();
    return {};
}

std::expected<void, StarException> MerchantPane::sell_() {
    if (sellTotal_ > 0) {
        auto toJsonResult687 = itemBag_->to_json();
        if (!toJsonResult687)
            return std::unexpected(std::move(toJsonResult687.error()));
        auto sellSummary =
            JsonObject{{"items", std::move(*toJsonResult687)}, {"total", sellTotal_}};
        auto sendEntityMessageResult688 =
            worldClient_->send_entity_message(sourceEntityId_, "onSell", {sellSummary});
        if (!sendEntityMessageResult688)
            return std::unexpected(std::move(sendEntityMessageResult688.error()));

        auto creditedSale = player_->inventory()->add_currency("money", sellTotal_);
        if (!creditedSale)
            return std::unexpected(std::move(creditedSale.error()));
        itemBag_->clear_items();
        auto updateSellTotalResult690 = update_sell_total_();
        if (!updateSellTotalResult690)
            return std::unexpected(std::move(updateSellTotalResult690.error()));

        auto& guiContext = context();
        auto assetsResult691 = context().root().assets();
        if (!assetsResult691)
            return std::unexpected(std::move(assetsResult691.error()));
        auto jsonResult692 = std::move(*assetsResult691)->json("/merchant.config:sellSound");
        if (!jsonResult692)
            return std::unexpected(std::move(jsonResult692.error()));
        auto toStringResult693 = std::move(*jsonResult692).as<String>();
        if (!toStringResult693)
            return std::unexpected(std::move(toStringResult693.error()));
        auto playAudioResult694 = guiContext.play_audio(std::move(*toStringResult693));
        if (!playAudioResult694)
            return std::unexpected(std::move(playAudioResult694.error()));
    }
    return {};
}

std::expected<int, StarException> MerchantPane::max_buy_count_() {
    auto selected = itemGuiList_->selected_widget();
    if (!selected)
        return 0;
    auto bundlePrice = selected->data().as<std::uint64_t>();
    if (!bundlePrice)
        return std::unexpected(std::move(bundlePrice.error()));
    if (*bundlePrice == 0)
        return maxBuyCount_;
    return static_cast<int>(
        std::min<std::uint64_t>(maxBuyCount_, player_->currency("money") / *bundlePrice));
}

std::expected<void, StarException> MerchantPane::count_changed_() {
    auto text = countTextBox_->set_text(Star::format("x{}", buyCount_), false);
    if (!text)
        return std::unexpected(std::move(text.error()));
    return update_buy_total_();
}

std::expected<void, StarException> MerchantPane::count_text_changed_() {
    if (selectedIndex_ == npos || maxBuyCount_ == 0) {
        buyCount_ = 0;
        return count_changed_();
    }
    auto count = countTextBox_->get_text().replace("x", "");
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (count->empty())
        return {};
    auto parsed = lexical_cast<int>(*count);
    if (!parsed && !parsed.error().is<BadLexicalCast>())
        return std::unexpected(std::move(parsed.error()));
    auto maximum = max_buy_count_();
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    buyCount_ = std::clamp(parsed.value_or(1), 1, std::max(*maximum, 1));
    return count_changed_();
}

}  // namespace Star
