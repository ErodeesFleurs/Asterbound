module;
import std;
import star.type_identity;
import star.string;
import star.format;
import star.json;
import star.id_map;
import star.set;
import star.casting;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.list;
import star.vector;
import star.bi_map;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_damage;
import star.inspectable_entity;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_system;

import star.net_compatibility;
import star.byte_array;
import star.particle;
namespace Star {
class Root;
class AudioInstance;

class RenderCallback;
class PlantDrop;
struct PlantDefinition;
struct TreeVariant;
struct GrassVariant;
struct BushVariant;

struct PlantExceptionTag {
    static constexpr std::string_view name() {
        return "PlantException";
    }
};
using PlantException = StarError<PlantExceptionTag, StarException>;

class Plant : public virtual TileEntity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Plant, TileEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Plant>();
    }
    TickActivity tick_activity() const noexcept override {
        return {.damage = false, .hitTarget = false, .lights = false};
    }

    static constexpr float PLANT_SCAN_THRESHOLD = 0.1f;

    enum RotationType {
        DontRotate,
        RotateBranch,
        RotateLeaves,
        RotateCrownBranch,
        RotateCrownLeaves
    };

    inline static constexpr auto ROTATION_TYPE_NAMES =
        sorted_enum_names(std::to_array<std::pair<RotationType, std::string_view>>({
            {RotationType::DontRotate, "dontRotate"},
            {RotationType::RotateBranch, "rotateBranch"},
            {RotationType::RotateLeaves, "rotateLeaves"},
            {RotationType::RotateCrownBranch, "rotateCrownBranch"},
            {RotationType::RotateCrownLeaves, "rotateCrownLeaves"},
        }));

    enum PlantPieceKind { None, Stem, Foliage };

    struct PlantPiece {
        AssetPath imagePath;
        String image;
        Vec2U imageSize;
        Vec2F offset;
        int segmentIdx = 0;
        bool structuralSegment = false;
        PlantPieceKind kind = None;
        RotationType rotationType = DontRotate;
        float rotationOffset = 0.0f;
        Set<Vec2I> spaces;
        bool flip = false;
        // Draw order is not serialized.
        float zLevel = 0.0f;
    };

    [[nodiscard]] static std::expected<std::shared_ptr<Plant>, StarException>
    create(Root& root, TreeVariant const& config, std::uint64_t seed);
    [[nodiscard]] static std::expected<std::shared_ptr<Plant>, StarException>
    create(Root& root, GrassVariant const& config, std::uint64_t seed);
    [[nodiscard]] static std::expected<std::shared_ptr<Plant>, StarException>
    create(Root& root, BushVariant const& config, std::uint64_t seed);
    [[nodiscard]] static std::expected<std::shared_ptr<Plant>, StarException>
    create(Root& root, Json const& diskStore);
    [[nodiscard]] static std::expected<std::shared_ptr<Plant>, StarException>
    create(Root& root, ByteArray const& netStore, NetCompatibilityRules rules = {});

    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(NetCompatibilityRules rules = {}) const;

    EntityType entity_type() const override;
    void describe_entity(ExceptionSummary::EntityDetail& detail) const override;

    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityId entityId,
                                                          EntityMode mode) override;

    [[nodiscard]] std::expected<String, StarException> description() const override;

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_interpolation(float extrapolationHint) override;
    [[nodiscard]] std::expected<void, StarException> disable_interpolation() override;

    Vec2F position() const override;
    RectF meta_bound_box() const override;

    bool ephemeral() const override;

    [[nodiscard]] std::expected<bool, StarException> should_destroy() const override;

    // Performs the world occupancy checks that should_destroy() avoids.
    [[nodiscard]] std::expected<bool, StarException> check_broken() override;

    // Base tile grid position
    Vec2I tile_position() const override;
    [[nodiscard]] std::expected<void, StarException>
    set_tile_position(Vec2I const& tilePosition) override;

    // Spaces this plant currently occupies
    List<Vec2I> spaces() const override;

    // Root blocks for this plant.
    List<Vec2I> roots() const override;

    [[nodiscard]] std::expected<void, StarException> update(float dt,
                                                            std::uint64_t currentStep) override;

    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback) override;
    bool has_pending_render_events() const;

    [[nodiscard]] std::expected<void, StarException>
    render(RenderCallback& renderCallback) override;

    [[nodiscard]] std::expected<bool, StarException>
    damage_tiles(List<Vec2I> const& positions, Vec2F const& sourcePosition,
                 TileDamage const& tileDamage) override;

    // Central root position
    Vec2I primary_root() const;
    // Plant hangs from the ceiling
    bool ceiling() const;

    List<PlantPiece> pieces() const;
    RectF interactive_bound_box() const override;
private:
    friend class PlantDrop;
    static void describe_definition_(ExceptionSummary::EntityDetail& detail,
                                     std::shared_ptr<PlantDefinition const> const& definition,
                                     Json const& sapling);
    [[nodiscard]] static std::expected<std::shared_ptr<Plant>, StarException>
    create_uninitialized_(Root& root);
    [[nodiscard]] std::expected<void, StarException> initialize_(ByteArray const& netStore,
                                                                 NetCompatibilityRules rules);
    [[nodiscard]] std::expected<void, StarException> initialize_(Json const& diskStore);
    [[nodiscard]] std::expected<void, StarException> initialize_(BushVariant const& config,
                                                                 std::uint64_t seed);
    [[nodiscard]] std::expected<void, StarException> initialize_(GrassVariant const& config,
                                                                 std::uint64_t seed);
    [[nodiscard]] std::expected<void, StarException> initialize_(TreeVariant const& config,
                                                                 std::uint64_t seed);

    friend class WorldServer;
    [[nodiscard]] std::expected<void, StarException> tick_wind_(float dt);
    [[nodiscard]] std::expected<void, StarException> tick_master_(float dt);
    explicit Plant(Root& root);

    struct PendingFall {
        static constexpr auto NO_SLOT = std::numeric_limits<std::size_t>::max();

        Vec2F breakPoint;
        Vec2F worldBreakPoint;
        Vec2F fallVector;
        String description;
        float random;
        bool first = true;
        // Standing piece index <-> stable slot in the flattened segment groups.
        std::vector<std::size_t> slots;
        std::vector<std::size_t> indices;
        std::vector<std::size_t> segmentEnds;
        std::shared_ptr<PlantDrop> unpublishedDrop;
    };

    [[nodiscard]] std::expected<void, StarException>
    break_at_position_(World& world, Vec2I const& position, Vec2F const& sourcePosition);
    [[nodiscard]] std::expected<void, StarException> publish_fall_(World& world,
                                                                   PendingFall& pending);
    [[nodiscard]] std::expected<void, StarException> resume_felling_(World& world);
    Vec2I base_damage_position_(List<Vec2I> const& positions, WorldGeometry const& geometry) const;

    struct PieceGeometry {
        List<Vec2I> spaces;
        List<Vec2I> roots;
        RectF boundBox;
        RectF metaBoundBox;
    };

    [[nodiscard]] std::expected<PieceGeometry, StarException>
    prepare_piece_geometry_(List<PlantPiece>& pieces) const;
    [[nodiscard]] std::expected<void, StarException> initialize_piece_geometry_();
    [[nodiscard]] std::expected<void, StarException> replace_pieces_(List<PlantPiece>&& pieces);
    PieceGeometry derive_piece_geometry_(List<PlantPiece> const& pieces) const;
    void commit_piece_geometry_(PieceGeometry&& geometry);
    float previousWindTime_ = 0.0f;
    float previousWindLevel_ = 0.0f;
    float presentationDamageXOffset_ = 0.0f;

    [[nodiscard]] std::expected<void, StarException> read_pieces_(ByteArray const& pieces);
    [[nodiscard]] std::expected<ByteArray, StarException> write_pieces_() const;

    [[nodiscard]] std::expected<void, StarException> read_pieces_from_json_(Json const& pieces);
    [[nodiscard]] std::expected<Json, StarException> write_pieces_to_json_() const;

    static constexpr auto disk_properties_();
    [[nodiscard]] std::expected<void, StarException> setup_net_states_();
    [[nodiscard]] std::expected<void, StarException> load_net_states_();
    [[nodiscard]] std::expected<void, StarException> store_net_states_();

    Vec2I tilePosition_;
    PieceGeometry pieceGeometry_;

    Json descriptions_;
    std::shared_ptr<PlantDefinition const> definition_;

    bool ephemeral_ = false;

    Json stemDropConfig_;
    Json foliageDropConfig_;
    Json saplingDropConfig_;

    List<PlantPiece> pieces_;
    std::unique_ptr<PendingFall> pendingFall_;
    bool piecesUpdated_ = true;
    bool piecesUpdatePending_ = false;

    bool ceiling_ = false;
    bool broken_ = false;
    bool fallsWhenDead_ = false;

    float windTime_ = 0.0f;
    float windLevel_ = 0.0f;

    TileDamageParameters tileDamageParameters_;
    std::shared_ptr<EntityTileDamageStatus> tileDamageStatus_;
    float tileDamageX_ = 0.0f;
    float tileDamageY_ = 0.0f;
    bool tileDamageEventTrigger_ = false;
    bool tileDamageEvent_ = false;

    [[nodiscard]] static std::expected<void, StarException>
    prepare_sound_(Root& root, Json const& config, String const& mode, std::optional<Json>& selected,
                   std::shared_ptr<AudioInstance>& pending);

    struct DamageEffect {
        Vec2F origin;
        Vec2F offset;
        bool particlesPrepared = false;
        std::uint32_t remaining = 0;
        float hueShift = 0.0f;
        std::shared_ptr<JsonArray const> particleOptions{};
        std::optional<Json> selectedParticle{};
        std::optional<Particle> pendingParticle{};
        std::optional<Json> selectedSound{};
        std::shared_ptr<AudioInstance> pendingAudio{};
    };
    [[nodiscard]] std::expected<bool, StarException> submit_damage_effect_(RenderCallback& callback,
                                                                           DamageEffect& effect);
    std::unique_ptr<DamageEffect> damageEffect_;

    NetElementTopGroup netGroup_;
    NetElementBytes piecesNetState_;
    NetElementFloat tileDamageXNetState_;
    NetElementFloat tileDamageYNetState_;
    NetElementEvent tileDamageEventNetState_;
};

}  // namespace Star

export module star.plant;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::Plant;
using ::Star::TreeVariant;
using ::Star::GrassVariant;
using ::Star::BushVariant;
using ::Star::PlantExceptionTag;
using ::Star::PlantException;
}  // namespace Star
