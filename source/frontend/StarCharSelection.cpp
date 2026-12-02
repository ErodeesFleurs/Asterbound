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

CharSelectionPane::CharSelectionPane(ConstructionKey, GuiContext& gui_context,
                                     std::shared_ptr<PlayerStorage> player_storage,
                                     CreateCharCallback create_callback,
                                     SelectCharacterCallback select_callback,
                                     DeleteCharacterCallback delete_callback)
    : Pane(gui_context),
      m_player_storage(std::move(player_storage)),
      m_create_callback(std::move(create_callback)),
      m_select_callback(std::move(select_callback)),
      m_delete_callback(std::move(delete_callback)) {}

std::expected<std::shared_ptr<CharSelectionPane>, StarException>
CharSelectionPane::create(GuiContext& gui_context, std::shared_ptr<PlayerStorage> player_storage,
                          CreateCharCallback create_callback,
                          SelectCharacterCallback select_callback,
                          DeleteCharacterCallback delete_callback) {
    if (!create_callback || !select_callback || !delete_callback)
        return std::unexpected(
            GuiException("Character selection requires create, select and delete callbacks"));
    auto pane =
        std::make_shared<CharSelectionPane>(ConstructionKey{}, gui_context,
                                            std::move(player_storage), std::move(create_callback),
                                            std::move(select_callback), std::move(delete_callback));
    if (auto result = pane->initializePane(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = pane->init(); !result)
        return std::unexpected(std::move(result.error()));
    return pane;
}

std::expected<void, StarException> CharSelectionPane::init() {
    GuiReader gui_reader(context());
    gui_reader.registerCallback("playerUpButton", [this](Widget&) { return shift_characters(-1); });
    gui_reader.registerCallback("playerDownButton",
                                [this](Widget&) { return shift_characters(1); });
    for (std::size_t i = 0; i < m_plates.size(); ++i)
        gui_reader.registerCallback(Star::format("charSelector{}", i + 1),
                                    [pane = weak_from_this(),
                                     i](Widget&) -> std::expected<void, StarException> {
                                        if (auto owner = pane.lock())
                                            return std::static_pointer_cast<CharSelectionPane>(
                                                       std::move(owner))
                                                ->select_character(i);
                                        return {};
                                    });
    gui_reader.registerCallback("createCharButton", [this](Widget&) {
        return m_visible && !m_read_only ? m_create_callback()
                                         : std::expected<void, StarException>{};
    });
    gui_reader.registerCallback("searchCharacter",
                                [this](Widget& obj) -> std::expected<void, StarException> {
                                    m_down_scroll = 0;
                                    auto text_box = convert_ref<TextBoxWidget>(obj);
                                    if (!text_box)
                                        return std::unexpected(std::move(text_box.error()));
                                    auto trimmed = text_box->get().getText().trim();
                                    if (!trimmed)
                                        return std::unexpected(std::move(trimmed.error()));
                                    auto lowered = trimmed->to_lower();
                                    if (!lowered)
                                        return std::unexpected(std::move(lowered.error()));
                                    m_search = std::move(*lowered);
                                    return update_character_plates();
                                });
    gui_reader.registerCallback("clearSearch",
                                [this](Widget&) -> std::expected<void, StarException> {
                                    auto search = requireChild<TextBoxWidget>("searchCharacter");
                                    if (!search)
                                        return std::unexpected(std::move(search.error()));
                                    if (auto result = (*search)->setText(""); !result)
                                        return std::unexpected(std::move(result.error()));
                                    return {};
                                });
    gui_reader.registerCallback("toggleDismissCheckbox",
                                [this](Widget& widget) -> std::expected<void, StarException> {
                                    auto configuration = context().root().configuration();
                                    if (!configuration)
                                        return std::unexpected(std::move(configuration.error()));
                                    auto button = convert_ref<ButtonWidget>(widget);
                                    if (!button)
                                        return std::unexpected(std::move(button.error()));
                                    return (*configuration)
                                        ->set("characterSwapDismisses", button->get().isChecked());
                                });
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/charselection.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto built = gui_reader.construct(*config, *this); !built)
        return std::unexpected(std::move(built.error()));
    for (std::size_t i = 0; i < m_plates.size(); ++i) {
        auto plate = requireChild<LargeCharPlateWidget>(Star::format("charSelector{}", i + 1));
        if (!plate)
            return std::unexpected(std::move(plate.error()));
        m_plates[i].widget = std::move(*plate);
    }
    m_reload_tracker = std::make_shared<TrackerListener>();
    m_reload_subscription = context().root().subscribe_reload(m_reload_tracker);
    return {};
}

std::expected<bool, StarException> CharSelectionPane::sendEvent(InputEvent const& event) {
    if (m_visible) {
        if (std::holds_alternative<MouseWheelEvent>(event)) {
            if (inMember(*context().mousePosition(event))) {
                if (std::get<MouseWheelEvent>(event).mouse_wheel == MouseWheel::Down) {
                    if (auto result = shift_characters(1); !result)
                        return std::unexpected(std::move(result.error()));
                } else if (std::get<MouseWheelEvent>(event).mouse_wheel == MouseWheel::Up) {
                    if (auto result = shift_characters(-1); !result)
                        return std::unexpected(std::move(result.error()));
                }
                return true;
            }
        }
    }
    return Pane::sendEvent(event);
}

std::expected<void, StarException> CharSelectionPane::show() {
    if (auto result = Pane::show(); !result)
        return std::unexpected(std::move(result.error()));
    m_down_scroll = 0;
    auto search = requireChild<TextBoxWidget>("searchCharacter");
    if (!search)
        return std::unexpected(std::move(search.error()));
    if (auto result = (*search)->setText("", false); !result)
        return std::unexpected(std::move(result.error()));
    m_search.clear();
    return update_character_plates();
}

std::expected<void, StarException> CharSelectionPane::hide() {
    auto hidden = Pane::hide();
    clear_previews();
    return hidden;
}

std::expected<void, StarException> CharSelectionPane::update(float dt) {
    if (m_visible && m_reload_tracker->consume()) {
        clear_previews();
        if (auto refreshed = refresh_plates(); !refreshed)
            return refreshed;
    }
    return Pane::update(dt);
}

std::expected<void, StarException> CharSelectionPane::shift_characters(int shift) {
    if (shift < 0 && m_down_scroll > 0)
        --m_down_scroll;
    else if (shift > 0 && m_down_scroll < m_last_scroll)
        ++m_down_scroll;
    return update_character_plates();
}

std::expected<void, StarException> CharSelectionPane::select_character(std::size_t button_index) {
    auto const& plate = m_plates[button_index];
    if (!m_visible || !plate.bound || !plate.widget->visibility())
        return {};
    if (m_reload_tracker->consume()) {
        clear_previews();
        return refresh_plates();
    }
    if (!plate.preview)
        return m_read_only ? std::expected<void, StarException>{} : m_create_callback();

    auto const uuid = plate.preview->uuid;
    auto player = m_player_storage->load_player(plate.preview->snapshot);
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
            auto sounds_config = (*assets)->json("/interface.config:buttonClickFailSound");
            if (!sounds_config)
                return std::unexpected(std::move(sounds_config.error()));
            auto sounds = sounds_config->array_ptr();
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
                return context().playOptionalAudio(*sound);
            return {};
        }();
        if (!rejected)
            EmergencyLog::warn("Cannot play rejected character selection sound: {}",
                               rejected.error().what());
        return {};
    }
    return m_select_callback(*player);
}

std::expected<void, StarException> CharSelectionPane::delete_character(std::size_t button_index,
                                                                       Widget const& button) {
    auto const& plate = m_plates[button_index];
    if (!m_visible || m_read_only || !plate.widget->visibility() || !plate.preview ||
        !plate.delete_enabled)
        return {};
    // A retained trash button must not act after its plate was rebound or hidden.
    auto current_button = plate.widget->fetchChild("trashButton");
    if (!current_button)
        return std::unexpected(std::move(current_button.error()));
    if (!*current_button || *current_button != button.weak_from_this().lock())
        return {};
    auto const& preview = *plate.preview;
    if (m_player_storage->player_snapshot(preview.uuid) != preview.snapshot)
        return {};
    return m_delete_callback(preview.uuid);
}

void CharSelectionPane::update_delete_button(std::size_t button_index) {
    auto& plate = m_plates[button_index];
    if (m_read_only || !plate.preview) {
        if (plate.delete_enabled) {
            plate.widget->disableDelete();
            plate.delete_enabled = false;
        }
    } else if (!plate.delete_enabled) {
        auto enabled =
            plate.widget->enableDelete([pane = weak_from_this(), button_index](
                                           Widget& button) -> std::expected<void, StarException> {
                if (auto owner = pane.lock())
                    return std::static_pointer_cast<CharSelectionPane>(std::move(owner))
                        ->delete_character(button_index, button);
                return {};
            });
        if (!enabled)
            EmergencyLog::warn("Cannot display delete button for {}: {}", plate.preview->uuid.hex(),
                               enabled.error().what());
        else
            plate.delete_enabled = true;
    }
}

void CharSelectionPane::clear_previews() {
    for (auto& plate : m_plates) {
        if (!plate.widget)
            continue;
        plate.widget->disableDelete();
        plate.delete_enabled = false;
        if (plate.preview) {
            plate.preview.reset();
            if (auto cleared = plate.widget->setPlayer({}); !cleared)
                EmergencyLog::warn("Cannot clear character plate: {}", cleared.error().what());
        }
        plate.bound = false;
        if (auto hidden = plate.widget->hide(); !hidden)
            EmergencyLog::warn("Cannot hide character plate: {}", hidden.error().what());
    }
}

std::expected<void, StarException> CharSelectionPane::update_character_plates() {
    if (!m_visible)
        return {};
    if (m_reload_tracker->consume())
        clear_previews();
    return refresh_plates();
}

std::expected<void, StarException> CharSelectionPane::refresh_plates() {
    auto filtered = m_player_storage->player_uuid_list_by_name(m_search);
    if (!filtered)
        return std::unexpected(std::move(filtered.error()));

    auto clamp_scroll = [&] {
        // Preserve the last page's spare create slot.
        auto const last_full_offset = m_plates.size() - 1;
        m_last_scroll =
            filtered->size() > last_full_offset ? filtered->size() - last_full_offset : 0;
        auto previous = m_down_scroll;
        m_down_scroll = std::min(m_down_scroll, m_last_scroll);
        return previous != m_down_scroll;
    };
    clamp_scroll();

    // Displaced models are available for the rest of this refresh only, so a
    // scroll or filter can move one to another slot without reconstructing it.
    std::array<std::optional<Preview>, 4> displaced;
    for (std::size_t i = 0; i < m_plates.size();) {
        auto& plate = m_plates[i];
        auto position = m_down_scroll + i;
        auto discard_candidate = [&] {
            filtered->erase(filtered->begin() + position);
            if (clamp_scroll())
                i = 0;
        };
        auto unbind = [&]() -> std::expected<void, StarException> {
            plate.widget->disableDelete();
            plate.delete_enabled = false;
            if (!displaced[i])
                displaced[i] = std::move(plate.preview);
            plate.preview.reset();
            plate.bound = false;
            // Cancel an in-flight press before the same control represents a new row.
            return plate.widget->hide();
        };

        if (position < filtered->size()) {
            auto const uuid = (*filtered)[position];
            auto snapshot = m_player_storage->player_snapshot(uuid);
            if (!snapshot) {
                discard_candidate();
                continue;
            }
            auto matches = [&](std::optional<Preview> const& preview) {
                return preview && preview->uuid == uuid && preview->snapshot == *snapshot;
            };
            if (!matches(plate.preview)) {
                std::shared_ptr<Player> player;
                if (auto old = std::ranges::find_if(m_plates,
                                                    [&](Plate const& row) {
                                                        return matches(row.preview);
                                                    });
                    old != m_plates.end())
                    player = old->preview->player;
                else if (auto old = std::ranges::find_if(displaced, matches);
                         old != displaced.end())
                    player = (*old)->player;
                else {
                    auto loaded = m_player_storage->load_player(*snapshot);
                    if (!loaded || !*loaded) {
                        if (!loaded)
                            EmergencyLog::warn("Cannot load character preview {}: {}", uuid.hex(),
                                               loaded.error().what());
                        discard_candidate();
                        continue;
                    }
                    player = std::move(*loaded);
                    player->humanoid()->set_facing_direction(Direction::Right);
                }

                if (auto hidden = unbind(); !hidden)
                    return hidden;
                if (auto result = plate.widget->setPlayer(player); !result) {
                    EmergencyLog::warn("Cannot preview character {}: {}", uuid.hex(),
                                       result.error().what());
                    // Presentation errors can be transient; skip only in this pass.
                    discard_candidate();
                    continue;
                }
                plate.preview.emplace(Preview{uuid, std::move(*snapshot), std::move(player)});
                plate.bound = true;
                if (auto shown = plate.widget->show(); !shown)
                    return shown;
            }
            update_delete_button(i);
        } else if (!plate.bound || plate.preview) {
            if (auto hidden = unbind(); !hidden)
                return hidden;
            if (auto cleared = plate.widget->setPlayer({}); !cleared) {
                EmergencyLog::warn("Cannot clear character plate: {}", cleared.error().what());
            } else {
                plate.bound = true;
                if (auto visible = plate.widget->setVisibility(!m_read_only); !visible)
                    return visible;
            }
        }
        ++i;
    }

    auto up = requireChild("playerUpButton");
    if (!up)
        return std::unexpected(std::move(up.error()));
    if (auto result = (*up)->setVisibility(m_down_scroll > 0); !result)
        return std::unexpected(std::move(result.error()));
    auto down = requireChild("playerDownButton");
    if (!down)
        return std::unexpected(std::move(down.error()));
    return (*down)->setVisibility(m_down_scroll < m_last_scroll);
}

std::expected<void, StarException> CharSelectionPane::set_read_only(bool read_only) {
    auto button = findChild("createCharButton");
    if (!button)
        return std::unexpected(std::move(button.error()));
    if (!*button)
        return std::unexpected(GuiException("Character selection create button was not found"));
    if (auto visible = (*button)->setVisibility(!read_only); !visible)
        return visible;
    if (std::exchange(m_read_only, read_only) == read_only)
        return {};
    for (std::size_t i = 0; i < m_plates.size(); ++i) {
        auto& plate = m_plates[i];
        if (plate.preview) {
            update_delete_button(i);
        } else if (plate.bound) {
            if (auto visible = plate.widget->setVisibility(!read_only); !visible)
                return visible;
        }
    }
    return {};
}

}  // namespace Star
