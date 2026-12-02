import std;
import star.format;
import star.json;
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
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.id_map;
import star.rpc_promise;
import star.strong_typedef;
import star.a_star;
import star.ordered_set;
import star.random;
import star.periodic_function;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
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
import star.uuid;

import star.char_selection;
import star.widget_parsing;
import star.gui_reader;
import star.item_descriptor;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.button_group;
import star.button_widget;
import star.portrait_widget;
import star.label_widget;
import star.large_char_plate_widget;
import star.text_box_widget;

import star.player_storage;

namespace Star {

CharSelectionPane::CharSelectionPane(ConstructionKey, GuiContext& guiContext,
                                     std::shared_ptr<PlayerStorage> playerStorage,
                                     CreateCharCallback createCallback,
                                     SelectCharacterCallback selectCallback,
                                     DeleteCharacterCallback deleteCallback)
    : Pane(guiContext),
      playerStorage_(std::move(playerStorage)),
      createCallback_(std::move(createCallback)),
      selectCallback_(std::move(selectCallback)),
      deleteCallback_(std::move(deleteCallback)) {}

std::expected<std::shared_ptr<CharSelectionPane>, StarException>
CharSelectionPane::create(GuiContext& guiContext, std::shared_ptr<PlayerStorage> playerStorage,
                          CreateCharCallback createCallback, SelectCharacterCallback selectCallback,
                          DeleteCharacterCallback deleteCallback) {
    if (!createCallback || !selectCallback || !deleteCallback)
        return std::unexpected(
            GuiException("Character selection requires create, select and delete callbacks"));
    auto pane =
        std::make_shared<CharSelectionPane>(ConstructionKey{}, guiContext, std::move(playerStorage),
                                            std::move(createCallback), std::move(selectCallback),
                                            std::move(deleteCallback));
    if (auto result = pane->initialize_pane(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = pane->init_(); !result)
        return std::unexpected(std::move(result.error()));
    return pane;
}

std::expected<void, StarException> CharSelectionPane::init_() {
    GuiReader guiReader(context());
    guiReader.register_callback("playerUpButton",
                                [this](Widget&) { return shift_characters_(-1); });
    guiReader.register_callback("playerDownButton",
                                [this](Widget&) { return shift_characters_(1); });
    for (std::size_t i = 0; i < plates_.size(); ++i)
        guiReader.register_callback(Star::format("charSelector{}", i + 1),
                                    [pane = weak_from_this(),
                                     i](Widget&) -> std::expected<void, StarException> {
                                        if (auto owner = pane.lock())
                                            return std::static_pointer_cast<CharSelectionPane>(
                                                       std::move(owner))
                                                ->select_character_(i);
                                        return {};
                                    });
    guiReader.register_callback("createCharButton", [this](Widget&) {
        return visible && !readOnly_ ? createCallback_() : std::expected<void, StarException>{};
    });
    guiReader.register_callback("searchCharacter",
                                [this](Widget& obj) -> std::expected<void, StarException> {
                                    downScroll_ = 0;
                                    auto textBox = convert_ref<TextBoxWidget>(obj);
                                    if (!textBox)
                                        return std::unexpected(std::move(textBox.error()));
                                    auto trimmed = textBox->get().get_text().trim();
                                    if (!trimmed)
                                        return std::unexpected(std::move(trimmed.error()));
                                    auto lowered = trimmed->to_lower();
                                    if (!lowered)
                                        return std::unexpected(std::move(lowered.error()));
                                    search_ = std::move(*lowered);
                                    return update_character_plates();
                                });
    guiReader.register_callback("clearSearch",
                                [this](Widget&) -> std::expected<void, StarException> {
                                    auto search = require_child<TextBoxWidget>("searchCharacter");
                                    if (!search)
                                        return std::unexpected(std::move(search.error()));
                                    if (auto result = (*search)->set_text(""); !result)
                                        return std::unexpected(std::move(result.error()));
                                    return {};
                                });
    guiReader.register_callback("toggleDismissCheckbox",
                                [this](Widget& widget) -> std::expected<void, StarException> {
                                    auto configuration = context().root().configuration();
                                    if (!configuration)
                                        return std::unexpected(std::move(configuration.error()));
                                    auto button = convert_ref<ButtonWidget>(widget);
                                    if (!button)
                                        return std::unexpected(std::move(button.error()));
                                    return (*configuration)
                                        ->set("characterSwapDismisses", button->get().is_checked());
                                });
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/charselection.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto built = guiReader.construct(*config, *this); !built)
        return std::unexpected(std::move(built.error()));
    for (std::size_t i = 0; i < plates_.size(); ++i) {
        auto plate = require_child<LargeCharPlateWidget>(Star::format("charSelector{}", i + 1));
        if (!plate)
            return std::unexpected(std::move(plate.error()));
        plates_[i].widget = std::move(*plate);
    }
    reloadTracker_ = std::make_shared<TrackerListener>();
    reloadSubscription_ = context().root().subscribe_reload(reloadTracker_);
    return {};
}

std::expected<bool, StarException> CharSelectionPane::send_event(InputEvent const& event) {
    if (visible) {
        if (std::holds_alternative<MouseWheelEvent>(event)) {
            if (in_member(*context().mouse_position(event))) {
                if (std::get<MouseWheelEvent>(event).mouseWheel == MouseWheel::Down) {
                    if (auto result = shift_characters_(1); !result)
                        return std::unexpected(std::move(result.error()));
                } else if (std::get<MouseWheelEvent>(event).mouseWheel == MouseWheel::Up) {
                    if (auto result = shift_characters_(-1); !result)
                        return std::unexpected(std::move(result.error()));
                }
                return true;
            }
        }
    }
    return Pane::send_event(event);
}

std::expected<void, StarException> CharSelectionPane::show() {
    if (auto result = Pane::show(); !result)
        return std::unexpected(std::move(result.error()));
    downScroll_ = 0;
    auto search = require_child<TextBoxWidget>("searchCharacter");
    if (!search)
        return std::unexpected(std::move(search.error()));
    if (auto result = (*search)->set_text("", false); !result)
        return std::unexpected(std::move(result.error()));
    search_.clear();
    return update_character_plates();
}

std::expected<void, StarException> CharSelectionPane::hide() {
    auto hidden = Pane::hide();
    clear_previews_();
    return hidden;
}

std::expected<void, StarException> CharSelectionPane::update(float dt) {
    if (visible && reloadTracker_->consume()) {
        clear_previews_();
        if (auto refreshed = refresh_plates_(); !refreshed)
            return refreshed;
    }
    return Pane::update(dt);
}

std::expected<void, StarException> CharSelectionPane::shift_characters_(int shift) {
    if (shift < 0 && downScroll_ > 0)
        --downScroll_;
    else if (shift > 0 && downScroll_ < lastScroll_)
        ++downScroll_;
    return update_character_plates();
}

std::expected<void, StarException> CharSelectionPane::select_character_(std::size_t buttonIndex) {
    auto const& plate = plates_[buttonIndex];
    if (!visible || !plate.bound || !plate.widget->visibility())
        return {};
    if (reloadTracker_->consume()) {
        clear_previews_();
        return refresh_plates_();
    }
    if (!plate.preview)
        return readOnly_ ? std::expected<void, StarException>{} : createCallback_();

    auto const uuid = plate.preview->uuid;
    auto player = playerStorage_->load_player(plate.preview->snapshot);
    if (!player || !*player) {
        if (!player)
            EmergencyLog::warn("Cannot select character {}: {}", uuid.hex(), player.error().what());
        // Retry the view, never reinterpret a stale click as a different row.
        return update_character_plates();
    }
    if ((*player)->is_perma_dead() && !(*player)->is_admin()) {
        auto rejected = [&]() -> std::expected<void, StarException> {
            auto assets = context().root().assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto soundsConfig = (*assets)->json("/interface.config:buttonClickFailSound");
            if (!soundsConfig)
                return std::unexpected(std::move(soundsConfig.error()));
            auto sounds = soundsConfig->array_ptr();
            if (!sounds)
                return std::unexpected(std::move(sounds.error()));
            auto sound = context()
                             .root()
                             .random()
                             .sample_value(**sounds, "")
                             .and_then([](Json const& value) { return value.to_string(); });
            if (!sound)
                return std::unexpected(std::move(sound.error()));
            if (!sound->empty())
                return context().play_optional_audio(*sound);
            return {};
        }();
        if (!rejected)
            EmergencyLog::warn("Cannot play rejected character selection sound: {}",
                               rejected.error().what());
        return {};
    }
    return selectCallback_(*player);
}

std::expected<void, StarException> CharSelectionPane::delete_character_(std::size_t buttonIndex,
                                                                        Widget const& button) {
    auto const& plate = plates_[buttonIndex];
    if (!visible || readOnly_ || !plate.widget->visibility() || !plate.preview ||
        !plate.deleteEnabled)
        return {};
    // A retained trash button must not act after its plate was rebound or hidden.
    auto currentButton = plate.widget->fetch_child("trashButton");
    if (!currentButton)
        return std::unexpected(std::move(currentButton.error()));
    if (!*currentButton || *currentButton != button.weak_from_this().lock())
        return {};
    auto const& preview = *plate.preview;
    if (playerStorage_->player_snapshot(preview.uuid) != preview.snapshot)
        return {};
    return deleteCallback_(preview.uuid);
}

void CharSelectionPane::update_delete_button_(std::size_t buttonIndex) {
    auto& plate = plates_[buttonIndex];
    if (readOnly_ || !plate.preview) {
        if (plate.deleteEnabled) {
            plate.widget->disable_delete();
            plate.deleteEnabled = false;
        }
    } else if (!plate.deleteEnabled) {
        auto enabled =
            plate.widget->enable_delete([pane = weak_from_this(), buttonIndex](
                                            Widget& button) -> std::expected<void, StarException> {
                if (auto owner = pane.lock())
                    return std::static_pointer_cast<CharSelectionPane>(std::move(owner))
                        ->delete_character_(buttonIndex, button);
                return {};
            });
        if (!enabled)
            EmergencyLog::warn("Cannot display delete button for {}: {}", plate.preview->uuid.hex(),
                               enabled.error().what());
        else
            plate.deleteEnabled = true;
    }
}

void CharSelectionPane::clear_previews_() {
    for (auto& plate : plates_) {
        if (!plate.widget)
            continue;
        plate.widget->disable_delete();
        plate.deleteEnabled = false;
        if (plate.preview) {
            plate.preview.reset();
            if (auto cleared = plate.widget->set_player({}); !cleared)
                EmergencyLog::warn("Cannot clear character plate: {}", cleared.error().what());
        }
        plate.bound = false;
        if (auto hidden = plate.widget->hide(); !hidden)
            EmergencyLog::warn("Cannot hide character plate: {}", hidden.error().what());
    }
}

std::expected<void, StarException> CharSelectionPane::update_character_plates() {
    if (!visible)
        return {};
    if (reloadTracker_->consume())
        clear_previews_();
    return refresh_plates_();
}

std::expected<void, StarException> CharSelectionPane::refresh_plates_() {
    auto filtered = playerStorage_->player_uuid_list_by_name(search_);
    if (!filtered)
        return std::unexpected(std::move(filtered.error()));

    auto clampScroll = [&] {
        // Preserve the last page's spare create slot.
        auto const lastFullOffset = plates_.size() - 1;
        lastScroll_ = filtered->size() > lastFullOffset ? filtered->size() - lastFullOffset : 0;
        auto previous = downScroll_;
        downScroll_ = std::min(downScroll_, lastScroll_);
        return previous != downScroll_;
    };
    clampScroll();

    // Displaced models are available for the rest of this refresh only, so a
    // scroll or filter can move one to another slot without reconstructing it.
    std::array<std::optional<Preview>, 4> displaced;
    for (std::size_t i = 0; i < plates_.size();) {
        auto& plate = plates_[i];
        auto position = downScroll_ + i;
        auto discardCandidate = [&] {
            filtered->erase(filtered->begin() + position);
            if (clampScroll())
                i = 0;
        };
        auto unbind = [&]() -> std::expected<void, StarException> {
            plate.widget->disable_delete();
            plate.deleteEnabled = false;
            if (!displaced[i])
                displaced[i] = std::move(plate.preview);
            plate.preview.reset();
            plate.bound = false;
            // Cancel an in-flight press before the same control represents a new row.
            return plate.widget->hide();
        };

        if (position < filtered->size()) {
            auto const uuid = (*filtered)[position];
            auto snapshot = playerStorage_->player_snapshot(uuid);
            if (!snapshot) {
                discardCandidate();
                continue;
            }
            auto matches = [&](std::optional<Preview> const& preview) {
                return preview && preview->uuid == uuid && preview->snapshot == *snapshot;
            };
            if (!matches(plate.preview)) {
                std::shared_ptr<Player> player;
                if (auto old = std::ranges::find_if(plates_,
                                                    [&](Plate const& row) {
                                                        return matches(row.preview);
                                                    });
                    old != plates_.end())
                    player = old->preview->player;
                else if (auto old = std::ranges::find_if(displaced, matches);
                         old != displaced.end())
                    player = (*old)->player;
                else {
                    auto loaded = playerStorage_->load_player(*snapshot);
                    if (!loaded || !*loaded) {
                        if (!loaded)
                            EmergencyLog::warn("Cannot load character preview {}: {}", uuid.hex(),
                                               loaded.error().what());
                        discardCandidate();
                        continue;
                    }
                    player = std::move(*loaded);
                    player->humanoid()->set_facing_direction(Direction::Right);
                }

                if (auto hidden = unbind(); !hidden)
                    return hidden;
                if (auto result = plate.widget->set_player(player); !result) {
                    EmergencyLog::warn("Cannot preview character {}: {}", uuid.hex(),
                                       result.error().what());
                    // Presentation errors can be transient; skip only in this pass.
                    discardCandidate();
                    continue;
                }
                plate.preview.emplace(Preview{uuid, std::move(*snapshot), std::move(player)});
                plate.bound = true;
                if (auto shown = plate.widget->show(); !shown)
                    return shown;
            }
            update_delete_button_(i);
        } else if (!plate.bound || plate.preview) {
            if (auto hidden = unbind(); !hidden)
                return hidden;
            if (auto cleared = plate.widget->set_player({}); !cleared) {
                EmergencyLog::warn("Cannot clear character plate: {}", cleared.error().what());
            } else {
                plate.bound = true;
                if (auto visible = plate.widget->set_visibility(!readOnly_); !visible)
                    return visible;
            }
        }
        ++i;
    }

    auto up = require_child("playerUpButton");
    if (!up)
        return std::unexpected(std::move(up.error()));
    if (auto result = (*up)->set_visibility(downScroll_ > 0); !result)
        return std::unexpected(std::move(result.error()));
    auto down = require_child("playerDownButton");
    if (!down)
        return std::unexpected(std::move(down.error()));
    return (*down)->set_visibility(downScroll_ < lastScroll_);
}

std::expected<void, StarException> CharSelectionPane::set_read_only(bool readOnly) {
    auto button = find_child("createCharButton");
    if (!button)
        return std::unexpected(std::move(button.error()));
    if (!*button)
        return std::unexpected(GuiException("Character selection create button was not found"));
    if (auto visible = (*button)->set_visibility(!readOnly); !visible)
        return visible;
    if (std::exchange(readOnly_, readOnly) == readOnly)
        return {};
    for (std::size_t i = 0; i < plates_.size(); ++i) {
        auto& plate = plates_[i];
        if (plate.preview) {
            update_delete_button_(i);
        } else if (plate.bound) {
            if (auto visible = plate.widget->set_visibility(!readOnly); !visible)
                return visible;
        }
    }
    return {};
}

}  // namespace Star
