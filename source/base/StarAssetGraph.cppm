module;
import std;
import star.assets;
import star.format;

namespace Star {

// Revisions are scoped to one runtime. Replacement changes publication;
// refreshing the same Assets owner advances only its in-place epoch.
struct AssetGeneration {
    std::uint64_t publication;
    std::uint64_t reloadEpoch;

    bool operator==(AssetGeneration const&) const = default;
};

class AssetGraph final {
public:
    using Generation = std::uint64_t;

    [[nodiscard]] static std::expected<AssetGraph, StarException>
    create(Generation publicationGeneration, std::shared_ptr<Assets const> assets) {
        if (!assets)
            return std::unexpected(StarException("AssetGraph requires an Assets owner"));
        AssetGeneration generation{publicationGeneration, assets->reload_epoch()};
        return AssetGraph(generation, std::move(assets));
    }

    AssetGeneration generation() const noexcept {
        return generation_;
    }

    Generation publication_generation() const noexcept {
        return generation_.publication;
    }

    Generation reload_epoch() const noexcept {
        return generation_.reloadEpoch;
    }

    Assets const& assets() const& noexcept {
        return *assets_;
    }

    std::shared_ptr<Assets const> owner() const {
        return assets_;
    }

    bool same_contents(AssetGraph const& other) const noexcept {
        return assets_ == other.assets_ && generation_ == other.generation_;
    }
private:
    AssetGraph(AssetGeneration generation, std::shared_ptr<Assets const> assets)
        : generation_(generation),
          assets_(std::move(assets)) {}

    AssetGeneration generation_;
    std::shared_ptr<Assets const> assets_;
};

}  // namespace Star

export module star.asset_graph;

export namespace Star {
using ::Star::AssetGeneration;
using ::Star::AssetGraph;
}  // namespace Star
