module;
import std;
import star.format;
import star.json;

import star.rect;
import star.image;
import star.color;
import star.list;
import star.vector;
import star.cellular_light_array;
import star.simulation_batches;
import star.thread;

namespace Star {

struct LightmapExceptionTag {
    static constexpr std::string_view name() {
        return "LightmapException";
    }
};
using LightmapException = StarError<LightmapExceptionTag, StarException>;

class Lightmap {
public:
    Lightmap();
    Lightmap(unsigned width, unsigned height);
    Lightmap(Lightmap const& other);
    Lightmap(Lightmap&& other) noexcept;

    Lightmap& operator=(Lightmap const& other);
    Lightmap& operator=(Lightmap&& other) noexcept;

    void swap(Lightmap& other) noexcept;

    operator ImageView() const&;
    operator ImageView() const&& = delete;

    [[nodiscard]] std::expected<void, StarException> set(unsigned x, unsigned y, float v);
    [[nodiscard]] std::expected<void, StarException> set(unsigned x, unsigned y, Vec3F const& v);
    [[nodiscard]] std::expected<void, StarException> add(unsigned x, unsigned y, Vec3F const& v);
    [[nodiscard]] std::expected<Vec3F, StarException> get(unsigned x, unsigned y) const;

    bool empty() const;

    Vec2U size() const;
    unsigned width() const;
    unsigned height() const;
    std::span<float> span() & noexcept;
    std::span<float const> span() const& noexcept;
    std::span<float const> span() const&& = delete;
private:
    friend class CellularLightingCalculator;
    // Only the calculator skips initialization; it overwrites every RGB channel.
    [[nodiscard]] std::expected<void, StarException> resize_for_overwrite_(unsigned width,
                                                                           unsigned height);
    std::size_t channel_count_() const noexcept;

    std::unique_ptr<float[]> data_;
    std::size_t capacity_ = 0;
    unsigned width_;
    unsigned height_;
};

inline std::expected<void, StarException> Lightmap::set(unsigned x, unsigned y, float v) {
    if (x >= width_ || y >= height_)
        return std::unexpected(
            LightmapException(Star::format("[{}, {}] out of range in Lightmap::set", x, y)));
    auto pixels = span().subspan((std::size_t(y) * width_ + x) * 3, 3);
    pixels[0] = pixels[1] = pixels[2] = v;
    return {};
}

inline std::expected<void, StarException> Lightmap::set(unsigned x, unsigned y, Vec3F const& v) {
    if (x >= width_ || y >= height_)
        return std::unexpected(
            LightmapException(Star::format("[{}, {}] out of range in Lightmap::set", x, y)));
    auto pixels = span().subspan((std::size_t(y) * width_ + x) * 3, 3);
    pixels[0] = v.x();
    pixels[1] = v.y();
    pixels[2] = v.z();
    return {};
}

inline std::expected<void, StarException> Lightmap::add(unsigned x, unsigned y, Vec3F const& v) {
    if (x >= width_ || y >= height_)
        return std::unexpected(
            LightmapException(Star::format("[{}, {}] out of range in Lightmap::add", x, y)));
    auto pixels = span().subspan((std::size_t(y) * width_ + x) * 3, 3);
    pixels[0] += v.x();
    pixels[1] += v.y();
    pixels[2] += v.z();
    return {};
}

inline std::expected<Vec3F, StarException> Lightmap::get(unsigned x, unsigned y) const {
    if (x >= width_ || y >= height_)
        return std::unexpected(
            LightmapException(Star::format("[{}, {}] out of range in Lightmap::get", x, y)));
    auto pixels = span().subspan((std::size_t(y) * width_ + x) * 3, 3);
    return Vec3F(pixels[0], pixels[1], pixels[2]);
}

inline bool Lightmap::empty() const {
    return width_ == 0 || height_ == 0;
}

inline Vec2U Lightmap::size() const {
    return {width_, height_};
}

inline unsigned Lightmap::width() const {
    return width_;
}

inline unsigned Lightmap::height() const {
    return height_;
}

inline std::span<float> Lightmap::span() & noexcept {
    return {data_.get(), channel_count_()};
}

inline std::span<float const> Lightmap::span() const& noexcept {
    return {data_.get(), channel_count_()};
}

inline std::size_t Lightmap::channel_count_() const noexcept {
    return std::size_t(width_) * height_ * 3;
}

// Produce lighting values from an integral cellular grid.  Allows for floating
// positional point and cellular light sources, as well as pre-lighting cells
// individually.
class CellularLightingCalculator {
public:
    explicit CellularLightingCalculator();
    explicit CellularLightingCalculator(bool monochrome);

    using Cell = ColoredCellularLightArray::Cell;

    // Apply configuration and begin calculation atomically. assetConfig is the raw
    // JSON from assets; newLighting determines pointAdditive. Cache compares both.
    // On begin region failure, old array and regions remain valid for retry.
    [[nodiscard]] std::expected<void, StarException>
    begin(RectI const& queryRegion, bool monochrome, Json const& assetConfig, bool newLighting);

    [[nodiscard]] std::expected<void, StarException> set_parameters(Json const& config);

    LightParameters const& parameters() const {
        return std::visit([](auto const& array)
                              -> LightParameters const& { return array.parameters_; },
                          lightArray_);
    }

    // Begin calculation with previously configured parameters and mode.
    [[nodiscard]] std::expected<void, StarException> begin(RectI const& queryRegion);

    // Once begin is called, this will return the region that could possibly
    // affect the target calculation region.  All lighting values should be set
    // for the given calculation region before calling 'calculate'.
    RectI calculation_region() const;

    std::size_t base_index_for(Vec2I const& position);

    void set_cell_index(std::size_t cellIndex, Vec3F const& light, bool obstacle);

    void add_spread_light_local(Vec2F const& localPosition, Vec3F const& light);
    void add_point_light_local(Vec2F const& localPosition, Vec3F const& light, float beam,
                               float beamAngle, float beamAmbience, bool asSpread = false);
    void add_spread_light(Vec2F const& position, Vec3F const& light);
    void add_point_light(Vec2F const& position, Vec3F const& light, float beam, float beamAngle,
                         float beamAmbience, bool asSpread = false);

    // Finish the calculation, and put the resulting color data in the given
    // output image.  The image will be reset to the size of the region given in
    // the call to 'begin', and formatted as RGB24.
    void calculate(Image& output);
    // Same as above, but the color data in a float buffer instead.
    [[nodiscard]] std::expected<void, StarException> calculate(Lightmap& output);

    // One cache per presentation pipeline, not per rotating input or output.
    // A cache never borrows the calculator, worker pool or a published image.
    class Cache {
        friend class CellularLightingCalculator;
        template <typename Array>
        struct State {
            struct Sources {
                std::vector<typename Array::PointPlan> plans;
                // Ordered source indices per tile, [offsets[i], offsets[i+1]).
                std::vector<std::uint32_t> offsets;
                std::vector<std::uint32_t> indices;
            };
            Sources previous;
            Sources current;
            std::vector<std::size_t> dirty;
            std::vector<typename Array::LightValue> seeds;
            std::vector<std::uint8_t> obstacles;
            std::vector<typename Array::LightValue> spread;
        };
        std::variant<State<ColoredCellularLightArray>, State<ScalarCellularLightArray>> state_;
        std::optional<LightParameters> parameters_;
        RectI query_;
        RectI region_;
        float limit_ = 0;
        Lightmap result_;
    };

    struct Work {
        bool reusedSpread = false;
        std::size_t updatedPixels = 0;
        std::size_t pointCandidates = 0;
        std::size_t partitions = 0;
    };
    [[nodiscard]] std::expected<Work, StarException> calculate(Lightmap& output, Cache& cache,
                                                               SimulationBatches batches);
private:
    struct CachedConfiguration {
        bool monochrome;
        Json assetConfig;
        bool pointAdditive;
    };
    std::optional<CachedConfiguration> configuration_;
    std::optional<float> brightnessLimit_;
    using LightArray = std::variant<ColoredCellularLightArray, ScalarCellularLightArray>;
    LightArray lightArray_;
    RectI queryRegion_;
    RectI calculationRegion_;
};
// Produce light intensity values using the same algorithm as
// CellularLightingCalculator.  Only calculates a single point at a time, and
// uses scalar lights with no color calculation.
class CellularLightIntensityCalculator {
public:
    using Cell = ScalarCellularLightArray::Cell;

    [[nodiscard]] std::expected<void, StarException> set_parameters(Json const& config);

    [[nodiscard]] std::expected<void, StarException> begin(Vec2F const& queryPosition);

    RectI calculation_region() const;

    void set_cell(Vec2I const& position, Cell const& cell);
    void set_cell_column(Vec2I const& position, std::span<Cell const> cells);

    void add_spread_light(Vec2F const& position, float light);
    void add_point_light(Vec2F const& position, float light, float beam, float beamAngle,
                         float beamAmbience);

    float calculate();
private:
    ScalarCellularLightArray lightArray_;
    Vec2F queryWeights_;
    RectI queryRegion_;
    RectI calculationRegion_;
};

inline std::size_t CellularLightingCalculator::base_index_for(Vec2I const& position) {
    return std::size_t(position[0] - calculationRegion_.x_min()) * calculationRegion_.height() +
           (position[1] - calculationRegion_.y_min());
}

inline void CellularLightingCalculator::set_cell_index(std::size_t cellIndex, Vec3F const& light,
                                                       bool obstacle) {
    if (std::holds_alternative<ScalarCellularLightArray>(lightArray_)) {
#if defined(__clang__)
#pragma clang fp reassociate(off)
#endif
        // Preserve the channel grouping and reciprocal used by the native monochrome gather.
        float intensity = ((light[0] + light[2]) + light[1]) * (1.0f / 3.0f);
        std::get<ScalarCellularLightArray>(lightArray_).cell_at_index(cellIndex) =
            ScalarCellularLightArray::Cell{.light = intensity, .obstacle = obstacle};
    } else {
        std::get<ColoredCellularLightArray>(lightArray_).cell_at_index(cellIndex) =
            ColoredCellularLightArray::Cell{.light = light, .obstacle = obstacle};
    }
}

}  // namespace Star

export module star.cellular_lighting;

export namespace Star {
using ::Star::LightmapExceptionTag;
using ::Star::LightmapException;
using ::Star::Lightmap;
using ::Star::CellularLightingCalculator;
using ::Star::CellularLightIntensityCalculator;
}  // namespace Star
