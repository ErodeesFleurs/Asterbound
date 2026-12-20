module;
import std;
import star.type_identity;
import star.casting;
import star.format;
import star.vector;
import star.rect;
import star.color;
import star.string;
import star.asset_path;
import star.gui_types;
import star.gui_context;
import star.widget;

namespace Star {

class ProgressWidget final : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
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
    ProgressWidget(ConstructionKey, GuiContext& context, String const& background,
                   String const& overlay, ImageStretchSet&& progressSet, GuiDirection direction);

    void set_size(Vec2I const& size) override;
    // Preserve non-finite input bits across fast-math call boundaries.
    void set_current_progress_level(float const& amount);
    void set_max_progress_level(float const& amount);
    void set_color(Color const& color);
    void set_overlay(String const& overlay);
private:
    [[nodiscard]] std::expected<bool, StarException>
    setup_draw_region(RectI const& region) override;
    [[nodiscard]] std::expected<void, StarException> refresh_size_();
    [[nodiscard]] std::expected<void, StarException> render_impl() override;

    AssetPath background_;
    AssetPath overlay_;
    ImageStretchSet bar_;
    std::optional<std::uint64_t> imageRevision_;
    float progressLevel_{};
    float maxLevel_{1};
    Vec4B color_{Vec4B::filled(255)};
    GuiDirection direction_;
};

}  // namespace Star

export module star.progress_widget;

export namespace Star {
using ::Star::ProgressWidget;
}
