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
import star.resource_graph;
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
import star.content_runtime;
import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;
import star.generation_profile;
import star.tileset_database;

namespace Star {
namespace tiled {
using namespace dungeon;
Properties::Properties() : properties_(JsonObject{}) {}
Properties::Properties(Json json) : properties_(std::move(json)) {}
Properties Properties::inherit(Json const& defaults) const {
    // A null override inherits its base, even when that base is an empty object.
    if (properties_.type() == Json::Type::Object && defaults.type() == Json::Type::Object &&
        defaults.object_ref()->get().empty())
        return *this;
    return Properties(json_merge(defaults, properties_));
}
Properties Properties::inherit(Properties const& defaults) const {
    return inherit(defaults.properties_);
}
std::expected<bool, StarException> Properties::contains(String const& name) const {
    return properties_.contains(name);
}

// Unlike opt(), explicit presence must still reject a null string value.
template <typename T>
[[nodiscard]] std::expected<std::optional<T>, StarException>
present_property(Properties const& properties, String const& name) {
    return opt_property<T, false>(properties.json(), name);
}

// Share only immutable definitions without per-tile data or construction side effects.
template <typename Base, typename Definition, auto... args>
static std::shared_ptr<Base const> const& shared_definition() {
    static std::shared_ptr<Base const> const definition =
        std::make_shared<Definition const>(args...);
    return definition;
}

template <typename Base, typename Definition>
[[nodiscard]] static std::expected<std::shared_ptr<Base const>, StarException>
get_shared_definition(String const&, Properties const&) {
    return shared_definition<Base, Definition>();
}

[[nodiscard]] std::expected<std::optional<std::shared_ptr<Brush const>>, StarException>
get_clear_brush(bool value, Properties&) {
    if (value)
        return std::optional(shared_definition<Brush, ClearBrush>());
    return std::optional<std::shared_ptr<Brush const>>{};
}

// Unlike lexical_cast, reject full-token overflow instead of accepting it as zero.
template <std::integral Integer = std::int64_t>
[[nodiscard]] static std::expected<Integer, StarException>
parse_integer_property(String const& text, std::string_view field) {
    auto const& bytes = text.utf8();
    Integer value;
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

[[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException>
get_layer_brush(TileLayer layer, String const& name, Properties const& properties) {
    auto hue = read_hue_property(properties, "hueshift");
    if (!hue)
        return std::unexpected(std::move(hue.error()));
    auto color = properties.json().find("colorVariant");
    if (!color)
        return std::unexpected(std::move(color.error()));
    auto colorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
    if (*color && !(*color)->get().is_null()) {
        auto text = (*color)->get().string_ref();
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto raw = parse_integer_property(text->get(), "colorVariant");
        if (!raw)
            return std::unexpected(std::move(raw.error()));
        auto checked = checked_material_value<MaterialColorVariant>(*raw, "colorVariant");
        if (!checked)
            return std::unexpected(std::move(checked.error()));
        colorVariant = *checked;
    }
    auto mod = properties.opt<String>("mod");
    if (!mod)
        return std::unexpected(std::move(mod.error()));
    auto modHue = read_hue_property(properties, "modhueshift");
    if (!modHue)
        return std::unexpected(std::move(modHue.error()));
    if (layer == TileLayer::Background)
        return std::make_shared<BackBrush>(name, std::move(*mod), *hue, *modHue, colorVariant);
    return std::make_shared<FrontBrush>(name, std::move(*mod), *hue, *modHue, colorVariant);
}

static Json const& brush_parameters(std::optional<Json> const& configured) {
    static Json const empty = JsonObject{};
    return configured ? *configured : empty;
}

[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_object_brush(String const& name, Properties& properties) {
    Star::Direction direction = Star::Direction::Right;
    auto configured = present_property<String>(properties, "tilesetDirection");
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    if (*configured) {
        auto parsed = enum_value<DIRECTION_NAMES>(**configured);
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
    return std::make_shared<ObjectBrush>(name, direction, brush_parameters(*parameters));
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_vehicle_brush(String const& name, Properties& properties) {
    auto parameters = present_property<Json>(properties, "parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return std::make_shared<VehicleBrush>(name, brush_parameters(*parameters));
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_wire_brush(String const& group, Properties& properties) {
    auto local = properties.opt<bool>("local");
    if (!local)
        return std::unexpected(std::move(local.error()));
    return std::make_shared<WireBrush>(group, local->value_or(true));
}
[[nodiscard]] static std::expected<void, StarException>
read_spawn_seed(JsonObject& brush, Properties const& properties, bool& stableSeed) {
    auto field = properties.json().find("seed");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field)
        return {};
    auto seed = (*field)->get().string_ref();
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    if (seed->get() == "stable") {
        stableSeed = true;
        brush["seed"] = (*field)->get();
    } else {
        auto value = parse_integer_property<std::uint64_t>(seed->get(), "seed");
        if (!value)
            return std::unexpected(std::move(value.error()));
        brush["seed"] = *value;
    }
    return {};
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_npc_brush(Root& root, bool& stableSeed, String const& species, Properties& properties) {
    JsonObject brush{{"kind", "npc"}, {"species", species}};
    if (auto seed = read_spawn_seed(brush, properties, stableSeed); !seed)
        return std::unexpected(std::move(seed.error()));
    auto type = present_property<String>(properties, "typeName");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type)
        brush["typeName"] = **type;
    auto parameters = properties.opt<Json>("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    brush["parameters"] = brush_parameters(*parameters);
    auto result = NpcBrush::create(root, brush);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::move(*result);
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_monster_brush(Root& root, bool& stableSeed, String const& type, Properties& properties) {
    JsonObject brush{{"kind", "monster"}, {"typeName", type}};
    if (auto seed = read_spawn_seed(brush, properties, stableSeed); !seed)
        return std::unexpected(std::move(seed.error()));
    auto parameters = properties.opt<Json>("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    brush["parameters"] = brush_parameters(*parameters);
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
    Json configured = brush_parameters(*parameters);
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
        maybe_lexical_cast<DungeonId>(value).value_or(NO_DUNGEON_ID));
}
[[nodiscard]] std::expected<std::shared_ptr<Brush const>, StarException>
get_item_brush(String const& name, Properties& properties) {
    auto configured = properties.json().find("count");
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    std::size_t count = 1;
    if (*configured && !(*configured)->get().is_null()) {
        auto text = (*configured)->get().string_ref();
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto parsed = parse_integer_property<std::size_t>(text->get(), "count");
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        count = *parsed;
    }
    auto parameters = properties.opt<Json>("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto item = ItemDescriptor::create(name, count, brush_parameters(*parameters));
    if (!item)
        return std::unexpected(std::move(item.error()));
    return std::make_shared<ItemBrush>(*item);
}
[[nodiscard]] static std::expected<std::shared_ptr<Brush const>, StarException>
get_surface_brush(TileLayer layer, String const& variantText, Properties const& properties) {
    auto mod = properties.opt<String>("mod");
    if (!mod)
        return std::unexpected(std::move(mod.error()));
    auto variant = variantText.empty() ? std::expected<std::int64_t, StarException>(0)
                                       : parse_integer_property(variantText, "surface");
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto material = biome_material_for_variant(*variant);
    if (!material)
        return std::unexpected(std::move(material.error()));
    if (layer == TileLayer::Background)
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
template <typename Definition>
[[nodiscard]] static std::expected<std::shared_ptr<Rule const>, StarException>
get_layer_rule(TileLayer layer, String const&, Properties const&) {
    if (layer == TileLayer::Background)
        return shared_definition<Rule, Definition, TileLayer::Background>();
    return shared_definition<Rule, Definition, TileLayer::Foreground>();
}

template <typename T>
class PropertyReader {
public:
    PropertyReader(List<T>& list, Properties& properties) : list_(list), properties_(properties) {}

    // Chain with && to stop at the first error, before any later getter runs.
    template <typename PropertyType = String, typename Getter>
    [[nodiscard]] bool read(String const& name, Getter getter) {
        auto value = properties_.opt<PropertyType>(name);
        if (!value) {
            error_ = std::move(value.error());
            return false;
        }
        if (!*value)
            return true;
        auto converted = getter(**value, properties_);
        if (!converted) {
            error_ = std::move(converted.error());
            return false;
        }
        if constexpr (std::is_same_v<typename decltype(converted)::value_type, std::optional<T>>) {
            if (*converted)
                list_.push_back(std::move(**converted));
        } else {
            list_.push_back(std::move(*converted));
        }
        return true;
    }

    [[nodiscard]] std::unexpected<StarException> failure() {
        return std::unexpected(std::move(*error_));
    }
private:
    List<T>& list_;
    Properties& properties_;
    std::optional<StarException> error_;
};

std::expected<std::shared_ptr<Tile>, StarException>
Tile::create(Root& root, Properties const& properties, TileLayer layer, bool flipX) {
    auto result = std::make_shared<Tile>(Tile(properties));
    if (auto initialized = result->init_(root, layer, flipX); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return result;
}
std::expected<Tile::Reuse, StarException> Tile::init_(Root& root, TileLayer layer, bool flipX) {
    generation::DetailScope timer(generation::Detail::Brush);
    JsonObject computed;
    auto configuredLayer = present_property<String>(properties, "layer");
    if (!configuredLayer)
        return std::unexpected(std::move(configuredLayer.error()));
    if (*configuredLayer) {
        auto configured = enum_value<LAYER_NAMES>(**configuredLayer);
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        layer = *configured;
    } else {
        auto name = enum_name<LAYER_NAMES>(layer);
        if (!name)
            return std::unexpected(std::move(name.error()));
        computed["layer"] = *name;
    }
    if (flipX)
        computed["flipX"] = "true";
    auto reuse = *configuredLayer ? Reuse::Whole : Reuse::Definitions;
    if (layer == TileLayer::Background) {
        auto clear = properties.contains("clear");
        if (!clear)
            return std::unexpected(std::move(clear.error()));
        if (!*clear) {
            computed["clear"] = "true";
            if (!*configuredLayer)
                reuse = Reuse::SkipImplicitClear;
        }
    }
    if (!computed.empty())
        properties = properties.inherit(Json(std::move(computed)));

    // Only a present, non-null property invokes its getter. An explicit layer
    // overrides both callers; otherwise these definitions differ by layer.
    auto on_layer = [&](auto getter) {
        return [&, getter](String const& value, Properties const& props) {
            if (!*configuredLayer)
                reuse = Reuse::None;
            return getter(layer, value, props);
        };
    };
    bool stableSeed = false;
    auto spawn = [&](auto getter) {
        return std::bind_front(getter, std::ref(root), std::ref(stableSeed));
    };
    PropertyReader brushReader(brushes, properties);
    if (!(brushReader.read<bool>("clear", get_clear_brush) &&
          brushReader.read("material", on_layer(get_layer_brush)) &&
          brushReader.read("front", std::bind_front(get_layer_brush, TileLayer::Foreground)) &&
          brushReader.read("back", std::bind_front(get_layer_brush, TileLayer::Background)) &&
          brushReader.read("playerstart", get_shared_definition<Brush, PlayerStartBrush>) &&
          brushReader.read("object", get_object_brush) &&
          brushReader.read("vehicle", get_vehicle_brush) &&
          brushReader.read("wire", get_wire_brush) &&
          brushReader.read("npc", spawn(get_npc_brush)) &&
          brushReader.read("monster", spawn(get_monster_brush)) &&
          brushReader.read("stagehand", get_stagehand_brush) &&
          brushReader.read("dungeonid", get_dungeon_id_brush) &&
          brushReader.read("biomeitems", get_shared_definition<Brush, BiomeItemsBrush>) &&
          brushReader.read("biometree", get_shared_definition<Brush, BiomeTreeBrush>) &&
          brushReader.read("item", get_item_brush) &&
          brushReader.read("surface", on_layer(get_surface_brush)) &&
          brushReader.read("liquid", get_liquid_brush) &&
          brushReader.read<bool>("invalid", get_invalid_brush)))
        return brushReader.failure();

    PropertyReader ruleReader(rules, properties);
    if (!(ruleReader.read("worldGenMustContainAir",
                          on_layer(get_layer_rule<WorldGenMustContainAirRule>)) &&
          ruleReader.read("worldGenMustContainSolid",
                          on_layer(get_layer_rule<WorldGenMustContainSolidRule>)) &&
          ruleReader.read("worldGenMustContainLiquid",
                          get_shared_definition<Rule, WorldGenMustContainLiquidRule>) &&
          ruleReader.read("worldGenMustNotContainLiquid",
                          get_shared_definition<Rule, WorldGenMustNotContainLiquidRule>) &&
          ruleReader.read("allowOverdrawing", get_shared_definition<Rule, AllowOverdrawingRule>)))
        return ruleReader.failure();
    auto name = properties.opt<String>("connector");
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (*name) {
        TileConnector configured;
        configured.value = **name;
        auto forward = properties.opt<bool>("connectForwardOnly");
        if (!forward)
            return std::unexpected(std::move(forward.error()));
        configured.forwardOnly = forward->value_or(false);
        auto direction = properties.opt<String>("connectDirection");
        if (!direction)
            return std::unexpected(std::move(direction.error()));
        if (*direction) {
            auto parsed = enum_value<DUNGEON_DIRECTION_NAMES>(**direction);
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            configured.direction = *parsed;
        }
        connector = std::move(configured);
    }
    // Stable spawns draw from Root at construction, even for an explicit layer.
    return stableSeed ? Reuse::None : reuse;
}

std::expected<std::shared_ptr<Tileset>, StarException> Tileset::create(Root& root,
                                                                       Json const& json) {
    auto result = std::shared_ptr<Tileset>(new Tileset);
    auto properties = json.opt("properties");
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    auto defaults = std::move(*properties).value_or(JsonObject{});
    auto tileProperties = json.find("tileproperties");
    if (!tileProperties)
        return std::unexpected(std::move(tileProperties.error()));
    auto count = json.get<std::int64_t>("tilecount");
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count < 0)
        return std::unexpected(StarException("Negative tile count in tileset"));
    result->tilesBack_.resize(*count);
    result->tilesFront_.resize(*count);
    if (!*tileProperties || (*tileProperties)->get().is_null())
        return result;
    auto entries = (*tileProperties)->get().object_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : entries->get()) {
        auto index = parse_integer_property<std::size_t>(entry.first, "tileproperties index");
        if (!index)
            return std::unexpected(std::move(index.error()));
        if (*index >= result->tilesBack_.size())
            return std::unexpected(StarException::format("Tile index {} exceeds tileset size {}",
                                                         *index, result->tilesBack_.size()));
        auto inherited = Properties(entry.second).inherit(defaults);
        auto back = std::make_shared<Tile>(Tile(inherited));
        auto reuse = back->init_(root, TileLayer::Background, false);
        if (!reuse)
            return std::unexpected(std::move(reuse.error()));
        auto& foreground = result->tilesFront_[*index];
        if (*reuse == Tile::Reuse::None) {
            auto front = std::make_shared<Tile>(Tile(std::move(inherited)));
            if (auto parsed = front->init_(root, TileLayer::Foreground, false); !parsed)
                return std::unexpected(std::move(parsed.error()));
            foreground = std::move(front);
        } else {
            if (*reuse == Tile::Reuse::Whole) {
                foreground = back;
            } else {
                // TMX objects inherit these properties. Preserve the distinct
                // front defaults; only the implicit first Clear brush is absent.
                static Json const frontDefaults = JsonObject{{"layer", "front"}};
                auto front = std::make_shared<Tile>(Tile(inherited.inherit(frontDefaults)));
                auto first = back->brushes.begin();
                if (*reuse == Tile::Reuse::SkipImplicitClear)
                    ++first;
                front->brushes.assign(first, back->brushes.end());
                front->rules = back->rules;
                front->connector = back->connector;
                foreground = std::move(front);
            }
            if (generation::gDetails)
                ++generation::gDetails->tileReuses;
        }
        result->tilesBack_[*index] = std::move(back);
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
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed((tilesBack_.size() == tilesFront_.size()));
    return tilesBack_.size();
}
List<std::shared_ptr<Tile const>> const& Tileset::tiles(TileLayer layer) const {
    if (layer == TileLayer::Background)
        return tilesBack_;
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed((layer == TileLayer::Foreground));
    return tilesFront_;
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
}  // namespace tiled

std::expected<std::shared_ptr<TilesetDatabase>, StarException>
TilesetDatabase::create(ResourceInputs<TilesetDatabase> const& inputs, Root& root) {
    return std::shared_ptr<TilesetDatabase>(new TilesetDatabase(root, inputs.owner<Assets>()));
}
std::expected<std::shared_ptr<tiled::Tileset const>, StarException>
TilesetDatabase::get(String const& path) const {
    std::unique_lock lock(cacheMutex_);
    for (;;) {
        if (auto cached = tilesetCache_.find_ref(path))
            return cached->get();

        // A racing second build would consume another set of stable seeds.
        // Pin the successful value for waiters even if the LRU turns over.
        auto pending = std::ranges::find(loads_, path, &Load::path);
        if (pending == loads_.end())
            break;
        auto load = *pending;
        load->completed.wait(lock, [&] { return load->finished; });
        if (load->value)
            return load->value;
        // Failures aren't cached; the next request retries the read.
    }

    auto load = std::make_shared<Load>(path);
    loads_.push_back(load);
    lock.unlock();
    auto result = read_tileset_(path);
    lock.lock();
    if (result) {
        auto cached = tilesetCache_.get(path, [&](String const&) { return *result; });
        if (cached)
            load->value = cached->get();
        else
            result = std::unexpected(std::move(cached.error()));
    }
    std::erase(loads_, load);
    load->finished = true;
    lock.unlock();
    load->completed.notify_all();
    return result;
}
std::expected<std::shared_ptr<tiled::Tileset const>, StarException>
TilesetDatabase::read_tileset_(String const& path) const {
    generation::DetailScope timer(generation::Detail::Tileset);
    auto reads = root_.content().observe(*this);
    auto json = [&] {
        generation::DetailScope jsonTimer(generation::Detail::DungeonJson);
        return assets_->json(path);
    }();
    if (!json)
        return std::unexpected(
            assets_->with_asset_context(std::move(json.error()), path, "Loading tileset"));
    auto result = tiled::Tileset::create(root_, *json);
    if (!result)
        return std::unexpected(
            assets_->with_asset_context(std::move(result.error()), path, "Loading tileset"));
    return std::move(*result);
}
}  // namespace Star
