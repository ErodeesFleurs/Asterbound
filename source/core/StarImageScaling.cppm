module;

import std;
import star.format;
import star.vector;
import star.image;
import star.rect;

export module star.image_scaling;

export namespace Star {

// Half-up extents from the supplied binary32 factors, with a minimum of one
// pixel per axis. This validates coordinates, not the full image's storage.
[[nodiscard]] std::expected<Vec2U, StarException> scaled_image_size(Vec2U const& source_size, Vec2F const& scale);
// Sample at the absolute destination coordinate divided by scale. Nearest
// rounds half up; interpolated channels clamp and truncate, independently of
// alpha. Zero scale samples coordinate zero.
[[nodiscard]] std::expected<Image, StarException> scale_nearest(Image const& src_image, Vec2F const& scale);
[[nodiscard]] std::expected<Image, StarException> scale_bilinear(Image const& src_image, Vec2F const& scale);
[[nodiscard]] std::expected<Image, StarException> scale_bicubic(Image const& src_image, Vec2F const& scale);

// Compute only a window of the scaled image, byte-equivalent to scaling then
// sub_image(). Empty windows are allowed; invalid windows return an error.
bool scaled_crop_fits(Image const& src_image, Vec2F const& scale, RectI const& window);
[[nodiscard]] std::expected<Image, StarException> scale_nearest_cropped(Image const& src_image, Vec2F const& scale,
                                                                        RectI const& window);
[[nodiscard]] std::expected<Image, StarException> scale_bilinear_cropped(Image const& src_image, Vec2F const& scale,
                                                                         RectI const& window);
}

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

std::expected<Vec2U, StarException> scaled_image_size(Vec2U const& source_size, Vec2F const& scale) {
  constexpr auto max_extent = std::numeric_limits<unsigned>::max();
  static_assert(std::numeric_limits<unsigned>::digits == 32);
  Vec2U size;
  for (unsigned axis = 0; axis < 2; ++axis) {
    auto bits = std::bit_cast<std::uint32_t>(scale[axis]);
    if ((bits & 0x7fffffffu) >= 0x7f800000u || bits > 0x80000000u)
      return std::unexpected(ImageException("image scale must be finite and nonnegative"));

    BinaryImageScale factor(scale[axis]);
    // Up to 56 significant bits: binary64 multiplication alone can round
    // across a half-integer before the requested half-up rounding.
    auto product = std::uint64_t(source_size[axis]) * factor.significand;
    std::uint64_t rounded = 0;
    if (product != 0) {
      if (factor.exponent >= 0) {
        if (factor.exponent >= 32 || product > (max_extent >> factor.exponent))
          return std::unexpected(ImageException("scaled image extent exceeds the coordinate range"));
        rounded = product << factor.exponent;
      } else {
        auto shift = -factor.exponent;
        if (shift < 64)
          rounded = (product + (std::uint64_t{1} << (shift - 1))) >> shift;
      }
    }
    if (rounded > max_extent)
      return std::unexpected(ImageException("scaled image extent exceeds the coordinate range"));
    size[axis] = std::max(static_cast<unsigned>(rounded), 1u);
  }
  return size;
}

static bool crop_fits(Vec2U const& size, RectI const& window) {
  // Do not subtract malformed signed rectangle endpoints.
  for (unsigned axis = 0; axis < 2; ++axis) {
    if (window.min()[axis] < 0 || window.max()[axis] < window.min()[axis]
        || static_cast<unsigned>(window.max()[axis]) > size[axis])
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
    m_denominator = factor.exponent < 0 ? factor.significand : factor.significand << factor.exponent;
    m_shift = std::max(-factor.exponent, 0);
    auto limit = std::uint64_t(m_last) * m_denominator;
    m_last_position = m_shift < 64 ? limit >> m_shift : 0;
  }

  unsigned denominator() const { return m_denominator; }

  SamplePosition sample(unsigned position) const {
    if (position == 0)
      return {};
    // All taps at or beyond the last source index equal that edge. Check
    // the boundary before shifting; the remaining numerator fits uint64_t.
    if (position > m_last_position)
      return {m_last, 0};
    auto numerator = std::uint64_t(position) << m_shift;
    return {static_cast<unsigned>(numerator / m_denominator), static_cast<unsigned>(numerator % m_denominator)};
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

static std::expected<Image, StarException> nearest_window(Image const& src_image, Vec2F const& scale,
                                                          Vec2U const& offset, Vec2U const& dest_size) {
  auto bytes = Image::size_bytes(dest_size, src_image.pixel_format());
  if (!bytes)
    return std::unexpected(std::move(bytes.error()));
  auto src_size = src_image.size();
  auto bpp = src_image.bytes_per_pixel();
  // Empty sources and float formats retain the zeroed result of the legacy
  // byte setter (a no-op for float storage); do not sample or copy them.
  if (bpp > 4 || src_image.empty() || dest_size[0] == 0 || dest_size[1] == 0)
    return Image(dest_size, src_image.pixel_format());

  auto dest_image = Image::for_overwrite(dest_size, src_image.pixel_format());
  SamplingAxis horizontal(scale[0], src_size[0]), vertical(scale[1], src_size[1]);
  std::vector<std::size_t> columns(dest_size[0]);
  for (unsigned x = 0; x < dest_size[0]; ++x)
    columns[x] = std::size_t(horizontal.nearest(offset[0] + x)) * bpp;

  auto source = src_image.span();
  auto destination = dest_image.span();
  std::size_t source_stride = std::size_t(src_size[0]) * bpp;
  std::size_t destination_stride = std::size_t(dest_size[0]) * bpp;
  for (unsigned y = 0; y < dest_size[1]; ++y) {
    auto source_row = source.subspan(vertical.nearest(offset[1] + y) * source_stride, source_stride);
    auto destination_row = destination.subspan(std::size_t(y) * destination_stride, destination_stride);
    auto output = destination_row.begin();
    for (auto column : columns)
      output = std::ranges::copy_n(std::next(source_row.begin(), column), bpp, output).out;
  }
  return dest_image;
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
static AxisSamples<sample_count> interpolation_axis(SamplingAxis const& axis, unsigned position, unsigned extent,
                                                     std::size_t stride) {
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
    samples.weights = {-n * rest * rest, rest * (2 * dd + 2 * dn - 3 * nn), n * (dd + 4 * dn - 3 * nn), -nn * rest};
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
static Vec4B interpolate_pixel(AxisSamples<sample_count> const& column, AxisSamples<sample_count> const& row,
                               double divisor, Sampler&& sample) {
  constexpr std::size_t center = sample_count == 2 ? 0 : 1;
  auto anchor = sample(center, center);
  if (column.weights.back() == 0.0 && row.weights.back() == 0.0)
    return Vec4B(anchor);
  Vec4D weighted_delta;
  if constexpr (sample_count == 2) {
    auto lower = (sample(1, 0) - anchor) * column.weights[1];
    auto upper = (sample(0, 1) - anchor) * column.weights[0] + (sample(1, 1) - anchor) * column.weights[1];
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
  requires interpolation_samples<sample_count>
static std::expected<Image, StarException> interpolated_window(Image const& src_image, Vec2F const& scale,
                                                               Vec2U const& offset, Vec2U const& dest_size) {
  auto bytes = Image::size_bytes(dest_size, src_image.pixel_format());
  if (!bytes)
    return std::unexpected(std::move(bytes.error()));
  auto bpp = src_image.bytes_per_pixel();
  if (bpp > 4 || src_image.empty() || dest_size[0] == 0 || dest_size[1] == 0)
    return Image(dest_size, src_image.pixel_format());

  auto dest_image = Image::for_overwrite(dest_size, src_image.pixel_format());
  auto src_size = src_image.size();
  SamplingAxis horizontal(scale[0], src_size[0]), vertical(scale[1], src_size[1]);
  auto divisor = interpolation_divisor<sample_count>(horizontal.denominator())
    * interpolation_divisor<sample_count>(vertical.denominator());
  std::vector<AxisSamples<sample_count>> columns(dest_size[0]);
  for (unsigned x = 0; x < dest_size[0]; ++x)
    columns[x] = interpolation_axis<sample_count>(horizontal, offset[0] + x, src_size[0], bpp);

  auto source = src_image.span();
  auto destination = dest_image.span();
  std::size_t source_stride = std::size_t(src_size[0]) * bpp;
  std::size_t destination_stride = std::size_t(dest_size[0]) * bpp;
  for (unsigned y = 0; y < dest_size[1]; ++y) {
    auto row = interpolation_axis<sample_count>(vertical, offset[1] + y, src_size[1], source_stride);
    std::array<std::span<std::uint8_t const>, sample_count> rows;
    for (std::size_t tap = 0; tap < sample_count; ++tap)
      rows[tap] = source.subspan(row.indices[tap], source_stride);
    auto output = destination.subspan(std::size_t(y) * destination_stride, destination_stride);
    auto destination_pixel = output.begin();
    for (auto const& column : columns) {
      auto pixel = interpolate_pixel<sample_count>(column, row, divisor, [&](std::size_t sx, std::size_t sy) {
        auto p = std::next(rows[sy].begin(), column.indices[sx]);
        return Vec4D(p[0], p[1], p[2], bpp == 4 ? p[3] : 0);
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

std::expected<Image, StarException> scale_nearest(Image const& src_image, Vec2F const& scale) {
  auto size = scaled_image_size(src_image.size(), scale);
  if (!size)
    return std::unexpected(std::move(size.error()));
  return nearest_window(src_image, scale, Vec2U(), *size);
}

std::expected<Image, StarException> scale_bilinear(Image const& src_image, Vec2F const& scale) {
  auto size = scaled_image_size(src_image.size(), scale);
  if (!size)
    return std::unexpected(std::move(size.error()));
  return interpolated_window<2>(src_image, scale, Vec2U(), *size);
}

std::expected<Image, StarException> scale_bicubic(Image const& src_image, Vec2F const& scale) {
  auto size = scaled_image_size(src_image.size(), scale);
  if (!size)
    return std::unexpected(std::move(size.error()));
  return interpolated_window<4>(src_image, scale, Vec2U(), *size);
}

bool scaled_crop_fits(Image const& src_image, Vec2F const& scale, RectI const& window) {
  auto size = scaled_image_size(src_image.size(), scale);
  if (!size || !crop_fits(*size, window))
    return false;
  return Image::size_bytes(Vec2U(window.size()), src_image.pixel_format()).has_value();
}

std::expected<Image, StarException> scale_nearest_cropped(Image const& src_image, Vec2F const& scale,
                                                          RectI const& window) {
  auto size = scaled_image_size(src_image.size(), scale);
  if (!size)
    return std::unexpected(std::move(size.error()));
  if (!crop_fits(*size, window))
    return std::unexpected(ImageException(Star::format("crop window {} out of scaled image bounds", window)));
  return nearest_window(src_image, scale, Vec2U(window.min()), Vec2U(window.size()));
}

std::expected<Image, StarException> scale_bilinear_cropped(Image const& src_image, Vec2F const& scale,
                                                           RectI const& window) {
  auto size = scaled_image_size(src_image.size(), scale);
  if (!size)
    return std::unexpected(std::move(size.error()));
  if (!crop_fits(*size, window))
    return std::unexpected(ImageException(Star::format("crop window {} out of scaled image bounds", window)));
  return interpolated_window<2>(src_image, scale, Vec2U(window.min()), Vec2U(window.size()));
}
}
