import star.json_extra;
import star.json;
import star.json_fields;
import star.poly;
import star.rect;
import star.vector;
import star.id_map;
import star.game_types;
import star.casting;
import star.strong_typedef;
import star.list;
import star.rpc_promise;
import star.bi_map;
import star.a_star;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.data_stream;
import star.image_processing;
import star.color;
import star.string;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.data_stream_devices;
import star.lexical_cast;
import star.periodic_function;
import star.audio;
import star.map;
import star.set;
import star.lua;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;

import star.utility_lua_bindings;

import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.damage_types;
import star.drawable;
import star.entity_rendering_types;
import star.animated_part_set;
import star.animation;
import star.particle;
import star.mixer;
import star.networked_animator;
import star.entity_rendering;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.aggressive_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.lua_components;
import star.lua_animation_component;
import star.lua_actor_movement_component;
import star.mobile_entity;
import star.actor_entity;
import star.effect_emitter;
import star.monster;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.resource_graph;
import star.rebuilder;

import star.monster_database;

import star.net_compatibility;
import star.byte_array;
import star.static_random;
import star.math_common;
namespace Star {
namespace {
std::expected<Json, StarException> checked_object(Json const& value) {
    auto object = value.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    return value;
}

template <std::unsigned_integral T>
requires(std::numeric_limits<T>::digits <= std::numeric_limits<double>::digits)
std::expected<T, StarException> read_unsigned_field(Json const& parameters, String const& key,
                                                    T fallback) {
    auto field = parameters.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (**field).get().is_null())
        return fallback;
    auto number = (**field).get().as<double>();
    if (!number)
        return std::unexpected(std::move(number.error()));
    if (!is_finite(*number) || *number < 0 || *number > std::numeric_limits<T>::max() ||
        std::trunc(*number) != *number)
        return std::unexpected(
            MonsterException(Star::format("Invalid unsigned integer for '{}'", key)));
    return static_cast<T>(*number);
}
}  // namespace

MonsterDatabase::MonsterDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, Root& root)
    : assets_(std::move(assets)),
      root_(root),
      monsterCache_(root.random()) {}

std::expected<std::shared_ptr<MonsterDatabase>, StarException>
MonsterDatabase::create(ResourceInputs<MonsterDatabase> const& inputs, Root& root) {
    auto const& assets = inputs.get<Assets>();
    auto database =
        std::make_shared<MonsterDatabase>(ConstructionKey{}, inputs.owner<Assets>(), root);
    auto rebuilder = Rebuilder::create(assets, root, "monster");
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    database->rebuilder_ = std::move(*rebuilder);
    auto initialized = database->initialize_(assets);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return database;
}

std::expected<void, StarException> MonsterDatabase::initialize_(Assets const& assets) {
    auto monsterTypes = assets.scan_extension("monstertype");
    if (!monsterTypes)
        return std::unexpected(std::move(monsterTypes.error()));
    auto monsterParts = assets.scan_extension("monsterpart");
    if (!monsterParts)
        return std::unexpected(std::move(monsterParts.error()));
    auto monsterSkills = assets.scan_extension("monsterskill");
    if (!monsterSkills)
        return std::unexpected(std::move(monsterSkills.error()));
    auto monsterColors = assets.scan_extension("monstercolors");
    if (!monsterColors)
        return std::unexpected(std::move(monsterColors.error()));

    for (auto const& files : {*monsterTypes, *monsterParts, *monsterSkills, *monsterColors}) {
        if (auto queued = assets.queue_jsons(files.get()); !queued)
            return std::unexpected(std::move(queued.error()));
    }

    for (auto const& assetFile : monsterTypes->get()) {
        auto const& file = assetFile.string();
        auto loaded = [&, self = std::ref(*this)]() -> std::expected<void, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto typeName = config->get<String>("type");
            if (!typeName)
                return std::unexpected(std::move(typeName.error()));
            if (self.get().monsterTypes_.contains(*typeName))
                return std::unexpected(
                    MonsterException(Star::format("Repeat monster type name '{}'", *typeName)));

            auto& monsterType = self.get().monsterTypes_[*typeName];
            monsterType.typeName = std::move(*typeName);
            monsterType.origin = assets.origin(file);
            using namespace json_fields;
            auto relativePath = [&](Json const& value) {
                return value.as<String>().transform(
                    [&](String const& path) { return AssetPath::relative_to(file, path); });
            };
            std::optional<String> partParametersPath;
            auto fields =
                read_fields(*config, optional("shortdescription", monsterType.shortDescription),
                            optional("description", monsterType.description),
                            required("categories", monsterType.categories),
                            required("parts", monsterType.partTypes),
                            required("animation", monsterType.animationConfigPath, relativePath),
                            defaulted("colors", monsterType.colors, "default"),
                            defaulted("reversed", monsterType.reversed, false),
                            if_present("dropPools", monsterType.dropPools),
                            if_present("baseParameters", monsterType.baseParameters),
                            if_present("partParameters", partParametersPath, relativePath));
            if (!fields)
                return std::unexpected(std::move(fields.error()));

            monsterType.animationOrigin = assets.origin(monsterType.animationConfigPath);
            if (partParametersPath) {
                auto partParameters = [&]() -> std::expected<void, StarException> {
                    auto source = assets.json(*partParametersPath);
                    if (!source)
                        return std::unexpected(std::move(source.error()));
                    return read_fields(std::move(*source),
                                       required("partParameterDescription",
                                                monsterType.partParameterDescription,
                                                checked_object),
                                       required("partParameters",
                                                monsterType.partParameterOverrides,
                                                checked_object));
                }();
                if (!partParameters)
                    return std::unexpected(
                        assets.with_asset_context(std::move(partParameters.error()),
                                                  *partParametersPath,
                                                  "Loading monster part parameters"));
            } else {
                // Older .monstertype files define the merge rules inline.
                auto description =
                    read_fields(*config, defaulted("partParameterDescription",
                                                   monsterType.partParameterDescription,
                                                   JsonObject{}, checked_object));
                if (!description)
                    return std::unexpected(std::move(description.error()));
            }
            monsterType.compile_part_parameter_rules();
            return {};
        }();
        if (!loaded)
            return std::unexpected(
                MonsterException(Star::format("Error loading monster type '{}'", file),
                                 assets.with_asset_context(std::move(loaded.error()), file,
                                                           "Loading monster type")));
    }

    for (auto const& assetFile : monsterParts->get()) {
        auto const& file = assetFile.string();
        auto loaded = [&, self = std::ref(*this)]() -> std::expected<void, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            if (config->is_null())
                return {};

            using namespace json_fields;
            MonsterPart part;
            String category;
            String type;
            part.partParameters = JsonObject{};
            auto fields = read_fields(std::move(*config), required("name", part.name),
                                      required("category", category), required("type", type),
                                      required("frames", part.frames, &Json::object_ptr),
                                      if_present("parameters", part.partParameters));
            if (!fields)
                return std::unexpected(std::move(fields.error()));

            auto categoryGroup = self.get().partDirectory_.try_emplace(std::move(category)).first;
            auto& partPool = categoryGroup->second[std::move(type)];
            auto position = std::ranges::lower_bound(partPool, part.name, std::less<String>{},
                                                     &MonsterPart::name);
            if (position != partPool.end() && position->name == part.name)
                return std::unexpected(
                    MonsterException(Star::format("Repeat monster part name '{}' for category '{}'",
                                                  part.name, categoryGroup->first)));
            part.path = AssetPath::directory(file);
            partPool.insert(position, std::move(part));
            return {};
        }();
        if (!loaded)
            return std::unexpected(
                MonsterException(Star::format("Error loading monster part '{}'", file),
                                 assets.with_asset_context(std::move(loaded.error()), file,
                                                           "Loading monster part")));
    }

    for (auto const& assetFile : monsterSkills->get()) {
        auto const& file = assetFile.string();
        auto loaded = [&, self = std::ref(*this)]() -> std::expected<void, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            if (config->is_null())
                return {};

            using namespace json_fields;
            MonsterSkill skill;
            skill.config = skill.parameters = skill.animationParameters = JsonObject{};
            auto fields =
                read_fields(std::move(*config), required("name", skill.name),
                            required("label", skill.label), required("image", skill.image),
                            if_present("config", skill.config),
                            if_present("parameters", skill.parameters),
                            if_present("animationParameters", skill.animationParameters));
            if (!fields)
                return std::unexpected(std::move(fields.error()));

            if (!self.get().skills_.try_emplace(skill.name, std::move(skill)).second)
                return std::unexpected(
                    MonsterException(Star::format("Repeat monster skill name '{}'", skill.name)));
            return {};
        }();
        if (!loaded)
            return std::unexpected(
                MonsterException(Star::format("Error loading monster skill '{}'", file),
                                 assets.with_asset_context(std::move(loaded.error()), file,
                                                           "Loading monster skill")));
    }

    for (auto const& assetFile : monsterColors->get()) {
        auto const& file = assetFile.string();
        auto loaded = [&, self = std::ref(*this)]() -> std::expected<void, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            if (config->is_null())
                return {};

            auto paletteName = config->get<String>("name");
            if (!paletteName)
                return std::unexpected(std::move(paletteName.error()));
            if (self.get().colorSwaps_.contains(*paletteName))
                return std::unexpected(MonsterException(
                    Star::format("Duplicate monster colors name '{}'", *paletteName)));

            using namespace json_fields;
            std::shared_ptr<JsonArray const> swapSets;
            auto fields = read_fields(*config, required("swaps", swapSets, &Json::array_ptr));
            if (!fields)
                return std::unexpected(std::move(fields.error()));
            for (auto const& swapSet : *swapSets) {
                ColorReplaceMap colorSwaps;
                auto swaps = swapSet.iterate_object();
                if (!swaps)
                    return std::unexpected(std::move(swaps.error()));
                for (auto const& [key, value] : *swaps) {
                    auto from = Color::from_hex(key);
                    if (!from)
                        return std::unexpected(std::move(from.error()));
                    auto text = value.as<String>();
                    if (!text)
                        return std::unexpected(std::move(text.error()));
                    auto to = Color::from_hex(*text);
                    if (!to)
                        return std::unexpected(std::move(to.error()));
                    colorSwaps[from->to_rgba()] = to->to_rgba();
                }
                self.get().colorSwaps_[*paletteName].push_back(std::move(colorSwaps));
            }
            return {};
        }();
        if (!loaded)
            return std::unexpected(
                MonsterException(Star::format("Error loading monster colors '{}'", file),
                                 assets.with_asset_context(std::move(loaded.error()), file,
                                                           "Loading monster colors")));
    }
    return {};
}

void MonsterDatabase::cleanup() {
    std::lock_guard lock(cacheMutex_);
    monsterCache_.cleanup();
}

StringList MonsterDatabase::monster_types() const {
    return monsterTypes_.keys();
}

std::expected<MonsterVariant, StarException>
MonsterDatabase::random_monster(String const& typeName, Json const& uniqueParameters) const {
    auto seedConfig = uniqueParameters.opt("seed");
    if (!seedConfig)
        return std::unexpected(std::move(seedConfig.error()));
    if (!*seedConfig)
        return monster_variant(typeName, root_.random().next_u64(), uniqueParameters);

    std::expected<std::uint64_t, StarException> seed;
    if ((*seedConfig)->type() == Json::Type::String) {
        auto text = (*seedConfig)->as<String>();
        if (!text)
            return std::unexpected(std::move(text.error()));
        seed = lexical_cast<std::uint64_t>(*text);
    } else {
        seed = (*seedConfig)->as<std::uint64_t>();
    }
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    return monster_variant(typeName, *seed, uniqueParameters);
}

std::expected<MonsterVariant, StarException>
MonsterDatabase::monster_variant(String const& typeName, std::uint64_t seed,
                                 Json const& uniqueParameters) const {
    std::lock_guard lock(cacheMutex_);
    auto variant =
        monsterCache_.get(std::make_tuple(typeName, seed, uniqueParameters),
                          [self = std::cref(*this)](
                              std::tuple<String, std::uint64_t, Json> const& key) {
                              auto reads = self.get().root_.content().observe(self.get());
                              return self.get().produce_monster_(std::get<0>(key), std::get<1>(key),
                                                                 std::get<2>(key));
                          });
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    return variant->get();
}

std::expected<ByteArray, StarException>
MonsterDatabase::write_monster_variant(MonsterVariant const& variant,
                                       NetCompatibilityRules rules) const {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);

    if (auto written = ds.write(variant.type); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(variant.seed); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(variant.uniqueParameters); !written)
        return std::unexpected(std::move(written.error()));

    return ds.take_data();
}

std::expected<MonsterVariant, StarException>
MonsterDatabase::read_monster_variant(ByteArray const& data, NetCompatibilityRules rules) const {
    DataStreamReader ds(data.span());
    ds.set_stream_compatibility_version(rules);

    auto type = ds.read<String>();
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto seed = ds.read<std::uint64_t>();
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    auto uniqueParameters = ds.read<Json>();
    if (!uniqueParameters)
        return std::unexpected(std::move(uniqueParameters.error()));
    return monster_variant(*type, *seed, *uniqueParameters);
}

std::expected<Json, StarException>
MonsterDatabase::write_monster_variant_to_json(MonsterVariant const& variant) const {
    return JsonObject{
        {"type", variant.type},
        {"seed", variant.seed},
        {"uniqueParameters", variant.uniqueParameters},
    };
}

std::expected<MonsterVariant, StarException>
MonsterDatabase::read_monster_variant_from_json(Json const& variant) const {
    using namespace json_fields;
    String type;
    std::uint64_t seed;
    Json uniqueParameters;
    auto fields = read_fields(variant, required("type", type), required("seed", seed),
                              required("uniqueParameters", uniqueParameters, checked_object));
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    return monster_variant(type, seed, uniqueParameters);
}

std::expected<std::shared_ptr<Monster>, StarException>
MonsterDatabase::create_monster(MonsterVariant variant, std::optional<float> level,
                                Json uniqueParameters) const {
    if (uniqueParameters) {
        variant.uniqueParameters = json_merge(variant.uniqueParameters, uniqueParameters);
        variant.parameters = json_merge(variant.parameters, variant.uniqueParameters);
        if (auto read = read_common_parameters_(variant); !read)
            return std::unexpected(std::move(read.error()));
    }
    return Monster::create(root_, std::move(variant), level);
}

std::expected<std::shared_ptr<Monster>, StarException>
MonsterDatabase::disk_load_monster(Json const& diskStore) const {
    return rebuilder_
        ->load_with_repair(diskStore,
                           [&root = root_](Json const& store)
                               -> std::expected<std::shared_ptr<Monster>, StarException> {
                               return Monster::create(root, store);
                           });
}

std::expected<std::shared_ptr<Monster>, StarException>
MonsterDatabase::net_load_monster(ByteArray const& netStore, NetCompatibilityRules rules) const {
    auto variant = read_monster_variant(netStore, rules);
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    return Monster::create(root_, std::move(*variant));
}

std::expected<List<Drawable>, StarException>
MonsterDatabase::monster_portrait(MonsterVariant const& variant) const {
    AssetReferenceScope reference(variant.animationOrigin);
    auto animator = NetworkedAnimator::create(root_, variant.animatorConfig);
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    if (auto applied = apply_appearance_(variant, **animator); !applied)
        return std::unexpected(std::move(applied.error()));
    auto drawables = (*animator)->drawables();
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    Drawable::scale_all(*drawables, TILE_PIXELS);
    return drawables;
}

std::expected<void, StarException>
MonsterDatabase::apply_appearance_(MonsterVariant const& variant,
                                   NetworkedAnimator& animator) const {
    for (auto const& [part, image] : variant.animatorPartTags)
        animator.set_part_tag(part, "partImage", image);
    animator.set_zoom(variant.scale);

    auto colors = variant.parameters.get<String>("colors", "default");
    if (!colors)
        return std::unexpected(std::move(colors.error()));
    // Resolve the configured palette even when an explicit swap (including an empty one) wins.
    auto palette = select_color_swap_(*colors, variant.seed);
    if (!palette)
        return std::unexpected(std::move(palette.error()));
    auto const& swaps = variant.colorSwap ? *variant.colorSwap : palette->get();
    if (!swaps.empty())
        animator.set_processing_directives(color_replace_operation_to_string(swaps));
    return {};
}

std::expected<std::pair<String, String>, StarException>
MonsterDatabase::skill_info(String const& skillName) const {
    if (auto skill = skills_.find(skillName); skill != skills_.end())
        return std::make_pair(skill->second.label, skill->second.image);
    return std::pair<String, String>{};
}

std::expected<Json, StarException>
MonsterDatabase::skill_config_parameter(String const& skillName,
                                        String const& configParameterName) const {
    if (auto skill = skills_.find(skillName); skill != skills_.end())
        return skill->second.config.get(configParameterName, Json());
    return Json();
}

std::expected<std::reference_wrapper<ColorReplaceMap const>, StarException>
MonsterDatabase::select_color_swap_(String const& setName, std::uint64_t seed) const {
    auto swaps = colorSwaps_.find_ref(setName);
    if (!swaps) {
        auto reported = root_.logger().error("Monster colors '{}' not found!", setName);
        if (!reported)
            return std::unexpected(std::move(reported.error()));
        auto fallback = colorSwaps_.get("default");
        if (!fallback)
            return std::unexpected(std::move(fallback.error()));
        swaps = *fallback;
    }
    return static_random_from(swaps->get(), seed);
}

std::expected<Json, StarException> MonsterDatabase::monster_config(String const& typeName) const {
    auto type = monsterTypes_.get(typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    return type->get().to_json();
}

std::expected<MonsterDatabase::PartMergeMethod, StarException>
MonsterDatabase::read_part_merge_method_(Json const& methodJson) {
    auto method = methodJson.string_ptr();
    if (!method)
        return std::unexpected(std::move(method.error()));
    constexpr std::array METHODS{
        std::pair{StringView("add"), PartMergeMethod::Add},
        std::pair{StringView("multiply"), PartMergeMethod::Multiply},
        std::pair{StringView("merge"), PartMergeMethod::Merge},
        std::pair{StringView("override"), PartMergeMethod::Override},
    };
    for (auto const& [name, rule] : METHODS) {
        auto matches = StringView(**method).equals_ignore_case(name);
        if (!matches)
            return std::unexpected(std::move(matches.error()));
        if (*matches)
            return rule;
    }
    return PartMergeMethod::Unrecognized;
}

void MonsterDatabase::MonsterType::compile_part_parameter_rules() {
    auto descriptions = *partParameterDescription.object_ptr();
    for (auto const& [key, description] : *descriptions) {
        if (!description.is_type(Json::Type::Array)) {
            invalidPartParameterDefault = description;
            return;
        }
        auto fields = *description.array_ptr();
        if (fields->size() < 2) {
            invalidPartParameterDefault = description;
            return;
        }
        partParameterDefaults[key] = (*fields)[1];
        auto& method = partParameterMethods[key];
        // A malformed method is not an error unless a selected part supplies this key.
        if ((*fields)[0].is_type(Json::Type::String)) {
            if (auto decoded = read_part_merge_method_((*fields)[0]); decoded)
                method = *decoded;
        }
    }
}

namespace {
JsonArray join_parameter_arrays(JsonArray const& left, JsonArray const& right) {
    JsonArray combined;
    combined.reserve(left.size() + right.size());
    combined.append_range(left);
    combined.append_range(right);
    return combined;
}
}  // namespace

std::expected<Json, StarException>
MonsterDatabase::merge_part_parameters_(MonsterType const& monsterType,
                                        JsonArray const& parameters) {
    if (auto const& invalid = monsterType.invalidPartParameterDefault)
        return std::unexpected(invalid->get(1).error());
    auto merged = monsterType.partParameterDefaults;
    // Keep growing arrays mutable until the last part, without touching shared defaults.
    StringMap<JsonArray> appendedArrays;

    for (auto const& partParameters : parameters) {
        auto entries = partParameters.iterate_object();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [key, next] : *entries) {
            auto rule = monsterType.partParameterMethods.find(key);
            if (rule == monsterType.partParameterMethods.end())
                return std::unexpected(monsterType.partParameterDescription.get(key).error());
            if (!rule->second) {
                auto description = *monsterType.partParameterDescription.get(key);
                return std::unexpected(read_part_merge_method_(*description.get(0)).error());
            }
            auto method = *rule->second;
            auto& current = merged.find(key)->second;
            if (method == PartMergeMethod::Add || method == PartMergeMethod::Multiply) {
                auto left = current.as<double>();
                if (!left)
                    return std::unexpected(std::move(left.error()));
                auto right = next.as<double>();
                if (!right)
                    return std::unexpected(std::move(right.error()));
                current = method == PartMergeMethod::Add ? *left + *right : *left * *right;
                continue;
            }

            if (method == PartMergeMethod::Merge) {
                if (next.is_null())
                    continue;
                if (current.type() != next.type()) {
                    if (current.is_type(Json::Type::Array))
                        appendedArrays.erase(key);
                    current = next;
                } else if (next.is_type(Json::Type::Array)) {
                    auto right = *next.array_ptr();
                    if (right->empty())
                        continue;
                    auto pending = appendedArrays.find(key);
                    if (pending != appendedArrays.end()) {
                        pending->second.append_range(*right);
                    } else if (auto left = *current.array_ptr(); left->empty()) {
                        current = next;
                    } else {
                        appendedArrays.insert(key, join_parameter_arrays(*left, *right));
                    }
                } else if (next.type() == Json::Type::Object) {
                    auto combined = current.as<JsonObject>();
                    if (!combined)
                        return std::unexpected(std::move(combined.error()));
                    auto right = next.object_ptr();
                    if (!right)
                        return std::unexpected(std::move(right.error()));
                    combined->merge(**right, true);
                    current = std::move(*combined);
                }
                continue;
            }

            if (method == PartMergeMethod::Override && !next.is_null())
                current = next;
        }
    }
    for (auto&& [key, array] : appendedArrays)
        merged.find(key)->second = std::move(array);
    return merged;
}

std::expected<JsonObject, StarException>
MonsterDatabase::merge_final_parameters_(JsonArray const& parameters) {
    JsonObject merged;
    // Scripts and skill lists append instead of replacing.
    constexpr std::array<std::string_view, 4> APPEND_KEYS{"scripts", "skills", "specialSkills",
                                                          "baseSkills"};
    std::array<JsonArray, APPEND_KEYS.size()> appendedArrays;
    for (auto const& source : parameters) {
        auto entries = source.iterate_object();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [key, next] : *entries) {
            auto& value = merged[key];
            auto keyPosition = std::ranges::find(APPEND_KEYS, std::string_view(key.utf8()));
            if (keyPosition == APPEND_KEYS.end()) {
                value = json_merge(value, next);
                continue;
            }
            if (next.is_null()) {
                if (value.is_null())
                    value = JsonArray{};
                continue;
            }
            auto right = next.array_ptr();
            if (!right)
                return std::unexpected(std::move(right.error()));
            if (value.is_null()) {
                value = next;
            } else if (!(*right)->empty()) {
                auto& pending = appendedArrays[keyPosition - APPEND_KEYS.begin()];
                if (!pending.empty()) {
                    pending.append_range(**right);
                } else if (auto left = *value.array_ptr(); left->empty()) {
                    value = next;
                } else {
                    pending = join_parameter_arrays(*left, **right);
                }
            }
        }
    }
    for (std::size_t i = 0; i < APPEND_KEYS.size(); ++i) {
        if (!appendedArrays[i].empty())
            merged.find(String(APPEND_KEYS[i]))->second = std::move(appendedArrays[i]);
    }
    return merged;
}

std::expected<void, StarException>
MonsterDatabase::read_common_parameters_(MonsterVariant& variant) {
    auto const& parameters = variant.parameters;
    auto shortDescription = parameters.opt<String>("shortdescription");
    if (!shortDescription)
        return std::unexpected(std::move(shortDescription.error()));
    if (*shortDescription)
        variant.shortDescription = std::move(*shortDescription);
    using namespace json_fields;
    Json animationCustom = JsonObject{};
    auto scripts = read_fields(parameters, if_present("dropPools", variant.dropPoolConfig),
                               required("scripts", variant.scripts),
                               defaulted("animationScripts", variant.animationScripts, {}),
                               if_present("animationCustom", animationCustom));
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    variant.animatorConfig = json_merge(variant.animatorConfig, animationCustom);
    auto initialScriptDelta = read_unsigned_field(parameters, "initialScriptDelta", 5u);
    if (!initialScriptDelta)
        return std::unexpected(std::move(initialScriptDelta.error()));
    variant.initialScriptDelta = *initialScriptDelta;
    std::optional<String> renderLayerName;
    auto rendering = read_fields(parameters, required("metaBoundBox", variant.metaBoundBox),
                                 optional("renderLayer", renderLayerName));
    if (!rendering)
        return std::unexpected(std::move(rendering.error()));
    variant.renderLayer = RENDER_LAYER_MONSTER;
    if (renderLayerName) {
        auto layer = parse_render_layer(*renderLayerName);
        if (!layer)
            return std::unexpected(std::move(layer.error()));
        variant.renderLayer = *layer;
    }
    Json movement;
    auto geometry = read_fields(parameters, required("scale", variant.scale),
                                if_present("movementSettings", movement));
    if (!geometry)
        return std::unexpected(std::move(geometry.error()));
    auto movementSettings = ActorMovementParameters::create(movement);
    if (!movementSettings)
        return std::unexpected(std::move(movementSettings.error()));
    variant.movementSettings = std::move(*movementSettings);

    auto tileOffset = [](Json const& value) {
        return value.as<Vec2F>().transform([](Vec2F offset) { return offset / TILE_PIXELS; });
    };
    String clientModeName;
    auto combat =
        read_fields(parameters, defaulted("walkMultiplier", variant.walkMultiplier, 1.0f),
                    defaulted("runMultiplier", variant.runMultiplier, 1.0f),
                    defaulted("jumpMultiplier", variant.jumpMultiplier, 1.0f),
                    defaulted("weightMultiplier", variant.weightMultiplier, 1.0f),
                    defaulted("healthMultiplier", variant.healthMultiplier, 1.0f),
                    defaulted("touchDamageMultiplier", variant.touchDamageMultiplier, 1.0f),
                    defaulted("touchDamage", variant.touchDamageConfig, {}),
                    defaulted("animationDamageParts", variant.animationDamageParts, {}),
                    required("statusSettings", variant.statusSettings),
                    required("mouthOffset", variant.mouthOffset, tileOffset),
                    required("feetOffset", variant.feetOffset, tileOffset),
                    defaulted("powerLevelFunction", variant.powerLevelFunction,
                              "monsterLevelPowerMultiplier"),
                    defaulted("healthLevelFunction", variant.healthLevelFunction,
                              "monsterLevelHealthMultiplier"),
                    defaulted("clientEntityMode", clientModeName, "ClientSlaveOnly"));
    if (!combat)
        return std::unexpected(std::move(combat.error()));
    auto clientMode = enum_value<CLIENT_ENTITY_MODE_NAMES>(clientModeName);
    if (!clientMode)
        return std::unexpected(std::move(clientMode.error()));
    variant.clientEntityMode = *clientMode;
    String damageTeamName;
    auto team = read_fields(parameters, defaulted("persistent", variant.persistent, false),
                            defaulted("damageTeamType", damageTeamName, "enemy"));
    if (!team)
        return std::unexpected(std::move(team.error()));
    auto damageTeamType = enum_value<TEAM_TYPE_NAMES>(damageTeamName);
    if (!damageTeamType)
        return std::unexpected(std::move(damageTeamType.error()));
    variant.damageTeamType = *damageTeamType;
    auto damageTeam = read_unsigned_field(parameters, "damageTeam", std::uint8_t{2});
    if (!damageTeam)
        return std::unexpected(std::move(damageTeam.error()));
    variant.damageTeam = *damageTeam;

    auto poly = parameters.get("selfDamagePoly", {});
    if (!poly)
        return std::unexpected(std::move(poly.error()));
    if (*poly) {
        auto selfDamagePoly = poly->as<PolyF>();
        if (!selfDamagePoly)
            return std::unexpected(std::move(selfDamagePoly.error()));
        variant.selfDamagePoly = std::move(*selfDamagePoly);
    } else {
        if (!variant.movementSettings.standingPoly)
            return std::unexpected(MonsterException("Monster has no standing polygon"));
        variant.selfDamagePoly = *variant.movementSettings.standingPoly;
    }

    Vec3B nametagColor{255, 255, 255};
    auto appearance =
        read_fields(parameters, optional("portraitIcon", variant.portraitIcon),
                    defaulted("damageReceivedAggressiveDuration",
                              variant.damageReceivedAggressiveDuration, 1.0f),
                    defaulted("onDamagedOthersAggressiveDuration",
                              variant.onDamagedOthersAggressiveDuration, 5.0f),
                    defaulted("onFireAggressiveDuration", variant.onFireAggressiveDuration, 5.0f),
                    if_present("nametagColor", nametagColor));
    if (!appearance)
        return std::unexpected(std::move(appearance.error()));
    variant.nametagColor = nametagColor;
    std::shared_ptr<JsonObject const> colorSwap;
    auto colors = read_fields(parameters, defaulted("colorSwap", colorSwap, {}, &Json::object_ptr));
    if (!colors)
        return std::unexpected(std::move(colors.error()));
    if (colorSwap) {
        ColorReplaceMap swaps;
        for (auto const& [key, value] : *colorSwap) {
            auto from = Color::from_hex(key);
            if (!from)
                return std::unexpected(std::move(from.error()));
            auto text = value.as<String>();
            if (!text)
                return std::unexpected(std::move(text.error()));
            auto to = Color::from_hex(*text);
            if (!to)
                return std::unexpected(std::move(to.error()));
            swaps.insert(from->to_rgba(), to->to_rgba());
        }
        variant.colorSwap = std::move(swaps);
    }
    return {};
}

std::expected<MonsterVariant, StarException>
MonsterDatabase::produce_monster_(String const& typeName, std::uint64_t seed,
                                  Json const& uniqueParameters) const {
    RandomSource random(seed);
    auto type = monsterTypes_.get(typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto const& monsterType = type->get();

    MonsterVariant variant;
    variant.type = typeName;
    variant.origin = monsterType.origin;
    variant.shortDescription = monsterType.shortDescription;
    variant.description = monsterType.description;
    variant.seed = seed;
    variant.uniqueParameters = uniqueParameters;

    auto animation = assets_->fetch_json(monsterType.animationConfigPath);
    if (!animation)
        return std::unexpected(assets_->with_asset_context(std::move(animation.error()),
                                                           monsterType.animationConfigPath,
                                                           "Loading monster animation"));
    variant.animatorConfig = std::move(*animation);
    variant.animationOrigin = monsterType.animationOrigin;
    variant.reversed = monsterType.reversed;

    auto category = random.sample_ref(monsterType.categories);
    if (!category)
        return std::unexpected(std::move(category.error()));
    // Part records belong to this immutable directory and are borrowed only during generation.
    SmallList<std::reference_wrapper<MonsterPart const>, 4> parts;
    parts.reserve(monsterType.partTypes.size());
    if (!monsterType.partTypes.empty()) {
        auto categoryParts = partDirectory_.get(category->get());
        if (!categoryParts)
            return std::unexpected(std::move(categoryParts.error()));
        std::optional<Json> selectedParts;
        for (auto const& partType : monsterType.partTypes) {
            auto foundPool = categoryParts->get().get(partType);
            if (!foundPool)
                return std::unexpected(std::move(foundPool.error()));
            auto const& partPool = foundPool->get();
            // The draw is consumed even when selectedParts overrides this part.
            auto sampled = random.sample_ref(partPool);
            if (!sampled)
                return std::unexpected(std::move(sampled.error()));
            if (!selectedParts) {
                auto configuredParts = uniqueParameters.get("selectedParts", JsonObject());
                if (!configuredParts)
                    return std::unexpected(std::move(configuredParts.error()));
                selectedParts = std::move(*configuredParts);
            }
            auto name = selectedParts->opt<String>(partType);
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (*name) {
                auto selected = std::ranges::lower_bound(partPool, **name, std::less<String>{},
                                                         &MonsterPart::name);
                if (selected == partPool.end() || selected->name != **name)
                    return std::unexpected(map_diagnostic_error("Key '{}' not found in Map::get()",
                                                                "Map::get: key not found while "
                                                                "rendering its diagnostic",
                                                                **name));
                parts.emplace_back(*selected);
            } else {
                parts.push_back(*sampled);
            }
        }
    }

    // Resolve only selected frames, before reading any part parameter overrides.
    for (MonsterPart const& part : parts) {
        for (auto const& [tag, frame] : *part.frames) {
            auto image = frame.as<String>();
            if (!image)
                return std::unexpected(std::move(image.error()));
            variant.animatorPartTags[tag] = AssetPath::relative_to(part.path, *image);
        }
    }

    JsonArray partParameters;
    partParameters.reserve(parts.size());
    auto const& overrides = monsterType.partParameterOverrides;
    for (MonsterPart const& part : parts) {
        partParameters.push_back(part.partParameters);
        if (overrides.is_null())
            continue;
        using namespace json_fields;
        std::optional<Json> parameters;
        auto field = read_fields(overrides, if_present(part.name, parameters, checked_object));
        if (!field)
            return std::unexpected(std::move(field.error()));
        if (parameters)
            partParameters.push_back(std::move(*parameters));
    }

    auto mergedParts = merge_part_parameters_(monsterType, partParameters);
    if (!mergedParts)
        return std::unexpected(std::move(mergedParts.error()));
    auto merged = merge_final_parameters_({monsterType.baseParameters, std::move(*mergedParts)});
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    variant.parameters = json_merge(std::move(*merged), uniqueParameters);
    if (auto chosen = choose_skills_(variant, random); !chosen)
        return std::unexpected(std::move(chosen.error()));

    variant.dropPoolConfig = monsterType.dropPools;
    if (auto read = read_common_parameters_(variant); !read)
        return std::unexpected(std::move(read.error()));
    if (variant.dropPoolConfig.is_type(Json::Type::Array)) {
        auto dropPools = variant.dropPoolConfig.array_ptr();
        if (!dropPools)
            return std::unexpected(std::move(dropPools.error()));
        auto dropPool = random.sample_value(**dropPools);
        if (!dropPool)
            return std::unexpected(std::move(dropPool.error()));
        variant.dropPoolConfig = std::move(*dropPool);
    }
    return variant;
}

std::expected<void, StarException> MonsterDatabase::choose_skills_(MonsterVariant& variant,
                                                                   RandomSource& random) const {
    auto const& parameters = variant.parameters;
    auto split = parameters.contains("baseSkills");
    if (!split)
        return std::unexpected(std::move(split.error()));
    if (!*split) {
        split = parameters.contains("specialSkills");
        if (!split)
            return std::unexpected(std::move(split.error()));
    }

    StringList primarySkills;
    StringList specialSkills;
    std::uint64_t skillCount;
    if (*split) {
        using namespace json_fields;
        auto fields = read_fields(parameters, defaulted("skillCount", skillCount, 2),
                                  required("baseSkills", primarySkills),
                                  required("specialSkills", specialSkills));
        if (!fields)
            return std::unexpected(std::move(fields.error()));
    } else {
        auto skills = parameters.find("skills");
        if (!skills)
            return std::unexpected(std::move(skills.error()));
        if (!*skills)
            return {};
        auto names = (*skills)->get().as<StringList>();
        if (!names)
            return std::unexpected(std::move(names.error()));
        primarySkills = std::move(*names);
        auto requested = parameters.get<std::uint64_t>("skillCount", 2);
        if (!requested)
            return std::unexpected(std::move(requested.error()));
        skillCount = std::min<std::size_t>(*requested, primarySkills.size());
    }

    auto primaryCount = std::min<std::uint64_t>(skillCount, primarySkills.size());
    auto specialCount = std::min<std::uint64_t>(skillCount - primaryCount, specialSkills.size());
    JsonArray selectedNames;
    selectedNames.reserve(primaryCount + specialCount);
    JsonArray allParameters;
    allParameters.reserve(1 + primaryCount + specialCount);
    allParameters.push_back(parameters);
    auto select = [&](StringList& available,
                      std::size_t count) -> std::expected<void, StarException> {
        while (count-- != 0) {
            auto index = random.uniform_int(available.size() - 1);
            if (!index)
                return std::unexpected(std::move(index.error()));
            // Keep the remaining list ordered: swapping with its tail changes later picks.
            auto name = available.take_at(*index);
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (auto skill = skills_.find(*name); skill != skills_.end()) {
                allParameters.push_back(skill->second.parameters);
                variant.animatorConfig =
                    json_merge(variant.animatorConfig, skill->second.animationParameters);
            }
            selectedNames.push_back(std::move(*name));
        }
        return {};
    };
    if (auto selected = select(primarySkills, primaryCount); !selected)
        return std::unexpected(std::move(selected.error()));
    if (auto selected = select(specialSkills, specialCount); !selected)
        return std::unexpected(std::move(selected.error()));

    auto finalParameters = merge_final_parameters_(allParameters);
    if (!finalParameters)
        return std::unexpected(std::move(finalParameters.error()));
    // Replace the final list rather than appending it to the input lists.
    (*finalParameters)["skills"] = std::move(selectedNames);
    variant.parameters = std::move(*finalParameters);
    return {};
}

Json MonsterDatabase::MonsterType::to_json() const {
    return JsonObject{{"type", typeName},
                      {"shortdescription", shortDescription.value_or(String{})},
                      {"description", description.value_or(String{})},
                      {"categories", json_from_string_list(categories)},
                      {"parts", json_from_string_list(partTypes)},
                      {"animation", animationConfigPath},
                      {"colors", colors},
                      {"reversed", reversed},
                      {"dropPools", dropPools},
                      {"baseParameters", baseParameters},
                      {"partParameters", partParameterOverrides},
                      {"partParameterDescription", partParameterDescription}};
}
}  // namespace Star
