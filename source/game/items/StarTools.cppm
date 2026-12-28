module;
import star.json;
import star.id_map;
import star.vector;
import star.spline;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.a_star;
import std;
import star.format;
import star.type_identity;
import star.audio;
import star.thread;
import star.list;
import star.map;
import star.set;
import star.bi_map;
import star.color;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.game_types;

import star.drawable;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.non_rotated_drawables_item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.beam_item;
import star.status_effect_item;
import star.lua_components;
import star.fireable_item;
import star.swingable_item;
import star.durability_item;
import star.pointable_item;
import star.mixer;
import star.entity_rendering_types;
import star.animation;
import star.particle;
import star.light_source;
import star.entity_rendering;
struct PreviewTile;
import star.preview_tile_tool;

namespace Star {

class Root;
class World;
class WireConnector;
class ToolUserEntity;

class MiningTool : public Item, public SwingableItem, public DurabilityItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<MiningTool, Item, SwingableItem, DurabilityItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<MiningTool>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<MiningTool>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;
    // In pixels, offset from image center
    Vec2F hand_position() const override;
    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    [[nodiscard]]
    std::expected<float, StarException> durability_status() override;

    [[nodiscard]]
    std::expected<float, StarException> get_angle(float aimAngle) override;
private:
    explicit MiningTool(Root& root) : Item(root) {}
    [[nodiscard]]
    std::expected<void, StarException> change_durability_(float amount);

    String image_;
    int frames_;
    float frameCycle_;
    float frameTiming_;
    List<String> animationFrame_;
    String idleFrame_;

    Vec2F handPosition_;
    float blockRadius_;
    float altBlockRadius_;

    StringList strikeSounds_;
    String breakSound_;
    float toolVolume_;
    float blockVolume_;

    bool pointable_;
};

struct HarvestToolAnimation {
    [[nodiscard]] std::expected<void, StarException>
    initialize(Root& root, Item const& item, String const& directory);
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    drawables(Root& root, Vec2F hand) const;
    void update(float dt, bool swinging);

    Vec2F handPosition;
    StringList strikeSounds;
    float volume;
private:
    List<String> frames_;
    String idle_;
    float cycle_;
    float elapsed_ = 0;
};

class HarvestingTool : public Item, public SwingableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<HarvestingTool, Item, SwingableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<HarvestingTool>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<HarvestingTool>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;
    // In pixels, offset from image center
    Vec2F hand_position() const override;
    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;
    [[nodiscard]]
    std::expected<float, StarException> get_angle(float aimAngle) override;
private:
    explicit HarvestingTool(Root& root) : Item(root) {}
    HarvestToolAnimation animation_;
    float harvestPower_;
};

class WireTool : public Item, public FireableItem, public PointableItem, public BeamItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<WireTool, Item, FireableItem, PointableItem, BeamItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<WireTool>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<WireTool>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    [[nodiscard]]
    std::expected<void, StarException> uninit() override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;
    bool beam_active() const override;

    void set_end(EndType type) override;

    // In pixels, offset from image center
    Vec2F hand_position() const override;
    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;
    [[nodiscard]]
    std::expected<float, StarException> get_angle(float aimAngle) override;

    void set_connector(std::optional<std::reference_wrapper<WireConnector>> connector);
private:
    explicit WireTool(Root& root) : Item(root), BeamItem(root) {}
    String image_;
    Vec2F handPosition_;

    StringList strikeSounds_;
    float toolVolume_;

    std::optional<std::reference_wrapper<WireConnector>> wireConnector_;
};

class BeamMiningTool : public Item,
                       public FireableItem,
                       public PreviewTileTool,
                       public PointableItem,
                       public BeamItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<BeamMiningTool, Item, FireableItem, PreviewTileTool, PointableItem,
                      BeamItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<BeamMiningTool>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<BeamMiningTool>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;

    void set_end(EndType type) override;
    [[nodiscard]]
    std::expected<List<PreviewTile>, StarException> preview_tiles(bool shifting) const override;
    bool beam_active() const override;
    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;

    [[nodiscard]]
    std::expected<float, StarException> get_angle(float angle) override;

    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    [[nodiscard]]
    std::expected<List<PersistentStatusEffect>, StarException> status_effects() const override;
private:
    explicit BeamMiningTool(Root& root) : Item(root), BeamItem(root) {}
    float blockRadius_;
    float altBlockRadius_;

    float tileDamage_;
    unsigned harvestLevel_;
    bool canCollectLiquid_;

    StringList strikeSounds_;
    float toolVolume_;
    float blockVolume_;

    List<PersistentStatusEffect> inhandStatusEffects_;
};

class PaintingBeamTool : public Item,
                         public FireableItem,
                         public PreviewTileTool,
                         public PointableItem,
                         public BeamItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<PaintingBeamTool, Item, FireableItem, PreviewTileTool, PointableItem,
                      BeamItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<PaintingBeamTool>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<PaintingBeamTool>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;

    void set_end(EndType type) override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;
    [[nodiscard]]
    std::expected<List<PreviewTile>, StarException> preview_tiles(bool shifting) const override;
    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    bool beam_active() const override;
    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;

    [[nodiscard]]
    std::expected<float, StarException> get_angle(float angle) override;
private:
    explicit PaintingBeamTool(Root& root) : Item(root), BeamItem(root) {}
    List<Color> colors_;
    List<String> colorKeys_;
    int colorIndex_;

    float blockRadius_;
    float altBlockRadius_;

    StringList strikeSounds_;
    float toolVolume_;
    float blockVolume_;
};

}  // namespace Star

export module star.tools;

export namespace Star {
using ::Star::World;
using ::Star::WireConnector;
using ::Star::ToolUserEntity;
using ::Star::MiningTool;
using ::Star::HarvestToolAnimation;
using ::Star::HarvestingTool;
using ::Star::WireTool;
using ::Star::BeamMiningTool;
using ::Star::PaintingBeamTool;
}  // namespace Star

export {
    using ::PreviewTile;
}
