import star.json;
import star.json_schema;
import star.json_codec;
import star.json_extra;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.set;
import star.list;
import star.vector;
import star.string_view;
import star.logging;
import std;
import star.string;
import star.format;

import star.plant_database;
import star.biome_placement;
import star.assets;
import star.root;
import star.static_random;
import star.math_common;
namespace Star {
namespace {
std::expected<BiomeItem, StarException> read_micro_dungeon_names(Json const& value) {
    auto names = value.as<StringSet>();
    if (!names)
        return std::unexpected(std::move(names.error()));
    if (names->empty() || names->contains(String{}))
        return std::unexpected(BiomeException(
            "Microdungeon selection needs at least one name and cannot contain an empty name"));
    return MicroDungeonNames{std::move(*names)};
}
}  // namespace

std::expected<BiomeItem, StarException> variant_to_biome_item(Assets const& assets,
                                                              Json const& store) {
    auto type = store.get(0);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto value = store.get(1);
    if (!value)
        return std::unexpected(std::move(value.error()));
    // Keep the owning Json alive while comparing its UTF-8 tag. A non-string
    // tag still goes through the historical unrecognized-type diagnostic.
    std::string_view tag;
    if (type->type() == Json::Type::String) {
        auto text = type->string_ptr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        tag = (**text).utf8();
    }
    if (tag == "grass") {
        return GrassVariant::create(assets, *value);
    } else if (tag == "bush") {
        return BushVariant::create(assets, *value);
    } else if (tag == "treePair") {
        auto treeAt = [&](std::size_t index) {
            return value->get(index).and_then(
                [&](Json const& config) { return TreeVariant::create(assets, config); });
        };
        auto first = treeAt(0);
        if (!first)
            return std::unexpected(std::move(first.error()));
        auto second = treeAt(1);
        if (!second)
            return std::unexpected(std::move(second.error()));
        return BiomeItem{std::in_place_type<TreePair>, std::move(*first), std::move(*second)};
    } else if (tag == "objectPool") {
        ObjectPool pool;
        auto pairs = value->iterate_array();
        if (!pairs)
            return std::unexpected(std::move(pairs.error()));
        for (auto const& pair : *pairs) {
            auto weight = pair.get<float>(0);
            if (!weight)
                return std::unexpected(std::move(weight.error()));
            auto object = pair.get(1);
            if (!object)
                return std::unexpected(std::move(object.error()));
            auto name = object->get<String>(0);
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto parameters = object->get(1);
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            if (auto inserted =
                    pool.insert(*weight, std::pair{std::move(*name), std::move(*parameters)});
                !inserted)
                return std::unexpected(std::move(inserted.error()));
        }
        return BiomeItem{std::move(pool)};
    } else if (tag == "treasureBoxSet") {
        auto name = value->as<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return BiomeItem{TreasureBoxSet(std::move(*name))};
    } else if (tag == "microDungeon") {
        return read_micro_dungeon_names(*value);
    }
    auto text = type->repr();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return std::unexpected(
        BiomeException(Star::format("Unrecognized biome item type '{}'", *text)));
}

namespace {

// Tagged items and pairs are always two-element arrays in existing stores.
Json json_pair(Json first, Json second) {
    JsonArray pair;
    pair.reserve(2);
    pair.push_back(std::move(first));
    pair.push_back(std::move(second));
    return pair;
}

struct StoreBiomeItem {
    using Result = std::expected<Json, StarException>;

    Result operator()(GrassVariant const& grass) const {
        return grass.to_json().transform(
            [](Json value) { return json_pair("grass", std::move(value)); });
    }

    Result operator()(BushVariant const& bush) const {
        return bush.to_json().transform(
            [](Json value) { return json_pair("bush", std::move(value)); });
    }

    Result operator()(TreePair const& trees) const {
        auto first = trees.first.to_json();
        if (!first)
            return first;
        auto second = trees.second.to_json();
        if (!second)
            return second;
        return json_pair("treePair", json_pair(std::move(*first), std::move(*second)));
    }

    Result operator()(ObjectPool const& pool) const {
        JsonArray objects;
        objects.reserve(pool.size());
        for (auto const& [weight, object] : pool.items())
            objects.push_back(json_pair(weight, json_pair(object.first, object.second)));
        return json_pair("objectPool", std::move(objects));
    }

    Result operator()(TreasureBoxSet const& set) const {
        return json_pair("treasureBoxSet", set.name);
    }

    Result operator()(MicroDungeonNames const& dungeons) const {
        return json_pair("microDungeon", json_from_string_set(*dungeons.names));
    }
};

}  // namespace

std::expected<Json, StarException> variant_from_biome_item(BiomeItem const& item) {
    return std::visit(StoreBiomeItem{}, item);
}

namespace {

struct TreeCandidates {
    StringList stems;
    StringList foliages;
    std::vector<std::pair<std::size_t, std::size_t>> matches;
    std::shared_ptr<PlantDatabase const> plants;
    float stemHueMax = 0;
    float foliageHueMax = 0;

    std::expected<std::reference_wrapper<PlantDatabase const>, StarException>
    plant_database(Root& root) {
        if (!plants) {
            auto database = root.content().get<PlantDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            plants = std::move(*database);
        }
        return std::cref(*plants);
    }
};

std::expected<TreeCandidates, StarException> prepare_tree_candidates(Root& root,
                                                                     Json const& config) {
    auto stems = config.get("treeStemList", JsonArray()).and_then(&Json::as<StringList>);
    if (!stems)
        return std::unexpected(std::move(stems.error()));
    auto foliages = config.get("treeFoliageList", JsonArray()).and_then(&Json::as<StringList>);
    if (!foliages)
        return std::unexpected(std::move(foliages.error()));

    TreeCandidates candidates;
    candidates.stems = std::move(*stems);
    candidates.foliages = std::move(*foliages);
    if (candidates.stems.empty() || candidates.foliages.empty())
        return candidates;

    // Resolve shapes on first encounter: a bad stem still fails before a bad
    // foliage, and leafless pairs do not consult the database.
    std::vector<String> foliageShapes;
    for (std::size_t i = 0; i != candidates.stems.size(); ++i) {
        std::optional<String> stemShape;
        std::size_t shapeIndex = 0;
        for (std::size_t j = 0; j != candidates.foliages.size(); ++j) {
            auto const& foliage = candidates.foliages[j];
            if (!foliage.empty()) {
                if (!stemShape) {
                    auto database = candidates.plant_database(root);
                    if (!database)
                        return std::unexpected(std::move(database.error()));
                    auto shape = database->get().tree_stem_shape(candidates.stems[i]);
                    if (!shape)
                        return std::unexpected(std::move(shape.error()));
                    stemShape.emplace(std::move(*shape));
                }
                if (i == 0) {
                    auto shape = candidates.plants->tree_foliage_shape(foliage);
                    if (!shape)
                        return std::unexpected(std::move(shape.error()));
                    bool matches = *stemShape == *shape;
                    if (candidates.stems.size() != 1)
                        foliageShapes.emplace_back(std::move(*shape));
                    if (!matches)
                        continue;
                } else if (*stemShape != foliageShapes[shapeIndex++]) {
                    continue;
                }
            }
            candidates.matches.emplace_back(i, j);
        }
    }
    return candidates;
}

std::expected<std::optional<BiomeItem>, StarException>
create_tree_item(Root& root, Json const& config, RandomSource& rand,
                 std::optional<TreeCandidates>& cached) {
    bool firstVariant = !cached;
    if (firstVariant) {
        auto candidates = prepare_tree_candidates(root, config);
        if (!candidates)
            return std::unexpected(std::move(candidates.error()));
        cached.emplace(std::move(*candidates));
    }
    auto& candidates = *cached;
    if (candidates.matches.empty() && !candidates.stems.empty() && !candidates.foliages.empty()) {
        if (auto logged = root.logger().warn(
                "Specified stemList and foliageList, but no matching pairs found.");
            !logged)
            return std::unexpected(std::move(logged.error()));
    }

    // An empty sample consumes no draw, but all three hue draws still occur.
    auto pair = rand.sample_value(candidates.matches);
    if (!pair)
        return std::unexpected(std::move(pair.error()));
    auto stemRandom = rand.uniform_float(-1.0f, 1.0f);
    if (!stemRandom)
        return std::unexpected(std::move(stemRandom.error()));
    if (firstVariant) {
        auto limit = config.get<float>("treeStemHueShiftMax", 0);
        if (!limit)
            return std::unexpected(std::move(limit.error()));
        candidates.stemHueMax = *limit;
    }
    auto foliageRandom = rand.uniform_float(-1.0f, 1.0f);
    if (!foliageRandom)
        return std::unexpected(std::move(foliageRandom.error()));
    if (firstVariant) {
        auto limit = config.get<float>("treeFoliageHueShiftMax", 0);
        if (!limit)
            return std::unexpected(std::move(limit.error()));
        candidates.foliageHueMax = *limit;
    }
    auto alternateRandom = rand.uniform_float(-1.0f, 1.0f);
    if (!alternateRandom)
        return std::unexpected(std::move(alternateRandom.error()));
    if (candidates.matches.empty() || candidates.stems[pair->first].empty())
        return std::nullopt;

    auto database = candidates.plant_database(root);
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto const& stem = candidates.stems[pair->first];
    auto const& foliage = candidates.foliages[pair->second];
    float stemHue = *stemRandom * candidates.stemHueMax;
    auto build = [&](float foliageRandomValue) {
        return foliage.empty() ? database->get().build_tree_variant(stem, stemHue)
                               : database->get().build_tree_variant(stem, stemHue, foliage,
                                                                    foliageRandomValue *
                                                                        candidates.foliageHueMax);
    };
    auto primary = build(*foliageRandom);
    if (!primary)
        return std::unexpected(std::move(primary.error()));
    auto alternate = build(*alternateRandom);
    if (!alternate)
        return std::unexpected(std::move(alternate.error()));
    return BiomeItem{TreePair{std::move(*primary), std::move(*alternate)}};
}

std::expected<std::optional<BiomeItem>, StarException>
create_item(Root& root, Json const& config, RandomSource& rand, float biomeHueShift,
            std::optional<TreeCandidates>& treeCandidates) {
    if (treeCandidates)
        return create_tree_item(root, config, rand, treeCandidates);
    auto type = config.get<String>("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (auto match = type->equals_ignore_case("grass"); !match)
        return std::unexpected(std::move(match.error()));
    else if (*match) {
        auto grasses = config.get<StringList>("grasses");
        if (!grasses)
            return std::unexpected(std::move(grasses.error()));
        auto plants = root.content().get<PlantDatabase>();
        if (!plants)
            return std::unexpected(std::move(plants.error()));
        auto grass = rand.sample_ref(*grasses);
        if (!grass)
            return std::unexpected(std::move(grass.error()));
        auto variant = (*plants)->build_grass_variant(grass->get(), biomeHueShift);
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        return BiomeItem{std::move(*variant)};
    } else if (auto match = type->equals_ignore_case("bush"); !match)
        return std::unexpected(std::move(match.error()));
    else if (*match) {
        auto bushes = config.get<JsonArray>("bushes", {});
        if (!bushes)
            return std::unexpected(std::move(bushes.error()));
        auto settings = rand.sample_value(*bushes);
        if (!settings)
            return std::unexpected(std::move(settings.error()));
        auto name = settings->get<String>("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto plants = root.content().get<PlantDatabase>();
        if (!plants)
            return std::unexpected(std::move(plants.error()));
        auto mods = (*plants)->bush_mods(*name);
        if (!mods)
            return std::unexpected(std::move(mods.error()));
        auto mod = rand.sample_value(*mods);
        if (!mod)
            return std::unexpected(std::move(mod.error()));
        auto baseRandom = rand.uniform_float(-1.0f, 1.0f);
        if (!baseRandom)
            return std::unexpected(std::move(baseRandom.error()));
        auto baseMax = settings->get<float>("baseHueShiftMax");
        if (!baseMax)
            return std::unexpected(std::move(baseMax.error()));
        float baseHue = *baseRandom * *baseMax;
        auto modRandom = rand.uniform_float(-1.0f, 1.0f);
        if (!modRandom)
            return std::unexpected(std::move(modRandom.error()));
        auto modMax = settings->get<float>("modHueShiftMax");
        if (!modMax)
            return std::unexpected(std::move(modMax.error()));
        auto variant = (*plants)->build_bush_variant(*name, baseHue, *mod, *modRandom * *modMax);
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        return BiomeItem{std::move(*variant)};
    } else if (auto match = type->equals_ignore_case("tree"); !match)
        return std::unexpected(std::move(match.error()));
    else if (*match) {
        return create_tree_item(root, config, rand, treeCandidates);
    } else if (auto match = type->equals_ignore_case("object"); !match)
        return std::unexpected(std::move(match.error()));
    else if (*match) {
        auto sets = config.get<JsonArray>("objectSets");
        if (!sets)
            return std::unexpected(std::move(sets.error()));
        auto poolConfig = rand.sample_value(*sets);
        if (!poolConfig)
            return std::unexpected(std::move(poolConfig.error()));
        ObjectPool pool;
        auto parameters = poolConfig->get("parameters", JsonObject());
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto pairs = poolConfig->get<JsonArray>("pool");
        if (!pairs)
            return std::unexpected(std::move(pairs.error()));
        for (auto const& pair : *pairs) {
            auto size = pair.size();
            if (!size)
                return std::unexpected(std::move(size.error()));
            if (*size != 2)
                return std::unexpected(
                    BiomeException("Wrong size for objects weight / list pair in biome items"));
            auto weight = pair.get<float>(0);
            if (!weight)
                return std::unexpected(std::move(weight.error()));
            auto name = pair.get<String>(1);
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (auto inserted = pool.insert(*weight, std::pair{std::move(*name), *parameters});
                !inserted)
                return std::unexpected(std::move(inserted.error()));
        }
        return BiomeItem{std::move(pool)};
    } else if (auto match = type->equals_ignore_case("treasureBox"); !match)
        return std::unexpected(std::move(match.error()));
    else if (*match) {
        auto sets = config.get<JsonArray>("treasureBoxSets");
        if (!sets)
            return std::unexpected(std::move(sets.error()));
        auto name = rand.sample_value(*sets).and_then(&Json::as<String>);
        if (!name)
            return std::unexpected(std::move(name.error()));
        return BiomeItem{TreasureBoxSet(std::move(*name))};
    } else if (auto match = type->equals_ignore_case("microdungeon"); !match)
        return std::unexpected(std::move(match.error()));
    else if (*match) {
        return config.get("microdungeons").and_then([](auto const& names) {
            return read_micro_dungeon_names(names);
        });
    } else {
        return std::unexpected(
            BiomeException(Star::format("No such item type '{}' in item distribution", *type)));
    }
}

}  // namespace

std::expected<BiomeItemDistribution, StarException>
BiomeItemDistribution::create(Root& root, Json const& config, std::uint64_t seed,
                              float biomeHueShift) {
    BiomeItemDistribution result;
    RandomSource rand(seed);
    using namespace json_fields;
    constexpr auto PLACEMENT =
        json_read_schema(read_defaulted("mode", &BiomeItemDistribution::mode_,
                                        BiomePlacementMode::Floor,
                                        [](Json const& value) {
                                            return value.as<String>().and_then(
                                                [](String const& name) {
                                                    return enum_value<BIOME_PLACEMENT_MODE_NAMES>(
                                                        name);
                                                });
                                        }),
                         read_defaulted("priority", &BiomeItemDistribution::priority_, 0.0f));
    if (auto fields = PLACEMENT.read_into(config, result); !fields)
        return std::unexpected(std::move(fields.error()));
    auto count = config.get<double>("variants", 1);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!(*count >= 0 && *count <= std::numeric_limits<int>::max()) || *count != std::trunc(*count))
        return std::unexpected(BiomeException("Biome variants must be a nonnegative int"));
    int const variants = static_cast<int>(*count);
    auto settings = config.get("distribution", JsonObject());
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    if (settings->type() == Json::Type::String) {
        auto assets = root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto path = settings->as<String>();
        if (!path)
            return std::unexpected(std::move(path.error()));
        {
            auto value = (*assets)->json(*path);
            if (!value)
                return std::unexpected(std::move(value.error()));
            *settings = std::move(*value);
        }
    }
    auto typeName = settings->get<String>("type");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto type = enum_value<DISTRIBUTION_TYPE_NAMES>(*typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    result.distribution_ = *type;
    std::optional<TreeCandidates> treeCandidates;
    if (result.distribution_ == DistributionType::Random) {
        {
            auto value = settings->get<float>("blockProbability");
            if (!value)
                return std::unexpected(std::move(value.error()));
            result.blockProbability_ = *value;
        }
        result.blockSeed_ = rand.next_u64();
        for (int i = 0; i < variants; ++i) {
            auto item = create_item(root, config, rand, biomeHueShift, treeCandidates);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (*item)
                result.randomItems_.push_back(std::move(**item));
        }
    } else if (result.distribution_ == DistributionType::Periodic) {
        struct Periodic {
            double octaves, alpha, beta;
            float modulusVariance, densityPeriod;
            double densityOffset;
            float typePeriod;
            std::int64_t modulus;
        } periodic;
        // Round before multiplying variance or taking the reciprocal, as in the legacy formulas.
        constexpr auto SCALAR = [](std::string_view key) {
            return [key](Json const& input) -> std::expected<float, StarException> {
                auto value = input.as<double>();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                if (!is_finite(*value) || std::abs(*value) > std::numeric_limits<float>::max())
                    return std::unexpected(
                        BiomeException::format("{} is outside the float range", key));
                return static_cast<float>(*value);
            };
        };
        constexpr auto SPEC =
            json_read_schema(read_defaulted("octaves", &Periodic::octaves, 1.0),
                             read_defaulted("alpha", &Periodic::alpha, 2.0),
                             read_defaulted("beta", &Periodic::beta, 2.0),
                             read_defaulted("modulusVariance", &Periodic::modulusVariance, 0.0f,
                                            SCALAR("modulusVariance")),
                             read_defaulted("densityPeriod", &Periodic::densityPeriod, 10.0f,
                                            SCALAR("densityPeriod")),
                             read_defaulted("densityOffset", &Periodic::densityOffset, 2.0),
                             read_defaulted("typePeriod", &Periodic::typePeriod, 10.0f,
                                            SCALAR("typePeriod")),
                             read_defaulted("modulus", &Periodic::modulus, 1));
        if (auto fields = SPEC.read_into(*settings, periodic); !fields)
            return std::unexpected(std::move(fields.error()));
        auto const& [octaves, alpha, beta, modulusVariance, densityPeriod, densityOffset,
                     typePeriod, modulus] = periodic;
        if (!std::in_range<int>(modulus) || modulus == std::numeric_limits<int>::min() || !modulus)
            return std::unexpected(BiomeException("Invalid periodic biome modulus"));
        result.modulus_ = static_cast<int>(modulus);
        {
            auto value = rand.uniform_int(-result.modulus_, result.modulus_);
            if (!value)
                return std::unexpected(std::move(value.error()));
            // Both endpoints are representable after excluding INT_MIN above.
            result.modulusOffset_ = static_cast<int>(*value);
        }
        if (densityPeriod == 0)
            return std::unexpected(BiomeException("Periodic biome densityPeriod must be nonzero"));
        auto density = PerlinF::create(PerlinType::Perlin, octaves, 1.0f / densityPeriod, 1.0,
                                       densityOffset, alpha, beta, rand.next_u64());
        if (!density)
            return std::unexpected(std::move(density.error()));
        result.densityFunction_ = std::move(*density);
        auto distortion =
            PerlinF::create(PerlinType::Perlin, octaves, 1.0f / static_cast<float>(result.modulus_),
                            modulusVariance, static_cast<double>(modulusVariance) * 2, alpha, beta,
                            rand.next_u64());
        if (!distortion)
            return std::unexpected(std::move(distortion.error()));
        result.modulusDistortion_ = std::move(*distortion);
        std::optional<PerlinF::Parameters> weightParameters;
        for (int i = 0; i < variants; ++i) {
            auto item = create_item(root, config, rand, biomeHueShift, treeCandidates);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (*item) {
                if (!weightParameters) {
                    if (typePeriod == 0)
                        return std::unexpected(
                            BiomeException("Periodic biome typePeriod must be nonzero"));
                    auto parameters =
                        PerlinF::make_parameters(PerlinType::Perlin, octaves, 1.0f / typePeriod,
                                                 1.0, 0.0, alpha, beta);
                    if (!parameters)
                        return std::unexpected(std::move(parameters.error()));
                    weightParameters.emplace(*parameters);
                }
                result.weightedItems_.emplace_back(std::move(**item), *weightParameters,
                                                   rand.next_u64());
            }
        }
    }
    result.classify_items_();
    return result;
}

std::expected<BiomeItemDistribution, StarException>
BiomeItemDistribution::create(Assets const& assets, Json const& store) {
    BiomeItemDistribution result;
    auto mode = store.get<String>("mode").and_then(
        [](String const& name) { return enum_value<BIOME_PLACEMENT_MODE_NAMES>(name); });
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    result.mode_ = *mode;
    auto distribution = store.get<String>("distribution").and_then([](String const& name) {
        return enum_value<DISTRIBUTION_TYPE_NAMES>(name);
    });
    if (!distribution)
        return std::unexpected(std::move(distribution.error()));
    result.distribution_ = *distribution;
    auto priority = store.get<float>("priority");
    if (!priority)
        return std::unexpected(std::move(priority.error()));
    result.priority_ = *priority;
    auto probability = store.get<float>("blockProbability");
    if (!probability)
        return std::unexpected(std::move(probability.error()));
    result.blockProbability_ = *probability;
    auto seed = store.get<std::uint64_t>("blockSeed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    result.blockSeed_ = *seed;

    auto readArray = [&](String const& key) {
        return store.get(key).and_then([](Json const& value) { return value.array_ptr(); });
    };
    auto randomItems = readArray("randomItems");
    if (!randomItems)
        return std::unexpected(std::move(randomItems.error()));
    result.randomItems_.reserve((*randomItems)->size());
    for (auto const& entry : **randomItems) {
        auto item = variant_to_biome_item(assets, entry);
        if (!item)
            return std::unexpected(std::move(item.error()));
        result.randomItems_.push_back(std::move(*item));
    }

    auto readNoise = [&](String const& key) {
        return store.get(key).and_then([](Json const& config) { return PerlinF::create(config); });
    };
    auto density = readNoise("densityFunction");
    if (!density)
        return std::unexpected(std::move(density.error()));
    result.densityFunction_ = std::move(*density);
    auto distortion = readNoise("modulusDistortion");
    if (!distortion)
        return std::unexpected(std::move(distortion.error()));
    result.modulusDistortion_ = std::move(*distortion);
    {
        auto value = store.get<std::int64_t>("modulus");
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!std::in_range<int>(*value) ||
            (result.distribution_ == DistributionType::Periodic && *value == 0))
            return std::unexpected(BiomeException("Invalid stored biome modulus"));
        result.modulus_ = static_cast<int>(*value);
    }
    {
        auto value = store.get<std::int64_t>("modulusOffset");
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!std::in_range<int>(*value))
            return std::unexpected(
                BiomeException("Stored biome modulusOffset is outside the int range"));
        result.modulusOffset_ = static_cast<int>(*value);
    }
    auto weightedItems = readArray("weightedItems");
    if (!weightedItems)
        return std::unexpected(std::move(weightedItems.error()));
    result.weightedItems_.reserve((*weightedItems)->size());
    for (auto const& entry : **weightedItems) {
        auto item = entry.get(0).and_then(
            [&](Json const& config) { return variant_to_biome_item(assets, config); });
        if (!item)
            return std::unexpected(std::move(item.error()));
        auto weight =
            entry.get(1).and_then([](Json const& config) { return PerlinF::create(config); });
        if (!weight)
            return std::unexpected(std::move(weight.error()));
        result.weightedItems_.emplace_back(std::move(*item), std::move(*weight));
    }
    result.classify_items_();
    return result;
}

void BiomeItemDistribution::classify_items_() {
    // Stored distributions can mix variants. Never split their weights or
    // change the random selection; classify only the active source list.
    auto classify = [&](BiomeItem const& item) {
        if (std::holds_alternative<MicroDungeonNames>(item))
            hasDungeons_ = true;
        else
            hasDecorations_ = true;
    };
    if (distribution_ == DistributionType::Random) {
        if (blockProbability_ >= 0)
            std::ranges::for_each(randomItems_, classify);
    } else {
        std::ranges::for_each(weightedItems_, classify, &PeriodicWeightedItem::item);
    }
}

std::expected<Json, StarException> BiomeItemDistribution::to_json() const {
    auto mode = enum_name<BIOME_PLACEMENT_MODE_NAMES>(mode_);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto distribution = enum_name<DISTRIBUTION_TYPE_NAMES>(distribution_);
    if (!distribution)
        return std::unexpected(std::move(distribution.error()));
    JsonArray randomItems;
    randomItems.reserve(randomItems_.size());
    for (auto const& item : randomItems_) {
        auto json = variant_from_biome_item(item);
        if (!json)
            return json;
        randomItems.push_back(std::move(*json));
    }
    auto density = densityFunction_.to_json();
    if (!density)
        return density;
    auto distortion = modulusDistortion_.to_json();
    if (!distortion)
        return distortion;
    JsonArray weightedItems;
    weightedItems.reserve(weightedItems_.size());
    for (auto const& entry : weightedItems_) {
        auto item = variant_from_biome_item(entry.item);
        if (!item)
            return item;
        auto weight = entry.weight.to_json();
        if (!weight)
            return weight;
        weightedItems.push_back(json_pair(std::move(*item), std::move(*weight)));
    }
    JsonObject store;
    store.reserve(11);
    store.emplace("mode", *mode);
    store.emplace("distribution", *distribution);
    store.emplace("priority", priority_);
    store.emplace("blockProbability", blockProbability_);
    store.emplace("blockSeed", blockSeed_);
    store.emplace("randomItems", std::move(randomItems));
    store.emplace("densityFunction", std::move(*density));
    store.emplace("modulusDistortion", std::move(*distortion));
    store.emplace("modulus", modulus_);
    store.emplace("modulusOffset", modulusOffset_);
    store.emplace("weightedItems", std::move(weightedItems));
    return store;
}

std::size_t BiomeItemDistribution::size() const {
    return distribution_ == DistributionType::Random ? randomItems_.size() : weightedItems_.size();
}

std::optional<std::reference_wrapper<TreeVariant const>>
BiomeItemDistribution::first_tree() const& {
    if (distribution_ == DistributionType::Random) {
        for (auto const& item : randomItems_)
            if (std::holds_alternative<TreePair>(item))
                return std::cref(std::get<TreePair>(item).first);
    } else {
        for (auto const& entry : weightedItems_)
            if (std::holds_alternative<TreePair>(entry.item))
                return std::cref(std::get<TreePair>(entry.item).first);
    }
    return std::nullopt;
}

std::expected<std::optional<std::reference_wrapper<BiomeItem const>>, StarException>
BiomeItemDistribution::item_at(int x, int y) const& {
    if (distribution_ == DistributionType::Random) {
        if (randomItems_.empty() || !(static_random_float(x, y, blockSeed_) <= blockProbability_))
            return std::nullopt;
        auto item = static_random_from(randomItems_, x, y, blockSeed_);
        if (!item)
            return std::unexpected(std::move(item.error()));
        return *item;
    }

    float const sampleX = static_cast<float>(x), sampleY = static_cast<float>(y);
    auto density = densityFunction_.get(sampleX, sampleY);
    if (!density)
        return std::unexpected(std::move(density.error()));
    if (!(*density > 0))
        return std::nullopt;
    auto distortion = modulusDistortion_.get(sampleX, sampleY);
    if (!distortion)
        return std::unexpected(std::move(distortion.error()));

    // Legacy placement adds the offset as an int, then rounds to float before
    // adding noise. Wider floating-point arithmetic here would move boundaries.
    auto offsetX = static_cast<std::int64_t>(x) + modulusOffset_;
    if (!std::in_range<int>(offsetX))
        return std::unexpected(
            BiomeException("Periodic biome coordinate plus offset is outside the int range"));
    float distortedX = static_cast<float>(static_cast<int>(offsetX)) + *distortion;
    constexpr float INT_LIMIT = -static_cast<float>(std::numeric_limits<int>::min());
    if (!is_finite(distortedX) || distortedX < -INT_LIMIT || distortedX >= INT_LIMIT)
        return std::unexpected(
            BiomeException("Distorted periodic biome coordinate is outside the int range"));
    // Every coordinate is divisible by -1; evaluating INT_MIN % -1 is undefined.
    if (modulus_ != -1 && static_cast<int>(distortedX) % modulus_ != 0)
        return std::nullopt;

    float bestWeight = std::numeric_limits<float>::lowest();
    std::optional<std::reference_wrapper<BiomeItem const>> best;
    for (auto const& entry : weightedItems_) {
        auto weight = entry.weight.get(sampleX, sampleY);
        if (!weight)
            return std::unexpected(std::move(weight.error()));
        if (*weight > bestWeight) {
            bestWeight = *weight;
            best = std::cref(entry.item);
        }
    }
    return best;
}

std::expected<std::optional<BiomeItemPlacement>, StarException>
BiomeItemDistribution::item_to_place(int x, int y) const {
    auto item = item_at(x, y);
    if (!item)
        return std::unexpected(std::move(item.error()));
    if (!*item)
        return std::nullopt;
    return std::expected<std::optional<BiomeItemPlacement>, StarException>(std::in_place,
                                                                           std::in_place,
                                                                           (**item).get(),
                                                                           Vec2I(x, y), priority_);
}

}  // namespace Star
