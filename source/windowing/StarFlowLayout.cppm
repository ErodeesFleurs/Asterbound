module;
import std;
import star.format;
import star.type_identity;
import star.vector;
import star.widget;
import star.layout;

namespace Star {

class GuiContext;

// Children occupy rows from left to right, aligned to each row's top edge.
class FlowLayout : public Layout {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<FlowLayout, Layout>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<FlowLayout>();
    }

    explicit FlowLayout(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
    // Reflow already measured children without advancing them a second time.
    [[nodiscard]] std::expected<void, StarException> update_layout();
    // Extent below the top edge at the last successful layout.
    [[nodiscard]] int occupied_height() const noexcept {
        return occupiedHeight_;
    }
    void set_spacing(Vec2I const& spacing);
    void set_wrapping(bool wrap);
    // Fit non-empty rows to their occupied height before placing the children.
    void set_fit_height(bool fit);
private:
    std::vector<Vec2I> positions_;
    Vec2I spacing_{};
    Vec2I arrangedSize_{};
    int occupiedHeight_{};
    bool wrap_{true};
    bool fitHeight_{};
};

}  // namespace Star

export module star.flow_layout;

export namespace Star {
using ::Star::FlowLayout;
}
