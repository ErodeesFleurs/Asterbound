module;
import std;
import star.type_identity;
import star.format;
import star.vector;
import star.input_event;
import star.list;
import star.rect;
import star.string;
import star.text;
import star.poly;
import star.asset_path;
import star.renderer;
import star.text_painter;
import star.drawable;
import star.widget;

namespace Star {

// Retains drawing commands until clear() and replays them in the current widget layout.
class CanvasWidget : public Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    using TriangleList = List<std::tuple<Vec2F, Vec2F, Vec2F>>;

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<CanvasWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<CanvasWidget>();
    }

    struct ClickEvent {
        Vec2I position;
        MouseButton button;
        // True when button down, false when button up
        bool buttonDown;
    };

    struct KeyEvent {
        Key key;
        // True when key down, false when key up
        bool keyDown;
    };

    unsigned maximumEventBuffer{16};

    CanvasWidget(ConstructionKey, GuiContext& context);
    [[nodiscard]] static std::expected<std::shared_ptr<CanvasWidget>, StarException>
    create(GuiContext& context);

    void set_capture_mouse_events(bool captureMouse);
    void set_capture_keyboard_events(bool captureKeyboard);
    void set_ignore_interface_scale(bool ignoreInterfaceScale);
    bool ignore_interface_scale() const;

    // Returns mouse position relative to the lower left of the drawing region.
    Vec2I mouse_position() const;

    // Pulls recent click events relative to the lower left of the drawing
    // region, if configured to capture mouse events
    List<ClickEvent> pull_click_events();

    // Pulls recent key events captured by this Canvas, if configured to capture
    // key events.
    List<KeyEvent> pull_key_events();

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;
    [[nodiscard]] std::expected<KeyboardCaptureMode, StarException>
    keyboard_capture_mode() const override;

    // Call before drawing to clear old draw data.
    void clear();

    // Clips use the same Canvas-local units and scaling as draw commands.
    void push_clip_rect(RectF const& rect);
    [[nodiscard]] std::expected<void, StarException> pop_clip_rect();

    void draw_image(String texName, Vec2F const& position, float scale = 1.0f,
                    Vec4B const& color = Vec4B::filled(255));
    void draw_image_rect(String texName, RectF const& texCoords, RectF const& screenCoords,
                         Vec4B const& color);
    void draw_image_centered(String texName, Vec2F const& position, float scale = 1.0f,
                             Vec4B const& color = Vec4B::filled(255));

    void draw_drawable(Drawable drawable, Vec2F const& screenPos, float scale = 1,
                       Vec2F const& translation = Vec2F(), float finalScale = 1);
    void reserve_drawables(std::size_t count);
    void draw_drawables(List<Drawable> drawables, Vec2F const& screenPos, float scale = 1,
                        Vec2F const& translation = Vec2F(), float finalScale = 1);

    // Draw an image whose texture is applied over the entire screen rect in a
    // tiled manner, so that it wraps in X and Y.
    void draw_tiled_image(String texName, float textureScale, Vec2D const& offset,
                          RectF const& screenCoords, Vec4B const& color = Vec4B::filled(255));

    void draw_line(Vec2F const& begin, Vec2F const& end, Vec4B const& color = Vec4B::filled(255),
                   float lineWidth = 1.0f);
    void draw_rect(RectF const& coords, Vec4B const& color = Vec4B::filled(255));
    void draw_poly(PolyF poly, Vec4B const& color = Vec4B::filled(255), float lineWidth = 1.0f);
    void draw_triangles(TriangleList triangles, Vec4B const& color = Vec4B::filled(255));

    void draw_text(String s, TextPositioning position, TextStyle style);
    // Returns layout bounds in Canvas-local units without queuing a draw operation.
    [[nodiscard]] std::expected<RectF, StarException>
    measure_text(String const& s, TextPositioning const& position, TextStyle const& style) const;
protected:
    [[nodiscard]] std::expected<void, StarException> render_impl() override;
private:
    [[nodiscard]] std::expected<void, StarException>
    render_image_(Vec2F const& renderingOffset, AssetPath const& texName, Vec2F const& position,
                  float scale, Vec4B const& color, bool centered, float interfaceScale);
    [[nodiscard]] std::expected<void, StarException>
    render_image_rect_(Vec2F const& renderingOffset, AssetPath const& texName,
                       RectF const& texCoords, RectF const& screenCoords, Vec4B const& color,
                       float interfaceScale);
    [[nodiscard]] std::expected<void, StarException>
    render_tiled_image_(Vec2F const& renderingOffset, AssetPath const& texName, float textureScale,
                        Vec2D const& offset, RectF const& screenCoords, Vec4B const& color,
                        float interfaceScale);
    [[nodiscard]] std::expected<void, StarException> render_text_(Vec2F const& renderingOffset,
                                                                  String const& s,
                                                                  TextPositioning const& position,
                                                                  TextStyle const& style);

    bool ignoreInterfaceScale_{};
    bool captureKeyboard_{};
    bool captureMouse_{};
    Vec2I mousePosition_{};
    List<ClickEvent> clickEvents_;
    List<KeyEvent> keyEvents_;

    struct RectOp {
        RectF coords;
        Vec4B color;
    };
    struct ImageOp {
        AssetPath image;
        Vec2F position;
        float scale;
        Vec4B color;
        bool centered;
    };
    struct ImageRectOp {
        AssetPath image;
        RectF texCoords;
        RectF screenCoords;
        Vec4B color;
    };
    struct DrawableOp {
        Drawable drawable;
        Vec2F screenPos;

        DrawableOp(Drawable&& source, Vec2F const& position, float scale, Vec2F const& translation,
                   float finalScale);
    };
    struct TiledImageOp {
        AssetPath image;
        float textureScale;
        Vec2D offset;
        RectF screenCoords;
        Vec4B color;
    };
    struct LineOp {
        Vec2F begin;
        Vec2F end;
        Vec4B color;
        float width;
    };
    struct PolyOp {
        PolyF poly;
        Vec4B color;
        float width;
    };
    struct TrianglesOp {
        TriangleList triangles;
        Vec4B color;
    };
    struct TextOp {
        String text;
        TextPositioning position;
        TextStyle style;
    };
    struct PushClipOp {
        RectF rect;
        std::optional<std::size_t> parent;
    };
    struct PopClipOp {
        std::optional<RectF> rect;
    };

    using RenderOp = std::variant<RectOp, ImageOp, ImageRectOp, DrawableOp, TiledImageOp, LineOp,
                                  PolyOp, TrianglesOp, TextOp, PushClipOp, PopClipOp>;
    List<RenderOp> renderOps_;
    std::optional<std::size_t> clipHead_;

    // Only untextured geometry can be replayed without consulting live asset and clip state.
    struct GeometryRun {
        std::size_t firstOp;
        std::size_t endOp;
        std::size_t firstPrimitive;
        std::size_t endPrimitive;
    };
    List<GeometryRun> runs_;
    List<RenderPrimitive> geometry_;
    Vec2F replayOffset_{};
    float replayScale_{};
    std::size_t replayedOps_{};
    std::size_t recordedOps_{};
};

}  // namespace Star

export module star.canvas_widget;

export namespace Star {
using ::Star::CanvasWidget;
}
