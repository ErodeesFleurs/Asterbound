import star.json;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.casting;
import star.logging;
import star.listener;
import std;
import star.string;
import star.format;
import star.output_proxy;
import star.image;
import star.game_types;
import star.material_types;
import star.random;
import star.lexical_cast;
import star.lru_cache;
import star.set;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;
import star.tileset_database;

namespace Star {
namespace Tiled {
using namespace Dungeon;
extern std::expected<EnumMap<TileLayer>, StarException> const layer_names =
    EnumMap<TileLayer>::create({{TileLayer::Foreground, "front"}, {TileLayer::Background, "back"}});

Properties::Properties() : properties_(JsonObject{}) {}
Properties::Properties(Json const& json) : properties_(json) {}
Json Properties::to_json() const {
    return properties_;
}
std::expected<Properties, StarException> Properties::inherit(Json const& properties) const {
    return Properties(json_merge(properties, properties_));
}
std::expected<Properties, StarException> Properties::inherit(Properties const& properties) const {
    return Properties(json_merge(properties.properties_, properties_));
}
std::expected<bool, StarException> Properties::contains(String const& name) const {
    return properties_.contains(name);
}

// Unlike opt(), explicit presence must still reject a null string value.
template <typename T>
[[nodiscard]] std::expected<std::optional<T>, StarException>
present_property(Properties const& properties, String const& name) {
    auto present = properties.contains(name);
    if (!present)
        return std::unexpected(std::move(present.error()));
    if (!*present)
        return std::optional<T>{};
    auto value = properties.get<T>(name);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return std::optional<T>(std::move(*value));
}

[[nodiscard]] std::expected<TileLayer, StarException> property_layer(Properties const& properties) {
    auto value = properties.get<String>("layer");
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!layer_names)
        return std::unexpected(layer_names.error());
    auto layer = layer_names->get_left(*value);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    return layer->get();
}

[[nodiscard]] std::expected<std::optional<std::shared_ptr<Brush const>>, StarException>
get_clear_brush(bool value, Properties&) {
    if (value)
        return std::optional<std::shared_ptr<Brush const>>(std::make_shared<ClearBrush>());
    return std::optional<std::shared_ptr<Brush const>>{};
}

// lexical_cast keeps the initialized integer on full-token overflow. These
// settings must reject overflow instead of turning it into a valid zero.
[[nodiscard]] static std::expected<std::int64_t, StarException>
parse_integer_property(String const& text, std::string_view field) {
    auto const& bytes = text.utf8();
    std::int64_t value;
    auto end = bytes.data() + bytes.size();
    auto parsed = std::from_chars(bytes.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        return std::unexpected(
            lexical_cast_error(parsed.ec, bytes)
                .with_context(Star::format("Reading Tiled property '{}'", field)));
    return value;
}

[[nodiscard]] static std::expected<MaterialHue, StarException>
read_hue_property(Properties const& properties, String const& field) {
    auto degrees = properties.opt<float>(field);
    if (!degrees)
        return std::unexpected(std::move(degrees.error()));
    if (!*degrees)
        return MaterialHue{0};
    auto hue = material_hue_from_degrees(**degrees);
    if (!hue)
        return std::unexpected(
            std::move(hue.error())
                .with_context(Star::format("Reading Tiled property '{}'", field)));
    return hue;
}

template <typename MaterialBrush>
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_layer_brush(String const& name, Properties const& properties) {
    auto hue = read_hue_property(properties, "hueshift");
    if (!hue)
        return std::unexpected(std::move(hue.error()));
    auto settings = properties.to_json();
    auto color = settings.find("colorVariant");
    if (!color)
        return std::unexpected(std::move(color.error()));
    auto color_variant = default_material_color_variant;
    if (*color && !(*color)->get().is_null()) {
        auto text = (*color)->get().string_ptr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto raw = parse_integer_property(**text, "colorVariant");
        if (!raw)
            return std::unexpected(std::move(raw.error()));
        auto checked = checked_material_value<MaterialColorVariant>(*raw, "colorVariant");
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        color_variant = *checked;
    }
    auto mod = properties.opt<String>("mod");
    if (!mod)
        return std::unexpected(std::move(mod.error()));
    auto mod_hue = read_hue_property(properties, "modhueshift");
    if (!mod_hue)
        return std::unexpected(std::move(mod_hue.error()));
    return std::make_shared<MaterialBrush>(name, std::move(*mod), *hue, *mod_hue, color_variant);
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_material_brush(String const& name, Properties const& properties) {
    auto layer = property_layer(properties);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    if (*layer == TileLayer::Background)
        return get_layer_brush<BackBrush>(name, properties);
    return get_layer_brush<FrontBrush>(name, properties);
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_player_start_brush(String const&, Properties&) {
    return std::make_shared<PlayerStartBrush>();
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_object_brush(String const& name, Properties& properties) {
    Star::Direction direction = Star::Direction::Right;
    auto configured = present_property<String>(properties, "tilesetDirection");
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    if (*configured) {
        auto parsed = enum_value<direction_names>(**configured);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        direction = *parsed;
    }
    auto flip = properties.contains("flipX");
    if (!flip)
        return std::unexpected(std::move(flip.error()));
    if (*flip)
        direction = -direction;
    auto parameters = present_property<Json>(properties, "parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto configured_parameters = parameters->value_or(JsonObject{});
    if (configured_parameters.is_null())
        configured_parameters = JsonObject{};
    return std::make_shared<ObjectBrush>(name, direction, configured_parameters);
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_vehicle_brush(String const& name, Properties& properties) {
    auto parameters = present_property<Json>(properties, "parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return std::make_shared<VehicleBrush>(name, parameters->value_or(JsonObject{}));
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_wire_brush(String const& group, Properties& properties) {
    auto local = properties.opt<bool>("local");
    if (!local)
        return std::unexpected(std::move(local.error()));
    return std::make_shared<WireBrush>(group, local->value_or(true));
}
[[nodiscard]] std::expected<Json, StarException> get_seed(Properties& properties) {
    auto seed = properties.get<String>("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    if (*seed == "stable")
        return Json(*seed);
    auto value = lexical_cast<std::uint64_t>(*seed);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return Json(*value);
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_npc_brush(Root& root, String const& species, Properties& properties) {
    JsonObject brush{{"kind", "npc"}, {"species", species}};
    auto has_seed = properties.contains("seed");
    if (!has_seed)
        return std::unexpected(std::move(has_seed.error()));
    if (*has_seed) {
        auto seed = get_seed(properties);
        if (!seed)
            return std::unexpected(std::move(seed.error()));
        brush["seed"] = std::move(*seed);
    }
    auto type = present_property<String>(properties, "typeName");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type)
        brush["typeName"] = **type;
    auto parameters = properties.opt<Json>("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    brush["parameters"] = parameters->value_or(JsonObject{});
    auto result = NpcBrush::create(root, brush);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::move(*result);
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_monster_brush(Root& root, String const& type, Properties& properties) {
    JsonObject brush{{"kind", "monster"}, {"typeName", type}};
    auto has_seed = properties.contains("seed");
    if (!has_seed)
        return std::unexpected(std::move(has_seed.error()));
    if (*has_seed) {
        auto seed = get_seed(properties);
        if (!seed)
            return std::unexpected(std::move(seed.error()));
        brush["seed"] = std::move(*seed);
    }
    auto parameters = properties.opt<Json>("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    brush["parameters"] = parameters->value_or(JsonObject{});
    auto result = NpcBrush::create(root, brush);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::move(*result);
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_stagehand_brush(String const& type, Properties& properties) {
    auto parameters = properties.opt<Json>("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    Json configured = parameters->value_or(JsonObject{});
    auto broadcast = present_property<Json>(properties, "broadcastArea");
    if (!broadcast)
        return std::unexpected(std::move(broadcast.error()));
    if (*broadcast) {
        auto updated = configured.set("broadcastArea", **broadcast);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        configured = std::move(*updated);
    }
    if (type == "radiomessage") {
        auto message = present_property<Json>(properties, "radioMessage");
        if (!message)
            return std::unexpected(std::move(message.error()));
        if (*message) {
            auto updated = configured.set("radioMessage", **message);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            configured = std::move(*updated);
        }
    }
    return std::make_shared<StagehandBrush>(JsonObject{{"type", type}, {"parameters", configured}});
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_dungeon_id_brush(String const& value, Properties&) {
    return std::make_shared<DungeonIdBrush>(
        maybe_lexical_cast<DungeonId>(value).value_or(no_dungeon_id));
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_biome_items_brush(String const&, Properties&) {
    return std::make_shared<BiomeItemsBrush>();
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_biome_tree_brush(String const&, Properties&) {
    return std::make_shared<BiomeTreeBrush>();
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_item_brush(String const& name, Properties& properties) {
    auto count = properties.opt<std::size_t>("count");
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto parameters = properties.opt<Json>("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto item =
        ItemDescriptor::create(name, count->value_or(1), parameters->value_or(JsonObject{}));
    if (!item)
        return std::unexpected(std::move(item.error()));
    return std::make_shared<ItemBrush>(*item);
}
[[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException>
get_surface_brush(String const& variant_text, Properties& properties) {
    auto layer = property_layer(properties);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    auto mod = properties.opt<String>("mod");
    if (!mod)
        return std::unexpected(std::move(mod.error()));
    auto variant = variant_text.empty() ? std::expected<std::int64_t, StarException>(0)
                                        : parse_integer_property(variant_text, "surface");
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto material = biome_material_for_variant(*variant);
    if (!material)
        return std::unexpected(std::move(material.error()));
    if (*layer == TileLayer::Background)
        return std::make_shared<SurfaceBackgroundBrush>(*material, std::move(*mod));
    return std::make_shared<SurfaceBrush>(*material, std::move(*mod));
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_liquid_brush(String const& name, Properties& properties) {
    auto quantity = properties.opt<float>("quantity");
    if (!quantity)
        return std::unexpected(std::move(quantity.error()));
    auto source = properties.opt<bool>("source");
    if (!source)
        return std::unexpected(std::move(source.error()));
    return std::make_shared<LiquidBrush>(name, quantity->value_or(1.0f), source->value_or(false));
}
[[nodiscard]] std::expected<std::optional<std::shared_ptr<Brush const>>, StarException>
get_invalid_brush(bool invalid, Properties& properties) {
    if (!invalid)
        return std::optional<std::shared_ptr<Brush const>>{};
    auto name = properties.opt<String>("//name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    return std::optional<std::shared_ptr<Brush const>>(std::make_shared<InvalidBrush>(*name));
}
[[nodiscard]] std::expected<std::shared_ptr<Rule const>, StarException>
get_air_rule(String const&, Properties& properties) {
    auto layer = property_layer(properties);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    return std::make_shared<WorldGenMustContainAirRule>(*layer);
}
[[nodiscard]] std::expected<std::shared_ptr<Rule const>, StarException>
get_solid_rule(String const&, Properties& properties) {
    auto layer = property_layer(properties);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    return std::make_shared<WorldGenMustContainSolidRule>(*layer);
}
[[nodiscard]] std::expected<std::shared_ptr<Rule const>, StarException>
get_liquid_rule(String const&, Properties&) {
    return std::make_shared<WorldGenMustContainLiquidRule>();
}
[[nodiscard]] std::expected<std::shared_ptr<Rule const>, StarException>
get_not_liquid_rule(String const&, Properties&) {
    return std::make_shared<WorldGenMustNotContainLiquidRule>();
}
[[nodiscard]] std::expected<std::shared_ptr<Rule const>, StarException>
get_allow_overdrawing_rule(String const&, Properties&) {
    return std::make_shared<AllowOverdrawingRule>();
}

template <typename T>
class PropertyReader {
public:
    template <typename PropertyType, typename Getter>
    [[nodiscard]] std::expected<void, StarException>
    opt_read(List<T>& list, String const& name, Getter getter, Properties& properties) {
        auto value = properties.opt<PropertyType>(name);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value)
            return {};
        auto converted = getter(**value, properties);
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        if constexpr (std::is_same_v<typename decltype(converted)::value_type, std::optional<T>>) {
            if (*converted)
                list.push_back(std::move(**converted));
        } else {
            list.push_back(std::move(*converted));
        }
        return {};
    }
};

std::expected<std::shared_ptr<Tile>, StarException>
Tile::create(Root& root, Properties const& properties, TileLayer layer, bool flip_x) {
    auto result = std::shared_ptr<Tile>(new Tile(properties));
    auto initialized = result->init(root, layer, flip_x);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return result;
}
std::expected<void, StarException> Tile::init(Root& root, TileLayer layer, bool flip_x) {
    JsonObject computed;
    auto has_layer = properties.contains("layer");
    if (!has_layer)
        return std::unexpected(std::move(has_layer.error()));
    if (!*has_layer) {
        if (!layer_names)
            return std::unexpected(layer_names.error());
        auto name = layer_names->get_right(layer);
        if (!name)
            return std::unexpected(std::move(name.error()));
        computed["layer"] = name->get();
    } else {
        auto configured = property_layer(properties);
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        layer = *configured;
    }
    if (flip_x)
        computed["flipX"] = "true";
    if (layer == TileLayer::Background) {
        auto clear = properties.contains("clear");
        if (!clear)
            return std::unexpected(std::move(clear.error()));
        if (!*clear)
            computed["clear"] = "true";
    }
    auto inherited = properties.inherit(computed);
    if (!inherited)
        return std::unexpected(std::move(inherited.error()));
    properties = std::move(*inherited);
    PropertyReader<std::shared_ptr<Brush const>> br;
    auto clear = br.opt_read<bool>(brushes, "clear", get_clear_brush, properties);
    if (!clear)
        return std::unexpected(std::move(clear.error()));
    auto material = br.opt_read<String>(brushes, "material", get_material_brush, properties);
    if (!material)
        return std::unexpected(std::move(material.error()));
    auto front = br.opt_read<String>(brushes, "front", get_layer_brush<FrontBrush>, properties);
    if (!front)
        return std::unexpected(std::move(front.error()));
    auto back = br.opt_read<String>(brushes, "back", get_layer_brush<BackBrush>, properties);
    if (!back)
        return std::unexpected(std::move(back.error()));
    auto player = br.opt_read<String>(brushes, "playerstart", get_player_start_brush, properties);
    if (!player)
        return std::unexpected(std::move(player.error()));
    auto object = br.opt_read<String>(brushes, "object", get_object_brush, properties);
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto vehicle = br.opt_read<String>(brushes, "vehicle", get_vehicle_brush, properties);
    if (!vehicle)
        return std::unexpected(std::move(vehicle.error()));
    auto wire = br.opt_read<String>(brushes, "wire", get_wire_brush, properties);
    if (!wire)
        return std::unexpected(std::move(wire.error()));
    auto npc = br.opt_read<String>(brushes, "npc", std::bind_front(get_npc_brush, std::ref(root)),
                                   properties);
    if (!npc)
        return std::unexpected(std::move(npc.error()));
    auto monster =
        br.opt_read<String>(brushes, "monster", std::bind_front(get_monster_brush, std::ref(root)),
                            properties);
    if (!monster)
        return std::unexpected(std::move(monster.error()));
    auto stagehand = br.opt_read<String>(brushes, "stagehand", get_stagehand_brush, properties);
    if (!stagehand)
        return std::unexpected(std::move(stagehand.error()));
    auto dungeon_id = br.opt_read<String>(brushes, "dungeonid", get_dungeon_id_brush, properties);
    if (!dungeon_id)
        return std::unexpected(std::move(dungeon_id.error()));
    auto biome_items =
        br.opt_read<String>(brushes, "biomeitems", get_biome_items_brush, properties);
    if (!biome_items)
        return std::unexpected(std::move(biome_items.error()));
    auto biome_tree = br.opt_read<String>(brushes, "biometree", get_biome_tree_brush, properties);
    if (!biome_tree)
        return std::unexpected(std::move(biome_tree.error()));
    auto item = br.opt_read<String>(brushes, "item", get_item_brush, properties);
    if (!item)
        return std::unexpected(std::move(item.error()));
    auto surface = br.opt_read<String>(brushes, "surface", get_surface_brush, properties);
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    auto liquid = br.opt_read<String>(brushes, "liquid", get_liquid_brush, properties);
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    auto invalid = br.opt_read<bool>(brushes, "invalid", get_invalid_brush, properties);
    if (!invalid)
        return std::unexpected(std::move(invalid.error()));
    PropertyReader<std::shared_ptr<Rule const>> rr;
    auto air = rr.opt_read<String>(rules, "worldGenMustContainAir", get_air_rule, properties);
    if (!air)
        return std::unexpected(std::move(air.error()));
    auto solid = rr.opt_read<String>(rules, "worldGenMustContainSolid", get_solid_rule, properties);
    if (!solid)
        return std::unexpected(std::move(solid.error()));
    auto contains_liquid =
        rr.opt_read<String>(rules, "worldGenMustContainLiquid", get_liquid_rule, properties);
    if (!contains_liquid)
        return std::unexpected(std::move(contains_liquid.error()));
    auto not_liquid =
        rr.opt_read<String>(rules, "worldGenMustNotContainLiquid", get_not_liquid_rule, properties);
    if (!not_liquid)
        return std::unexpected(std::move(not_liquid.error()));
    auto overdraw =
        rr.opt_read<String>(rules, "allowOverdrawing", get_allow_overdrawing_rule, properties);
    if (!overdraw)
        return std::unexpected(std::move(overdraw.error()));
    auto name = properties.opt<String>("connector");
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (*name) {
        TileConnector configured;
        configured.value = **name;
        auto forward = properties.opt<bool>("connectForwardOnly");
        if (!forward)
            return std::unexpected(std::move(forward.error()));
        configured.forward_only = forward->value_or(false);
        auto direction = properties.opt<String>("connectDirection");
        if (!direction)
            return std::unexpected(std::move(direction.error()));
        if (*direction) {
            auto parsed = enum_value<dungeon_direction_names>(**direction);
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            configured.direction = *parsed;
        }
        connector = std::move(configured);
    }
    return {};
}

std::expected<std::shared_ptr<Tileset>, StarException> Tileset::create(Root& root,
                                                                       Json const& json) {
    auto result = std::shared_ptr<Tileset>(new Tileset);
    auto properties = json.opt("properties");
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    Properties defaults(properties->value_or(JsonObject{}));
    auto tile_properties = json.opt("tileproperties");
    if (!tile_properties)
        return std::unexpected(std::move(tile_properties.error()));
    auto count = json.get_int("tilecount");
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count < 0)
        return std::unexpected(StarException("Negative tile count in tileset"));
    result->tiles_back_.resize(*count);
    result->tiles_front_.resize(*count);
    auto entries = tile_properties->value_or(JsonObject{}).iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        auto index = lexical_cast<std::size_t>(entry.first);
        if (!index)
            return std::unexpected(std::move(index.error()));
        if (*index >= result->tiles_back_.size())
            return std::unexpected(StarException::format("Tile index {} exceeds tileset size {}",
                                                         *index, result->tiles_back_.size()));
        auto inherited = Properties(entry.second).inherit(defaults);
        if (!inherited)
            return std::unexpected(std::move(inherited.error()));
        auto back = Tile::create(root, *inherited, TileLayer::Background, false);
        if (!back)
            return std::unexpected(std::move(back.error()));
        result->tiles_back_[*index] = std::move(*back);
        auto front = Tile::create(root, *inherited, TileLayer::Foreground, false);
        if (!front)
            return std::unexpected(std::move(front.error()));
        result->tiles_front_[*index] = std::move(*front);
    }
    return result;
}
std::expected<std::shared_ptr<Tile const>, StarException> Tileset::get_tile(std::size_t id,
                                                                            TileLayer layer) const {
    auto const& values = tiles(layer);
    if (id >= values.size())
        return std::unexpected(
            StarException::format("Tile index {} exceeds tileset size {}", id, values.size()));
    return values[id];
}
std::size_t Tileset::size() const {
    if constexpr (Star::debug_enabled)
        Star::star_assert_failed((tiles_back_.size() == tiles_front_.size()));
    return tiles_back_.size();
}
List<std::shared_ptr<Tile const>> const& Tileset::tiles(TileLayer layer) const {
    if (layer == TileLayer::Background)
        return tiles_back_;
    if constexpr (Star::debug_enabled)
        Star::star_assert_failed((layer == TileLayer::Foreground));
    return tiles_front_;
}

std::expected<Json, StarException> PropertyConverter<Json>::to(String const& value) {
    auto parsed = Json::parse_json(value);
    if (!parsed) {
        if (parsed.error().is<JsonParsingException>())
            return std::unexpected(
                parsed.error().with_context("Error parsing Tiled property as Json"));
        return std::unexpected(std::move(parsed.error()));
    }
    return std::move(*parsed);
}
std::expected<String, StarException> PropertyConverter<Json>::from(Json const& value) {
    return value.repr();
}
std::expected<String, StarException> PropertyConverter<String>::to(String const& value) {
    return value;
}
std::expected<String, StarException> PropertyConverter<String>::from(String const& value) {
    return value;
}
}  // namespace Tiled

std::expected<std::shared_ptr<TilesetDatabase>, StarException> TilesetDatabase::create(Root& root) {
    return std::shared_ptr<TilesetDatabase>(new TilesetDatabase(root));
}
std::expected<std::shared_ptr<Tiled::Tileset const>, StarException>
TilesetDatabase::get(String const& path) const {
    std::lock_guard locker(cache_mutex_);
    auto result = tileset_cache_.get(path, [&database = *this](String const& path) {
        return database.read_tileset(path);
    });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->get();
}
std::expected<std::shared_ptr<Tiled::Tileset const>, StarException>
TilesetDatabase::read_tileset(String const& path) const {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json(path);
    if (!json)
        return std::unexpected(
            (*assets)->with_asset_context(std::move(json.error()), path, "Loading tileset"));
    auto result = Tiled::Tileset::create(root_, *json);
    if (!result)
        return std::unexpected(
            (*assets)->with_asset_context(std::move(result.error()), path, "Loading tileset"));
    return std::move(*result);
}
}  // namespace Star
