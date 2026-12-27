module;

import std;
import star.format;
import star.image;
import star.image_processing;
import star.vector;

namespace Star {

// One ledger per application, never per parsed group or cached operation. A
// local sprite is not proof that its appended directives are local as well.
class ImageOperationBudget {
public:
    enum class Target { Image, Glyph };

    explicit ImageOperationBudget(Target target = Target::Image)
        : glyph_(target == Target::Glyph), remaining_(glyph_ ? 4u << 20 : 128u << 20) {}

    bool fits(Vec2U size, unsigned bytesPerPixel) const {
        unsigned edge = glyph_ ? 512 : 16384;
        std::uint64_t bytes = glyph_ ? 256u << 10 : 64u << 20;
        return size[0] <= edge && size[1] <= edge &&
               std::uint64_t(size[0]) * size[1] * std::max(bytesPerPixel, 4u) <= bytes;
    }

    // Estimate the work in sampled pixels, not just the final texture size.
    // Fused kernels pass only the window they actually allocate and visit.
    bool charge(Vec2U size, unsigned bytesPerPixel, std::uint64_t samples = 1) {
        auto pixels = std::max(std::uint64_t(size[0]) * size[1], std::uint64_t{1});
        samples = std::max(samples, std::uint64_t{1});
        if (!fits(size, bytesPerPixel) || pixels > remaining_ / samples) {
            exhausted_ = true;
            return false;
        }
        remaining_ -= pixels * samples;
        return true;
    }

    static unsigned scale_samples(ScaleImageOperation::Mode mode) {
        return mode == ScaleImageOperation::Nearest    ? 1
               : mode == ScaleImageOperation::Bilinear ? 4
                                                        : 16;
    }

    [[nodiscard]] std::expected<Vec2U, StarException>
    plan(ImageOperation const& operation, Vec2U size, unsigned bytesPerPixel);
    [[nodiscard]] std::expected<void, StarException>
    apply(ImageOperation const& operation, Image& image, ImageReferenceCallback refCallback = {});

    bool exhausted() const {
        return exhausted_;
    }

    static ImageOperationException error() {
        return ImageOperationException("Image directive exceeds the size or processing budget", false);
    }
private:
    bool glyph_;
    bool exhausted_ = false;
    std::uint64_t remaining_;
};

}  // namespace Star

export module star.image_operation_budget;

export namespace Star {
using ::Star::ImageOperationBudget;
}  // namespace Star
