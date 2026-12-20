module;
import std;
import star.format;
import star.type_identity;
import star.vector;
import star.rect;
import star.anchor_types;
import star.widget;
import star.layout;

namespace Star {

struct VerticalLayoutConfig {
    HorizontalAnchor horizontalAnchor{HorizontalAnchor::LeftAnchor};
    VerticalAnchor verticalAnchor{VerticalAnchor::TopAnchor};
    int verticalSpacing{};
    bool fillDown{};
};

class VerticalLayout final : public Layout {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<VerticalLayout, Layout>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<VerticalLayout>();
    }

    explicit VerticalLayout(GuiContext& context, VerticalLayoutConfig config = {});

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
    Vec2I size() const override;
    RectI local_bound_rect() const override;

    void set_fill_down(bool fillDown) {
        if (config_.fillDown != fillDown)
            valid_ = false;
        config_.fillDown = fillDown;
    }
private:
    VerticalLayoutConfig config_;
    RectI bounds_{};
    struct Placement {
        Vec2I size;
        RectI local;
        Vec2I position;
    };
    std::vector<Placement> placements_;
    bool valid_{};
    [[nodiscard]] std::expected<void, StarException> arrange_();
};

}  // namespace Star

export module star.vertical_layout;

export namespace Star {
using ::Star::VerticalLayoutConfig;
using ::Star::VerticalLayout;
}  // namespace Star
