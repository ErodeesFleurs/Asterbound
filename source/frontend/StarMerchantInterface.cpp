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
    if (auto base = pane->initialize_pane(); !base)
        return std::unexpected(std::move(base.error()));
    if (auto initialized =
            pane->initialize_(std::move(worldClient), std::move(player), settings, sourceEntityId);
        !initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException>
MerchantPane::initialize_(std::shared_ptr<WorldClient> worldClient, std::shared_ptr<Player> player,
                          Json const& settings, EntityId sourceEntityId) {
    worldClient_ = std::move(worldClient);
    player_ = std::move(player);
    sourceEntityId_ = sourceEntityId;

    auto assetsResult = context().root().assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);
    auto configPath = settings.get("config", "/interface/windowconfig/merchant.config");
    if (!configPath)
        return std::unexpected(std::move(configPath.error()));
    auto baseConfig = std::move(*configPath);
    auto merchantConfig = assets->fetch_json(baseConfig);
    if (!merchantConfig)
        return std::unexpected(std::move(merchantConfig.error()));
    settings_ = json_merge(*merchantConfig, settings);

    auto refreshDuration = assets->json_as<float>("/merchant.config:autoRefreshRate");
    if (!refreshDuration)
        return std::unexpected(std::move(refreshDuration.error()));
    refreshTimer_ = GameTimer(*refreshDuration);

    auto defaultBuyFactor = assets->json_as<float>("/merchant.config:defaultBuyFactor");
    if (!defaultBuyFactor)
        return std::unexpected(std::move(defaultBuyFactor.error()));
    auto buyFactor = settings_.get<float>("buyFactor", *defaultBuyFactor);
    if (!buyFactor)
        return std::unexpected(std::move(buyFactor.error()));
    buyFactor_ = *buyFactor;
    auto defaultSellFactor = assets->json_as<float>("/merchant.config:defaultSellFactor");
    if (!defaultSellFactor)
        return std::unexpected(std::move(defaultSellFactor.error()));
    auto sellFactor = settings_.get<float>("sellFactor", *defaultSellFactor);
    if (!sellFactor)
        return std::unexpected(std::move(sellFactor.error()));
    sellFactor_ = *sellFactor;

    auto sellSize = settings_.get<std::uint64_t>("sellContainerSize");
    if (!sellSize)
        return std::unexpected(std::move(sellSize.error()));
    itemBag_ = std::make_shared<ItemBag>(context().root(), *sellSize);

    auto craftingDefaults = assets->json("/interface/windowconfig/crafting.config:default");
    if (!craftingDefaults)
        return std::unexpected(std::move(craftingDefaults.error()));
    auto defaultMaxBuyCount = std::move(*craftingDefaults).get<std::int64_t>("maxSpinCount", 1000);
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
        return sell_();
    });

    reader.register_callback("close", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });

    reader.register_callback("itemGrid", [this](Widget&) -> std::expected<void, StarException> {
        if (auto swapped = swap_slot_(); !swapped)
            return swapped;
        return update_sell_total_();
    });

    auto layoutResult = settings_.get("paneLayout");
    if (!layoutResult)
        return std::unexpected(std::move(layoutResult.error()));
    Json paneLayout = std::move(*layoutResult);
    auto layoutOverride = settings_.get("paneLayoutOverride", {});
    if (!layoutOverride)
        return std::unexpected(std::move(layoutOverride.error()));
    paneLayout = json_merge(paneLayout, *layoutOverride);
    if (auto built = reader.construct(paneLayout, *this); !built)
        return built;

    auto tabs = find_child<TabSetWidget>("buySellTabs");
    if (!tabs)
        return std::unexpected(std::move(tabs.error()));
    if (!*tabs)
        return std::unexpected(GuiException("Merchant requires a buySellTabs tab set"));
    tabSet_ = std::move(*tabs);
    tabSet_->set_callback([owner = std::weak_ptr(as<MerchantPane>(shared_from_this()))](
                              Widget&) -> std::expected<void, StarException> {
        auto pane = owner.lock();
        if (!pane)
            return std::unexpected(GuiException("Merchant tab owner no longer exists"));
        auto body = pane->tabSet_->selected_tab() == 0 ? pane->settings_.get<String>("buyBody")
                                                       : pane->settings_.get<String>("sellBody");
        if (!body)
            return std::unexpected(pane_local_input_error(std::move(body.error())));
        auto background = pane->get_bg();
        background.body = std::move(*body);
        return pane->set_bg(background).transform_error(pane_local_input_error);
    });
    auto itemListResult = find_child<ListWidget>("itemList");
    if (!itemListResult)
        return std::unexpected(std::move(itemListResult.error()));
    itemGuiList_ = std::move(*itemListResult);
    auto countBox = find_child<TextBoxWidget>("tbCount");
    if (!countBox)
        return std::unexpected(std::move(countBox.error()));
    countTextBox_ = std::move(*countBox);
    auto buyTotal = find_child<LabelWidget>("lblBuyTotal");
    if (!buyTotal)
        return std::unexpected(std::move(buyTotal.error()));
    buyTotalLabel_ = std::move(*buyTotal);
    auto buyButton = find_child<ButtonWidget>("btnBuy");
    if (!buyButton)
        return std::unexpected(std::move(buyButton.error()));
    buyButton_ = std::move(*buyButton);
    auto sellTotal = find_child<LabelWidget>("lblSellTotal");
    if (!sellTotal)
        return std::unexpected(std::move(sellTotal.error()));
    sellTotalLabel_ = std::move(*sellTotal);
    auto sellButton = find_child<ButtonWidget>("btnSell");
    if (!sellButton)
        return std::unexpected(std::move(sellButton.error()));
    sellButton_ = std::move(*sellButton);

    auto itemGridResult = find_child<ItemGridWidget>("itemGrid");
    if (!itemGridResult)
        return std::unexpected(std::move(itemGridResult.error()));
    itemGrid_ = std::move(*itemGridResult);
    if (!itemGuiList_ || !countTextBox_ || !buyTotalLabel_ || !buyButton_ || !sellTotalLabel_ ||
        !sellButton_ || !itemGrid_)
        return std::unexpected(
            GuiException("Merchant layout is missing required trading controls"));
    buyButton_->disable();
    if (auto updated = itemGrid_->set_item_bag(itemBag_); !updated)
        return updated;

    if (auto built = build_item_list_(); !built)
        return built;

    if (auto updated = update_selection_(); !updated)
        return updated;

    return update_sell_total_();
}

std::expected<void, StarException> MerchantPane::displayed() {
    return Pane::displayed();
}

std::expected<void, StarException> MerchantPane::dismissed() {
    if (auto hidden = Pane::dismissed(); !hidden)
        return hidden;

    for (auto const& unsold : itemBag_->take_all()) {
        if (auto assigned = player_->give_item(unsold); !assigned)
            return assigned;
    }

    if (sourceEntityId_ != NULL_ENTITY_ID) {
        auto sent = worldClient_->send_entity_message(sourceEntityId_, "onMerchantClosed");
        if (!sent)
            return std::unexpected(std::move(sent.error()));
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
                auto database = binding.snapshot().get<ItemDatabase>();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto itemData = itemConfig.get("item");
                if (!itemData)
                    return std::unexpected(std::move(itemData.error()));
                auto descriptor = ItemDescriptor::create(*itemData);
                if (!descriptor)
                    return std::unexpected(std::move(descriptor.error()));
                auto listedItem = (*database)->item_shared(std::move(*descriptor));
                if (!listedItem)
                    return std::unexpected(std::move(listedItem.error()));
                std::shared_ptr<Item> item = std::move(*listedItem);
                return item_tooltip_builder::build_item_tooltip(context(), item, player_);
            }
        }
    } else {
        {
            auto hoveredItem = itemGrid_->item_at(screenPosition);
            if (!hoveredItem)
                return std::unexpected(std::move(hoveredItem.error()));
            if (auto item = std::move(*hoveredItem)) {
                return item_tooltip_builder::build_item_tooltip(context(), item, player_);
            }
        }
    }
    return {};
}

std::expected<void, StarException> MerchantPane::update(float dt) {
    if (auto updated = Pane::update(dt); !updated)
        return updated;

    {
        bool outOfReach = static_cast<bool>(sourceEntityId_ != NULL_ENTITY_ID);
        if (outOfReach) {
            auto reachable = worldClient_->player_can_reach_entity(sourceEntityId_);
            if (!reachable)
                return std::unexpected(std::move(reachable.error()));
            outOfReach = static_cast<bool>(!*reachable);
        }
        if (outOfReach)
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
            return updated;
    }

    if (auto updated = update_selection_(); !updated)
        return updated;

    return itemGrid_->update_all_item_slots();
}

EntityId MerchantPane::source_entity_id() const {
    return sourceEntityId_;
}

std::expected<std::shared_ptr<Item>, StarException>
MerchantPane::add_items(std::shared_ptr<Item> const& items) {
    if (tabSet_->selected_tab() == 1) {
        auto unsoldRemainder = itemBag_->add_items(items);
        if (!unsoldRemainder)
            return unsoldRemainder;
        auto remainder = std::move(*unsoldRemainder);
        if (auto updated = update_sell_total_(); !updated)
            return std::unexpected(std::move(updated.error()));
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
            auto selection = itemGrid_->selected_item();
            if (!selection)
                return std::unexpected(std::move(selection.error()));
            if (std::move(*selection)) {
                auto withdrawnItem = itemBag_->take_items(itemGrid_->selected_index());
                if (!withdrawnItem)
                    return std::unexpected(std::move(withdrawnItem.error()));
                auto inventoryRemainder = inv->add_items(std::move(*withdrawnItem));
                if (!inventoryRemainder)
                    return std::unexpected(std::move(inventoryRemainder.error()));
                auto remainder = std::move(*inventoryRemainder);
                if (remainder && !remainder->empty()) {
                    if (auto restoredRemainder =
                            itemBag_->set_item(itemGrid_->selected_index(), remainder);
                        !restoredRemainder)
                        return restoredRemainder;
                }
            }
        }
    } else {
        if (auto heldItem = player_->inventory()->swap_slot_item()) {
            auto swapped = itemBag_->swap_items(itemGrid_->selected_index(), heldItem);
            if (!swapped)
                return std::unexpected(std::move(swapped.error()));
            if (auto assignedSwapItem = inv->set_swap_slot_item(*swapped); !assignedSwapItem)
                return assignedSwapItem;

        } else {
            auto withdrawnItem = itemBag_->take_items(itemGrid_->selected_index());
            if (!withdrawnItem)
                return std::unexpected(std::move(withdrawnItem.error()));
            if (auto assignedSwapItem = inv->set_swap_slot_item(*withdrawnItem); !assignedSwapItem)
                return assignedSwapItem;
        }
    }
    return {};
}

std::expected<void, StarException> MerchantPane::build_item_list_() {
    if (auto cleared = itemGuiList_->clear(); !cleared)
        return cleared;
    auto itemsResult = settings_.get<JsonArray>("items");
    if (!itemsResult)
        return std::unexpected(std::move(itemsResult.error()));
    itemList_ = std::move(*itemsResult);

    auto binding = context().content().pin();
    auto database = binding.snapshot().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto itemDatabase = std::move(*database);
    JsonArray availableItems;
    for (auto const& itemConfig : itemList_) {
        auto available = [&]() -> std::expected<bool, StarException> {
            {
                auto itemData = itemConfig.get("item");
                if (!itemData)
                    return std::unexpected(std::move(itemData.error()));
                auto descriptor = ItemDescriptor::create(*itemData);
                if (!descriptor)
                    return std::unexpected(std::move(descriptor.error()));
                if (!itemDatabase->has_item(std::move(*descriptor).name()))
                    return false;
            }

            {
                auto requiredQuest = itemConfig.opt<String>("prerequisiteQuest");
                if (!requiredQuest)
                    return std::unexpected(std::move(requiredQuest.error()));
                if (auto prerequisite = std::move(*requiredQuest)) {
                    if (!player_->quest_manager()->has_completed(*prerequisite))
                        return false;
                }
            }

            {
                auto excludedQuests = itemConfig.opt<JsonArray>("exclusiveQuests");
                if (!excludedQuests)
                    return std::unexpected(std::move(excludedQuests.error()));
                if (auto quests = std::move(*excludedQuests)) {
                    for (auto const& quest : *quests) {
                        {
                            auto questName = quest.as<String>();
                            if (!questName)
                                return std::unexpected(std::move(questName.error()));
                            if (player_->quest_manager()->has_quest(*questName))
                                return false;
                        }
                    }
                }
            }

            {
                auto requiredLevel = itemConfig.opt<std::uint64_t>("prerequisiteShipLevel");
                if (!requiredLevel)
                    return std::unexpected(std::move(requiredLevel.error()));
                if (auto prerequisite = *requiredLevel) {
                    if (player_->ship_upgrades().shipLevel < *prerequisite)
                        return false;
                }
            }

            {
                auto maximumLevel = itemConfig.opt<std::uint64_t>("maxShipLevel");
                if (!maximumLevel)
                    return std::unexpected(std::move(maximumLevel.error()));
                if (auto maxLevel = *maximumLevel) {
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
    auto itemData = itemConfig.get("item");
    if (!itemData)
        return std::unexpected(std::move(itemData.error()));
    auto descriptor = ItemDescriptor::create(*itemData);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    auto listedItem = database.item_shared(std::move(*descriptor));
    if (!listedItem)
        return std::unexpected(std::move(listedItem.error()));
    std::shared_ptr<Item> item = std::move(*listedItem);

    String name = item->friendly_name();
    if (item->count() > 1)
        name = Star::format("{} (x{})", name, item->count());

    auto nameLabel = widget->require_child<LabelWidget>("itemName");
    if (!nameLabel)
        return std::unexpected(std::move(nameLabel.error()));
    auto itemName = std::move(*nameLabel);
    if (auto updated = itemName->set_text(name); !updated)
        return updated;

    auto bundlePrice = itemConfig.get<std::int64_t>("price", item->price());
    if (!bundlePrice)
        return std::unexpected(std::move(bundlePrice.error()));
    std::uint64_t price = 0;
    if (*bundlePrice > 0) {
        if (buyFactor_ == 1.0f) {
            price = static_cast<std::uint64_t>(*bundlePrice);
        } else {
            auto scaledPrice = std::ceil(static_cast<float>(*bundlePrice) * buyFactor_);
            if (is_finite(scaledPrice) && scaledPrice > 0.0f && scaledPrice < 0x1p63f)
                price = static_cast<std::uint64_t>(scaledPrice);
        }
    }
    if (auto updated = widget->set_label("priceLabel", Star::to_string(price)); !updated)
        return std::unexpected(std::move(updated.error()));
    widget->set_data(price);

    bool unavailable =
        price == 0 || price > player_->currency("money") || item->empty() || item->max_stack() == 0;
    auto unavailableOverlay = widget->require_child<ImageWidget>("unavailableoverlay");
    if (!unavailableOverlay)
        return std::unexpected(std::move(unavailableOverlay.error()));
    auto unavailableoverlay = std::move(*unavailableOverlay);
    if (unavailable) {
        itemName->set_color(Color::PALETTE_GRAY);
        if (auto shown = unavailableoverlay->show(); !shown)
            return shown;
    } else {
        itemName->set_color(Color::PALETTE_WHITE);
        if (auto hidden = unavailableoverlay->hide(); !hidden)
            return hidden;
    }

    auto iconSlot = widget->require_child<ItemSlotWidget>("itemIcon");
    if (!iconSlot)
        return std::unexpected(std::move(iconSlot.error()));
    (*iconSlot)->set_item(item);
    return widget->show();
}

std::expected<void, StarException> MerchantPane::update_selection_() {
    if (selectedIndex_ != itemGuiList_->selected_item()) {
        selectedIndex_ = itemGuiList_->selected_item();

        if (selectedIndex_ != npos) {
            auto itemConfig = itemList_.get(selectedIndex_);
            auto binding = context().content().pin();
            auto database = binding.snapshot().get<ItemDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto itemData = itemConfig.get("item");
            if (!itemData)
                return std::unexpected(std::move(itemData.error()));
            auto descriptor = ItemDescriptor::create(*itemData);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            auto selectedItemResult = (*database)->item_shared(std::move(*descriptor));
            if (!selectedItemResult)
                return std::unexpected(std::move(selectedItemResult.error()));
            selectedItem_ = std::move(*selectedItemResult);
            countTextBox_->set_color(Color::PALETTE_WHITE);
            buyCount_ = std::min(maxBuyCount_, 1);
        } else {
            countTextBox_->set_color(Color::PALETTE_GRAY);
            selectedItem_.reset();
            buyCount_ = 0;
        }
        static std::array<String, 2> const spinNames{"spinCount.up", "spinCount.down"};
        for (auto const& name : spinNames) {
            auto button = find_child<ButtonWidget>(name);
            if (!button)
                return std::unexpected(std::move(button.error()));
            if (*button)
                (*button)->set_enabled(selectedIndex_ != npos);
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

    if (auto label = buyTotalLabel_->set_text(Star::to_string(buyTotal_)); !label)
        return label;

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
            return given;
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
    auto sound = (*assets)->json_as<String>("/merchant.config:buySound");
    if (!sound)
        return std::unexpected(std::move(sound.error()));
    if (auto played = guiContext.play_audio(*sound); !played)
        return std::unexpected(std::move(played.error()));

    if (auto rebuilt = build_item_list_(); !rebuilt)
        return rebuilt;
    return update_selection_();
}

std::expected<void, StarException> MerchantPane::update_sell_total_() {
    sellTotal_ = 0;
    for (auto const& item : itemBag_->items()) {
        if (!item)
            continue;
        // Round each stack once. Never authorize a partial or overflowing sale.
        auto price = item->price();
        if (sellFactor_ != 1.0f) {
            float scaled = std::round(static_cast<float>(price) * sellFactor_);
            if (!is_finite(scaled) || scaled < 0 || scaled >= 0x1p31f) {
                sellTotal_ = 0;
                break;
            }
            price = static_cast<std::uint64_t>(scaled);
        }
        if (std::cmp_greater(price, std::numeric_limits<int>::max() - sellTotal_)) {
            sellTotal_ = 0;
            break;
        }
        sellTotal_ += static_cast<int>(price);
    }
    if (auto updated = sellTotalLabel_->set_text(Star::to_string(sellTotal_)); !updated)
        return updated;
    if (sellTotal_ > 0)
        sellButton_->enable();
    else
        sellButton_->disable();
    return {};
}

std::expected<void, StarException> MerchantPane::sell_() {
    if (sellTotal_ > 0) {
        auto bagData = itemBag_->to_json();
        if (!bagData)
            return std::unexpected(std::move(bagData.error()));
        auto sellSummary = JsonObject{{"items", std::move(*bagData)}, {"total", sellTotal_}};
        auto sent = worldClient_->send_entity_message(sourceEntityId_, "onSell", {sellSummary});
        if (!sent)
            return std::unexpected(std::move(sent.error()));

        if (auto creditedSale = player_->inventory()->add_currency("money", sellTotal_);
            !creditedSale)
            return creditedSale;
        itemBag_->clear_items();
        if (auto updated = update_sell_total_(); !updated)
            return updated;

        auto& guiContext = context();
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto sellSound = (*assets)->json_as<String>("/merchant.config:sellSound");
        if (!sellSound)
            return std::unexpected(std::move(sellSound.error()));
        auto played = guiContext.play_audio(*sellSound);
        if (!played)
            return std::unexpected(std::move(played.error()));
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
    if (auto text = countTextBox_->set_text(Star::format("x{}", buyCount_), false); !text)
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
