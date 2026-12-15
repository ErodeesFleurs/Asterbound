module;
import std;
import star.format;
import star.type_identity;
import star.widget;

namespace Star {

class GuiContext;

class Layout : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Layout, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Layout>();
    }

    explicit Layout(GuiContext& context) : Widget(context) {
        mark_as_container();
    }
protected:
    [[nodiscard]] std::expected<void, StarException> refresh_labels_();
};

}  // namespace Star

export module star.layout;

export namespace Star {
using ::Star::Layout;
}
