import std;
import star.json_extra;
import star.json;
import star.poly;
import star.list;
import star.bi_map;
import star.casting;
import star.vector;
import star.game_types;
import star.liquid_types;
import star.material_types;
import star.set;
import star.ordered_map;
import star.lru_cache;
import star.random;
import star.logging;
import star.rect;
import star.asset_path;
import star.string;
import star.map;
import star.format;

import star.collision_block;
import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;
import star.assets;
import star.root;
import star.liquids_database;
import star.dungeon_image_part;
import star.dungeon_tmx_part;
import star.material_database;
import star.static_random;
import star.math_common;
import star.algorithm;
namespace Star {

std::size_t const definitions_cache_size = 20;

namespace Dungeon {

[[nodiscard]] std::expected<Direction, StarException> flip_direction(Direction direction) {
    if (direction == Direction::Left)
        return Direction::Right;
    if (direction == Direction::Right)
        return Direction::Left;
    if (direction == Direction::Up)
        return Direction::Down;
    if (direction == Direction::Down)
        return Direction::Up;
    if (direction == Direction::Any)
        return Direction::Any;
    return std::unexpected(DungeonException("Invalid direction"));
}

[[nodiscard]] std::expected<std::reference_wrapper<Connector const>, StarException>
choose_option(ConnectorCandidates& options, RandomSource& rnd) {
    float distribution = 0;
    for (std::size_t i = 0; i < options.size(); i++)
        distribution += options[i].get().part().chance();
    float pick = rnd.uniform_float() * distribution;
    for (std::size_t i = 0; i < options.size(); i++) {
        pick -= options[i].get().part().chance();
        if (pick <= 0)
            return options.take_at(i);
    }
    // Preserve the final-option float rounding fallback.
    return options.take_at(options.size() - 1);
}

std::expected<std::shared_ptr<MaxSpawnCountRule>, StarException>
MaxSpawnCountRule::create(Json const& rule) {
    auto settings = rule.get(1);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto count = settings->get_int(0);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto result = std::shared_ptr<MaxSpawnCountRule>(new MaxSpawnCountRule);
    result->max_count_ = *count;
    return result;
}

std::expected<std::shared_ptr<DoNotConnectToPartRule>, StarException>
DoNotConnectToPartRule::create(Json const& rule) {
    auto entries = rule.get_array(1);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    auto result = std::shared_ptr<DoNotConnectToPartRule>(new DoNotConnectToPartRule);
    for (auto const& entry : *entries) {
        auto name = entry.to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        result->part_names_.add(std::move(*name));
    }
    return result;
}

std::expected<std::shared_ptr<DoNotCombineWithRule>, StarException>
DoNotCombineWithRule::create(Json const& rule) {
    auto entries = rule.get_array(1);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    auto result = std::shared_ptr<DoNotCombineWithRule>(new DoNotCombineWithRule);
    for (auto const& entry : *entries) {
        auto name = entry.to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        result->parts_.add(std::move(*name));
    }
    return result;
}

std::expected<List<std::shared_ptr<Rule const>>, StarException>
Rule::read_rules(Root& root, Json const& rules) {
    List<std::shared_ptr<Rule const>> result;
    auto entries = rules.iterate_array();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        auto rule = Rule::parse(root, entry);
        if (!rule)
            return std::unexpected(std::move(rule.error()));
        if (*rule)
            result.push_back(**rule);
    }
    return result;
}

std::expected<List<std::shared_ptr<Brush const>>, StarException>
Brush::read_brushes(Root& root, Json const& brushes) {
    List<std::shared_ptr<Brush const>> result;
    auto entries = brushes.iterate_array();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        auto brush = Brush::parse(root, entry);
        if (!brush)
            return std::unexpected(std::move(brush.error()));
        result.push_back(std::move(*brush));
    }
    return result;
}

std::expected<std::optional<std::shared_ptr<Rule const>>, StarException>
Rule::parse(Root& root, Json const& rule) {
    auto key = rule.get_string(0);
    if (!key)
        return std::unexpected(std::move(key.error()));
    if (*key == "worldGenMustContainLiquid")
        return std::make_shared<const WorldGenMustContainLiquidRule>();
    if (*key == "worldGenMustNotContainLiquid")
        return std::make_shared<const WorldGenMustNotContainLiquidRule>();
    if (*key == "worldGenMustContainSolidForeground")
        return std::make_shared<const WorldGenMustContainSolidRule>(TileLayer::Foreground);
    if (*key == "worldGenMustContainAirForeground")
        return std::make_shared<const WorldGenMustContainAirRule>(TileLayer::Foreground);
    if (*key == "worldGenMustContainSolidBackground")
        return std::make_shared<const WorldGenMustContainSolidRule>(TileLayer::Background);
    if (*key == "worldGenMustContainAirBackground")
        return std::make_shared<const WorldGenMustContainAirRule>(TileLayer::Background);
    if (*key == "allowOverdrawing")
        return std::make_shared<const AllowOverdrawingRule>();
    if (*key == "ignorePartMaximumRule")
        return std::make_shared<const IgnorePartMaximumRule>();
    if (*key == "maxSpawnCount") {
        auto result = MaxSpawnCountRule::create(rule);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return std::optional<std::shared_ptr<Rule const>>(std::move(*result));
    }
    if (*key == "doNotConnectToPart") {
        auto result = DoNotConnectToPartRule::create(rule);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return std::optional<std::shared_ptr<Rule const>>(std::move(*result));
    }
    if (*key == "doNotCombineWith") {
        auto result = DoNotCombineWithRule::create(rule);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return std::optional<std::shared_ptr<Rule const>>(std::move(*result));
    }
    auto logged = root.logger().error("Unknown dungeon rule: {}", *key);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return std::optional<std::shared_ptr<Rule const>>();
}

std::expected<bool, StarException> Rule::check_tile_can_place(Vec2I,
                                                              DungeonGeneratorWriter&) const {
    return true;
}

bool Rule::overdrawable() const {
    return false;
}

bool Rule::ignore_part_maximum() const {
    return false;
}

bool Rule::allow_spawn_count(int) const {
    return true;
}

bool Rule::does_not_connect_to_part(String const&) const {
    return false;
}

bool Rule::check_part_combinations_allowed(StringMap<int> const&) const {
    return true;
}

bool Rule::requires_open() const {
    return false;
}

bool Rule::requires_solid() const {
    return false;
}

bool Rule::requires_liquid() const {
    return false;
}

template <typename MaterialBrush>
[[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException>
parse_material_brush(Json const& brush) {
    auto material = brush.get_string(1);
    if (!material)
        return std::unexpected(std::move(material.error()));
    std::optional<String> mod;
    auto size = brush.size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (*size > 2) {
        auto name = brush.get_string(2);
        if (!name)
            return std::unexpected(std::move(name.error()));
        mod = std::move(*name);
    }
    return std::make_shared<const MaterialBrush>(std::move(*material), std::move(mod), 0, 0,
                                                 default_material_color_variant);
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
parse_object_brush(Json const& brush) {
    auto object = brush.get_string(1);
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto size = brush.size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    JsonObject settings;
    if (*size > 2) {
        auto s = brush.get_object(2);
        if (!s)
            return std::unexpected(std::move(s.error()));
        settings = std::move(*s);
    }
    Star::Direction direction = Star::Direction::Left;
    if (auto d = settings.maybe("direction")) {
        auto name = d->to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parsed = enum_value<direction_names>(*name);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        direction = *parsed;
    }
    Json parameters = settings.value("parameters");
    return std::make_shared<const ObjectBrush>(*object, direction, parameters);
}

template <typename BiomeBrush>
[[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException>
parse_surface_brush(Json const& brush) {
    auto settings = brush.get(1, JsonObject{});
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto variant = settings->opt_double("variant");
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto configured_variant = variant->value_or(0);
    if (!is_finite(configured_variant) || configured_variant < 0 || configured_variant > 5 ||
        std::trunc(configured_variant) != configured_variant)
        return std::unexpected(
            DungeonException::format("Biome surface variant must be an integer in 0..5, got {}",
                                     configured_variant));
    auto material = biome_material_for_variant(static_cast<std::int64_t>(configured_variant));
    if (!material)
        return std::unexpected(std::move(material.error()));
    auto mod = settings->opt_string("mod");
    if (!mod)
        return std::unexpected(std::move(mod.error()));
    return std::make_shared<const BiomeBrush>(*material, std::move(*mod));
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
parse_wire_brush(Json const& brush) {
    auto settings = brush.get(1);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto group = settings->get_string("group");
    if (!group)
        return std::unexpected(std::move(group.error()));
    auto local = settings->get_bool("local", true);
    if (!local)
        return std::unexpected(std::move(local.error()));
    return std::make_shared<const WireBrush>(*group, *local);
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
parse_item_brush(Json const& brush) {
    auto name = brush.get_string(1);
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto item = ItemDescriptor::create(*name, 1, Json());
    if (!item)
        return std::unexpected(std::move(item.error()));
    return std::make_shared<const ItemBrush>(*item);
}

std::expected<std::shared_ptr<Brush const>, StarException> Brush::parse(Root& root,
                                                                        Json const& brush) {
    auto key = brush.get_string(0);
    if (!key)
        return std::unexpected(std::move(key.error()));
    if (*key == "clear")
        return std::make_shared<ClearBrush>();
    if (*key == "front")
        return parse_material_brush<FrontBrush>(brush);
    if (*key == "back")
        return parse_material_brush<BackBrush>(brush);
    if (*key == "object")
        return parse_object_brush(brush);
    if (*key == "biomeitems")
        return std::make_shared<BiomeItemsBrush>();
    if (*key == "biometree")
        return std::make_shared<BiomeTreeBrush>();
    if (*key == "item")
        return parse_item_brush(brush);
    if (*key == "npc") {
        auto definition = brush.get(1);
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        auto result = NpcBrush::create(root, *definition);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return std::shared_ptr<Brush const>(std::move(*result));
    }
    if (*key == "stagehand") {
        auto definition = brush.get(1);
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        return std::make_shared<StagehandBrush>(*definition);
    }
    if (*key == "random") {
        auto result = RandomBrush::create(root, brush);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return std::shared_ptr<Brush const>(std::move(*result));
    }
    if (*key == "surface")
        return parse_surface_brush<SurfaceBrush>(brush);
    if (*key == "surfacebackground")
        return parse_surface_brush<SurfaceBackgroundBrush>(brush);
    if (*key == "liquid") {
        auto name = brush.get_string(1);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto source = brush.get_bool(2, false);
        if (!source)
            return std::unexpected(std::move(source.error()));
        return std::make_shared<LiquidBrush>(*name, 1.0f, *source);
    }
    if (*key == "wire")
        return parse_wire_brush(brush);
    if (*key == "playerstart")
        return std::make_shared<PlayerStartBrush>();
    return std::unexpected(DungeonException::format("Unknown dungeon brush: {}", *key));
}

std::expected<std::shared_ptr<RandomBrush>, StarException> RandomBrush::create(Root& root,
                                                                               Json const& brush) {
    auto options = brush.get_array(1);
    if (!options)
        return std::unexpected(std::move(options.error()));
    auto result = std::shared_ptr<RandomBrush>(new RandomBrush);
    for (auto const& option : *options) {
        auto parsed = Brush::parse(root, option);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result->brushes_.push_back(std::move(*parsed));
    }
    result->seed_ = root.random().next_i64();
    return result;
}

std::expected<void, StarException> RandomBrush::paint(Vec2I position, Phase phase,
                                                      DungeonGeneratorWriter& writer) const {
    if (brushes_.empty())
        return std::unexpected(DungeonException("Random brush has no options"));
    std::size_t rnd = static_cast<std::size_t>(static_random_i32(seed_, position[0], position[1]));
    return brushes_[rnd % brushes_.size()]->paint(position, phase, writer);
}

std::expected<void, StarException> ClearBrush::paint(Vec2I position, Phase phase,
                                                     DungeonGeneratorWriter& writer) const {
    if (phase != Phase::ClearPhase)
        return {};

    // TODO: delete objects too?
    writer.set_liquid(position, {});
    writer.set_foreground_material(position, empty_material_id, 0, default_material_color_variant);
    writer.set_background_material(position, empty_material_id, 0, default_material_color_variant);
    writer.set_foreground_mod(position, no_mod_id, 0);
    writer.set_background_mod(position, no_mod_id, 0);
    return {};
}

FrontBrush::FrontBrush(String material, std::optional<String> mod, MaterialHue material_hue,
                       MaterialHue mod_hue, MaterialColorVariant color_variant)
    : material_(std::move(material)),
      material_hue_(material_hue),
      color_variant_(color_variant),
      mod_(std::move(mod)),
      mod_hue_(mod_hue) {}

std::expected<void, StarException> FrontBrush::paint(Vec2I position, Phase phase,
                                                     DungeonGeneratorWriter& writer) const {
    if (phase != Phase::WallPhase)
        return {};
    auto database = writer.root().material_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto material = (*database)->material_id(material_);
    if (!material)
        return std::unexpected(std::move(material.error()));
    ModId mod = no_mod_id;
    if (mod_) {
        auto id = (*database)->mod_id(*mod_);
        if (!id)
            return std::unexpected(std::move(id.error()));
        mod = *id;
    }
    auto collision = (*database)->material_collision_kind(*material);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    if (is_solid_colliding(*collision))
        writer.set_liquid(position, {});
    writer.set_foreground_material(position, *material, material_hue_, color_variant_);
    if (is_real_mod(mod))
        writer.set_foreground_mod(position, mod, mod_hue_);
    return {};
}

BackBrush::BackBrush(String material, std::optional<String> mod, MaterialHue material_hue,
                     MaterialHue mod_hue, MaterialColorVariant color_variant)
    : material_(std::move(material)),
      material_hue_(material_hue),
      color_variant_(color_variant),
      mod_(std::move(mod)),
      mod_hue_(mod_hue) {}

std::expected<void, StarException> BackBrush::paint(Vec2I position, Phase phase,
                                                    DungeonGeneratorWriter& writer) const {
    if (phase != Phase::WallPhase)
        return {};
    auto database = writer.root().material_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto material = (*database)->material_id(material_);
    if (!material)
        return std::unexpected(std::move(material.error()));
    ModId mod = no_mod_id;
    if (mod_) {
        auto id = (*database)->mod_id(*mod_);
        if (!id)
            return std::unexpected(std::move(id.error()));
        mod = *id;
    }
    writer.set_background_material(position, *material, material_hue_, color_variant_);
    if (is_real_mod(mod))
        writer.set_background_mod(position, mod, mod_hue_);
    return {};
}

ObjectBrush::ObjectBrush(String const& object, Star::Direction direction, Json const& parameters) {
    object_ = object;
    direction_ = direction;
    parameters_ = parameters;
}

std::expected<void, StarException> ObjectBrush::paint(Vec2I position, Phase phase,
                                                      DungeonGeneratorWriter& writer) const {
    if (phase != Phase::ObjectPhase)
        return {};
    writer.place_object(position, object_, direction_, parameters_);
    return {};
}

VehicleBrush::VehicleBrush(String const& vehicle, Json const& parameters) {
    vehicle_ = vehicle;
    parameters_ = parameters;
}

std::expected<void, StarException> VehicleBrush::paint(Vec2I position, Phase phase,
                                                       DungeonGeneratorWriter& writer) const {
    if (phase != Phase::ObjectPhase)
        return {};
    writer.place_vehicle(Vec2F(position), vehicle_, parameters_);
    return {};
}

std::expected<void, StarException> BiomeItemsBrush::paint(Vec2I position, Phase phase,
                                                          DungeonGeneratorWriter& writer) const {
    if (phase != Phase::BiomeItemsPhase)
        return {};
    writer.place_surface_biome_items(position);
    return {};
}

std::expected<void, StarException> BiomeTreeBrush::paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const {
    if (phase != Phase::BiomeTreesPhase)
        return {};
    writer.place_biome_tree(position);
    return {};
}

ItemBrush::ItemBrush(ItemDescriptor const& item) : item_(item) {}

std::expected<void, StarException> ItemBrush::paint(Vec2I position, Phase phase,
                                                    DungeonGeneratorWriter& writer) const {
    if (phase != Phase::ItemPhase)
        return {};
    writer.add_drop(Vec2F(position), item_);
    return {};
}

std::expected<std::shared_ptr<NpcBrush>, StarException> NpcBrush::create(Root& root,
                                                                         Json const& brush) {
    auto map = brush.to_object();
    if (!map)
        return std::unexpected(std::move(map.error()));
    if (map->value("seed") == Json("stable"))
        (*map)["seed"] = root.random().next_u64();
    auto result = std::shared_ptr<NpcBrush>(new NpcBrush);
    result->npc_ = std::move(*map);
    return result;
}

std::expected<void, StarException> NpcBrush::paint(Vec2I position, Phase phase,
                                                   DungeonGeneratorWriter& writer) const {
    if (phase != Phase::NpcPhase)
        return {};
    auto has_species = npc_.contains("species");
    if (!has_species)
        return std::unexpected(std::move(has_species.error()));
    if (*has_species) {
        // Preserve comma-separated unquoted species and the original draw.
        auto species = npc_.get_string("species");
        if (!species)
            return std::unexpected(std::move(species.error()));
        auto compact = species->replace(" ", "");
        if (!compact)
            return std::unexpected(std::move(compact.error()));
        auto options = compact->split(",");
        if (!options)
            return std::unexpected(std::move(options.error()));
        auto chosen = writer.root().random().sample_ref(*options);
        if (!chosen)
            return std::unexpected(std::move(chosen.error()));
        auto npc = npc_.set("species", chosen->get());
        if (!npc)
            return std::unexpected(std::move(npc.error()));
        writer.spawn_npc(Vec2F(position), *npc);
    } else {
        writer.spawn_npc(Vec2F(position), npc_);
    }
    return {};
}

StagehandBrush::StagehandBrush(Json const& definition) {
    definition_ = definition;
}

std::expected<void, StarException> StagehandBrush::paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const {
    if (phase != Phase::NpcPhase)
        return {};
    writer.spawn_stagehand(Vec2F(position), definition_);
    return {};
}

DungeonIdBrush::DungeonIdBrush(DungeonId dungeon_id) {
    dungeon_id_ = dungeon_id;
}

std::expected<void, StarException> DungeonIdBrush::paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const {
    if (phase != Phase::DungeonIdPhase)
        return {};
    writer.set_dungeon_id(position, dungeon_id_);
    return {};
}

SurfaceBrush::SurfaceBrush(MaterialId material, std::optional<String> mod)
    : material_(material),
      mod_(std::move(mod)) {}

std::expected<void, StarException> SurfaceBrush::paint(Vec2I position, Phase phase,
                                                       DungeonGeneratorWriter& writer) const {
    if (phase == Phase::WallPhase) {
        writer.set_foreground_material(position, material_, 0, default_material_color_variant);
        writer.set_background_material(position, material_, 0, default_material_color_variant);
    }
    if (phase == Phase::ModsPhase) {
        if (mod_) {
            auto database = writer.root().material_database();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto mod = (*database)->mod_id(*mod_);
            if (!mod)
                return std::unexpected(std::move(mod.error()));
            writer.set_foreground_mod(position, *mod, 0);
        } else if (writer.needs_foreground_biome_mod(position)) {
            writer.set_foreground_mod(position, biome_mod_id, 0);
        }
    }
    return {};
}

SurfaceBackgroundBrush::SurfaceBackgroundBrush(MaterialId material, std::optional<String> mod)
    : material_(material),
      mod_(std::move(mod)) {}

std::expected<void, StarException>
SurfaceBackgroundBrush::paint(Vec2I position, Phase phase, DungeonGeneratorWriter& writer) const {
    if (phase == Phase::WallPhase) {
        writer.set_background_material(position, material_, 0, default_material_color_variant);
    }
    if (phase == Phase::ModsPhase) {
        if (mod_) {
            auto database = writer.root().material_database();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto mod = (*database)->mod_id(*mod_);
            if (!mod)
                return std::unexpected(std::move(mod.error()));
            writer.set_background_mod(position, *mod, 0);
        } else if (writer.needs_background_biome_mod(position)) {
            writer.set_background_mod(position, biome_mod_id, 0);
        }
    }
    return {};
}

LiquidBrush::LiquidBrush(String const& liquid_name, float quantity, bool source)
    : liquid_(liquid_name),
      quantity_(quantity),
      source_(source) {}

std::expected<void, StarException> LiquidBrush::paint(Vec2I position, Phase phase,
                                                      DungeonGeneratorWriter& writer) const {
    auto database = writer.root().liquids_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto id = (*database)->liquid_id(liquid_);
    if (!id)
        return std::unexpected(std::move(id.error()));
    LiquidStore liquid(*id, quantity_, 1.0f, source_);
    if (phase == Phase::WallPhase)
        writer.request_liquid(position, liquid);
    return {};
}

std::expected<void, StarException> WireBrush::paint(Vec2I position, Phase phase,
                                                    DungeonGeneratorWriter& writer) const {
    if (phase != Phase::WirePhase)
        return {};
    writer.request_wire(position, wire_group_, part_local_);
    return {};
}

std::expected<void, StarException> PlayerStartBrush::paint(Vec2I position, Phase phase,
                                                           DungeonGeneratorWriter& writer) const {
    if (phase == Phase::NpcPhase)
        return writer.set_player_start(Vec2F(position));
    return {};
}

InvalidBrush::InvalidBrush(std::optional<String> name_hint) : name_hint_(std::move(name_hint)) {}

std::expected<void, StarException> InvalidBrush::paint(Vec2I, Phase,
                                                       DungeonGeneratorWriter& writer) const {
    if (name_hint_)
        return writer.root().logger().error("Invalid tile '{}'", *name_hint_);
    return writer.root().logger().error("Invalid tile");
}

std::expected<bool, StarException> Tile::can_place(Vec2I position,
                                                   DungeonGeneratorWriter& writer) const {
    auto other = writer.other_dungeon_present(position);
    if (!other)
        return std::unexpected(std::move(other.error()));
    if (*other || position[1] < 0)
        return false;
    for (auto const& rule : rules) {
        auto allowed = rule->check_tile_can_place(position, writer);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (!*allowed)
            return false;
    }
    return true;
}

std::expected<void, StarException> Tile::place(Vec2I position, Phase phase,
                                               DungeonGeneratorWriter& writer) const {
    for (auto const& brush : brushes) {
        auto result = brush->paint(position, phase, writer);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

bool Tile::uses_places() const {
    if (brushes.empty())
        return false;
    for (std::size_t i = 0; i < rules.size(); i++)
        if (rules[i]->overdrawable())
            return false;
    return true;
}

bool Tile::modifies_places() const {
    return !brushes.empty();
}

bool Tile::requires_open() const {
    for (std::size_t i = 0; i < rules.size(); i++)
        if (rules[i]->requires_open())
            return true;
    return false;
}

bool Tile::requires_solid() const {
    for (std::size_t i = 0; i < rules.size(); i++)
        if (rules[i]->requires_solid())
            return true;
    return false;
}

bool Tile::requires_liquid() const {
    for (std::size_t i = 0; i < rules.size(); i++)
        if (rules[i]->requires_liquid())
            return true;
    return false;
}

namespace {
using WideTilePosition = Vector<std::int64_t, 2>;

bool tile_position_fits(WideTilePosition pos) {
    return std::in_range<int>(pos.x()) && std::in_range<int>(pos.y());
}

RectI valid_part_origins(RectI const& offsets) {
    // The interval includes local zero, so the narrowed inverse bounds fit.
    auto const min =
        WideTilePosition::filled(std::numeric_limits<int>::min()) - WideTilePosition(offsets.min());
    auto const max =
        WideTilePosition::filled(std::numeric_limits<int>::max()) - WideTilePosition(offsets.max());
    return RectI(Vec2I(min), Vec2I(max));
}

DungeonException invalid_tile_position() {
    return DungeonException("Dungeon tile position is outside the coordinate range");
}
}  // namespace

[[nodiscard]] std::expected<std::shared_ptr<Part const>, StarException>
parse_part(Root& root, DungeonDefinition const& dungeon, Json const& definition,
           std::optional<std::shared_ptr<ImageTileset const>> const& tileset) {
    auto def = definition.get("def");
    if (!def)
        return std::unexpected(std::move(def.error()));
    auto kind = def->get_string(0);
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    std::unique_ptr<PartReader> reader;
    if (*kind == "image") {
        if (!tileset)
            return std::unexpected(DungeonException(
                "Dungeon parts designed in images require the 'tiles' key in the .dungeon file"));
        reader = std::make_unique<ImagePartReader>(root, *tileset);
    } else if (*kind == "tmx") {
        reader = std::make_unique<TmxPartReader>(root);
    } else {
        return std::unexpected(DungeonException::format("Unknown dungeon part kind: {}", *kind));
    }
    auto part = Part::create(root, dungeon, definition, std::move(reader));
    if (!part)
        return std::unexpected(std::move(part.error()));
    return std::shared_ptr<Part const>(std::move(*part));
}

std::expected<std::shared_ptr<Part>, StarException>
Part::create(Root& root, DungeonDefinition const& dungeon, Json const& part,
             std::unique_ptr<PartReader> reader) {
    auto result = std::shared_ptr<Part>(new Part(root));

    auto name = part.get_string("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result->name_ = std::move(*name);
    auto rule_json = part.get("rules");
    if (!rule_json)
        return std::unexpected(std::move(rule_json.error()));
    auto rules = Rule::read_rules(root, *rule_json);
    if (!rules)
        return std::unexpected(std::move(rules.error()));
    result->rules_ = std::move(*rules);
    auto chance = part.get_float("chance", 1);
    if (!chance)
        return std::unexpected(std::move(chance.error()));
    result->chance_ = *chance <= 0 ? 0.0001f : *chance;
    auto mark = part.get_bool("markDungeonId", true);
    if (!mark)
        return std::unexpected(std::move(mark.error()));
    result->mark_dungeon_id_ = *mark;
    auto always = part.get_bool("overrideAllowAlways", false);
    if (!always)
        return std::unexpected(std::move(always.error()));
    result->override_allow_always_ = *always;
    auto minimum = part.opt_float("minimumThreatLevel");
    if (!minimum)
        return std::unexpected(std::move(minimum.error()));
    result->minimum_threat_level_ = *minimum;
    auto maximum = part.opt_float("maximumThreatLevel");
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    result->maximum_threat_level_ = *maximum;
    auto clear = part.get_bool("clearAnchoredObjects", true);
    if (!clear)
        return std::unexpected(std::move(clear.error()));
    result->clear_anchored_objects_ = *clear;
    auto def = part.get("def");
    if (!def)
        return std::unexpected(std::move(def.error()));
    auto asset_definitions = def->get(1);
    if (!asset_definitions)
        return std::unexpected(std::move(asset_definitions.error()));
    if (asset_definitions->type() == Json::Type::String) {
        auto asset = asset_definitions->to_string();
        if (!asset)
            return std::unexpected(std::move(asset.error()));
        auto loaded = reader->read_asset(AssetPath::relative_to(dungeon.directory(), *asset));
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    } else {
        auto assets = asset_definitions->iterate_array();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        for (auto const& definition : *assets) {
            auto asset = definition.to_string();
            if (!asset)
                return std::unexpected(std::move(asset.error()));
            auto loaded = reader->read_asset(AssetPath::relative_to(dungeon.directory(), *asset));
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
        }
    }
    result->reader_ = std::move(reader);
    result->size_ = result->reader_->size();
    if (!std::in_range<int>(result->size_.x()) || !std::in_range<int>(result->size_.y()))
        return std::unexpected(
            DungeonException("Dungeon part dimensions are outside the coordinate range"));
    auto connectors = result->scan_connectors();
    if (!connectors)
        return std::unexpected(std::move(connectors.error()));
    auto anchor = result->scan_anchor();
    if (!anchor)
        return std::unexpected(std::move(anchor.error()));
    return result;
}

String const& Part::name() const {
    return name_;
}

Vec2U Part::size() const {
    return size_;
}

Vec2I Part::anchor_point() const {
    return anchor_point_;
}

float Part::chance() const {
    return chance_;
}

bool Part::mark_dungeon_id() const {
    return mark_dungeon_id_;
}

std::optional<float> Part::minimum_threat_level() const {
    return minimum_threat_level_;
}

std::optional<float> Part::maximum_threat_level() const {
    return maximum_threat_level_;
}

bool Part::clear_anchored_objects() const {
    return clear_anchored_objects_;
}

std::expected<int, StarException> Part::placement_level_constraint() const {
    if (placement_air_.y() < placement_ground_.y())
        return std::unexpected(
            DungeonException::
                format("Invalid ground vs air contraint! Ground {} can't be above air {}"
                       " (try moving your 'require there be air here' anchors above any "
                       "other 'require there be (something) here' anchors.)",
                       placement_ground_, placement_air_));
    return placement_air_.y();
}

bool Part::ignores_part_maximum() const {
    for (std::size_t i = 0; i < rules_.size(); i++)
        if (rules_[i]->ignore_part_maximum())
            return true;
    return false;
}

bool Part::allows_placement(int current_placement_count) const {
    for (std::size_t i = 0; i < rules_.size(); i++)
        if (!rules_[i]->allow_spawn_count(current_placement_count))
            return false;
    return true;
}

List<std::shared_ptr<Connector const>> const& Part::connections() const {
    return connections_;
}

bool Part::does_not_connect_to(Part const& part) const {
    for (std::size_t i = 0; i < rules_.size(); i++)
        if (rules_[i]->does_not_connect_to_part(part.name()))
            return true;
    for (std::size_t i = 0; i < part.rules_.size(); i++)
        if (part.rules_[i]->does_not_connect_to_part(name_))
            return true;
    return false;
}

bool Part::check_part_combinations_allowed(StringMap<int> const& placement_counter) const {
    for (std::size_t i = 0; i < rules_.size(); i++)
        if (!rules_[i]->check_part_combinations_allowed(placement_counter))
            return false;
    return true;
}

std::expected<RectI, StarException> Part::placement_bounds(Vec2I origin) const {
    auto const max = WideTilePosition(origin) + WideTilePosition(size_);
    if (!tile_position_fits(max))
        return std::unexpected(
            DungeonException("Dungeon part bounds are outside the coordinate range"));
    if (!paint_origins_.contains(origin))
        return std::unexpected(invalid_tile_position());
    return RectI(origin, Vec2I(max));
}

std::expected<bool, StarException> Part::collides_with_places(Vec2I pos,
                                                              Set<Vec2I> const& places) const {
    if (override_allow_always_)
        return true;

    std::optional<Vec2I> collision;
    if (paint_origins_.contains(pos)) {
        for (auto offset : occupied_offsets_) {
            auto const position = pos + offset;
            if (places.contains(position)) {
                collision = position;
                break;
            }
        }
    } else {
        // Only edge origins need checked additions. Retain the first collision
        // even if a later offset would fall outside representable coordinates.
        for (auto offset : occupied_offsets_) {
            auto const wide_position = WideTilePosition(pos) + WideTilePosition(offset);
            if (!tile_position_fits(wide_position))
                return std::unexpected(invalid_tile_position());
            auto const position = Vec2I(wide_position);
            if (places.contains(position)) {
                collision = position;
                break;
            }
        }
    }
    if (!collision)
        return false;
    auto logged = root().logger().debug("Tile collided with place at {}", *collision);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return true;
}

std::expected<bool, StarException> Part::can_place(Vec2I pos,
                                                   DungeonGeneratorWriter& writer) const {
    if (override_allow_always_)
        return true;
    bool result = true;
    auto check_tile = [&result, &writer](Vec2I position,
                                         Tile const& tile) -> std::expected<bool, StarException> {
        auto allowed = tile.can_place(position, writer);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        result = *allowed;
        return !result;
    };
    // Constraints and existing-dungeon checks also apply to brushless tiles.
    auto visited =
        tile_origins_.contains(pos)
            ? reader_->for_each_tile(
                  [&](Vec2I offset, Tile const& tile) { return check_tile(pos + offset, tile); })
            : reader_->for_each_tile(
                  [&](Vec2I offset, Tile const& tile) -> std::expected<bool, StarException> {
                      auto const position = WideTilePosition(pos) + WideTilePosition(offset);
                      if (!tile_position_fits(position))
                          return std::unexpected(invalid_tile_position());
                      return check_tile(Vec2I(position), tile);
                  });
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    return result;
}

std::expected<void, StarException> Part::place(Vec2I pos, Set<Vec2I> const& places,
                                               DungeonGeneratorWriter& writer) const {
    auto const unchecked = paint_origins_.contains(pos);
    for (auto phase : {Phase::ClearPhase, Phase::WallPhase, Phase::ModsPhase, Phase::ObjectPhase,
                       Phase::BiomeTreesPhase, Phase::BiomeItemsPhase, Phase::WirePhase,
                       Phase::ItemPhase, Phase::NpcPhase, Phase::DungeonIdPhase}) {
        // On edge origins, a prior brush can fail before an unrepresentable
        // event is reached. Only that path checks each translated position.
        auto painted = unchecked ? place_phase<false>(pos, phase, places, writer)
                                 : place_phase<true>(pos, phase, places, writer);
        if (!painted)
            return std::unexpected(std::move(painted.error()));
    }
    return {};
}

std::expected<void, StarException> Part::for_each_tile(TileCallback const& callback) const {
    return reader_->for_each_tile(callback);
}

template <bool check_position>
std::expected<void, StarException> Part::place_phase(Vec2I pos, Phase phase,
                                                     Set<Vec2I> const& places,
                                                     DungeonGeneratorWriter& writer) const {
    for (std::size_t i = 0; i < paint_events_.size(); ++i) {
        auto const& event = paint_events_[i];
        auto const offset = modified_offsets_[i];
        Vec2I position;
        if constexpr (check_position) {
            auto const wide_position = WideTilePosition(pos) + WideTilePosition(offset);
            if (!tile_position_fits(wide_position))
                return std::unexpected(invalid_tile_position());
            position = Vec2I(wide_position);
        } else {
            position = pos + offset;
        }
        if (event.uses_places || !places.contains(position)) {
            auto painted = event.tile.get().place(position, phase, writer);
            if (!painted) {
                auto logged = root().logger().error("Error at map position {}:", offset);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                return std::unexpected(std::move(painted.error()));
            }
        }
    }
    return {};
}

std::expected<bool, StarException> Part::tile_uses_places(Vec2I pos) const {
    bool result = false;
    auto visited = reader_->for_each_tile_at(pos,
                                             [&result](Vec2I, Tile const& tile)
                                                 -> std::expected<bool, StarException> {
                                                 if (tile.uses_places()) {
                                                     result = true;
                                                     return true;
                                                 }
                                                 return false;
                                             });
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    return result;
}

Direction Part::pick_by_edge(Vec2I position) const {
    std::int64_t const left = position.x();
    std::int64_t const right = size_.x() - left;
    std::int64_t const down = position.y();
    std::int64_t const up = size_.y() - down;
    auto const closest = std::min({left, right, down, up});
    if (left == closest)
        return Direction::Left;
    if (right == closest)
        return Direction::Right;
    if (down == closest)
        return Direction::Down;
    return Direction::Up;
}

std::expected<Direction, StarException> Part::pick_by_neighbours(Vec2I pos) const {
    int const x = pos.x(), y = pos.y();
    if (x == 0)
        return Direction::Left;
    if (x == static_cast<int>(size_.x()) - 1)
        return Direction::Right;
    if (y == 0)
        return Direction::Down;
    if (y == static_cast<int>(size_.y()) - 1)
        return Direction::Up;
    // Preserve the directional scan order and short-circuit tile inspection.
    for (auto const& [delta, direction] : {std::pair{WideTilePosition{1, 0}, Direction::Left},
                                           std::pair{WideTilePosition{-1, 0}, Direction::Right},
                                           std::pair{WideTilePosition{0, 1}, Direction::Down},
                                           std::pair{WideTilePosition{0, -1}, Direction::Up}}) {
        auto const neighbour = WideTilePosition(pos) + delta;
        if (!tile_position_fits(neighbour))
            continue;
        auto near = tile_uses_places(Vec2I(neighbour));
        if (!near)
            return std::unexpected(std::move(near.error()));
        if (*near) {
            auto const other = WideTilePosition(pos) - delta;
            if (!tile_position_fits(other))
                return direction;
            auto opposite = tile_uses_places(Vec2I(other));
            if (!opposite)
                return std::unexpected(std::move(opposite.error()));
            if (!*opposite)
                return direction;
        }
    }
    return Direction::Unknown;
}

std::expected<void, StarException> Part::scan_connectors() {
    auto visited = reader_->for_each_tile(
        [this](Vec2I position, Tile const& tile) -> std::expected<bool, StarException> {
            if (tile.connector) {
                auto direction = tile.connector->direction;
                if (direction == Direction::Unknown) {
                    auto picked = pick_by_neighbours(position);
                    if (!picked)
                        return std::unexpected(std::move(picked.error()));
                    direction = *picked;
                }
                if (direction == Direction::Unknown)
                    direction = pick_by_edge(position);
                auto logged =
                    this->root().logger().debug("Found connector on {} at {} group {} direction {}",
                                                name_, position, tile.connector->value,
                                                static_cast<int>(direction));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                connections_.push_back(std::make_shared<Connector>(*this, tile.connector->value,
                                                                   tile.connector->forward_only,
                                                                   direction, position));
            }
            return false;
        });
    if (!visited)
        return std::unexpected(DungeonException(Star::format("Exception in connector {}", name_),
                                                ExceptionDiagnostic(visited.error())));
    return {};
}

std::expected<void, StarException> Part::scan_anchor() {
    // Sum signed local coordinates exactly, including repeated or off-map
    // events, then divide once with the original truncation toward zero.
    __int128 occupied_x = 0;
    __int128 occupied_y = 0;
    auto const height = static_cast<int>(size_.y());
    int lowest_air = height;
    std::int64_t highest_ground = -1;
    placement_air_ = {0, height};
    placement_ground_ = {0, 0};
    int placement_liquid = 0;
    RectI tile_bounds{Vec2I{}, Vec2I{}};
    RectI paint_bounds{Vec2I{}, Vec2I{}};

    auto visited = reader_->for_each_tile(
        [&](Vec2I pos, Tile const& tile) -> std::expected<bool, StarException> {
            tile_bounds.combine(pos);
            if (tile.modifies_places()) {
                auto const uses_places = tile.uses_places();
                modified_offsets_.push_back(pos);
                paint_events_.push_back({std::cref(tile), uses_places});
                paint_bounds.combine(pos);
                if (uses_places) {
                    occupied_offsets_.push_back(pos);
                    occupied_x += pos.x();
                    occupied_y += pos.y();
                }
            }

            auto const y = pos.y();
            if (y < lowest_air && tile.requires_open())
                lowest_air = y;
            if (y > highest_ground && (tile.requires_solid() || tile.requires_liquid()))
                highest_ground = y;

            // Placement level and anchor centroid have distinct rule semantics and
            // initial extrema. Keep the first solid/air point at tied heights.
            if (y > placement_ground_.y() || y < placement_air_.y() || y > placement_liquid) {
                for (auto const& rule : tile.rules) {
                    if (y > placement_ground_.y() && is<WorldGenMustContainSolidRule>(rule))
                        placement_ground_ = pos;
                    if (y < placement_air_.y() && is<WorldGenMustContainAirRule>(rule))
                        placement_air_ = pos;
                    if (y > placement_liquid && (is<WorldGenMustContainLiquidRule>(rule) ||
                                                 is<WorldGenMustNotContainLiquidRule>(rule)))
                        placement_liquid = y;
                }
            }
            return false;
        });
    if (!visited)
        return std::unexpected(DungeonException(Star::format("Exception in part {}", name_),
                                                ExceptionDiagnostic(visited.error())));

    tile_origins_ = valid_part_origins(tile_bounds);
    paint_origins_ = valid_part_origins(paint_bounds);
    placement_ground_[1] = std::max(placement_ground_.y(), placement_liquid);
    if (highest_ground == -1)
        highest_ground = static_cast<std::int64_t>(lowest_air) - 1;

    auto const count = occupied_offsets_.size();
    auto const x = count ? static_cast<int>(occupied_x / count) : static_cast<int>(size_.x() / 2);
    std::int64_t y = count ? static_cast<int>(occupied_y / count) : static_cast<int>(size_.y() / 2);
    if (highest_ground != -1)
        y = highest_ground + 1;
    if (!std::in_range<int>(y))
        return std::unexpected(
            DungeonException("Dungeon part anchor is outside the coordinate range"));

    anchor_point_ = {x, static_cast<int>(y)};
    return {};
}

std::expected<bool, StarException>
WorldGenMustContainSolidRule::check_tile_can_place(Vec2I position,
                                                   DungeonGeneratorWriter& writer) const {
    return writer.check_solid(position, layer);
}

std::expected<bool, StarException>
WorldGenMustContainAirRule::check_tile_can_place(Vec2I position,
                                                 DungeonGeneratorWriter& writer) const {
    return writer.check_open(position, layer);
}

std::expected<bool, StarException>
WorldGenMustContainLiquidRule::check_tile_can_place(Vec2I position,
                                                    DungeonGeneratorWriter& writer) const {
    return writer.check_liquid(position);
}

std::expected<bool, StarException>
WorldGenMustNotContainLiquidRule::check_tile_can_place(Vec2I position,
                                                       DungeonGeneratorWriter& writer) const {
    auto liquid = writer.check_liquid(position);
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    return !*liquid;
}

Connector::Connector(Part const& part, String value, bool forward_only, Direction direction,
                     Vec2I offset)
    : value_(std::move(value)),
      forward_only_(forward_only),
      direction_(direction),
      offset_(offset),
      part_(part) {}

std::expected<bool, StarException>
Connector::accepts_direction_from(Connector const& connector) const {
    if (forward_only_)
        return false;
    if (direction_ == Direction::Any || connector.direction_ == Direction::Any)
        return true;
    auto flipped = flip_direction(connector.direction_);
    if (!flipped)
        return std::unexpected(std::move(flipped.error()));
    return direction_ == *flipped;
}

String const& Connector::value() const {
    return value_;
}

Vec2I Connector::position_adjustment() const {
    if (direction_ == Direction::Any)
        return Vec2I(0, 0);
    if (direction_ == Direction::Left)
        return Vec2I(-1, 0);
    if (direction_ == Direction::Right)
        return Vec2I(1, 0);
    if (direction_ == Direction::Up)
        return Vec2I(0, 1);
    if constexpr (Star::debug_enabled) {
        Star::star_assert_failed((direction_ == Direction::Down));
    }
    return Vec2I(0, -1);
}

Part const& Connector::part() const {
    return part_.get();
}

Vec2I Connector::offset() const {
    return offset_;
}

DungeonGeneratorWriter::DungeonGeneratorWriter(Root& root, DungeonGeneratorWorldFacade& facade,
                                               std::optional<int> terrain_marking_surface_level,
                                               std::optional<int> terrain_surface_space_extends)
    : root_(root),
      facade_(facade),
      terrain_marking_surface_level_(terrain_marking_surface_level),
      terrain_surface_space_extends_(terrain_surface_space_extends) {
    current_bounds_.set_min(
        Vec2I{std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max()});
    current_bounds_.set_max(
        Vec2I{std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::min()});
}

Vec2I DungeonGeneratorWriter::wrap_position(Vec2I const& pos) const {
    return facade_.get_world_geometry().xwrap(pos);
}

void DungeonGeneratorWriter::set_mark_dungeon_id(std::optional<DungeonId> dungeon_id) {
    mark_dungeon_id_ = dungeon_id;
}

void DungeonGeneratorWriter::request_liquid(Vec2I const& pos, LiquidStore const& liquid) {
    pending_liquids_[pos] = liquid;
}

void DungeonGeneratorWriter::set_liquid(Vec2I const& pos, LiquidStore const& liquid) {
    liquids_[pos] = liquid;
    mark_position(pos);
}

void DungeonGeneratorWriter::set_foreground_material(Vec2I const& position, MaterialId material,
                                                     MaterialHue hueshift,
                                                     MaterialColorVariant color_variant) {
    foreground_material_[position] = {material, hueshift, color_variant};
    mark_position(position);
}

void DungeonGeneratorWriter::set_background_material(Vec2I const& position, MaterialId material,
                                                     MaterialHue hueshift,
                                                     MaterialColorVariant color_variant) {
    background_material_[position] = {material, hueshift, color_variant};
    mark_position(position);
}

void DungeonGeneratorWriter::set_foreground_mod(Vec2I const& position, ModId mod,
                                                MaterialHue hueshift) {
    foreground_mod_[position] = {mod, hueshift};
    mark_position(position);
}

void DungeonGeneratorWriter::set_background_mod(Vec2I const& position, ModId mod,
                                                MaterialHue hueshift) {
    background_mod_[position] = {mod, hueshift};
    mark_position(position);
}

bool DungeonGeneratorWriter::needs_foreground_biome_mod(Vec2I const& position) const {
    auto material = foreground_material_.find_ref(position);
    if (!material || !is_biome_material(material->get().material))
        return false;
    if (position.y() == std::numeric_limits<int>::max())
        return true;
    auto above = foreground_material_.find_ref(Vec2I(position.x(), position.y() + 1));
    return !above || above->get().material == empty_material_id;
}

bool DungeonGeneratorWriter::needs_background_biome_mod(Vec2I const& position) const {
    auto material = background_material_.find_ref(position);
    if (!material || !is_biome_material(material->get().material))
        return false;
    if (position.y() == std::numeric_limits<int>::max())
        return true;
    Vec2I const above_position(position.x(), position.y() + 1);
    if (auto above = background_material_.find_ref(above_position);
        above && above->get().material != empty_material_id)
        return false;
    auto above = foreground_material_.find_ref(above_position);
    return !above || above->get().material == empty_material_id;
}

void DungeonGeneratorWriter::place_object(Vec2I const& pos, String const& object_type,
                                          Star::Direction direction, Json const& parameters) {
    objects_[pos] = {object_type, direction, parameters};
    mark_position(pos);
}

void DungeonGeneratorWriter::place_vehicle(Vec2F const& pos, String const& vehicle_name,
                                           Json const& parameters) {
    vehicles_[pos] = std::make_pair(vehicle_name, parameters);
    mark_position(pos);
}

void DungeonGeneratorWriter::place_surface_biome_items(Vec2I const& pos) {
    biome_items_.insert(pos);
    mark_position(pos);
}

void DungeonGeneratorWriter::place_biome_tree(Vec2I const& pos) {
    biome_trees_.insert(pos);
    mark_position(pos);
}

void DungeonGeneratorWriter::add_drop(Vec2F const& position, ItemDescriptor const& item) {
    drops_[position] = item;
    mark_position(position);
}

void DungeonGeneratorWriter::request_wire(Vec2I const& position, String const& wire_group,
                                          bool part_local) {
    if (part_local)
        open_local_wires_[wire_group].add(position);
    else
        global_wires_[wire_group].add(position);
}

void DungeonGeneratorWriter::spawn_npc(Vec2F const& position, Json const& definition) {
    npcs_[position] = definition;
    mark_position(position);
}

void DungeonGeneratorWriter::spawn_stagehand(Vec2F const& position, Json const& definition) {
    stagehands_[position] = definition;
    mark_position(position);
}

std::expected<void, StarException>
DungeonGeneratorWriter::set_player_start(Vec2F const& start_position) {
    return facade_.set_player_start(start_position);
}

std::expected<bool, StarException> DungeonGeneratorWriter::check_solid(Vec2I position,
                                                                       TileLayer layer) {
    if (terrain_marking_surface_level_)
        return position.y() < *terrain_marking_surface_level_;
    return facade_.check_solid(position, layer);
}

std::expected<bool, StarException> DungeonGeneratorWriter::check_open(Vec2I position,
                                                                      TileLayer layer) {
    if (terrain_marking_surface_level_)
        return position.y() >= *terrain_marking_surface_level_;
    return facade_.check_open(position, layer);
}

std::expected<bool, StarException> DungeonGeneratorWriter::check_liquid(Vec2I const& position) {
    return facade_.check_ocean_liquid(position);
}

std::expected<bool, StarException> DungeonGeneratorWriter::other_dungeon_present(Vec2I position) {
    auto id = facade_.get_dungeon_id_at(position);
    if (!id)
        return std::unexpected(std::move(id.error()));
    return *id != no_dungeon_id;
}

void DungeonGeneratorWriter::set_dungeon_id(Vec2I const& pos, DungeonId dungeon_id) {
    dungeon_ids_[pos] = dungeon_id;
}

void DungeonGeneratorWriter::mark_position(Vec2F const& pos) {
    mark_position(Vec2I(pos.floor()));
}

void DungeonGeneratorWriter::mark_position(Vec2I const& pos) {
    current_bounds_.combine(pos);
    if (mark_dungeon_id_)
        dungeon_ids_[pos] = *mark_dungeon_id_;
}

std::expected<void, StarException>
DungeonGeneratorWriter::clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions,
                                            bool clear_anchored_objects) {
    return facade_.clear_tile_entities(bounds, positions, clear_anchored_objects);
}

void DungeonGeneratorWriter::finish_part() {
    for (auto&& [group, positions] : open_local_wires_)
        local_wires_.push_back(std::move(positions));
    open_local_wires_.clear();

    if (current_bounds_.x_min() > current_bounds_.x_max())
        return;
    bounding_boxes_.push_back(current_bounds_);
    current_bounds_.set_min(
        Vec2I{std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max()});
    current_bounds_.set_max(
        Vec2I{std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::min()});
}

std::expected<void, StarException> pressurize_liquids(Map<Vec2I, LiquidStore>& liquids) {
    Map<LiquidId, Set<Vec2I>> unpressurized_liquids;
    for (auto const& [position, liquid] : liquids)
        unpressurized_liquids[liquid.liquid].add(position);

    List<Vec2I> region;
    for (auto& [liquid_id, unpressurized] : unpressurized_liquids) {
        while (!unpressurized.empty()) {
            auto first = unpressurized.take_first();
            if (!first)
                return std::unexpected(std::move(first.error()));
            region.clear();
            region.push_back(*first);
            int highest_y = (*first)[1];
            auto visit = [&](Vec2I const& pos) {
                if (unpressurized.remove(pos)) {
                    region.push_back(pos);
                    highest_y = std::max(highest_y, pos[1]);
                }
            };
            for (std::size_t i = 0; i < region.size(); ++i) {
                auto const current = region[i];  // Appending neighbors can invalidate references.
                for (std::size_t axis = 0; axis < 2; ++axis) {
                    auto pos = current;
                    if (current[axis] != std::numeric_limits<int>::max()) {
                        ++pos[axis];
                        visit(pos);
                    }
                    if (current[axis] != std::numeric_limits<int>::min()) {
                        pos[axis] = current[axis] - 1;
                        visit(pos);
                    }
                }
            }
            for (auto const& pos : region)
                liquids[pos].pressure = static_cast<float>(1 + std::int64_t{highest_y} - pos[1]);
        }
    }
    return {};
}

std::expected<void, StarException> DungeonGeneratorWriter::flush_liquids() {
    if (auto result = pressurize_liquids(pending_liquids_); !result)
        return result;

    for (auto& p : pending_liquids_)
        set_liquid(p.first, p.second);

    pending_liquids_.clear();
    return {};
}

std::expected<List<RectI>, StarException> DungeonGeneratorWriter::flush() {
    auto geometry = facade_.get_world_geometry();
    auto displace = [&](Vec2I pos) -> Vec2I { return geometry.xwrap(pos); };
    auto displace_float = [&](Vec2F pos) -> Vec2F { return geometry.xwrap(pos); };

    PolyF::VertexList terrain_blending_vertices;
    PolyF::VertexList space_blending_vertices;
    for (auto const& bb : bounding_boxes_) {
        if (auto applied = facade_.mark_region(bb); !applied)
            return std::unexpected(std::move(applied.error()));

        if (terrain_marking_surface_level_) {
            // Mark the regions of the dungeon above the dungeon surface as needing
            // space, and the regions below the surface as needing terrain
            if (bb.y_min() < *terrain_marking_surface_level_) {
                RectI lower = bb;
                lower.set_y_max(std::min(lower.y_max(), *terrain_marking_surface_level_));
                terrain_blending_vertices.push_back(Vec2F(lower.x_min(), lower.y_min()));
                terrain_blending_vertices.push_back(Vec2F(lower.x_max(), lower.y_min()));
                terrain_blending_vertices.push_back(Vec2F(lower.x_min(), lower.y_max()));
                terrain_blending_vertices.push_back(Vec2F(lower.x_max(), lower.y_max()));
            }

            if (bb.y_max() > *terrain_marking_surface_level_) {
                auto lower_y = std::max(bb.y_min(), *terrain_marking_surface_level_);
                auto upper_y = static_cast<float>(std::int64_t{bb.y_max()} +
                                                  terrain_surface_space_extends_.value_or(0));
                space_blending_vertices.push_back(Vec2F(bb.x_min(), lower_y));
                space_blending_vertices.push_back(Vec2F(bb.x_max(), lower_y));
                space_blending_vertices.push_back(Vec2F(bb.x_min(), upper_y));
                space_blending_vertices.push_back(Vec2F(bb.x_max(), upper_y));
            }
        }
    }

    if (!terrain_blending_vertices.empty())
        if (auto applied =
                facade_.mark_terrain(PolyF::convex_hull(std::move(terrain_blending_vertices)));
            !applied)
            return std::unexpected(std::move(applied.error()));
    if (!space_blending_vertices.empty())
        if (auto applied =
                facade_.mark_space(PolyF::convex_hull(std::move(space_blending_vertices)));
            !applied)
            return std::unexpected(std::move(applied.error()));

    for (auto iter = background_material_.begin(); iter != background_material_.end(); iter++)
        if (auto applied =
                facade_.set_background_material(displace(iter->first), iter->second.material,
                                                iter->second.hueshift, iter->second.color_variant);
            !applied)
            return std::unexpected(std::move(applied.error()));
    for (auto iter = foreground_material_.begin(); iter != foreground_material_.end(); iter++)
        if (auto applied =
                facade_.set_foreground_material(displace(iter->first), iter->second.material,
                                                iter->second.hueshift, iter->second.color_variant);
            !applied)
            return std::unexpected(std::move(applied.error()));
    for (auto iter = foreground_mod_.begin(); iter != foreground_mod_.end(); iter++)
        if (auto applied = facade_.set_foreground_mod(displace(iter->first), iter->second.mod,
                                                      iter->second.hueshift);
            !applied)
            return std::unexpected(std::move(applied.error()));
    for (auto iter = background_mod_.begin(); iter != background_mod_.end(); iter++)
        if (auto applied = facade_.set_background_mod(displace(iter->first), iter->second.mod,
                                                      iter->second.hueshift);
            !applied)
            return std::unexpected(std::move(applied.error()));

    List<Vec2I> sorted_positions = objects_.keys();
    sort_by_key(sorted_positions, [](Vec2I pos) { return pos[1] + pos[0] / 1000.0f; });
    for (auto pos : sorted_positions) {
        auto& object = objects_[pos];
        if (auto applied = facade_.place_object(displace(pos), object.object_name, object.direction,
                                                object.parameters);
            !applied)
            return std::unexpected(std::move(applied.error()));
    }

    for (auto const& [position, placement] : vehicles_) {
        auto const& [vehicle_name, parameters] = placement;
        if (auto applied =
                facade_.place_vehicle(displace_float(position), vehicle_name, parameters);
            !applied)
            return std::unexpected(std::move(applied.error()));
    }

    sorted_positions = List<Vec2I>::from(biome_trees_);
    sort_by_key(sorted_positions, [](Vec2I pos) { return pos[1] + pos[0] / 1000.0f; });
    for (auto pos : sorted_positions) {
        if (auto applied = facade_.place_biome_tree(pos); !applied)
            return std::unexpected(std::move(applied.error()));
    }

    sorted_positions = List<Vec2I>::from(biome_items_);
    sort_by_key(sorted_positions, [](Vec2I pos) { return pos[1] + pos[0] / 1000.0f; });
    for (auto pos : sorted_positions) {
        if (auto applied = facade_.place_surface_biome_items(pos); !applied)
            return std::unexpected(std::move(applied.error()));
    }

    for (auto& npc : npcs_) {
        if (auto applied = facade_.spawn_npc(displace_float(npc.first), npc.second); !applied)
            return std::unexpected(std::move(applied.error()));
    }

    for (auto& stagehand : stagehands_) {
        if (auto applied =
                facade_.spawn_stagehand(displace_float(stagehand.first), stagehand.second);
            !applied)
            return std::unexpected(std::move(applied.error()));
    }

    for (auto&& wires : global_wires_) {
        List<Vec2I> wire_group;
        for (auto& pos : wires.second)
            wire_group.push_back(displace(pos));
        if (auto applied = facade_.connect_wire_group(wire_group); !applied)
            return std::unexpected(std::move(applied.error()));
    }
    for (auto& wires : local_wires_) {
        List<Vec2I> wire_group;
        for (auto& pos : wires)
            wire_group.push_back(displace(pos));
        if (auto applied = facade_.connect_wire_group(wire_group); !applied)
            return std::unexpected(std::move(applied.error()));
    }

    for (auto iter = drops_.begin(); iter != drops_.end(); iter++)
        if (auto applied = facade_.add_drop(displace_float(iter->first), iter->second); !applied)
            return std::unexpected(std::move(applied.error()));

    for (auto iter = liquids_.begin(); iter != liquids_.end(); iter++)
        if (auto applied = facade_.set_liquid(displace(iter->first), iter->second); !applied)
            return std::unexpected(std::move(applied.error()));

    for (auto const& [position, dungeon_id] : dungeon_ids_)
        if (auto applied = facade_.set_dungeon_id_at(position, dungeon_id); !applied)
            return std::unexpected(std::move(applied.error()));
    return std::move(bounding_boxes_);
}

void DungeonGeneratorWriter::reset() {
    current_bounds_.set_min(
        Vec2I{std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max()});
    current_bounds_.set_max(
        Vec2I{std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::min()});

    pending_liquids_.clear();
    foreground_material_.clear();
    background_material_.clear();
    foreground_mod_.clear();
    background_mod_.clear();
    objects_.clear();
    vehicles_.clear();
    biome_trees_.clear();
    biome_items_.clear();
    drops_.clear();
    npcs_.clear();
    stagehands_.clear();
    dungeon_ids_.clear();
    liquids_.clear();
    global_wires_.clear();
    local_wires_.clear();
    open_local_wires_.clear();
    mark_dungeon_id_.reset();
    bounding_boxes_.clear();
}
}  // namespace Dungeon

DungeonDefinitions::DungeonDefinitions(Root& root)
    : root_(root),
      definition_cache_(definitions_cache_size) {}

std::expected<std::shared_ptr<DungeonDefinitions>, StarException>
DungeonDefinitions::create(Root& root) {
    auto result = std::shared_ptr<DungeonDefinitions>(new DungeonDefinitions(root));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan(".dungeon");
    if (!files)
        return std::unexpected(std::move(files.error()));
    for (auto const& file : *files) {
        auto dungeon = (*assets)->json(file);
        if (!dungeon)
            return std::unexpected(std::move(dungeon.error()));
        auto metadata = dungeon->get("metadata");
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto name = metadata->get_string("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        result->paths_.insert(*name, file);
    }
    return result;
}

std::expected<std::shared_ptr<DungeonDefinition const>, StarException>
DungeonDefinitions::get(String const& name) const {
    std::lock_guard locker(cache_mutex_);
    auto definition =
        definition_cache_
            .get(name,
                 [this](String const& name)
                     -> std::expected<std::shared_ptr<DungeonDefinition>, StarException> {
                     if (auto path = paths_.maybe(name))
                         return read_definition(*path);
                     return std::unexpected(
                         DungeonException::format("Unknown dungeon: '{}'", name));
                 });
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    return std::shared_ptr<DungeonDefinition const>(definition->get());
}

std::expected<JsonObject, StarException>
DungeonDefinitions::get_metadata(String const& name) const {
    auto definition = get(name);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    return (*definition)->metadata();
}

std::expected<std::shared_ptr<DungeonDefinition>, StarException>
DungeonDefinitions::read_definition(String const& path) const {
    auto load = [&]() -> std::expected<std::shared_ptr<DungeonDefinition>, StarException> {
        auto assets = this->root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json(path);
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto definition = json->to_object();
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        return DungeonDefinition::create(this->root(), *definition, AssetPath::directory(path));
    };
    auto result = load();
    if (!result)
        return std::unexpected(DungeonException(Star::format("Error loading dungeon '{}'", path),
                                                ExceptionDiagnostic(result.error())));
    return result;
}

std::expected<std::shared_ptr<DungeonDefinition>, StarException>
DungeonDefinition::create(Root& root, JsonObject const& definition, String const& directory) {
    auto result = std::shared_ptr<DungeonDefinition>(new DungeonDefinition(root));
    result->directory_ = directory;
    auto metadata_value = definition.get("metadata");
    if (!metadata_value)
        return std::unexpected(std::move(metadata_value.error()));
    Json const& metadata_json = metadata_value->get();
    auto metadata = metadata_json.to_object();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    result->metadata_ = std::move(*metadata);
    auto name = metadata_json.get_string("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result->name_ = std::move(*name);
    auto display_name = result->metadata_.value("displayName", "").to_string();
    if (!display_name)
        return std::unexpected(std::move(display_name.error()));
    result->display_name_ = std::move(*display_name);
    auto species = metadata_json.get_string("species");
    if (!species)
        return std::unexpected(std::move(species.error()));
    result->species_ = std::move(*species);
    auto protected_value = result->metadata_.value("protected", false).to_bool();
    if (!protected_value)
        return std::unexpected(std::move(protected_value.error()));
    result->is_protected_ = *protected_value;
    if (auto rule_json = result->metadata_.maybe("rules")) {
        auto rules = Dungeon::Rule::read_rules(root, *rule_json);
        if (!rules)
            return std::unexpected(std::move(rules.error()));
        result->rules_ = std::move(*rules);
    }
    auto radius = result->metadata_.value("maxRadius", 100).to_int();
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    if (!std::in_range<int>(*radius))
        return std::unexpected(DungeonException("Dungeon maxRadius is outside the integer range"));
    result->max_radius_ = static_cast<int>(*radius);
    auto max_parts = result->metadata_.value("maxParts", 100).to_int();
    if (!max_parts)
        return std::unexpected(std::move(max_parts.error()));
    if (!std::in_range<int>(*max_parts))
        return std::unexpected(DungeonException("Dungeon maxParts is outside the integer range"));
    result->max_parts_ = static_cast<int>(*max_parts);
    auto free_space = result->metadata_.value("extendSurfaceFreeSpace", 0).to_int();
    if (!free_space)
        return std::unexpected(std::move(free_space.error()));
    if (!std::in_range<int>(*free_space))
        return std::unexpected(
            DungeonException("Dungeon extendSurfaceFreeSpace is outside the integer range"));
    result->extend_surface_free_space_ = static_cast<int>(*free_space);
    auto anchor_json = metadata_json.get("anchor");
    if (!anchor_json)
        return std::unexpected(std::move(anchor_json.error()));
    auto anchors = json_to_string_list(*anchor_json);
    if (!anchors)
        return std::unexpected(std::move(anchors.error()));
    result->anchors_ = std::move(*anchors);
    std::optional<std::shared_ptr<Dungeon::ImageTileset const>> tileset;
    if (auto tiles = definition.maybe("tiles")) {
        auto loaded = Dungeon::ImageTileset::create(root, *tiles);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        tileset = std::move(*loaded);
    }
    auto parts_value = definition.get("parts");
    if (!parts_value)
        return std::unexpected(std::move(parts_value.error()));
    auto parts = parts_value->get().iterate_array();
    if (!parts)
        return std::unexpected(std::move(parts.error()));
    for (auto const& part_json : *parts) {
        auto part = parse_part(root, *result, part_json, tileset);
        if (!part)
            return std::unexpected(std::move(part.error()));
        if (result->parts_.contains((*part)->name()))
            return std::unexpected(
                DungeonException::format("Duplicate dungeon part name: {}", (*part)->name()));
        auto const& part_name = (*part)->name();
        result->parts_.insert(part_name, std::move(*part));
    }
    // Iterate the completed part map, not the JSON list: bucket order is draw order.
    for (auto const& entry : result->parts_)
        for (auto const& connection : entry.second->connections())
            result->connectors_by_value_[connection->value()].push_back(std::cref(*connection));
    if (auto gravity_json = result->metadata_.maybe("gravity")) {
        auto gravity = gravity_json->to_float();
        if (!gravity)
            return std::unexpected(std::move(gravity.error()));
        result->gravity_ = *gravity;
    }
    if (auto breathable_json = result->metadata_.maybe("breathable")) {
        auto breathable = breathable_json->to_bool();
        if (!breathable)
            return std::unexpected(std::move(breathable.error()));
        result->breathable_ = *breathable;
    }
    return result;
}

JsonObject DungeonDefinition::metadata() const {
    return metadata_;
}

String DungeonDefinition::directory() const {
    return directory_;
}

String DungeonDefinition::name() const {
    return name_;
}

String DungeonDefinition::display_name() const {
    return display_name_;
}

bool DungeonDefinition::is_protected() const {
    return is_protected_;
}

std::optional<float> DungeonDefinition::gravity() const {
    return gravity_;
}

std::optional<bool> DungeonDefinition::breathable() const {
    return breathable_;
}

StringMap<std::shared_ptr<Dungeon::Part const>> const& DungeonDefinition::parts() const {
    return parts_;
}

List<String> const& DungeonDefinition::anchors() const {
    return anchors_;
}

std::optional<Json> const& DungeonDefinition::opt_tileset() const {
    return tileset_;
}

int DungeonDefinition::max_parts() const {
    return max_parts_;
}

int DungeonDefinition::max_radius() const {
    return max_radius_;
}

int DungeonDefinition::extend_surface_free_space() const {
    return extend_surface_free_space_;
}

DungeonGenerator::DungeonGenerator(Root& root, std::shared_ptr<DungeonDefinition const> definition,
                                   std::uint64_t seed, float threat_level,
                                   std::optional<DungeonId> dungeon_id)
    : root_(root),
      def_(std::move(definition)),
      rand_(seed),
      threat_level_(threat_level),
      dungeon_id_(dungeon_id) {}

std::expected<DungeonGenerator, StarException>
DungeonGenerator::create(Root& root, String const& dungeon_name, std::uint64_t seed,
                         float threat_level, std::optional<DungeonId> dungeon_id) {
    auto definitions = root.dungeon_definitions();
    if (!definitions)
        return std::unexpected(std::move(definitions.error()));
    auto definition = (*definitions)->get(dungeon_name);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    return DungeonGenerator(root, std::move(*definition), seed, threat_level, dungeon_id);
}

std::expected<std::optional<DungeonBuildResult>, StarException>
DungeonGenerator::generate(DungeonGeneratorWorldFacade& facade, Vec2I position,
                           bool mark_surface_and_terrain, bool force_placement) {
    String name = def_->name();
    auto generate = [&]() -> std::expected<std::optional<DungeonBuildResult>, StarException> {
        Dungeon::DungeonGeneratorWriter writer(root(), facade,
                                               mark_surface_and_terrain ? position[1]
                                                                        : std::optional<int>(),
                                               def_->extend_surface_free_space());
        auto logged = force_placement
                          ? root().logger().debug("Forcing generation of dungeon {}", name)
                          : root().logger().debug("Generating dungeon {}", name);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        auto picked = pick_anchor();
        if (!picked)
            return std::unexpected(std::move(picked.error()));
        if (!*picked) {
            auto missing = root().logger().error("No valid anchor piece found for dungeon {} at {}",
                                                 name, position);
            if (!missing)
                return std::unexpected(std::move(missing.error()));
            return {};
        }
        auto const& anchor = (*picked)->get();
        auto constraint = anchor.placement_level_constraint();
        if (!constraint)
            return std::unexpected(std::move(constraint.error()));
        auto const y = static_cast<std::int64_t>(position[1]) - *constraint;
        if (!std::in_range<int>(y))
            return std::unexpected(
                DungeonException("Dungeon anchor position is outside the coordinate range"));
        Vec2I const pos{position[0], static_cast<int>(y)};
        if (!force_placement) {
            auto can_place = anchor.can_place(pos, writer);
            if (!can_place)
                return std::unexpected(std::move(can_place.error()));
            if (!*can_place) {
                auto failed =
                    root().logger().debug("Failed to place dungeon {} at {}", name, position);
                if (!failed)
                    return std::unexpected(std::move(failed.error()));
                return {};
            }
        }
        auto placing = root().logger().info("Placing dungeon {} at {}", name, position);
        if (!placing)
            return std::unexpected(std::move(placing.error()));
        auto built = build_dungeon(anchor, pos, writer, force_placement);
        if (!built)
            return std::unexpected(std::move(built.error()));
        return std::optional<DungeonBuildResult>(std::move(*built));
    };
    auto result = generate();
    if (!result)
        return std::unexpected(
            DungeonException(Star::format("Error generating dungeon named '{}'", name),
                             ExceptionDiagnostic(result.error())));
    return result;
}

namespace {

using WidePosition = Vector<std::int64_t, 2>;

bool is_dungeon_position(WidePosition const& pos) {
    return std::in_range<int>(pos[0]) && std::in_range<int>(pos[1]);
}

bool within_dungeon_radius(WidePosition const& delta, int radius) {
    if (radius < 0)
        return false;
    // Vec2I::magnitude truncated the square root, so the next integer shell is
    // the exclusive limit. Bound each component first so their squares fit.
    auto const limit = static_cast<std::int64_t>(radius) + 1;
    auto const [dx, dy] = std::pair{delta[0], delta[1]};
    return -limit < dx && dx < limit && -limit < dy && dy < limit &&
           dx * dx + dy * dy < limit * limit;
}

}  // namespace

std::expected<DungeonBuildResult, StarException>
DungeonGenerator::build_dungeon(Dungeon::Part const& anchor, Vec2I base_pos,
                                Dungeon::DungeonGeneratorWriter& writer, bool force_placement) {
    writer.reset();

    Deque<std::pair<std::reference_wrapper<Dungeon::Part const>, Vec2I>> open_set;
    StringMap<int> placement_counts;
    Set<Vec2I> modified_tiles;
    Set<Vec2I> preserve_tiles;
    int pieces_placed = 0;

    if (auto logged = root().logger().debug("Placing dungeon entrance at {}", base_pos); !logged)
        return std::unexpected(std::move(logged.error()));

    auto place_part = [&](Dungeon::Part const& part,
                          Vec2I const& place_pos) -> std::expected<void, StarException> {
        auto part_bounds = part.placement_bounds(place_pos);
        if (!part_bounds)
            return std::unexpected(std::move(part_bounds.error()));
        Set<Vec2I> clear_positions;
        for (auto offset : part.modified_offsets())
            clear_positions.insert(writer.wrap_position(place_pos + offset));
        if (auto result = writer.clear_tile_entities(*part_bounds, clear_positions,
                                                     part.clear_anchored_objects());
            !result)
            return std::unexpected(std::move(result.error()));

        if (part.mark_dungeon_id())
            writer.set_mark_dungeon_id(dungeon_id_);
        else
            writer.set_mark_dungeon_id({});

        if (auto result = part.place(place_pos, preserve_tiles, writer); !result)
            return std::unexpected(std::move(result.error()));
        writer.finish_part();

        for (auto offset : part.occupied_offsets())
            preserve_tiles.insert(place_pos + offset);
        for (auto offset : part.modified_offsets())
            modified_tiles.insert(place_pos + offset);
        open_set.emplace_back(std::cref(part), place_pos);

        ++placement_counts[part.name()];
        ++pieces_placed;

        if (auto logged = root().logger().debug("placed {}", part.name()); !logged)
            return std::unexpected(std::move(logged.error()));
        return {};
    };

    auto placed_anchor = place_part(anchor, base_pos);
    if (!placed_anchor)
        return std::unexpected(std::move(placed_anchor.error()));

    auto const origin = WidePosition(base_pos) + WidePosition(anchor.size()) / 2;
    Set<Vec2I> closed_connectors;
    Dungeon::ConnectorCandidates options;
    while (!open_set.empty()) {
        auto next = open_set.take_front();
        if (!next)
            return std::unexpected(std::move(next.error()));
        auto const& parent_part = next->first.get();
        auto const parent_pos = WidePosition(next->second);
        if (auto logged = root().logger().debug("Trying to add part {} at {} connectors: {}",
                                                parent_part.name(), parent_pos,
                                                parent_part.connections().size());
            !logged)
            return std::unexpected(std::move(logged.error()));
        for (auto const& connector : parent_part.connections()) {
            auto const wide_connector_pos = parent_pos + WidePosition(connector->offset());
            if (!is_dungeon_position(wide_connector_pos))
                continue;
            Vec2I const connector_pos(wide_connector_pos);
            if (closed_connectors.contains(connector_pos))
                continue;
            if (auto found = def_->find_connectable_parts(*connector, options); !found)
                return std::unexpected(std::move(found.error()));
            while (!options.empty()) {
                auto chosen_option = Dungeon::choose_option(options, rand_);
                if (!chosen_option)
                    return std::unexpected(std::move(chosen_option.error()));
                auto const& option = chosen_option->get();
                auto const& option_part = option.part();
                if (auto logged = root().logger().debug("Trying part {}", option_part.name());
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                auto const option_pos =
                    wide_connector_pos + WidePosition(option.position_adjustment());
                auto const wide_part_pos = option_pos - WidePosition(option.offset());
                if (!option_part.ignores_part_maximum()) {
                    if (pieces_placed >= def_->max_parts())
                        continue;

                    if (!within_dungeon_radius(wide_part_pos - origin, def_->max_radius())) {
                        if (auto logged = root().logger().debug("out of range. {} ... {}",
                                                                wide_part_pos, origin);
                            !logged)
                            return std::unexpected(std::move(logged.error()));
                        continue;
                    }
                }
                auto const count = placement_counts.find(option_part.name());
                if (!option_part.allows_placement(
                        count == placement_counts.end() ? 0 : count->second)) {
                    if (auto logged = root().logger().debug("part failed in allowsPlacement");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (!option_part.check_part_combinations_allowed(placement_counts)) {
                    if (auto logged =
                            root().logger().debug("part failed in checkPartCombinationsAllowed");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (!is_dungeon_position(wide_part_pos) || !is_dungeon_position(option_pos))
                    continue;
                Vec2I const part_pos(wide_part_pos);
                auto collides = option_part.collides_with_places(part_pos, preserve_tiles);
                if (!collides)
                    return std::unexpected(std::move(collides.error()));
                if (*collides) {
                    if (auto logged = root().logger().debug("part failed in collidesWithPlaces");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (option_part.minimum_threat_level() &&
                    threat_level_ < *option_part.minimum_threat_level()) {
                    if (auto logged = root().logger().debug("part failed in minimumThreatLevel");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (option_part.maximum_threat_level() &&
                    threat_level_ > *option_part.maximum_threat_level()) {
                    if (auto logged = root().logger().debug("part failed in maximumThreatLevel");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                bool allowed = force_placement;
                if (!allowed) {
                    auto can_place = option_part.can_place(part_pos, writer);
                    if (!can_place)
                        return std::unexpected(std::move(can_place.error()));
                    allowed = *can_place;
                }
                if (allowed) {
                    auto placed = place_part(option_part, part_pos);
                    if (!placed)
                        return std::unexpected(std::move(placed.error()));
                    closed_connectors.add(connector_pos);
                    closed_connectors.add(Vec2I(option_pos));
                    break;
                } else {
                    if (auto logged = root().logger().debug("part failed in canPlace"); !logged)
                        return std::unexpected(std::move(logged.error()));
                }
            }
        }
    }
    if (auto logged = root().logger().debug("Settling dungeon water."); !logged)
        return std::unexpected(std::move(logged.error()));
    if (auto result = writer.flush_liquids(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto logged = root().logger().debug("Flushing dungeon into the worldgen."); !logged)
        return std::unexpected(std::move(logged.error()));
    auto bounds = writer.flush();
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    return DungeonBuildResult{.bounds = std::move(*bounds),
                              .modified_tiles = std::move(modified_tiles)};
}

std::expected<std::optional<std::reference_wrapper<Dungeon::Part const>>, StarException>
DungeonGenerator::pick_anchor() {
    SmallList<std::reference_wrapper<Dungeon::Part const>, 1> valid_anchors;
    valid_anchors.reserve(def_->anchors().size());
    for (auto const& name : def_->anchors()) {
        auto part = def_->parts().get(name);
        if (!part)
            return std::unexpected(std::move(part.error()));
        auto const& anchor = *part->get();
        if ((!anchor.minimum_threat_level() || threat_level_ >= *anchor.minimum_threat_level()) &&
            (!anchor.maximum_threat_level() || threat_level_ <= *anchor.maximum_threat_level()))
            valid_anchors.push_back(std::cref(anchor));
    }
    if (valid_anchors.empty())
        return {};
    auto selected = rand_.sample_ref(valid_anchors);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    return selected->get();
}

std::expected<void, StarException>
DungeonDefinition::find_connectable_parts(Dungeon::Connector const& connector,
                                          Dungeon::ConnectorCandidates& result) const {
    result.clear();
    auto bucket = connectors_by_value_.find(connector.value());
    if (bucket == connectors_by_value_.end())
        return {};
    auto same_part = [](std::reference_wrapper<Dungeon::Connector const> a,
                        std::reference_wrapper<Dungeon::Connector const> b) {
        return &a.get().part() == &b.get().part();
    };
    for (auto group : bucket->second | std::views::chunk_by(same_part)) {
        if (group.front().get().part().does_not_connect_to(connector.part()))
            continue;
        for (auto connection : group) {
            auto connects = connection.get().accepts_direction_from(connector);
            if (!connects)
                return std::unexpected(std::move(connects.error()));
            if (*connects)
                result.push_back(connection);
        }
    }
    return {};
}

DungeonDefinition const& DungeonGenerator::definition() const {
    return *def_;
}

}  // namespace Star