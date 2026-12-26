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
import star.game_timers;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface_types;

namespace Star {
class UniverseClient;
}

namespace Star {

class ShadersMenu;

class GraphicsMenu : public Pane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<GraphicsMenu, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<GraphicsMenu>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<GraphicsMenu>, StarException>
    create(GuiContext& guiContext, PaneManager& manager, std::shared_ptr<UniverseClient> client);
    void detach_interface() noexcept;

    [[nodiscard]] std::expected<void, StarException> show() override;
    [[nodiscard]] std::expected<void, StarException> dismissed() override;

    [[nodiscard]] std::expected<void, StarException> toggle_fullscreen();
private:
    GraphicsMenu(GuiContext& guiContext, PaneManager& manager);
    [[nodiscard]] std::expected<void, StarException> init_(std::shared_ptr<UniverseClient> client);
    static StringList const CONFIG_KEYS;

    [[nodiscard]] std::expected<void, StarException> init_config_();
    enum class SettingUpdate { Staged, Live };
    [[nodiscard]] std::expected<void, StarException> update_float_slider_(String const& name,
                                                                          String const& key,
                                                                          List<float> const& values,
                                                                          SettingUpdate update);
    [[nodiscard]] std::expected<void, StarException> apply_live_setting_(String const& key,
                                                                         Json const& value);
    [[nodiscard]] std::expected<void, StarException> sync_gui_();
    [[nodiscard]] std::expected<void, StarException>
    update_output_slider_(String const& name, String const& key, List<double> const& values);

    [[nodiscard]] std::expected<void, StarException> apply_();
    [[nodiscard]] std::expected<void, StarException> refresh_window_settings_(Json const& settings);
    [[nodiscard]] std::expected<void, StarException> apply_window_settings_();

    [[nodiscard]] std::expected<void, StarException> display_shaders_();

    std::vector<Vec2U> resList_;
    bool resolutionEdited_ = false;
    List<float> interfaceScaleList_;
    List<float> zoomList_;
    List<float> cameraSpeedList_;
    List<double> renderFpsPresets_;
    List<double> renderFpsList_;
    List<double> renderExposureList_;
    List<double> hdrPaperWhiteList_;
    List<double> hdrPeakList_;

    JsonObject localChanges_;

    std::shared_ptr<ShadersMenu> shadersMenu_;
    std::optional<std::reference_wrapper<PaneManager>> paneManager_;
};

}  // namespace Star

export module star.graphics_menu;

export namespace Star {
using ::Star::GraphicsMenu;
using ::Star::ShadersMenu;
}  // namespace Star
