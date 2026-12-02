module;
import std;
import star.format;
import star.json;

import star.game_types;
import star.entity_rendering_types;

import star.rect;
import star.list;
import star.set;

import star.color;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.string;
import star.vector;
import star.text;

import star.world_geometry;
import star.chat_bubble_separation;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.world_camera;

namespace Star {

class WorldClient;
class Entity;
class GuiContext;

class NameplatePainter {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<NameplatePainter>, StarException>
    create(GuiContext& context);

    [[nodiscard]] std::expected<void, StarException>
    update(float dt, std::shared_ptr<WorldClient> const& world, WorldCamera const& camera,
           bool inspectionMode);
    [[nodiscard]] std::expected<void, StarException>
    render(WorldClient const& world, WorldCamera const& camera, PresentationContext presentation);
private:
    explicit NameplatePainter(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    struct Nametag {
        String name;
        std::optional<String> statusText;
        Vec3B color;
        float opacity;
        EntityId entityId;
        Vec2F origin;
        std::weak_ptr<Entity> instance;
        std::uint64_t presentationEpoch = 0;
    };

    TextPositioning name_position_(Vec2F bubblePosition) const;
    TextPositioning status_position_(Vec2F bubblePosition) const;
    [[nodiscard]] std::expected<RectF, StarException>
    determine_bound_box_(Vec2F bubblePosition, Nametag const& nametag) const;

    std::reference_wrapper<GuiContext> guiContext_;

    bool showMasterNames_;
    float opacityRate_;
    float inspectOpacityRate_;
    Vec2F offset_;
    Vec2F statusOffset_;
    TextStyle textStyle_;
    TextStyle statusTextStyle_;
    float opacityBoost_;

    Set<EntityId> entitiesWithNametags_;
    Set<EntityId> foundEntities_;
    BubbleSeparator<Nametag> nametags_;
    std::weak_ptr<WorldClient> world_;
    std::optional<std::uint64_t> presentationEpoch_;
    float pixelRatio_ = 0.0f;
};

}  // namespace Star

export module star.nameplate_painter;

export namespace Star {
using ::Star::WorldClient;
using ::Star::NameplatePainter;
}  // namespace Star
