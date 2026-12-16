module;
import std;

export module star.resource_budget;

export namespace Star {

// Soft retention limits, not allocation limits: published data, active users
// and in-flight GPU work must remain valid even at a zero cache budget.
struct ResourceBudget {
    std::uint64_t rawBytes = 128ull << 20;
    std::uint64_t jsonBytes = 128ull << 20;
    std::uint64_t imageBytes = 512ull << 20;
    std::uint64_t audioBytes = 256ull << 20;
    std::uint64_t fontBytes = 64ull << 20;
    std::uint64_t textureBytes = 512ull << 20;
    std::uint64_t glyphBytes = 64ull << 20;
    std::uint64_t atlasBytes = 256ull << 20;
    std::size_t retirePerFrame = 128;
};

struct ResourceUsage {
    std::uint64_t rawBytes = 0;
    std::uint64_t jsonBytes = 0;
    std::uint64_t imageBytes = 0;
    std::uint64_t audioBytes = 0;
    std::uint64_t fontBytes = 0;
    std::uint64_t textureBytes = 0;
    std::uint64_t glyphBytes = 0;
    std::uint64_t atlasBytes = 0;
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t evictions = 0;
    std::uint64_t reusedJson = 0;
    std::uint64_t reusedImages = 0;
    std::uint64_t retired = 0;
    std::uint64_t pendingRetirements = 0;

    std::optional<double> hit_rate() const noexcept {
        if (!hits && !misses)
            return {};
        return static_cast<double>(hits) /
               (static_cast<double>(hits) + static_cast<double>(misses));
    }
    ResourceUsage& operator+=(ResourceUsage const& other) noexcept {
        return combine_(other, std::plus{});
    }
    ResourceUsage& operator-=(ResourceUsage const& other) noexcept {
        return combine_(other, std::minus{});
    }
private:
    ResourceUsage& combine_(ResourceUsage const& other, auto op) noexcept {
        rawBytes = op(rawBytes, other.rawBytes);
        jsonBytes = op(jsonBytes, other.jsonBytes);
        imageBytes = op(imageBytes, other.imageBytes);
        audioBytes = op(audioBytes, other.audioBytes);
        fontBytes = op(fontBytes, other.fontBytes);
        textureBytes = op(textureBytes, other.textureBytes);
        glyphBytes = op(glyphBytes, other.glyphBytes);
        atlasBytes = op(atlasBytes, other.atlasBytes);
        hits = op(hits, other.hits);
        misses = op(misses, other.misses);
        evictions = op(evictions, other.evictions);
        reusedJson = op(reusedJson, other.reusedJson);
        reusedImages = op(reusedImages, other.reusedImages);
        retired = op(retired, other.retired);
        pendingRetirements = op(pendingRetirements, other.pendingRetirements);
        return *this;
    }
};

// Render caches and the device may outlive their originating content snapshot.
class ResourceLedger final {
public:
    void add(ResourceUsage const& delta) {
        std::lock_guard lock(mutex_);
        usage_ += delta;
    }
    void remove(ResourceUsage const& delta) {
        std::lock_guard lock(mutex_);
        usage_ -= delta;
    }
    ResourceUsage usage() const {
        std::lock_guard lock(mutex_);
        return usage_;
    }
private:
    mutable std::mutex mutex_;
    ResourceUsage usage_;
};

}  // namespace Star
