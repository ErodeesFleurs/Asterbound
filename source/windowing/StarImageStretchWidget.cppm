module;
import std;
import star.type_identity;
import star.json;
import star.gui_types;
import star.gui_context;
import star.widget;

import star.format;
namespace Star {

class ImageStretchWidget : public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ImageStretchWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ImageStretchWidget>();
    }

    ImageStretchWidget(GuiContext& context, ImageStretchSet&& images, GuiDirection direction);
    [[nodiscard]] std::expected<void, StarException> set_image_stretch_set(Json const& images) {
        return imageStretchSet_.set_images(images, ImageStretchSet::NullImage::Clear);
    }
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    ImageStretchSet imageStretchSet_;
    GuiDirection direction_;
};

}  // namespace Star

export module star.image_stretch_widget;

export namespace Star {
using ::Star::ImageStretchWidget;
}
