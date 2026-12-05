module;

import std;
import star.format;
import star.string;
import star.map;
import star.vector;
import star.game_types;
import star.entity_rendering_types;
import star.animation;
import star.world_geometry;
import star.world_camera;
import star.drawable;

namespace Star {
class WorldClient;
}

namespace Star {

class UniverseClient;
class GuiContext;

class QuestIndicatorPainter {
public:
    QuestIndicatorPainter(GuiContext& context, std::shared_ptr<UniverseClient> const& client);

    [[nodiscard]] std::expected<void, StarException>
    update(float dt, std::shared_ptr<WorldClient> const& world, WorldCamera const& camera);
    [[nodiscard]] std::expected<void, StarException>
    render(WorldClient const& world, WorldCamera const& camera, PresentationContext presentation);
private:
    struct Indicator {
        Vec2F worldPosition;
        String indicatorName;
        Animation animation;
        bool seen = true;
    };

    std::reference_wrapper<GuiContext> guiContext_;
    std::shared_ptr<UniverseClient> client_;
    Map<EntityId, Indicator> indicators_;
};

}  // namespace Star

export module star.quest_indicator_painter;

export namespace Star {
using ::Star::UniverseClient;
using ::Star::QuestIndicatorPainter;
}  // namespace Star
