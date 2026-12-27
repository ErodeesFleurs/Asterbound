import star.json_extra;
import std;
import star.memory;
import star.json;
import star.json_codec;
import star.xx_hash;
import star.id_map;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.image;
import star.math_common;
import star.random;
import star.weighted_pool;
import star.strong_typedef;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.ttl_cache;
import star.perlin;
import star.vector;
import star.random_point;
import star.casting;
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
import star.rpc_promise;
import star.format;
import star.lua;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.a_star;
import star.periodic_function;

import star.item;
import star.asset_source;
import star.assets;
import star.root_base;
import star.root;
import star.content_runtime;
import star.tile_sector_array;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.warping;
import star.wiring;
import star.inspectable_entity;
import star.plant;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.system_world;
import star.damage_manager;
import star.net_packets;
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
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.renderer;
import star.item_descriptor;
import star.item_recipe;

import star.world_geometry;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.collision_generator;
import star.world_tiles;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.particle;
import star.weather_types;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.material_render_profile;
import star.tile_drawer;
import star.tile_painter;
import star.environment_painter;
import star.world_camera;
import star.world_painter;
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

import star.crafting_interface;
import star.widget_parsing;
import star.gui_reader;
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
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.ai_types;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.interaction_types;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.container_entity;
import star.player_blueprints;
import star.button_group;
import star.button_widget;
import star.game_timers;
import star.pane_manager;
import star.portrait_widget;
import star.label_widget;
import star.text_box_widget;
import star.image_widget;
import star.list_widget;
import star.image_stretch_widget;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.configuration;
import star.player_log;

import star.object_item;
import star.item_tooltip;
import star.item_database;
import star.object_database;

import star.player_inventory;

import star.algorithm;
namespace Star {

CraftingPane::CraftingPane(ConstructionKey, GuiContext& guiContext) : Pane(guiContext) {}

std::expected<std::shared_ptr<CraftingPane>, StarException>
CraftingPane::create(GuiContext& guiContext, std::shared_ptr<WorldClient> worldClient,
                     std::shared_ptr<Player> player, Json const& settings,
                     EntityId sourceEntityId) {
    auto pane = std::make_shared<CraftingPane>(ConstructionKey{}, guiContext);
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
CraftingPane::initialize_(std::shared_ptr<WorldClient> worldClient, std::shared_ptr<Player> player,
                          Json const& settings, EntityId sourceEntityId) {
    worldClient_ = std::move(worldClient);
    player_ = std::move(player);
    sourceEntityId_ = sourceEntityId;

    auto assetsResult332 = context().root().assets();
    if (!assetsResult332)
        return std::unexpected(std::move(assetsResult332.error()));
    auto assets = std::move(*assetsResult332);
    // get the config data for this crafting pane, default to "bare hands" crafting
    auto getResult333 = settings.get("config", "/interface/windowconfig/crafting.config");
    if (!getResult333)
        return std::unexpected(std::move(getResult333.error()));
    auto baseConfig = std::move(*getResult333);
    auto jsonResult334 = assets->json("/interface/windowconfig/crafting.config:default");
    if (!jsonResult334)
        return std::unexpected(std::move(jsonResult334.error()));
    auto fetchJsonResult335 = assets->fetch_json(baseConfig);
    if (!fetchJsonResult335)
        return std::unexpected(std::move(fetchJsonResult335.error()));
    settings_ =
        json_merge(std::move(*jsonResult334), json_merge(std::move(*fetchJsonResult335), settings));

    auto getResult336 = settings_.get("filter", JsonArray());
    if (!getResult336)
        return std::unexpected(std::move(getResult336.error()));
    auto jsonToStringListResult337 = getResult336->as<StringList>();
    if (!jsonToStringListResult337)
        return std::unexpected(std::move(jsonToStringListResult337.error()));
    filter_ = StringSet::from(std::move(*jsonToStringListResult337));
    // Decode both lists before display or an upgrade can commit changes to the player.
    auto initial = settings_.opt<StringList>("initialRecipeUnlocks");
    if (!initial)
        return std::unexpected(std::move(initial.error()));
    if (*initial)
        initialRecipeUnlocks_ = std::move(**initial);
    auto upgrade = settings_.opt<StringList>("upgradeRecipeUnlocks");
    if (!upgrade)
        return std::unexpected(std::move(upgrade.error()));
    if (*upgrade)
        upgradeRecipeUnlocks_ = std::move(**upgrade);
    auto maxSpinCount = settings_.get<std::uint64_t>("maxSpinCount", 1000);
    if (!maxSpinCount)
        return std::unexpected(std::move(maxSpinCount.error()));
    maxSpinCount_ = *maxSpinCount;

    GuiReader reader(context());
    reader.register_callback("spinCount.up", [this](Widget&) -> std::expected<void, StarException> {
        auto limit = max_craft_();
        if (!limit)
            return std::unexpected(std::move(limit.error()));
        count_ = count_ < *limit ? count_ + 1 : 1;
        return count_changed_();
    });

    reader.register_callback("spinCount.down",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 if (count_ > 1) {
                                     --count_;
                                 } else {
                                     auto limit = max_craft_();
                                     if (!limit)
                                         return std::unexpected(std::move(limit.error()));
                                     count_ = std::max(*limit, 1);
                                 }
                                 return count_changed_();
                             });

    reader.register_callback("tbSpinCount", [this](Widget&) { return count_text_changed_(); });

    reader.register_callback("close", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });

    reader.register_callback("btnCraft", [this](Widget&) { return toggle_craft_(); });
    reader.register_callback("btnStopCraft", [this](Widget&) { return toggle_craft_(); });

    reader.register_callback("btnFilterHaveMaterials",
                             [this](Widget&) -> std::expected<void, StarException> {
                                 auto configuration = context().root().configuration();
                                 if (!configuration)
                                     return std::unexpected(std::move(configuration.error()));
                                 auto saved = (*configuration)
                                                  ->set_path("crafting.filterHaveMaterials",
                                                             filterHaveMaterials_->is_checked());
                                 if (!saved)
                                     return std::unexpected(std::move(saved.error()));
                                 return refresh_recipes_();
                             });

    auto refresh = [this](Widget&) {
        return refresh_recipes_().transform_error(pane_local_input_error);
    };
    reader.register_callback("filter", refresh);
    reader.register_callback("categories", refresh);
    reader.register_callback("rarities", refresh);
    reader.register_callback("btnUpgrade", [this](Widget&) { return upgrade_table_(); });

    // this is where the GUI gets built and the buttons begin to have existence.
    // all possible callbacks must exist by this point

    auto getResult353 = settings_.get("paneLayout");
    if (!getResult353)
        return std::unexpected(std::move(getResult353.error()));
    Json paneLayout = std::move(*getResult353);
    auto getResult354 = settings_.get("paneLayoutOverride", {});
    if (!getResult354)
        return std::unexpected(std::move(getResult354.error()));
    paneLayout = json_merge(paneLayout, std::move(*getResult354));
    auto constructResult355 = reader.construct(paneLayout, *this);
    if (!constructResult355)
        return std::unexpected(std::move(constructResult355.error()));

    {
        auto fetchChildResult356 = fetch_child<ButtonWidget>("btnUpgrade");
        if (!fetchChildResult356)
            return std::unexpected(std::move(fetchChildResult356.error()));
        if (auto upgradeButton = std::move(*fetchChildResult356)) {
            upgradeButton->disable();
            auto optArrayResult357 = settings_.opt<JsonArray>("upgradeMaterials");
            if (!optArrayResult357)
                return std::unexpected(std::move(optArrayResult357.error()));
            std::optional<JsonArray> recipeData = std::move(*optArrayResult357);

            // create a recipe out of the listed upgrade materials.
            // for ease of creating a tooltip later.
            if (recipeData) {
                upgradeRecipe_.emplace();
                for (auto const& ingredient : *recipeData) {
                    auto ingredientName = ingredient.get<String>("item");
                    if (!ingredientName)
                        return std::unexpected(std::move(ingredientName.error()));
                    auto ingredientCount = ingredient.get<std::uint64_t>("count");
                    if (!ingredientCount)
                        return std::unexpected(std::move(ingredientCount.error()));
                    auto ingredientDescriptor =
                        ItemDescriptor::create(std::move(*ingredientName),
                                               std::move(*ingredientCount), {});
                    if (!ingredientDescriptor)
                        return std::unexpected(std::move(ingredientDescriptor.error()));
                    upgradeRecipe_->inputs.push_back(std::move(*ingredientDescriptor));
                }
                auto setVisibilityResult361 = upgradeButton->set_visibility(true);
                if (!setVisibilityResult361)
                    return std::unexpected(std::move(setVisibilityResult361.error()));
            } else {
                auto setVisibilityResult362 = upgradeButton->set_visibility(false);
                if (!setVisibilityResult362)
                    return std::unexpected(std::move(setVisibilityResult362.error()));
            }
        }
    }

    if (auto description = require_child<Widget>("description"); !description)
        return std::unexpected(std::move(description.error()));
    auto fetchChildResult363 = require_child<ListWidget>("scrollArea.itemList");
    if (!fetchChildResult363)
        return std::unexpected(std::move(fetchChildResult363.error()));
    guiList_ = std::move(*fetchChildResult363);
    auto fetchChildResult364 = fetch_child<TextBoxWidget>("tbSpinCount");
    if (!fetchChildResult364)
        return std::unexpected(std::move(fetchChildResult364.error()));
    textBox_ = std::move(*fetchChildResult364);

    auto fetchChildResult365 = fetch_child<ButtonWidget>("btnFilterHaveMaterials");
    if (!fetchChildResult365)
        return std::unexpected(std::move(fetchChildResult365.error()));
    filterHaveMaterials_ = std::move(*fetchChildResult365);
    if (filterHaveMaterials_) {
        auto configuration = context().root().configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        auto filter = (*configuration)->get_path("crafting.filterHaveMaterials");
        if (!filter)
            return std::unexpected(std::move(filter.error()));
        auto checked = filter->as<bool>();
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        filterHaveMaterials_->set_checked(*checked);
    }

    auto fetchChildResult369 = require_child<ButtonWidget>("btnCraft");
    if (!fetchChildResult369)
        return std::unexpected(std::move(fetchChildResult369.error()));
    std::move(*fetchChildResult369)->disable();
    {
        auto fetchChildResult370 = fetch_child<ButtonWidget>("spinCount.up");
        if (!fetchChildResult370)
            return std::unexpected(std::move(fetchChildResult370.error()));
        if (auto spinCountUp = std::move(*fetchChildResult370))
            spinCountUp->disable();
    }
    {
        auto fetchChildResult371 = fetch_child<ButtonWidget>("spinCount.down");
        if (!fetchChildResult371)
            return std::unexpected(std::move(fetchChildResult371.error()));
        if (auto spinCountDown = std::move(*fetchChildResult371))
            spinCountDown->disable();
    }

    displayedRecipe_ = npos;
    if (auto result = refresh_recipes_(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = count_changed_(); !result)
        return std::unexpected(std::move(result.error()));

    {
        auto titleFromEntity = settings_.get<bool>("titleFromEntity", false);
        if (!titleFromEntity)
            return std::unexpected(std::move(titleFromEntity.error()));
        if (*titleFromEntity && sourceEntityId != NULL_ENTITY_ID) {
            auto entity = worldClient_->entity(sourceEntityId);

            if (auto container = as<ContainerEntity>(entity)) {
                {
                    auto iconItemResult375 = container->icon_item();
                    if (!iconItemResult375)
                        return std::unexpected(std::move(iconItemResult375.error()));
                    if (std::move(*iconItemResult375)) {
                        auto binding = context().content().pin();
                        auto itemDatabaseResult376 = binding.snapshot().get<ItemDatabase>();
                        if (!itemDatabaseResult376)
                            return std::unexpected(std::move(itemDatabaseResult376.error()));
                        auto itemDatabase = std::move(*itemDatabaseResult376);
                        auto iconItemResult377 = container->icon_item();
                        if (!iconItemResult377)
                            return std::unexpected(std::move(iconItemResult377.error()));
                        auto iconItemResult =
                            itemDatabase->item_shared(std::move(*iconItemResult377));
                        if (!iconItemResult)
                            return std::unexpected(std::move(iconItemResult.error()));
                        auto iconItem = std::move(*iconItemResult);
                        auto createResult379 =
                            ItemSlotWidget::create(context(), iconItem,
                                                   "/interface/inventory/portrait.png");
                        if (!createResult379)
                            return std::unexpected(std::move(createResult379.error()));
                        auto icon = std::move(*createResult379);
                        String title = this->title();
                        if (title.empty()) {
                            auto containerDescriptionResult380 = container->container_description();
                            if (!containerDescriptionResult380)
                                return std::unexpected(
                                    std::move(containerDescriptionResult380.error()));
                            title = std::move(*containerDescriptionResult380);
                        }
                        String subTitle = this->sub_title();
                        if (subTitle.empty()) {
                            auto containerSubTitleResult381 = container->container_sub_title();
                            if (!containerSubTitleResult381)
                                return std::unexpected(
                                    std::move(containerSubTitleResult381.error()));
                            subTitle = std::move(*containerSubTitleResult381);
                        }
                        icon->show_rarity(false);
                        auto setTitleResult382 = set_title(icon, title, subTitle);
                        if (!setTitleResult382)
                            return std::unexpected(std::move(setTitleResult382.error()));
                    }
                }
            }
            if (auto portraitEntity = as<PortraitEntity>(entity)) {
                auto portrait = PortraitWidget::create(context(), portraitEntity,
                                                       {.mode = PortraitMode::Bust, .icon = true});
                if (!portrait)
                    return std::unexpected(std::move(portrait.error()));
                String title = this->title();
                if (title.empty()) {
                    auto nameResult385 = portraitEntity->name();
                    if (!nameResult385)
                        return std::unexpected(std::move(nameResult385.error()));
                    title = std::move(*nameResult385);
                }
                String subTitle = this->sub_title();
                auto setTitleResult386 = set_title(std::move(*portrait), title, subTitle);
                if (!setTitleResult386)
                    return std::unexpected(std::move(setTitleResult386.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> CraftingPane::displayed() {
    if (auto result = Pane::displayed(); !result)
        return std::unexpected(std::move(result.error()));

    {
        auto filterWidget = fetch_child<TextBoxWidget>("filter");
        if (!filterWidget)
            return std::unexpected(std::move(filterWidget.error()));
        if (*filterWidget) {
            if (auto result = (*filterWidget)->set_text("", false); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = (*filterWidget)->blur(); !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    if (auto result = refresh_recipes_(); !result)
        return std::unexpected(std::move(result.error()));
    return unlock_configured_recipes_(initialRecipeUnlocks_);
}

std::expected<void, StarException> CraftingPane::dismissed() {
    stop_crafting_();
    if (auto result = Pane::dismissed(); !result)
        return std::unexpected(std::move(result.error()));
    itemCache_.clear();
    return {};
}

std::expected<std::shared_ptr<Pane>, StarException>
CraftingPane::create_tooltip(Vec2I const& screenPosition) {
    for (std::size_t i = 0; i < guiList_->num_children(); ++i) {
        auto entry = guiList_->item_at(i);
        if (entry->get_child_at(screenPosition)) {
            auto recipe = recipeWidgets_.get_left(entry);
            if (!recipe)
                return std::unexpected(std::move(recipe.error()));
            return setup_tooltip_(recipe->get());
        }
    }

    if (auto child = get_child_at(screenPosition);
        child && child->name() == "btnUpgrade" && upgradeRecipe_)
        return setup_tooltip_(*upgradeRecipe_);

    return {};
}

EntityId CraftingPane::source_entity_id() const {
    return sourceEntityId_;
}

std::expected<void, StarException>
CraftingPane::unlock_configured_recipes_(StringList const& itemNames) {
    for (String const& itemName : itemNames) {
        auto descriptor = ItemDescriptor::create(itemName);
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        if (auto result = player_->add_blueprint(std::move(*descriptor)); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException> CraftingPane::upgrade_table_() {
    if (sourceEntityId_ == NULL_ENTITY_ID || !upgradeRecipe_)
        return {};

    if (!player_->is_admin() && !player_->inventory()->consume_recipe_inputs(*upgradeRecipe_, 1))
        return refresh_recipes_();

    auto requestUpgrade = worldClient_->send_entity_message(sourceEntityId_, "requestUpgrade");
    if (!requestUpgrade)
        return std::unexpected(std::move(requestUpgrade.error()));
    if (auto result = unlock_configured_recipes_(upgradeRecipeUnlocks_); !result)
        return std::unexpected(std::move(result.error()));

    dismiss();
    return {};
}

std::expected<void, StarException> CraftingPane::update(float dt) {
    // Shut down if we can't reach the table anymore.
    if (sourceEntityId_ != NULL_ENTITY_ID) {
        auto sourceEntity = as<TileEntity>(worldClient_->entity(sourceEntityId_));
        bool canReach = false;
        if (sourceEntity) {
            auto reachable = worldClient_->player_can_reach_entity(sourceEntityId_);
            if (!reachable)
                return std::unexpected(std::move(reachable.error()));
            canReach = *reachable && sourceEntity->is_interactive();
        }
        if (!canReach) {
            dismiss();
            return {};
        }
    }

    // similarly if the player is dead
    if (player_->is_dead()) {
        dismiss();
        return {};
    }

    auto binding = context().content().pin();
    auto const& content = binding.snapshot();
    bool const reloaded = itemPublication_ != content.publication();
    if (reloaded) {
        if (auto result = refresh_recipes_(); !result)
            return result;
    }
    bool selectionChanged = displayedRecipe_ != guiList_->selected_item();
    if (selectionChanged) {
        stop_crafting_();
        displayedRecipe_ = guiList_->selected_item();
    }
    if (selectionChanged || reloaded) {
        auto recipe = selected_recipe_();
        if (!recipe)
            return std::unexpected(std::move(recipe.error()));
        auto description = fetch_child<Widget>("description");
        if (!description)
            return std::unexpected(std::move(description.error()));
        (*description)->remove_all_children();
        if (*recipe && !(**recipe).get().is_null()) {
            auto database = content.get<ItemDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto item = (*database)->item_shared((**recipe).get().output);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (auto result =
                    item_tooltip_builder::build_item_description(context(), *description, *item);
                !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    // Like other periodic consumers, finish at most one batch per update.
    if (crafting_ && craftTimer_.wrap_tick(dt)) {
        auto crafted = craft_(std::min(count_, batchSize_));
        if (!crafted)
            return std::unexpected(std::move(crafted.error()));
    }

    auto iconWidget = fetch_child<ItemSlotWidget>("currentRecipeIcon");
    if (!iconWidget)
        return std::unexpected(std::move(iconWidget.error()));
    if (auto const& icon = *iconWidget) {
        auto recipe = selected_recipe_();
        if (!recipe)
            return std::unexpected(std::move(recipe.error()));
        if (!*recipe || (**recipe).get().is_null()) {
            icon->set_item({});
        } else {
            icon->set_item(itemCache_.value((**recipe).get().output.singular()));
            icon->set_progress(crafting_ ? 1.0f - craftTimer_.remaining_fraction() : 1.0f);
        }
    }

    --recipeRefreshCooldown_;
    if (selectionChanged || recipeRefreshCooldown_ <= 0) {
        if (auto result = refresh_recipes_(selectionChanged); !result)
            return std::unexpected(std::move(result.error()));
    }

    auto moneyLabel =
        set_label("lblPlayerMoney", Star::to_string(static_cast<int>(player_->currency("money"))));
    if (!moneyLabel)
        return std::unexpected(std::move(moneyLabel.error()));
    return Pane::update(dt);
}

std::expected<CraftingPane::RecipeInventory, StarException>
CraftingPane::capture_recipe_inventory_() const {
    auto const& inventory = player_->inventory();
    auto stock = inventory->available_items();
    if (!stock)
        return std::unexpected(std::move(stock.error()));
    return RecipeInventory{std::move(*stock), inventory->available_currencies(),
                           player_->is_admin()};
}

std::expected<void, StarException>
CraftingPane::update_craft_buttons_(RecipeInventory const& inventory, bool selectedAvailable) {
    auto craftButton = fetch_child<ButtonWidget>("btnCraft");
    if (!craftButton)
        return std::unexpected(std::move(craftButton.error()));
    (*craftButton)->set_enabled(selectedAvailable);

    static std::array<String, 2> const spinNames{"spinCount.up", "spinCount.down"};
    for (auto const& name : spinNames) {
        auto spinButton = fetch_child<ButtonWidget>(name);
        if (!spinButton)
            return std::unexpected(std::move(spinButton.error()));
        if (*spinButton)
            (*spinButton)->set_enabled(selectedAvailable);
    }

    auto stopButton = fetch_child<ButtonWidget>("btnStopCraft");
    if (!stopButton)
        return std::unexpected(std::move(stopButton.error()));
    if (*stopButton) {
        if (auto result = (*stopButton)->set_visibility(crafting_); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = (*craftButton)->set_visibility(!crafting_); !result)
            return std::unexpected(std::move(result.error()));
    }

    auto upgradeButton = fetch_child<ButtonWidget>("btnUpgrade");
    if (!upgradeButton)
        return std::unexpected(std::move(upgradeButton.error()));
    if (*upgradeButton) {
        bool canUpgrade =
            upgradeRecipe_ &&
            (inventory.admin ||
             ItemDatabase::max_affordable_batches(inventory.stock, inventory.balances,
                                                  *upgradeRecipe_) != 0);
        (*upgradeButton)->set_enabled(canUpgrade);
    }
    return {};
}

std::expected<void, StarException> CraftingPane::refresh_recipes_(bool selectionChanged) {
    // Rebuilding and restoring the list can synchronously invoke its callback.
    // A refresh requested by that callback is already represented by this pass.
    if (refreshingRecipes_)
        return {};
    refreshingRecipes_ = true;
    auto resetRefresh = make_scope_exit([this] { refreshingRecipes_ = false; });

    recipeRefreshCooldown_ = 30;

    // Nested callbacks must see the same catalogs as the inventory and every row.
    auto binding = context().content().pin();
    auto const& content = binding.snapshot();
    auto inventory = capture_recipe_inventory_();
    if (!inventory)
        return std::unexpected(std::move(inventory.error()));
    if (selectionChanged) {
        if (auto result = count_text_changed_(std::cref(*inventory)); !result)
            return std::unexpected(std::move(result.error()));
    }

    // Disk loading can replace the player's library. Retain the current one only for this refresh.
    auto blueprints = player_->blueprints();
    auto database = content.get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto listing = determine_recipes_(content, **database, *inventory, *blueprints);
    if (!listing)
        return std::unexpected(std::move(listing.error()));
    if (itemPublication_ != content.publication())
        itemCache_.clear();

    auto previousSelection = guiList_->selected_widget();
    if (auto result = guiList_->clear(); !result)
        return std::unexpected(std::move(result.error()));

    std::vector<std::shared_ptr<Widget>> rows;
    rows.reserve(listing->recipes.size());
    std::size_t restoredSelection = npos;
    ListWidget::RowDefaults rowDefaults;
    bool selectedAvailable = false;
    for (std::size_t row = 0; row < listing->recipes.size(); ++row) {
        auto const& recipe = listing->recipes[row];
        auto widget = recipeWidgets_.value_right(recipe);
        if (!widget) {
            auto added = guiList_->construct_widget(rowDefaults);
            if (!added)
                return std::unexpected(std::move(added.error()));
            widget = std::move(*added);
            if (auto indexed = recipeWidgets_.add(recipe, widget); !indexed)
                return std::unexpected(std::move(indexed.error()));
        }

        bool available =
            listing->allCraftable || inventory->admin ||
            ItemDatabase::can_make_recipe(recipe, inventory->stock, inventory->balances);
        if (auto result = setup_widget_(widget, recipe, **database, *blueprints, available);
            !result)
            return std::unexpected(std::move(result.error()));
        if (widget == previousSelection) {
            restoredSelection = row;
            selectedAvailable = available && !recipe.is_null();
        }
        rows.push_back(std::move(widget));
    }
    if (auto added = guiList_->add_items(rows); !added)
        return added;

    // Restore only after every row exists; setSelected can invoke a callback.
    if (restoredSelection != npos) {
        if (auto result = guiList_->set_selected(restoredSelection); !result)
            return std::unexpected(std::move(result.error()));
    }
    if (guiList_->selected_item() != restoredSelection) {
        auto recipe = selected_recipe_();
        if (!recipe)
            return std::unexpected(std::move(recipe.error()));
        selectedAvailable = *recipe && !(**recipe).get().is_null() &&
                            (listing->allCraftable || inventory->admin ||
                             ItemDatabase::can_make_recipe((**recipe).get(), inventory->stock,
                                                           inventory->balances));
    }
    auto updated = update_craft_buttons_(*inventory, selectedAvailable);
    if (updated)
        itemPublication_ = content.publication();
    return updated;
}

std::expected<void, StarException>
CraftingPane::setup_widget_(std::shared_ptr<Widget> const& widget, ItemRecipe const& recipe,
                            ItemDatabase const& database, PlayerBlueprints const& blueprints,
                            bool available) {
    auto single = recipe.output.singular();
    auto item = itemCache_.value(single);
    if (!item) {
        auto shared = database.item_shared(single);
        if (!shared)
            return std::unexpected(std::move(shared.error()));
        item = std::move(*shared);
        itemCache_[single] = item;
    }

    String name = item->friendly_name();
    if (recipe.output.count() > 1)
        name = Star::format("{} (x{})", name, recipe.output.count());

    auto itemName = widget->require_child<LabelWidget>("itemName");
    if (!itemName)
        return std::unexpected(std::move(itemName.error()));
    auto unavailableOverlay = widget->require_child<ImageWidget>("notcraftableoverlay");
    if (!unavailableOverlay)
        return std::unexpected(std::move(unavailableOverlay.error()));
    if (auto result = (*itemName)->set_text(name); !result)
        return std::unexpected(std::move(result.error()));
    (*itemName)->set_color(available ? Color::PALETTE_WHITE : Color::PALETTE_GRAY);
    if (auto result = (*unavailableOverlay)->set_visibility(!available); !result)
        return std::unexpected(std::move(result.error()));

    auto price = recipe.currencyInputs.value("money", 0);
    auto newIndicator = widget->fetch_child<ImageWidget>("newIcon");
    if (!newIndicator)
        return std::unexpected(std::move(newIndicator.error()));
    if (*newIndicator) {
        bool isNew = blueprints.is_new(single);
        if (auto result = (*newIndicator)->set_visibility(isNew); !result)
            return std::unexpected(std::move(result.error()));
        if (isNew)
            price = 0;
    }

    if (auto result =
            widget->set_label("priceLabel", price > 0 ? Star::to_string(price) : String());
        !result)
        return std::unexpected(std::move(result.error()));
    auto moneyIcon = widget->fetch_child<ImageWidget>("moneyIcon");
    if (!moneyIcon)
        return std::unexpected(std::move(moneyIcon.error()));
    if (*moneyIcon) {
        if (auto result = (*moneyIcon)->set_visibility(price > 0); !result)
            return std::unexpected(std::move(result.error()));
    }

    auto itemIcon = widget->require_child<ItemSlotWidget>("itemIcon");
    if (!itemIcon)
        return std::unexpected(std::move(itemIcon.error()));
    (*itemIcon)->set_item(item);
    return widget->show();
}

std::expected<std::shared_ptr<Pane>, StarException>
CraftingPane::setup_tooltip_(ItemRecipe const& recipe) {
    auto binding = context().content().pin();
    auto const& content = binding.snapshot();
    auto inventory = capture_recipe_inventory_();
    if (!inventory)
        return std::unexpected(std::move(inventory.error()));

    auto tooltip = Pane::create(context());
    if (!tooltip)
        return std::unexpected(std::move(tooltip.error()));
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/craftingtooltip/craftingtooltip.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    GuiReader reader(context());
    if (auto result = reader.construct(std::move(*config), **tooltip); !result)
        return std::unexpected(std::move(result.error()));

    auto listWidget = (*tooltip)->fetch_child<ListWidget>("itemList");
    if (!listWidget)
        return std::unexpected(std::move(listWidget.error()));
    auto& list = **listWidget;
    if (auto result = list.clear(); !result)
        return std::unexpected(std::move(result.error()));

    auto addIngredient = [&](std::shared_ptr<Item> const& item, std::uint64_t availableCount,
                             std::uint64_t requiredCount) -> std::expected<void, StarException> {
        auto widget = list.add_item();
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto itemName = (*widget)->fetch_child<LabelWidget>("itemName");
        if (!itemName)
            return std::unexpected(std::move(itemName.error()));
        if (auto result = (*itemName)->set_text(item->friendly_name()); !result)
            return std::unexpected(std::move(result.error()));
        auto count = (*widget)->fetch_child<LabelWidget>("count");
        if (!count)
            return std::unexpected(std::move(count.error()));
        if (auto result = (*count)->set_text(Star::format("{}/{}", availableCount, requiredCount));
            !result)
            return std::unexpected(std::move(result.error()));
        (*count)->set_color(availableCount < requiredCount ? Color::PALETTE_RED
                                                           : Color::PALETTE_GREEN);
        auto icon = (*widget)->fetch_child<ItemSlotWidget>("itemIcon");
        if (!icon)
            return std::unexpected(std::move(icon.error()));
        (*icon)->set_item(item);
        return (*widget)->show();
    };

    auto database = content.get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    if (!recipe.currencyInputs.empty()) {
        auto currencies = (*assets)->json("/currencies.config");
        if (!currencies)
            return std::unexpected(std::move(currencies.error()));
        for (auto const& [currency, count] : recipe.currencyInputs) {
            if (count == 0)
                continue;
            auto currencyConfig = currencies->get(currency);
            if (!currencyConfig)
                return std::unexpected(std::move(currencyConfig.error()));
            auto representative = currencyConfig->get<String>("representativeItem");
            if (!representative)
                return std::unexpected(std::move(representative.error()));
            auto descriptor = ItemDescriptor::create(std::move(*representative));
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            auto item = (*database)->item_shared(*descriptor);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (auto result = addIngredient(*item, inventory->balances.value(currency, 0), count);
                !result)
                return std::unexpected(std::move(result.error()));
        }
    }

    for (auto const& input : recipe.inputs) {
        auto item = (*database)->item_shared(input.singular());
        if (!item)
            return std::unexpected(std::move(item.error()));
        auto available =
            ItemDatabase::get_count_of_item(inventory->stock, input, recipe.matchInputParameters);
        if (auto result = addIngredient(*item, available, input.count()); !result)
            return std::unexpected(std::move(result.error()));
    }

    Vec2I rowHeight(0, list.size()[1]);
    auto background = (*tooltip)->fetch_child<ImageStretchWidget>("background");
    if (!background)
        return std::unexpected(std::move(background.error()));
    (*background)->set_size((*background)->size() + rowHeight);
    auto title = (*tooltip)->fetch_child<LabelWidget>("title");
    if (!title)
        return std::unexpected(std::move(title.error()));
    (*title)->set_position((*title)->position() + rowHeight);
    (*tooltip)->set_size((*background)->size());
    return tooltip;
}

void CraftingPane::stop_crafting_() {
    if (craftingSound_)
        craftingSound_->stop();
    crafting_ = false;
}

std::expected<void, StarException> CraftingPane::toggle_craft_() {
    if (crafting_) {
        stop_crafting_();
        return {};
    }

    auto recipe = selected_recipe_();
    if (!recipe)
        return std::unexpected(std::move(recipe.error()));
    if (!*recipe)
        return {};
    float duration = (**recipe).get().duration;
    if (!(duration > 0))
        return craft_(count_);
    auto disableTimer = settings_.get<bool>("disableTimer", false);
    if (!disableTimer)
        return std::unexpected(pane_local_input_error(std::move(disableTimer.error())));
    if (*disableTimer)
        return craft_(count_);

    auto batchSize = settings_.get<std::int64_t>("craftCount", 1);
    if (!batchSize)
        return std::unexpected(pane_local_input_error(std::move(batchSize.error())));
    auto sound = settings_.opt<String>("craftingSound");
    if (!sound)
        return std::unexpected(pane_local_input_error(std::move(sound.error())));
    if (*sound) {
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto audio = (*assets)->audio(**sound);
        if (!audio)
            return std::unexpected(pane_local_input_error(std::move(audio.error())));
        auto instance = AudioInstance::create(**audio);
        if (!instance)
            return std::unexpected(std::move(instance.error()));
        (*instance)->set_loops(-1);
        auto played = context().play_audio(*instance);
        if (!played)
            return std::unexpected(std::move(played.error()));
        craftingSound_ = std::move(*instance);
    }
    batchSize_ =
        static_cast<int>(std::clamp<std::int64_t>(*batchSize, 0, std::numeric_limits<int>::max()));
    craftTimer_ = GameTimer(duration);
    crafting_ = true;
    return {};
}

std::expected<void, StarException> CraftingPane::craft_(int count) {
    auto recipe = selected_recipe_();
    if (!recipe)
        return std::unexpected(std::move(recipe.error()));
    if (!*recipe || count <= 0) {
        stop_crafting_();
        return {};
    }

    auto binding = context().content().pin();
    auto database = binding.snapshot().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto const& selected = (**recipe).get();
    auto crafted = (*database)->craft_recipe(*player_, selected, static_cast<std::uint64_t>(count));
    if (!crafted)
        return std::unexpected(std::move(crafted.error()));
    if (!*crafted) {
        stop_crafting_();
        return refresh_recipes_(false);
    }

    player_->blueprints()->mark_as_read(selected.output);
    count_ -= count;
    if (count_ <= 0) {
        count_ = 1;
        stop_crafting_();
    }
    if (auto result = count_changed_(); !result)
        return std::unexpected(std::move(result.error()));
    return refresh_recipes_(false);
}

std::expected<void, StarException>
CraftingPane::count_text_changed_(RecipeInventoryView inventory) {
    if (!textBox_) {
        count_ = 1;
        return {};
    }
    auto text = textBox_->get_text().replace("x", "");
    if (!text)
        return std::unexpected(std::move(text.error()));
    if (text->empty()) {
        count_ = 1;
        return {};
    }

    auto count = lexical_cast<int>(*text);
    if (count) {
        auto limit = max_craft_(inventory);
        if (!limit)
            return std::unexpected(std::move(limit.error()));
        count_ = std::clamp(*count, 1, std::max(1, *limit));
    } else if (!count.error().is<BadLexicalCast>()) {
        return std::unexpected(std::move(count.error()));
    } else {
        count_ = 1;
    }
    return count_changed_();
}

std::expected<void, StarException> CraftingPane::count_changed_() {
    if (textBox_) {
        if (auto result = textBox_->set_text(Star::format("x{}", count_), false); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<CraftingPane::RecipeListing, StarException>
CraftingPane::determine_recipes_(ContentSnapshot const& content, ItemDatabase const& database,
                                 RecipeInventory const& inventory,
                                 PlayerBlueprints const& blueprints) {

    StringSet categoryFilter;
    auto categories = fetch_child<ButtonGroupWidget>("categories");
    if (!categories)
        return std::unexpected(std::move(categories.error()));
    if (*categories) {
        if (auto button = (*categories)->checked_button()) {
            auto names = button->get().data().get<StringSet>("filter");
            if (!names)
                return std::unexpected(std::move(names.error()));
            categoryFilter = std::move(*names);
        }
    }

    HashSet<Rarity> rarityFilter;
    auto rarities = fetch_child<ButtonGroupWidget>("rarities");
    if (!rarities)
        return std::unexpected(std::move(rarities.error()));
    if (*rarities) {
        if (auto button = (*rarities)->checked_button()) {
            auto values = button->get().data().get<JsonArray>("rarity");
            if (!values)
                return std::unexpected(std::move(values.error()));
            for (auto const& value : *values) {
                auto name = value.as<String>();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto rarity = enum_value<RARITY_NAMES>(*name);
                if (!rarity)
                    return std::unexpected(std::move(rarity.error()));
                rarityFilter.add(*rarity);
            }
        }
    }

    auto filterWidget = fetch_child<TextBoxWidget>("filter");
    if (!filterWidget)
        return std::unexpected(std::move(filterWidget.error()));
    String filterText = *filterWidget ? (*filterWidget)->get_text() : String();

    bool admin = inventory.admin;
    bool requireMaterials = filterHaveMaterials_ && filterHaveMaterials_->is_checked();
    HashSet<ItemRecipe> recipes;
    auto printer = settings_.get<bool>("printer", false);
    if (!printer)
        return std::unexpected(std::move(printer.error()));
    if (*printer) {
        auto objects = content.get<ObjectDatabase>();
        if (!objects)
            return std::unexpected(std::move(objects.error()));
        auto printTime = settings_.get<float>("printTime", 0);
        if (!printTime)
            return std::unexpected(std::move(printTime.error()));
        auto printFactor = settings_.get<float>("printCostFactor", 1.0);
        if (!printFactor)
            return std::unexpected(std::move(printFactor.error()));
        // Item construction can reenter the UI. Keep this refresh's names owned.
        auto const names =
            admin ? (*objects)->all_objects() : player_->log().scanned_object_names();
        for (auto const& name : names) {
            if (!(*objects)->is_object(name))
                continue;
            auto config = (*objects)->get_config(name);
            if (!config)
                return std::unexpected(std::move(config.error()));
            if (!*config || !(*config)->printable || !database.has_item(name))
                continue;

            auto output = ItemDescriptor::create(name, 1);
            if (!output)
                return std::unexpected(std::move(output.error()));
            auto item = database.item_shared(*output);
            if (!item)
                return std::unexpected(std::move(item.error()));
            auto price = static_cast<double>((*item)->price()) * *printFactor;
            if (!(price >= 0 && price < 0x1p64))
                return std::unexpected(
                    RecipeException("Printer currency requirement exceeds supported range"));
            auto filter = ItemDatabase::gui_filter_string(*item);
            if (!filter)
                return std::unexpected(std::move(filter.error()));

            ItemRecipe recipe;
            recipe.output = std::move(*output);
            recipe.currencyInputs["money"] = static_cast<std::uint64_t>(price);
            recipe.outputRarity = (*item)->rarity();
            recipe.duration = *printTime;
            recipe.guiFilterString = std::move(*filter);
            recipe.groups = StringSet{(*config)->category};
            recipes.add(std::move(recipe));
        }
    } else {
        auto hasConfiguredRecipes = settings_.contains("recipes");
        if (!hasConfiguredRecipes)
            return std::unexpected(std::move(hasConfiguredRecipes.error()));
        if (*hasConfiguredRecipes) {
            auto entries = settings_.get<JsonArray>("recipes");
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& entry : *entries) {
                if (entry.type() == Json::Type::String) {
                    auto name = entry.as<String>();
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    recipes.insert_range(database.recipes_for_output_item(*name));
                } else {
                    auto recipe = database.parse_recipe(entry);
                    if (!recipe)
                        return std::unexpected(std::move(recipe.error()));
                    recipes.add(std::move(*recipe));
                }
            }
            if (requireMaterials)
                recipes = ItemDatabase::recipes_from_subset(inventory.stock, inventory.balances,
                                                            recipes, filter_);
        } else if (requireMaterials) {
            recipes =
                database.recipes_from_bag_contents(inventory.stock, inventory.balances, filter_);
        } else {
            recipes = database.all_recipes(filter_);
        }
    }

    bool requiresBlueprint = false;
    if (!admin) {
        auto required = settings_.get<bool>("requiresBlueprint", true);
        if (!required)
            return std::unexpected(std::move(required.error()));
        requiresBlueprint = *required;
    }

    StringList searchTerms;
    if (!filterText.empty()) {
        auto lower = filterText.to_lower();
        if (!lower)
            return std::unexpected(std::move(lower.error()));
        auto terms = lower->split_any(" ,.?*\\+/|\t");
        if (!terms)
            return std::unexpected(std::move(terms.error()));
        searchTerms = std::move(*terms);
    }

    List<ItemRecipe> sortedRecipes;
    for (auto const& recipe : recipes) {
        if ((requiresBlueprint && !blueprints.is_known(recipe.output)) ||
            (!categoryFilter.empty() && !recipe.groups.has_intersection(categoryFilter)) ||
            (!rarityFilter.empty() &&
             (!recipe.output || !rarityFilter.contains(recipe.outputRarity))) ||
            (!filterText.empty() && !recipe.output))
            continue;
        bool matches = true;
        for (auto const& term : searchTerms) {
            auto match = recipe.guiFilterString.contains(term);
            if (!match)
                return std::unexpected(std::move(match.error()));
            if (!*match) {
                matches = false;
                break;
            }
        }
        if (matches)
            sortedRecipes.push_back(recipe);
    }

    auto sorted = sort_by_key(sortedRecipes,
                              [&](ItemRecipe const& recipe)
                                  -> std::expected<std::tuple<String, String>, StarException> {
                                  auto name = database.item_friendly_name(recipe.output.name());
                                  if (!name)
                                      return std::unexpected(std::move(name.error()));
                                  auto trimmed = name->trim();
                                  if (!trimmed)
                                      return std::unexpected(std::move(trimmed.error()));
                                  auto lower = trimmed->to_lower();
                                  if (!lower)
                                      return std::unexpected(std::move(lower.error()));
                                  return std::make_tuple(std::move(*lower), recipe.output.name());
                              });
    if (!sorted)
        return std::unexpected(std::move(sorted.error()));
    return RecipeListing{std::move(sortedRecipes), !*printer && requireMaterials};
}

std::expected<int, StarException> CraftingPane::max_craft_(RecipeInventoryView inventory) const {
    auto recipe = selected_recipe_();
    if (!recipe)
        return std::unexpected(std::move(recipe.error()));
    bool admin = inventory ? inventory->get().admin : player_->is_admin();
    if (!*recipe)
        return admin ? maxSpinCount_ : 0;

    auto const& selected = (**recipe).get();
    std::uint64_t limit = std::numeric_limits<std::uint64_t>::max();
    if (admin) {
        if (selected.output.count())
            limit /= selected.output.count();
    } else if (inventory) {
        limit = ItemDatabase::max_craftable_in_bag(inventory->get().stock,
                                                   inventory->get().balances, selected);
    } else {
        auto current = capture_recipe_inventory_();
        if (!current)
            return std::unexpected(std::move(current.error()));
        limit = ItemDatabase::max_craftable_in_bag(current->stock, current->balances, selected);
    }
    return static_cast<int>(std::min<std::uint64_t>(limit, std::max(0, maxSpinCount_)));
}

std::expected<CraftingPane::SelectedRecipe, StarException> CraftingPane::selected_recipe_() const {
    if (auto widget = guiList_->selected_widget()) {
        auto recipe = recipeWidgets_.get_left(widget);
        if (!recipe)
            return std::unexpected(std::move(recipe.error()));
        return SelectedRecipe(*recipe);
    }
    return SelectedRecipe{};
}

}  // namespace Star
