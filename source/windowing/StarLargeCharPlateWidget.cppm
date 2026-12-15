module;
import std;
import star.type_identity;
import star.json;

import star.vector;
import star.rect;
import star.input_event;
import star.color;
import star.string;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.portrait_widget;
import star.label_widget;

import star.format;
namespace Star {

class Player;

class LargeCharPlateWidget : public ButtonWidget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    LargeCharPlateWidget(ConstructionKey, GuiContext& context);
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

    [[nodiscard]] std::expected<void, StarException> enable_delete(WidgetCallbackFunc callback);
    [[nodiscard]] std::expected<void, StarException> set_preview(std::shared_ptr<Player> player,
                                                                 PortraitWidget::Metrics& metrics);
    void clear_preview() noexcept;
    [[nodiscard]] std::expected<void, StarException> mouse_return_still_down() override;
    void disable_delete();

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
protected:
    [[nodiscard]] std::expected<bool, StarException>
    setup_draw_region(RectI const& region) override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    struct Mode {
        String text;
        Color color;
    };
    struct Trash {
        Images images;
        Vec2I offset;
        Defaults defaults;
    };
    [[nodiscard]] std::expected<void, StarException> refresh_name_();
    [[nodiscard]] std::expected<void, StarException> refresh_mode_(unsigned index);
    [[nodiscard]] std::expected<void, StarException> load_trash_();

    std::shared_ptr<Player> player_;
    bool bound_{};
    std::optional<bool> animatePortrait_;
    std::optional<unsigned> displayedMode_;
    std::uint64_t resourceRevision_{};
    std::array<std::optional<Mode>, 4> modes_;
    std::unique_ptr<Trash> trash_;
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
