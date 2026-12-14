module;
import std;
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

    Layout(GuiContext& context);
};

}  // namespace Star

export module star.layout;

export namespace Star {
using ::Star::Layout;
}
