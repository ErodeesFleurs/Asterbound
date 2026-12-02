module;
import std;
import star.format;
import star.type_identity;
import star.set;
import star.json;
import star.vector;
import star.spline;
import star.game_types;
import star.string;
import star.color;
import star.list;
import star.drawable;
import star.non_rotated_drawables_item;
import star.tool_user_item;

namespace Star {
class Root;

class Item;
class ToolUserEntity;
class World;

class BeamItem : public virtual NonRotatedDrawablesItem, public virtual ToolUserItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<BeamItem, NonRotatedDrawablesItem, ToolUserItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<BeamItem>();
    }

    enum class EndType { Invalid = -1, Object, Tile, TileGroup, Wire };

    explicit BeamItem(Root& root);
    ~BeamItem() override = default;

    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    // Called once after the owner's fixed-tick item control/fire work.
    [[nodiscard]]
    std::expected<void, StarException> update_beam_effects(bool visible);

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> non_rotated_drawables() const override;

    [[nodiscard]]
    virtual std::expected<float, StarException> get_angle(float angle);
    [[nodiscard]]
    virtual std::expected<List<Drawable>, StarException> drawables() const;
    virtual Vec2F hand_position() const;
    virtual Vec2F fire_position() const;
    virtual void set_range(float newRange);
    [[nodiscard]]
    virtual std::expected<float, StarException> get_appropriate_opacity() const;
    virtual void set_end(EndType type);
protected:
    Root& beam_root() const;
    [[nodiscard]]
    std::expected<void, StarException> initialize_beam(Json config);
    [[nodiscard]]
    std::expected<List<Drawable>, StarException> beam_drawables() const;
    virtual bool beam_active() const;
    [[nodiscard]]
    virtual std::expected<bool, StarException> beam_can_place() const;

    String image;
    StringList endImages;
    EndType endType;

    float segmentsPerUnit;
    float nearControlPointElasticity;
    float farControlPointElasticity;
    float nearControlPointDistance;
    Vec2F handPosition;
    Vec2F firePosition;
    float range;

    float targetSegmentRun;
    float minBeamWidth;
    float maxBeamWidth;
    float beamWidthDev;
    float minBeamJitter;
    float maxBeamJitter;
    float beamJitterDev;
    float minBeamTrans;
    float maxBeamTrans;
    float beamTransDev;
    int minBeamLines;
    int maxBeamLines;
    float innerBrightnessScale;
    float firstStripeThickness;
    float secondStripeThickness;
    Color color;

    bool inRangeLastUpdate = false;
    bool beamInRange = false;
    bool beamCanPlace = true;
    Color lastUpdateColor;
private:
    CSplineF beamCurve_;
    SplineArcLengthTable<float, 100> beamArc_;
    float targetDistance_ = 0;
    std::reference_wrapper<Root> beamRoot_;
};

}  // namespace Star

export module star.beam_item;

export namespace Star {
using ::Star::Item;
using ::Star::ToolUserEntity;
using ::Star::World;
using ::Star::BeamItem;
}  // namespace Star
