module;
import std;
import star.type_identity;
import star.format;
import star.json;
import star.vector;
import star.rect;
import star.list;
import star.string;
import star.drawable;
import star.image_metadata_database;
import star.gui_context;
import star.widget;

namespace Star {

class ImageWidget : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    struct Layout {
        float scale{1};
        float rotation{};
        bool centered{};
        bool trim{};
        Vec2I maxSize{4096, 4096};
        Vec2I minSize{};
        bool operator==(Layout const&) const = default;
    };

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ImageWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ImageWidget>();
    }

    ImageWidget(ConstructionKey, GuiContext& context) : Widget(context) {}
    [[nodiscard]] static std::expected<std::shared_ptr<ImageWidget>, StarException>
    create(GuiContext& context, String const& image = {});
    [[nodiscard]] static std::expected<List<Drawable>, StarException>
    parse_drawables(GuiContext& context, Json const& config);

    bool interactive() const override { return false; }
    [[nodiscard]] std::expected<void, StarException> set_image(String const& image);
    [[nodiscard]] std::expected<void, StarException> set_image(String const& image,
                                                               Layout const& layout);
    [[nodiscard]] std::expected<void, StarException> set_list_background(String const& image);
    [[nodiscard]] std::expected<String, StarException> image() const;
    [[nodiscard]] std::expected<void, StarException> set_drawables(List<Drawable> drawables);
    [[nodiscard]] std::expected<void, StarException> set_drawables(List<Drawable> drawables,
                                                                   Layout const& layout);
    [[nodiscard]] std::expected<void, StarException> set_scale(float scale);
    [[nodiscard]] std::expected<void, StarException> set_rotation(float rotation);
    [[nodiscard]] std::expected<void, StarException> set_centered(bool centered);
    [[nodiscard]] std::expected<void, StarException> set_trim(bool trim);
    [[nodiscard]] std::expected<void, StarException> set_max_size(Vec2I const& size);
    [[nodiscard]] std::expected<void, StarException> set_min_size(Vec2I const& size);
    void set_offset(Vec2I const& offset) { offset_ = offset; }
    RectI screen_bound_rect() const override;
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    [[nodiscard]] std::expected<void, StarException> apply_layout_(Layout const& layout);
    [[nodiscard]] std::expected<void, StarException> transform_(ImageMetadataDatabase const& metadata,
                                                               List<Drawable> const& source,
                                                               Layout const& layout);
    List<Drawable> baseDrawables_;
    List<Drawable> transformed_;
    Layout layout_;
    Vec2I offset_{};
    bool imageSource_{};
    struct LayoutRevision {
        std::uint64_t generation;
        std::uint64_t epoch;
        Vec2I size;
    };
    std::optional<LayoutRevision> lastUpdate_;
};

}  // namespace Star

export module star.image_widget;

export namespace Star {
using ::Star::ImageWidget;
}
