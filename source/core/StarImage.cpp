#include <spng.h>
import std;
import star.format;
import star.io_device;
import star.vector;
import star.image;
import star.logging;

import star.math_common;
import star.algorithm;
namespace Star {

namespace {

constexpr std::string_view PNG_SIGNATURE = "\x89PNG\r\n\x1a\n";

struct PngStream {
    Logger& logger;
    IODevice& device;
    std::unique_ptr<spng_ctx, decltype([](spng_ctx* ctx) { spng_ctx_free(ctx); })> ctx;
    std::optional<StarException> ioError{};
    std::string_view prefix{};

    StarException failure(int code) {
        if (ioError)
            return std::move(*ioError);
        auto name = device.device_name();
        if (!name)
            return std::move(name.error());
        auto message = spng_strerror(code);
        if (auto logged = logger.debug("PNG error in file: '{}', {}", *name, message); !logged)
            return std::move(logged.error());
        return ImageException(std::string(message));
    }

    static int read(spng_ctx*, void* user, void* data, std::size_t length) {
        auto& stream = *static_cast<PngStream*>(user);
        std::span out(static_cast<char*>(data), length);
        if (!stream.prefix.empty()) {
            auto n = std::min(length, stream.prefix.size());
            std::ranges::copy(stream.prefix.substr(0, n), out.begin());
            stream.prefix.remove_prefix(n);
            out = out.subspan(n);
        }
        if (!out.empty()) {
            if (auto result = stream.device.read_full(out); !result) {
                stream.ioError = std::move(result.error());
                return SPNG_IO_ERROR;
            }
        }
        return SPNG_OK;
    }

    static int write(spng_ctx*, void* user, void* data, std::size_t length) {
        auto& stream = *static_cast<PngStream*>(user);
        if (auto result = stream.device.write_full({static_cast<char const*>(data), length});
            !result) {
            stream.ioError = std::move(result.error());
            return SPNG_IO_ERROR;
        }
        return SPNG_OK;
    }

    int open(int flags, spng_rw_fn& transfer) {
        ctx.reset(spng_ctx_new(flags));
        if (!ctx)
            return SPNG_EMEM;
        // Keep the previous codec's per-axis user limits.
        if (int error = spng_set_image_limits(ctx.get(), 1'000'000, 1'000'000))
            return error;
        return spng_set_png_stream(ctx.get(), transfer, this);
    }

    std::expected<std::tuple<Vec2U, PixelFormat>, StarException> read_metadata() {
        // Reject a bad signature before fetching the rest of IHDR, even on
        // non-seekable devices. Replay only these eight bytes to the decoder.
        std::array<char, PNG_SIGNATURE.size()> header;
        if (auto result = device.read_full(header); !result)
            return std::unexpected(std::move(result.error()));
        if (std::string_view(header.data(), header.size()) != PNG_SIGNATURE) {
            auto name = device.device_name();
            if (!name)
                return std::unexpected(std::move(name.error()));
            return std::unexpected(
                ImageException(Star::format("File {} is not a png image!", *name)));
        }
        prefix = PNG_SIGNATURE;
        if (int error = open(0, read))
            return std::unexpected(failure(error));
        if (int error = spng_set_chunk_limits(ctx.get(), 8'000'000, 64'000'000))
            return std::unexpected(failure(error));
        spng_ihdr ihdr;
        if (int error = spng_get_ihdr(ctx.get(), &ihdr))
            return std::unexpected(failure(error));
        // Always consume chunks through the first IDAT header, not its pixels.
        spng_trns trns;
        int transparency = spng_get_trns(ctx.get(), &trns);
        if (transparency != SPNG_OK && transparency != SPNG_ECHUNKAVAIL)
            return std::unexpected(failure(transparency));
        auto alpha = transparency == SPNG_OK ||
                     ihdr.color_type == SPNG_COLOR_TYPE_GRAYSCALE_ALPHA ||
                     ihdr.color_type == SPNG_COLOR_TYPE_TRUECOLOR_ALPHA;
        auto format = alpha ? PixelFormat::RGBA32 : PixelFormat::RGB24;
        Vec2U size(ihdr.width, ihdr.height);
        if (auto layout = Image::size_bytes(size, format); !layout)
            return std::unexpected(std::move(layout.error()));
        return std::make_tuple(size, format);
    }
};

template <std::size_t channelCount>
concept byte_pixel_channels = channelCount == 3 || channelCount == 4;

template <std::size_t channelCount>
requires byte_pixel_channels<channelCount>
void fill_pixels(std::span<std::uint8_t> output, std::size_t count, Vec4B color) {
    if (count == 0)
        return;
    auto pixels = output.first(count * channelCount);
    if (color[0] == 0 && color[1] == 0 && color[2] == 0 && (channelCount == 3 || color[3] == 0)) {
        std::ranges::fill(pixels, 0);
        return;
    }
    auto destination = pixels.begin();
    for (std::size_t pixel = 0; pixel != count; ++pixel, std::advance(destination, channelCount)) {
        destination[0] = color[0];
        destination[1] = color[1];
        destination[2] = color[2];
        if constexpr (channelCount == 4)
            destination[3] = color[3];
    }
}

// Source and destination must be disjoint.
template <std::size_t sourceChannels, std::size_t destinationChannels>
requires(byte_pixel_channels<sourceChannels> && byte_pixel_channels<destinationChannels>)
void copy_pixels(std::span<std::uint8_t const> input, std::size_t count,
                 std::span<std::uint8_t> output) {
    if (count == 0)
        return;
    if constexpr (sourceChannels == destinationChannels) {
        std::ranges::copy(input.first(count * sourceChannels), output.begin());
    } else {
        for (std::size_t pixel = 0; pixel != count; ++pixel) {
            auto src = pixel * sourceChannels;
            auto dst = pixel * destinationChannels;
            output[dst] = input[src];
            output[dst + 1] = input[src + 1];
            output[dst + 2] = input[src + 2];
            if constexpr (destinationChannels == 4)
                output[dst + 3] = 255;
        }
    }
}

template <std::size_t sourceChannels, std::size_t destinationChannels>
void copy_rows(std::span<std::uint8_t const> input, std::span<std::uint8_t> output,
               std::size_t inputStride, std::size_t outputStride, std::size_t width,
               unsigned height) {
    if (inputStride == width * sourceChannels && outputStride == width * destinationChannels) {
        copy_pixels<sourceChannels, destinationChannels>(input, width * height, output);
        return;
    }
    for (unsigned y = 0; y != height; ++y)
        copy_pixels<sourceChannels, destinationChannels>(input.subspan(y * inputStride), width,
                                                         output.subspan(y * outputStride));
}

// A forward self-paste repeats the untouched prefix. Each copy doubles the
// available prefix without ever reading and writing overlapping byte ranges.
void repeat_prefix(std::span<std::uint8_t> row, std::size_t filled) {
    while (filled < row.size()) {
        auto count = std::min(filled, row.size() - filled);
        std::ranges::copy(row.first(count), row.subspan(filled).begin());
        filled += count;
    }
}

constexpr unsigned source_over_destination_weight(unsigned sourceAlpha,
                                                  unsigned destinationAlpha) noexcept {
    return (255 - sourceAlpha) * destinationAlpha;
}

constexpr std::uint8_t source_over_channel(unsigned source, unsigned destination,
                                           unsigned sourceWeight,
                                           unsigned destinationWeight) noexcept {
    // The API stores premultiplied RGB. Truncate only after adding both terms.
    return static_cast<std::uint8_t>((source * sourceWeight + destination * destinationWeight) /
                                     (255 * 255));
}

constexpr std::uint8_t source_over_alpha(unsigned sourceAlpha,
                                         unsigned destinationWeight) noexcept {
    return static_cast<std::uint8_t>(sourceAlpha + destinationWeight / 255);
}

template <std::size_t destinationChannels>
requires byte_pixel_channels<destinationChannels>
void draw_rows(std::span<std::uint8_t const> input, std::span<std::uint8_t> output,
               std::size_t inputStride, std::size_t outputStride, unsigned width, unsigned height) {
    for (unsigned y = 0; y != height; ++y) {
        auto inputRow = input.subspan(std::size_t(y) * inputStride, std::size_t(width) * 4);
        auto outputRow =
            output.subspan(std::size_t(y) * outputStride, std::size_t(width) * destinationChannels);
        for (unsigned x = 0; x != width; ++x) {
            auto source = inputRow.subspan(std::size_t(x) * 4, 4);
            auto destination =
                outputRow.subspan(std::size_t(x) * destinationChannels, destinationChannels);
            unsigned sourceAlpha = source[3];
            unsigned destinationAlpha = destinationChannels == 4 ? destination[3] : 255;
            auto sourceWeight = sourceAlpha * 255;
            auto destinationWeight = source_over_destination_weight(sourceAlpha, destinationAlpha);
            for (unsigned channel = 0; channel != 3; ++channel)
                destination[channel] = source_over_channel(source[channel], destination[channel],
                                                           sourceWeight, destinationWeight);
            if constexpr (destinationChannels == 4)
                destination[3] = source_over_alpha(sourceAlpha, destinationWeight);
        }
    }
}

}  // namespace

std::expected<bool, StarException> Image::is_png(IODevice& device) {
    std::array<char, PNG_SIGNATURE.size()> header;
    auto read = device.read_absolute(0, header);
    if (!read)
        return std::unexpected(std::move(read.error()));
    return *read == header.size() &&
           std::string_view(header.data(), header.size()) == PNG_SIGNATURE;
}

std::expected<Image, StarException> Image::read_png(Logger& logger, IODevice& device) {
    PngStream stream{logger, device, {}};
    auto metadata = stream.read_metadata();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto [size, format] = *metadata;
    auto const& ctx = stream.ctx;
    auto output = format == PixelFormat::RGB24 ? SPNG_FMT_RGB8 : SPNG_FMT_RGBA8;
    int code = spng_decode_image(ctx.get(), nullptr, 0, output,
                                 SPNG_DECODE_PROGRESSIVE | SPNG_DECODE_TRNS);
    if (code)
        return std::unexpected(stream.failure(code));
    Image image = for_overwrite(size, format);
    auto stride = std::size_t(size[0]) * image.bytes_per_pixel();
    auto pixels = image.span();
    // Adam7 revisits rows across passes. Decode directly into their final,
    // bottom-up storage without a second image or a row-pointer table.
    spng_row_info row;
    while ((code = spng_get_row_info(ctx.get(), &row)) == SPNG_OK) {
        auto dest = pixels.subspan(std::size_t(size[1] - 1 - row.row_num) * stride, stride);
        code = spng_decode_row(ctx.get(), dest.data(), dest.size());
        if (code)
            break;
    }
    if (code != SPNG_EOI)
        return std::unexpected(stream.failure(code));
    // End-of-image means the pixels are complete, not that the last IDAT CRC
    // has been checked. Finish the PNG before publishing the decoded image.
    if (int error = spng_decode_chunks(ctx.get()))
        return std::unexpected(stream.failure(error));
    return image;
}

std::expected<std::tuple<Vec2U, PixelFormat>, StarException>
Image::read_png_metadata(Logger& logger, IODevice& device) {
    PngStream stream{logger, device, {}};
    return stream.read_metadata();
}

std::expected<std::size_t, StarException> Image::size_bytes(Vec2U size, PixelFormat format) {
    if (size[0] == 0 || size[1] == 0)
        return 0;
    auto channels = Star::bytes_per_pixel(format);
    auto maximum = static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
    if (size[0] > maximum / channels)
        return std::unexpected(ImageException("Image row exceeds addressable storage"));
    auto stride = std::size_t(size[0]) * channels;
    if (size[1] > maximum / stride)
        return std::unexpected(ImageException("Image size exceeds addressable storage"));
    return stride * size[1];
}

Image Image::for_overwrite(Vec2U size, PixelFormat format) {
    Image image(format);
    image.reallocate_(size, format, false);
    return image;
}

Image Image::filled(Vec2U size, Vec4B color, PixelFormat format) {
    auto channels = Star::bytes_per_pixel(format);
    Image image =
        channels == 3 || channels == 4 ? for_overwrite(size, format) : Image(size, format);
    image.fill(color);
    return image;
}

Image::Image(PixelFormat format) noexcept
    : data_(nullptr),
      width_(0),
      height_(0),
      pixelFormat_(format) {}

Image::Image(Vec2U size, PixelFormat format) : Image(size[0], size[1], format) {}

Image::Image(unsigned width, unsigned height, PixelFormat format) : Image(format) {
    reallocate_({width, height}, format, true);
}

Image::~Image() = default;

Image::Image(Image const& image) : Image(image.pixelFormat_) {
    operator=(image);
}

Image::Image(Image&& image) noexcept
    : data_(std::move(image.data_)),
      width_(std::exchange(image.width_, 0)),
      height_(std::exchange(image.height_, 0)),
      pixelFormat_(std::exchange(image.pixelFormat_, PixelFormat{})) {}

Image& Image::operator=(Image const& image) {
    if (this == &image)
        return *this;
    if (size() != image.size() || pixelFormat_ != image.pixelFormat_)
        reallocate_(image.size(), image.pixelFormat_, false);
    auto bytes = image.size_bytes();
    if (bytes != 0)
        std::ranges::copy(image.span(), span().begin());
    return *this;
}

Image& Image::operator=(Image&& image) noexcept {
    if (this == &image)
        return *this;
    data_ = std::move(image.data_);
    width_ = std::exchange(image.width_, 0);
    height_ = std::exchange(image.height_, 0);
    pixelFormat_ = std::exchange(image.pixelFormat_, PixelFormat{});
    return *this;
}

void Image::reset(Vec2U size, std::optional<PixelFormat> format) {
    reset(size[0], size[1], format);
}

void Image::reset(unsigned width, unsigned height, std::optional<PixelFormat> format) {
    auto selected = format.value_or(pixelFormat_);
    if (width_ != width || height_ != height || pixelFormat_ != selected)
        reallocate_({width, height}, selected, true);
}

void Image::reallocate_(Vec2U size, PixelFormat format, bool initialize) {
    auto layout = size_bytes(size, format);
    if (!layout) {
        Star::fatal_error(layout.error().what(), false);
        std::terminate();
    }
    auto bytes = *layout;
    if (bytes == 0) {
        data_.reset();
    } else {
        if (bytes != size_bytes()) {
            data_.reset();
            data_ = std::make_unique_for_overwrite<std::uint8_t[]>(bytes);
        }
        if (initialize)
            std::ranges::fill(std::span(data_.get(), bytes), 0);
    }
    width_ = size[0];
    height_ = size[1];
    pixelFormat_ = format;
}

void Image::fill(Vec3B const& color) {
    fill(Vec4B(color, 255));
}

void Image::fill(Vec4B const& color) {
    auto count = std::size_t(width_) * height_;
    if (bytes_per_pixel() == 3) {
        fill_pixels<3>(span(), count, color);
    } else {
        // Preserve the historical packed byte setter path for float formats.
        if constexpr (Star::DEBUG_ENABLED) {
            if (count != 0)
                Star::star_assert_failed(bytes_per_pixel() == 4);
        }
        fill_pixels<4>(span(), count, color);
    }
}

std::expected<void, StarException> Image::fill_rect(Vec2U const& pos, Vec2U const& extent,
                                                    Vec3B const& color) {
    return fill_rect(pos, extent, Vec4B(color, 255));
}

std::expected<void, StarException> Image::fill_rect(Vec2U const& pos, Vec2U const& extent,
                                                    Vec4B const& color) {
    if (pos[0] >= width_ || pos[1] >= height_)
        return {};
    auto width = std::min(extent[0], width_ - pos[0]);
    auto height = std::min(extent[1], height_ - pos[1]);
    auto channels = bytes_per_pixel();
    if (width == 0 || height == 0 || (channels != 3 && channels != 4))
        return {};
    auto stride = std::size_t(width_) * channels;
    auto rows = span().subspan(std::size_t(pos[1]) * stride + std::size_t(pos[0]) * channels);
    for (unsigned y = 0; y != height; ++y) {
        auto output = rows.subspan(std::size_t(y) * stride, std::size_t(width) * channels);
        if (channels == 3)
            fill_pixels<3>(output, width, color);
        else
            fill_pixels<4>(output, width, color);
    }
    return {};
}

std::expected<void, StarException> Image::set(Vec2U const& pos, Vec4B const& color) {
    if (pos[0] >= width_ || pos[1] >= height_)
        return std::unexpected(ImageException(Star::format("{} out of range in Image::set", pos)));
    if (bytes_per_pixel() == 4)
        set32(pos, color);
    else if (bytes_per_pixel() == 3)
        set24(pos, color.vec3());
    return {};
}

std::expected<void, StarException> Image::set(Vec2U const& pos, Vec3B const& color) {
    return set(pos, Vec4B(color, 255));
}

std::expected<Vec4B, StarException> Image::get(Vec2U const& pos) const {
    if (pos[0] >= width_ || pos[1] >= height_)
        return std::unexpected(ImageException(Star::format("{} out of range in Image::get", pos)));
    if (bytes_per_pixel() == 4)
        return get32(pos[0], pos[1]);
    if (bytes_per_pixel() == 3)
        return Vec4B(get24(pos[0], pos[1]), 255);
    return Vec4B{};
}

std::expected<void, StarException> Image::set_rgb(Vec2U const& pos, Vec4B const& color) {
    if (pixelFormat_ == PixelFormat::BGR24 || pixelFormat_ == PixelFormat::BGRA32)
        return set(pos, Vec4B(color[2], color[1], color[0], color[3]));
    return set(pos, color);
}

std::expected<void, StarException> Image::set_rgb(Vec2U const& pos, Vec3B const& color) {
    return set_rgb(pos, Vec4B(color, 255));
}

std::expected<Vec4B, StarException> Image::get_rgb(Vec2U const& pos) const {
    auto color = get(pos);
    if (color && (pixelFormat_ == PixelFormat::BGR24 || pixelFormat_ == PixelFormat::BGRA32))
        std::swap((*color)[0], (*color)[2]);
    return color;
}

Vec4B Image::clamp(Vec2I const& pos) const {
    if (empty())
        return {};
    auto x = std::min(static_cast<unsigned>(std::max(pos[0], 0)), width_ - 1);
    auto y = std::min(static_cast<unsigned>(std::max(pos[1], 0)), height_ - 1);
    if (bytes_per_pixel() == 4)
        return get32(x, y);
    if (bytes_per_pixel() == 3)
        return Vec4B(get24(x, y), 255);
    return {};
}

Vec4B Image::clamp_rgb(Vec2I const& pos) const {
    auto color = clamp(pos);
    if (pixelFormat_ == PixelFormat::BGR24 || pixelFormat_ == PixelFormat::BGRA32)
        std::swap(color[0], color[2]);
    return color;
}

std::expected<Image, StarException> Image::sub_image(Vec2U const& pos, Vec2U const& extent) const {
    if (pos[0] > width_ || pos[1] > height_ || extent[0] > width_ - pos[0] ||
        extent[1] > height_ - pos[1])
        return std::unexpected(ImageException(
            Star::format("sub_image with pos {} size {} out of image bounds ({}, {})", pos, extent,
                         width_, height_)));
    auto channels = bytes_per_pixel();
    bool byteFormat = channels == 3 || channels == 4;
    Image sub = byteFormat ? for_overwrite(extent, pixelFormat_) : Image(extent, pixelFormat_);
    if (sub.empty())
        return sub;
    if (byteFormat) {
        auto sourceStride = std::size_t(width_) * channels;
        auto rowBytes = std::size_t(extent[0]) * channels;
        auto input =
            span().subspan(std::size_t(pos[1]) * sourceStride + std::size_t(pos[0]) * channels);
        auto output = sub.span();
        if (channels == 3)
            copy_rows<3, 3>(input, output, sourceStride, rowBytes, extent[0], extent[1]);
        else
            copy_rows<4, 4>(input, output, sourceStride, rowBytes, extent[0], extent[1]);
    } else {
        for (unsigned y = 0; y != extent[1]; ++y)
            for (unsigned x = 0; x != extent[0]; ++x) {
                auto pixel = get(pos + Vec2U(x, y));
                if (!pixel)
                    return std::unexpected(std::move(pixel.error()));
                if (auto assigned = sub.set(x, y, *pixel); !assigned)
                    return std::unexpected(std::move(assigned.error()));
            }
    }
    return sub;
}

std::expected<void, StarException> Image::copy_into(Vec2U const& pos, Image const& image) {
    if (pos[0] >= width_ || pos[1] >= height_ || image.empty())
        return {};
    if (this == &image && pos == Vec2U())
        return {};
    auto width = std::min(image.width(), width_ - pos[0]);
    auto height = std::min(image.height(), height_ - pos[1]);
    auto from = image.bytes_per_pixel(), to = bytes_per_pixel();
    if ((from == 3 || from == 4) && (to == 3 || to == 4)) {
        auto inputStride = std::size_t(image.width()) * from;
        auto outputStride = std::size_t(width_) * to;
        auto input = image.span();
        auto output = span().subspan(std::size_t(pos[1]) * outputStride + std::size_t(pos[0]) * to);
        if (this == &image) {
            // A vertical offset makes each row pair disjoint, but earlier
            // writes may feed later rows. Never coalesce across that boundary.
            if (pos[1] == 0) {
                auto rows = span();
                for (unsigned y = 0; y != height; ++y)
                    repeat_prefix(rows.subspan(y * outputStride, outputStride),
                                  std::size_t(pos[0]) * to);
            } else {
                auto rowBytes = std::size_t(width) * from;
                for (unsigned y = 0; y != height; ++y)
                    std::ranges::copy(input.subspan(y * inputStride, rowBytes),
                                      output.subspan(y * outputStride).begin());
            }
        } else if (from == 3 && to == 3)
            copy_rows<3, 3>(input, output, inputStride, outputStride, width, height);
        else if (from == 3)
            copy_rows<3, 4>(input, output, inputStride, outputStride, width, height);
        else if (to == 3)
            copy_rows<4, 3>(input, output, inputStride, outputStride, width, height);
        else
            copy_rows<4, 4>(input, output, inputStride, outputStride, width, height);
        return {};
    }
    // Retain legacy float getter/setter behavior.
    for (unsigned y = 0; y != height; ++y)
        for (unsigned x = 0; x != width; ++x) {
            auto pixel = image.get(x, y);
            if (!pixel)
                return std::unexpected(std::move(pixel.error()));
            if (auto assigned = set(pos[0] + x, pos[1] + y, *pixel); !assigned)
                return assigned;
        }
    return {};
}

std::expected<void, StarException> Image::draw_into(Vec2U const& pos, Image const& image) {
    auto from = image.bytes_per_pixel(), to = bytes_per_pixel();
    if (from == 3 && (to == 3 || to == 4))
        return copy_into(pos, image);
    if (pos[0] >= width_ || pos[1] >= height_ || image.empty())
        return {};
    auto width = std::min(image.width(), width_ - pos[0]);
    auto height = std::min(image.height(), height_ - pos[1]);
    if (from == 4 && (to == 3 || to == 4)) {
        auto inputStride = std::size_t(image.width()) * from;
        auto outputStride = std::size_t(width_) * to;
        auto input = image.span();
        auto output = span().subspan(std::size_t(pos[1]) * outputStride + std::size_t(pos[0]) * to);
        if (to == 3)
            draw_rows<3>(input, output, inputStride, outputStride, width, height);
        else
            draw_rows<4>(input, output, inputStride, outputStride, width, height);
        return {};
    }
    for (unsigned y = 0; y != height; ++y)
        for (unsigned x = 0; x != width; ++x) {
            auto destination = get(pos[0] + x, pos[1] + y);
            if (!destination)
                return std::unexpected(std::move(destination.error()));
            auto source = image.get(x, y);
            if (!source)
                return std::unexpected(std::move(source.error()));
            auto sourceWeight = unsigned((*source)[3]) * 255;
            auto destinationWeight =
                source_over_destination_weight((*source)[3], (*destination)[3]);
            Vec4B over;
            for (unsigned channel = 0; channel != 3; ++channel)
                over[channel] = source_over_channel((*source)[channel], (*destination)[channel],
                                                    sourceWeight, destinationWeight);
            over[3] = source_over_alpha((*source)[3], destinationWeight);
            if (auto assigned = set(pos[0] + x, pos[1] + y, over); !assigned)
                return assigned;
        }
    return {};
}

Image Image::convert(PixelFormat format) const {
    auto from = bytes_per_pixel(), to = Star::bytes_per_pixel(format);
    if ((from == 3 || from == 4) && (to == 3 || to == 4)) {
        auto converted = for_overwrite(size(), format);
        auto count = std::size_t(width_) * height_;
        if (from == 3 && to == 3)
            copy_pixels<3, 3>(span(), count, converted.span());
        else if (from == 3)
            copy_pixels<3, 4>(span(), count, converted.span());
        else if (to == 3)
            copy_pixels<4, 3>(span(), count, converted.span());
        else
            copy_pixels<4, 4>(span(), count, converted.span());
        return converted;
    }
    Image converted(size(), format);
    for (unsigned y = 0; y < height_; ++y)
        for (unsigned x = 0; x < width_; ++x) {
            auto pixel = from == 4 ? get32(x, y) : Vec4B(get24(x, y), 255);
            if (to == 4)
                converted.set32(x, y, pixel);
            else
                converted.set24(x, y, pixel.vec3());
        }
    return converted;
}

std::expected<void, StarException> Image::write_png(Logger& logger, IODevice& device) const {
    if (empty())
        return std::unexpected(ImageException("Cannot write an empty PNG image"));
    PngStream stream{logger, device, {}};
    if (int error = stream.open(SPNG_CTX_ENCODER, PngStream::write))
        return std::unexpected(stream.failure(error));
    bool rgb = bytes_per_pixel() == 3;
    spng_ihdr header{};
    header.width = width_;
    header.height = height_;
    header.bit_depth = 8;
    header.color_type = rgb ? SPNG_COLOR_TYPE_TRUECOLOR : SPNG_COLOR_TYPE_TRUECOLOR_ALPHA;
    auto const& ctx = stream.ctx;
    if (int error = spng_set_ihdr(ctx.get(), &header))
        return std::unexpected(stream.failure(error));
    if (int error = spng_encode_image(ctx.get(), nullptr, 0, SPNG_FMT_PNG,
                                      SPNG_ENCODE_PROGRESSIVE | SPNG_ENCODE_FINALIZE))
        return std::unexpected(stream.failure(error));
    auto pixels = span();
    std::size_t stride = std::size_t(width_) * (rgb ? 3 : 4);
    for (unsigned y = height_; y != 0; --y) {
        auto row = pixels.subspan((y - 1) * stride, stride);
        int code = spng_encode_row(ctx.get(), row.data(), row.size());
        if (code != (y == 1 ? SPNG_EOI : SPNG_OK))
            return std::unexpected(stream.failure(code));
    }
    return {};
}

ImageView::ImageView(Image const& image)
    : size(image.size()),
      data(image.span()),
      format(image.pixel_format()) {}
}  // namespace Star
