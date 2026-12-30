module;

import std;
import star.string;
import star.format;
import star.json;
import star.perlin;
import star.lru_cache;
import star.math_common;

namespace Star {
class Assets;
class RandomService;

struct TerrainExceptionTag {
    static constexpr std::string_view name() {
        return "TerrainException";
    }
};
using TerrainException = StarError<TerrainExceptionTag, StarException>;

struct TerrainSelectorParameters {
    explicit TerrainSelectorParameters(RandomService& random);
    [[nodiscard]] static std::expected<TerrainSelectorParameters, StarException>
    create(Json const& v);

    Json to_json() const;

    TerrainSelectorParameters with_seed(std::uint64_t seed) const;
    TerrainSelectorParameters with_commonality(float commonality) const;

    unsigned worldWidth;
    float baseHeight;
    std::uint64_t seed;
    float commonality;
private:
    TerrainSelectorParameters() = default;
};

struct TerrainSelector {
    TerrainSelector(String type, Json config, TerrainSelectorParameters parameters);
    virtual ~TerrainSelector();

    // Returns a float signifying the "solid-ness" of a block, >= 0.0 should be
    // considered solid, < 0.0 should be considered open space.
    [[nodiscard]] virtual std::expected<float, StarException> get(int x, int y) const = 0;

    // Private to one selector and one x during a vertical scan. General 2-D
    // selectors still evaluate each y; only axis-independent terms are reusable.
    struct Column {
        std::optional<float> xShift, yShift;
        std::optional<std::pair<float, float>> islandLevels;
    };
    [[nodiscard]] virtual std::expected<float, StarException>
    get_in_column(int x, int y, Column&) const {
        return get(x, y);
    }

    struct CaveStats {
        std::uint64_t foreground{}, background{}, shared{};
        std::uint64_t worm{}, karst{}, sectorHits{}, sectorBuilds{}, noise{}, batches{};
        std::uint64_t nodes{}, coarse{}, refined{}, exact{};
        void merge(CaveStats const& other);
    };

    struct CaveSector {
        int size, x, y;
        std::vector<float> values;
        float maxValue{};

        CaveSector(int size, int x, int y)
            : size(size), x(x), y(y), values(std::size_t(size) * size) {}

        float get(int px, int py) const {
            float value = values[(px - x) + std::size_t(py - y) * size];
            return value > 0 ? value : -maxValue;
        }
    };
    struct CavePin {
        std::optional<std::reference_wrapper<TerrainSelector const>> owner;
        int x{}, y{};
        std::shared_ptr<CaveSector const> sector;
    };

    // One synchronous partition of one immutable layout. No cache keys or
    // selector references survive a layout revision, including at the seam.
    struct CaveContext {
        std::array<CavePin, 16> pins;
        std::optional<std::reference_wrapper<CaveStats>> stats;
        bool signOnly = false;
        bool batch = false;

        struct Grid {
            std::optional<std::reference_wrapper<TerrainSelector const>> owner;
            int x, y;
            unsigned ready{};
            std::array<float, 9> values;
        };
        std::array<Grid, 8> grids;
        unsigned nextGrid = 0;

        // One selector owns either a density column or a pair of shifts.
        // Keep both fields of a displacement together; never reuse a lane
        // between selectors even when the noise inputs happen to coincide.
        struct Lanes {
            std::optional<std::reference_wrapper<TerrainSelector const>> owner;
            int x, y;
            std::array<float, 4> values, offsets;
        };
        // At a horizontal seam the same cell can contribute several images.
        // Keep their columns independently, including both blended strata.
        std::array<Lanes, 16> lanes;
        unsigned used = 0, nextLane = 0;
        std::optional<unsigned> worldX;

        void begin_column(unsigned x) {
            if (worldX != x) {
                worldX = x;
                used = nextLane = 0;
            }
        }

        Lanes& column(TerrainSelector const& field, int x, int bottom) {
            for (unsigned i = 0; i < used; ++i) {
                auto& entry = lanes[i];
                if (entry.owner && &entry.owner->get() == &field && entry.x == x) {
                    if (entry.y != bottom)
                        entry.owner.reset();
                    return entry;
                }
            }
            auto& entry = lanes[used < lanes.size() ? used++ : nextLane++ % lanes.size()];
            entry.owner.reset();
            return entry;
        }

        struct Island {
            std::optional<std::reference_wrapper<TerrainSelector const>> owner;
            int x;
            Column column;
        };
        std::array<Island, 4> islands;
        unsigned nextIsland = 0;
    };

    // Only sign-preserving operators can propagate signOnly to a child.
    [[nodiscard]] virtual std::expected<float, StarException>
    get_cave(int x, int y, CaveContext&) const {
        return get(x, y);
    }
    // Only the terrain channel opts into this contract. Exact selectors may
    // contain discrete features; Affine and Smooth accept floating coordinates.
    // Warped maps each tile exactly before sampling a smooth child field.
    enum class Density { Exact, Affine, Smooth, Warped };
    struct DensityPoint {
        std::reference_wrapper<TerrainSelector const> field;
        int x;
        int y;
    };

    bool has_continuous_density() const {
        return density == Density::Affine || density == Density::Smooth;
    }
    [[nodiscard]] virtual std::expected<float, StarException> continuous(float x, float y) const;
    [[nodiscard]] virtual std::expected<DensityPoint, StarException>
    density_point(int x, int y, Column& column) const;

    String type;
    Json config;
    TerrainSelectorParameters parameters;
    Density density = Density::Exact;
    bool smoothMask = false;  // Also smooth after clamping to the mix interval [-1, 1].
protected:
    // Tile transforms truncate the final float sum toward zero, not the offset.
    // INT_MAX rounds up to the exclusive upper bound in single precision.
    static bool fits_tile(float const& value) {
        return is_finite(value) && value >= -0x1p31f && value < 0x1p31f;
    }

    // Preserve the seeded terrain's float angle and float radius products
    // between the two double-precision operations.
    static std::pair<float, float> wrapped_noise_point(int x, int width) {
        float const angle = static_cast<float>(2 * std::numbers::pi * x / width);
        float const scale = static_cast<float>(width);
        return {static_cast<float>((std::cos(angle) * scale) / (2 * std::numbers::pi)),
                static_cast<float>((std::sin(angle) * scale) / (2 * std::numbers::pi))};
    }

    enum class NoiseBand { Unsafe, Rough, Smooth, Gentle };
    static NoiseBand noise_band(PerlinF const& noise, float const& x, float const& y);
};

// Only completed values enter the bounded LRU. In-flight keys are independent:
// even a capacity-one cache cannot evict a build that another worker is joining.
template <typename Key, typename Value>
class CaveCache {
    using Result = std::expected<std::shared_ptr<Value const>, StarException>;
    struct Pending {
        explicit Pending(Key key) : key(key) {}
        Key key;
        std::once_flag once;
        Result result;
    };
public:
    void set_capacity(std::size_t capacity) {
        ready_.set_capacity(capacity);
    }

    template <typename Build>
    [[nodiscard]] Result get(Key const& key, Build&& build) const {
        std::shared_ptr<Pending> pending;
        {
            std::lock_guard lock(mutex_);
            if (auto cached = ready_.find_ref(key))
                return cached->get();
            auto it = std::ranges::find(pending_, key, &Pending::key);
            if (it == pending_.end()) {
                pending = std::make_shared<Pending>(key);
                pending_.push_back(pending);
            } else {
                pending = *it;
            }
        }
        std::call_once(pending->once, [&] {
            pending->result = build(key);
            std::lock_guard lock(mutex_);
            std::erase(pending_, pending);
            if (pending->result)
                (void)ready_.get(key, [&](Key const&) { return *pending->result; });
        });
        return pending->result;
    }

    template <typename Build>
    [[nodiscard]] std::expected<float, StarException>
    sample(TerrainSelector const& owner, int x, int y, int size,
           std::optional<std::reference_wrapper<TerrainSelector::CaveContext>> context,
           Build&& build) const
    requires std::same_as<Value, TerrainSelector::CaveSector>
    {
        // The containing sector is unique. Test its full extent before doing
        // either signed division, and borrow the pinned value without a refcount.
        std::size_t slot = 0;
        if (context) {
            auto& scan = context->get();
            for (; slot < scan.pins.size(); ++slot) {
                auto const& pin = scan.pins[slot];
                if (!pin.owner)
                    break;
                if (std::addressof(pin.owner->get()) == std::addressof(owner) &&
                    unsigned(x) - unsigned(pin.x) < unsigned(size) &&
                    unsigned(y) - unsigned(pin.y) < unsigned(size)) {
                    if (scan.stats)
                        ++scan.stats->get().sectorHits;
                    return pin.sector->get(x, y);
                }
            }
        }

        // Sector builders use signed tile origins and exclusive end coordinates.
        auto const left = std::int64_t(x) - positive_mod(x, size);
        auto const bottom = std::int64_t(y) - positive_mod(y, size);
        if (!std::in_range<int>(std::min(left, bottom)) ||
            !std::in_range<int>(std::max(left, bottom) + size))
            return std::unexpected(TerrainException("Cave sector outside tile coordinate range"));
        Key key(static_cast<int>(left), static_cast<int>(bottom));
        auto sector = get(key, [&](Key const& origin) {
            if (context && context->get().stats)
                ++context->get().stats->get().sectorBuilds;
            return build(origin);
        });
        if (!sector)
            return std::unexpected(std::move(sector.error()));
        float value = (*sector)->get(x, y);
        if (context) {
            auto& pins = context->get().pins;
            // Keep the newest sectors first; a pin owns its data across LRU eviction.
            auto last = pins.begin() + std::min(slot, pins.size() - 1);
            std::move_backward(pins.begin(), last, last + 1);
            pins.front() = {std::cref(owner), key[0], key[1], std::move(*sector)};
        }
        return value;
    }
private:
    mutable std::mutex mutex_;
    mutable HashLruCache<Key, std::shared_ptr<Value const>> ready_;
    mutable std::vector<std::shared_ptr<Pending>> pending_;
};

class TerrainDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit TerrainDatabase(ConstructionKey) {}
    [[nodiscard]] static std::expected<std::shared_ptr<TerrainDatabase>, StarException>
    create(Assets const& assets);

    [[nodiscard]] std::expected<std::shared_ptr<TerrainSelector const>, StarException>
    create_selector_type(String const& type, Json const& config,
                         TerrainSelectorParameters const& parameters) const;

    [[nodiscard]] std::expected<std::shared_ptr<TerrainSelector const>, StarException>
    create_named_selector(String const& name, TerrainSelectorParameters const& parameters) const;

    Json store_selector(std::shared_ptr<TerrainSelector const> const& selector) const;
    [[nodiscard]] std::expected<std::shared_ptr<TerrainSelector const>, StarException>
    load_selector(Json const& store) const;
private:
    struct Config {
        String type;
        Json parameters;
    };

    StringMap<Config> terrainSelectors_;
};

}  // namespace Star

export module star.terrain_database;

export namespace Star {
using ::Star::TerrainExceptionTag;
using ::Star::TerrainException;
using ::Star::TerrainSelectorParameters;
using ::Star::TerrainSelector;
using ::Star::TerrainDatabase;
using ::Star::CaveCache;
}  // namespace Star
