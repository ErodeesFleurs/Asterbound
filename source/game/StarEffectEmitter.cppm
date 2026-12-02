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

    void add_effect_sources(String const& position, StringSet const& effect_sources);
    void set_source_position(String name, Vec2F const& position);
    void set_direction(Direction direction);
    void set_base_velocity(Vec2F const& velocity);

    [[nodiscard]] std::expected<void, StarException> tick(float dt, EntityMode mode);
    void reset();

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& render_callback);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    [[nodiscard]] std::expected<void, StarException> from_json(Json const& disk_store);
private:
    using RequestedSource = std::pair<String, String>;
    struct RunningSource;
    struct PendingEvents;
    [[nodiscard]] std::expected<void, StarException> reconcile_sources();
    Root& m_root;
    Set<RequestedSource> m_new_sources;
    std::vector<RunningSource> m_sources;
    NetElementData<Set<RequestedSource>> m_active_sources;
    std::unique_ptr<PendingEvents> m_pending_events;
    bool m_reconcile = true;

    StringMap<Vec2F> m_positions;
    Direction m_direction = Direction::Right;
    Vec2F m_base_velocity;

    bool m_collects_events = false;
};

}  // namespace Star

export module star.effect_emitter;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::EffectEmitter;
}  // namespace Star
