module;
import std;
import star.format;
import star.json;
import star.string;
import star.list;
import star.image;
import star.renderer;
import star.resource_budget;
import star.main_thread_dispatcher;
import star.vector;
import star.matrix3;
import star.rect;

namespace Star {
struct ThreadedRendererState;

// Worker-owned Renderer frontend. Only consumeFrame/releaseResources run on the
// native-backend main thread. The caller acknowledges presentation before retire and
// must not start another preparation before that acknowledgment.
//
// Resource creation, native draw parameters and drawing report acceptance into
// the ordered stream. Their first backend failure is retained as an owned
// StarException and returned by consumeFrame, retire, and subsequent fallible
// frontend calls; no commands except retirement execute after that failure.
// Config/shader loading, scriptable setters, MSAA, float buffers and output
// settings are synchronous barriers: recoverable errors return to the caller.
// Shader getters return no value if the backend is released or a pending frame
// prevents the ordered barrier. Otherwise they return the backend result,
// retaining any preceding asynchronous error for the fallible channel.
class ThreadedRenderer final : public Renderer {
public:
    struct FrameTicket {
        std::uint64_t generation = 0;
        unsigned slot = 0;
        bool operator==(FrameTicket const&) const = default;
    };

    ThreadedRenderer(std::shared_ptr<NativeRenderer> backend, MainThreadDispatcher& dispatcher);
    ~ThreadedRenderer() override;
    ThreadedRenderer(ThreadedRenderer const&) = delete;
    ThreadedRenderer& operator=(ThreadedRenderer const&) = delete;

    // Main may certify that Begin will not rebuild targets after the last
    // presentation and display settings changes. Queued resizes take precedence.
    [[nodiscard]] std::expected<void, StarException> start_frame(bool surfaceStable = false);
    [[nodiscard]] std::expected<void, StarException> finish_frame();
    FrameTicket frame_ticket() const;
    [[nodiscard]] std::expected<void, StarException> consume_frame(FrameTicket ticket);
    [[nodiscard]] std::expected<void, StarException> retire(FrameTicket ticket);
    // Ordered synchronous barrier; main must service it after any pending swap.
    // Also called by the worker on every exit path, before joining.
    [[nodiscard]] std::expected<void, StarException> drain();
    // Main only, worker paused after final drain, before Application/Root dies.
    // Clears every native owner/backend reference even after a device error.
    [[nodiscard]] std::expected<void, StarException> release_resources();
    [[nodiscard]] std::expected<void, StarException> set_screen_size(Vec2U size);

    Vec2U screen_size() const override;
    std::uint64_t surface_effect_revision() const override;
    [[nodiscard]] std::expected<void, StarException>
    set_resource_budget(ResourceBudget const& budget,
                        std::shared_ptr<ResourceLedger> ledger) override;
    [[nodiscard]] std::expected<void, StarException> load_config(Json const& config) override;
    [[nodiscard]] std::expected<void, StarException>
    load_effect_config(String const& name, Json const& config,
                       StringMap<String> const& shaders) override;
    [[nodiscard]] std::expected<void, StarException>
    set_effect_parameter(String const& name, RenderEffectParameter const& value) override;
    [[nodiscard]] std::expected<void, StarException>
    set_effect_scriptable_parameter(String const& effect, String const& name,
                                    RenderEffectParameter const& value) override;
    std::optional<RenderEffectParameter>
    get_effect_scriptable_parameter(String const& effect, String const& name) override;
    [[nodiscard]] std::expected<void, StarException>
    set_effect_texture(String const& name, ImageView const& image) override;
    [[nodiscard]] std::expected<bool, StarException>
    switch_effect_config(String const& name) override;
    [[nodiscard]] std::expected<void, StarException>
    set_scissor_rect(std::optional<RectI> const& rect) override;
    std::optional<RectI> scissor_rect() const override;
    [[nodiscard]] std::expected<TexturePtr, StarException>
    create_texture(Image const& image, TextureAddressing addressing = TextureAddressing::Clamp,
                   TextureFiltering filtering = TextureFiltering::Nearest) override;
    void set_size_limit_enabled(bool enabled) override;
    void set_multi_texturing_enabled(bool enabled) override;
    [[nodiscard]] std::expected<void, StarException> set_multi_sampling(unsigned samples) override;
    [[nodiscard]] std::expected<void, StarException> set_main_hdr(bool enabled) override;
    [[nodiscard]] std::expected<void, StarException> set_frame_settings(unsigned samples,
                                                                        bool hdr) override;
    [[nodiscard]] std::expected<void, StarException>
    set_output_settings(RenderOutputSettings const& settings) override;
    [[nodiscard]] std::expected<std::shared_ptr<TextureGroup>, StarException>
    create_texture_group(TextureGroupSize size = TextureGroupSize::Medium,
                         TextureFiltering filtering = TextureFiltering::Nearest) override;
    [[nodiscard]] std::expected<std::shared_ptr<RenderBuffer>, StarException>
    create_render_buffer() override;
    List<RenderPrimitive>& immediate_primitives() override;
    void render(RenderPrimitive primitive) override;
    std::expected<void, StarException> render_embers(std::span<EmberPose const> poses, Vec2F center,
                                                     float scale, float pixelRatio) override;
    std::expected<void, StarException> render_terrain_bounce(unsigned dirtyMask) override;
    [[nodiscard]] std::expected<void, StarException>
    render_buffer(std::shared_ptr<RenderBuffer> const& buffer,
                  Mat3F const& transform = Mat3F::identity()) override;
    [[nodiscard]] std::expected<void, StarException>
    flush(Mat3F const& transform = Mat3F::identity()) override;
private:
    std::expected<void, StarException> publish_texture(String const&, ImageView const&) override;
    std::shared_ptr<ThreadedRendererState> state_;
};
}  // namespace Star

export module star.threaded_renderer;
export namespace Star {
using ::Star::ThreadedRenderer;
}
