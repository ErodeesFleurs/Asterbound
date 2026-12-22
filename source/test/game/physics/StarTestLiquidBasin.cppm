export module star.test_liquid_basin;

import std;
import star.cellular_liquid;
import star.format;
import star.game_types;
import star.liquid_types;
import star.vector;

export namespace Star {

struct LiquidReadbackFailureTag {
    static constexpr std::string_view name() {
        return "LiquidReadbackFailure";
    }
};
using LiquidReadbackFailure = StarError<LiquidReadbackFailureTag, StarException>;

class BudgetLiquidBasin : public CellularLiquidWorld<LiquidId> {
public:
    static constexpr int COUNT = 16;
    std::array<CellularLiquidFlowCell<LiquidId>, COUNT> cells{};
    mutable bool failNextRead = false;
    mutable std::optional<unsigned> readsBeforeFailure;

    Vec2I unique_location(Vec2I const& position) const override {
        return {(position[0] % (COUNT * 2) + COUNT * 2) % (COUNT * 2), position[1]};
    }

    std::expected<CellularLiquidCell<LiquidId>, StarException>
    cell(Vec2I const& position) const override {
        if (std::exchange(failNextRead, false))
            return std::unexpected(StarException("Transient budget basin read failure"));
        if (readsBeforeFailure) {
            if (*readsBeforeFailure == 0) {
                readsBeforeFailure.reset();
                return std::unexpected(StarException("Delayed budget basin read failure"));
            }
            --*readsBeforeFailure;
        }
        auto point = unique_location(position);
        if (point[1] != 0 || point[0] % 2 != 0)
            return CellularLiquidCollisionCell{};
        return cells[point[0] / 2];
    }

    std::expected<void, StarException>
    set_flow(Vec2I const& position, CellularLiquidFlowCell<LiquidId> const& flow) override {
        auto point = unique_location(position);
        if (point[1] != 0 || point[0] % 2 != 0)
            return std::unexpected(StarException("Budget basin boundary overwritten"));
        cells[point[0] / 2] = flow;
        return {};
    }
};

}  // namespace Star
