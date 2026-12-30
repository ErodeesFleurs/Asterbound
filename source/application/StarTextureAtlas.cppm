module;

import std;
import star.memory;
import star.rect;
import star.format;
import star.set;
import star.list;
import star.image;
import star.casting;
import star.type_identity;

import star.vector;
import star.math_common;
import star.algorithm;
namespace Star {

struct TextureAtlasExceptionTag {
    static constexpr std::string_view name() {
        return "TextureAtlasException";
    }
};
using TextureAtlasException = StarError<TextureAtlasExceptionTag, StarException>;

// Implements a set of "texture atlases" or, sets of smaller textures grouped
// as a larger texture.
template <typename AtlasTextureHandle>
class TextureAtlasSet {
public:
    struct Texture {
        virtual void query_type(TypeQuery& query) const noexcept {
            query_type_of<Texture>(*this, query);
        }
        virtual std::string_view dynamic_type_name() const noexcept {
            return Star::type_name<Texture>();
        }

        virtual Vec2U image_size() const = 0;

        virtual AtlasTextureHandle const& atlas_texture() const = 0;
        virtual RectU atlas_texture_coordinates() const = 0;

        // Temporarily prevents a movable texture from moving during compression.
        // A fixed texture stays fixed regardless of this setting.
        virtual void set_locked(bool locked) = 0;

        // Returns true if this texture has been freed or the parent
        // TextureAtlasSet has been destructed.
        virtual bool expired() const = 0;
    };

    using TextureHandle = std::shared_ptr<Texture>;

    TextureAtlasSet(unsigned cellSize, unsigned atlasNumCells);

    virtual ~TextureAtlasSet() {
        for (auto const& texture : textures_)
            texture->atlasPlacement.atlas.reset();
    }

    // The constant square size of all atlas textures
    Vec2U atlas_texture_size() const;
    bool fits_texture(Vec2U size, bool borderPixels = true) const {
        auto extent = atlas_texture_size()[0];
        unsigned padding = borderPixels ? 2 : 0;
        return size[0] && size[1] && extent >= padding &&
               std::max(size[0], size[1]) <= extent - padding;
    }

    // Removes all existing textures and destroys all texture atlases.
    void reset();

    enum class Placement { Movable, Fixed };

    // Adds texture to some TextureAtlas.  Texture must fit in a single atlas
    // texture, otherwise an error is returned. Returns an owning handle to the
    // texture. If borderPixels is true, then fills a 1px border around the
    // given image in the atlas with the nearest color value, to prevent
    // bleeding. Fixed allocations never move and do not retain relocation pixels.
    [[nodiscard]] std::expected<TextureHandle, StarException>
    add_texture(Image const& image, bool borderPixels = true,
                Placement placementPolicy = Placement::Movable) {
        return place_texture(image, borderPixels, placementPolicy, true);
    }

    // Removes the given texture from the TextureAtlasSet and expires its handle.
    [[nodiscard]] std::expected<void, StarException> free_texture(TextureHandle const& texture);

    // Unlike compression, this can release the final page. Occupied cells
    // never move, including those still pinned by retained geometry.
    void release_empty_atlases() {
        while (!atlases_.empty() && !atlases_.back()->usedCellCount) {
            destroy_atlas_texture(atlases_.back()->atlasTexture);
            atlases_.pop_back();
        }
    }

    unsigned total_atlases() const;
    unsigned total_textures() const;
    float average_fill_level() const;

    // Takes images from sparsely filled atlases and moves them to less sparsely
    // filled atlases in an effort to free up room.  This method tages the atlas
    // with the lowest fill level and picks a texture from it, removes it, and
    // re-adds it to the AtlasSet.  It does this up to textureCount textures,
    // until it finds a texture where re-adding it to the texture atlas simply
    // moves the texture into the same atlas, at which point it stops.
    [[nodiscard]] std::expected<void, StarException>
    compression_pass(std::size_t textureCount = npos);

    // The number of atlases that the AtlasSet will attempt to fit a texture in
    // before creating a new atlas. Among the least-full candidate pages, try
    // the fullest first. Defaults to 3.
    unsigned texture_fit_tries() const;
    void set_texture_fit_tries(unsigned textureFitTries);
protected:
    // With growth disabled a successful empty handle means no free placement.
    [[nodiscard]] std::expected<TextureHandle, StarException>
    place_texture(Image const& image, bool borderPixels, Placement placementPolicy, bool grow);

    [[nodiscard]] virtual std::expected<AtlasTextureHandle, StarException>
    create_atlas_texture(Vec2U const& size, PixelFormat pixelFormat) = 0;
    virtual void destroy_atlas_texture(AtlasTextureHandle const& atlasTexture) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    copy_atlas_pixels(AtlasTextureHandle const& atlasTexture, Vec2U const& bottomLeft,
                      Image const& image) = 0;
private:
    struct TextureAtlas {
        AtlasTextureHandle atlasTexture;
        std::unique_ptr<bool[]> usedCells;
        std::size_t usedCellCount;
    };

    struct AtlasPlacement {
        std::optional<std::reference_wrapper<TextureAtlas>> atlas;
        bool borderPixels = false;
        RectU occupiedCells;
        RectU textureCoords;
    };

    struct TextureEntry : Texture {
        virtual ~TextureEntry() = default;

        void query_type(TypeQuery& query) const noexcept override {
            query_type_of<TextureEntry, Texture>(*this, query);
        }
        std::string_view dynamic_type_name() const noexcept override {
            return Star::type_name<TextureEntry>();
        }

        Vec2U image_size() const override;

        AtlasTextureHandle const& atlas_texture() const override;
        RectU atlas_texture_coordinates() const override;

        void set_locked(bool locked) override;

        bool expired() const override;

        Image relocationImage;  // Empty for a permanently fixed allocation.
        AtlasPlacement atlasPlacement;
        bool placementLocked = false;
    };

    void set_atlas_region_used_(TextureAtlas& textureAtlas, RectU const& region, bool used) const;

    [[nodiscard]] std::expected<std::optional<AtlasPlacement>, StarException>
    add_texture_to_atlas_(TextureAtlas& atlas, Image const& image, bool borderPixels);
    void sort_atlases_();

    std::size_t cell_count_() const {
        return square(std::size_t(atlasNumCells_));
    }

    unsigned atlasCellSize_;
    unsigned atlasNumCells_;
    unsigned textureFitTries_ = 3;

    List<std::unique_ptr<TextureAtlas>> atlases_;
    HashSet<std::shared_ptr<TextureEntry>> textures_;
};

template <typename AtlasTextureHandle>
TextureAtlasSet<AtlasTextureHandle>::TextureAtlasSet(unsigned cellSize, unsigned atlasNumCells)
    : atlasCellSize_(cellSize),
      atlasNumCells_(atlasNumCells) {}

template <typename AtlasTextureHandle>
Vec2U TextureAtlasSet<AtlasTextureHandle>::atlas_texture_size() const {
    auto extent = std::uint64_t(atlasCellSize_) * atlasNumCells_;
    if (extent > std::numeric_limits<unsigned>::max() ||
        cell_count_() > std::size_t(std::numeric_limits<std::ptrdiff_t>::max()))
        return Vec2U::filled(0);
    return Vec2U::filled(static_cast<unsigned>(extent));
}

template <typename AtlasTextureHandle>
void TextureAtlasSet<AtlasTextureHandle>::reset() {
    for (auto const& texture : textures_)
        texture->atlasPlacement.atlas.reset();

    for (auto const& atlas : atlases_)
        destroy_atlas_texture(atlas->atlasTexture);

    atlases_.clear();
    textures_.clear();
}

template <typename AtlasTextureHandle>
[[nodiscard]] auto
TextureAtlasSet<AtlasTextureHandle>::place_texture(Image const& image, bool borderPixels,
                                                   Placement placementPolicy, bool grow)
    -> std::expected<TextureHandle, StarException> {
    if (image.empty())
        return std::unexpected(
            TextureAtlasException("Empty image given in TextureAtlasSet::addTexture"));
    if (!fits_texture(image.size(), borderPixels))
        return std::unexpected(TextureAtlasException("Texture exceeds atlas dimensions"));
    if (!grow && (atlases_.empty() || atlases_.back()->usedCellCount == cell_count_()))
        return TextureHandle{};

    Image finalImage;
    if (borderPixels) {
        Vec2U imageSize = image.size();
        Vec2U finalImageSize = imageSize + Vec2U(2, 2);
        if (image.pixel_format() == PixelFormat::RGBA32) {
            constexpr std::size_t PIXEL_BYTES = bytes_per_pixel(PixelFormat::RGBA32);
            std::size_t sourceStride = std::size_t(imageSize[0]) * PIXEL_BYTES;
            std::size_t paddedStride = std::size_t(finalImageSize[0]) * PIXEL_BYTES;
            finalImage = Image::for_overwrite(finalImageSize, PixelFormat::RGBA32);
            auto source = image.span();
            auto padded = finalImage.span();

            for (std::size_t y = 0; y < imageSize[1]; ++y) {
                auto sourceRow = source.subspan(y * sourceStride, sourceStride);
                auto paddedRow = padded.subspan((y + 1) * paddedStride, paddedStride);
                std::memcpy(paddedRow.first<PIXEL_BYTES>().data(),
                            sourceRow.first<PIXEL_BYTES>().data(), PIXEL_BYTES);
                std::memcpy(paddedRow.subspan<PIXEL_BYTES>().data(), sourceRow.data(),
                            sourceStride);
                std::memcpy(paddedRow.last<PIXEL_BYTES>().data(),
                            sourceRow.last<PIXEL_BYTES>().data(), PIXEL_BYTES);
            }
            // Copy the already extended rows to include all four corners.
            std::memcpy(padded.data(), padded.subspan(paddedStride).data(), paddedStride);
            std::memcpy(padded.last(paddedStride).data(),
                        padded.subspan(std::size_t(imageSize[1]) * paddedStride).data(),
                        paddedStride);
        } else {
            // Preserve per-pixel conversion for other formats.
            finalImage = Image(finalImageSize, PixelFormat::RGBA32);
            for (unsigned y = 0; y < finalImageSize[1]; ++y) {
                for (unsigned x = 0; x < finalImageSize[0]; ++x) {
                    unsigned xind = std::clamp<unsigned>(x, 1, imageSize[0]) - 1;
                    unsigned yind = std::clamp<unsigned>(y, 1, imageSize[1]) - 1;
                    auto pixel = image.get_rgb(xind, yind);
                    if (!pixel)
                        return std::unexpected(std::move(pixel.error()));
                    finalImage.set32(x, y, *pixel);
                }
            }
        }
    } else {
        finalImage = image;
    }

    auto tryAtlas = [&](TextureAtlas& atlas) -> std::expected<TextureHandle, StarException> {
        auto placement = add_texture_to_atlas_(atlas, finalImage, borderPixels);
        if (!placement)
            return std::unexpected(std::move(placement.error()));
        if (!*placement)
            return TextureHandle{};

        auto textureEntry = std::make_shared<TextureEntry>();
        if (placementPolicy == Placement::Movable)
            textureEntry->relocationImage = std::move(finalImage);
        textureEntry->atlasPlacement = **placement;

        textures_.add(textureEntry);
        sort_atlases_();
        return textureEntry;
    };

    // Pages are sorted by decreasing occupancy; search only the candidate suffix.
    std::size_t startAtlas =
        atlases_.size() - std::min<std::size_t>(atlases_.size(), textureFitTries_);
    for (std::size_t i = startAtlas; i < atlases_.size(); ++i) {
        auto texture = tryAtlas(*atlases_[i]);
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        if (*texture)
            return std::move(*texture);
    }

    if (!grow)
        return TextureHandle{};

    // If we have not found an existing atlas to put the texture, need to create
    // a new atlas
    auto atlasTexture = create_atlas_texture(atlas_texture_size(), PixelFormat::RGBA32);
    if (!atlasTexture)
        return std::unexpected(std::move(atlasTexture.error()));
    atlases_.push_back(std::make_unique<TextureAtlas>(
        TextureAtlas{std::move(*atlasTexture), std::make_unique<bool[]>(cell_count_()), 0}));

    auto texture = tryAtlas(*atlases_[atlases_.size() - 1]);
    if (texture && *texture)
        return std::move(*texture);

    // Failed placement never commits occupancy; remove the newly allocated atlas.
    destroy_atlas_texture(atlases_[atlases_.size() - 1]->atlasTexture);
    atlases_.pop_back();
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    return std::unexpected(TextureAtlasException(
        "Could not add texture to new atlas in TextureAtlasSet::addTexture, too large"));
}

template <typename AtlasTextureHandle>
[[nodiscard]] std::expected<void, StarException>
TextureAtlasSet<AtlasTextureHandle>::free_texture(TextureHandle const& texture) {
    auto textureEntry = as<TextureEntry>(texture);
    if (!textureEntry || !textures_.contains(textureEntry))
        return std::unexpected(TextureAtlasException(
            "Texture does not belong to this atlas set or has already expired"));

    set_atlas_region_used_(textureEntry->atlasPlacement.atlas->get(),
                           textureEntry->atlasPlacement.occupiedCells, false);
    sort_atlases_();

    textureEntry->atlasPlacement.atlas.reset();
    textures_.remove(textureEntry);
    return {};
}

template <typename AtlasTextureHandle>
unsigned TextureAtlasSet<AtlasTextureHandle>::total_atlases() const {
    return atlases_.size();
}

template <typename AtlasTextureHandle>
unsigned TextureAtlasSet<AtlasTextureHandle>::total_textures() const {
    return textures_.size();
}

template <typename AtlasTextureHandle>
float TextureAtlasSet<AtlasTextureHandle>::average_fill_level() const {
    if (atlases_.empty())
        return 0.0f;

    float atlasFillLevelSum = 0.0f;
    for (auto const& atlas : atlases_)
        atlasFillLevelSum += atlas->usedCellCount / static_cast<float>(cell_count_());
    return atlasFillLevelSum / atlases_.size();
}

template <typename AtlasTextureHandle>
[[nodiscard]] std::expected<void, StarException>
TextureAtlasSet<AtlasTextureHandle>::compression_pass(std::size_t textureCount) {
    while (atlases_.size() > 1 && textureCount > 0) {
        // Find the least full atlas, If it is empty, remove it and start at the
        // next atlas.
        auto const& smallestAtlas = atlases_[atlases_.size() - 1];
        if (smallestAtlas->usedCellCount == 0) {
            destroy_atlas_texture(smallestAtlas->atlasTexture);
            atlases_.pop_back();
            continue;
        }

        // Find the smallest movable texture in the least occupied atlas.
        auto area = [](RectU const& cells) { return std::size_t(cells.width()) * cells.height(); };
        std::optional<std::reference_wrapper<TextureEntry>> smallestTexture;
        for (auto const& texture : textures_) {
            if (texture->placementLocked || texture->relocationImage.empty() ||
                std::addressof(texture->atlasPlacement.atlas->get()) != smallestAtlas.get())
                continue;
            if (!smallestTexture || area(texture->atlasPlacement.occupiedCells) <
                                        area(smallestTexture->get().atlasPlacement.occupiedCells))
                smallestTexture = std::ref(*texture);
        }

        // Stop if this page contains only fixed or temporarily locked textures.
        if (!smallestTexture)
            break;

        // Try to add the texture to any atlas that isn't the last (most empty) one
        std::size_t startAtlas =
            atlases_.size() - 1 - std::min<std::size_t>(atlases_.size() - 1, textureFitTries_);
        for (std::size_t i = startAtlas; i < atlases_.size() - 1; ++i) {
            auto& entry = smallestTexture->get();
            auto placement = add_texture_to_atlas_(*atlases_[i], entry.relocationImage,
                                                   entry.atlasPlacement.borderPixels);
            if (!placement)
                return std::unexpected(std::move(placement.error()));
            if (*placement) {
                set_atlas_region_used_(entry.atlasPlacement.atlas->get(),
                                       entry.atlasPlacement.occupiedCells, false);
                entry.atlasPlacement = **placement;
                smallestTexture.reset();
                sort_atlases_();
                break;
            }
        }

        // If we have not managed to move the smallest texture into any other
        // atlas, assume the atlas set is compressed enough and quit.
        if (smallestTexture)
            break;

        --textureCount;
    }
    return {};
}

template <typename AtlasTextureHandle>
unsigned TextureAtlasSet<AtlasTextureHandle>::texture_fit_tries() const {
    return textureFitTries_;
}

template <typename AtlasTextureHandle>
void TextureAtlasSet<AtlasTextureHandle>::set_texture_fit_tries(unsigned textureFitTries) {
    textureFitTries_ = textureFitTries;
}

template <typename AtlasTextureHandle>
Vec2U TextureAtlasSet<AtlasTextureHandle>::TextureEntry::image_size() const {
    return atlasPlacement.textureCoords.size();
}

template <typename AtlasTextureHandle>
AtlasTextureHandle const& TextureAtlasSet<AtlasTextureHandle>::TextureEntry::atlas_texture() const {
    return atlasPlacement.atlas->get().atlasTexture;
}

template <typename AtlasTextureHandle>
RectU TextureAtlasSet<AtlasTextureHandle>::TextureEntry::atlas_texture_coordinates() const {
    return atlasPlacement.textureCoords;
}

template <typename AtlasTextureHandle>
void TextureAtlasSet<AtlasTextureHandle>::TextureEntry::set_locked(bool locked) {
    if (!relocationImage.empty())
        placementLocked = locked;
}

template <typename AtlasTextureHandle>
bool TextureAtlasSet<AtlasTextureHandle>::TextureEntry::expired() const {
    return !atlasPlacement.atlas;
}

template <typename AtlasTextureHandle>
void TextureAtlasSet<AtlasTextureHandle>::set_atlas_region_used_(TextureAtlas& textureAtlas,
                                                                 RectU const& region,
                                                                 bool used) const {
    auto width = region.width();
    for (unsigned y = region.y_min(); y < region.y_max(); ++y) {
        auto& first = textureAtlas.usedCells[std::size_t(y) * atlasNumCells_ + region.x_min()];
        auto row = std::span(std::addressof(first), width);
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed(
                std::ranges::none_of(row, [used](bool value) { return value == used; }));
        if (width == 1)
            first = used;
        else
            std::ranges::fill(row, used);
    }
    auto count = std::size_t(width) * region.height();
    if (used)
        textureAtlas.usedCellCount += count;
    else
        textureAtlas.usedCellCount -= count;
}

template <typename AtlasTextureHandle>
void TextureAtlasSet<AtlasTextureHandle>::sort_atlases_() {
    std::sort(atlases_.begin(), atlases_.end(),
              [](auto const& a1, auto const& a2) { return a1->usedCellCount > a2->usedCellCount; });
}

template <typename AtlasTextureHandle>
[[nodiscard]] auto TextureAtlasSet<AtlasTextureHandle>::add_texture_to_atlas_(TextureAtlas& atlas,
                                                                              Image const& image,
                                                                              bool borderPixels)
    -> std::expected<std::optional<AtlasPlacement>, StarException> {
    bool found = false;
    // Minimum cell indexes where this texture fits in this atlas.
    unsigned fitCellX = 0;
    unsigned fitCellY = 0;

    Vec2U imageSize = image.size();

    // Number of cells this image will take.
    unsigned numCellsX = 1 + (imageSize[0] - 1) / atlasCellSize_;
    unsigned numCellsY = 1 + (imageSize[1] - 1) / atlasCellSize_;

    for (std::size_t cellY = 0; cellY <= atlasNumCells_ - numCellsY; ++cellY) {
        for (std::size_t cellX = 0; cellX <= atlasNumCells_ - numCellsX; ++cellX) {
            // Check this box of numCellsX x numCellsY for fit.
            found = true;
            std::size_t fx;
            std::size_t fy;
            for (fy = cellY; fy < cellY + numCellsY; ++fy) {
                for (fx = cellX; fx < cellX + numCellsX; ++fx) {
                    if (atlas.usedCells[fy * atlasNumCells_ + fx]) {
                        found = false;
                        break;
                    }
                }
                if (!found)
                    break;
            }
            if (!found) {
                // If it does not fit, then we can skip to the block past the first
                // horizontal used block;
                cellX = fx;
            } else {
                fitCellX = cellX;
                fitCellY = cellY;
                break;
            }
        }
        if (found)
            break;
    }

    if (!found)
        return std::nullopt;

    Vec2U offset{fitCellX * atlasCellSize_, fitCellY * atlasCellSize_};
    auto copied = copy_atlas_pixels(atlas.atlasTexture, offset, image);
    if (!copied)
        return std::unexpected(std::move(copied.error()));
    auto occupied = RectU::with_size({fitCellX, fitCellY}, {numCellsX, numCellsY});
    set_atlas_region_used_(atlas, occupied, true);
    auto inset = Vec2U::filled(borderPixels ? 1u : 0u);
    AtlasPlacement atlasPlacement{std::ref(atlas), borderPixels, occupied,
                                  RectU::with_size(offset + inset, imageSize - inset - inset)};
    return atlasPlacement;
}

}  // namespace Star

export module star.texture_atlas;

export namespace Star {
using ::Star::TextureAtlasExceptionTag;
using ::Star::TextureAtlasException;
using ::Star::TextureAtlasSet;
}  // namespace Star
