module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.vector;
import star.casting;
import star.input_event;
import star.color;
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
import star.game_types;
import star.set;
import star.audio;
import star.map;

import star.ordered_map;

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
import star.configuration;
import star.game_timers;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface_types;

namespace Star {
class UniverseClient;
}

namespace Star {

class SliderBarWidget;
class ButtonWidget;
class LabelWidget;
class VoiceSettingsMenu;
class GraphicsMenu;
class BindingsMenu;

class OptionsMenu : public Pane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<OptionsMenu, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<OptionsMenu>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<OptionsMenu>, StarException>
    create(GuiContext& guiContext, PaneManager& manager, std::shared_ptr<UniverseClient> client);
    void detach_interface() noexcept;

    [[nodiscard]] std::expected<void, StarException> show() override;

    [[nodiscard]] std::expected<void, StarException> toggle_fullscreen();
private:
    OptionsMenu(GuiContext& guiContext, PaneManager& manager);
    [[nodiscard]] std::expected<void, StarException> init_(std::shared_ptr<UniverseClient> client);
    static StringList const CONFIG_KEYS;

    [[nodiscard]] std::expected<void, StarException> init_config_();

    [[nodiscard]] std::expected<void, StarException>
    update_volume_(String const& key, SliderBarWidget& slider, LabelWidget& label);
    [[nodiscard]] std::expected<void, StarException> update_bool_(String const& key,
                                                                  ButtonWidget& button);
    [[nodiscard]] std::expected<void, StarException> update_head_rotation_();

    [[nodiscard]] std::expected<void, StarException> sync_gui_to_conf_();

    [[nodiscard]] std::expected<void, StarException> display_controls_();
    [[nodiscard]] std::expected<void, StarException> display_voice_settings_();
    [[nodiscard]] std::expected<void, StarException> display_graphics_();

    std::shared_ptr<SliderBarWidget> instrumentSlider_;
    std::shared_ptr<SliderBarWidget> sfxSlider_;
    std::shared_ptr<SliderBarWidget> musicSlider_;
    std::shared_ptr<ButtonWidget> muteWhenUnfocusedButton_;
    std::shared_ptr<ButtonWidget> tutorialMessagesButton_;
    std::shared_ptr<ButtonWidget> interactiveHighlightButton_;
    std::shared_ptr<ButtonWidget> clientIpJoinableButton_;
    std::shared_ptr<ButtonWidget> clientP2PJoinableButton_;
    std::shared_ptr<ButtonWidget> allowAssetsMismatchButton_;
    std::shared_ptr<ButtonWidget> headRotationButton_;

    std::shared_ptr<LabelWidget> instrumentLabel_;
    std::shared_ptr<LabelWidget> sfxLabel_;
    std::shared_ptr<LabelWidget> musicLabel_;
    std::shared_ptr<LabelWidget> p2pJoinableLabel_;

    //TODO: add instrument range (or just use one range for all 3, it's kinda silly.)
    Vec2I sfxRange_;
    Vec2I musicRange_;

    JsonObject origConfig_;
    JsonObject localChanges_;

    std::shared_ptr<VoiceSettingsMenu> voiceSettingsMenu_;
    std::shared_ptr<BindingsMenu> bindingsMenu_;
    std::shared_ptr<GraphicsMenu> graphicsMenu_;
    std::optional<std::reference_wrapper<PaneManager>> paneManager_;
};

}  // namespace Star

export module star.options_menu;

export namespace Star {
using ::Star::SliderBarWidget;
using ::Star::ButtonWidget;
using ::Star::LabelWidget;
using ::Star::VoiceSettingsMenu;
using ::Star::GraphicsMenu;
using ::Star::BindingsMenu;
using ::Star::OptionsMenu;
}  // namespace Star
