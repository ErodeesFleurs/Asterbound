module;
struct SDL_Window;
struct ImDrawData;
import std;
import star.application;
import star.format;
import star.renderer;
import star.resource_budget;
import star.logging;
import star.json;
import star.string;
import star.list;
import star.image;
import star.rect;
import star.vector;
import star.matrix3;

namespace Star {
// Main-thread native backend. Detached geometry is packed before returning;
// CPU command retirement never implies GPU resource retirement.
class VulkanRenderer final : public NativeRenderer {
public:
    static std::expected<std::shared_ptr<VulkanRenderer>, StarException>
    create(Logger&, SDL_Window&, bool vsync);
    ~VulkanRenderer() override;
    std::expected<void, StarException> initialize_gui();
    void new_gui_frame();
    bool surface_rebuild_pending() const;
    std::expected<bool, StarException> present(ImDrawData&);
    // Opt in before start_frame(). Polling never waits for GPU work; an empty
    // sample means disabled, unavailable or no timed submission completed yet.
    bool gpu_timing_supported() const;
    void set_gpu_timing_enabled(bool enabled);
    std::optional<GpuTimings> const& gpu_timings() const;
    // Presents a finished frame and reads the lower-left RGBA8 region of the
    // game's presentation source, before compositing the ImGui overlay.
    [[nodiscard]] std::expected<Image, StarException> capture_frame(ImDrawData&, Vec2U);
    std::expected<void, StarException> set_v_sync_enabled(bool);
    void shutdown_gui();

    Vec2U screen_size() const override;
    std::uint64_t surface_effect_revision() const override;
    std::expected<void, StarException>
    set_resource_budget(ResourceBudget const&, std::shared_ptr<ResourceLedger>) override;
    std::expected<void, StarException> load_config(Json const&) override;
    std::expected<void, StarException> load_effect_config(String const&, Json const&,
                                                          StringMap<String> const&) override;
    std::expected<void, StarException> set_effect_parameter(String const&,
                                                            RenderEffectParameter const&) override;
    std::expected<void, StarException>
    set_effect_scriptable_parameter(String const&, String const&,
                                    RenderEffectParameter const&) override;
    std::optional<RenderEffectParameter> get_effect_scriptable_parameter(String const&,
                                                                         String const&) override;
    std::expected<void, StarException> set_effect_texture(String const&, ImageView const&) override;
    std::expected<bool, StarException> switch_effect_config(String const&) override;
    std::expected<void, StarException> set_scissor_rect(std::optional<RectI> const&) override;
    std::optional<RectI> scissor_rect() const override;
    std::expected<TexturePtr, StarException> create_texture(Image const&, TextureAddressing,
                                                            TextureFiltering) override;
    void set_size_limit_enabled(bool) override;
    void set_multi_texturing_enabled(bool) override;
    std::expected<void, StarException> set_multi_sampling(unsigned) override;
    std::expected<void, StarException> set_main_hdr(bool) override;
    std::expected<void, StarException> set_output_settings(RenderOutputSettings const&) override;
    std::expected<std::shared_ptr<TextureGroup>, StarException>
        create_texture_group(TextureGroupSize, TextureFiltering) override;
    std::expected<std::shared_ptr<RenderBuffer>, StarException> create_render_buffer() override;
    List<RenderPrimitive>& immediate_primitives() override;
    void render(RenderPrimitive) override;
    std::expected<void, StarException> render_embers(std::span<EmberPose const> poses, Vec2F center,
                                                     float scale, float pixelRatio) override;
    std::expected<void, StarException> render_terrain_bounce(unsigned dirtyMask) override;
    std::expected<void, StarException> append_immediate(DetachedRenderGeometry const&) override;
    std::expected<void, StarException> set_render_buffer(std::shared_ptr<RenderBuffer> const&,
                                                         DetachedRenderGeometry const&) override;
    std::expected<void, StarException> render_buffer(std::shared_ptr<RenderBuffer> const&,
                                                     Mat3F const&) override;
    std::expected<void, StarException> flush(Mat3F const& = Mat3F::identity()) override;
    std::expected<void, StarException> set_screen_size(Vec2U) override;
    std::expected<void, StarException> start_frame() override;
    std::expected<void, StarException> finish_frame() override;
private:
    std::expected<void, StarException> publish_texture(String const&, ImageView const&) override;
    struct State;
    struct FrameCapture;
    std::expected<bool, StarException>
    present_(ImDrawData&, std::optional<std::reference_wrapper<FrameCapture const>>);
    explicit VulkanRenderer(std::unique_ptr<State>);
    std::unique_ptr<State> state_;
};
}  // namespace Star

export module star.renderer_vulkan;
export namespace Star {
using ::Star::VulkanRenderer;
}
