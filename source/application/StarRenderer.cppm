module;
import std;
import star.format;
import star.json;
import star.string;
import star.list;

import star.image;
import star.resource_budget;
import star.bi_map;
import star.ref_ptr;
import star.type_identity;

import star.vector;
import star.matrix3;
import star.rect;
namespace Star {

struct RendererExceptionTag {
    static constexpr std::string_view name() {
        return "RendererException";
    }
};
using RendererException = StarError<RendererExceptionTag, StarException>;

// Only authored effect incompatibilities are recoverable. Never tag device,
// allocation, synchronization or compiler infrastructure failures this way.
struct ShaderIncompatibleTag {
    static constexpr std::string_view name() {
        return "ShaderIncompatible";
    }
};
using ShaderIncompatible = StarError<ShaderIncompatibleTag, RendererException>;

// The backend guarantees that the previously selected output is still usable.
struct OutputPreferenceRejectedTag {
    static constexpr std::string_view name() {
        return "OutputPreferenceRejected";
    }
};
using OutputPreferenceRejected = StarError<OutputPreferenceRejectedTag, RendererException>;

// FNV-1a-64 of legacy GLSL bytes, treating CRLF as LF without changing other bytes.
std::uint64_t legacy_shader_source_fingerprint(std::string_view source) noexcept;

class Texture;
using TexturePtr = RefPtr<Texture>;

enum class TextureAddressing { Clamp, Wrap };
inline constexpr auto TEXTURE_ADDRESSING_NAMES =
    sorted_enum_names(std::to_array<std::pair<TextureAddressing, std::string_view>>(
        {{TextureAddressing::Clamp, "Clamp"}, {TextureAddressing::Wrap, "Wrap"}}));

enum class TextureFiltering { Nearest, Linear };
inline constexpr auto TEXTURE_FILTERING_NAMES =
    sorted_enum_names(std::to_array<std::pair<TextureFiltering, std::string_view>>(
        {{TextureFiltering::Nearest, "Nearest"}, {TextureFiltering::Linear, "Linear"}}));

// Medium is the maximum guaranteed texture group size
// Where a Medium sized texture group is expected to fill a single page Large can be used,
// but is not guaranteed to be supported by all systems.
// Where Large sized textures are not supported, a Medium one is used
enum class TextureGroupSize { Small, Medium, Large };

// Both screen coordinates and texture coordinates are in pixels from the
// bottom left to top right.
struct RenderVertex {
    // World image draws use the sign for lighting and this reserved magnitude
    // for emission. The detached vertex payload needs no additional field.
    static constexpr float EMISSIVE_MAGNITUDE = 2.0f;

    Vec2F screenCoordinate;
    Vec2F textureCoordinate;
    Vec4B color;
    float param1;
};

class RenderTriangle {
public:
    RenderTriangle() = default;
    RenderTriangle(Vec2F posA, Vec2F posB, Vec2F posC, Vec4B color = Vec4B::filled(255),
                   float param1 = 0.0f);

    TexturePtr texture;
    RenderVertex a, b, c;
};

class RenderQuad {
public:
    RenderQuad() = default;
    RenderQuad(Vec2F posA, Vec2F posB, Vec2F posC, Vec2F posD, Vec4B color = Vec4B::filled(255),
               float param1 = 0.0f);
    RenderQuad(TexturePtr tex, Vec2F minScreen, float textureScale = 1.0f,
               Vec4B color = Vec4B::filled(255), float param1 = 0.0f);
    RenderQuad(TexturePtr tex, RectF const& screenCoords, Vec4B color = Vec4B::filled(255),
               float param1 = 0.0f);
    RenderQuad(TexturePtr tex, Vec2F posA, Vec2F uvA, Vec2F posB, Vec2F uvB, Vec2F posC, Vec2F uvC,
               Vec2F posD, Vec2F uvD, Vec4B color = Vec4B::filled(255), float param1 = 0.0f);
    RenderQuad(TexturePtr tex, RenderVertex vA, RenderVertex vB, RenderVertex vC, RenderVertex vD);
    RenderQuad(RectF const& rect, Vec4B color = Vec4B::filled(255), float param1 = 0.0f);

    TexturePtr texture;
    RenderVertex a, b, c, d;
private:
    void set_textured_rectangle_(Vec2F screenA, Vec2F screenC, Vec2F textureSize, Vec4B color,
                                 float param1);
};

class RenderPoly {
public:
    RenderPoly() = default;

    TexturePtr texture;
    List<RenderVertex> vertexes;
};

RenderQuad render_flat_rect(RectF const& rect, Vec4B color, float param1 = 0.0f);

using RenderPrimitive = std::variant<RenderTriangle, RenderQuad, RenderPoly>;

// Thread transport owns the indexed vertices and numeric texture handles.
// The backend borrows these spans and its main-owned texture table only during
// synchronous packing; none of these references may outlive that call.
struct DetachedRenderPrimitive {
    std::uint64_t texture = 0;
    std::size_t first = 0;
    std::size_t count = 0;
    std::uint8_t kind = 0;  // triangle, quad, polygon
};
struct DetachedRenderGeometry {
    std::span<DetachedRenderPrimitive const> primitives;
    std::span<RenderVertex const> vertices;
    std::unordered_map<std::uint64_t, TexturePtr> const& textures;
};

class Texture : public RefCounter {
public:
    ~Texture() override = default;

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Texture, RefCounter>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Texture>();
    }

    virtual Vec2U size() const = 0;
    virtual TextureFiltering filtering() const = 0;
    virtual TextureAddressing addressing() const = 0;
};

// Textures may be created individually, or in a texture group.  Textures in
// a texture group will be faster to render when rendered together, and will
// use less texture memory when many small textures are in a common group.
// Texture groups must all have the same texture parameters, and will always
// use clamped texture addressing.
class TextureGroup {
public:
    virtual ~TextureGroup() = default;

    virtual TextureFiltering filtering() const = 0;
    [[nodiscard]] virtual std::expected<TexturePtr, StarException> create(Image const& texture) = 0;
    // Queued renderers can retain immutable asset pixels or take a freshly
    // rasterized bitmap. Borrowed and mutable inputs still require a snapshot.
    [[nodiscard]] virtual std::expected<TexturePtr, StarException>
    create_immutable(std::shared_ptr<Image const> const& image) {
        return create(*image);
    }
    [[nodiscard]] virtual std::expected<TexturePtr, StarException> create_owned(Image&& image) {
        return create(image);
    }
};

// Logical pixel payloads are charged once per cached texture, independently
// of the atlas pages that back them. Only the cache owner updates this object.
class TextureCacheUsage {
public:
    enum class Kind { Texture, Glyph };

    TextureCacheUsage(std::shared_ptr<ResourceLedger> ledger, Kind kind);
    TextureCacheUsage(TextureCacheUsage const&) = delete;
    TextureCacheUsage& operator=(TextureCacheUsage const&) = delete;
    ~TextureCacheUsage();

    void hit() noexcept {
        ++events_.hits;
    }
    void miss() noexcept {
        ++events_.misses;
    }
    std::uint64_t bytes() const noexcept {
        return bytes_;
    }
    // Other caches sharing the same ledger consume the same allowance.
    std::uint64_t allowance(ResourceBudget const& budget) const;
    void retain(std::uint64_t bytes);
    void evict(std::uint64_t bytes);
    // Publish hit counters and removals in bulk at the cleanup boundary.
    void publish();
    void clear();
private:
    ResourceUsage charge_(std::uint64_t bytes) const;

    std::shared_ptr<ResourceLedger> ledger_;
    Kind kind_;
    std::uint64_t bytes_ = 0;
    std::uint64_t published_ = 0;
    ResourceUsage events_;
};

std::uint64_t texture_payload_bytes(Image const& image) noexcept;

class RenderBuffer {
public:
    virtual ~RenderBuffer() = default;

    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<RenderBuffer>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<RenderBuffer>();
    }

    // Transforms the given primitives into a form suitable for the underlying
    // graphics system and stores it for fast replaying.
    [[nodiscard]] virtual std::expected<void, StarException>
    set(List<RenderPrimitive>& primitives) = 0;
};

using RenderEffectParameter = std::variant<float, int, Vec4F, Vec3F, Vec2F, bool>;

enum class RenderOutputMode { Legacy, Sdr, Hdr10 };
inline constexpr auto RENDER_OUTPUT_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<RenderOutputMode, std::string_view>>(
        {{RenderOutputMode::Legacy, "legacy"},
         {RenderOutputMode::Sdr, "sdr"},
         {RenderOutputMode::Hdr10, "hdr10"}}));

struct RenderOutputSettings {
    RenderOutputMode mode = RenderOutputMode::Legacy;
    float exposure = 0;
    float paperWhiteNits = 203;
    float peakNits = 1000;
    bool operator==(RenderOutputSettings const&) const = default;
};

[[nodiscard]] std::expected<void, StarException>
validate_render_output_settings(RenderOutputSettings const& settings);
// Reads the persistent renderOutput/renderExposure/hdrPaperWhite/hdrPeakLuminance
// keys, validating their original numeric values before narrowing to floats.
[[nodiscard]] std::expected<RenderOutputSettings, StarException>
render_output_settings_from_json(Json const& config);
[[nodiscard]] std::expected<double, StarException> validated_render_fps_limit(Json const& value);

class Renderer;

// Only changed preferences are decoded. A malformed field leaves its effective
// value untouched; the four coupled output parameters are one field.
struct RenderPreferences {
    RenderOutputSettings output;
    double fpsLimit = 0;
    bool vsync = true;
    bool worldInterpolation = true;
    bool hdr = true;
    bool antiAliasing = false;
    bool limitTextureAtlasSize = false;
    bool useMultiTexturing = true;
    bool hardwareCursor = true;
    float interfaceScale = 0;
    float zoomLevel = 3;
    float cameraSpeedFactor = 1;
    String outputNotice;

    [[nodiscard]] std::expected<List<std::string_view>, StarException> observe(Json const& config);
    [[nodiscard]] std::expected<void, StarException>
    apply_output(Renderer& renderer, RenderOutputSettings const& requested);
    [[nodiscard]] std::expected<void, StarException> apply_frame_settings(Renderer& renderer);
    void reset_backend() {
        appliedFrameSettings_.reset();
        if (appliedOutput_) {
            appliedOutput_.reset();
            observed_.reset();  // Reconsider a persisted request on a new backend.
        }
    }
private:
    std::shared_ptr<JsonObject const> observed_;
    std::optional<RenderOutputSettings> appliedOutput_;
    std::optional<std::pair<unsigned, bool>> appliedFrameSettings_;
};

// Camera-relative, already wrapped. No simulation payload crosses the renderer boundary.
struct EmberPose {
    Vec2F offset;
    float size;
    Vec4B color;
    std::uint32_t lit;
};

class Renderer {
public:
    virtual ~Renderer() = default;

    virtual Vec2U screen_size() const = 0;

    // Sample before planning a surface pass. A replacement effect, a new set
    // of framebuffer images or a skipped recording invalidates prior results.
    [[nodiscard]] virtual std::uint64_t surface_effect_revision() const {
        return 0;
    }

    // Skipping captures is safe only if all their consumers opt into the same
    // visibility, reflection and direct-light rules.
    [[nodiscard]] bool can_cull_surface_passes(bool water) const {
        return surfaceCulling.world &&
               (!water || (surfaceCulling.reflection && surfaceCulling.water));
    }

    // In addition to the active consumers' culling contract, a partial draw
    // needs an opted-in producer and exclusive, persistent target storage.
    [[nodiscard]] bool can_cache_terrain_pass(bool bounce) const {
        return surfaceCulling.world &&
               (bounce ? surfaceCulling.bounce : surfaceCulling.shadow && surfaceCulling.mask);
    }

    [[nodiscard]] virtual std::expected<void, StarException>
    set_resource_budget(ResourceBudget const& budget, std::shared_ptr<ResourceLedger> ledger) = 0;

    // Begin a new effect generation. A failed reload must not expose old script parameters.
    [[nodiscard]] virtual std::expected<void, StarException> load_config(Json const& config) = 0;

    // Replaces this effect's shader configuration. Loading recompiles the
    // Vulkan shaders, so don't call it every frame.
    [[nodiscard]] virtual std::expected<void, StarException>
    load_effect_config(String const& name, Json const& effectConfig,
                       StringMap<String> const& shaders) = 0;

    // The effect config will specify named parameters and textures which can be
    // set here.
    [[nodiscard]] virtual std::expected<void, StarException>
    set_effect_parameter(String const& parameterName, RenderEffectParameter const& parameter) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_effect_scriptable_parameter(String const& effectName, String const& parameterName,
                                    RenderEffectParameter const& parameter) = 0;
    virtual std::optional<RenderEffectParameter>
    get_effect_scriptable_parameter(String const& effectName, String const& parameterName) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_effect_texture(String const& textureName, ImageView const& image) = 0;
    // Native producers can publish independently of the selected effect.
    [[nodiscard]] std::expected<void, StarException> set_shared_texture(String const& name,
                                                                        ImageView const& image);
    [[nodiscard]] bool shared_texture_scriptable(String const& name) const;
    [[nodiscard]] virtual std::expected<bool, StarException>
    switch_effect_config(String const& name) = 0;

    // Any further rendering will be scissored based on this rect, specified in
    // pixels
    [[nodiscard]] virtual std::expected<void, StarException>
    set_scissor_rect(std::optional<RectI> const& scissorRect) = 0;
    virtual std::optional<RectI> scissor_rect() const = 0;

    [[nodiscard]] virtual std::expected<TexturePtr, StarException>
    create_texture(Image const& texture, TextureAddressing addressing = TextureAddressing::Clamp,
                   TextureFiltering filtering = TextureFiltering::Nearest) = 0;
    virtual void set_size_limit_enabled(bool enabled) = 0;
    virtual void set_multi_texturing_enabled(bool enabled) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_multi_sampling(unsigned multiSampling) = 0;
    [[nodiscard]] virtual std::expected<void, StarException> set_main_hdr(bool enabled) = 0;
    // One ordered barrier for the per-frame pair. Keep an accepted sampling
    // change if HDR fails, and never attempt HDR if sampling failed.
    [[nodiscard]] virtual std::expected<void, StarException> set_frame_settings(unsigned samples,
                                                                                bool hdr) {
        if (auto sampling = set_multi_sampling(samples); !sampling)
            return sampling;
        return set_main_hdr(hdr);
    }
    // Only OutputPreferenceRejected guarantees a usable old output. Other
    // errors, including failed restoration, must reach the renderer boundary.
    [[nodiscard]] virtual std::expected<void, StarException>
    set_output_settings(RenderOutputSettings const& settings) = 0;
    [[nodiscard]] virtual std::expected<std::shared_ptr<TextureGroup>, StarException>
    create_texture_group(TextureGroupSize size = TextureGroupSize::Medium,
                         TextureFiltering filtering = TextureFiltering::Nearest) = 0;
    [[nodiscard]] virtual std::expected<std::shared_ptr<RenderBuffer>, StarException>
    create_render_buffer() = 0;

    virtual List<RenderPrimitive>& immediate_primitives() = 0;
    virtual void render(RenderPrimitive primitive) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    render_embers(std::span<EmberPose const> poses, Vec2F center, float scale, float pixelRatio);
    // The surface graph owns four independent 96x96 direct-light patches.
    // A backend may dispatch the selected patches instead of rasterizing them.
    [[nodiscard]] virtual std::expected<void, StarException>
    render_terrain_bounce(unsigned dirtyMask);
    [[nodiscard]] virtual std::expected<void, StarException>
    render_buffer(std::shared_ptr<RenderBuffer> const& renderBuffer,
                  Mat3F const& transformation = Mat3F::identity()) = 0;

    [[nodiscard]] virtual std::expected<void, StarException>
    flush(Mat3F const& transformation = Mat3F::identity()) = 0;
protected:
    // Only immutable permissions and limits cross the producer boundary, never GPU owners.
    struct TextureRegistry {
        unsigned dimensionLimit = 0;
        std::map<String, bool> scriptable;
    };
    std::shared_ptr<TextureRegistry const> textureRegistry;
    void inherit_texture_registry(Renderer const& backend) {
        textureRegistry = backend.textureRegistry;
    }
    virtual std::expected<void, StarException> publish_texture(String const& name,
                                                               ImageView const& image) = 0;
    struct SurfaceCulling {
        bool world = false;
        bool reflection = false;
        bool water = false;
        bool shadow = false;
        bool bounce = false;
        bool mask = false;
    };
    SurfaceCulling surfaceCulling;

    void inherit_surface_culling(Renderer const& backend) {
        surfaceCulling = backend.surfaceCulling;
    }
};

// Main-owned command consumer. CPU transport retirement does not imply GPU
// completion; the native renderer owns the lifetime of submitted resources.
class NativeRenderer : public Renderer {
public:
    [[nodiscard]] virtual std::expected<void, StarException>
    append_immediate(DetachedRenderGeometry const& geometry) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_render_buffer(std::shared_ptr<RenderBuffer> const& buffer,
                      DetachedRenderGeometry const& geometry) = 0;
    [[nodiscard]] virtual std::expected<void, StarException> set_screen_size(Vec2U size) = 0;
    [[nodiscard]] virtual std::expected<void, StarException> start_frame() = 0;
    [[nodiscard]] virtual std::expected<void, StarException> finish_frame() = 0;
};

}  // namespace Star

export module star.renderer;

export namespace Star {
using ::Star::RendererExceptionTag;
using ::Star::RendererException;
using ::Star::ShaderIncompatible;
using ::Star::OutputPreferenceRejected;
using ::Star::legacy_shader_source_fingerprint;
using ::Star::Texture;
using ::Star::TexturePtr;
using ::Star::TextureGroup;
using ::Star::TextureCacheUsage;
using ::Star::texture_payload_bytes;
using ::Star::RenderBuffer;
using ::Star::Renderer;
using ::Star::NativeRenderer;
using ::Star::TextureAddressing;
using ::Star::TEXTURE_ADDRESSING_NAMES;
using ::Star::TextureFiltering;
using ::Star::TEXTURE_FILTERING_NAMES;
using ::Star::TextureGroupSize;
using ::Star::RenderVertex;
using ::Star::RenderTriangle;
using ::Star::RenderQuad;
using ::Star::RenderPoly;
using ::Star::render_flat_rect;
using ::Star::RenderPrimitive;
using ::Star::DetachedRenderPrimitive;
using ::Star::DetachedRenderGeometry;
using ::Star::RenderEffectParameter;
using ::Star::EmberPose;
using ::Star::RenderOutputMode;
using ::Star::RENDER_OUTPUT_MODE_NAMES;
using ::Star::RenderOutputSettings;
using ::Star::validate_render_output_settings;
using ::Star::render_output_settings_from_json;
using ::Star::validated_render_fps_limit;
using ::Star::RenderPreferences;
}  // namespace Star
