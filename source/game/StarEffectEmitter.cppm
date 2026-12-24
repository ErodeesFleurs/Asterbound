module;
import star.format;
import std;
import star.string;
import star.set;
import star.json;

import star.vector;
import star.game_types;

import star.net_element_basic_fields;
import star.net_element_group;

namespace Star {

class RenderCallback;
class Root;

class EffectEmitter : public NetElementGroup {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    EffectEmitter(ConstructionKey, Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<EffectEmitter>, StarException>
    create(Root& root);
    ~EffectEmitter() override;

    void add_effect_sources(String const& position, StringSet const& effectSources);
    // Running sources are created by tick only after the first collection.
    bool needs_source_positions() const {
        return collectsEvents_ &&
               (!sources_.empty() || !newSources_.empty() || !activeSources_.get().empty());
    }
    void set_source_position(String name, Vec2F const& position);
    void set_direction(Direction direction);
    void set_base_velocity(Vec2F const& velocity);

    [[nodiscard]] std::expected<void, StarException> tick(float dt, EntityMode mode);
    void reset();

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    [[nodiscard]] std::expected<void, StarException> from_json(Json const& diskStore);
private:
    using RequestedSource = std::pair<String, String>;
    struct RunningSource;
    struct PendingEvents;
    [[nodiscard]] std::expected<void, StarException> reconcile_sources_();
    Root& root_;
    Set<RequestedSource> newSources_;
    std::vector<RunningSource> sources_;
    NetElementData<Set<RequestedSource>> activeSources_;
    std::unique_ptr<PendingEvents> pendingEvents_;
    bool reconcile_ = true;

    StringMap<Vec2F> positions_;
    Direction direction_ = Direction::Right;
    Vec2F baseVelocity_;

    bool collectsEvents_ = false;
};

}  // namespace Star

export module star.effect_emitter;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::EffectEmitter;
}  // namespace Star
