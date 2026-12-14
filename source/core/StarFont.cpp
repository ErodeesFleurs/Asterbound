module;
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
import std;
import star.file;
import star.format;
import star.string;
import star.font_bitmap;
import star.byte_array;

module star.font;

namespace Star {

constexpr int FONT_LOAD_FLAGS = FT_LOAD_NO_SVG | FT_LOAD_COLOR;

struct FontLibrary::Context {
    struct LibraryDeleter {
        void operator()(FT_Library library) const noexcept {
            FT_Done_FreeType(library);
        }
    };
    std::unique_ptr<FT_LibraryRec_, LibraryDeleter> library;
    std::mutex mutex;
};

std::expected<FontLibrary, StarException> FontLibrary::create() {
    FontLibrary result;
    result.context_ = std::make_shared<Context>();
    if (FT_Init_FreeType(std::out_ptr(result.context_->library)))
        return std::unexpected(FontException("Could not initialize FreeType library."));
    return result;
}
FontLibrary::~FontLibrary() = default;

void Font::FaceDeleter::operator()(FT_Face face) const noexcept {
    std::lock_guard lock(context->mutex);
    FT_Done_Face(face);
}

std::expected<Font::Face, StarException>
Font::open_face_(std::shared_ptr<FontLibrary::Context> context,
                 std::shared_ptr<ByteArray const> bytes) {
    if (!context)
        return std::unexpected(FontException("Font library is not initialized"));
    if (!bytes || bytes->empty())
        return std::unexpected(FontException("Font buffer is null or empty"));
    if (!std::in_range<FT_Long>(bytes->size()))
        return std::unexpected(FontException("Font buffer is too large for FreeType"));

    Face face{nullptr, FaceDeleter{std::move(context), std::move(bytes)}};
    auto const& backing = face.get_deleter();
    {
        std::lock_guard lock(backing.context->mutex);
        if (FT_New_Memory_Face(backing.context->library.get(),
                               reinterpret_cast<FT_Byte const*>(backing.bytes->span().data()),
                               static_cast<FT_Long>(backing.bytes->size()), 0, std::out_ptr(face)))
            return std::unexpected(FontException("Could not load font from buffer"));
    }
    return face;
}

std::expected<std::shared_ptr<Font>, StarException>
Font::load(FontLibrary const& library, String const& filename, unsigned pixelSize) {
    auto bytes = File::read_file(filename);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    return load(library, std::make_shared<ByteArray>(std::move(*bytes)), pixelSize);
}

std::expected<std::shared_ptr<Font>, StarException>
Font::load(FontLibrary const& library, std::shared_ptr<ByteArray const> bytes, unsigned pixelSize) {
    if (bytes && std::string_view(bytes->span()).starts_with("wOF2")) {
        // Keep the decoded SFNT data shared by clones, rather than asking FreeType
        // to decompress the same WOFF2 font for every text painter.
        auto compressed = open_face_(library.context_, std::move(bytes));
        if (!compressed)
            return std::unexpected(std::move(compressed.error()));
        FT_ULong size = 0;
        if (FT_Load_Sfnt_Table(compressed->get(), 0, 0, nullptr, &size) || size == 0 ||
            size > ByteArray::max_size() || !std::in_range<FT_Long>(size))
            return std::unexpected(FontException("Could not read decoded font size"));
        auto decoded = std::make_shared<ByteArray>();
        decoded->resize(size);
        if (FT_Load_Sfnt_Table(compressed->get(), 0, 0,
                               reinterpret_cast<FT_Byte*>(decoded->span().data()), &size) ||
            size != decoded->size())
            return std::unexpected(FontException("Could not read decoded font data"));
        bytes = std::move(decoded);
    }
    return create_(library.context_, std::move(bytes), pixelSize, 0);
}

std::expected<std::shared_ptr<Font>, StarException>
Font::create_(std::shared_ptr<FontLibrary::Context> context, std::shared_ptr<ByteArray const> bytes,
              unsigned pixelSize, std::uint8_t alphaThreshold) {
    auto face = open_face_(std::move(context), std::move(bytes));
    if (!face)
        return std::unexpected(std::move(face.error()));
    pixelSize = std::max(1u, pixelSize);
    if (FT_Set_Pixel_Sizes(face->get(), pixelSize, 0))
        return std::unexpected(
            FontException::format("Cannot set font pixel size to: {}", pixelSize));
    return std::make_shared<Font>(ConstructionKey{}, std::move(*face), pixelSize, alphaThreshold);
}

Font::Font(ConstructionKey, Face face, unsigned pixelSize, std::uint8_t alphaThreshold)
    : face_(std::move(face)),
      pixelSize_(pixelSize),
      alphaThreshold_(alphaThreshold) {}

Font::~Font() = default;

std::expected<std::shared_ptr<Font>, StarException> Font::clone() const {
    auto const& backing = face_.get_deleter();
    return create_(backing.context, backing.bytes, pixelSize_, alphaThreshold_);
}

std::expected<void, StarException> Font::set_pixel_size(unsigned pixelSize) {
    pixelSize = std::max(1u, pixelSize);
    if (pixelSize_ == pixelSize)
        return {};
    if (FT_Set_Pixel_Sizes(face_.get(), pixelSize, 0))
        return std::unexpected(
            FontException::format("Cannot set font pixel size to: {}", pixelSize));
    pixelSize_ = pixelSize;
    return {};
}

unsigned Font::glyph_index_(String::Char c) const noexcept {
    // Direct mapped, size independent. Reserve a zero tag for unused slots,
    // not a zero index: missing characters also benefit from caching.
    auto tag = (std::uint64_t{c} + 1) << 32;
    auto& entry = glyphIndices_[c % glyphIndices_.size()];
    auto cached = entry.load(std::memory_order_relaxed);
    if ((cached >> 32) == (tag >> 32))
        return static_cast<std::uint32_t>(cached);
    auto index = FT_Get_Char_Index(face_.get(), c);
    entry.store(tag | index, std::memory_order_relaxed);
    return index;
}

unsigned Font::loaded_width_() const noexcept {
    return (face_->glyph->linearHoriAdvance + 32768) / 65536;
}

std::expected<unsigned, StarException> Font::width(String::Char c, unsigned pixelSize) {
    pixelSize = std::max(1u, pixelSize);
    auto key = std::pair(c, pixelSize);
    if (auto width = widthCache_.maybe(key))
        return *width;

    auto sized = set_pixel_size(pixelSize);
    if (!sized)
        return std::unexpected(std::move(sized.error()));
    // Without a charmap FT_Load_Char interprets the character as a glyph ID.
    auto index = face_->charmap ? glyph_index_(c) : static_cast<unsigned>(c);
    if (FT_Load_Glyph(face_.get(), index, FONT_LOAD_FLAGS))
        return std::unexpected(
            FontException::format("Cannot load font character: {}", static_cast<std::uint32_t>(c)));
    auto width = loaded_width_();
    widthCache_.insert(key, width);
    return width;
}

std::expected<RenderedGlyph, StarException> Font::render(String::Char c) {
    if (FT_Load_Glyph(face_.get(), glyph_index_(c), FONT_LOAD_FLAGS))
        return std::unexpected(
            FontException::format("Cannot load font glyph: {}", static_cast<std::uint32_t>(c)));

    auto width = loaded_width_();
    if (FT_Render_Glyph(face_->glyph, FT_RENDER_MODE_NORMAL))
        return std::unexpected(
            FontException::format("Cannot render font glyph: {}", static_cast<std::uint32_t>(c)));

    auto const& slot = *face_->glyph;
    auto glyph = render_font_bitmap(slot.bitmap, slot.bitmap_left, slot.bitmap_top, pixelSize_,
                                    alphaThreshold_);
    if (glyph && face_->charmap)
        widthCache_.insert(std::pair(c, pixelSize_), width);
    return glyph;
}

bool Font::exists(String::Char c) const noexcept {
    return glyph_index_(c) != 0;
}

}  // namespace Star
