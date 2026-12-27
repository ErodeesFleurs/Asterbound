export module star.fault_isolation;

import star.format;
import star.json;
import star.assets;
import star.image;
import star.image_processing;
import star.animated_part_set;

export namespace Star {

// Eligibility, not permission to discard a failed tick. The caller owns the
// rollback boundary. Never classify a combined operation/cleanup error here:
// with_related preserves only the primary error's type.
template <typename... LocalErrors>
[[nodiscard]] bool recoverable_content_error(StarException const& error) noexcept {
    if (error.has_related_error())
        return false;
    return error.is<JsonException>() || error.is<JsonParsingException>() ||
           error.is<AssetException>() || error.is<ImageException>() ||
           error.is<ImageOperationException>() || error.is<AnimatedPartSetException>() ||
           (error.is<LocalErrors>() || ...);
}

}  // namespace Star
