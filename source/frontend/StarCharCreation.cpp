import star.json_extra;
import std;
import star.output_proxy;
import star.json;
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
import star.logging;
import star.io_device;
import star.ref_ptr;
import star.format;
import star.periodic_function;
import star.image;
import star.math_common;
import star.weighted_pool;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;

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
import star.animation;
import star.particle;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;

import star.char_creation;
import star.widget_parsing;
import star.gui_reader;
import star.liquid_types;
import star.tile_sector_array;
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
import star.button_group;
import star.button_widget;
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
import star.portrait_widget;
import star.text_box_widget;
import star.label_widget;
import star.image_widget;
import star.status_effect_item;
import star.effect_source_item;
import star.previewable_item;
import star.tool_user_item;
import star.fireable_item;
import star.swingable_item;
import star.armors;
import star.player_log;
import star.name_generator;

import star.species_database;

import star.player_inventory;
import star.player_factory;

namespace Star {

CharCreationPane::CharCreationPane(GuiContext& guiContext)
    : Pane(guiContext),
      speciesChoice_(0),
      genderChoice_(0),
      modeChoice_(1),
      bodyColor_(0),
      alty_(0),
      hairChoice_(0),
      heady_(0),
      shirtChoice_(0),
      shirtColor_(0),
      pantsChoice_(0),
      pantsColor_(0),
      personality_(0) {}

std::expected<std::shared_ptr<CharCreationPane>, StarException> CharCreationPane::create(
    GuiContext& guiContext,
    std::function<std::expected<void, StarException>(std::shared_ptr<Player>)> requestCloseFunc) {
    if (!requestCloseFunc)
        return std::unexpected(
            CharCreationException("Character creation requires a close callback"));
    auto pane = std::shared_ptr<CharCreationPane>(new CharCreationPane(guiContext));
    if (auto result = pane->initialize_pane(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = pane->init_(std::move(requestCloseFunc)); !result)
        return std::unexpected(std::move(result.error()));
    return pane;
}

std::expected<void, StarException> CharCreationPane::init_(
    std::function<std::expected<void, StarException>(std::shared_ptr<Player>)> requestCloseFunc) {
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto speciesConfig =
        (*assets)->json("/interface/windowconfig/charcreation.config:speciesOrdering");
    if (!speciesConfig)
        return std::unexpected(std::move(speciesConfig.error()));
    auto speciesList = json_to_string_list(*speciesConfig);
    if (!speciesList)
        return std::unexpected(std::move(speciesList.error()));
    speciesList_ = std::move(*speciesList);
    if (speciesList_.empty())
        return std::unexpected(
            CharCreationException("Character creation species ordering is empty"));
    // Only the first literal occurrence of a catalog key receives its overlay.
    {
        HashSet<std::string_view> seen;
        seen.reserve(speciesList_.size());
        speciesOverlayIndices_.reserve(speciesList_.size());
        for (std::size_t i = 0; i < speciesList_.size(); ++i) {
            if (seen.emplace(speciesList_[i].utf8()).second)
                speciesOverlayIndices_.push_back(i);
        }
    }
    GuiReader guiReader(context());
    guiReader.register_callback("cancel",
                                [requestCloseFunc](Widget&) { return requestCloseFunc({}); });
    guiReader.register_callback("saveChar",
                                [this,
                                 requestCloseFunc](Widget&) -> std::expected<void, StarException> {
                                    auto skipIntro = require_child<ButtonWidget>("btnSkipIntro");
                                    if (!skipIntro)
                                        return std::unexpected(std::move(skipIntro.error()));
                                    if ((*skipIntro)->is_checked())
                                        previewPlayer_->log().set_intro_complete(true);
                                    if (auto result = requestCloseFunc(previewPlayer_); !result)
                                        return std::unexpected(std::move(result.error()));
                                    if (auto result = create_player_(); !result)
                                        return std::unexpected(std::move(result.error()));
                                    if (auto result = randomize(); !result)
                                        return std::unexpected(std::move(result.error()));
                                    return randomize_name();
                                });
    for (auto const& [callback, member, increment, clothing] :
         {std::tuple{std::string_view("mainSkinColor.up"), &CharCreationPane::bodyColor_, true,
                     false},
          std::tuple{std::string_view("mainSkinColor.down"), &CharCreationPane::bodyColor_, false,
                     false},
          std::tuple{std::string_view("alty.up"), &CharCreationPane::alty_, true, false},
          std::tuple{std::string_view("alty.down"), &CharCreationPane::alty_, false, false},
          std::tuple{std::string_view("hairStyle.up"), &CharCreationPane::hairChoice_, true, false},
          std::tuple{std::string_view("hairStyle.down"), &CharCreationPane::hairChoice_, false,
                     false},
          std::tuple{std::string_view("shirt.up"), &CharCreationPane::shirtChoice_, true, true},
          std::tuple{std::string_view("shirt.down"), &CharCreationPane::shirtChoice_, false, true},
          std::tuple{std::string_view("pants.up"), &CharCreationPane::pantsChoice_, true, true},
          std::tuple{std::string_view("pants.down"), &CharCreationPane::pantsChoice_, false, true},
          std::tuple{std::string_view("heady.up"), &CharCreationPane::heady_, true, false},
          std::tuple{std::string_view("heady.down"), &CharCreationPane::heady_, false, false},
          std::tuple{std::string_view("shirtColor.up"), &CharCreationPane::shirtColor_, true, true},
          std::tuple{std::string_view("shirtColor.down"), &CharCreationPane::shirtColor_, false,
                     true},
          std::tuple{std::string_view("pantsColor.up"), &CharCreationPane::pantsColor_, true, true},
          std::tuple{std::string_view("pantsColor.down"), &CharCreationPane::pantsColor_, false,
                     true},
          std::tuple{std::string_view("personality.up"), &CharCreationPane::personality_, true,
                     false},
          std::tuple{std::string_view("personality.down"), &CharCreationPane::personality_, false,
                     false}}) {
        guiReader.register_callback(callback,
                                    [this, member, increment,
                                     clothing](Widget&) -> std::expected<void, StarException> {
                                        if (increment)
                                            ++(this->*member);
                                        else
                                            --(this->*member);
                                        if (clothing) {
                                            auto toggle =
                                                require_child<ButtonWidget>("btnToggleClothing");
                                            if (!toggle)
                                                return std::unexpected(std::move(toggle.error()));
                                            (*toggle)->set_checked(true);
                                        }
                                        return changed_();
                                    });
    }
    guiReader.register_callback("toggleClothing", [this](Widget&) { return changed_(); });
    guiReader.register_callback("randomName", [this](Widget&) { return randomize_name(); });
    guiReader.register_callback("randomize", [this](Widget&) { return randomize(); });
    guiReader.register_callback("name",
                                [this](Widget& object) { return name_box_callback_(object); });
    guiReader.register_callback("species",
                                [this](Widget& widget) -> std::expected<void, StarException> {
                                    auto button = convert_ref<ButtonWidget>(widget);
                                    if (!button)
                                        return std::unexpected(std::move(button.error()));
                                    std::size_t choice = button->get().button_group_id();
                                    if (choice < speciesList_.size() && choice != speciesChoice_) {
                                        speciesChoice_ = choice;
                                        if (auto result = randomize(); !result)
                                            return std::unexpected(std::move(result.error()));
                                        return randomize_name();
                                    }
                                    return {};
                                });
    guiReader.register_callback("gender",
                                [this](Widget& widget) -> std::expected<void, StarException> {
                                    if (syncingGenderButton_)
                                        return {};
                                    auto button = convert_ref<ButtonWidget>(widget);
                                    if (!button)
                                        return std::unexpected(std::move(button.error()));
                                    genderChoice_ = button->get().button_group_id();
                                    return changed_();
                                });
    guiReader.register_callback("mode",
                                [this](Widget& widget) -> std::expected<void, StarException> {
                                    auto button = convert_ref<ButtonWidget>(widget);
                                    if (!button)
                                        return std::unexpected(std::move(button.error()));
                                    modeChoice_ = button->get().button_group_id();
                                    return changed_();
                                });
    auto layout = (*assets)->json("/interface/windowconfig/charcreation.config:paneLayout");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    if (auto result = guiReader.construct(*layout, *this); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = create_player_(); !result)
        return std::unexpected(std::move(result.error()));
    RandomSource random(context().root().random().next_u64());
    speciesChoice_ = random.next_u32() % speciesList_.size();
    genderChoice_ = random.next_u32();
    modeChoice_ = 1;
    if (auto result = randomize(); !result)
        return std::unexpected(std::move(result.error()));
    return randomize_name();
}

std::expected<void, StarException> CharCreationPane::create_player_() {
    auto factory = context().root().player_factory();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto player = (*factory)->create();
    if (!player)
        return std::unexpected(std::move(player.error()));
    previewPlayer_ = std::move(*player);
    auto portrait = fetch_child<PortraitWidget>("charPreview");
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    if (*portrait)
        return (*portrait)->set_entity(previewPlayer_);
    auto error = CharCreationException("The charPreview portrait has the wrong type.");
    return context()
        .root()
        .logger()
        .error("Character Preview portrait was not found in the json specification. {}",
               Star::output_exception(ExceptionDiagnostic(error), false));
}

std::expected<void, StarException> CharCreationPane::randomize() {
    RandomSource random(context().root().random().next_u64());
    bodyColor_ = random.next_u32();
    hairChoice_ = random.next_u32();
    alty_ = random.next_u32();
    heady_ = random.next_u32();
    shirtChoice_ = random.next_u32();
    shirtColor_ = random.next_u32();
    pantsChoice_ = random.next_u32();
    pantsColor_ = random.next_u32();
    personality_ = random.next_u32();
    return changed_();
}

std::expected<void, StarException> CharCreationPane::tick(float dt) {
    if (auto result = Pane::tick(dt); !result)
        return std::unexpected(std::move(result.error()));
    if (!active() || !previewPlayer_)
        return {};
    return previewPlayer_->animate_portrait(dt);
}

std::expected<bool, StarException> CharCreationPane::send_event(InputEvent const& event) {
    if (active() && previewPlayer_) {
        if (std::holds_alternative<KeyDownEvent>(event)) {
            auto actions = context().actions(event);
            if (actions.contains(InterfaceAction::EmoteBlabbering))
                previewPlayer_->add_emote(HumanoidEmote::Blabbering);
            if (actions.contains(InterfaceAction::EmoteShouting))
                previewPlayer_->add_emote(HumanoidEmote::Shouting);
            if (actions.contains(InterfaceAction::EmoteHappy))
                previewPlayer_->add_emote(HumanoidEmote::Happy);
            if (actions.contains(InterfaceAction::EmoteSad))
                previewPlayer_->add_emote(HumanoidEmote::Sad);
            if (actions.contains(InterfaceAction::EmoteNeutral))
                previewPlayer_->add_emote(HumanoidEmote::Neutral);
            if (actions.contains(InterfaceAction::EmoteLaugh))
                previewPlayer_->add_emote(HumanoidEmote::Laugh);
            if (actions.contains(InterfaceAction::EmoteAnnoyed))
                previewPlayer_->add_emote(HumanoidEmote::Annoyed);
            if (actions.contains(InterfaceAction::EmoteOh))
                previewPlayer_->add_emote(HumanoidEmote::Oh);
            if (actions.contains(InterfaceAction::EmoteOooh))
                previewPlayer_->add_emote(HumanoidEmote::Oooh);
            if (actions.contains(InterfaceAction::EmoteBlink))
                previewPlayer_->add_emote(HumanoidEmote::Blink);
            if (actions.contains(InterfaceAction::EmoteWink))
                previewPlayer_->add_emote(HumanoidEmote::Wink);
            if (actions.contains(InterfaceAction::EmoteEat))
                previewPlayer_->add_emote(HumanoidEmote::Eat);
            if (actions.contains(InterfaceAction::EmoteSleep))
                previewPlayer_->add_emote(HumanoidEmote::Sleep);
        }
    }
    return Pane::send_event(event);
}

std::expected<void, StarException> CharCreationPane::randomize_name() {
    auto database = context().root().species_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto species = (*database)->species(speciesList_[speciesChoice_]);
    if (!species)
        return std::unexpected(std::move(species.error()));
    auto textBox = require_child<TextBoxWidget>("name");
    if (!textBox)
        return std::unexpected(std::move(textBox.error()));
    auto const& options = (*species)->options().genderOptions;
    auto genderOption = options.wrap(genderChoice_);
    if (!genderOption)
        return std::unexpected(std::move(genderOption.error()));
    auto generator = context().root().name_generator();
    if (!generator)
        return std::unexpected(std::move(generator.error()));
    auto gender = genderOption->get().gender;
    if (!gender)
        gender = genderChoice_ % options.size() == 0 ? Gender::Male : Gender::Female;
    auto const& rules = (*species)->name_gen(*gender);
    int limiter = 100;
    while (true) {
        auto name = (*generator)->generate_name(rules);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto accepted = (*textBox)->set_text(*name);
        if (!accepted)
            return std::unexpected(std::move(accepted.error()));
        if (*accepted || limiter == 0)
            break;
        --limiter;
    }
    return changed_();
}

std::expected<void, StarException> CharCreationPane::changed_() {
    auto& root = context().root();
    auto setRequiredLabel = [this](String const& name,
                                   String const& text) -> std::expected<void, StarException> {
        auto label = require_child<LabelWidget>(name);
        if (!label)
            return std::unexpected(std::move(label.error()));
        return (*label)->set_text(text);
    };
    auto textBox = require_child<TextBoxWidget>("name");
    if (!textBox)
        return std::unexpected(std::move(textBox.error()));
    auto database = root.species_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto speciesDefinition = (*database)->species(speciesList_[speciesChoice_]);
    if (!speciesDefinition)
        return std::unexpected(std::move(speciesDefinition.error()));
    auto const& species = (*speciesDefinition)->options();
    auto const& genderOptions = species.genderOptions;
    if (genderOptions.empty())
        return std::unexpected(OutOfRangeException("wrap() called on empty list"));
    auto genderIndex = genderChoice_ % genderOptions.size();
    auto const& labels = (*speciesDefinition)->char_gen_text_labels();
    for (auto const& [name, index] : {std::pair{std::string_view("labelMainSkinColor"), 0},
                                      std::pair{std::string_view("labelHairStyle"), 1},
                                      std::pair{std::string_view("labelShirt"), 2},
                                      std::pair{std::string_view("labelPants"), 3},
                                      std::pair{std::string_view("labelHeady"), 5},
                                      std::pair{std::string_view("labelShirtColor"), 6},
                                      std::pair{std::string_view("labelPantsColor"), 7},
                                      std::pair{std::string_view("labelPortrait"), 8},
                                      std::pair{std::string_view("labelPersonality"), 9}}) {
        auto label = labels.at(index);
        if (!label)
            return std::unexpected(std::move(label.error()));
        if (auto result = setRequiredLabel(name, label->get()); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto altyLabel = labels.at(4);
    if (!altyLabel)
        return std::unexpected(std::move(altyLabel.error()));
    if (!altyLabel->get().empty()) {
        if (auto result = setRequiredLabel("labelAlty", altyLabel->get()); !result)
            return std::unexpected(std::move(result.error()));
    }
    for (std::string_view name : {std::string_view("labelAlty"), std::string_view("alty")}) {
        auto child = require_child(name);
        if (!child)
            return std::unexpected(std::move(child.error()));
        if (auto result = (*child)->set_visibility(!altyLabel->get().empty()); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto speciesButton = fetch_child<ButtonWidget>(Star::format("species.{}", speciesChoice_));
    if (!speciesButton)
        return std::unexpected(std::move(speciesButton.error()));
    if (*speciesButton) {
        if (auto result = (*speciesButton)->check(); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto genderButton = fetch_child<ButtonWidget>(Star::format("gender.{}", genderIndex));
    if (!genderButton)
        return std::unexpected(std::move(genderButton.error()));
    if (*genderButton) {
        // Checking a radio button also invokes its callback. Keep the raw choice
        // while reflecting the active species' wrapped index.
        syncingGenderButton_ = true;
        auto checked = (*genderButton)->check();
        syncingGenderButton_ = false;
        if (!checked)
            return std::unexpected(std::move(checked.error()));
    }
    auto modeButton = require_child<ButtonWidget>(Star::format("mode.{}", modeChoice_));
    if (!modeButton)
        return std::unexpected(std::move(modeButton.error()));
    if (auto result = (*modeButton)->check(); !result)
        return std::unexpected(std::move(result.error()));
    auto description = (*modeButton)->data().get_string("description", "fail");
    if (!description)
        return std::unexpected(std::move(description.error()));
    if (auto result = setRequiredLabel("labelMode", *description); !result)
        return std::unexpected(std::move(result.error()));
    for (std::size_t i = 0; i < genderOptions.size(); ++i) {
        auto button = fetch_child<ButtonWidget>(Star::format("gender.{}", i));
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (*button)
            (*button)->set_overlay_image(genderOptions[i].image);
    }
    auto const& catalog = (*database)->all_species();
    for (auto index : speciesOverlayIndices_) {
        auto found = catalog.find(speciesList_[index]);
        if (found == catalog.end())
            continue;
        auto button = fetch_child<ButtonWidget>(Star::format("species.{}", index));
        if (!button)
            return std::unexpected(std::move(button.error()));
        if (*button) {
            auto option = found->second->options().genderOptions.wrap(genderChoice_);
            if (!option)
                return std::unexpected(std::move(option.error()));
            (*button)->set_overlay_image(option->get().characterImage);
        }
    }
    auto portrait = require_child<PortraitWidget>("charPreview");
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto clothing = require_child<ButtonWidget>("btnToggleClothing");
    if (!clothing)
        return std::unexpected(std::move(clothing.error()));
    if (auto result = (*portrait)->set_mode((*clothing)->is_checked() ? PortraitMode::Full
                                                                      : PortraitMode::FullNude);
        !result)
        return std::unexpected(std::move(result.error()));
    auto results =
        (*database)->create_humanoid((*textBox)->get_text(), species.species, genderChoice_,
                                     bodyColor_, alty_, hairChoice_, heady_, shirtChoice_,
                                     shirtColor_, pantsChoice_, pantsColor_, personality_);
    if (!results)
        return std::unexpected(std::move(results.error()));
    if (auto result = previewPlayer_->set_mode_type(static_cast<PlayerMode>(modeChoice_)); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            previewPlayer_->set_humanoid_parameters(std::move(results->humanoidParameters));
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = previewPlayer_->set_identity(std::move(results->identity)); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = previewPlayer_->refresh_humanoid_parameters(); !result)
        return std::unexpected(std::move(result.error()));
    auto itemDatabase = root.item_database();
    if (!itemDatabase)
        return std::unexpected(std::move(itemDatabase.error()));
    for (auto const& slot : EQUIPMENT_SLOT_NAMES) {
        if (auto equipment = results->armor.maybe(slot.second)) {
            auto descriptor = ItemDescriptor::create(*equipment);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            auto item = (*itemDatabase)->item(*descriptor);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (auto result =
                    previewPlayer_->inventory()->set_item(InventorySlot(slot.first), *item);
                !result)
                return std::unexpected(std::move(result.error()));
        } else if (auto result =
                       previewPlayer_->inventory()->consume_slot(InventorySlot(slot.first));
                   !result) {
            return std::unexpected(std::move(result.error()));
        }
    }
    if (auto result = previewPlayer_->refresh_equipment(); !result)
        return std::unexpected(std::move(result.error()));
    return previewPlayer_->finalize_creation();
}

std::expected<void, StarException> CharCreationPane::name_box_callback_(Widget& object) {
    if (!as_ref<TextBoxWidget>(object))
        return std::unexpected(GuiException("Invalid object type, expected TextBoxWidget."));
    return changed_();
}

std::expected<std::shared_ptr<Pane>, StarException>
CharCreationPane::create_tooltip(Vec2I const& screenPosition) {
    if (auto child = get_child_at(screenPosition)) {
        if (auto parent = child->parent(); parent && parent->get().name() == "species") {
            auto button = convert<ButtonWidget>(child);
            if (!button)
                return std::unexpected(std::move(button.error()));
            std::size_t speciesIndex = (*button)->button_group_id();
            if (speciesIndex >= speciesList_.size())
                return std::shared_ptr<Pane>{};
            auto database = context().root().species_database();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto definition = (*database)->species(speciesList_[speciesIndex]);
            if (!definition)
                return std::unexpected(std::move(definition.error()));
            auto tooltip = Pane::create(context());
            if (!tooltip)
                return std::unexpected(std::move(tooltip.error()));
            (*tooltip)->remove_all_children();
            GuiReader reader(context());
            auto assets = context().root().assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto config = (*assets)->json("/interface/tooltips/species.tooltip");
            if (!config)
                return std::unexpected(std::move(config.error()));
            if (auto result = reader.construct(*config, **tooltip); !result)
                return std::unexpected(std::move(result.error()));
            auto genderOption = (*definition)->options().genderOptions.wrap(genderChoice_);
            if (!genderOption)
                return std::unexpected(std::move(genderOption.error()));
            auto icon = ImageWidget::create(context(), genderOption->get().characterImage);
            if (!icon)
                return std::unexpected(std::move(icon.error()));
            if (auto result = (*tooltip)->set_title(*icon, (*definition)->tooltip().title,
                                                    (*definition)->tooltip().subTitle);
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result =
                    (*tooltip)->set_label("descriptionLabel", (*definition)->tooltip().description);
                !result)
                return std::unexpected(std::move(result.error()));
            return std::move(*tooltip);
        }
    }
    return std::shared_ptr<Pane>{};
}

}  // namespace Star
