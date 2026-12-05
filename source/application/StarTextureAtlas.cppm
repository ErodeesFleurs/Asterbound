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

        // A locked texture will never be moved during compression, so its
        // atlasTexture and textureCoordinates will not change.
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

    // Removes all existing textures and destroys all texture atlases.
    void reset();

    // Adds texture to some TextureAtlas.  Texture must fit in a single atlas
    // texture, otherwise an error is returned. Returns an owning handle to the
    // texture. If borderPixels is true, then fills a 1px border around the
    // given image in the atlas with the nearest color value, to prevent
    // bleeding.
    [[nodiscard]] std::expected<TextureHandle, StarException> add_texture(Image const& image,
                                                                          bool borderPixels = true);

    // Removes the given texture from the TextureAtlasSet and expires its handle.
    [[nodiscard]] std::expected<void, StarException> free_texture(TextureHandle const& texture);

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
    // before giving up and creating a new atlas.  Tries in order of least full
    // to most full.  Defaults to 3.
    unsigned texture_fit_tries() const;
    void set_texture_fit_tries(unsigned textureFitTries);
protected:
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
        unsigned usedCellCount;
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

        // A locked texture will never be moved during compression, so its
        // atlasTexture and textureCoordinates will not change.
        void set_locked(bool locked) override;

        bool expired() const override;

        Image textureImage;
        AtlasPlacement atlasPlacement;
        bool placementLocked = false;
    };

    void set_atlas_region_used_(TextureAtlas& textureAtlas, RectU const& region, bool used) const;

    [[nodiscard]] std::expected<std::optional<AtlasPlacement>, StarException>
    add_texture_to_atlas_(TextureAtlas& atlas, Image const& image, bool borderPixels);
    void sort_atlases_();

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
    return Vec2U::filled(atlasCellSize_ * atlasNumCells_);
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
[[nodiscard]] auto TextureAtlasSet<AtlasTextureHandle>::add_texture(Image const& image,
                                                                    bool borderPixels)
    -> std::expected<TextureHandle, StarException> {
    if (image.empty())
        return std::unexpected(
            TextureAtlasException("Empty image given in TextureAtlasSet::addTexture"));

    Image finalImage;
    if (borderPixels) {
        Vec2U imageSize = image.size();
        Vec2U finalImageSize = imageSize + Vec2U(2, 2);
        finalImage = Image(finalImageSize, PixelFormat::RGBA32);

        // Fill 1px border on all sides of the image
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
        textureEntry->textureImage = std::move(finalImage);
        textureEntry->atlasPlacement = **placement;

        textures_.add(textureEntry);
        sort_atlases_();
        return textureEntry;
    };

    // Try the first 'm_textureFitTries' atlases to see if we can fit a given
    // texture in an existing atlas.  Do this from the most full to the least
    // full atlas to maximize compression.
    std::size_t startAtlas =
        atlases_.size() - std::min<std::size_t>(atlases_.size(), textureFitTries_);
    for (std::size_t i = startAtlas; i < atlases_.size(); ++i) {
        auto texture = tryAtlas(*atlases_[i]);
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        if (*texture)
            return std::move(*texture);
    }

    // If we have not found an existing atlas to put the texture, need to create
    // a new atlas
    auto atlasTexture = create_atlas_texture(atlas_texture_size(), PixelFormat::RGBA32);
    if (!atlasTexture)
        return std::unexpected(std::move(atlasTexture.error()));
    atlases_.push_back(std::make_unique<TextureAtlas>(
        TextureAtlas{std::move(*atlasTexture),
                     std::unique_ptr<bool[]>(new bool[atlasNumCells_ * atlasNumCells_]()), 0}));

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
        atlasFillLevelSum += atlas->usedCellCount / (float)square(atlasNumCells_);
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

        // Loop over the currently loaded textures to find the smallest texture in
        // the smallest atlas that is not locked.
        std::optional<std::reference_wrapper<TextureEntry>> smallestTexture;
        for (auto const& texture : textures_) {
            if (std::addressof(texture->atlasPlacement.atlas->get()) ==
                std::addressof(*smallestAtlas)) {
                if (!texture->placementLocked) {
                    if (!smallestTexture ||
                        texture->atlasPlacement.occupiedCells.volume() <
                            smallestTexture->get().atlasPlacement.occupiedCells.volume())
                        smallestTexture = std::ref(*texture);
                }
            }
        }

        // If we were not able to find a smallest texture because the texture is
        // locked, then simply stop.  TODO: This could be done better, this will
        // prevent compressing textures that are not from the smallest atlas if the
        // smallest atlas has only locked textures.
        if (!smallestTexture)
            break;

        // Try to add the texture to any atlas that isn't the last (most empty) one
        std::size_t startAtlas =
            atlases_.size() - 1 - std::min<std::size_t>(atlases_.size() - 1, textureFitTries_);
        for (std::size_t i = startAtlas; i < atlases_.size() - 1; ++i) {
            auto& entry = smallestTexture->get();
            auto placement = add_texture_to_atlas_(*atlases_[i], entry.textureImage,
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
    if (atlasPlacement.borderPixels)
        return textureImage.size() - Vec2U(2, 2);
    else
        return textureImage.size();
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
    for (unsigned y = region.y_min(); y < region.y_max(); ++y) {
        for (unsigned x = region.x_min(); x < region.x_max(); ++x) {
            auto& val = textureAtlas.usedCells[y * atlasNumCells_ + x];
            bool oldVal = val;
            val = used;
            if (oldVal && !val) {
                if constexpr (Star::DEBUG_ENABLED) {
                    Star::star_assert_failed((textureAtlas.usedCellCount != 0));
                }
                textureAtlas.usedCellCount -= 1;
            } else if (!oldVal && used) {
                textureAtlas.usedCellCount += 1;
                if constexpr (Star::DEBUG_ENABLED) {
                    Star::star_assert_failed(
                        (textureAtlas.usedCellCount <= square(atlasNumCells_)));
                }
            }
        }
    }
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
    std::size_t numCellsX = (imageSize[0] + atlasCellSize_ - 1) / atlasCellSize_;
    std::size_t numCellsY = (imageSize[1] + atlasCellSize_ - 1) / atlasCellSize_;

    if (numCellsX > atlasNumCells_ || numCellsY > atlasNumCells_)
        return std::nullopt;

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

    auto copied =
        copy_atlas_pixels(atlas.atlasTexture,
                          Vec2U(fitCellX * atlasCellSize_, fitCellY * atlasCellSize_), image);
    if (!copied)
        return std::unexpected(std::move(copied.error()));
    set_atlas_region_used_(atlas,
                           RectU::with_size({fitCellX, fitCellY},
                                            {(unsigned)numCellsX, (unsigned)numCellsY}),
                           true);

    AtlasPlacement atlasPlacement{std::ref(atlas), borderPixels, {}, {}};
    atlasPlacement.occupiedCells =
        RectU::with_size(Vec2U(fitCellX, fitCellY), Vec2U(numCellsX, numCellsY));
    if (borderPixels)
        atlasPlacement.textureCoords =
            RectU::with_size(Vec2U(fitCellX * atlasCellSize_ + 1, fitCellY * atlasCellSize_ + 1),
                             imageSize - Vec2U(2, 2));
    else
        atlasPlacement.textureCoords =
            RectU::with_size(Vec2U(fitCellX * atlasCellSize_, fitCellY * atlasCellSize_),
                             imageSize);
    return atlasPlacement;
}

}  // namespace Star

export module star.texture_atlas;

export namespace Star {
using ::Star::TextureAtlasExceptionTag;
using ::Star::TextureAtlasException;
using ::Star::TextureAtlasSet;
}  // namespace Star
