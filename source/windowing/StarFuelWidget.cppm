module;
import std;
import star.type_identity;
import star.format;
import star.string;
import star.text;
import star.gui_context;
import star.widget;

namespace Star {

class FuelWidget : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<FuelWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<FuelWidget>();
    }

    FuelWidget(ConstructionKey, GuiContext& context, TextStyle&& textStyle);
    [[nodiscard]] static std::expected<std::shared_ptr<FuelWidget>, StarException>
    create(GuiContext& context);

    // Preview is the total after adding fuel, capped at capacity.
    void set_fuel(std::uint64_t current, std::uint64_t capacity, std::uint64_t preview);
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    std::uint64_t current_{};
    std::uint64_t capacity_{};
    std::uint64_t preview_{};
    float currentRatio_{1};
    float previewRatio_{1};
    String caption_{"Fuel 0/0"};
    TextStyle textStyle_;
};

}  // namespace Star

export module star.fuel_widget;

export namespace Star {
using ::Star::FuelWidget;
}
