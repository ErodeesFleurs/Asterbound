module;
import std;
import star.type_identity;
import star.json;

import star.vector;
import star.rect;
import star.casting;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.color;
import star.font;
import star.bi_map;
import star.ref_ptr;
import star.renderer;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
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
import star.button_group;
import star.button_widget;
import star.portrait_widget;
import star.label_widget;

import star.format;
namespace Star {

class Player;

class LargeCharPlateWidget : public ButtonWidget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LargeCharPlateWidget, ButtonWidget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LargeCharPlateWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<LargeCharPlateWidget>, StarException>
    create(GuiContext& context, WidgetCallbackFunc mainCallback,
           std::shared_ptr<Player> player = {});

    [[nodiscard]] std::expected<void, StarException> mouse_out() override;

    [[nodiscard]] std::expected<void, StarException>
    set_player(std::shared_ptr<Player> player = {});

    [[nodiscard]] std::expected<void, StarException>
    enable_delete(WidgetCallbackFunc const& callback);
    void disable_delete();

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
protected:
    [[nodiscard]] std::expected<bool, StarException> setup_draw_region(RectI const& region) override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    explicit LargeCharPlateWidget(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> refresh_name_();

    std::shared_ptr<Player> player_;
    std::optional<std::uint64_t> bindingRevision_;
    Json config_;

    std::shared_ptr<PortraitWidget> portrait_;
    Vec2I portraitOffset_;

    String playerPlateHover_;
    String noPlayerPlate_;
    String noPlayerPlateHover_;
    String playerPlate_;

    std::shared_ptr<LabelWidget> playerName_;
    std::shared_ptr<LabelWidget> modeName_;
    std::shared_ptr<LabelWidget> mode_;

    std::shared_ptr<ButtonWidget> delete_;

    Vec2I playerNameOffset_;
    Vec2I modeNameOffset_;
    Vec2I modeOffset_;
    Vec2I deleteOffset_;

    String createCharText_;
    Color createCharTextColor_;

    Color regularTextColor_;
    Color disabledTextColor_;
};

}  // namespace Star

export module star.large_char_plate_widget;

export namespace Star {
using ::Star::LargeCharPlateWidget;
using ::Star::Player;
}  // namespace Star
