import star.format;
import star.json;
import star.rect;
import star.thread;
import star.list;
import star.image_processing;
import star.image_scaling;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ordered_map;
import star.lru_cache;
import star.time;
import star.random;
import star.ttl_cache;
import star.file;
import star.image;
import star.logging;
import star.string;
import star.byte_array;
import star.encode;
import star.vector;
import star.game_types;
import star.bi_map;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;

import star.asset_source;
import star.assets;
import star.asset_dependencies;
import star.content_runtime;

import star.image_metadata_database;

import star.math_common;
namespace Star {

namespace {
constexpr std::chrono::seconds CACHE_LIFETIME{60};
constexpr std::chrono::seconds CACHE_SMEAR{2};
}  // namespace

ImageMetadataDatabase::ImageMetadataDatabase(ContentRuntime& content, RandomService& random)
    : content_(content),
      sizeCache_(random, CACHE_LIFETIME, CACHE_SMEAR),
      spacesCache_(random, CACHE_LIFETIME, CACHE_SMEAR),
      regionCache_(random, CACHE_LIFETIME, CACHE_SMEAR) {}

auto ImageMetadataDatabase::revision_(Assets const& assets) const -> Revision {
    return {content_.publication(), assets.reload_epoch()};
}

std::expected<std::shared_ptr<Assets const>, StarException>
ImageMetadataDatabase::cache_assets_(std::unique_lock<std::mutex>& lock) const {
    if (content_.publication() == cachedRevision_.generation)
        if (auto cached = assets_.lock())
            return cached;

    // The caller pins its generation while the metadata lock is released.
    // Catalog locks must never nest under the metadata lock.
    lock.unlock();
    auto assets = content_.get<Assets>();
    lock.lock();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    assets_ = *assets;
    auto current = revision_(**assets);
    if (current != cachedRevision_) {
        sizeCache_.clear();
        spacesCache_.clear();
        regionCache_.clear();
        cachedRevision_ = current;
    }
    return assets;
}

std::expected<Vec2U, StarException> ImageMetadataDatabase::image_size(AssetPath const& path) const {
    auto binding = content_.pin();
    Assets::MediaTrace trace;
    auto layout = cached_image_layout_(path, trace);
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    return layout->first;
}

namespace {
// A layout or geometry hit must replay frame, patch and reference reads even
// when the decoded image that produced it has already expired.
auto capture_inputs(AssetPath const& path, auto&& load) {
    AssetReads reads;
    AssetReadScope scope(reads, path.basePath.utf8());
    return std::pair{load(), scope.finish()};
}

// Take an owning result before unlocking: a log sink may reenter this cache.
template <typename T>
std::expected<T, StarException> deliver_hit(std::unique_lock<std::mutex>& lock, Assets const& assets,
                                            AssetPath const& path, Assets::MediaTrace const& trace,
                                            T value) {
    if (trace) {
        lock.unlock();
        if (auto reported = assets.report_media_request(trace, path); !reported)
            return std::unexpected(std::move(reported.error()));
    }
    return value;
}
}  // namespace

auto ImageMetadataDatabase::cached_image_layout_(AssetPath const& path,
                                                 Assets::MediaTrace& trace) const
    -> std::expected<ImageLayout, StarException> {
    AssetReadScope::record(path.basePath);
    std::unique_lock locker(mutex_);
    auto assets = cache_assets_(locker);
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto cached = sizeCache_.find_ref(path);
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    if (*cached) {
        auto layout = (*cached)->get().read(trace);
        return deliver_hit(locker, **assets, path, trace, layout);
    }
    auto revision = cachedRevision_;
    locker.unlock();
    auto [size, inputs] =
        capture_inputs(path, [&] { return calculate_image_size_(**assets, path, trace); });
    AssetReadScope::replay(inputs);
    if (!size)
        return std::unexpected(std::move(size.error()));
    locker.lock();
    // The result still belongs to this reader. A concurrent reader may
    // already have switched this shared cache to a different generation.
    if (revision == cachedRevision_) {
        auto stored =
            sizeCache_.insert_or_assign(path, Cached<ImageLayout>{*size, std::move(inputs), trace});
        if (!stored)
            return std::unexpected(std::move(stored.error()));
    }
    return *size;
}

namespace {
AssetPath const& geometry_path(AssetPath const& path) {
    return path;
}

AssetPath const& geometry_path(auto const& entry) {
    return std::get<0>(entry);
}

bool byte_image(Image const& image) {
    return image.bytes_per_pixel() == 3 || image.bytes_per_pixel() == 4;
}

float occupancy_key_value(float value) {
    return value == 0.0f ? 0.0f : value;
}

struct TileSamples {
    std::array<unsigned, TILE_PIXELS> pixels{};
    unsigned count = 0;
};

TileSamples sample_axis(std::int64_t tile, float position, unsigned extent, bool flip) {
    TileSamples samples;
    for (int offset = 0; offset < static_cast<int>(TILE_PIXELS); ++offset) {
        double pixel = std::round(static_cast<double>(tile * TILE_PIXELS + offset) - position);
        if (pixel >= 0 && pixel < extent) {
            auto index = static_cast<unsigned>(pixel);
            samples.pixels[samples.count++] = flip ? extent - 1 - index : index;
        }
    }
    return samples;
}

std::expected<List<Vec2I>, StarException> scan_spaces(Image const& image, Vec2F position,
                                                      float fillLimit, bool flip) {
    std::array<std::int64_t, 2> begin, end;
    auto dimensions = image.size();
    for (unsigned axis = 0; axis < 2; ++axis) {
        double origin = position[axis];
        double first = std::floor(origin / TILE_PIXELS);
        double last = std::ceil((origin + dimensions[axis]) / TILE_PIXELS);
        if (last > static_cast<double>(std::numeric_limits<int>::max()) + 1)
            return std::unexpected(StarException("Image occupancy exceeds tile coordinate range"));
        begin[axis] = static_cast<std::int64_t>(first);
        end[axis] = static_cast<std::int64_t>(last);
    }
    List<Vec2I> spaces;
    if (fillLimit > 1)
        return spaces;
    auto const required =
        fillLimit > 0 ? static_cast<unsigned>(std::ceil(fillLimit * (TILE_PIXELS * TILE_PIXELS)))
                      : 0u;
    auto const stride = image.bytes_per_pixel();
    auto const data = image.span();
    for (auto y = begin[1]; y < end[1]; ++y) {
        auto rows = required ? sample_axis(y, position[1], dimensions[1], false) : TileSamples{};
        for (auto x = begin[0]; x < end[0]; ++x) {
            if (required) {
                auto columns = sample_axis(x, position[0], dimensions[0], flip);
                if (rows.count * columns.count < required)
                    continue;
                if (stride != 3) {
                    unsigned count = 0;
                    for (unsigned j = 0; j < rows.count && count < required; ++j) {
                        auto row = rows.pixels[j];
                        auto offset = static_cast<std::size_t>(row) * dimensions[0];
                        for (unsigned i = 0; i < columns.count; ++i) {
                            auto column = columns.pixels[i];
                            if (stride == 4) {
                                count += data[(offset + column) * 4 + 3] != 0;
                            } else {
                                auto pixel = image.get(column, row);
                                if (!pixel)
                                    return std::unexpected(std::move(pixel.error()));
                                count += (*pixel)[3] != 0;
                            }
                        }
                    }
                    if (count < required)
                        continue;
                }
            }
            spaces.emplace_back(static_cast<int>(x), static_cast<int>(y));
        }
    }
    return spaces;
}
}  // namespace

std::expected<List<Vec2I>, StarException> ImageMetadataDatabase::image_spaces(AssetPath const& path,
                                                                              Vec2F position,
                                                                              float fillLimit,
                                                                              bool flip) const {
    if (!is_finite(position[0]) || !is_finite(position[1]) || !is_finite(fillLimit))
        return std::unexpected(
            StarException("Image occupancy requires finite position and fill limit"));
    constexpr double MIN_POSITION =
        static_cast<double>(std::numeric_limits<int>::min()) * TILE_PIXELS;
    constexpr double END_POSITION =
        (static_cast<double>(std::numeric_limits<int>::max()) + 1) * TILE_PIXELS;
    if (position[0] < MIN_POSITION || position[0] >= END_POSITION || position[1] < MIN_POSITION ||
        position[1] >= END_POSITION)
        return std::unexpected(StarException("Image occupancy exceeds tile coordinate range"));
    position = {occupancy_key_value(position[0]), occupancy_key_value(position[1])};
    fillLimit = occupancy_key_value(fillLimit);
    return cached_geometry_(spacesCache_, SpacesEntry(path, position, fillLimit, flip),
                            [=](Image const& image) {
                                return scan_spaces(image, position, fillLimit, flip);
                            });
}

namespace {
std::expected<RectU, StarException> scan_region(Image const& pixels) {
    RectU region = RectU::null();
    auto const bytesPerPixel = pixels.bytes_per_pixel();
    if (bytesPerPixel == 3) {
        if (pixels.width() != 0 && pixels.height() != 0)
            region = RectU::with_size(Vec2U(), pixels.size());
    } else if (bytesPerPixel == 4) {
        auto const imageData = pixels.span();
        unsigned minX = pixels.width(), minY = pixels.height();
        unsigned maxX = 0, maxY = 0;
        auto const stride = std::size_t(pixels.width()) * 4;
        for (unsigned y = 0; y < pixels.height(); ++y) {
            auto row = imageData.subspan(std::size_t(y) * stride, stride);
            unsigned left = 0;
            while (left < pixels.width() && row[std::size_t(left) * 4 + 3] == 0)
                ++left;
            if (left == pixels.width())
                continue;
            unsigned right = pixels.width();
            while (right > left + 1 && row[std::size_t(right - 1) * 4 + 3] == 0)
                --right;
            minX = std::min(minX, left);
            maxX = std::max(maxX, right);
            minY = std::min(minY, y);
            maxY = y + 1;
        }
        if (minX < pixels.width())
            region = RectU(Vec2U(minX, minY), Vec2U(maxX, maxY));
    } else {
        // Float-format traversal deliberately retains its legacy implicit alpha.
        pixels.for_each_pixel([&region](unsigned x, unsigned y, Vec4B const& pixel) {
            if (pixel[3] > 0)
                region.combine(RectU::with_size({x, y}, {1, 1}));
        });
    }
    return region;
}
}  // namespace

std::expected<RectU, StarException>
ImageMetadataDatabase::non_empty_region(AssetPath const& path) const {
    return cached_geometry_(regionCache_, path, scan_region);
}

template <typename Cache, typename Scan>
auto ImageMetadataDatabase::cached_geometry_(Cache& cache, typename Cache::key_type const& key,
                                             Scan scan) const
    -> std::expected<typename Cache::mapped_type::Value, StarException> {
    using Key = typename Cache::key_type;
    auto const& path = geometry_path(key);
    AssetReadScope::record(path.basePath);

    auto binding = content_.pin();
    std::unique_lock lock(mutex_);
    auto assets = cache_assets_(lock);
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto cached = cache.find_ref(key);
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    Assets::MediaTrace trace;
    if (*cached) {
        auto value = (*cached)->get().read(trace);
        return deliver_hit(lock, **assets, path, trace, std::move(value));
    }

    auto revision = cachedRevision_;
    lock.unlock();
    std::optional<Key> filtered;
    if (auto normalized = filter_processing_(path)) {
        if constexpr (std::same_as<Key, SpacesEntry>)
            filtered.emplace(std::move(*normalized), std::get<1>(key), std::get<2>(key),
                             std::get<3>(key));
        else
            filtered = std::move(normalized);
        lock.lock();
        if (revision == cachedRevision_) {
            auto alias = cache.find_ref(*filtered);
            if (!alias)
                return std::unexpected(std::move(alias.error()));
            if (*alias) {
                auto entry = (*alias)->get();
                if (auto stored = cache.insert_or_assign(key, entry); !stored)
                    return std::unexpected(std::move(stored.error()));
                AssetReadScope::replay(entry.dependencies);
                return deliver_hit(lock, **assets, path, entry.trace, std::move(entry.value));
            }
        }
        lock.unlock();
    }

    auto [image, inputs] = capture_inputs(path, [&] {
        auto loaded = (*assets)->image_for_cache(filtered ? geometry_path(*filtered) : path,
                                                 false, trace);
        if (filtered && (!loaded || !byte_image(**loaded))) {
            // Preserve the original directives and diagnostics outside the byte-format fast path.
            filtered.reset();
            return (*assets)->image_for_cache(path, false, trace);
        }
        return loaded;
    });
    bool cacheable = image && byte_image(**image);
    auto value = std::move(image).and_then([&](auto const& pixels) { return scan(*pixels); });
    AssetReadScope::replay(inputs);
    if (!value || !cacheable)
        return value;
    lock.lock();
    if (revision != cachedRevision_)
        return value;
    typename Cache::mapped_type entry{std::move(*value), std::move(inputs), std::move(trace)};
    if (auto stored = cache.insert_or_assign(key, entry); !stored)
        return std::unexpected(std::move(stored.error()));
    if (filtered) {
        if (auto alias = cache.insert_or_assign(*filtered, entry); !alias)
            return std::unexpected(std::move(alias.error()));
    }
    return std::move(entry.value);
}

void ImageMetadataDatabase::cleanup() const {
    std::lock_guard locker(mutex_);

    sizeCache_.cleanup();
    spacesCache_.cleanup();
    regionCache_.cleanup();
}

std::optional<AssetPath> ImageMetadataDatabase::filter_processing_(AssetPath const& path) {
    auto const& groups = path.directives.list();
    auto groupCount = groups.size();
    std::size_t prefixSize = 0;
    while (groupCount) {
        auto const& group = groups[groupCount - 1];
        auto entries = group.entries();
        auto kept = entries.size();
        while (kept) {
            auto const& entry = entries[kept - 1];
            // Reject non-candidates without forcing a long group's lazy parse.
            auto text = group.entry_string(entry).utf8();
            auto name = text.substr(0, text.find_first_of("=;"));
            if (name != "hueshift" && name != "saturation" && name != "brightness" &&
                name != "fade" && name != "scanlines" && name != "setcolor")
                break;
            if (std::holds_alternative<ErrorImageOperation>(group.entry_operation(entry)))
                break;
            --kept;
        }
        if (kept) {
            if (kept != entries.size())
                prefixSize = entries[kept].begin - 1;  // exclude the removed operation's '?'
            else if (groupCount == groups.size())
                return {};
            break;
        }
        --groupCount;
    }
    if (groups.empty())
        return {};

    // Earlier colors can feed a later replace. Retain all prefix operations,
    // including group boundaries (a group's bare prefix is not a '?directive').
    AssetPath filtered{path.basePath, path.subPath, {}};
    filtered.referrer = path.referrer;
    filtered.render = path.render;
    filtered.script = path.script;
    for (std::size_t i = 0; i < groupCount - (prefixSize != 0); ++i)
        filtered.directives.append(groups[i]);
    if (prefixSize) {
        auto const& text = groups[groupCount - 1].maybe_string()->get().utf8();
        ImageScriptScope script(groups[groupCount - 1].script_source());
        filtered.directives.append(Directives(std::string_view(text).substr(0, prefixSize)));
    }
    return filtered;
}

namespace {
template <typename T>
concept size_neutral_operation =
    std::same_as<T, NullImageOperation> || std::same_as<T, ErrorImageOperation> ||
    std::same_as<T, HueShiftImageOperation> || std::same_as<T, SaturationShiftImageOperation> ||
    std::same_as<T, BrightnessMultiplyImageOperation> ||
    std::same_as<T, FadeToColorImageOperation> || std::same_as<T, ScanLinesImageOperation> ||
    std::same_as<T, SetColorImageOperation> || std::same_as<T, ColorReplaceImageOperation> ||
    std::same_as<T, AlphaMaskImageOperation> || std::same_as<T, BlendImageOperation> ||
    std::same_as<T, MultiplyImageOperation> || std::same_as<T, FlipImageOperation>;

struct ImageLayoutAdjust {
    Vec2U size;
    PixelFormat format;
    bool needsCrop = false;

    bool operator()(size_neutral_operation auto const&) const {
        return !needsCrop;
    }

    bool operator()(BorderImageOperation const& border) {
        if (needsCrop)
            return false;
        auto result = bordered_image_size(size, border.pixels);
        if (!result)
            return false;
        size = *result;
        format = PixelFormat::RGBA32;
        return true;
    }

    bool operator()(ScaleImageOperation const& scale) {
        if (needsCrop)
            return false;
        auto result = scaled_image_size(size, scale.scale, ImageScaleExtent::LegacyDirective);
        if (!result)
            return false;
        size = *result;
        // A fused byte-format scale/crop needs storage for the window only.
        needsCrop = !Image::size_bytes(size, format);
        return !needsCrop ||
               (bytes_per_pixel(format) == 4 && scale.mode != ScaleImageOperation::Bicubic);
    }

    bool operator()(CropImageOperation const& crop) {
        auto min = crop.subset.min(), max = crop.subset.max();
        for (unsigned axis = 0; axis < 2; ++axis)
            if (min[axis] < 0 || max[axis] < min[axis] ||
                static_cast<unsigned>(max[axis]) > size[axis])
                return false;
        size = Vec2U(crop.subset.size());
        needsCrop = false;
        return Image::size_bytes(size, format).has_value();
    }
};
}  // namespace

auto ImageMetadataDatabase::calculate_image_size_(Assets const& assets, AssetPath const& path,
                                                  Assets::MediaTrace& trace) const
    -> std::expected<ImageLayout, StarException> {
    // Header and frame lookups below use just the base name, not the full locator.
    AssetReferenceScope reference(path.referrer ? path.referrer : AssetReferenceScope::current());
    auto context = path.render;
    AssetRenderScope::capture(context);
    AssetRenderScope rendering(std::move(context));
    ImageScriptScope script(path.script ? path.script : ImageScriptScope::current());
    auto fallback = [&]() -> std::expected<ImageLayout, StarException> {
        auto image = assets.image_for_cache(path, false, trace);
        if (!image)
            return std::unexpected(std::move(image.error()));
        return ImageLayout{(*image)->size(), (*image)->pixel_format()};
    };
    if (!path.subPath && path.directives.empty()) {
        auto hint = assets.image_size_hint(path.basePath);
        if (!hint)
            return std::unexpected(std::move(hint.error()));
        if (*hint)
            return **hint;
        return fallback();
    }

    auto base = cached_image_layout_({path.basePath, {}, {}}, trace);
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto [size, format] = *base;
    if (path.subPath) {
        auto frames = assets.image_frames(path.basePath);
        if (!frames)
            return std::unexpected(std::move(frames.error()));
        if (!*frames)
            return fallback();
        auto rect = (*frames)->get_rect(*path.subPath);
        if (!rect)
            return std::unexpected(std::move(rect.error()));
        if (!*rect)
            return fallback();
        auto const& frame = **rect;
        if (frame.x_max() < frame.x_min() || frame.y_max() < frame.y_min() ||
            frame.x_max() > size[0] || frame.y_max() > size[1])
            return fallback();
        size = frame.size();
    }
    if (path.directives.empty())
        return ImageLayout{size, format};
    if (format == PixelFormat::RGB24)
        format = PixelFormat::RGBA32;
    else if (format == PixelFormat::BGR24)
        format = PixelFormat::BGRA32;
    ImageLayoutAdjust adjust{size, format};
    for (auto const& directives : path.directives.list())
        for (auto const& operation : directives.operations())
            if (!std::visit(adjust, operation))
                return fallback();
    if (adjust.needsCrop)
        return fallback();
    return ImageLayout{adjust.size, adjust.format};
}

}  // namespace Star
