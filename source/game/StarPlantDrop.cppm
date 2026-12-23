module;
import std;
import star.asset_path;
import star.byte_array;
import star.entity;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.mobile_entity;
import star.movement_controller;
import star.net_compatibility;
import star.net_element_basic_fields;
import star.net_element_system;
import star.particle;
import star.plant;
import star.rect;
import star.set;
import star.string;
import star.type_identity;
import star.vector;

namespace Star {
class Root;
struct PlantDefinition;

class RenderCallback;
class AudioInstance;
class ItemDrop;

class PlantDrop : public virtual MobileEntity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<PlantDrop, MobileEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<PlantDrop>();
    }
    TickActivity tick_activity() const noexcept override {
        return {.damage = false, .hitTarget = false, .lights = false};
    }

    [[nodiscard]] static std::expected<std::shared_ptr<PlantDrop>, StarException>
    create(Root& root, List<Plant::PlantPiece> pieces, Vec2F const& position,
           Vec2F const& strikeVector, String const& description, bool upsideDown, Json stemConfig,
           Json foliageConfig, Json saplingConfig, bool master, float random);
    [[nodiscard]] static std::expected<std::shared_ptr<PlantDrop>, StarException>
    create(Root& root, ByteArray const& netStore, NetCompatibilityRules rules = {});

    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules = {});

    EntityType entity_type() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;
    [[nodiscard]] std::expected<void, StarException> uninit() override;

    [[nodiscard]] std::expected<String, StarException> description() const override;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    snapshot_net_state(NetCompatibilityRules rules = {}) const;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_interpolation() override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;

    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;

    std::uint64_t presentation_epoch() const override;

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback) override;
    bool has_pending_render_events() const;

    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& renderCallback) override;

    MovementController& movement_controller() override;
private:
    friend class Plant;

    [[nodiscard]] static std::expected<std::shared_ptr<PlantDrop>, StarException>
    create_segment_(Root& root, List<Plant::PlantPiece> const& pieces,
                    std::span<std::size_t const> indices, Vec2F const& breakPoint,
                    Vec2F const& position, Vec2F const& strikeVector, String const& description,
                    bool upsideDown, Json stemConfig, Json foliageConfig, Json saplingConfig,
                    bool master, float random);

    template <bool preparedPaths, std::ranges::sized_range Pieces>
    requires std::ranges::input_range<Pieces> &&
             std::same_as<std::ranges::range_reference_t<Pieces>, Plant::PlantPiece const&>
    [[nodiscard]] static std::expected<std::shared_ptr<PlantDrop>, StarException>
    create_fall_(Root& root, Pieces&& pieces, Vec2F const& breakPoint, Vec2F const& position,
                 Vec2F const& strikeVector, String const& description, bool upsideDown,
                 Json stemConfig, Json foliageConfig, Json saplingConfig, bool master,
                 float random);

    explicit PlantDrop(Root& root);
    [[nodiscard]] std::expected<void, StarException> initialize_net_elements_(Root& root);
    [[nodiscard]] std::expected<void, StarException> initialize_(ByteArray const& netStore,
                                                                 NetCompatibilityRules rules);

    struct PlantDropPiece {
        AssetPath image;
        Vec2F offset;
        Plant::PlantPieceKind kind = Plant::PlantPieceKind::None;
        bool flip = false;
    };

    struct ItemDelivery {
        Vec2F origin;
        float rotation;
        std::size_t pieceIndex = 0;
        std::size_t itemIndex = 0;
        std::optional<Json> selection{};
        std::shared_ptr<JsonArray const> items{};
        std::optional<Vec2F> center{};
        std::optional<Vec2F> position{};
        std::shared_ptr<ItemDrop> pendingItem{};
    };

    struct ParticleBurst {
        std::shared_ptr<JsonArray const> options;
        Vec2F imageSize;
        Set<Vec2I> spaces;
        std::uint32_t remaining = 0;
        float hueShift = 0.0f;
        std::optional<Vec2F> sampledPosition;
        std::optional<Json> sampledConfig;
        std::optional<Particle> pendingParticle;
    };

    struct RenderBurst {
        Vec2F origin;
        float rotation;
        std::size_t soundIndex = 0;
        std::size_t pieceIndex = 0;
        std::optional<Json> selectedSound{};
        std::shared_ptr<AudioInstance> pendingAudio{};
        std::optional<ParticleBurst> particles{};
    };

    std::optional<std::reference_wrapper<Json const>>
    piece_config_(Plant::PlantPieceKind kind) const;
    RectF collision_rect_(float rotation) const;
    [[nodiscard]] std::expected<void, StarException> deliver_items_(World& world,
                                                                    ItemDelivery& delivery);
    [[nodiscard]] std::expected<ParticleBurst, StarException>
    prepare_particles_(PlantDropPiece const& piece, Json const& config, String const& mode);
    [[nodiscard]] std::expected<void, StarException>
    submit_particles_(RenderCallback& callback, RenderBurst const& burst,
                      PlantDropPiece const& piece, ParticleBurst& particles, std::size_t& budget);
    [[nodiscard]] std::expected<bool, StarException> submit_render_burst_(RenderCallback& callback,
                                                                          RenderBurst& burst,
                                                                          String const& mode,
                                                                          std::size_t& budget);
    void observe_replica_effects_();

    NetElementTopGroup netGroup_;
    String description_;
    float time_ = 5000.0f;
    std::shared_ptr<MovementController> movementController_;
    RectF collisionRect_;
    RectF boundingBox_;
    float rotationRate_ = 0.0f;
    PresentationRotation presentationRotation_;
    // Actual unwrapped angular travel preserves fast authored falling spins.
    float presentationRotationTravel_ = 0.0f;
    float rotationFallThreshold_ = 0.0f;
    float rotationCap_ = 0.0f;
    List<PlantDropPiece> pieces_;
    Json stemConfig_;
    Json foliageConfig_;
    Json saplingConfig_;
    std::shared_ptr<PlantDefinition const> definition_;
    bool master_ = false;  // Serialized: the first segment owns the break sounds.
    NetElementBool spawnedDrops_;
    std::unique_ptr<ItemDelivery> itemDelivery_;
    std::optional<std::pair<Vec2F, float>> impactPose_;
    std::unique_ptr<RenderBurst> renderBurst_;
    bool observedLive_ = false;
    bool breakPending_ = false;
    bool hitFinished_ = false;
};

}  // namespace Star

export module star.plant_drop;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::PlantDrop;
}  // namespace Star
