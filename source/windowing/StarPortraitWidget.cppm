module;
import std;
import star.type_identity;
import star.format;
import star.input_event;
import star.vector;
import star.rect;
import star.asset_path;
import star.game_types;
import star.widget;

namespace Star {

class Assets;
class PortraitEntity;

class PortraitWidget : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    struct Revision {
        std::uint64_t generation{};
        std::uint64_t epoch{};
        bool operator==(Revision const&) const = default;
    };
public:
    struct Layout {
        PortraitMode mode{PortraitMode::Full};
        float scale{1.0f};
        bool icon{};
        bool renderHumanoid{};
    };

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
        Revision revision_;
        PortraitMode mode_{};
        float scale_{};
        bool dead_{};
        Vec2I size_{};

        bool matches_(std::shared_ptr<PortraitEntity> const& entity, Layout layout,
                      Revision revision, bool dead) const;
    };

    PortraitWidget(ConstructionKey, GuiContext& context, Layout layout)
        : Widget(context),
          layout_(layout) {}
    [[nodiscard]] static std::expected<std::shared_ptr<PortraitWidget>, StarException>
    create(GuiContext& context, std::shared_ptr<PortraitEntity> entity = {});
    [[nodiscard]] static std::expected<std::shared_ptr<PortraitWidget>, StarException>
    create(GuiContext& context, std::shared_ptr<PortraitEntity> entity, Layout layout);

    [[nodiscard]] std::expected<void, StarException>
    set_entity(std::shared_ptr<PortraitEntity> entity);
    [[nodiscard]] std::expected<void, StarException>
    set_preview(std::shared_ptr<PortraitEntity> entity, Metrics& metrics);
    void clear_preview() noexcept;
    [[nodiscard]] std::expected<void, StarException> set_mode(PortraitMode mode);
    [[nodiscard]] std::expected<void, StarException> set_scale(float scale);
    void set_size(Vec2I const& size) override;
    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
protected:
    RectI get_scissor_rect() const override;
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    struct Images {
        AssetPath full;
        AssetPath part;
        AssetPath icon;
        Vec2I iconOffset;

        [[nodiscard]] std::expected<void, StarException> load(Assets const& assets);
        AssetPath const& placeholder(PortraitMode mode) const;
    };

    enum class Change { Bind, Layout, Reload };
    bool current_() const;
    [[nodiscard]] std::expected<void, StarException> refresh_();
    [[nodiscard]] std::expected<void, StarException>
    apply_layout_(std::shared_ptr<PortraitEntity> const& entity, Layout layout, Change change);
    [[nodiscard]] std::expected<Vec2I, StarException>
    measure_(std::shared_ptr<PortraitEntity> const& entity, Layout layout,
             Images const& images) const;

    std::shared_ptr<PortraitEntity> entity_;
    Layout layout_;
    bool naturalSize_{true};
    Images images_;
    std::weak_ptr<Assets const> assets_;
    Revision revision_;
};

}  // namespace Star

export module star.portrait_widget;

export namespace Star {
using ::Star::PortraitWidget;
using ::Star::PortraitEntity;
}  // namespace Star
