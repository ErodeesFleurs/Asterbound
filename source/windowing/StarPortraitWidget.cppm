module;
import std;
import star.type_identity;
import star.json;

import star.vector;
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

class PortraitEntity;

class Player;

class PortraitWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<PortraitWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<PortraitWidget>();
    }

    // Travels with one stored player snapshot when a list refresh moves it to another row.
    class Metrics {
        friend class PortraitWidget;
        std::weak_ptr<PortraitEntity> entity_;
        std::uint64_t generation_{};
        std::uint64_t epoch_{};
        PortraitMode mode_{};
        float scale_{};
        bool dead_{};
        Vec2I size_{};
    };

    [[nodiscard]] static std::expected<std::shared_ptr<PortraitWidget>, StarException>
    create(GuiContext& context, std::shared_ptr<PortraitEntity> entity = {},
           PortraitMode mode = PortraitMode::Full);
    [[nodiscard]] static std::expected<std::shared_ptr<PortraitWidget>, StarException>
    create_scaled(GuiContext& context, float scale);
    ~PortraitWidget() override = default;

    [[nodiscard]] std::expected<void, StarException>
    set_entity(std::shared_ptr<PortraitEntity> entity);
    [[nodiscard]] std::expected<void, StarException>
    set_preview(std::shared_ptr<PortraitEntity> entity, Metrics& metrics);
    void clear_preview() noexcept;
    [[nodiscard]] std::expected<void, StarException> set_mode(PortraitMode mode);
    [[nodiscard]] std::expected<void, StarException> set_scale(float scale);
    [[nodiscard]] std::expected<void, StarException> set_icon_mode();
    void set_render_humanoid(bool);
    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
protected:
    RectI get_scissor_rect() const override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    PortraitWidget(GuiContext& context, std::shared_ptr<PortraitEntity> entity, PortraitMode mode,
                   float scale);
    [[nodiscard]] static std::expected<std::shared_ptr<PortraitWidget>, StarException>
    create_(GuiContext& context, std::shared_ptr<PortraitEntity> entity, PortraitMode mode,
            float scale);
    [[nodiscard]] std::expected<void, StarException> init_();
    [[nodiscard]] std::expected<void, StarException>
    update_size_(std::shared_ptr<PortraitEntity> const& entity);

    std::shared_ptr<PortraitEntity> entity_;
    PortraitMode portraitMode_;
    AssetPath noEntityImageFull_;
    AssetPath noEntityImagePart_;
    float scale_;

    bool renderHumanoid_;
    bool iconMode_;
    AssetPath iconImage_;
    Vec2I iconOffset_;
};

}  // namespace Star

export module star.portrait_widget;

export namespace Star {
using ::Star::PortraitWidget;
using ::Star::Player;
using ::Star::PortraitEntity;
}  // namespace Star
