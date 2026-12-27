module;
import std;
import star.resource_graph;
import star.content_runtime;
import star.string;
import star.list;
import star.map;
import star.format;
import star.json;
import star.bi_map;
import star.poly;
import star.vector;
import star.game_types;
import star.liquid_types;
import star.material_types;
import star.random;
import star.set;
import star.ordered_map;
import star.lru_cache;
import star.type_identity;

import star.item_descriptor;
import star.world_geometry;

import star.rect;
namespace Star {
class Root;

struct DungeonExceptionTag {
    static constexpr std::string_view name() {
        return "DungeonException";
    }
};
using DungeonException = StarError<DungeonExceptionTag, StarException>;

class DungeonDefinition;
class DungeonGenerator;
struct DungeonPlan;
struct DungeonLayouts;
class DungeonPlacementMap;

class DungeonGeneratorWorldFacade {
public:
    virtual ~DungeonGeneratorWorldFacade() = default;

    struct Material {
        MaterialId material;
        MaterialHue hueshift;
        MaterialColorVariant colorVariant;
    };

    struct Mod {
        ModId mod;
        MaterialHue hueshift;
    };

    struct TileLayers {
        Map<Vec2I, Material> const& background;
        Map<Vec2I, Material> const& foreground;
        Map<Vec2I, Mod> const& foregroundMods;
        Map<Vec2I, Mod> const& backgroundMods;
    };

    // Commands stay ordered by unwrapped brush position, even when several
    // positions wrap onto the same tile. Recording facades see every command.
    [[nodiscard]] virtual std::expected<void, StarException>
    write_materials(WorldGeometry const& geometry, TileLayers const& layers, TileLayer layer) {
        bool front = layer == TileLayer::Foreground;
        for (auto const& [pos, value] : front ? layers.foreground : layers.background) {
            auto wrapped = geometry.xwrap(pos);
            auto applied = front ? set_foreground_material(wrapped, value.material, value.hueshift,
                                                           value.colorVariant)
                                 : set_background_material(wrapped, value.material, value.hueshift,
                                                           value.colorVariant);
            if (!applied)
                return applied;
        }
        return {};
    }

    [[nodiscard]] virtual std::expected<void, StarException>
    write_mods(WorldGeometry const& geometry, TileLayers const& layers) {
        for (auto const& [pos, value] : layers.foregroundMods)
            if (auto applied = set_foreground_mod(geometry.xwrap(pos), value.mod, value.hueshift);
                !applied)
                return applied;
        for (auto const& [pos, value] : layers.backgroundMods)
            if (auto applied = set_background_mod(geometry.xwrap(pos), value.mod, value.hueshift);
                !applied)
                return applied;
        return {};
    }

    [[nodiscard]] virtual std::expected<void, StarException>
    write_dungeon_ids(Map<Vec2I, DungeonId> const& ids) {
        for (auto const& [pos, id] : ids)
            if (auto applied = set_dungeon_id_at(pos, id); !applied)
                return applied;
        return {};
    }

    // Hint that the given rectangular region is dungeon generated, and thus
    // would not receive the normal entity generation steps.
    [[nodiscard]] virtual std::expected<void, StarException> mark_region(RectI const& region) = 0;
    // Mark the region as needing terrain to properly integrate with the dungeon
    [[nodiscard]] virtual std::expected<void, StarException> mark_terrain(PolyF const& region) = 0;
    // Mark the region as needing space to properly integrate with the dungeon
    [[nodiscard]] virtual std::expected<void, StarException> mark_space(PolyF const& region) = 0;

    [[nodiscard]] virtual std::expected<void, StarException>
    set_foreground_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                            MaterialColorVariant colorVariant) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_background_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                            MaterialColorVariant colorVariant) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_foreground_mod(Vec2I const& position, ModId mod, MaterialHue hueshift) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_background_mod(Vec2I const& position, ModId mod, MaterialHue hueshift) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    place_object(Vec2I const& pos, String const& objectName, Star::Direction direction,
                 Json const& parameters) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    place_vehicle(Vec2F const& pos, String const& vehicleName, Json const& parameters) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    place_surface_biome_items(Vec2I const& pos) = 0;
    [[nodiscard]] virtual std::expected<void, StarException> place_biome_tree(Vec2I const& pos) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    add_drop(Vec2F const& position, ItemDescriptor const& item) = 0;
    [[nodiscard]] virtual std::expected<void, StarException> spawn_npc(Vec2F const& position,
                                                                       Json const& parameters) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    spawn_stagehand(Vec2F const& position, Json const& definition) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_liquid(Vec2I const& pos, LiquidStore const& liquid) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    connect_wire_group(List<Vec2I> const& wireGroup) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_tile_protection(DungeonId dungeonId, bool isProtected) = 0;
    [[nodiscard]] virtual std::expected<bool, StarException> check_solid(Vec2I const& position,
                                                                         TileLayer layer) = 0;
    [[nodiscard]] virtual std::expected<bool, StarException> check_open(Vec2I const& position,
                                                                        TileLayer layer) = 0;
    [[nodiscard]] virtual std::expected<bool, StarException>
    check_ocean_liquid(Vec2I const& position) = 0;
    [[nodiscard]] virtual std::expected<DungeonId, StarException>
    get_dungeon_id_at(Vec2I const& position) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_dungeon_id_at(Vec2I const& position, DungeonId dungeonId) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions,
                        bool clearAnchoredObjects) = 0;

    virtual WorldGeometry get_world_geometry() const = 0;

    [[nodiscard]] virtual std::expected<void, StarException>
    set_player_start(Vec2F const& startPosition) = 0;
};

namespace dungeon {
class Part;
struct Tile;
struct TileConnector;

[[nodiscard]] std::expected<void, StarException>
pressurize_liquids(Map<Vec2I, LiquidStore>& liquids);

class DungeonGeneratorWriter {
    Root& root_;
public:
    Root& root() const {
        return root_;
    }
    // The facade must outlive the writer.
    DungeonGeneratorWriter(Root& root, DungeonGeneratorWorldFacade& facade,
                           std::optional<int> terrainMarkingSurfaceLevel,
                           std::optional<int> terrainSurfaceSpaceExtends);

    Vec2I wrap_position(Vec2I const& pos) const;

    void set_mark_dungeon_id(std::optional<DungeonId> markDungeonId = {});

    void request_liquid(Vec2I const& pos, LiquidStore const& liquid);
    void set_liquid(Vec2I const& pos, LiquidStore const& liquid);
    void set_foreground_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                                 MaterialColorVariant colorVariant);
    void set_background_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                                 MaterialColorVariant colorVariant);
    void set_foreground_mod(Vec2I const& position, ModId mod, MaterialHue hueshift);
    void set_background_mod(Vec2I const& position, ModId mod, MaterialHue hueshift);
    bool needs_foreground_biome_mod(Vec2I const& position) const;
    bool needs_background_biome_mod(Vec2I const& position) const;
    void place_object(Vec2I const& position, String const& objectType, Direction direction,
                      Json const& parameters);
    void place_vehicle(Vec2F const& pos, String const& vehicleName, Json const& parameters);
    void place_surface_biome_items(Vec2I const& pos);
    void place_biome_tree(Vec2I const& pos);
    void add_drop(Vec2F const& position, ItemDescriptor const& item);
    void request_wire(Vec2I const& position, String const& wireGroup, bool partLocal);
    void spawn_npc(Vec2F const& pos, Json const& definition);
    void spawn_stagehand(Vec2F const& pos, Json const& definition);
    [[nodiscard]] std::expected<void, StarException> set_player_start(Vec2F const& startPosition);
    [[nodiscard]] std::expected<bool, StarException> check_solid(Vec2I position, TileLayer layer);
    [[nodiscard]] std::expected<bool, StarException> check_open(Vec2I position, TileLayer layer);
    [[nodiscard]] std::expected<bool, StarException> check_liquid(Vec2I const& position);
    [[nodiscard]] std::expected<bool, StarException> other_dungeon_present(Vec2I position);
    void set_dungeon_id(Vec2I const& pos, DungeonId dungeonId);
    void mark_position(Vec2F const& pos);
    void mark_position(Vec2I const& pos);
    void finish_part();

    [[nodiscard]] std::expected<void, StarException>
    clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions,
                        bool clearAnchoredObjects);

    [[nodiscard]] std::expected<void, StarException> flush_liquids();
    // A facade failure leaves any earlier world changes in place.
    // Transfer the written regions only after the facade has consumed them.
    [[nodiscard]] std::expected<List<RectI>, StarException> flush();

    // Discard staged state; this does not undo any facade calls.
    void reset();
private:
    struct ObjectSettings {
        ObjectSettings() : direction() {}
        ObjectSettings(String const& objectName, Direction direction, Json const& parameters)
            : objectName(objectName),
              direction(direction),
              parameters(parameters) {}

        String objectName;
        Direction direction;
        Json parameters;
    };

    DungeonGeneratorWorldFacade& facade_;
    std::optional<int> terrainMarkingSurfaceLevel_;
    std::optional<int> terrainSurfaceSpaceExtends_;

    Map<Vec2I, LiquidStore> pendingLiquids_;

    Map<Vec2I, DungeonGeneratorWorldFacade::Material> foregroundMaterial_;
    Map<Vec2I, DungeonGeneratorWorldFacade::Material> backgroundMaterial_;
    Map<Vec2I, DungeonGeneratorWorldFacade::Mod> foregroundMod_;
    Map<Vec2I, DungeonGeneratorWorldFacade::Mod> backgroundMod_;

    Map<Vec2I, ObjectSettings> objects_;
    Map<Vec2F, std::pair<String, Json>> vehicles_;
    Set<Vec2I> biomeTrees_;
    Set<Vec2I> biomeItems_;
    Map<Vec2F, ItemDescriptor> drops_;
    Map<Vec2F, Json> npcs_;
    Map<Vec2F, Json> stagehands_;
    Map<Vec2I, DungeonId> dungeonIds_;

    Map<Vec2I, LiquidStore> liquids_;

    StringMap<Set<Vec2I>> globalWires_;
    List<Set<Vec2I>> localWires_;
    StringMap<Set<Vec2I>> openLocalWires_;

    std::optional<DungeonId> markDungeonId_;
    RectI currentBounds_;
    List<RectI> boundingBoxes_;
};

struct PlacementRequirement {
    enum class Kind : std::uint8_t { Air, Solid, Liquid, Dry };
    Kind kind;
    TileLayer layer = TileLayer::Foreground;

    template <typename Reader>
    requires std::same_as<Reader, DungeonGeneratorWriter> ||
             std::same_as<Reader, DungeonPlacementMap>
    [[nodiscard]] std::expected<bool, StarException> matches(Vec2I position, Reader& reader) const {
        switch (kind) {
            case Kind::Air:
                return reader.check_open(position, layer);
            case Kind::Solid:
                return reader.check_solid(position, layer);
            case Kind::Liquid:
                return reader.check_liquid(position);
            case Kind::Dry:
                {
                    auto liquid = reader.check_liquid(position);
                    if (!liquid)
                        return std::unexpected(std::move(liquid.error()));
                    return !*liquid;
                }
        }
        std::unreachable();
    }
};

class Rule {
public:
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<Rule>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<Rule>();
    }

    [[nodiscard]] static std::expected<std::optional<std::shared_ptr<Rule const>>, StarException>
    parse(Root& root, Json const& rule);
    [[nodiscard]] static std::expected<List<std::shared_ptr<Rule const>>, StarException>
    read_rules(Root& root, Json const& rules);

    virtual ~Rule() = default;

    virtual std::optional<PlacementRequirement> placement_requirement() const {
        return {};
    }

    virtual bool overdrawable() const;
    virtual bool ignore_part_maximum() const;
    virtual bool allow_spawn_count(int currentCount) const;

    virtual bool does_not_connect_to_part(String const& name) const;
    virtual bool check_part_combinations_allowed(StringMap<int> const& placementCounter) const;
protected:
    Rule() = default;
};

class WorldGenMustContainAirRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<WorldGenMustContainAirRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<WorldGenMustContainAirRule>();
    }

    WorldGenMustContainAirRule(TileLayer layer) : layer(layer) {}

    std::optional<PlacementRequirement> placement_requirement() const override {
        return PlacementRequirement{PlacementRequirement::Kind::Air, layer};
    }

    TileLayer layer;
};

class WorldGenMustContainSolidRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<WorldGenMustContainSolidRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<WorldGenMustContainSolidRule>();
    }

    WorldGenMustContainSolidRule(TileLayer layer) : layer(layer) {}

    std::optional<PlacementRequirement> placement_requirement() const override {
        return PlacementRequirement{PlacementRequirement::Kind::Solid, layer};
    }

    TileLayer layer;
};

class WorldGenMustContainLiquidRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<WorldGenMustContainLiquidRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<WorldGenMustContainLiquidRule>();
    }

    WorldGenMustContainLiquidRule() = default;

    std::optional<PlacementRequirement> placement_requirement() const override {
        return PlacementRequirement{PlacementRequirement::Kind::Liquid};
    }
};

class WorldGenMustNotContainLiquidRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<WorldGenMustNotContainLiquidRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<WorldGenMustNotContainLiquidRule>();
    }

    WorldGenMustNotContainLiquidRule() = default;

    std::optional<PlacementRequirement> placement_requirement() const override {
        return PlacementRequirement{PlacementRequirement::Kind::Dry};
    }
};

class AllowOverdrawingRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<AllowOverdrawingRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<AllowOverdrawingRule>();
    }

    AllowOverdrawingRule() = default;

    bool overdrawable() const override {
        return true;
    }
};

class IgnorePartMaximumRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<IgnorePartMaximumRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<IgnorePartMaximumRule>();
    }

    IgnorePartMaximumRule() = default;

    bool ignore_part_maximum() const override {
        return true;
    }
};

class MaxSpawnCountRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<MaxSpawnCountRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<MaxSpawnCountRule>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<MaxSpawnCountRule>, StarException>
    create(Json const& rule);

    bool allow_spawn_count(int currentCount) const override {
        return currentCount < maxCount_;
    }
private:
    MaxSpawnCountRule() = default;
    int maxCount_;
};

class DoNotConnectToPartRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<DoNotConnectToPartRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<DoNotConnectToPartRule>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<DoNotConnectToPartRule>, StarException>
    create(Json const& rule);

    bool does_not_connect_to_part(String const& name) const override {
        return partNames_.contains(name);
    }
private:
    DoNotConnectToPartRule() = default;
    StringSet partNames_;
};

class DoNotCombineWithRule : public Rule {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<DoNotCombineWithRule, Rule>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<DoNotCombineWithRule>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<DoNotCombineWithRule>, StarException>
    create(Json const& rule);

    bool check_part_combinations_allowed(StringMap<int> const& placementCounter) const override {
        for (auto const& part : parts_) {
            if (auto entry = placementCounter.find(part);
                entry != placementCounter.end() && entry->second > 0)
                return false;
        }
        return true;
    }
private:
    DoNotCombineWithRule() = default;
    StringSet parts_;
};

enum class Phase {
    ClearPhase,
    WallPhase,
    ModsPhase,
    ObjectPhase,
    BiomeTreesPhase,
    BiomeItemsPhase,
    WirePhase,
    ItemPhase,
    NpcPhase,
    DungeonIdPhase
};

constexpr std::uint16_t phase_bit(Phase phase) {
    return 1u << std::to_underlying(phase);
}

class Brush {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException>
    parse(Root& root, Json const& brush);
    [[nodiscard]] static std::expected<List<std::shared_ptr<Brush const>>, StarException>
    read_brushes(Root& root, Json const& brushes);

    virtual ~Brush() = default;

    // Custom, random and invalid brushes may do work or fail in any phase.
    virtual std::uint16_t paint_phases() const {
        return (phase_bit(Phase::DungeonIdPhase) << 1) - 1;
    }

    [[nodiscard]] virtual std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const = 0;
protected:
    Brush() = default;
};

template <Phase... phases>
class PhasedBrush : public Brush {
public:
    std::uint16_t paint_phases() const final {
        return (phase_bit(phases) | ...);
    }
};

class RandomBrush : public Brush {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<RandomBrush>, StarException>
    create(Root& root, Json const& brush);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    RandomBrush() = default;
    List<std::shared_ptr<Brush const>> brushes_;
    std::int64_t seed_;
};

class ClearBrush : public PhasedBrush<Phase::ClearPhase> {
public:
    ClearBrush() = default;

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
};

class FrontBrush : public PhasedBrush<Phase::WallPhase> {
public:
    FrontBrush(String material, std::optional<String> mod, MaterialHue materialHue,
               MaterialHue modHue, MaterialColorVariant colorVariant);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    String material_;
    MaterialHue materialHue_;
    MaterialColorVariant colorVariant_;
    std::optional<String> mod_;
    MaterialHue modHue_;
};

class BackBrush : public PhasedBrush<Phase::WallPhase> {
public:
    BackBrush(String material, std::optional<String> mod, MaterialHue materialHue,
              MaterialHue modHue, MaterialColorVariant colorVariant);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    String material_;
    MaterialHue materialHue_;
    MaterialColorVariant colorVariant_;
    std::optional<String> mod_;
    MaterialHue modHue_;
};

class ObjectBrush : public PhasedBrush<Phase::ObjectPhase> {
public:
    ObjectBrush(String const& object, Star::Direction direction, Json const& parameters);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    String object_;
    Star::Direction direction_;
    Json parameters_;
};

class VehicleBrush : public PhasedBrush<Phase::ObjectPhase> {
public:
    VehicleBrush(String const& vehicle, Json const& parameters);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    String vehicle_;
    Json parameters_;
};

class BiomeItemsBrush : public PhasedBrush<Phase::BiomeItemsPhase> {
public:
    BiomeItemsBrush() = default;

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
};

class BiomeTreeBrush : public PhasedBrush<Phase::BiomeTreesPhase> {
public:
    BiomeTreeBrush() = default;

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
};

class ItemBrush : public PhasedBrush<Phase::ItemPhase> {
public:
    ItemBrush(ItemDescriptor const& item);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    ItemDescriptor item_;
};

class NpcBrush : public PhasedBrush<Phase::NpcPhase> {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<NpcBrush>, StarException>
    create(Root& root, Json const& brush);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    NpcBrush() = default;
    Json npc_;
};

class StagehandBrush : public PhasedBrush<Phase::NpcPhase> {
public:
    StagehandBrush(Json const& definition);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    Json definition_;
};

class DungeonIdBrush : public PhasedBrush<Phase::DungeonIdPhase> {
public:
    DungeonIdBrush(DungeonId dungeonId);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    DungeonId dungeonId_;
};

class SurfaceBrush : public PhasedBrush<Phase::WallPhase, Phase::ModsPhase> {
public:
    SurfaceBrush(MaterialId material, std::optional<String> mod);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    MaterialId material_;
    std::optional<String> mod_;
};

class SurfaceBackgroundBrush : public PhasedBrush<Phase::WallPhase, Phase::ModsPhase> {
public:
    SurfaceBackgroundBrush(MaterialId material, std::optional<String> mod);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    MaterialId material_;
    std::optional<String> mod_;
};

class LiquidBrush : public Brush {
public:
    LiquidBrush(String const& liquidName, float quantity, bool source);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    String liquid_;
    float quantity_;
    bool source_;
};

class WireBrush : public PhasedBrush<Phase::WirePhase> {
public:
    WireBrush(String wireGroup, bool partLocal)
        : wireGroup_(std::move(wireGroup)),
          partLocal_(partLocal) {}

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    String wireGroup_;
    bool partLocal_;
};

class PlayerStartBrush : public PhasedBrush<Phase::NpcPhase> {
public:
    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
};

// InvalidBrush reports an error when it is painted. This brush is used on
// tiles
// that represent objects that have been removed from the game.
class InvalidBrush : public Brush {
public:
    InvalidBrush(std::optional<String> nameHint);

    [[nodiscard]] std::expected<void, StarException>
    paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const override;
private:
    std::optional<String> nameHint_;
};

enum class Direction : std::uint8_t { Left = 0, Right = 1, Up = 2, Down = 3, Unknown = 4, Any = 5 };
inline constexpr auto DUNGEON_DIRECTION_NAMES = sorted_enum_names(
    std::to_array<std::pair<Direction, std::string_view>>({{Direction::Left, "left"},
                                                           {Direction::Right, "right"},
                                                           {Direction::Up, "up"},
                                                           {Direction::Down, "down"},
                                                           {Direction::Unknown, "unknown"},
                                                           {Direction::Any, "any"}}));

class Connector {
public:
    Connector(Part const& part, String value, bool forwardOnly, Direction direction, Vec2I offset);

    [[nodiscard]] std::expected<bool, StarException>
    accepts_direction_from(Connector const& connector) const;

    String const& value() const;
    Vec2I position_adjustment() const;
    Part const& part() const;
    Vec2I offset() const;
private:
    friend class Star::DungeonDefinition;
    friend class Part;
    String value_;
    bool forwardOnly_;
    Direction direction_;
    Vec2I offset_;
    std::reference_wrapper<Part const> part_;
};

using ConnectorCandidates = List<std::reference_wrapper<Connector const>>;

// Callback errors propagate through readers, scans and placement. A successful
// true still means the original early exit, not a generation failure.
using TileCallback = std::function<std::expected<bool, StarException>(Vec2I, Tile const&)>;

using PrepareFootprint = std::function<std::expected<bool, StarException>(RectI const&)>;

// Only for owner-sector generation. Both rectangles are unwrapped and half-open.
struct PlacementScope {
    RectI const& bounds;
    Vec2U worldSize;
    PrepareFootprint const& prepare;
};

class PartReader {
public:
    virtual ~PartReader() = default;

    [[nodiscard]] virtual std::expected<void, StarException> read_asset(String const& asset) = 0;

    // Returns the dimensions of the part
    virtual Vec2U size() const = 0;

    // Iterate over every tile in every layer of the part.
    // The callback receives the position of the tile (within the part), and
    // the tile at that position.
    // Tile references remain valid for this reader's lifetime after loading
    // finishes, including when the caller caches an ordered paint plan.
    // The callback can return true to exit from the loop early.
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_tile(TileCallback const& callback) const = 0;

    // Calls the callback with only the tiles at the given position.
    [[nodiscard]] virtual std::expected<void, StarException>
    for_each_tile_at(Vec2I pos, TileCallback const& callback) const = 0;
protected:
    PartReader() = default;
};

class Part {
    Root& root_;
public:
    Root& root() const {
        return root_;
    }
    String const& name() const;
    Vec2U size() const;
    Vec2I anchor_point() const;
    float chance() const;
    bool mark_dungeon_id() const;
    std::optional<float> minimum_threat_level() const;
    std::optional<float> maximum_threat_level() const;
    bool clear_anchored_objects() const;
    [[nodiscard]] std::expected<int, StarException> placement_level_constraint() const;
    bool ignores_part_maximum() const;
    bool allows_placement(int currentPlacementCount) const;
    List<std::shared_ptr<Connector const>> const& connections() const;
    bool does_not_connect_to(Part const& part) const;
    bool check_part_combinations_allowed(StringMap<int> const& placementCounts) const;
    std::span<Vec2I const> occupied_offsets() const {
        return occupiedOffsets_;
    }
    std::span<Vec2I const> modified_offsets() const {
        return modifiedOffsets_;
    }
    struct SiteCheck {
        Vec2I offset;
        enum class Kind : std::uint8_t { Clear, FrontAir, FrontSolid, BackAir, BackSolid };
        Kind kind;
    };
    // Necessary conditions only, for owner-sector trials after worldgen_footprint.
    // Every origin-relative offset must be free of dungeon IDs. Clear requires
    // nothing else; material kinds additionally constrain the indicated layer.
    std::span<SiteCheck const> site_checks() const {
        return {siteChecks_.data(), siteCheckCount_};
    }
    // Also validates actual paint and occupied offsets outside the nominal rectangle.
    [[nodiscard]] std::expected<RectI, StarException> placement_bounds(Vec2I origin) const;
    // A natural trial can be projected onto its seven vertical lanes before
    // choosing (or even loading) an anchor. No part or world references escape.
    class AnchorLayout {
    public:
        AnchorLayout(RectI bounds, Vec2U worldSize, Vec2I position);
        bool matches(RectI const& bounds, Vec2U worldSize, Vec2I position,
                     RectI const& owner) const;
        // Offsets for common checks are relative to the requested site.
        std::uint32_t owner_lanes(Vec2I offset) const;
        // Only the returned lanes (bit i = shift i - 3) have valid footprints.
        std::uint32_t footprints(Part const& part, std::uint32_t lanes,
                                 std::array<RectI, 7>& output) const;
    private:
        RectI bounds_;
        Vec2U worldSize_;
        Vec2I position_;
        std::uint64_t ownerRows_{};
        int floor_{};
        int ceiling_{};
    };
    // Complete tile event envelope, including off-map layers and object anchors.
    [[nodiscard]] std::optional<RectI> worldgen_footprint(Vec2I origin, PlacementScope const& scope,
                                                         RectI const& placed = RectI::null()) const;
    [[nodiscard]] std::expected<bool, StarException>
    collides_with_places(Vec2I pos, Set<Vec2I> const& places) const;

    [[nodiscard]] std::expected<bool, StarException>
    can_place(Vec2I pos, DungeonGeneratorWriter& writer) const;
    [[nodiscard]] std::expected<bool, StarException>
    can_place(Vec2I pos, DungeonPlacementMap& placement) const;
    // Bit i is origin first + (0, i). Survivors still need ordered validation.
    [[nodiscard]] std::uint32_t filter_shifts(Vec2I first, std::uint32_t candidates,
                                              DungeonPlacementMap& placement) const;

    [[nodiscard]] std::expected<void, StarException> place(Vec2I pos, Set<Vec2I> const& places,
                                                           DungeonGeneratorWriter& writer) const;

    [[nodiscard]] std::expected<void, StarException>
    for_each_tile(TileCallback const& callback) const;
private:
    friend struct Star::DungeonPlan;
    [[nodiscard]] static std::expected<std::shared_ptr<Part>, StarException>
    read_(Root& root, DungeonDefinition const& dungeon, Json const& part,
          std::unique_ptr<PartReader> reader);
    [[nodiscard]] std::expected<void, StarException> report_connectors_() const;
    explicit Part(Root& root) : root_(root) {}
    template <typename Reader>
    [[nodiscard]] std::expected<bool, StarException> can_place_(Vec2I pos, Reader& reader) const;
    friend class Star::DungeonGenerator;
    template <typename Places>
    [[nodiscard]] std::expected<bool, StarException> collides_(Vec2I pos, Places& places) const;
    template <typename Places>
    [[nodiscard]] std::expected<void, StarException>
    place_(Vec2I pos, Places& places, DungeonGeneratorWriter& writer) const;
    template <bool checkPosition, typename Places>
    [[nodiscard]] std::expected<void, StarException>
    place_phase_(Vec2I pos, Phase phase, Places& places, DungeonGeneratorWriter& writer) const;

    [[nodiscard]] std::expected<bool, StarException> tile_uses_places_(Vec2I pos) const;
    Direction pick_by_edge_(Vec2I position) const;
    [[nodiscard]] std::expected<Direction, StarException> pick_by_neighbours_(Vec2I pos) const;
    [[nodiscard]] std::expected<void, StarException>
    add_connector_(Vec2I position, TileConnector const& connector);
    [[nodiscard]] std::expected<void, StarException> scan_tiles_();
    void compile_site_checks_();

    struct PaintEvent {
        std::reference_wrapper<Tile const> tile;
        std::uint16_t phases;
        bool usesPlaces;
    };

    std::unique_ptr<PartReader const> reader_;

    String name_;
    List<std::shared_ptr<Rule const>> rules_;

    List<std::shared_ptr<Connector const>> connections_;
    // Every tile probes the dungeon ID, including duplicates and brushless layers.
    // Only constrained events need extra storage; index by occurrence, not position.
    struct PlacementCheck {
        std::size_t event;
        PlacementRequirement requirement;
    };
    List<Vec2I> tileOffsets_;
    List<PlacementCheck> placementChecks_;
    std::array<SiteCheck, 15> siteChecks_;
    std::uint8_t siteCheckCount_ = 0;
    List<Vec2I> occupiedOffsets_;
    List<Vec2I> modifiedOffsets_;
    // Same order and indices as modified_offsets_. reader_ owns the tiles.
    List<PaintEvent> paintEvents_;
    std::uint16_t paintPhases_ = 0;
    RectI tileBounds_;
    RectI tileOrigins_;
    RectI paintOrigins_;
    Vec2I placementAir_;
    Vec2I placementGround_;
    Vec2I anchorPoint_;
    bool overrideAllowAlways_;
    std::optional<float> minimumThreatLevel_;
    std::optional<float> maximumThreatLevel_;
    bool clearAnchoredObjects_;
    Vec2U size_;
    float chance_;
    bool markDungeonId_;
};

struct TileConnector {
    String value;
    bool forwardOnly;
    Direction direction = Direction::Unknown;
};

struct Tile {
    [[nodiscard]] std::expected<void, StarException> place(Vec2I position, Phase phase,
                                                           DungeonGeneratorWriter& writer) const;
    bool uses_places() const;
    bool modifies_places() const;

    List<std::shared_ptr<Brush const>> brushes;
    List<std::shared_ptr<Rule const>> rules;
    std::optional<TileConnector> connector;
};
}  // namespace dungeon

class DungeonDefinition {
    Root& root_;
public:
    // Public definition access always observes a complete, immutable part map.
    Root& root() const {
        return root_;
    }
    [[nodiscard]] static std::expected<std::shared_ptr<DungeonDefinition>, StarException>
    create(Root& root, JsonObject const& definition, String const& directory);

    JsonObject metadata() const;
    String directory() const;
    String name() const;
    String display_name() const;
    bool is_protected() const;
    std::optional<float> gravity() const;
    std::optional<bool> breathable() const;
    StringMap<std::shared_ptr<dungeon::Part const>> const& parts() const;
    // Refill the caller's scratch buffer in draw order; entries borrow from this definition.
    [[nodiscard]] std::expected<void, StarException>
    find_connectable_parts(dungeon::Connector const& connector,
                           dungeon::ConnectorCandidates& result) const;

    List<String> const& anchors() const;
    // Necessary for every anchor, relative to the requested site, not the part origin.
    std::span<dungeon::Part::SiteCheck const> common_site_checks() const {
        return commonSiteChecks_;
    }
    std::optional<Json> const& opt_tileset() const;
    int max_parts() const;
    int max_radius() const;
    int extend_surface_free_space() const;
private:
    friend struct DungeonPlan;
    void compile_indexes_();
    explicit DungeonDefinition(Root& root) : root_(root) {}
    JsonObject metadata_;
    String directory_;
    String name_;
    String displayName_;
    String species_;
    bool isProtected_;
    List<std::shared_ptr<dungeon::Rule const>> rules_;
    StringMap<std::shared_ptr<dungeon::Part const>> parts_;
    struct ConnectorBucket {
        dungeon::ConnectorCandidates all;
        std::array<dungeon::ConnectorCandidates, 4> byDirection;
    };
    StringMap<ConnectorBucket> connectorsByValue_;
    List<String> anchors_;
    List<dungeon::Part::SiteCheck> commonSiteChecks_;
    std::optional<Json> tileset_;

    int maxRadius_;
    int maxParts_;
    int extendSurfaceFreeSpace_;

    std::optional<float> gravity_;
    std::optional<bool> breathable_;
};

class DungeonDefinitions {
    Root& root_;
public:
    Root& root() const {
        return root_;
    }
    [[nodiscard]] static std::expected<std::shared_ptr<DungeonDefinitions>, StarException>
    create(ResourceInputs<DungeonDefinitions> const& inputs, Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<DungeonDefinition const>, StarException>
    get(String const& name) const;
    [[nodiscard]] std::expected<JsonObject, StarException> get_metadata(String const& name) const;
    // Only headers, never seeded brushes. Errors belong to the ordered demand.
    [[nodiscard]] std::expected<void, StarException>
    prefetch(std::span<String const> names) const;
private:
    friend class DungeonGenerator;
    explicit DungeonDefinitions(Root& root);
    [[nodiscard]] std::expected<std::shared_ptr<DungeonPlan>, StarException>
    plan_(String const& name) const;
    [[nodiscard]] std::expected<std::shared_ptr<DungeonPlan>, StarException>
    read_plan_(String const& path) const;

    StringMap<String> paths_;
    mutable std::mutex cacheMutex_;
    mutable HashLruCache<String, std::shared_ptr<DungeonPlan>> definitionCache_;
    std::shared_ptr<DungeonLayouts> layouts_;
};

struct DungeonBuildResult {
    List<RectI> bounds;
    Set<Vec2I> modifiedTiles;
};

class DungeonGenerator {
    Root& root_;
public:
    Root& root() const {
        return root_;
    }
    [[nodiscard]] static std::expected<DungeonGenerator, StarException>
    create(Root& root, String const& dungeonName, std::uint64_t seed, float threatLevel,
           std::optional<DungeonId> dungeonId);

    [[nodiscard]] std::expected<std::optional<DungeonBuildResult>, StarException>
    generate(DungeonGeneratorWorldFacade& facade, Vec2I position, bool markSurfaceAndTerrain,
             bool forcePlacement);

    [[nodiscard]] std::expected<DungeonBuildResult, StarException>
    build_dungeon(dungeon::Part const& anchor, Vec2I basePos,
                  dungeon::DungeonGeneratorWriter& writer, bool forcePlacement,
                  std::optional<dungeon::PlacementScope> const& scope = {});
    // The anchor borrows from this generator's definition.
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<dungeon::Part const>>,
                                StarException>
    pick_anchor();

    [[nodiscard]] std::expected<std::reference_wrapper<DungeonDefinition const>, StarException>
    definition() const;
    std::span<dungeon::Part::SiteCheck const> common_site_checks() const;
private:
    DungeonGenerator(Root& root, ContentSnapshot content, std::shared_ptr<DungeonPlan> plan,
                     std::uint64_t seed, float threatLevel, std::optional<DungeonId> dungeonId);
    ContentSnapshot content_;
    std::shared_ptr<DungeonPlan> plan_;
    std::shared_ptr<DungeonDefinition const> def_;

    RandomSource rand_;
    float threatLevel_;
    std::optional<DungeonId> dungeonId_;
};

}  // namespace Star

export module star.dungeon_generator;

export namespace Star {
using ::Star::DungeonBuildResult;
using ::Star::DungeonDefinition;
using ::Star::DungeonDefinitions;
using ::Star::DungeonException;
using ::Star::DungeonExceptionTag;
using ::Star::DungeonGenerator;
using ::Star::DungeonGeneratorWorldFacade;
}  // namespace Star

export namespace Star::dungeon {
using ::Star::dungeon::AllowOverdrawingRule;
using ::Star::dungeon::BackBrush;
using ::Star::dungeon::BiomeItemsBrush;
using ::Star::dungeon::BiomeTreeBrush;
using ::Star::dungeon::Brush;
using ::Star::dungeon::ClearBrush;
using ::Star::dungeon::Connector;
using ::Star::dungeon::ConnectorCandidates;
using ::Star::dungeon::Direction;
using ::Star::dungeon::DoNotCombineWithRule;
using ::Star::dungeon::DoNotConnectToPartRule;
using ::Star::dungeon::DUNGEON_DIRECTION_NAMES;
using ::Star::dungeon::DungeonGeneratorWriter;
using ::Star::dungeon::DungeonIdBrush;
using ::Star::dungeon::FrontBrush;
using ::Star::dungeon::IgnorePartMaximumRule;
using ::Star::dungeon::InvalidBrush;
using ::Star::dungeon::ItemBrush;
using ::Star::dungeon::LiquidBrush;
using ::Star::dungeon::MaxSpawnCountRule;
using ::Star::dungeon::NpcBrush;
using ::Star::dungeon::ObjectBrush;
using ::Star::dungeon::Part;
using ::Star::dungeon::PartReader;
using ::Star::dungeon::Phase;
using ::Star::dungeon::phase_bit;
using ::Star::dungeon::PlacementRequirement;
using ::Star::dungeon::PlacementScope;
using ::Star::dungeon::PlayerStartBrush;
using ::Star::dungeon::PrepareFootprint;
using ::Star::dungeon::pressurize_liquids;
using ::Star::dungeon::RandomBrush;
using ::Star::dungeon::Rule;
using ::Star::dungeon::StagehandBrush;
using ::Star::dungeon::SurfaceBackgroundBrush;
using ::Star::dungeon::SurfaceBrush;
using ::Star::dungeon::Tile;
using ::Star::dungeon::TileCallback;
using ::Star::dungeon::TileConnector;
using ::Star::dungeon::VehicleBrush;
using ::Star::dungeon::WireBrush;
using ::Star::dungeon::WorldGenMustContainAirRule;
using ::Star::dungeon::WorldGenMustContainLiquidRule;
using ::Star::dungeon::WorldGenMustContainSolidRule;
using ::Star::dungeon::WorldGenMustNotContainLiquidRule;
}  // namespace Star::dungeon
