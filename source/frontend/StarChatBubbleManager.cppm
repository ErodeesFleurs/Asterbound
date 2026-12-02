module;
import std;
import star.format;
import star.json;

import star.game_types;
import star.entity_rendering_types;

import star.color;
import star.list;
import star.rect;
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
import star.map;

import star.world_geometry;
import star.chat_action;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.chat_bubble_separation;
import star.world_camera;

namespace Star {

class GuiContext;
class AssetTextureGroup;
class WorldClient;
class Entity;
class StoredFunction;

class ChatBubbleManager {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ChatBubbleManager(ConstructionKey, GuiContext& context);
    [[nodiscard]] static std::expected<std::unique_ptr<ChatBubbleManager>, StarException>
    create(GuiContext& context);

    [[nodiscard]] std::expected<void, StarException> set_camera(WorldCamera const& camera);

    [[nodiscard]] std::expected<void, StarException> add_chat_actions(List<ChatAction> chatActions,
                                                                      bool silent = false);

    [[nodiscard]] std::expected<void, StarException>
    update(float dt, std::shared_ptr<WorldClient> const& world);
    [[nodiscard]] std::expected<void, StarException>
    render(WorldClient const& world, WorldCamera const& camera, PresentationContext presentation);
private:
    [[nodiscard]] std::expected<void, StarException> initialize_();
    using BubbleImage = std::tuple<String, Vec2F>;
    using BubbleText = std::tuple<String, TextStyle, bool, Vec2F>;

    struct Bubble {
        EntityId entity;
        String text;
        Json config;
        float age;
        List<BubbleImage> backgroundImages;
        List<BubbleText> bubbleText;
        bool onscreen;
        std::optional<std::weak_ptr<Entity>> instance;
        std::uint64_t presentationEpoch = 0;
    };

    struct PortraitBubble {
        EntityId entity;
        String portrait;
        String text;
        Vec2F position;
        Json config;
        float age;
        List<BubbleImage> backgroundImages;
        List<BubbleText> bubbleText;
        bool onscreen;
        std::optional<std::weak_ptr<Entity>> instance;
    };

    // Calculate the alpha for a speech bubble based on distance from player to
    // edge of screen
    [[nodiscard]] std::expected<std::uint8_t, StarException>
    calc_distance_fade_alpha_(Vec2F bubbleScreenPosition, StoredFunction const& fadeFunction,
                              WorldCamera const& camera) const;

    // Wrap widths are stored in unscaled interface pixels for measurement and drawing.
    TextPositioning scaled_positioning_(TextPositioning positioning, float pixelRatio) const;

    [[nodiscard]] std::expected<RectF, StarException>
    bubble_image_rect_(Vec2F screenPos, BubbleImage const& bubbleImage, float pixelRatio);
    [[nodiscard]] std::expected<void, StarException>
    draw_bubble_image_(Vec2F screenPos, BubbleImage const& bubbleImage, float pixelRatio,
                       int alpha);
    [[nodiscard]] std::expected<void, StarException> draw_bubble_text_(Vec2F screenPos,
                                                                       BubbleText const& bubbleText,
                                                                       float pixelRatio, int alpha,
                                                                       bool isPortrait);

    std::reference_wrapper<GuiContext> guiContext_;

    WorldCamera camera_;
    std::weak_ptr<WorldClient> world_;
    std::optional<std::uint64_t> presentationEpoch_;

    TextPositioning textTemplate_;
    TextPositioning portraitTextTemplate_;
    TextStyle textStyle_;
    Vec2F textPadding_;

    BubbleSeparator<Bubble> bubbles_;
    float partSize_;
    Map<EntityId, int> entityBubbleCounts_;
    float cachedInterfaceScale_;
    Vec2F bubbleOffset_;
    float maxAge_;
    float portraitMaxAge_;
    float interBubbleMargin_;
    int maxMessagePerEntity_;

    Deque<PortraitBubble> portraitBubbles_;
    String portraitBackgroundImage_;
    String portraitMoreImage_;
    Vec2I portraitMorePosition_;
    Vec2I portraitBackgroundSize_;
    Vec2I portraitPosition_;
    Vec2I portraitSize_;
    Vec2I portraitTextPosition_;
    unsigned portraitTextWidth_;
    float portraitChatterFramerate_;
    float portraitChatterDuration_;

    float furthestVisibleTextDistance_;  // 0.0 is directly over the player, 1.0
    // is the edge of the window
    std::shared_ptr<StoredFunction> textFadeFunction_;
    std::shared_ptr<StoredFunction> bubbleFadeFunction_;
};

}  // namespace Star

export module star.chat_bubble_manager;

export namespace Star {
using ::Star::GuiContext;
using ::Star::AssetTextureGroup;
using ::Star::WorldClient;
using ::Star::ChatBubbleManager;
using ::Star::StoredFunction;
}  // namespace Star
