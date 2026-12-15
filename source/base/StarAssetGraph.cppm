module;
import std;
import star.assets;
import star.format;

namespace Star {

// A stable identity for the effective asset view consumed by a domain. The
// Assets owner remains shared during this transition; publicationGeneration
// identifies Root replacement and reloadEpoch identifies in-place hot reload.
class AssetGraph final {
public:
    using Generation = std::uint64_t;

    [[nodiscard]] static std::expected<AssetGraph, StarException>
    create(Generation publicationGeneration, std::shared_ptr<Assets const> assets) {
        if (!assets)
            return std::unexpected(StarException("AssetGraph requires an Assets owner"));
        return AssetGraph(publicationGeneration, assets->reload_epoch(), std::move(assets));
    }

    Generation publication_generation() const noexcept {
        return publicationGeneration_;
    }

    Generation reload_epoch() const noexcept {
        return reloadEpoch_;
    }

    Assets const& assets() const& noexcept {
        return *assets_;
    }

    std::shared_ptr<Assets const> owner() const {
        return assets_;
    }

    bool same_contents(AssetGraph const& other) const noexcept {
        return publicationGeneration_ == other.publicationGeneration_ &&
               reloadEpoch_ == other.reloadEpoch_;
    }
private:
    AssetGraph(Generation publicationGeneration, Generation reloadEpoch,
               std::shared_ptr<Assets const> assets)
        : publicationGeneration_(publicationGeneration),
          reloadEpoch_(reloadEpoch),
          assets_(std::move(assets)) {}

    Generation publicationGeneration_;
    Generation reloadEpoch_;
    std::shared_ptr<Assets const> assets_;
};

}  // namespace Star

export module star.asset_graph;

export namespace Star {
using ::Star::AssetGraph;
}  // namespace Star
