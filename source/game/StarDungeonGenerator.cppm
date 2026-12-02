module;
import std;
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
  static constexpr std::string_view name() { return "DungeonException"; }
};
using DungeonException = StarError<DungeonExceptionTag, StarException>;

class DungeonDefinition;

class DungeonGeneratorWorldFacade {
public:
  virtual ~DungeonGeneratorWorldFacade() = default;

  // Hint that the given rectangular region is dungeon generated, and thus
  // would not receive the normal entity generation steps.
  [[nodiscard]] virtual std::expected<void, StarException> mark_region(RectI const& region) = 0;
  // Mark the region as needing terrain to properly integrate with the dungeon
  [[nodiscard]] virtual std::expected<void, StarException> mark_terrain(PolyF const& region) = 0;
  // Mark the region as needing space to properly integrate with the dungeon
  [[nodiscard]] virtual std::expected<void, StarException> mark_space(PolyF const& region) = 0;

  [[nodiscard]] virtual std::expected<void, StarException>
  set_foreground_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                          MaterialColorVariant color_variant) = 0;
  [[nodiscard]] virtual std::expected<void, StarException>
  set_background_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                          MaterialColorVariant color_variant) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> set_foreground_mod(Vec2I const& position, ModId mod,
                                                                              MaterialHue hueshift) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> set_background_mod(Vec2I const& position, ModId mod,
                                                                              MaterialHue hueshift) = 0;
  [[nodiscard]] virtual std::expected<void, StarException>
  place_object(Vec2I const& pos, String const& object_name, Star::Direction direction, Json const& parameters) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> place_vehicle(Vec2F const& pos, String const& vehicle_name,
                                                                         Json const& parameters) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> place_surface_biome_items(Vec2I const& pos) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> place_biome_tree(Vec2I const& pos) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> add_drop(Vec2F const& position,
                                                                    ItemDescriptor const& item) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> spawn_npc(Vec2F const& position, Json const& parameters) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> spawn_stagehand(Vec2F const& position,
                                                                           Json const& definition) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> set_liquid(Vec2I const& pos, LiquidStore const& liquid) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> connect_wire_group(List<Vec2I> const& wire_group) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> set_tile_protection(DungeonId dungeon_id,
                                                                               bool is_protected) = 0;
  [[nodiscard]] virtual std::expected<bool, StarException> check_solid(Vec2I const& position, TileLayer layer) = 0;
  [[nodiscard]] virtual std::expected<bool, StarException> check_open(Vec2I const& position, TileLayer layer) = 0;
  [[nodiscard]] virtual std::expected<bool, StarException> check_ocean_liquid(Vec2I const& position) = 0;
  [[nodiscard]] virtual std::expected<DungeonId, StarException> get_dungeon_id_at(Vec2I const& position) = 0;
  [[nodiscard]] virtual std::expected<void, StarException> set_dungeon_id_at(Vec2I const& position,
                                                                             DungeonId dungeon_id) = 0;
  [[nodiscard]] virtual std::expected<void, StarException>
  clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions, bool clear_anchored_objects) = 0;

  virtual WorldGeometry get_world_geometry() const = 0;

  [[nodiscard]] virtual std::expected<void, StarException> set_player_start(Vec2F const& start_position) = 0;
};

namespace Dungeon {
class Part;
struct Tile;

[[nodiscard]] std::expected<void, StarException> pressurize_liquids(Map<Vec2I, LiquidStore>& liquids);

class DungeonGeneratorWriter {
  Root& root_;

public:
  Root& root() const { return root_; }
  // The facade must outlive the writer.
  DungeonGeneratorWriter(Root& root, DungeonGeneratorWorldFacade& facade,
                         std::optional<int> terrain_marking_surface_level,
                         std::optional<int> terrain_surface_space_extends);

  Vec2I wrap_position(Vec2I const& pos) const;

  void set_mark_dungeon_id(std::optional<DungeonId> mark_dungeon_id = {});

  void request_liquid(Vec2I const& pos, LiquidStore const& liquid);
  void set_liquid(Vec2I const& pos, LiquidStore const& liquid);
  void set_foreground_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                               MaterialColorVariant color_variant);
  void set_background_material(Vec2I const& position, MaterialId material, MaterialHue hueshift,
                               MaterialColorVariant color_variant);
  void set_foreground_mod(Vec2I const& position, ModId mod, MaterialHue hueshift);
  void set_background_mod(Vec2I const& position, ModId mod, MaterialHue hueshift);
  bool needs_foreground_biome_mod(Vec2I const& position) const;
  bool needs_background_biome_mod(Vec2I const& position) const;
  void place_object(Vec2I const& position, String const& object_type, Direction direction, Json const& parameters);
  void place_vehicle(Vec2F const& pos, String const& vehicle_name, Json const& parameters);
  void place_surface_biome_items(Vec2I const& pos);
  void place_biome_tree(Vec2I const& pos);
  void add_drop(Vec2F const& position, ItemDescriptor const& item);
  void request_wire(Vec2I const& position, String const& wire_group, bool part_local);
  void spawn_npc(Vec2F const& pos, Json const& definition);
  void spawn_stagehand(Vec2F const& pos, Json const& definition);
  [[nodiscard]] std::expected<void, StarException> set_player_start(Vec2F const& start_position);
  [[nodiscard]] std::expected<bool, StarException> check_solid(Vec2I position, TileLayer layer);
  [[nodiscard]] std::expected<bool, StarException> check_open(Vec2I position, TileLayer layer);
  [[nodiscard]] std::expected<bool, StarException> check_liquid(Vec2I const& position);
  [[nodiscard]] std::expected<bool, StarException> other_dungeon_present(Vec2I position);
  void set_dungeon_id(Vec2I const& pos, DungeonId dungeon_id);
  void mark_position(Vec2F const& pos);
  void mark_position(Vec2I const& pos);
  void finish_part();

  [[nodiscard]] std::expected<void, StarException> clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions,
                                                                       bool clear_anchored_objects);

  [[nodiscard]] std::expected<void, StarException> flush_liquids();
  // A facade failure leaves any earlier world changes in place.
  // Transfer the written regions only after the facade has consumed them.
  [[nodiscard]] std::expected<List<RectI>, StarException> flush();

  // Discard staged state; this does not undo any facade calls.
  void reset();

private:
  struct Material {
    MaterialId material;
    MaterialHue hueshift;
    MaterialColorVariant color_variant;
  };

  struct Mod {
    ModId mod;
    MaterialHue hueshift;
  };

  struct ObjectSettings {
    ObjectSettings() : direction() {}
    ObjectSettings(String const& object_name, Direction direction, Json const& parameters)
        : object_name(object_name), direction(direction), parameters(parameters) {}

    String object_name;
    Direction direction;
    Json parameters;
  };

  DungeonGeneratorWorldFacade& facade_;
  std::optional<int> terrain_marking_surface_level_;
  std::optional<int> terrain_surface_space_extends_;

  Map<Vec2I, LiquidStore> pending_liquids_;

  Map<Vec2I, Material> foreground_material_;
  Map<Vec2I, Material> background_material_;
  Map<Vec2I, Mod> foreground_mod_;
  Map<Vec2I, Mod> background_mod_;

  Map<Vec2I, ObjectSettings> objects_;
  Map<Vec2F, std::pair<String, Json>> vehicles_;
  Set<Vec2I> biome_trees_;
  Set<Vec2I> biome_items_;
  Map<Vec2F, ItemDescriptor> drops_;
  Map<Vec2F, Json> npcs_;
  Map<Vec2F, Json> stagehands_;
  Map<Vec2I, DungeonId> dungeon_ids_;

  Map<Vec2I, LiquidStore> liquids_;

  StringMap<Set<Vec2I>> global_wires_;
  List<Set<Vec2I>> local_wires_;
  StringMap<Set<Vec2I>> open_local_wires_;

  std::optional<DungeonId> mark_dungeon_id_;
  RectI current_bounds_;
  List<RectI> bounding_boxes_;
};

class Rule {
public:
  virtual void query_type(TypeQuery& query) const noexcept { query_type_of<Rule>(*this, query); }
  virtual std::string_view dynamic_type_name() const noexcept { return Star::type_name<Rule>(); }

  [[nodiscard]] static std::expected<std::optional<std::shared_ptr<Rule const>>, StarException> parse(Root& root,
                                                                                                      Json const& rule);
  [[nodiscard]] static std::expected<List<std::shared_ptr<Rule const>>, StarException> read_rules(Root& root,
                                                                                                  Json const& rules);

  virtual ~Rule() = default;

  [[nodiscard]] virtual std::expected<bool, StarException> check_tile_can_place(Vec2I position,
                                                                                DungeonGeneratorWriter& writer) const;

  virtual bool overdrawable() const;
  virtual bool ignore_part_maximum() const;
  virtual bool allow_spawn_count(int current_count) const;

  virtual bool does_not_connect_to_part(String const& name) const;
  virtual bool check_part_combinations_allowed(StringMap<int> const& placement_counter) const;

  virtual bool requires_open() const;
  virtual bool requires_solid() const;
  virtual bool requires_liquid() const;

protected:
  Rule() = default;
};

class WorldGenMustContainAirRule : public Rule {
public:
  void query_type(TypeQuery& query) const noexcept override {
    query_type_of<WorldGenMustContainAirRule, Rule>(*this, query);
  }
  std::string_view dynamic_type_name() const noexcept override { return Star::type_name<WorldGenMustContainAirRule>(); }

  WorldGenMustContainAirRule(TileLayer layer) : layer(layer) {}

  [[nodiscard]] std::expected<bool, StarException> check_tile_can_place(Vec2I position,
                                                                        DungeonGeneratorWriter& writer) const override;

  bool requires_open() const override { return true; }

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

  [[nodiscard]] std::expected<bool, StarException> check_tile_can_place(Vec2I position,
                                                                        DungeonGeneratorWriter& writer) const override;

  bool requires_solid() const override { return true; }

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

  [[nodiscard]] std::expected<bool, StarException> check_tile_can_place(Vec2I position,
                                                                        DungeonGeneratorWriter& writer) const override;

  bool requires_liquid() const override { return true; }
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

  [[nodiscard]] std::expected<bool, StarException> check_tile_can_place(Vec2I position,
                                                                        DungeonGeneratorWriter& writer) const override;
};

class AllowOverdrawingRule : public Rule {
public:
  void query_type(TypeQuery& query) const noexcept override { query_type_of<AllowOverdrawingRule, Rule>(*this, query); }
  std::string_view dynamic_type_name() const noexcept override { return Star::type_name<AllowOverdrawingRule>(); }

  AllowOverdrawingRule() = default;

  bool overdrawable() const override { return true; }
};

class IgnorePartMaximumRule : public Rule {
public:
  void query_type(TypeQuery& query) const noexcept override {
    query_type_of<IgnorePartMaximumRule, Rule>(*this, query);
  }
  std::string_view dynamic_type_name() const noexcept override { return Star::type_name<IgnorePartMaximumRule>(); }

  IgnorePartMaximumRule() = default;

  bool ignore_part_maximum() const override { return true; }
};

class MaxSpawnCountRule : public Rule {
public:
  void query_type(TypeQuery& query) const noexcept override { query_type_of<MaxSpawnCountRule, Rule>(*this, query); }
  std::string_view dynamic_type_name() const noexcept override { return Star::type_name<MaxSpawnCountRule>(); }

  [[nodiscard]] static std::expected<std::shared_ptr<MaxSpawnCountRule>, StarException> create(Json const& rule);

  bool allow_spawn_count(int current_count) const override { return current_count < max_count_; }

private:
  MaxSpawnCountRule() = default;
  int max_count_;
};

class DoNotConnectToPartRule : public Rule {
public:
  void query_type(TypeQuery& query) const noexcept override {
    query_type_of<DoNotConnectToPartRule, Rule>(*this, query);
  }
  std::string_view dynamic_type_name() const noexcept override { return Star::type_name<DoNotConnectToPartRule>(); }

  [[nodiscard]] static std::expected<std::shared_ptr<DoNotConnectToPartRule>, StarException> create(Json const& rule);

  bool does_not_connect_to_part(String const& name) const override { return part_names_.contains(name); }

private:
  DoNotConnectToPartRule() = default;
  StringSet part_names_;
};

class DoNotCombineWithRule : public Rule {
public:
  void query_type(TypeQuery& query) const noexcept override { query_type_of<DoNotCombineWithRule, Rule>(*this, query); }
  std::string_view dynamic_type_name() const noexcept override { return Star::type_name<DoNotCombineWithRule>(); }

  [[nodiscard]] static std::expected<std::shared_ptr<DoNotCombineWithRule>, StarException> create(Json const& rule);

  bool check_part_combinations_allowed(StringMap<int> const& placement_counter) const override {
    for (auto const& part : parts_) {
      if (auto entry = placement_counter.find(part); entry != placement_counter.end() && entry->second > 0)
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

class Brush {
public:
  [[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException> parse(Root& root, Json const& brush);
  [[nodiscard]] static std::expected<List<std::shared_ptr<Brush const>>, StarException>
  read_brushes(Root& root, Json const& brushes);

  virtual ~Brush() = default;

  [[nodiscard]] virtual std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                                 DungeonGeneratorWriter& writer) const = 0;

protected:
  Brush() = default;
};

class RandomBrush : public Brush {
public:
  [[nodiscard]] static std::expected<std::shared_ptr<RandomBrush>, StarException> create(Root& root, Json const& brush);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  RandomBrush() = default;
  List<std::shared_ptr<Brush const>> brushes_;
  std::int64_t seed_;
};

class ClearBrush : public Brush {
public:
  ClearBrush() = default;

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;
};

class FrontBrush : public Brush {
public:
  FrontBrush(String material, std::optional<String> mod, MaterialHue material_hue, MaterialHue mod_hue,
             MaterialColorVariant color_variant);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  String material_;
  MaterialHue material_hue_;
  MaterialColorVariant color_variant_;
  std::optional<String> mod_;
  MaterialHue mod_hue_;
};

class BackBrush : public Brush {
public:
  BackBrush(String material, std::optional<String> mod, MaterialHue material_hue, MaterialHue mod_hue,
            MaterialColorVariant color_variant);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  String material_;
  MaterialHue material_hue_;
  MaterialColorVariant color_variant_;
  std::optional<String> mod_;
  MaterialHue mod_hue_;
};

class ObjectBrush : public Brush {
public:
  ObjectBrush(String const& object, Star::Direction direction, Json const& parameters);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  String object_;
  Star::Direction direction_;
  Json parameters_;
};

class VehicleBrush : public Brush {
public:
  VehicleBrush(String const& vehicle, Json const& parameters);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  String vehicle_;
  Json parameters_;
};

class BiomeItemsBrush : public Brush {
public:
  BiomeItemsBrush() = default;

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;
};

class BiomeTreeBrush : public Brush {
public:
  BiomeTreeBrush() = default;

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;
};

class ItemBrush : public Brush {
public:
  ItemBrush(ItemDescriptor const& item);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  ItemDescriptor item_;
};

class NpcBrush : public Brush {
public:
  [[nodiscard]] static std::expected<std::shared_ptr<NpcBrush>, StarException> create(Root& root, Json const& brush);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  NpcBrush() = default;
  Json npc_;
};

class StagehandBrush : public Brush {
public:
  StagehandBrush(Json const& definition);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  Json definition_;
};

class DungeonIdBrush : public Brush {
public:
  DungeonIdBrush(DungeonId dungeon_id);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  DungeonId dungeon_id_;
};

class SurfaceBrush : public Brush {
public:
  SurfaceBrush(MaterialId material, std::optional<String> mod);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  MaterialId material_;
  std::optional<String> mod_;
};

class SurfaceBackgroundBrush : public Brush {
public:
  SurfaceBackgroundBrush(MaterialId material, std::optional<String> mod);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  MaterialId material_;
  std::optional<String> mod_;
};

class LiquidBrush : public Brush {
public:
  LiquidBrush(String const& liquid_name, float quantity, bool source);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  String liquid_;
  float quantity_;
  bool source_;
};

class WireBrush : public Brush {
public:
  WireBrush(String wire_group, bool part_local) : wire_group_(std::move(wire_group)), part_local_(part_local) {}

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  String wire_group_;
  bool part_local_;
};

class PlayerStartBrush : public Brush {
public:
  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;
};

// InvalidBrush reports an error when it is painted. This brush is used on
// tiles
// that represent objects that have been removed from the game.
class InvalidBrush : public Brush {
public:
  InvalidBrush(std::optional<String> name_hint);

  [[nodiscard]] std::expected<void, StarException> paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const override;

private:
  std::optional<String> name_hint_;
};

enum class Direction : std::uint8_t { Left = 0, Right = 1, Up = 2, Down = 3, Unknown = 4, Any = 5 };
inline constexpr auto dungeon_direction_names =
  sorted_enum_names(std::to_array<std::pair<Direction, std::string_view>>({{Direction::Left, "left"},
                                                                           {Direction::Right, "right"},
                                                                           {Direction::Up, "up"},
                                                                           {Direction::Down, "down"},
                                                                           {Direction::Unknown, "unknown"},
                                                                           {Direction::Any, "any"}}));

class Connector {
public:
  Connector(Part const& part, String value, bool forward_only, Direction direction, Vec2I offset);

  [[nodiscard]] std::expected<bool, StarException> accepts_direction_from(Connector const& connector) const;

  String const& value() const;
  Vec2I position_adjustment() const;
  Part const& part() const;
  Vec2I offset() const;

private:
  String value_;
  bool forward_only_;
  Direction direction_;
  Vec2I offset_;
  std::reference_wrapper<Part const> part_;
};

using ConnectorCandidates = List<std::reference_wrapper<Connector const>>;

// Callback errors propagate through readers, scans and placement. A successful
// true still means the original early exit, not a generation failure.
using TileCallback = std::function<std::expected<bool, StarException>(Vec2I, Tile const&)>;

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
  [[nodiscard]] virtual std::expected<void, StarException> for_each_tile(TileCallback const& callback) const = 0;

  // Calls the callback with only the tiles at the given position.
  [[nodiscard]] virtual std::expected<void, StarException> for_each_tile_at(Vec2I pos,
                                                                            TileCallback const& callback) const = 0;

protected:
  PartReader() = default;
};

class Part {
  Root& root_;

public:
  Root& root() const { return root_; }
  [[nodiscard]] static std::expected<std::shared_ptr<Part>, StarException>
  create(Root& root, DungeonDefinition const& dungeon, Json const& part, std::unique_ptr<PartReader> reader);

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
  bool allows_placement(int current_placement_count) const;
  List<std::shared_ptr<Connector const>> const& connections() const;
  bool does_not_connect_to(Part const& part) const;
  bool check_part_combinations_allowed(StringMap<int> const& placement_counts) const;
  std::span<Vec2I const> occupied_offsets() const { return occupied_offsets_; }
  std::span<Vec2I const> modified_offsets() const { return modified_offsets_; }
  // Also validates actual paint and occupied offsets outside the nominal rectangle.
  [[nodiscard]] std::expected<RectI, StarException> placement_bounds(Vec2I origin) const;
  [[nodiscard]] std::expected<bool, StarException> collides_with_places(Vec2I pos, Set<Vec2I> const& places) const;

  [[nodiscard]] std::expected<bool, StarException> can_place(Vec2I pos, DungeonGeneratorWriter& writer) const;

  [[nodiscard]] std::expected<void, StarException> place(Vec2I pos, Set<Vec2I> const& places,
                                                         DungeonGeneratorWriter& writer) const;

  [[nodiscard]] std::expected<void, StarException> for_each_tile(TileCallback const& callback) const;

private:
  explicit Part(Root& root) : root_(root) {}
  template <bool check_position>
  [[nodiscard]] std::expected<void, StarException> place_phase(Vec2I pos, Phase phase, Set<Vec2I> const& places,
                                                               DungeonGeneratorWriter& writer) const;

  [[nodiscard]] std::expected<bool, StarException> tile_uses_places(Vec2I pos) const;
  Direction pick_by_edge(Vec2I position) const;
  [[nodiscard]] std::expected<Direction, StarException> pick_by_neighbours(Vec2I pos) const;
  [[nodiscard]] std::expected<void, StarException> scan_connectors();
  [[nodiscard]] std::expected<void, StarException> scan_anchor();

  struct PaintEvent {
    std::reference_wrapper<Tile const> tile;
    bool uses_places;
  };

  std::unique_ptr<PartReader const> reader_;

  String name_;
  List<std::shared_ptr<Rule const>> rules_;

  List<std::shared_ptr<Connector const>> connections_;
  List<Vec2I> occupied_offsets_;
  List<Vec2I> modified_offsets_;
  // Same order and indices as modified_offsets_. reader_ owns the tiles.
  List<PaintEvent> paint_events_;
  RectI tile_origins_;
  RectI paint_origins_;
  Vec2I placement_air_;
  Vec2I placement_ground_;
  Vec2I anchor_point_;
  bool override_allow_always_;
  std::optional<float> minimum_threat_level_;
  std::optional<float> maximum_threat_level_;
  bool clear_anchored_objects_;
  Vec2U size_;
  float chance_;
  bool mark_dungeon_id_;
};

struct TileConnector {
  String value;
  bool forward_only;
  Direction direction = Direction::Unknown;
};

struct Tile {
  [[nodiscard]] std::expected<bool, StarException> can_place(Vec2I position, DungeonGeneratorWriter& writer) const;
  [[nodiscard]] std::expected<void, StarException> place(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const;
  bool uses_places() const;
  bool modifies_places() const;
  bool requires_open() const;
  bool requires_solid() const;
  bool requires_liquid() const;

  List<std::shared_ptr<Brush const>> brushes;
  List<std::shared_ptr<Rule const>> rules;
  std::optional<TileConnector> connector;
};
}// namespace Dungeon

class DungeonDefinition {
  Root& root_;

public:
  // Resource parsing completes before publishing the owned definition or parts.
  Root& root() const { return root_; }
  [[nodiscard]] static std::expected<std::shared_ptr<DungeonDefinition>, StarException>
  create(Root& root, JsonObject const& definition, String const& directory);

  JsonObject metadata() const;
  String directory() const;
  String name() const;
  String display_name() const;
  bool is_protected() const;
  std::optional<float> gravity() const;
  std::optional<bool> breathable() const;
  StringMap<std::shared_ptr<Dungeon::Part const>> const& parts() const;
  // Refill the caller's scratch buffer in draw order; entries borrow from this definition.
  [[nodiscard]] std::expected<void, StarException> find_connectable_parts(Dungeon::Connector const& connector,
                                                                          Dungeon::ConnectorCandidates& result) const;

  List<String> const& anchors() const;
  std::optional<Json> const& opt_tileset() const;
  int max_parts() const;
  int max_radius() const;
  int extend_surface_free_space() const;

private:
  explicit DungeonDefinition(Root& root) : root_(root) {}
  JsonObject metadata_;
  String directory_;
  String name_;
  String display_name_;
  String species_;
  bool is_protected_;
  List<std::shared_ptr<Dungeon::Rule const>> rules_;
  StringMap<std::shared_ptr<Dungeon::Part const>> parts_;
  StringMap<Dungeon::ConnectorCandidates> connectors_by_value_;
  List<String> anchors_;
  std::optional<Json> tileset_;

  int max_radius_;
  int max_parts_;
  int extend_surface_free_space_;

  std::optional<float> gravity_;
  std::optional<bool> breathable_;
};

class DungeonDefinitions {
  Root& root_;

public:
  Root& root() const { return root_; }
  [[nodiscard]] static std::expected<std::shared_ptr<DungeonDefinitions>, StarException> create(Root& root);

  [[nodiscard]] std::expected<std::shared_ptr<DungeonDefinition const>, StarException> get(String const& name) const;
  [[nodiscard]] std::expected<JsonObject, StarException> get_metadata(String const& name) const;

private:
  explicit DungeonDefinitions(Root& root);
  [[nodiscard]] std::expected<std::shared_ptr<DungeonDefinition>, StarException>
  read_definition(String const& path) const;

  StringMap<String> paths_;
  mutable std::mutex cache_mutex_;
  mutable HashLruCache<String, std::shared_ptr<DungeonDefinition>> definition_cache_;
};

struct DungeonBuildResult {
  List<RectI> bounds;
  Set<Vec2I> modified_tiles;
};

class DungeonGenerator {
  Root& root_;

public:
  Root& root() const { return root_; }
  [[nodiscard]] static std::expected<DungeonGenerator, StarException> create(Root& root, String const& dungeon_name,
                                                                             std::uint64_t seed, float threat_level,
                                                                             std::optional<DungeonId> dungeon_id);

  [[nodiscard]] std::expected<std::optional<DungeonBuildResult>, StarException>
  generate(DungeonGeneratorWorldFacade& facade, Vec2I position, bool mark_surface_and_terrain, bool force_placement);

  [[nodiscard]] std::expected<DungeonBuildResult, StarException> build_dungeon(Dungeon::Part const& anchor,
                                                                               Vec2I base_pos,
                                                                               Dungeon::DungeonGeneratorWriter& writer,
                                                                               bool force_placement);
  // The anchor borrows from this generator's definition.
  [[nodiscard]] std::expected<std::optional<std::reference_wrapper<Dungeon::Part const>>, StarException> pick_anchor();

  DungeonDefinition const& definition() const;

private:
  DungeonGenerator(Root& root, std::shared_ptr<DungeonDefinition const> definition, std::uint64_t seed,
                   float threat_level, std::optional<DungeonId> dungeon_id);
  std::shared_ptr<DungeonDefinition const> def_;

  RandomSource rand_;
  float threat_level_;
  std::optional<DungeonId> dungeon_id_;
};

}// namespace Star

export module star.dungeon_generator;

export namespace Star {
using ::Star::DungeonBuildResult;
using ::Star::DungeonDefinition;
using ::Star::DungeonDefinitions;
using ::Star::DungeonException;
using ::Star::DungeonExceptionTag;
using ::Star::DungeonGenerator;
using ::Star::DungeonGeneratorWorldFacade;
}// namespace Star

export namespace Star::Dungeon {
using ::Star::Dungeon::AllowOverdrawingRule;
using ::Star::Dungeon::BackBrush;
using ::Star::Dungeon::BiomeItemsBrush;
using ::Star::Dungeon::BiomeTreeBrush;
using ::Star::Dungeon::Brush;
using ::Star::Dungeon::ClearBrush;
using ::Star::Dungeon::Connector;
using ::Star::Dungeon::ConnectorCandidates;
using ::Star::Dungeon::Direction;
using ::Star::Dungeon::DoNotCombineWithRule;
using ::Star::Dungeon::DoNotConnectToPartRule;
using ::Star::Dungeon::dungeon_direction_names;
using ::Star::Dungeon::DungeonGeneratorWriter;
using ::Star::Dungeon::DungeonIdBrush;
using ::Star::Dungeon::FrontBrush;
using ::Star::Dungeon::IgnorePartMaximumRule;
using ::Star::Dungeon::InvalidBrush;
using ::Star::Dungeon::ItemBrush;
using ::Star::Dungeon::LiquidBrush;
using ::Star::Dungeon::MaxSpawnCountRule;
using ::Star::Dungeon::NpcBrush;
using ::Star::Dungeon::ObjectBrush;
using ::Star::Dungeon::Part;
using ::Star::Dungeon::PartReader;
using ::Star::Dungeon::Phase;
using ::Star::Dungeon::PlayerStartBrush;
using ::Star::Dungeon::pressurize_liquids;
using ::Star::Dungeon::RandomBrush;
using ::Star::Dungeon::Rule;
using ::Star::Dungeon::StagehandBrush;
using ::Star::Dungeon::SurfaceBackgroundBrush;
using ::Star::Dungeon::SurfaceBrush;
using ::Star::Dungeon::Tile;
using ::Star::Dungeon::TileCallback;
using ::Star::Dungeon::TileConnector;
using ::Star::Dungeon::VehicleBrush;
using ::Star::Dungeon::WireBrush;
using ::Star::Dungeon::WorldGenMustContainAirRule;
using ::Star::Dungeon::WorldGenMustContainLiquidRule;
using ::Star::Dungeon::WorldGenMustContainSolidRule;
using ::Star::Dungeon::WorldGenMustNotContainLiquidRule;
}// namespace Star::Dungeon
