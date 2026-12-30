import std;
import star.resource_graph;
import star.json_extra;
import star.json;
import star.json_codec;
import star.poly;
import star.list;
import star.bi_map;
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
import star.dungeon_placement;
import star.generation_profile;
import star.simulation_batches;
import star.assets;
import star.root;
import star.content_runtime;
import star.liquids_database;
import star.dungeon_image_part;
import star.dungeon_tmx_part;
import star.material_database;
import star.static_random;
import star.math_common;
import star.algorithm;
namespace Star {

std::size_t const DEFINITIONS_CACHE_SIZE = 20;

namespace dungeon {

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

std::size_t choose_option(ConnectorCandidates const& options, RandomSource& rnd,
                          bool& unitWeights) {
    float distribution = 0;
    if (unitWeights) {
        distribution = static_cast<float>(options.size());
    } else {
        unitWeights = options.size() <= (1u << std::numeric_limits<float>::digits);
        for (auto option : options) {
            auto const weight = option.get().part().chance();
            unitWeights &= weight == 1.0f;
            distribution += weight;
        }
    }
    float pick = rnd.uniform_float() * distribution;
    // Repeated subtraction of one is exact up to 2^24. A draw on an integer
    // boundary belongs to the preceding option; a zero draw picks the first.
    if (unitWeights)
        return pick <= 1 ? 0 : static_cast<std::size_t>(std::ceil(pick)) - 1;
    for (std::size_t i = 0; i < options.size(); i++) {
        pick -= options[i].get().part().chance();
        if (pick <= 0)
            return i;
    }
    // Preserve the final-option float rounding fallback.
    return options.size() - 1;
}

std::expected<std::shared_ptr<MaxSpawnCountRule>, StarException>
MaxSpawnCountRule::create(Json const& rule) {
    auto settings = rule.get(1);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto count = settings->get<std::int64_t>(0);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!std::in_range<int>(*count))
        return std::unexpected(DungeonException("Dungeon spawn count outside integer range"));
    auto result = std::shared_ptr<MaxSpawnCountRule>(new MaxSpawnCountRule);
    result->maxCount_ = static_cast<int>(*count);
    return result;
}

std::expected<std::shared_ptr<DoNotConnectToPartRule>, StarException>
DoNotConnectToPartRule::create(Json const& rule) {
    auto entries = rule.get<JsonArray>(1);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    auto result = std::shared_ptr<DoNotConnectToPartRule>(new DoNotConnectToPartRule);
    for (auto const& entry : *entries) {
        auto name = entry.as<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        result->partNames_.add(std::move(*name));
    }
    return result;
}

std::expected<std::shared_ptr<DoNotCombineWithRule>, StarException>
DoNotCombineWithRule::create(Json const& rule) {
    auto entries = rule.get<JsonArray>(1);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    auto result = std::shared_ptr<DoNotCombineWithRule>(new DoNotCombineWithRule);
    for (auto const& entry : *entries) {
        auto name = entry.as<String>();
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
    generation::DetailScope profile(generation::Detail::Brush);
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
    // Only rules with no per-definition data can outlive a content generation.
    auto shared = []<typename T, auto... args>() -> std::shared_ptr<Rule const> const& {
        static auto const value = std::shared_ptr<Rule const>(std::make_shared<T const>(args...));
        return value;
    };
    auto key = rule.get<String>(0);
    if (!key)
        return std::unexpected(std::move(key.error()));
    if (*key == "worldGenMustContainLiquid")
        return shared.operator()<WorldGenMustContainLiquidRule>();
    if (*key == "worldGenMustNotContainLiquid")
        return shared.operator()<WorldGenMustNotContainLiquidRule>();
    if (*key == "worldGenMustContainSolidForeground")
        return shared.operator()<WorldGenMustContainSolidRule, TileLayer::Foreground>();
    if (*key == "worldGenMustContainAirForeground")
        return shared.operator()<WorldGenMustContainAirRule, TileLayer::Foreground>();
    if (*key == "worldGenMustContainSolidBackground")
        return shared.operator()<WorldGenMustContainSolidRule, TileLayer::Background>();
    if (*key == "worldGenMustContainAirBackground")
        return shared.operator()<WorldGenMustContainAirRule, TileLayer::Background>();
    if (*key == "allowOverdrawing")
        return shared.operator()<AllowOverdrawingRule>();
    if (*key == "ignorePartMaximumRule")
        return shared.operator()<IgnorePartMaximumRule>();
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
    if (auto logged = root.logger().error("Unknown dungeon rule: {}", *key); !logged)
        return std::unexpected(std::move(logged.error()));
    return std::optional<std::shared_ptr<Rule const>>();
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

template <typename MaterialBrush>
[[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException>
parse_material_brush(Json const& brush) {
    auto material = brush.get<String>(1);
    if (!material)
        return std::unexpected(std::move(material.error()));
    std::optional<String> mod;
    auto size = brush.size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (*size > 2) {
        auto name = brush.get<String>(2);
        if (!name)
            return std::unexpected(std::move(name.error()));
        mod = std::move(*name);
    }
    return std::make_shared<const MaterialBrush>(std::move(*material), std::move(mod), 0, 0,
                                                 DEFAULT_MATERIAL_COLOR_VARIANT);
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
parse_object_brush(Json const& brush) {
    auto object = brush.get<String>(1);
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto size = brush.size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    JsonObject settings;
    if (*size > 2) {
        auto s = brush.get<JsonObject>(2);
        if (!s)
            return std::unexpected(std::move(s.error()));
        settings = std::move(*s);
    }
    Star::Direction direction = Star::Direction::Left;
    if (auto d = settings.maybe("direction")) {
        auto name = d->as<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parsed = enum_value<DIRECTION_NAMES>(*name);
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
    auto variant = settings->opt<double>("variant");
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto configuredVariant = variant->value_or(0);
    if (!is_finite(configuredVariant) || configuredVariant < 0 || configuredVariant > 5 ||
        std::trunc(configuredVariant) != configuredVariant)
        return std::unexpected(
            DungeonException::format("Biome surface variant must be an integer in 0..5, got {}",
                                     configuredVariant));
    auto material = biome_material_for_variant(static_cast<std::int64_t>(configuredVariant));
    if (!material)
        return std::unexpected(std::move(material.error()));
    auto mod = settings->opt<String>("mod");
    if (!mod)
        return std::unexpected(std::move(mod.error()));
    return std::make_shared<const BiomeBrush>(*material, std::move(*mod));
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
parse_wire_brush(Json const& brush) {
    auto settings = brush.get(1);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto group = settings->get<String>("group");
    if (!group)
        return std::unexpected(std::move(group.error()));
    auto local = settings->get<bool>("local", true);
    if (!local)
        return std::unexpected(std::move(local.error()));
    return std::make_shared<const WireBrush>(*group, *local);
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
parse_item_brush(Json const& brush) {
    auto name = brush.get<String>(1);
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto item = ItemDescriptor::create(*name, 1, Json());
    if (!item)
        return std::unexpected(std::move(item.error()));
    return std::make_shared<const ItemBrush>(*item);
}

std::expected<std::shared_ptr<Brush const>, StarException> Brush::parse(Root& root,
                                                                        Json const& brush) {
    auto key = brush.get<String>(0);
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
        auto name = brush.get<String>(1);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto source = brush.get<bool>(2, false);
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
    auto options = brush.get<JsonArray>(1);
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
    writer.set_foreground_material(position, EMPTY_MATERIAL_ID, 0, DEFAULT_MATERIAL_COLOR_VARIANT);
    writer.set_background_material(position, EMPTY_MATERIAL_ID, 0, DEFAULT_MATERIAL_COLOR_VARIANT);
    writer.set_foreground_mod(position, NO_MOD_ID, 0);
    writer.set_background_mod(position, NO_MOD_ID, 0);
    return {};
}

FrontBrush::FrontBrush(String material, std::optional<String> mod, MaterialHue materialHue,
                       MaterialHue modHue, MaterialColorVariant colorVariant)
    : material_(std::move(material)),
      materialHue_(materialHue),
      colorVariant_(colorVariant),
      mod_(std::move(mod)),
      modHue_(modHue) {}

std::expected<void, StarException> FrontBrush::paint(Vec2I position, Phase phase,
                                                     DungeonGeneratorWriter& writer) const {
    if (phase != Phase::WallPhase)
        return {};
    auto database = writer.root().content().get<MaterialDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto material = (*database)->material_id(material_);
    if (!material)
        return std::unexpected(std::move(material.error()));
    ModId mod = NO_MOD_ID;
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
    writer.set_foreground_material(position, *material, materialHue_, colorVariant_);
    if (is_real_mod(mod))
        writer.set_foreground_mod(position, mod, modHue_);
    return {};
}

BackBrush::BackBrush(String material, std::optional<String> mod, MaterialHue materialHue,
                     MaterialHue modHue, MaterialColorVariant colorVariant)
    : material_(std::move(material)),
      materialHue_(materialHue),
      colorVariant_(colorVariant),
      mod_(std::move(mod)),
      modHue_(modHue) {}

std::expected<void, StarException> BackBrush::paint(Vec2I position, Phase phase,
                                                    DungeonGeneratorWriter& writer) const {
    if (phase != Phase::WallPhase)
        return {};
    auto database = writer.root().content().get<MaterialDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto material = (*database)->material_id(material_);
    if (!material)
        return std::unexpected(std::move(material.error()));
    ModId mod = NO_MOD_ID;
    if (mod_) {
        auto id = (*database)->mod_id(*mod_);
        if (!id)
            return std::unexpected(std::move(id.error()));
        mod = *id;
    }
    writer.set_background_material(position, *material, materialHue_, colorVariant_);
    if (is_real_mod(mod))
        writer.set_background_mod(position, mod, modHue_);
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
    auto map = brush.as<JsonObject>();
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
    auto hasSpecies = npc_.contains("species");
    if (!hasSpecies)
        return std::unexpected(std::move(hasSpecies.error()));
    if (*hasSpecies) {
        // Preserve comma-separated unquoted species and the original draw.
        auto species = npc_.get<String>("species");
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

DungeonIdBrush::DungeonIdBrush(DungeonId dungeonId) {
    dungeonId_ = dungeonId;
}

std::expected<void, StarException> DungeonIdBrush::paint(Vec2I position, Phase phase,
                                                         DungeonGeneratorWriter& writer) const {
    if (phase != Phase::DungeonIdPhase)
        return {};
    writer.set_dungeon_id(position, dungeonId_);
    return {};
}

SurfaceBrush::SurfaceBrush(MaterialId material, std::optional<String> mod)
    : material_(material),
      mod_(std::move(mod)) {}

std::expected<void, StarException> SurfaceBrush::paint(Vec2I position, Phase phase,
                                                       DungeonGeneratorWriter& writer) const {
    if (phase == Phase::WallPhase) {
        writer.set_foreground_material(position, material_, 0, DEFAULT_MATERIAL_COLOR_VARIANT);
        writer.set_background_material(position, material_, 0, DEFAULT_MATERIAL_COLOR_VARIANT);
    }
    if (phase == Phase::ModsPhase) {
        if (mod_) {
            auto database = writer.root().content().get<MaterialDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto mod = (*database)->mod_id(*mod_);
            if (!mod)
                return std::unexpected(std::move(mod.error()));
            writer.set_foreground_mod(position, *mod, 0);
        } else if (writer.needs_foreground_biome_mod(position)) {
            writer.set_foreground_mod(position, BIOME_MOD_ID, 0);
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
        writer.set_background_material(position, material_, 0, DEFAULT_MATERIAL_COLOR_VARIANT);
    }
    if (phase == Phase::ModsPhase) {
        if (mod_) {
            auto database = writer.root().content().get<MaterialDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto mod = (*database)->mod_id(*mod_);
            if (!mod)
                return std::unexpected(std::move(mod.error()));
            writer.set_background_mod(position, *mod, 0);
        } else if (writer.needs_background_biome_mod(position)) {
            writer.set_background_mod(position, BIOME_MOD_ID, 0);
        }
    }
    return {};
}

LiquidBrush::LiquidBrush(String const& liquidName, float quantity, bool source)
    : liquid_(liquidName),
      quantity_(quantity),
      source_(source) {}

std::expected<void, StarException> LiquidBrush::paint(Vec2I position, Phase phase,
                                                      DungeonGeneratorWriter& writer) const {
    auto database = writer.root().content().get<LiquidsDatabase>();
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
    writer.request_wire(position, wireGroup_, partLocal_);
    return {};
}

std::expected<void, StarException> PlayerStartBrush::paint(Vec2I position, Phase phase,
                                                           DungeonGeneratorWriter& writer) const {
    if (phase == Phase::NpcPhase)
        return writer.set_player_start(Vec2F(position));
    return {};
}

InvalidBrush::InvalidBrush(std::optional<String> nameHint) : nameHint_(std::move(nameHint)) {}

std::expected<void, StarException> InvalidBrush::paint(Vec2I, Phase,
                                                       DungeonGeneratorWriter& writer) const {
    if (nameHint_)
        return writer.root().logger().error("Invalid tile '{}'", *nameHint_);
    return writer.root().logger().error("Invalid tile");
}

std::expected<void, StarException> Tile::place(Vec2I position, Phase phase,
                                               DungeonGeneratorWriter& writer) const {
    for (auto const& brush : brushes) {
        if (auto result = brush->paint(position, phase, writer); !result)
            return result;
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

[[nodiscard]] std::expected<std::unique_ptr<PartReader>, StarException>
part_reader(Root& root, Json const& definition,
            std::optional<std::shared_ptr<ImageTileset const>> const& tileset,
            std::shared_ptr<TmxTilesets::Cache>& layouts) {
    auto def = definition.get("def");
    if (!def)
        return std::unexpected(std::move(def.error()));
    auto kind = def->get<String>(0);
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    std::unique_ptr<PartReader> reader;
    if (*kind == "image") {
        if (!tileset)
            return std::unexpected(DungeonException(
                "Dungeon parts designed in images require the 'tiles' key in the .dungeon file"));
        reader = std::make_unique<ImagePartReader>(root, *tileset);
    } else if (*kind == "tmx") {
        if (!layouts)
            layouts = std::make_shared<TmxTilesets::Cache>();
        reader = std::make_unique<TmxPartReader>(root, layouts);
    } else {
        return std::unexpected(DungeonException::format("Unknown dungeon part kind: {}", *kind));
    }
    return reader;
}

std::expected<std::shared_ptr<Part>, StarException>
Part::read_(Root& root, DungeonDefinition const& dungeon, Json const& part,
            std::unique_ptr<PartReader> reader) {
    auto result = std::shared_ptr<Part>(new Part(root));

    auto name = part.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result->name_ = std::move(*name);
    auto ruleJson = part.get("rules");
    if (!ruleJson)
        return std::unexpected(std::move(ruleJson.error()));
    auto rules = Rule::read_rules(root, *ruleJson);
    if (!rules)
        return std::unexpected(std::move(rules.error()));
    result->rules_ = std::move(*rules);
    auto chance = part.get<float>("chance", 1);
    if (!chance)
        return std::unexpected(std::move(chance.error()));
    result->chance_ = *chance <= 0 ? 0.0001f : *chance;
    auto mark = part.get<bool>("markDungeonId", true);
    if (!mark)
        return std::unexpected(std::move(mark.error()));
    result->markDungeonId_ = *mark;
    auto always = part.get<bool>("overrideAllowAlways", false);
    if (!always)
        return std::unexpected(std::move(always.error()));
    result->overrideAllowAlways_ = *always;
    auto minimum = part.opt<float>("minimumThreatLevel");
    if (!minimum)
        return std::unexpected(std::move(minimum.error()));
    result->minimumThreatLevel_ = *minimum;
    auto maximum = part.opt<float>("maximumThreatLevel");
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    result->maximumThreatLevel_ = *maximum;
    auto clear = part.get<bool>("clearAnchoredObjects", true);
    if (!clear)
        return std::unexpected(std::move(clear.error()));
    result->clearAnchoredObjects_ = *clear;
    auto def = part.get("def");
    if (!def)
        return std::unexpected(std::move(def.error()));
    auto assetDefinitions = def->get(1);
    if (!assetDefinitions)
        return std::unexpected(std::move(assetDefinitions.error()));
    if (assetDefinitions->type() == Json::Type::String) {
        auto asset = assetDefinitions->as<String>();
        if (!asset)
            return std::unexpected(std::move(asset.error()));
        if (auto loaded = reader->read_asset(AssetPath::relative_to(dungeon.directory(), *asset));
            !loaded)
            return std::unexpected(std::move(loaded.error()));
    } else {
        auto assets = assetDefinitions->iterate_array();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        for (auto const& definition : *assets) {
            auto asset = definition.as<String>();
            if (!asset)
                return std::unexpected(std::move(asset.error()));
            if (auto loaded =
                    reader->read_asset(AssetPath::relative_to(dungeon.directory(), *asset));
                !loaded)
                return std::unexpected(std::move(loaded.error()));
        }
    }
    result->reader_ = std::move(reader);
    result->size_ = result->reader_->size();
    if (!std::in_range<int>(result->size_.x()) || !std::in_range<int>(result->size_.y()))
        return std::unexpected(
            DungeonException("Dungeon part dimensions are outside the coordinate range"));
    return result;
}

String const& Part::name() const {
    return name_;
}

Vec2U Part::size() const {
    return size_;
}

Vec2I Part::anchor_point() const {
    return anchorPoint_;
}

float Part::chance() const {
    return chance_;
}

bool Part::mark_dungeon_id() const {
    return markDungeonId_;
}

std::optional<float> Part::minimum_threat_level() const {
    return minimumThreatLevel_;
}

std::optional<float> Part::maximum_threat_level() const {
    return maximumThreatLevel_;
}

bool Part::clear_anchored_objects() const {
    return clearAnchoredObjects_;
}

std::expected<int, StarException> Part::placement_level_constraint() const {
    if (placementAir_.y() < placementGround_.y())
        return std::unexpected(
            DungeonException::
                format("Invalid ground vs air contraint! Ground {} can't be above air {}"
                       " (try moving your 'require there be air here' anchors above any "
                       "other 'require there be (something) here' anchors.)",
                       placementGround_, placementAir_));
    return placementAir_.y();
}

bool Part::ignores_part_maximum() const {
    for (std::size_t i = 0; i < rules_.size(); i++)
        if (rules_[i]->ignore_part_maximum())
            return true;
    return false;
}

bool Part::allows_placement(int currentPlacementCount) const {
    for (std::size_t i = 0; i < rules_.size(); i++)
        if (!rules_[i]->allow_spawn_count(currentPlacementCount))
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

bool Part::check_part_combinations_allowed(StringMap<int> const& placementCounter) const {
    for (std::size_t i = 0; i < rules_.size(); i++)
        if (!rules_[i]->check_part_combinations_allowed(placementCounter))
            return false;
    return true;
}

std::expected<RectI, StarException> Part::placement_bounds(Vec2I origin) const {
    auto const max = WideTilePosition(origin) + WideTilePosition(size_);
    if (!tile_position_fits(max))
        return std::unexpected(
            DungeonException("Dungeon part bounds are outside the coordinate range"));
    if (!paintOrigins_.contains(origin))
        return std::unexpected(invalid_tile_position());
    return RectI(origin, Vec2I(max));
}

namespace {
constexpr int TRIAL_PADDING = WORLD_SECTOR_SIZE - 1;
static_assert(WORLD_SECTOR_SIZE + 6 <= 64);
}  // namespace

Part::AnchorLayout::AnchorLayout(RectI bounds, Vec2U worldSize, Vec2I position)
    : bounds_(bounds),
      worldSize_(worldSize),
      position_(position) {
    auto const extent = WideTilePosition(bounds.max()) - WideTilePosition(bounds.min());
    for (auto length : extent)
        if (length <= std::int64_t{2} * TRIAL_PADDING ||
            length > std::int64_t{3} * TRIAL_PADDING + 1)
            return;
    auto const owner = bounds.padded(-TRIAL_PADDING);
    if (!owner.belongs(position) || position.y() < 0 ||
        static_cast<unsigned>(position.y()) >= worldSize.y())
        return;

    // Six low zeroes let one shift select all seven owner rows, including
    // checks straddling the bottom border of a clipped sector.
    ownerRows_ = ((std::uint64_t{1} << owner.height()) - 1) << 6;
    // Limits on part-local offsets relative to the lowest trial site.
    auto const first = std::int64_t{position.y()} - 3;
    floor_ = static_cast<int>(std::max(0, bounds.y_min()) - first);
    ceiling_ = static_cast<int>(std::min<std::int64_t>(worldSize.y(), bounds.y_max()) - first);
}

bool Part::AnchorLayout::matches(RectI const& bounds, Vec2U worldSize, Vec2I position,
                                 RectI const& owner) const {
    return ownerRows_ && bounds == bounds_ && worldSize == worldSize_ && position == position_ &&
           owner == bounds_.padded(-TRIAL_PADDING);
}

std::uint32_t Part::AnchorLayout::owner_lanes(Vec2I offset) const {
    auto const x = std::int64_t{position_.x()} + offset.x();
    if (!ownerRows_ || x < bounds_.x_min() + TRIAL_PADDING || x >= bounds_.x_max() - TRIAL_PADDING)
        return 0;
    auto const row = std::int64_t{position_.y()} + offset.y() - bounds_.y_min() - TRIAL_PADDING + 3;
    return row >= 0 && row < 64 ? (ownerRows_ >> row) & 0x7fu : 0;
}

std::uint32_t Part::AnchorLayout::footprints(Part const& part, std::uint32_t lanes,
                                             std::array<RectI, 7>& output) const {
    if (!ownerRows_ || part.tileBounds_.is_null())
        return 0;
    auto const origin = -WideTilePosition(part.anchorPoint_);
    auto const end = origin + WideTilePosition(part.size_);
    auto const min = origin + WideTilePosition(part.tileBounds_.min());
    auto const max = origin + WideTilePosition(part.tileBounds_.max()) + WideTilePosition{1, 1};
    // The nominal map and the event envelope must fit. Only actual events
    // participate in seam aliasing and in subsequent border admission.
    if (max.x() - min.x() > worldSize_.x() ||
        position_.x() + std::min({origin.x(), end.x() - 1, min.x()}) < bounds_.x_min() ||
        position_.x() + std::max(end.x(), max.x()) > bounds_.x_max())
        return 0;
    auto below = [](std::int64_t row) { return (1u << std::clamp<std::int64_t>(row, 0, 7)) - 1; };
    auto const bottom = floor_ - std::min(origin.y(), min.y());
    auto const top = ceiling_ - std::max(end.y(), max.y());
    lanes &= below(top + 1) & ~below(bottom);
    // The legacy last-tile check also applies to an empty nominal TMX layer.
    if (!part.size_.y())
        lanes &= ~below(std::int64_t{bounds_.y_min()} - position_.y() + 4 - end.y());
    for (auto remaining = lanes; remaining; remaining &= remaining - 1) {
        int const i = std::countr_zero(remaining);
        auto const site = WideTilePosition(position_) + WideTilePosition{0, i - 3};
        output[i] = RectI(Vec2I(site + min), Vec2I(site + max));
    }
    return lanes;
}

std::optional<RectI> Part::worldgen_footprint(Vec2I origin, PlacementScope const& scope,
                                              RectI const& placed) const {
    if (tileBounds_.is_null())
        return {};
    auto const base = WideTilePosition(origin);
    auto const min = base + WideTilePosition(tileBounds_.min());
    auto const max = base + WideTilePosition(tileBounds_.max()) + WideTilePosition{1, 1};
    // A nominal map can have empty margins, or events beyond any edge. Require
    // both to fit, but prepare only the region actually read or painted.
    Rect<std::int64_t> const bounds(scope.bounds);
    auto const end = base + WideTilePosition(size_);
    if (!bounds.contains(base) || !bounds.contains(end) || !bounds.contains(min) ||
        !bounds.contains(max) || std::min(base.y(), min.y()) < 0 ||
        std::max(end.y(), max.y()) > scope.worldSize.y())
        return {};
    RectI const footprint{Vec2I(min), Vec2I(max)};
    // Keep one lift of the whole assembly on a cylinder: raw coordinates are
    // the keys used for part collisions, while the world wraps them on flush.
    auto const all = placed.combined(footprint);
    if (std::int64_t{all.x_max()} - all.x_min() > scope.worldSize.x())
        return {};
    return footprint;
}

namespace {

// Raw, unwrapped positions. Sparse blocks keep distant off-map Tiled layers
// independent of the nominal part size and the configured dungeon radius.
class OccupiedBlocks {
public:
    void add(Vec2I origin, std::span<Vec2I const> offsets) {
        cachedKey_ = NO_BLOCK;
        while (!offsets.empty()) {
            auto const first = origin + offsets.front();
            auto const key = block_(first);
            auto bits = bit_(first);
            offsets = offsets.subspan(1);
            while (!offsets.empty()) {
                auto const next = origin + offsets.front();
                if (block_(next) != key)
                    break;
                bits |= bit_(next);
                offsets = offsets.subspan(1);
            }
            blocks_[key] |= bits;
            bounds_.combine(key);
        }
    }

    bool overlaps(Vec2I origin, RectI const& offsets) const {
        auto const min = block_(origin + offsets.min());
        auto const max = block_(origin + offsets.max());
        return min.x() <= bounds_.x_max() && min.y() <= bounds_.y_max() &&
               max.x() >= bounds_.x_min() && max.y() >= bounds_.y_min();
    }

    bool contains(Vec2I position) {
        auto const key = block_(position);
        if (key != cachedKey_) {
            cachedKey_ = key;
            cachedBits_ = blocks_.value(key, 0);
        }
        return (cachedBits_ & bit_(position)) != 0;
    }

    void clear() {
        blocks_.clear();
        bounds_ = RectI::null();
        cachedKey_ = NO_BLOCK;
    }
private:
    static Vec2I block_(Vec2I pos) {
        return {pos.x() >> 3, pos.y() >> 3};
    }
    static std::uint64_t bit_(Vec2I pos) {
        return std::uint64_t{1} << ((pos.y() & 7) * 8 + (pos.x() & 7));
    }

    static constexpr Vec2I NO_BLOCK{std::numeric_limits<int>::max(), 0};
    Map<Vec2I, std::uint64_t> blocks_;
    RectI bounds_ = RectI::null();
    Vec2I cachedKey_ = NO_BLOCK;
    std::uint64_t cachedBits_ = 0;
};

}  // namespace

std::expected<bool, StarException> Part::collides_with_places(Vec2I pos,
                                                              Set<Vec2I> const& places) const {
    return collides_(pos, places);
}

template <typename Places>
std::expected<bool, StarException> Part::collides_(Vec2I pos, Places& places) const {
    generation::DetailScope profile(generation::Detail::Collision);
    if (overrideAllowAlways_)
        return true;
    if constexpr (std::same_as<Places, OccupiedBlocks>) {
        if (occupiedOffsets_.empty() ||
            (tileOrigins_.contains(pos) && !places.overlaps(pos, tileBounds_)))
            return false;
    }

    std::optional<Vec2I> collision;
    if (paintOrigins_.contains(pos)) {
        for (auto offset : occupiedOffsets_) {
            auto const position = pos + offset;
            if (places.contains(position)) {
                collision = position;
                break;
            }
        }
    } else {
        // Only edge origins need checked additions. Retain the first collision
        // even if a later offset would fall outside representable coordinates.
        for (auto offset : occupiedOffsets_) {
            auto const widePosition = WideTilePosition(pos) + WideTilePosition(offset);
            if (!tile_position_fits(widePosition))
                return std::unexpected(invalid_tile_position());
            auto const position = Vec2I(widePosition);
            if (places.contains(position)) {
                collision = position;
                break;
            }
        }
    }
    if (!collision)
        return false;
    if (auto logged = root().logger().debug("Tile collided with place at {}", *collision); !logged)
        return std::unexpected(std::move(logged.error()));
    return true;
}

std::expected<bool, StarException> Part::can_place(Vec2I pos,
                                                   DungeonGeneratorWriter& writer) const {
    return can_place_(pos, writer);
}

std::expected<bool, StarException> Part::can_place(Vec2I pos,
                                                   DungeonPlacementMap& placement) const {
    return can_place_(pos, placement);
}

std::uint32_t Part::filter_shifts(Vec2I first, std::uint32_t candidates,
                                  DungeonPlacementMap& placement) const {
    if (!candidates)
        return 0;

    // An off-map event can overflow only after an earlier event rejected a
    // lane. In that case let the scalar reader preserve short-circuit order.
    auto last = WideTilePosition(first) + WideTilePosition{0, std::bit_width(candidates) - 1};
    if (!tile_position_fits(last) || !tileOrigins_.contains(first) ||
        !tileOrigins_.contains(Vec2I(last)))
        return candidates;

    // Sparse constraints usually reject a whole band before we need to walk
    // the footprint. Brushless and repeated events remain in the exact plan.
    for (auto const& check : placementChecks_) {
        auto position = first + tileOffsets_[check.event];
        auto const& rule = check.requirement;
        using enum PlacementRequirement::Kind;
        if (rule.kind == Liquid || rule.kind == Dry) {
            std::uint32_t wet = 0;
            for (auto lanes = candidates; lanes; lanes &= lanes - 1) {
                int lane = std::countr_zero(lanes);
                auto liquid = placement.check_liquid(position + Vec2I{0, lane});
                // A prior collision or a winning shift may make this error
                // unreachable. Stop filtering; retry in original reader order.
                if (!liquid)
                    return candidates;
                if (*liquid)
                    wet |= 1u << lane;
            }
            candidates &= rule.kind == Liquid ? wet : ~wet;
        } else {
            auto rows = placement.rows(position, candidates);
            auto solid = rule.layer == TileLayer::Foreground ? rows.foreground : rows.background;
            candidates &= ~rows.dungeon & (rule.kind == Solid ? solid : ~solid);
        }
        if (!candidates)
            return 0;
    }

    // Even overrideAllowAlways parts must not overlap a previous dungeon.
    for (auto offset : occupiedOffsets_) {
        candidates &= ~placement.rows(first + offset, candidates).dungeon;
        if (!candidates)
            break;
    }
    return candidates;
}

template <typename Reader>
std::expected<bool, StarException> Part::can_place_(Vec2I pos, Reader& reader) const {
    generation::DetailScope profile(generation::Detail::Rules);
    if (overrideAllowAlways_)
        return true;
    bool const unchecked = tileOrigins_.contains(pos);
    auto check = placementChecks_.begin();
    for (std::size_t event = 0; event < tileOffsets_.size(); ++event) {
        auto offset = tileOffsets_[event];
        if (!unchecked && !tile_position_fits(WideTilePosition(pos) + WideTilePosition(offset)))
            return std::unexpected(invalid_tile_position());
        auto position = pos + offset;
        auto other = reader.other_dungeon_present(position);
        if (!other)
            return std::unexpected(std::move(other.error()));
        if (*other || position[1] < 0)
            return false;
        while (check != placementChecks_.end() && check->event == event) {
            auto allowed = check->requirement.matches(position, reader);
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            if (!*allowed)
                return false;
            ++check;
        }
    }
    return true;
}

std::expected<void, StarException> Part::place(Vec2I pos, Set<Vec2I> const& places,
                                               DungeonGeneratorWriter& writer) const {
    return place_(pos, places, writer);
}

template <typename Places>
std::expected<void, StarException> Part::place_(Vec2I pos, Places& places,
                                                DungeonGeneratorWriter& writer) const {
    generation::DetailScope profile(generation::Detail::Paint);
    auto const unchecked = paintOrigins_.contains(pos);
    for (auto phase : {Phase::ClearPhase, Phase::WallPhase, Phase::ModsPhase, Phase::ObjectPhase,
                       Phase::BiomeTreesPhase, Phase::BiomeItemsPhase, Phase::WirePhase,
                       Phase::ItemPhase, Phase::NpcPhase, Phase::DungeonIdPhase}) {
        // Edge origins still validate every offset in the first pass. An
        // earlier brush failure takes precedence over a later overflow.
        if (unchecked && !(paintPhases_ & phase_bit(phase)))
            continue;
        if (auto painted = unchecked ? place_phase_<false>(pos, phase, places, writer)
                                     : place_phase_<true>(pos, phase, places, writer);
            !painted)
            return painted;
    }
    return {};
}

std::expected<void, StarException> Part::for_each_tile(TileCallback const& callback) const {
    return reader_->for_each_tile(callback);
}

template <bool checkPosition, typename Places>
std::expected<void, StarException> Part::place_phase_(Vec2I pos, Phase phase, Places& places,
                                                      DungeonGeneratorWriter& writer) const {
    for (std::size_t i = 0; i < paintEvents_.size(); ++i) {
        auto const& event = paintEvents_[i];
        if constexpr (!checkPosition)
            if (!(event.phases & phase_bit(phase)))
                continue;
        auto const offset = modifiedOffsets_[i];
        Vec2I position;
        if constexpr (checkPosition) {
            auto const widePosition = WideTilePosition(pos) + WideTilePosition(offset);
            if (!tile_position_fits(widePosition))
                return std::unexpected(invalid_tile_position());
            position = Vec2I(widePosition);
        } else {
            position = pos + offset;
        }
        if (event.usesPlaces || !places.contains(position)) {
            auto painted = event.tile.get().place(position, phase, writer);
            if (!painted) {
                if (auto logged = root().logger().error("Error at map position {}:", offset);
                    !logged)
                    return logged;
                return std::unexpected(std::move(painted.error()));
            }
        }
    }
    return {};
}

std::expected<bool, StarException> Part::tile_uses_places_(Vec2I pos) const {
    bool result = false;
    if (auto visited = reader_->for_each_tile_at(pos,
                                                 [&result](Vec2I, Tile const& tile)
                                                     -> std::expected<bool, StarException> {
                                                     if (tile.uses_places()) {
                                                         result = true;
                                                         return true;
                                                     }
                                                     return false;
                                                 });
        !visited)
        return std::unexpected(std::move(visited.error()));
    return result;
}

Direction Part::pick_by_edge_(Vec2I position) const {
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

std::expected<Direction, StarException> Part::pick_by_neighbours_(Vec2I pos) const {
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
        auto near = tile_uses_places_(Vec2I(neighbour));
        if (!near)
            return std::unexpected(std::move(near.error()));
        if (*near) {
            auto const other = WideTilePosition(pos) - delta;
            if (!tile_position_fits(other))
                return direction;
            auto opposite = tile_uses_places_(Vec2I(other));
            if (!opposite)
                return std::unexpected(std::move(opposite.error()));
            if (!*opposite)
                return direction;
        }
    }
    return Direction::Unknown;
}

std::expected<void, StarException> Part::add_connector_(Vec2I position,
                                                        TileConnector const& connector) {
    auto direction = connector.direction;
    if (direction == Direction::Unknown) {
        auto picked = pick_by_neighbours_(position);
        if (!picked)
            return std::unexpected(std::move(picked.error()));
        direction = *picked;
    }
    if (direction == Direction::Unknown)
        direction = pick_by_edge_(position);
    connections_.push_back(std::make_shared<Connector>(*this, connector.value,
                                                       connector.forwardOnly, direction, position));
    return {};
}

std::expected<void, StarException> Part::report_connectors_() const {
    for (auto const& connection : connections_) {
        if (auto logged = root().logger().debug("Found connector on {} at {} group {} direction {}",
                                                name_, connection->offset(), connection->value(),
                                                static_cast<int>(connection->direction_));
            !logged)
            return logged;
    }
    return {};
}

std::expected<void, StarException> Part::scan_tiles_() {
    // Sum signed local coordinates exactly, including repeated or off-map
    // events, then divide once with the original truncation toward zero.
    __int128 occupiedX = 0;
    __int128 occupiedY = 0;
    auto const height = static_cast<int>(size_.y());
    int lowestAir = height;
    std::int64_t highestGround = -1;
    placementAir_ = {0, height};
    placementGround_ = {0, 0};
    int placementLiquid = 0;
    tileBounds_ = RectI::null();
    RectI paintBounds{Vec2I{}, Vec2I{}};

    auto visited = reader_->for_each_tile(
        [&](Vec2I pos, Tile const& tile) -> std::expected<bool, StarException> {
            if (tile.connector) {
                if (auto added = add_connector_(pos, *tile.connector); !added)
                    return std::unexpected(std::move(added.error()));
            }
            tileBounds_.combine(pos);
            if (tile.modifies_places()) {
                auto const usesPlaces = tile.uses_places();
                std::uint16_t phases = 0;
                for (auto const& brush : tile.brushes)
                    phases |= brush->paint_phases();
                paintPhases_ |= phases;
                modifiedOffsets_.push_back(pos);
                paintEvents_.push_back({std::cref(tile), phases, usesPlaces});
                paintBounds.combine(pos);
                if (usesPlaces) {
                    occupiedOffsets_.push_back(pos);
                    occupiedX += pos.x();
                    occupiedY += pos.y();
                }
            }

            auto const y = pos.y();
            for (auto const& rule : tile.rules) {
                auto requirement = rule->placement_requirement();
                if (!requirement)
                    continue;
                if (!overrideAllowAlways_)
                    placementChecks_.push_back({tileOffsets_.size(), *requirement});

                // Dry raises the placement level but never supports the anchor.
                using enum PlacementRequirement::Kind;
                switch (requirement->kind) {
                    case Air:
                        lowestAir = std::min(lowestAir, y);
                        if (y < placementAir_.y())
                            placementAir_ = pos;
                        break;
                    case Solid:
                        if (y > highestGround)
                            highestGround = y;
                        if (y > placementGround_.y())
                            placementGround_ = pos;
                        break;
                    case Liquid:
                        if (y > highestGround)
                            highestGround = y;
                        [[fallthrough]];
                    case Dry:
                        placementLiquid = std::max(placementLiquid, y);
                        break;
                }
            }
            if (!overrideAllowAlways_)
                tileOffsets_.push_back(pos);
            return false;
        });
    if (!visited)
        return std::unexpected(DungeonException(Star::format("Exception in connector {}", name_),
                                                ExceptionDiagnostic(visited.error())));

    tileOrigins_ = valid_part_origins(tileBounds_.combined(Vec2I{}));
    paintOrigins_ = valid_part_origins(paintBounds);
    placementGround_[1] = std::max(placementGround_.y(), placementLiquid);
    if (highestGround == -1)
        highestGround = static_cast<std::int64_t>(lowestAir) - 1;

    auto const count = occupiedOffsets_.size();
    auto const x = count ? static_cast<int>(occupiedX / count) : static_cast<int>(size_.x() / 2);
    std::int64_t y = count ? static_cast<int>(occupiedY / count) : static_cast<int>(size_.y() / 2);
    if (highestGround != -1)
        y = highestGround + 1;
    if (!std::in_range<int>(y))
        return std::unexpected(
            DungeonException("Dungeon part anchor is outside the coordinate range"));

    anchorPoint_ = {x, static_cast<int>(y)};
    compile_site_checks_();
    return {};
}

void Part::compile_site_checks_() {
    using enum SiteCheck::Kind;
    // Prefer the anchor column, then the two ends of each constraint's span.
    // At equal distance the highest support and lowest air bound the useful shifts.
    std::array<std::array<std::optional<Vec2I>, 5>, 3> probes;
    auto sample = [&](SiteCheck::Kind kind, Vec2I offset) {
        bool const support = kind == FrontSolid || kind == BackSolid;
        auto select = [&](std::size_t slot, auto distance, bool highest) {
            auto& best = probes[slot][std::to_underlying(kind)];
            auto rank = [&](Vec2I p) {
                return std::pair{distance(p), highest ? -std::int64_t{p.y()} : p.y()};
            };
            if (!best || rank(offset) < rank(*best))
                best = offset;
        };
        select(
            0,
            [&](Vec2I p) {
                if (kind == Clear)
                    return std::abs(std::int64_t{p.x()} - size_.x() / 2) +
                           std::abs(std::int64_t{p.y()} - size_.y() / 2);
                return std::abs(std::int64_t{p.x()} - anchorPoint_.x());
            },
            support);
        select(1, [](Vec2I p) { return p.x(); }, support);
        select(2, [](Vec2I p) { return -std::int64_t{p.x()}; }, support || kind == Clear);
    };

    for (auto const& check : placementChecks_) {
        auto const& rule = check.requirement;
        // A later rejection must not hide an error sampling the ocean template.
        if (rule.kind == PlacementRequirement::Kind::Liquid ||
            rule.kind == PlacementRequirement::Kind::Dry)
            break;
        bool const solid = rule.kind == PlacementRequirement::Kind::Solid;
        auto kind = rule.layer == TileLayer::Foreground ? (solid ? FrontSolid : FrontAir)
                                                        : (solid ? BackSolid : BackAir);
        sample(kind, tileOffsets_[check.event]);
    }
    // The owner checks all writes before any rules, including overdraw and overrides.
    for (auto offset : modifiedOffsets_)
        sample(Clear, offset);

    auto emit = [&](auto const& row, SiteCheck::Kind kind) {
        auto const& offset = row[std::to_underlying(kind)];
        if (!offset)
            return;
        for (auto const& previous : site_checks())
            if (previous.offset == *offset && (kind == Clear || previous.kind == kind))
                return;
        siteChecks_[siteCheckCount_++] = {*offset, kind};
    };
    for (auto const& row : probes)
        for (auto kind : {FrontSolid, FrontAir, BackSolid, BackAir})
            emit(row, kind);
    for (auto const& row : probes)
        emit(row, Clear);
}

Connector::Connector(Part const& part, String value, bool forwardOnly, Direction direction,
                     Vec2I offset)
    : value_(std::move(value)),
      forwardOnly_(forwardOnly),
      direction_(direction),
      offset_(offset),
      part_(part) {}

std::expected<bool, StarException>
Connector::accepts_direction_from(Connector const& connector) const {
    if (forwardOnly_)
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
    if constexpr (Star::DEBUG_ENABLED) {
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
                                               std::optional<int> terrainMarkingSurfaceLevel,
                                               std::optional<int> terrainSurfaceSpaceExtends)
    : root_(root),
      facade_(facade),
      terrainMarkingSurfaceLevel_(terrainMarkingSurfaceLevel),
      terrainSurfaceSpaceExtends_(terrainSurfaceSpaceExtends) {
    currentBounds_.set_min(
        Vec2I{std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max()});
    currentBounds_.set_max(
        Vec2I{std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::min()});
}

Vec2I DungeonGeneratorWriter::wrap_position(Vec2I const& pos) const {
    return facade_.get_world_geometry().xwrap(pos);
}

void DungeonGeneratorWriter::set_mark_dungeon_id(std::optional<DungeonId> dungeonId) {
    markDungeonId_ = dungeonId;
}

void DungeonGeneratorWriter::request_liquid(Vec2I const& pos, LiquidStore const& liquid) {
    pendingLiquids_[pos] = liquid;
}

void DungeonGeneratorWriter::set_liquid(Vec2I const& pos, LiquidStore const& liquid) {
    liquids_[pos] = liquid;
    mark_position(pos);
}

void DungeonGeneratorWriter::set_foreground_material(Vec2I const& position, MaterialId material,
                                                     MaterialHue hueshift,
                                                     MaterialColorVariant colorVariant) {
    foregroundMaterial_[position] = {material, hueshift, colorVariant};
    mark_position(position);
}

void DungeonGeneratorWriter::set_background_material(Vec2I const& position, MaterialId material,
                                                     MaterialHue hueshift,
                                                     MaterialColorVariant colorVariant) {
    backgroundMaterial_[position] = {material, hueshift, colorVariant};
    mark_position(position);
}

void DungeonGeneratorWriter::set_foreground_mod(Vec2I const& position, ModId mod,
                                                MaterialHue hueshift) {
    foregroundMod_[position] = {mod, hueshift};
    mark_position(position);
}

void DungeonGeneratorWriter::set_background_mod(Vec2I const& position, ModId mod,
                                                MaterialHue hueshift) {
    backgroundMod_[position] = {mod, hueshift};
    mark_position(position);
}

bool DungeonGeneratorWriter::needs_foreground_biome_mod(Vec2I const& position) const {
    auto material = foregroundMaterial_.find_ref(position);
    if (!material || !is_biome_material(material->get().material))
        return false;
    if (position.y() == std::numeric_limits<int>::max())
        return true;
    auto above = foregroundMaterial_.find_ref(Vec2I(position.x(), position.y() + 1));
    return !above || above->get().material == EMPTY_MATERIAL_ID;
}

bool DungeonGeneratorWriter::needs_background_biome_mod(Vec2I const& position) const {
    auto material = backgroundMaterial_.find_ref(position);
    if (!material || !is_biome_material(material->get().material))
        return false;
    if (position.y() == std::numeric_limits<int>::max())
        return true;
    Vec2I const abovePosition(position.x(), position.y() + 1);
    if (auto above = backgroundMaterial_.find_ref(abovePosition);
        above && above->get().material != EMPTY_MATERIAL_ID)
        return false;
    auto above = foregroundMaterial_.find_ref(abovePosition);
    return !above || above->get().material == EMPTY_MATERIAL_ID;
}

void DungeonGeneratorWriter::place_object(Vec2I const& pos, String const& objectType,
                                          Star::Direction direction, Json const& parameters) {
    objects_[pos] = {objectType, direction, parameters};
    mark_position(pos);
}

void DungeonGeneratorWriter::place_vehicle(Vec2F const& pos, String const& vehicleName,
                                           Json const& parameters) {
    vehicles_[pos] = std::make_pair(vehicleName, parameters);
    mark_position(pos);
}

void DungeonGeneratorWriter::place_surface_biome_items(Vec2I const& pos) {
    biomeItems_.insert(pos);
    mark_position(pos);
}

void DungeonGeneratorWriter::place_biome_tree(Vec2I const& pos) {
    biomeTrees_.insert(pos);
    mark_position(pos);
}

void DungeonGeneratorWriter::add_drop(Vec2F const& position, ItemDescriptor const& item) {
    drops_[position] = item;
    mark_position(position);
}

void DungeonGeneratorWriter::request_wire(Vec2I const& position, String const& wireGroup,
                                          bool partLocal) {
    if (partLocal)
        openLocalWires_[wireGroup].add(position);
    else
        globalWires_[wireGroup].add(position);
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
DungeonGeneratorWriter::set_player_start(Vec2F const& startPosition) {
    return facade_.set_player_start(startPosition);
}

std::expected<bool, StarException> DungeonGeneratorWriter::check_solid(Vec2I position,
                                                                       TileLayer layer) {
    if (terrainMarkingSurfaceLevel_)
        return position.y() < *terrainMarkingSurfaceLevel_;
    return facade_.check_solid(position, layer);
}

std::expected<bool, StarException> DungeonGeneratorWriter::check_open(Vec2I position,
                                                                      TileLayer layer) {
    if (terrainMarkingSurfaceLevel_)
        return position.y() >= *terrainMarkingSurfaceLevel_;
    return facade_.check_open(position, layer);
}

std::expected<bool, StarException> DungeonGeneratorWriter::check_liquid(Vec2I const& position) {
    return facade_.check_ocean_liquid(position);
}

std::expected<bool, StarException> DungeonGeneratorWriter::other_dungeon_present(Vec2I position) {
    auto id = facade_.get_dungeon_id_at(position);
    if (!id)
        return std::unexpected(std::move(id.error()));
    return *id != NO_DUNGEON_ID;
}

void DungeonGeneratorWriter::set_dungeon_id(Vec2I const& pos, DungeonId dungeonId) {
    dungeonIds_[pos] = dungeonId;
}

void DungeonGeneratorWriter::mark_position(Vec2F const& pos) {
    mark_position(Vec2I(pos.floor()));
}

void DungeonGeneratorWriter::mark_position(Vec2I const& pos) {
    currentBounds_.combine(pos);
    if (markDungeonId_)
        dungeonIds_[pos] = *markDungeonId_;
}

std::expected<void, StarException>
DungeonGeneratorWriter::clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions,
                                            bool clearAnchoredObjects) {
    return facade_.clear_tile_entities(bounds, positions, clearAnchoredObjects);
}

void DungeonGeneratorWriter::finish_part() {
    for (auto&& [group, positions] : openLocalWires_)
        localWires_.push_back(std::move(positions));
    openLocalWires_.clear();

    if (currentBounds_.x_min() > currentBounds_.x_max())
        return;
    boundingBoxes_.push_back(currentBounds_);
    currentBounds_.set_min(
        Vec2I{std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max()});
    currentBounds_.set_max(
        Vec2I{std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::min()});
}

std::expected<void, StarException> pressurize_liquids(Map<Vec2I, LiquidStore>& liquids) {
    Map<LiquidId, Set<Vec2I>> unpressurizedLiquids;
    for (auto const& [position, liquid] : liquids)
        unpressurizedLiquids[liquid.liquid].add(position);

    List<Vec2I> region;
    for (auto& [liquidId, unpressurized] : unpressurizedLiquids) {
        while (!unpressurized.empty()) {
            auto first = unpressurized.take_first();
            if (!first)
                return std::unexpected(std::move(first.error()));
            region.clear();
            region.push_back(*first);
            int highestY = (*first)[1];
            auto visit = [&](Vec2I const& pos) {
                if (unpressurized.remove(pos)) {
                    region.push_back(pos);
                    highestY = std::max(highestY, pos[1]);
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
                liquids[pos].pressure = static_cast<float>(1 + std::int64_t{highestY} - pos[1]);
        }
    }
    return {};
}

std::expected<void, StarException> DungeonGeneratorWriter::flush_liquids() {
    if (auto result = pressurize_liquids(pendingLiquids_); !result)
        return result;

    for (auto& p : pendingLiquids_)
        set_liquid(p.first, p.second);

    pendingLiquids_.clear();
    return {};
}

std::expected<List<RectI>, StarException> DungeonGeneratorWriter::flush() {
    generation::DetailScope profile(generation::Detail::Flush);
    auto geometry = facade_.get_world_geometry();
    auto displace = [&](Vec2I pos) -> Vec2I { return geometry.xwrap(pos); };
    auto displaceFloat = [&](Vec2F pos) -> Vec2F { return geometry.xwrap(pos); };

    PolyF::VertexList terrainBlendingVertices;
    PolyF::VertexList spaceBlendingVertices;
    for (auto const& bb : boundingBoxes_) {
        if (auto applied = facade_.mark_region(bb); !applied)
            return std::unexpected(std::move(applied.error()));

        if (terrainMarkingSurfaceLevel_) {
            // Mark the regions of the dungeon above the dungeon surface as needing
            // space, and the regions below the surface as needing terrain
            if (bb.y_min() < *terrainMarkingSurfaceLevel_) {
                RectI lower = bb;
                lower.set_y_max(std::min(lower.y_max(), *terrainMarkingSurfaceLevel_));
                auto min = Vec2F(lower.min());
                auto max = Vec2F(lower.max());
                terrainBlendingVertices.push_back(min);
                terrainBlendingVertices.emplace_back(max.x(), min.y());
                terrainBlendingVertices.emplace_back(min.x(), max.y());
                terrainBlendingVertices.push_back(max);
            }

            if (bb.y_max() > *terrainMarkingSurfaceLevel_) {
                auto lowerY = std::max(bb.y_min(), *terrainMarkingSurfaceLevel_);
                auto upperY = static_cast<float>(std::int64_t{bb.y_max()} +
                                                 terrainSurfaceSpaceExtends_.value_or(0));
                auto left = static_cast<float>(bb.x_min());
                auto right = static_cast<float>(bb.x_max());
                spaceBlendingVertices.emplace_back(left, static_cast<float>(lowerY));
                spaceBlendingVertices.emplace_back(right, static_cast<float>(lowerY));
                spaceBlendingVertices.emplace_back(left, upperY);
                spaceBlendingVertices.emplace_back(right, upperY);
            }
        }
    }

    profile.next(generation::Detail::Blend);
    if (!terrainBlendingVertices.empty())
        if (auto applied =
                facade_.mark_terrain(PolyF::convex_hull(std::move(terrainBlendingVertices)));
            !applied)
            return std::unexpected(std::move(applied.error()));
    if (!spaceBlendingVertices.empty())
        if (auto applied = facade_.mark_space(PolyF::convex_hull(std::move(spaceBlendingVertices)));
            !applied)
            return std::unexpected(std::move(applied.error()));

    profile.next(generation::Detail::Materials);
    DungeonGeneratorWorldFacade::TileLayers layers{backgroundMaterial_, foregroundMaterial_,
                                                   foregroundMod_, backgroundMod_};
    if (auto applied = facade_.write_materials(geometry, layers, TileLayer::Background); !applied)
        return std::unexpected(std::move(applied.error()));
    profile.next(generation::Detail::Foreground);
    if (auto applied = facade_.write_materials(geometry, layers, TileLayer::Foreground); !applied)
        return std::unexpected(std::move(applied.error()));
    profile.next(generation::Detail::Materials);
    if (auto applied = facade_.write_mods(geometry, layers); !applied)
        return std::unexpected(std::move(applied.error()));

    profile.next(generation::Detail::Objects);
    auto placementKey = [](Vec2I pos) {
        auto p = Vec2F(pos);
        return p.y() + p.x() / 1000.0f;
    };
    {
        // Keep the original map order for equal sort keys without looking up
        // every object again after sorting.
        List<decltype(objects_.begin())> placements;
        placements.reserve(objects_.size());
        for (auto iter = objects_.begin(); iter != objects_.end(); ++iter)
            placements.push_back(iter);
        sort_by_key(placements, [&](auto const& iter) { return placementKey(iter->first); });
        for (auto const& iter : placements) {
            auto const& [pos, object] = *iter;
            if (auto applied = facade_.place_object(displace(pos), object.objectName,
                                                    object.direction, object.parameters);
                !applied)
                return std::unexpected(std::move(applied.error()));
        }
    }

    profile.next(generation::Detail::Flush);
    for (auto const& [position, placement] : vehicles_) {
        auto const& [vehicleName, parameters] = placement;
        if (auto applied = facade_.place_vehicle(displaceFloat(position), vehicleName, parameters);
            !applied)
            return std::unexpected(std::move(applied.error()));
    }

    auto sortedPositions = List<Vec2I>::from(biomeTrees_);
    sort_by_key(sortedPositions, placementKey);
    for (auto pos : sortedPositions) {
        if (auto applied = facade_.place_biome_tree(pos); !applied)
            return std::unexpected(std::move(applied.error()));
    }

    sortedPositions.clear();
    sortedPositions.append_range(biomeItems_);
    sort_by_key(sortedPositions, placementKey);
    for (auto pos : sortedPositions) {
        if (auto applied = facade_.place_surface_biome_items(pos); !applied)
            return std::unexpected(std::move(applied.error()));
    }

    profile.next(generation::Detail::Actors);
    for (auto& npc : npcs_) {
        if (auto applied = facade_.spawn_npc(displaceFloat(npc.first), npc.second); !applied)
            return std::unexpected(std::move(applied.error()));
    }

    profile.next(generation::Detail::Flush);
    for (auto& stagehand : stagehands_) {
        if (auto applied =
                facade_.spawn_stagehand(displaceFloat(stagehand.first), stagehand.second);
            !applied)
            return std::unexpected(std::move(applied.error()));
    }

    profile.next(generation::Detail::Wiring);
    auto connect = [&](Set<Vec2I> const& wires) {
        sortedPositions.clear();
        sortedPositions.reserve(wires.size());
        for (auto pos : wires)
            sortedPositions.push_back(displace(pos));
        return facade_.connect_wire_group(sortedPositions);
    };
    for (auto const& [name, wires] : globalWires_)
        if (auto applied = connect(wires); !applied)
            return std::unexpected(std::move(applied.error()));
    for (auto const& wires : localWires_)
        if (auto applied = connect(wires); !applied)
            return std::unexpected(std::move(applied.error()));

    profile.next(generation::Detail::Drops);
    for (auto iter = drops_.begin(); iter != drops_.end(); iter++)
        if (auto applied = facade_.add_drop(displaceFloat(iter->first), iter->second); !applied)
            return std::unexpected(std::move(applied.error()));

    profile.next(generation::Detail::Liquids);
    for (auto iter = liquids_.begin(); iter != liquids_.end(); iter++)
        if (auto applied = facade_.set_liquid(displace(iter->first), iter->second); !applied)
            return std::unexpected(std::move(applied.error()));

    profile.next(generation::Detail::TileIds);
    if (auto applied = facade_.write_dungeon_ids(dungeonIds_); !applied)
        return std::unexpected(std::move(applied.error()));
    return std::move(boundingBoxes_);
}

void DungeonGeneratorWriter::reset() {
    currentBounds_.set_min(
        Vec2I{std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max()});
    currentBounds_.set_max(
        Vec2I{std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::min()});

    pendingLiquids_.clear();
    foregroundMaterial_.clear();
    backgroundMaterial_.clear();
    foregroundMod_.clear();
    backgroundMod_.clear();
    objects_.clear();
    vehicles_.clear();
    biomeTrees_.clear();
    biomeItems_.clear();
    drops_.clear();
    npcs_.clear();
    stagehands_.clear();
    dungeonIds_.clear();
    liquids_.clear();
    globalWires_.clear();
    localWires_.clear();
    openLocalWires_.clear();
    markDungeonId_.reset();
    boundingBoxes_.clear();
}
}  // namespace dungeon

struct DungeonLayouts {
    std::shared_ptr<dungeon::TmxTilesets::Cache> index =
        std::make_shared<dungeon::TmxTilesets::Cache>();
};

// Only the catalog and generators see a pending plan. Its published part map
// never changes shape, and a selected part remains alive through any eviction.
struct DungeonPlan {
    struct Spec {
        String name;
        Json source;
        std::optional<float> minimum, maximum;
    };

    std::shared_ptr<DungeonDefinition> definition;
    std::shared_ptr<dungeon::TmxTilesets::Cache> layouts;
    std::optional<Json> palette;
    std::optional<std::shared_ptr<dungeon::ImageTileset const>> tileset;
    List<Spec> specs;
    List<std::size_t> anchors;
    std::mutex mutex;
    std::size_t loaded{};
    std::atomic<bool> complete{false};

    static std::expected<std::shared_ptr<DungeonPlan>, StarException>
    parse(Root& root, JsonObject const& definition, String const& directory);

    std::expected<void, StarException> demand(ContentSnapshot const& content,
                                              std::optional<std::size_t> index = {}) {
        if (complete.load(std::memory_order_acquire))
            return {};
        if (index) {
            std::lock_guard lock(mutex);
            if (definition->parts_.find(specs[*index].name)->second)
                return {};
        }
        auto binding = content.bind();
        auto owner = content.get<DungeonDefinitions>();
        if (!owner)
            return std::unexpected(std::move(owner.error()));
        auto reads = definition->root().content().observe(**owner);
        return load(index);
    }

    // A null selection requests the whole connector graph, in declaration order.
    std::expected<void, StarException> load(std::optional<std::size_t> selection = {}) {
        if (complete.load(std::memory_order_acquire))
            return {};
        std::lock_guard lock(mutex);
        if (complete.load(std::memory_order_relaxed))
            return {};
        auto& root = definition->root();
        if (palette) {
            auto parsed = dungeon::ImageTileset::create(root, *palette);
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            tileset = std::move(*parsed);
            palette.reset();
        }
        auto failure = [&](Spec const& spec, StarException const& error) {
            return std::unexpected(
                DungeonException(Star::format("Loading part '{}' of dungeon '{}' in '{}'",
                                              spec.name, definition->name_, definition->directory_),
                                 ExceptionDiagnostic(error)));
        };
        // Asset readers construct seeded brushes. Keep that work on the owner;
        // only private geometry, connector and paint plans can run independently.
        struct Pending {
            Spec& spec;
            std::shared_ptr<dungeon::Part> part;
        };
        SmallList<Pending, 1> pending;
        auto prepare = [&](Spec& spec) -> std::expected<void, StarException> {
            if (definition->parts_.find(spec.name)->second)
                return {};
            auto reader = dungeon::part_reader(root, spec.source, tileset, layouts);
            if (!reader)
                return failure(spec, reader.error());
            auto part = dungeon::Part::read_(root, *definition, spec.source, std::move(*reader));
            if (!part)
                return failure(spec, part.error());
            pending.push_back({spec, std::move(*part)});
            return {};
        };
        std::expected<void, StarException> prepared;
        if (selection) {
            prepared = prepare(specs[*selection]);
        } else {
            pending.reserve(specs.size() - loaded);
            for (auto& spec : specs) {
                prepared = prepare(spec);
                if (!prepared)
                    break;
            }
        }
        if (!pending.empty()) {
            generation::DetailScope profile(generation::Detail::PartScan);
            if (pending.size() == 1) {
                auto& first = pending.front();
                if (auto scanned = first.part->scan_tiles_(); !scanned)
                    return failure(first.spec, scanned.error());
            } else {
                auto batches = root.simulation_batches().shared_world();
                struct Lane {
                    generation::Clock::duration work{};
                    std::size_t helpers{};
                };
                std::array<Lane, SimulationBatches::MAX_PARTITIONS> lanes{};
                bool const measure = generation::gDetails.has_value();
                auto scan = [&](std::size_t first, std::size_t end,
                                std::size_t slot) -> std::expected<void, StarException> {
                    auto start =
                        measure ? generation::Clock::now() : generation::Clock::time_point{};
                    for (auto i = first; i < end; ++i) {
                        auto& building = pending[i];
                        if (auto scanned = building.part->scan_tiles_(); !scanned)
                            return failure(building.spec, scanned.error());
                    }
                    if (measure) {
                        lanes[slot].work += generation::Clock::now() - start;
                        if (!generation::gDetails)
                            lanes[slot].helpers += end - first;
                    }
                    return {};
                };
                if (auto joined = batches.run_balanced(pending.size(), 1, scan); !joined)
                    return joined;
                if (measure) {
                    ++generation::gDetails->layoutGroups;
                    generation::gDetails->layoutParts += pending.size();
                    for (auto const& lane : lanes) {
                        generation::gDetails->layoutWork += lane.work;
                        generation::gDetails->helperParts += lane.helpers;
                    }
                }
            }
            for (auto& [spec, part] : pending) {
                if (auto logged = part->report_connectors_(); !logged)
                    return failure(spec, logged.error());
                definition->parts_.find(spec.name)->second = std::move(part);
                spec.source = Json();
                ++loaded;
            }
            if (generation::gDetails)
                generation::gDetails->compiledParts += pending.size();
        }
        if (!prepared)
            return prepared;
        if (loaded == specs.size()) {
            definition->compile_indexes_();
            layouts.reset();
            tileset.reset();
            complete.store(true, std::memory_order_release);
        }
        return {};
    }
};

DungeonDefinitions::DungeonDefinitions(Root& root)
    : root_(root),
      definitionCache_(DEFINITIONS_CACHE_SIZE),
      layouts_(std::make_shared<DungeonLayouts>()) {}

std::expected<std::shared_ptr<DungeonDefinitions>, StarException>
DungeonDefinitions::create(ResourceInputs<DungeonDefinitions> const& inputs, Root& root) {
    auto result = std::shared_ptr<DungeonDefinitions>(new DungeonDefinitions(root));
    auto const& assets = inputs.get<Assets>();
    auto files = assets.scan(".dungeon");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(*files); !queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& file : *files) {
        auto dungeon = assets.json(file);
        if (!dungeon)
            return std::unexpected(std::move(dungeon.error()));
        auto metadata = dungeon->get("metadata");
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto name = metadata->get<String>("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        result->paths_.insert(*name, file);
    }
    return result;
}

std::expected<std::shared_ptr<DungeonDefinition const>, StarException>
DungeonDefinitions::get(String const& name) const {
    auto plan = plan_(name);
    if (!plan)
        return std::unexpected(std::move(plan.error()));
    if (!(*plan)->complete.load(std::memory_order_acquire)) {
        auto reads = root_.content().observe(*this);
        if (auto done = (*plan)->load(); !done)
            return std::unexpected(std::move(done.error()));
    }
    return (*plan)->definition;
}

std::expected<JsonObject, StarException>
DungeonDefinitions::get_metadata(String const& name) const {
    auto plan = plan_(name);
    if (!plan)
        return std::unexpected(std::move(plan.error()));
    return (*plan)->definition->metadata();
}

std::expected<std::shared_ptr<DungeonPlan>, StarException>
DungeonDefinitions::plan_(String const& name) const {
    {
        std::lock_guard lock(cacheMutex_);
        if (auto cached = definitionCache_.find_ref(name))
            return cached->get();
    }
    auto found = paths_.find_ref(name);
    if (!found)
        return std::unexpected(DungeonException::format("Unknown dungeon: '{}'", name));
    auto result = read_plan_(found->get());
    if (!result)
        return result;
    std::lock_guard lock(cacheMutex_);
    if (auto cached = definitionCache_.find_ref(name))
        return cached->get();
    if (generation::gDetails)
        generation::gDetails->declaredParts += (*result)->specs.size();
    definitionCache_.insert_or_assign(name, *result);
    definitionCache_.set_capacity(DEFINITIONS_CACHE_SIZE);
    return result;
}

std::expected<std::shared_ptr<DungeonPlan>, StarException>
DungeonDefinitions::read_plan_(String const& path) const {
    generation::DetailScope profile(generation::Detail::Read);
    auto reads = root().content().observe(*this);
    auto load = [&]() -> std::expected<std::shared_ptr<DungeonPlan>, StarException> {
        auto assets = this->root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = [&] {
            generation::DetailScope timing(generation::Detail::DungeonJson);
            return (*assets)->json(path);
        }();
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto definition = json->object_ref();
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        return DungeonPlan::parse(root_, definition->get(), AssetPath::directory(path));
    };
    auto result = load();
    if (!result)
        return std::unexpected(DungeonException(Star::format("Error loading dungeon '{}'", path),
                                                ExceptionDiagnostic(result.error())));
    (*result)->layouts = layouts_->index;
    return result;
}

std::expected<void, StarException>
DungeonDefinitions::prefetch(std::span<String const> names) const {
    constexpr auto LIMIT = SimulationBatches::MAX_PARTITIONS;
    struct Request {
        String const& name;
        String const& path;
        std::shared_ptr<DungeonPlan> plan;
    };
    SmallList<Request, LIMIT> cold;
    {
        std::lock_guard lock(cacheMutex_);
        auto const free = definitionCache_.capacity() - definitionCache_.size();
        if (free < 2)
            return {};
        for (auto const& name : names) {
            if (std::as_const(definitionCache_).find_ref(name))
                continue;
            auto found = paths_.find_ref(name);
            if (found && std::ranges::none_of(cold, [&](auto const& r) { return r.name == name; }))
                cold.push_back({name, found->get(), {}});
            if (cold.size() == LIMIT || cold.size() == free)
                break;
        }
    }
    if (cold.size() < 2)
        return {};
    generation::DetailScope timing(generation::Detail::Prefetch);
    auto snapshot = root_.content().capture();
    std::array<generation::Clock::duration, LIMIT> work{};
    bool const measure = generation::gDetails.has_value();
    auto prepare = [&](std::size_t first, std::size_t last,
                       std::size_t slot) -> std::expected<void, StarException> {
        auto binding = snapshot.bind();
        auto start = measure ? generation::Clock::now() : generation::Clock::time_point{};
        for (auto i = first; i < last; ++i) {
            // A queued placement can disappear. Do not materialize brushes or
            // cache a failure before the owning trial actually requests it.
            if (auto ready = read_plan_(cold[i].path))
                cold[i].plan = std::move(*ready);
        }
        if (measure)
            work[slot] += generation::Clock::now() - start;
        return {};
    };
    auto batches = root_.simulation_batches().shared_world();
    if (auto joined = batches.run(cold.size(), 1, prepare); !joined)
        return joined;
    if (measure) {
        ++generation::gDetails->prefetchGroups;
        for (auto elapsed : work)
            generation::gDetails->prefetchWork += elapsed;
    }
    // Publish in trial order. Speculation must never evict seeded parts or
    // let worker completion order decide which draws are repeated later.
    std::lock_guard lock(cacheMutex_);
    for (auto& request : cold) {
        if (definitionCache_.size() == definitionCache_.capacity())
            break;
        if (!request.plan || std::as_const(definitionCache_).find_ref(request.name))
            continue;
        if (measure) {
            ++generation::gDetails->prefetched;
            generation::gDetails->declaredParts += request.plan->specs.size();
        }
        definitionCache_.insert_or_assign(request.name, std::move(request.plan));
    }
    return {};
}

std::expected<std::shared_ptr<DungeonDefinition>, StarException>
DungeonDefinition::create(Root& root, JsonObject const& definition, String const& directory) {
    auto plan = DungeonPlan::parse(root, definition, directory);
    if (!plan)
        return std::unexpected(std::move(plan.error()));
    if (auto done = (*plan)->load(); !done)
        return std::unexpected(std::move(done.error()));
    return (*plan)->definition;
}

std::expected<std::shared_ptr<DungeonPlan>, StarException>
DungeonPlan::parse(Root& root, JsonObject const& definition, String const& directory) {
    generation::DetailScope profile(generation::Detail::Parse);
    auto result = std::shared_ptr<DungeonDefinition>(new DungeonDefinition(root));
    result->directory_ = directory;
    auto metadataValue = definition.get("metadata");
    if (!metadataValue)
        return std::unexpected(std::move(metadataValue.error()));
    Json const& metadataJson = metadataValue->get();
    auto metadata = metadataJson.as<JsonObject>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    result->metadata_ = std::move(*metadata);
    auto name = metadataJson.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result->name_ = std::move(*name);
    auto displayName = result->metadata_.value("displayName", "").as<String>();
    if (!displayName)
        return std::unexpected(std::move(displayName.error()));
    result->displayName_ = std::move(*displayName);
    auto species = metadataJson.get<String>("species");
    if (!species)
        return std::unexpected(std::move(species.error()));
    result->species_ = std::move(*species);
    auto protectedValue = result->metadata_.value("protected", false).as<bool>();
    if (!protectedValue)
        return std::unexpected(std::move(protectedValue.error()));
    result->isProtected_ = *protectedValue;
    if (auto ruleJson = result->metadata_.maybe("rules")) {
        auto rules = dungeon::Rule::read_rules(root, *ruleJson);
        if (!rules)
            return std::unexpected(std::move(rules.error()));
        result->rules_ = std::move(*rules);
    }
    auto radius = result->metadata_.value("maxRadius", 100).as<std::int64_t>();
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    if (!std::in_range<int>(*radius))
        return std::unexpected(DungeonException("Dungeon maxRadius is outside the integer range"));
    result->maxRadius_ = static_cast<int>(*radius);
    auto maxParts = result->metadata_.value("maxParts", 100).as<std::int64_t>();
    if (!maxParts)
        return std::unexpected(std::move(maxParts.error()));
    if (!std::in_range<int>(*maxParts))
        return std::unexpected(DungeonException("Dungeon maxParts is outside the integer range"));
    result->maxParts_ = static_cast<int>(*maxParts);
    auto freeSpace = result->metadata_.value("extendSurfaceFreeSpace", 0).as<std::int64_t>();
    if (!freeSpace)
        return std::unexpected(std::move(freeSpace.error()));
    if (!std::in_range<int>(*freeSpace))
        return std::unexpected(
            DungeonException("Dungeon extendSurfaceFreeSpace is outside the integer range"));
    result->extendSurfaceFreeSpace_ = static_cast<int>(*freeSpace);
    auto anchors = metadataJson.get<StringList>("anchor");
    if (!anchors)
        return std::unexpected(std::move(anchors.error()));
    result->anchors_ = std::move(*anchors);
    auto plan = std::make_shared<DungeonPlan>();
    plan->definition = result;
    plan->palette = definition.maybe("tiles");
    auto partsValue = definition.get("parts");
    if (!partsValue)
        return std::unexpected(std::move(partsValue.error()));
    auto parts = partsValue->get().iterate_array();
    if (!parts)
        return std::unexpected(std::move(parts.error()));
    StringMap<std::size_t> indices;
    for (auto const& partJson : *parts) {
        auto partName = partJson.get<String>("name");
        if (!partName)
            return std::unexpected(std::move(partName.error()));
        if (result->parts_.contains(*partName))
            return std::unexpected(
                DungeonException::format("Duplicate dungeon part name: {}", *partName));
        auto minimum = partJson.opt<float>("minimumThreatLevel");
        if (!minimum)
            return std::unexpected(std::move(minimum.error()));
        auto maximum = partJson.opt<float>("maximumThreatLevel");
        if (!maximum)
            return std::unexpected(std::move(maximum.error()));
        indices.insert(*partName, plan->specs.size());
        result->parts_.insert(*partName, std::shared_ptr<dungeon::Part const>{});
        plan->specs.push_back({std::move(*partName), partJson, *minimum, *maximum});
    }
    for (auto const& anchor : result->anchors_)
        plan->anchors.push_back(indices.value(anchor, plan->specs.size()));
    if (auto gravityJson = result->metadata_.maybe("gravity")) {
        auto gravity = gravityJson->as<float>();
        if (!gravity)
            return std::unexpected(std::move(gravity.error()));
        result->gravity_ = *gravity;
    }
    if (auto breathableJson = result->metadata_.maybe("breathable")) {
        auto breathable = breathableJson->as<bool>();
        if (!breathable)
            return std::unexpected(std::move(breathable.error()));
        result->breathable_ = *breathable;
    }
    return plan;
}

void DungeonDefinition::compile_indexes_() {
    // A common rejection is only safe once every possible anchor is known.
    using WidePosition = Vector<std::int64_t, 2>;
    for (auto const& name : anchors_) {
        auto found = parts_.find(name);
        if (found == parts_.end()) {
            commonSiteChecks_.clear();
            break;
        }
        auto const& anchor = *found->second;
        auto const origin = WidePosition(anchor.anchor_point());
        if (commonSiteChecks_.empty()) {
            for (auto check : anchor.site_checks()) {
                auto delta = WidePosition(check.offset) - origin;
                if (std::in_range<int>(delta.x()) && std::in_range<int>(delta.y()))
                    commonSiteChecks_.push_back({Vec2I(delta), check.kind});
            }
        } else {
            auto removed = std::ranges::remove_if(commonSiteChecks_, [&](auto const& check) {
                return std::ranges::none_of(anchor.site_checks(), [&](auto const& other) {
                    return other.kind == check.kind &&
                           WidePosition(other.offset) - origin == WidePosition(check.offset);
                });
            });
            commonSiteChecks_.erase(removed.begin(), removed.end());
        }
        if (commonSiteChecks_.empty())
            break;
    }
    // Iterate the completed part map, not the JSON list: bucket order is draw order.
    for (auto const& entry : parts_) {
        for (auto const& connection : entry.second->connections()) {
            if (connection->forwardOnly_)
                continue;
            auto& bucket = connectorsByValue_[connection->value()];
            auto const candidate = std::cref(*connection);
            bucket.all.push_back(candidate);
            if (connection->direction_ == dungeon::Direction::Any) {
                for (auto& direction : bucket.byDirection)
                    direction.push_back(candidate);
            } else {
                bucket.byDirection[std::to_underlying(connection->direction_)].push_back(candidate);
            }
        }
    }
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
    return displayName_;
}

bool DungeonDefinition::is_protected() const {
    return isProtected_;
}

std::optional<float> DungeonDefinition::gravity() const {
    return gravity_;
}

std::optional<bool> DungeonDefinition::breathable() const {
    return breathable_;
}

StringMap<std::shared_ptr<dungeon::Part const>> const& DungeonDefinition::parts() const {
    return parts_;
}

List<String> const& DungeonDefinition::anchors() const {
    return anchors_;
}

std::optional<Json> const& DungeonDefinition::opt_tileset() const {
    return tileset_;
}

int DungeonDefinition::max_parts() const {
    return maxParts_;
}

int DungeonDefinition::max_radius() const {
    return maxRadius_;
}

int DungeonDefinition::extend_surface_free_space() const {
    return extendSurfaceFreeSpace_;
}

DungeonGenerator::DungeonGenerator(Root& root, ContentSnapshot content,
                                   std::shared_ptr<DungeonPlan> plan, std::uint64_t seed,
                                   float threatLevel, std::optional<DungeonId> dungeonId)
    : root_(root),
      content_(std::move(content)),
      plan_(std::move(plan)),
      def_(plan_->definition),
      rand_(seed),
      threatLevel_(threatLevel),
      dungeonId_(dungeonId) {}

std::expected<DungeonGenerator, StarException>
DungeonGenerator::create(Root& root, String const& dungeonName, std::uint64_t seed,
                         float threatLevel, std::optional<DungeonId> dungeonId) {
    generation::DetailScope profile(generation::Detail::Lookup);
    auto content = root.content().capture();
    auto binding = content.bind();
    auto definitions = content.get<DungeonDefinitions>();
    if (!definitions)
        return std::unexpected(std::move(definitions.error()));
    auto plan = (*definitions)->plan_(dungeonName);
    if (!plan)
        return std::unexpected(std::move(plan.error()));
    return DungeonGenerator(root, content, std::move(*plan), seed, threatLevel, dungeonId);
}

std::expected<std::optional<DungeonBuildResult>, StarException>
DungeonGenerator::generate(DungeonGeneratorWorldFacade& facade, Vec2I position,
                           bool markSurfaceAndTerrain, bool forcePlacement) {
    generation::DetailScope profile(generation::Detail::Anchor);
    String name = def_->name();
    auto generate = [&]() -> std::expected<std::optional<DungeonBuildResult>, StarException> {
        dungeon::DungeonGeneratorWriter writer(root(), facade,
                                               markSurfaceAndTerrain ? position[1]
                                                                     : std::optional<int>(),
                                               def_->extend_surface_free_space());
        if (auto logged = forcePlacement
                              ? root().logger().debug("Forcing generation of dungeon {}", name)
                              : root().logger().debug("Generating dungeon {}", name);
            !logged)
            return std::unexpected(std::move(logged.error()));
        auto picked = pick_anchor();
        if (!picked)
            return std::unexpected(std::move(picked.error()));
        if (!*picked) {
            if (auto missing =
                    root().logger().error("No valid anchor piece found for dungeon {} at {}", name,
                                          position);
                !missing)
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
        if (!forcePlacement) {
            auto canPlace = anchor.can_place(pos, writer);
            if (!canPlace)
                return std::unexpected(std::move(canPlace.error()));
            if (!*canPlace) {
                if (auto failed =
                        root().logger().debug("Failed to place dungeon {} at {}", name, position);
                    !failed)
                    return std::unexpected(std::move(failed.error()));
                return {};
            }
        }
        if (auto placing = root().logger().info("Placing dungeon {} at {}", name, position);
            !placing)
            return std::unexpected(std::move(placing.error()));
        auto built = build_dungeon(anchor, pos, writer, forcePlacement);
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
DungeonGenerator::build_dungeon(dungeon::Part const& anchor, Vec2I basePos,
                                dungeon::DungeonGeneratorWriter& writer, bool forcePlacement,
                                std::optional<dungeon::PlacementScope> const& scope) {
    generation::DetailScope profile(generation::Detail::Assembly);
    // Connectors can name any part. Seal the complete graph before the
    // first observable facade call, never half way through painting.
    if (!anchor.connections().empty()) {
        if (auto graph = definition(); !graph)
            return std::unexpected(std::move(graph.error()));
    }
    writer.reset();

    struct Piece {
        std::reference_wrapper<dungeon::Part const> part;
        Vec2I position;
        RectI bounds;
    };
    SmallList<Piece, 1> pieces;
    RectI placed = RectI::null();
    StringMap<int> placementCounts;
    Set<Vec2I> modifiedTiles;
    dungeon::OccupiedBlocks preserveTiles;

    if (auto logged = root().logger().debug("Placing dungeon entrance at {}", basePos); !logged)
        return std::unexpected(std::move(logged.error()));

    auto paint = [&](dungeon::Part const& part, Vec2I placePos,
                     RectI const& partBounds) -> std::expected<void, StarException> {
        generation::DetailScope partProfile(generation::Detail::Clear);
        Set<Vec2I> clearPositions;
        for (auto offset : part.modified_offsets())
            clearPositions.insert(writer.wrap_position(placePos + offset));
        if (auto result = writer.clear_tile_entities(partBounds, clearPositions,
                                                     part.clear_anchored_objects());
            !result)
            return result;

        partProfile.next(generation::Detail::Part);
        if (part.mark_dungeon_id())
            writer.set_mark_dungeon_id(dungeonId_);
        else
            writer.set_mark_dungeon_id({});

        if (auto result = part.place_(placePos, preserveTiles, writer); !result)
            return result;
        writer.finish_part();
        for (auto offset : part.modified_offsets())
            modifiedTiles.insert(placePos + offset);
        return {};
    };

    auto preserve = [&](dungeon::Part const& part, Vec2I placePos) {
        preserveTiles.add(placePos, part.occupied_offsets());
    };
    auto accept = [&](dungeon::Part const& part, Vec2I placePos,
                      std::optional<RectI> footprint) -> std::expected<void, StarException> {
        if (scope) {
            placed.combine(*footprint);
        } else {
            // Arbitrary facades may observe each clear while probing later parts.
            auto bounds = part.placement_bounds(placePos);
            if (!bounds)
                return std::unexpected(std::move(bounds.error()));
            if (auto result = paint(part, placePos, *bounds); !result)
                return result;
            footprint = *bounds;
        }
        if (!pieces.empty() || !part.connections().empty())
            preserve(part, placePos);
        pieces.push_back(Piece{std::cref(part), placePos, *footprint});

        ++placementCounts[part.name()];

        return root().logger().debug("placed {}", part.name());
    };

    std::optional<RectI> anchorFootprint;
    if (scope) {
        anchorFootprint = anchor.worldgen_footprint(basePos, *scope, placed);
        if (!anchorFootprint)
            return std::unexpected(DungeonException("Invalid prepared dungeon anchor"));
    }
    if (auto placedAnchor = accept(anchor, basePos, anchorFootprint); !placedAnchor)
        return std::unexpected(std::move(placedAnchor.error()));

    auto const origin = WidePosition(basePos) + WidePosition(anchor.size()) / 2;
    Set<Vec2I> closedConnectors;
    dungeon::ConnectorCandidates options;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        auto const& parentPart = pieces[i].part.get();
        auto const parentPos = WidePosition(pieces[i].position);
        if (auto logged = root().logger().debug("Trying to add part {} at {} connectors: {}",
                                                parentPart.name(), parentPos,
                                                parentPart.connections().size());
            !logged)
            return std::unexpected(std::move(logged.error()));
        for (auto const& connector : parentPart.connections()) {
            auto const wideConnectorPos = parentPos + WidePosition(connector->offset());
            if (!is_dungeon_position(wideConnectorPos))
                continue;
            Vec2I const connectorPos(wideConnectorPos);
            if (closedConnectors.contains(connectorPos))
                continue;
            if (auto found = def_->find_connectable_parts(*connector, options); !found)
                return std::unexpected(std::move(found.error()));
            bool unitWeights = false;
            // Erase only rejected options, keeping the remaining draw order.
            for (std::size_t chosen; !options.empty();
                 options.erase(options.begin() + static_cast<std::ptrdiff_t>(chosen))) {
                chosen = dungeon::choose_option(options, rand_, unitWeights);
                auto const& option = options[chosen].get();
                auto const& optionPart = option.part();
                if (auto logged = root().logger().debug("Trying part {}", optionPart.name());
                    !logged)
                    return std::unexpected(std::move(logged.error()));
                auto const optionPos =
                    wideConnectorPos + WidePosition(option.position_adjustment());
                auto const widePartPos = optionPos - WidePosition(option.offset());
                if (!optionPart.ignores_part_maximum()) {
                    if (std::cmp_greater_equal(pieces.size(), def_->max_parts()))
                        continue;

                    if (!within_dungeon_radius(widePartPos - origin, def_->max_radius())) {
                        if (auto logged = root().logger().debug("out of range. {} ... {}",
                                                                widePartPos, origin);
                            !logged)
                            return std::unexpected(std::move(logged.error()));
                        continue;
                    }
                }
                auto const count = placementCounts.find(optionPart.name());
                if (!optionPart.allows_placement(count == placementCounts.end() ? 0
                                                                                : count->second)) {
                    if (auto logged = root().logger().debug("part failed in allowsPlacement");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (!optionPart.check_part_combinations_allowed(placementCounts)) {
                    if (auto logged =
                            root().logger().debug("part failed in checkPartCombinationsAllowed");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (!is_dungeon_position(widePartPos) || !is_dungeon_position(optionPos))
                    continue;
                Vec2I const partPos(widePartPos);
                std::optional<RectI> footprint;
                if (scope) {
                    footprint = optionPart.worldgen_footprint(partPos, *scope, placed);
                    if (!footprint)
                        continue;
                }
                auto collides = optionPart.collides_(partPos, preserveTiles);
                if (!collides)
                    return std::unexpected(std::move(collides.error()));
                if (*collides) {
                    if (auto logged = root().logger().debug("part failed in collidesWithPlaces");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (optionPart.minimum_threat_level() &&
                    threatLevel_ < *optionPart.minimum_threat_level()) {
                    if (auto logged = root().logger().debug("part failed in minimumThreatLevel");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (optionPart.maximum_threat_level() &&
                    threatLevel_ > *optionPart.maximum_threat_level()) {
                    if (auto logged = root().logger().debug("part failed in maximumThreatLevel");
                        !logged)
                        return std::unexpected(std::move(logged.error()));
                    continue;
                }
                if (scope) {
                    auto ready = scope->prepare(*footprint);
                    if (!ready)
                        return std::unexpected(std::move(ready.error()));
                    if (!*ready)
                        continue;
                }
                bool allowed = forcePlacement;
                if (!allowed) {
                    auto canPlace = optionPart.can_place(partPos, writer);
                    if (!canPlace)
                        return std::unexpected(std::move(canPlace.error()));
                    allowed = *canPlace;
                }
                if (allowed) {
                    if (auto accepted = accept(optionPart, partPos, footprint); !accepted)
                        return std::unexpected(std::move(accepted.error()));
                    closedConnectors.add(connectorPos);
                    closedConnectors.add(Vec2I(optionPos));
                    break;
                } else {
                    if (auto logged = root().logger().debug("part failed in canPlace"); !logged)
                        return std::unexpected(std::move(logged.error()));
                }
            }
        }
    }
    if (scope) {
        // No entity clear, spawn change, or brush draw until *all* probes have
        // succeeded. Replay the same accepted order and earlier-piece mask.
        preserveTiles.clear();
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (i)
                preserve(pieces[i - 1].part, pieces[i - 1].position);
            auto const& piece = pieces[i];
            if (auto result = paint(piece.part, piece.position, piece.bounds); !result)
                return std::unexpected(std::move(result.error()));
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
                              .modifiedTiles = std::move(modifiedTiles)};
}

std::expected<std::optional<std::reference_wrapper<dungeon::Part const>>, StarException>
DungeonGenerator::pick_anchor() {
    SmallList<std::size_t, 8> validAnchors;
    validAnchors.reserve(plan_->anchors.size());
    for (auto index : plan_->anchors) {
        if (index == plan_->specs.size())
            return std::unexpected(
                DungeonException::format("Missing anchor in dungeon '{}'", def_->name()));
        auto const& spec = plan_->specs[index];
        if ((!spec.minimum || threatLevel_ >= *spec.minimum) &&
            (!spec.maximum || threatLevel_ <= *spec.maximum))
            validAnchors.push_back(index);
    }
    if (validAnchors.empty())
        return {};
    auto selected = rand_.sample_ref(validAnchors);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto index = selected->get();
    if (auto made = plan_->demand(content_, index); !made)
        return std::unexpected(std::move(made.error()));
    return std::cref(*def_->parts().find(plan_->specs[index].name)->second);
}

std::expected<void, StarException>
DungeonDefinition::find_connectable_parts(dungeon::Connector const& connector,
                                          dungeon::ConnectorCandidates& result) const {
    result.clear();
    auto bucket = connectorsByValue_.find(connector.value());
    if (bucket == connectorsByValue_.end())
        return {};
    auto samePart = [](std::reference_wrapper<dungeon::Connector const> a,
                       std::reference_wrapper<dungeon::Connector const> b) {
        return &a.get().part() == &b.get().part();
    };
    auto const opposite = dungeon::flip_direction(connector.direction_);
    auto const& candidates = !opposite || *opposite == dungeon::Direction::Any
                                 ? bucket->second.all
                                 : bucket->second.byDirection[std::to_underlying(*opposite)];
    result.reserve(candidates.size());
    for (auto group : candidates | std::views::chunk_by(samePart)) {
        if (group.front().get().part().does_not_connect_to(connector.part()))
            continue;
        for (auto connection : group) {
            // An unresolved external source is an error only when a
            // non-wildcard candidate passes the part rules.
            if (!opposite) {
                auto matches = connection.get().accepts_direction_from(connector);
                if (!matches)
                    return std::unexpected(std::move(matches.error()));
                if (!*matches)
                    continue;
            }
            result.push_back(connection);
        }
    }
    return {};
}

std::expected<std::reference_wrapper<DungeonDefinition const>, StarException>
DungeonGenerator::definition() const {
    if (auto made = plan_->demand(content_); !made)
        return std::unexpected(std::move(made.error()));
    return std::cref(*def_);
}

std::span<dungeon::Part::SiteCheck const> DungeonGenerator::common_site_checks() const {
    if (!plan_->complete.load(std::memory_order_acquire))
        return {};
    return def_->common_site_checks();
}

}  // namespace Star