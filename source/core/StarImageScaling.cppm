module;

import std;
import star.format;
import star.interpolation;
import star.vector;
import star.image;
import star.rect;

export module star.image_scaling;

export namespace Star {

// Native resampling keeps exact dimensions and sample positions. Textual
// directives retain historical binary32 geometry and filtering for sprites.
enum class ImageScaleExtent { Exact, LegacyDirective };

// Half-up extents, with a minimum of one pixel per axis. This validates
// coordinates, not the full image's storage.
[[nodiscard]] std::expected<Vec2U, StarException>
scaled_image_size(Vec2U const& source_size, Vec2F const& scale,
                  ImageScaleExtent extent = ImageScaleExtent::Exact);
// Sample at the absolute destination coordinate divided by scale. Nearest
// rounds half up; interpolated channels clamp and truncate, independently of
// alpha. Zero scale samples coordinate zero.
[[nodiscard]] std::expected<Image, StarException>
scale_nearest(Image const& src_image, Vec2F const& scale,
              ImageScaleExtent extent = ImageScaleExtent::Exact);
[[nodiscard]] std::expected<Image, StarException>
scale_bilinear(Image const& src_image, Vec2F const& scale,
               ImageScaleExtent extent = ImageScaleExtent::Exact);
[[nodiscard]] std::expected<Image, StarException>
scale_bicubic(Image const& src_image, Vec2F const& scale,
              ImageScaleExtent extent = ImageScaleExtent::Exact);

// Compute only a window of the scaled image, byte-equivalent to scaling then
// sub_image(). Empty windows are allowed; invalid windows return an error.
bool scaled_crop_fits(Image const& src_image, Vec2F const& scale, RectI const& window,
                      ImageScaleExtent extent = ImageScaleExtent::Exact);
[[nodiscard]] std::expected<Image, StarException>
scale_nearest_cropped(Image const& src_image, Vec2F const& scale, RectI const& window,
                      ImageScaleExtent extent = ImageScaleExtent::Exact);
[[nodiscard]] std::expected<Image, StarException>
scale_bilinear_cropped(Image const& src_image, Vec2F const& scale, RectI const& window,
                       ImageScaleExtent extent = ImageScaleExtent::Exact);
}  // namespace Star

namespace Star {

// Decode the exact binary32 value; even subnormal scales remain distinct from
// zero when the surrounding process has flush-to-zero enabled.
struct BinaryImageScale {
    std::uint32_t significand = 0;
    int exponent = 0;

    explicit BinaryImageScale(float scale) {
        auto bits = std::bit_cast<std::uint32_t>(scale) & 0x7fffffffu;
        auto biased = static_cast<int>(bits >> 23);
        significand = (bits & 0x007fffffu) | (biased == 0 ? 0u : 0x00800000u);
        if (significand != 0) {
            auto trailing_zeros = std::countr_zero(significand);
            significand >>= trailing_zeros;
            exponent = std::max(biased, 1) - 150 + trailing_zeros;
        }
    }
};

// Below this bound binary32 still has at least half-pixel resolution.
static constexpr unsigned legacy_extent_limit = 1u << 23;

std::expected<Vec2U, StarException> scaled_image_size(Vec2U const& source_size, Vec2F const& scale,
                                                      ImageScaleExtent extent) {
    constexpr auto max_extent = std::numeric_limits<unsigned>::max();
    static_assert(std::numeric_limits<unsigned>::digits == 32);
    Vec2U size;
    for (unsigned axis = 0; axis < 2; ++axis) {
        auto bits = std::bit_cast<std::uint32_t>(scale[axis]);
        if ((bits & 0x7fffffffu) >= 0x7f800000u || bits > 0x80000000u)
            return std::unexpected(ImageException("image scale must be finite and nonnegative"));

        if (extent == ImageScaleExtent::LegacyDirective &&
            source_size[axis] < legacy_extent_limit) {
            float product = static_cast<float>(source_size[axis]) * scale[axis];
            if (product < legacy_extent_limit) {
                size[axis] = std::max(static_cast<unsigned>(std::round(product)), 1u);
                continue;
            }
        }

        BinaryImageScale factor(scale[axis]);
        // Up to 56 significant bits: binary64 multiplication alone can round
        // across a half-integer before the requested half-up rounding.
        auto product = std::uint64_t(source_size[axis]) * factor.significand;
        std::uint64_t rounded = 0;
        if (product != 0) {
            if (factor.exponent >= 0) {
                if (factor.exponent >= 32 || product > (max_extent >> factor.exponent))
                    return std::unexpected(
                        ImageException("scaled image extent exceeds the coordinate range"));
                rounded = product << factor.exponent;
            } else {
                auto shift = -factor.exponent;
                if (shift < 64)
                    rounded = (product + (std::uint64_t{1} << (shift - 1))) >> shift;
            }
        }
        if (rounded > max_extent)
            return std::unexpected(
                ImageException("scaled image extent exceeds the coordinate range"));
        size[axis] = std::max(static_cast<unsigned>(rounded), 1u);
    }
    return size;
}

static bool legacy_sampling(ImageScaleExtent extent, Vec2U const& source_size,
                            Vec2U const& scaled_size) {
    // Base the choice on the full scaled layout, not on a particular window,
    // so a fused crop cannot change the sampling arithmetic.
    return extent == ImageScaleExtent::LegacyDirective && source_size[0] < legacy_extent_limit &&
           source_size[1] < legacy_extent_limit && scaled_size[0] < legacy_extent_limit &&
           scaled_size[1] < legacy_extent_limit;
}

static bool crop_fits(Vec2U const& size, RectI const& window) {
    // Do not subtract malformed signed rectangle endpoints.
    for (unsigned axis = 0; axis < 2; ++axis) {
        if (window.min()[axis] < 0 || window.max()[axis] < window.min()[axis] ||
            static_cast<unsigned>(window.max()[axis]) > size[axis])
            return false;
    }
    return true;
}

struct SamplePosition {
    unsigned index;
    unsigned remainder;
};

class SamplingAxis {
public:
    // Nonempty source axis with a factor accepted by scaled_image_size().
    SamplingAxis(float scale, unsigned extent) : m_last(extent - 1) {
        BinaryImageScale factor(scale);
        if (factor.significand == 0)
            return;
        // Coordinate = (destination position << shift) / denominator.
        // A positive exponent fits here because even a one-pixel source must
        // have a representable scaled extent.
        m_denominator =
            factor.exponent < 0 ? factor.significand : factor.significand << factor.exponent;
        m_shift = std::max(-factor.exponent, 0);
        auto limit = std::uint64_t(m_last) * m_denominator;
        m_last_position = m_shift < 64 ? limit >> m_shift : 0;
    }

    unsigned denominator() const {
        return m_denominator;
    }

    SamplePosition sample(unsigned position) const {
        if (position == 0)
            return {};
        // All taps at or beyond the last source index equal that edge. Check
        // the boundary before shifting; the remaining numerator fits uint64_t.
        if (position > m_last_position)
            return {m_last, 0};
        auto numerator = std::uint64_t(position) << m_shift;
        return {static_cast<unsigned>(numerator / m_denominator),
                static_cast<unsigned>(numerator % m_denominator)};
    }

    unsigned nearest(unsigned position) const {
        auto [index, remainder] = sample(position);
        return index + (std::uint64_t(remainder) * 2 >= m_denominator);
    }
private:
    unsigned m_last;
    unsigned m_denominator = 1;
    int m_shift = 0;
    std::uint64_t m_last_position = 0;
};

static float directive_coordinate(unsigned position, float scale) {
    // A reciprocal estimate can put even 1 / 1 below the next pixel.
    // Round the division to binary32, not the reciprocal or an exact ratio.
    return position == 0 || scale == 0.0f ? 0.0f : static_cast<float>(position) / scale;
}

static std::expected<Image, StarException> nearest_window(Image const& src_image,
                                                          Vec2F const& scale, Vec2U const& offset,
                                                          Vec2U const& dest_size, bool legacy) {
    auto bytes = Image::size_bytes(dest_size, src_image.pixel_format());
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    auto src_size = src_image.size();
    auto bpp = src_image.bytes_per_pixel();
    // Empty sources and float formats retain the zeroed result of the legacy
    // byte setter (a no-op for float storage); do not sample or copy them.
    if (bpp > 4 || src_image.empty() || dest_size[0] == 0 || dest_size[1] == 0)
        return Image(dest_size, src_image.pixel_format());

    auto sample_window = [&](auto nearest) {
        auto dest_image = Image::for_overwrite(dest_size, src_image.pixel_format());
        std::vector<std::size_t> columns(dest_size[0]);
        for (unsigned x = 0; x < dest_size[0]; ++x)
            columns[x] = std::size_t(nearest(0, offset[0] + x)) * bpp;

        auto source = src_image.span();
        auto destination = dest_image.span();
        std::size_t source_stride = std::size_t(src_size[0]) * bpp;
        std::size_t destination_stride = std::size_t(dest_size[0]) * bpp;
        for (unsigned y = 0; y < dest_size[1]; ++y) {
            auto source_row =
                source.subspan(nearest(1, offset[1] + y) * source_stride, source_stride);
            auto destination_row =
                destination.subspan(std::size_t(y) * destination_stride, destination_stride);
            auto output = destination_row.begin();
            for (auto column : columns)
                output =
                    std::ranges::copy_n(std::next(source_row.begin(), column), bpp, output).out;
        }
        return dest_image;
    };

    if (legacy) {
        return sample_window([&](unsigned axis, unsigned position) {
            return static_cast<unsigned>(
                std::min(std::round(directive_coordinate(position, scale[axis])),
                         static_cast<float>(src_size[axis] - 1)));
        });
    }
    std::array axes{SamplingAxis(scale[0], src_size[0]), SamplingAxis(scale[1], src_size[1])};
    return sample_window(
        [&](unsigned axis, unsigned position) { return axes[axis].nearest(position); });
}

template <std::size_t sample_count>
concept interpolation_samples = sample_count == 2 || sample_count == 4;

template <std::size_t sample_count>
requires interpolation_samples<sample_count>
struct AxisSamples {
    std::array<std::size_t, sample_count> indices;
    std::array<double, sample_count> weights;
};

template <std::size_t sample_count>
requires interpolation_samples<sample_count>
static AxisSamples<sample_count> interpolation_axis(SamplingAxis const& axis, unsigned position,
                                                    unsigned extent, std::size_t stride) {
    auto [index, remainder] = axis.sample(position);
    AxisSamples<sample_count> samples;
    for (std::size_t tap = 0; tap < sample_count; ++tap)
        samples.indices[tap] = (index + std::min(tap, std::size_t(extent - 1 - index))) * stride;

    // Keep the weights unnormalized until both axes have been evaluated. With
    // small denominators their products and sums stay exact even when the
    // normalized weights would be repeating binary fractions.
    double d = axis.denominator(), n = remainder, rest = d - n;
    if constexpr (sample_count == 2) {
        samples.weights = {rest, n};
    } else {
        // Catmull–Rom, evaluated on floor..floor+3, divided by 2*d^3.
        double dd = d * d, dn = d * n, nn = n * n;
        samples.weights = {-n * rest * rest, rest * (2 * dd + 2 * dn - 3 * nn),
                           n * (dd + 4 * dn - 3 * nn), -nn * rest};
    }
    return samples;
}

template <std::size_t sample_count>
static double interpolation_divisor(unsigned denominator) {
    double d = denominator;
    if constexpr (sample_count == 2)
        return d;
    else
        return 2 * (d * d) * d;
}

template <typename Sampler>
concept pixel_sampler = requires(Sampler& sample, std::size_t x, std::size_t y) {
    { sample(x, y) } -> std::same_as<Vec4D>;
};

template <std::size_t sample_count, pixel_sampler Sampler>
requires interpolation_samples<sample_count>
static Vec4B interpolate_pixel(AxisSamples<sample_count> const& column,
                               AxisSamples<sample_count> const& row, double divisor,
                               Sampler&& sample) {
    constexpr std::size_t center = sample_count == 2 ? 0 : 1;
    auto anchor = sample(center, center);
    if (column.weights.back() == 0.0 && row.weights.back() == 0.0)
        return Vec4B(anchor);
    Vec4D weighted_delta;
    if constexpr (sample_count == 2) {
        auto lower = (sample(1, 0) - anchor) * column.weights[1];
        auto upper = (sample(0, 1) - anchor) * column.weights[0] +
                     (sample(1, 1) - anchor) * column.weights[1];
        weighted_delta = lower * row.weights[0] + upper * row.weights[1];
    } else {
        for (std::size_t y = 0; y < sample_count; ++y) {
            Vec4D horizontal;
            for (std::size_t x = 0; x < sample_count; ++x) {
                if (x != center || y != center)
                    horizontal += (sample(x, y) - anchor) * column.weights[x];
            }
            weighted_delta += horizontal * row.weights[y];
        }
    }
    // The integer anchor preserves constants. Floor before adding it back so
    // even a tiny negative delta still truncates to the preceding byte.
    Vec4B result;
    for (std::size_t channel = 0; channel < 4; ++channel) {
        double value = anchor[channel] + std::floor(weighted_delta[channel] / divisor);
        result[channel] = static_cast<std::uint8_t>(std::clamp(value, 0.0, 255.0));
    }
    return result;
}

template <std::size_t sample_count>
struct LegacyAxisSamples {
    std::array<std::size_t, sample_count> indices;
    float fraction;
};

template <std::size_t sample_count>
static LegacyAxisSamples<sample_count> legacy_interpolation_axis(float coordinate, unsigned extent,
                                                                 std::size_t stride) {
    LegacyAxisSamples<sample_count> samples;
    // Keep the fractional phase even at the edge: the historical binary32
    // interpolation of identical taps can still change the truncated byte.
    if (!std::isfinite(coordinate) || coordinate < 0 || coordinate >= legacy_extent_limit) {
        samples.indices.fill(std::size_t(extent - 1) * stride);
        samples.fraction = 0;
        return samples;
    }
    auto integral = static_cast<unsigned>(coordinate);
    samples.fraction = coordinate - static_cast<float>(integral);
    for (std::size_t tap = 0; tap < sample_count; ++tap)
        samples.indices[tap] =
            std::min(std::size_t(integral) + tap, std::size_t(extent - 1)) * stride;
    return samples;
}

template <std::size_t sample_count, typename Sampler>
static Vec4B legacy_interpolate_pixel(float x, float y, Sampler&& sample) {
    if constexpr (sample_count == 2) {
        return Vec4B(
            lerp(y, lerp(x, sample(0, 0), sample(1, 0)), lerp(x, sample(0, 1), sample(1, 1))));
    } else {
        auto a = cubic4(x, sample(0, 0), sample(1, 0), sample(2, 0), sample(3, 0));
        auto b = cubic4(x, sample(0, 1), sample(1, 1), sample(2, 1), sample(3, 1));
        auto c = cubic4(x, sample(0, 2), sample(1, 2), sample(2, 2), sample(3, 2));
        auto d = cubic4(x, sample(0, 3), sample(1, 3), sample(2, 3), sample(3, 3));
        auto result = cubic4(y, a, b, c, d);
        return Vec4B(std::clamp(result[0], 0.0f, 255.0f), std::clamp(result[1], 0.0f, 255.0f),
                     std::clamp(result[2], 0.0f, 255.0f), std::clamp(result[3], 0.0f, 255.0f));
    }
}

template <std::size_t sample_count, typename Channel, typename MakeSamples, typename Interpolate>
static Image interpolate_byte_window(Image const& src_image, Vec2U const& dest_size,
                                     std::size_t bpp, MakeSamples make_samples,
                                     Interpolate interpolate) {
    auto dest_image = Image::for_overwrite(dest_size, src_image.pixel_format());
    using Samples = decltype(make_samples(0, 0, bpp));
    std::vector<Samples> columns(dest_size[0]);
    for (unsigned x = 0; x < dest_size[0]; ++x)
        columns[x] = make_samples(0, x, bpp);

    auto source = src_image.span();
    auto destination = dest_image.span();
    std::size_t source_stride = std::size_t(src_image.width()) * bpp;
    std::size_t destination_stride = std::size_t(dest_size[0]) * bpp;
    for (unsigned y = 0; y < dest_size[1]; ++y) {
        auto row = make_samples(1, y, source_stride);
        std::array<std::span<std::uint8_t const>, sample_count> rows;
        for (std::size_t tap = 0; tap < sample_count; ++tap)
            rows[tap] = source.subspan(row.indices[tap], source_stride);
        auto output = destination.subspan(std::size_t(y) * destination_stride, destination_stride);
        auto destination_pixel = output.begin();
        for (auto const& column : columns) {
            auto pixel = interpolate(column, row, [&](std::size_t sx, std::size_t sy) {
                auto p = std::next(rows[sy].begin(), column.indices[sx]);
                return Vector<Channel, 4>(p[0], p[1], p[2],
                                          bpp == 4 ? p[3]
                                                   : (std::same_as<Channel, float> ? 255 : 0));
            });
            destination_pixel[0] = pixel[0];
            destination_pixel[1] = pixel[1];
            destination_pixel[2] = pixel[2];
            if (bpp == 4)
                destination_pixel[3] = pixel[3];
            std::advance(destination_pixel, bpp);
        }
    }
    return dest_image;
}

template <std::size_t sample_count>
requires interpolation_samples<sample_count>
static std::expected<Image, StarException>
interpolated_window(Image const& src_image, Vec2F const& scale, Vec2U const& offset,
                    Vec2U const& dest_size, bool legacy) {
    auto bytes = Image::size_bytes(dest_size, src_image.pixel_format());
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    auto bpp = src_image.bytes_per_pixel();
    if (bpp > 4 || src_image.empty() || dest_size[0] == 0 || dest_size[1] == 0)
        return Image(dest_size, src_image.pixel_format());

    auto src_size = src_image.size();
    if (legacy) {
        return interpolate_byte_window<sample_count, float>(
            src_image, dest_size, bpp,
            [&](unsigned axis, unsigned position, std::size_t stride) {
                return legacy_interpolation_axis<sample_count>(directive_coordinate(offset[axis] +
                                                                                        position,
                                                                                    scale[axis]),
                                                               src_size[axis], stride);
            },
            [](auto const& column, auto const& row, auto const& sample) {
                return legacy_interpolate_pixel<sample_count>(column.fraction, row.fraction,
                                                              sample);
            });
    }

    std::array axes{SamplingAxis(scale[0], src_size[0]), SamplingAxis(scale[1], src_size[1])};
    auto divisor = interpolation_divisor<sample_count>(axes[0].denominator()) *
                   interpolation_divisor<sample_count>(axes[1].denominator());
    return interpolate_byte_window<sample_count, double>(
        src_image, dest_size, bpp,
        [&](unsigned axis, unsigned position, std::size_t stride) {
            return interpolation_axis<sample_count>(axes[axis], offset[axis] + position,
                                                    src_size[axis], stride);
        },
        [&](auto const& column, auto const& row, auto const& sample) {
            return interpolate_pixel<sample_count>(column, row, divisor, sample);
        });
}

std::expected<Image, StarException> scale_nearest(Image const& src_image, Vec2F const& scale,
                                                  ImageScaleExtent extent) {
    auto size = scaled_image_size(src_image.size(), scale, extent);
    if (!size)
        return std::unexpected(std::move(size.error()));
    return nearest_window(src_image, scale, Vec2U(), *size,
                          legacy_sampling(extent, src_image.size(), *size));
}

std::expected<Image, StarException> scale_bilinear(Image const& src_image, Vec2F const& scale,
                                                   ImageScaleExtent extent) {
    auto size = scaled_image_size(src_image.size(), scale, extent);
    if (!size)
        return std::unexpected(std::move(size.error()));
    return interpolated_window<2>(src_image, scale, Vec2U(), *size,
                                  legacy_sampling(extent, src_image.size(), *size));
}

std::expected<Image, StarException> scale_bicubic(Image const& src_image, Vec2F const& scale,
                                                  ImageScaleExtent extent) {
    auto size = scaled_image_size(src_image.size(), scale, extent);
    if (!size)
        return std::unexpected(std::move(size.error()));
    return interpolated_window<4>(src_image, scale, Vec2U(), *size,
                                  legacy_sampling(extent, src_image.size(), *size));
}

bool scaled_crop_fits(Image const& src_image, Vec2F const& scale, RectI const& window,
                      ImageScaleExtent extent) {
    auto size = scaled_image_size(src_image.size(), scale, extent);
    if (!size || !crop_fits(*size, window))
        return false;
    return Image::size_bytes(Vec2U(window.size()), src_image.pixel_format()).has_value();
}

std::expected<Image, StarException> scale_nearest_cropped(Image const& src_image,
                                                          Vec2F const& scale, RectI const& window,
                                                          ImageScaleExtent extent) {
    auto size = scaled_image_size(src_image.size(), scale, extent);
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (!crop_fits(*size, window))
        return std::unexpected(
            ImageException(Star::format("crop window {} out of scaled image bounds", window)));
    return nearest_window(src_image, scale, Vec2U(window.min()), Vec2U(window.size()),
                          legacy_sampling(extent, src_image.size(), *size));
}

std::expected<Image, StarException> scale_bilinear_cropped(Image const& src_image,
                                                           Vec2F const& scale, RectI const& window,
                                                           ImageScaleExtent extent) {
    auto size = scaled_image_size(src_image.size(), scale, extent);
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (!crop_fits(*size, window))
        return std::unexpected(
            ImageException(Star::format("crop window {} out of scaled image bounds", window)));
    return interpolated_window<2>(src_image, scale, Vec2U(window.min()), Vec2U(window.size()),
                                  legacy_sampling(extent, src_image.size(), *size));
}
}  // namespace Star
