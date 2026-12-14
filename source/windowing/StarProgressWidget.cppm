module;
import std;
import star.type_identity;
import star.json;

import star.casting;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.rect;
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

import star.format;
namespace Star {

class ProgressWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ProgressWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ProgressWidget>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ProgressWidget>, StarException>
    create(GuiContext& context, String const& background, String const& overlay,
           ImageStretchSet progressSet, GuiDirection direction);
    ~ProgressWidget() override = default;

    void set_current_progress_level(float amount);
    void set_max_progress_level(float amount);

    void set_color(Color const& color);
    void set_overlay(String const& overlay);
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;

    float progressLevel{};
    float maxLevel{1};

    Color color{Color::PALETTE_WHITE};

    AssetPath background;
    AssetPath overlay;
    ImageStretchSet bar;
    GuiDirection direction;
private:
    ProgressWidget(GuiContext& context, String const& background, String const& overlay,
                   ImageStretchSet progressSet, GuiDirection direction);
};

}  // namespace Star

export module star.progress_widget;

export namespace Star {
using ::Star::ProgressWidget;
}
