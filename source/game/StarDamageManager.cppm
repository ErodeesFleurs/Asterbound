module;
import std;
import star.string;
import star.list;
import star.map;
import star.hash;
import star.rect;
import star.line;
import star.poly;
import star.json;
import star.format;

import star.data_stream;
import star.game_types;
import star.simulation_boundary;
import star.simulation_batches;
import star.damage_types;
import star.world_geometry;
import star.strong_typedef;
import star.id_map;
import star.status_types;
import star.damage;
import star.entity;

namespace Star {

class World;
class EntityMap;
class Projectile;
class Monster;

struct RemoteHitRequest {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, RemoteHitRequest const& request);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, RemoteHitRequest& request);

    [[nodiscard]] constexpr std::optional<ConnectionId> destination_connection() const {
        return connection_for_entity(causingEntityId);
    }

    EntityId causingEntityId = NULL_ENTITY_ID;
    EntityId targetEntityId = NULL_ENTITY_ID;
    DamageRequest damageRequest;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RemoteHitRequest const& request);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, RemoteHitRequest& request);

struct RemoteDamageRequest {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, RemoteDamageRequest const& request);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, RemoteDamageRequest& request);

    [[nodiscard]] constexpr std::optional<ConnectionId> destination_connection() const {
        return connection_for_entity(targetEntityId);
    }

    EntityId causingEntityId = NULL_ENTITY_ID;
    EntityId targetEntityId = NULL_ENTITY_ID;
    DamageRequest damageRequest;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RemoteDamageRequest const& request);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, RemoteDamageRequest& request);

struct RemoteDamageNotification {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, RemoteDamageNotification const& notification);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, RemoteDamageNotification& notification);

    EntityId sourceEntityId = NULL_ENTITY_ID;
    DamageNotification damageNotification;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RemoteDamageNotification const& notification);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, RemoteDamageNotification& notification);

class DamageManager {
public:
    // Attached independently. Only the owner is stable across callbacks;
    // copy bindings before a callback can grow or compact a component pool.
    struct Emitter {
        std::reference_wrapper<Entity::DamageState const> state;
        std::optional<std::reference_wrapper<Projectile>> projectile;
    };
    struct Receiver {
        std::optional<std::reference_wrapper<Monster>> monster;
        bool tile;
    };
    enum class Presentation { Local, None };
    DamageManager(World& world, EntityMap const& entities, ConnectionId connectionId,
                  Presentation presentation = Presentation::Local);

    // Notify entities that they have caused damage, apply damage to master
    // entities, produce damage notifications, and run down damage timeouts.
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    // Incoming RemoteHitRequest and RemoteDamageRequest must have the
    // destination_connection equal to this manager's connection.

    [[nodiscard]] std::expected<void, StarException>
    push_remote_hit_request(RemoteHitRequest const& request);
    [[nodiscard]] std::expected<void, StarException>
    push_remote_damage_request(RemoteDamageRequest const& request);
    [[nodiscard]] std::expected<void, StarException>
    push_remote_damage_notification(RemoteDamageNotification const& notification);

    List<RemoteHitRequest> pull_remote_hit_requests();
    List<RemoteDamageRequest> pull_remote_damage_requests();
    List<RemoteDamageNotification> pull_remote_damage_notifications();

    // Pending *local* notifications.  Sum of all notifications either generated
    // locally or received.
    [[nodiscard]] bool has_pending_notifications() const;
    List<DamageNotification> pull_pending_notifications();
private:
    friend struct DamageLineBenchmarkAccess;

    struct DamagePair {
        EntityHandle target;
        EntityHandle causing;
        bool operator==(DamagePair const&) const = default;
    };
    struct DamagePairHash {
        std::size_t operator()(DamagePair const& pair) const noexcept {
            return ValueHash<std::pair<std::uint64_t, std::uint64_t>>{}(
                {pair.target.generation, pair.causing.generation});
        }
    };
    struct GroupCooldown {
        String name;
        std::size_t clock;
    };
    struct GroupHistory {
        EntityHandle target;
        SmallList<GroupCooldown, 1> events;
    };

    // Manager-local: different authorities may observe the same registrations.
    // A pair lookup must not scan all attackers of a heavily contested target.
    // Named groups instead share a dense per-victim row across causing entities.
    struct DamageCooldowns {
        struct Countdown {
            float remaining;
            std::optional<std::size_t> survivor;
        };
        std::vector<Countdown> clocks;
        std::vector<Countdown> survivors;
        std::uint64_t membership = 0;
        HashMap<DamagePair, std::size_t, DamagePairHash> pairs;
        std::vector<std::uint32_t> bySlot;
        std::vector<GroupHistory> groups;

        std::size_t schedule(float timeout);
        void advance(EntityMap const& entities, float dt);
        bool begin(EntityHandle target, EntityHandle causing, DamageSource const& source);
    };

    // These borrows never escape for_each_live. A spatial snapshot contains
    // at most one entry per uint32_t registry slot, even across the seam.
    struct Candidate {
        std::reference_wrapper<Entity> target;
        EntityHandle handle;
    };
    struct PendingHit {
        std::uint32_t index;
        HitType hitType;
    };
    // A translated source is immutable during dispatch. Only radial momentum
    // depends on where earlier callbacks left the next admitted receiver.
    struct Impact {
        DamageSource::KnockbackPlan knockback;
        DamageRequest request;
        explicit Impact(DamageSource& source);
        void aim(HitType type, WorldGeometry const& geometry, Entity const& target);
    };
    // One inbox per source, detached with the spatial query on reentry. Keep
    // the payload on the source until the first authoritative, accepted hit.
    struct DamageInbox {
        SmallList<PendingHit, 4> hits;
        [[nodiscard]] std::expected<void, StarException>
        dispatch(DamageManager& manager, EntityHandle causing, Entity& owner, DamageSource& source,
                 std::span<Candidate const> candidates) const;
    };
    struct HitShape {
        StaticList<RectF, 2> boxes;
        std::uint32_t index;
    };
    struct BodyTest {
        DamageBodyPose pose;
        std::uint32_t index;
    };
    struct CandidateBatch {
        std::optional<RectF> bounds;
        std::uint64_t revision = 0;
        SmallList<Candidate, 8> candidates;

        void reset() {
            bounds.reset();
            candidates.clear();
        }
    };
    struct QueryBuffer {
        CandidateBatch lines;
        CandidateBatch polygons;
        bool receiversOnly = false;
        CandidateBatch& active() {
            return receiversOnly ? polygons : lines;
        }
        DamageInbox inbox;
        SmallList<std::uint32_t, 8> intersections;
        std::vector<HitShape> tests;
        std::vector<BodyTest> bodies;
        PolyF bodyScratch;
        std::vector<std::uint64_t> hitWords;
        // A shot can emit a swept line and an impact polygon in the same turn.
        List<DamageSource> projectileSources;
    };

    [[nodiscard]] std::expected<void, StarException> update_entity_(EntityHandle causing,
                                                                    Entity& causingEntity,
                                                                    Emitter emitter,
                                                                    QueryBuffer& buffer);
    [[nodiscard]] std::expected<void, StarException> prepare_shapes_(DamageSource const& source,
                                                                     QueryBuffer& buffer) const;
    [[nodiscard]] std::expected<void, StarException>
    query_hit_(DamageSource const& source, EntityId causingId, QueryBuffer& buffer) const;
    [[nodiscard]] std::expected<void, StarException>
    select_line_(StaticList<Line2F, 2> const& lines, QueryBuffer& buffer,
                 SimulationBatches const& batches, std::size_t grain) const;
    bool is_authoritative_(Entity const& causingEntity, Entity const& targetEntity) const;
    [[nodiscard]] std::expected<void, StarException> dispatch_hit_(Entity& causingEntity,
                                                                   Candidate const& hit,
                                                                   DamageRequest& request,
                                                                   bool lastHit);
    [[nodiscard]] std::expected<void, StarException> apply_damage_(Entity& targetEntity,
                                                                   DamageRequest const& request);
    [[nodiscard]] std::expected<void, StarException>
    notify_source_(EntityId sourceId, DamageNotification const& notification);
    [[nodiscard]] std::expected<void, StarException>
    add_damage_notification_(EntityId sourceId, DamageNotification notification);

    std::reference_wrapper<World> world_;
    std::reference_wrapper<EntityMap const> entities_;
    ConnectionId connectionId_;
    Presentation presentation_;

    QueryBuffer queryBuffer_;
    DamageCooldowns cooldowns_;

    List<RemoteHitRequest> pendingRemoteHitRequests_;
    List<RemoteDamageRequest> pendingRemoteDamageRequests_;
    List<RemoteDamageNotification> pendingRemoteNotifications_;
    List<DamageNotification> pendingNotifications_;
};

}  // namespace Star

export module star.damage_manager;

export namespace Star {
using ::Star::World;
using ::Star::Entity;
using ::Star::DamageManager;
using ::Star::RemoteHitRequest;
using ::Star::RemoteDamageRequest;
using ::Star::RemoteDamageNotification;
}  // namespace Star
