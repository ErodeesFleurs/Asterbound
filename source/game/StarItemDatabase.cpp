import star.json_extra;
import star.json;
import star.json_codec;
import star.thread;
import star.data_stream;
import star.bi_map;
import star.ordered_map;
import star.lru_cache;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.set;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.id_map;
import star.rpc_promise;
import star.lua;
import star.spline;
import star.a_star;
import star.audio;
import star.map;

import star.lua_root;
import star.lua_components;
import star.lua_actor_movement_component;
import star.drawable;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_recipe;
import star.player;
import star.player_inventory;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.resource_graph;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.mobile_entity;
import star.scripted_entity;
import star.game_timers;
import star.item_drop;
import star.augment_item;
import star.non_rotated_drawables_item;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.actor_movement_controller;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.beam_item;
import star.status_effect_item;
import star.fireable_item;
import star.swingable_item;
import star.durability_item;
import star.pointable_item;
import star.mixer;
import star.entity_rendering_types;
import star.animation;
import star.particle;
import star.entity_rendering;
struct PreviewTile;
import star.preview_tile_tool;
import star.tools;
import star.effect_source_item;
import star.previewable_item;
import star.armors;
import star.utility_lua_bindings;
import star.rebuilder;

import star.thrown_item;
import star.object_item;
import star.unlock_item;
import star.blueprint_item;
import star.codex_item;
import star.currency_item;
import star.consumable_item;
import star.inspection_tool;
import star.instrument_item;
import star.liquid_item;
import star.material_item;
import star.active_item;
import star.flashlight;
import star.tilling_tool;
import star.config_lua_bindings;
import star.root_lua_bindings;
import star.item_lua_bindings;
import star.codex_database;
import star.codex;
import star.object_database;
import star.material_database;
import star.image_metadata_database;
import star.versioning_database;

import star.math_common;
import star.algorithm;
import star.output_proxy;

namespace Star {

namespace {

// Synchronous one-shot scripts settle shutdown while the caller still owns the
// Lua lock. A shutdown error remains primary, with the earlier error as context.
template <typename Invoke, typename Result>
concept item_script_invocation =
    std::invocable<Invoke> &&
    std::same_as<std::invoke_result_t<Invoke>, std::expected<std::optional<Result>, StarException>>;

template <typename Ret, item_script_invocation<Ret> Invoke>
std::expected<std::optional<Ret>, StarException> invoke_item_script(LuaBaseComponent& script,
                                                                    Invoke&& invoke) {
    auto result = script.init().and_then([&](bool) { return std::forward<Invoke>(invoke)(); });
    auto cleaned = script.uninit();
    if (!cleaned) {
        if (!result)
            return std::unexpected(
                cleaned.error().with_context(Star::print_exception(result.error(), true)));
        return std::unexpected(std::move(cleaned.error()));
    }
    return result;
}

template <typename Key>
concept recipe_stock_key = std::same_as<Key, ItemDescriptor> || std::same_as<Key, String>;

template <typename Projection, typename Key>
concept recipe_key_projection = requires(Projection& project, ItemDescriptor const& input) {
    requires std::same_as<std::remove_cvref_t<decltype(project(input))>, Key>;
};

template <recipe_stock_key Key, recipe_key_projection<Key> Projection>
std::uint64_t ingredient_batch_limit(std::span<ItemDescriptor const> inputs,
                                     HashMap<Key, std::uint64_t> const& stock, std::uint64_t limit,
                                     Projection project) {
    HashMap<Key, std::uint64_t> required;
    for (auto const& input : inputs) {
        auto count = input.count();
        if (!count)
            continue;
        auto& total = required.try_emplace(project(input), 0).first->second;
        if (count > std::numeric_limits<std::uint64_t>::max() - total)
            return 0;
        total += count;
    }
    for (auto const& [key, total] : required) {
        auto available = stock.value(key, 0);
        if (available < total)
            return 0;
        limit = std::min(limit, available / total);
    }
    return limit;
}

}  // namespace

std::uint64_t ItemDatabase::get_count_of_item(RecipeStock const& bag, ItemDescriptor const& item,
                                              bool exactMatch) {
    return exactMatch ? bag.byParameters.value(item.singular(), 0)
                      : bag.byName.value(item.name(), 0);
}

RecipeStock ItemDatabase::normalize_bag(std::span<std::shared_ptr<Item> const> bag) {
    RecipeStock stock;
    for (auto const& item : bag) {
        if (item && !item->empty())
            stock.add(item->descriptor());
    }
    return stock;
}

HashSet<ItemRecipe> ItemDatabase::recipes_from_subset(
    RecipeStock const& normalizedBag, StringMap<std::uint64_t> const& availableCurrencies,
    HashSet<ItemRecipe> const& subset, StringSet const& allowedTypes) {
    HashSet<ItemRecipe> result;
    for (auto const& recipe : subset) {
        if ((allowedTypes.empty() || recipe.groups.empty() ||
             recipe.groups.has_intersection(allowedTypes)) &&
            can_make_recipe(recipe, normalizedBag, availableCurrencies))
            result.add(recipe);
    }
    return result;
}

std::expected<String, StarException>
ItemDatabase::gui_filter_string(std::shared_ptr<Item> const& item) {
    auto lowered = (item->name() + item->friendly_name() + item->description()).to_lower();
    if (!lowered)
        return std::unexpected(std::move(lowered.error()));
    auto split = lowered->split_any(" ,.?*\\+/|\t");
    if (!split)
        return std::unexpected(std::move(split.error()));
    return split->join("");
}

std::expected<bool, StarException>
ItemDatabase::craft_recipe(Player& player, ItemRecipe const& recipe, std::uint64_t batches) const {
    if (!batches || recipe.output.is_empty() ||
        recipe.output.count() > std::numeric_limits<std::uint64_t>::max() / batches)
        return false;
    if (!player.is_admin()) {
        auto consumed = player.inventory()->consume_recipe(recipe, batches);
        if (!consumed || !*consumed)
            return consumed;
    }
    auto remaining = recipe.output.count() * batches;
    while (remaining) {
        auto product = item(recipe.output.with_count(remaining));
        if (!product)
            return std::unexpected(std::move(product.error()));
        if (!*product || !(*product)->count() || (*product)->count() > remaining)
            return std::unexpected(RecipeException("Invalid crafted stack size"));
        remaining -= (*product)->count();
        if (auto given = player.give_item(*product); !given)
            return std::unexpected(std::move(given.error()));
        for (auto const& [collection, name] : recipe.collectables) {
            if (auto added = player.add_collectable(collection, name); !added)
                return std::unexpected(std::move(added.error()));
        }
    }
    return true;
}

bool ItemDatabase::can_make_recipe(ItemRecipe const& recipe,
                                   RecipeStock const& availableIngredients,
                                   StringMap<std::uint64_t> const& availableCurrencies) {
    return max_craftable_in_bag(availableIngredients, availableCurrencies, recipe) != 0;
}

ItemDatabase::ItemDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, Root& root)
    : assets_(std::move(assets)),
      root_(root),
      itemCache_(root.random()) {}

std::expected<std::shared_ptr<ItemDatabase>, StarException>
ItemDatabase::create(ResourceInputs<ItemDatabase> const& inputs, Root& root) {
    auto const& assets = inputs.get<Assets>();
    auto& logger = root.logger();
    auto database = std::make_shared<ItemDatabase>(ConstructionKey{}, inputs.owner<Assets>(), root);
    auto luaRoot = LuaRoot::create(root);
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    database->luaRoot_ = std::move(*luaRoot);
    auto scanned = database->scan_items_(assets);
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    auto objects = database->add_object_items_(inputs, logger);
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    auto codexes = database->add_codexes_(assets, inputs.get<CodexDatabase>(), logger);
    if (!codexes)
        return std::unexpected(std::move(codexes.error()));
    // Builders can query the complete base catalog without re-entering Root's
    // still-unpublished ItemDatabase loader.
    auto rebuilder = Rebuilder::create(assets, root, "item", std::cref(*database));
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    database->rebuilder_ = std::move(*rebuilder);
    auto recipes = database->scan_recipes_(assets, logger);
    if (!recipes)
        return std::unexpected(std::move(recipes.error()));
    auto blueprints = database->add_blueprints_(assets, logger);
    if (!blueprints)
        return std::unexpected(std::move(blueprints.error()));
    return database;
}

void ItemDatabase::cleanup() {
    std::lock_guard lock(cacheMutex_);
    itemCache_.cleanup([](ItemCacheEntry const&, std::shared_ptr<Item> const& item) {
        return item.use_count() != 1;
    });
}

std::expected<ItemDescriptor, StarException>
ItemDatabase::load_descriptor_(Json const& store) const {
    auto versioning = root_.content().get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    return ItemDescriptor::load_store(**versioning, store);
}

std::expected<std::shared_ptr<Item>, StarException>
ItemDatabase::disk_load(Json const& store) const {
    if (store.is_null())
        return std::shared_ptr<Item>();
    auto descriptor = load_descriptor_(store);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    return item(std::move(*descriptor));
}

std::expected<std::shared_ptr<Item>, StarException>
ItemDatabase::from_json(Json const& spec) const {
    auto descriptor = ItemDescriptor::create(spec);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    return item(std::move(*descriptor));
}

std::expected<Json, StarException>
ItemDatabase::disk_store(std::shared_ptr<Item const> const& item) const {
    if (!item)
        return Json();
    auto versioning = root_.content().get<VersioningDatabase>();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    return item->descriptor().disk_store(**versioning);
}

Json ItemDatabase::to_json(std::shared_ptr<Item const> const& item) const {
    if (item)
        return item->descriptor().to_json();
    else
        return Json();
}

bool ItemDatabase::has_item(String const& itemName) const {
    return items_.contains(itemName);
}

std::expected<ItemType, StarException> ItemDatabase::item_type(String const& itemName) const {
    auto data = item_data_(itemName);
    if (!data)
        return std::unexpected(std::move(data.error()));
    return (*data)->type;
}

std::expected<String, StarException>
ItemDatabase::item_friendly_name(String const& itemName) const {
    auto data = item_data_(itemName);
    if (!data)
        return std::unexpected(std::move(data.error()));
    return (*data)->friendlyName;
}

std::expected<StringSet, StarException> ItemDatabase::item_tags(String const& itemName) const {
    auto data = item_data_(itemName);
    if (!data)
        return std::unexpected(std::move(data.error()));
    return (*data)->itemTags;
}

std::expected<ItemDatabase::ItemConfig, StarException>
ItemDatabase::item_config(String const& itemName, Json parameters, std::optional<float> level,
                          std::optional<std::uint64_t> seed) const {
    auto data = item_data_(itemName);
    if (!data)
        return std::unexpected(std::move(data.error()));
    return build_item_config_(**data, std::move(parameters), level, seed);
}

std::expected<ItemDatabase::ItemConfig, StarException>
ItemDatabase::build_item_config_(ItemData const& data, Json parameters, std::optional<float> level,
                                 std::optional<std::uint64_t> seed) const {
    auto loaded = [&]() -> std::expected<ItemConfig, StarException> {
        ItemConfig config{data.directory, data.config, std::move(parameters)};
        auto builder = config.config.opt<String>("builder");
        if (!builder)
            return std::unexpected(std::move(builder.error()));
        if (!*builder)
            return config;

        std::unique_lock locker(luaMutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        auto luaRoot = luaRoot_;
        auto context = luaRoot->create_context(**builder);
        if (!context)
            return std::unexpected(std::move(context.error()));
        auto rootCallbacks = lua_bindings::make_root_callbacks(root_, std::cref(*this));
        if (!rootCallbacks)
            return std::unexpected(std::move(rootCallbacks.error()));
        auto setRoot = context->set_callbacks("root", *rootCallbacks);
        if (!setRoot)
            return std::unexpected(std::move(setRoot.error()));
        auto utilityCallbacks =
            lua_bindings::make_utility_callbacks(root_.random(), root_.logger(), root_.log_map());
        if (!utilityCallbacks)
            return std::unexpected(std::move(utilityCallbacks.error()));
        auto setUtility = context->set_callbacks("sb", *utilityCallbacks);
        if (!setUtility)
            return std::unexpected(std::move(setUtility.error()));
        auto built =
            context->invoke_path<LuaTupleReturn<Json, Json>>("build", config.directory,
                                                             config.config, config.parameters,
                                                             level, seed);
        if (!built)
            return std::unexpected(std::move(built.error()));
        config.config = std::move(std::get<0>(*built));
        config.parameters = std::move(std::get<1>(*built));
        return config;
    }();
    if (!loaded && data.assetConfig) {
        return std::unexpected(assets_->with_asset_context(std::move(loaded.error()),
                                                           data.sourcePath,
                                                           "Loading item configuration"));
    }
    return loaded;
}

std::expected<std::optional<String>, StarException>
ItemDatabase::item_file(String const& itemName) const {
    auto entry = items_.find_ref(itemName);
    if (!entry)
        return std::optional<String>{};
    auto const& data = *entry->get();
    return std::optional<String>(data.sourcePath.empty() ? data.directory : data.sourcePath);
}

std::expected<std::shared_ptr<Item>, StarException>
ItemDatabase::item_shared(ItemDescriptor descriptor, std::optional<float> level,
                          std::optional<std::uint64_t> seed) const {
    if (!descriptor)
        return std::shared_ptr<Item>();
    ItemCacheEntry const entry{std::move(descriptor), level, seed};
    std::unique_lock locker(cacheMutex_);
    auto cached = itemCache_.find_ref(entry);
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    if (*cached)
        return (*cached)->get();
    locker.unlock();
    auto reads = root_.content().observe(*this);
    auto created = try_create_item_(std::get<0>(entry), level, seed);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto builtSeed = (*created)->parameters().opt<std::uint64_t>("seed");
    if (!builtSeed)
        return std::unexpected(std::move(builtSeed.error()));
    // Cache by the request, not the builder's output. An unseeded request
    // that generates a seed must neither reuse nor seed a cache entry.
    if (!seed && *builtSeed)
        return created;
    locker.lock();
    auto stored = itemCache_.get(entry, [&](ItemCacheEntry const&) { return std::move(*created); });
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    return stored->get();
}

std::expected<std::shared_ptr<Item>, StarException>
ItemDatabase::item(ItemDescriptor descriptor, std::optional<float> level,
                   std::optional<std::uint64_t> seed, bool ignoreInvalid) const {
    if (!descriptor)
        return std::shared_ptr<Item>();
    return try_create_item_(descriptor, level, seed, ignoreInvalid);
}

HashSet<ItemRecipe> ItemDatabase::recipes_for_output_item(String const& itemName) const {
    HashSet<ItemRecipe> result;
    for (auto const& recipe : recipes_)
        if (recipe.output.name() == itemName)
            result.add(recipe);
    return result;
}

HashSet<ItemRecipe>
ItemDatabase::recipes_from_bag_contents(RecipeStock const& bag,
                                        StringMap<std::uint64_t> const& availableCurrencies,
                                        StringSet const& allowedTypes) const {
    return recipes_from_subset(bag, availableCurrencies, recipes_, allowedTypes);
}

std::uint64_t ItemDatabase::max_craftable_in_bag(RecipeStock const& stock,
                                                 StringMap<std::uint64_t> const& currencies,
                                                 ItemRecipe const& recipe) {
    if (recipe.output.is_empty())
        return 0;
    return std::min(max_affordable_batches(stock, currencies, recipe),
                    std::numeric_limits<std::uint64_t>::max() / recipe.output.count());
}

std::uint64_t ItemDatabase::max_affordable_batches(RecipeStock const& stock,
                                                   StringMap<std::uint64_t> const& currencies,
                                                   ItemRecipe const& recipe) {
    auto limit = std::numeric_limits<std::uint64_t>::max();
    for (auto const& [name, amount] : recipe.currencyInputs) {
        if (amount) {
            limit = std::min(limit, currencies.value(name, 0) / amount);
            if (!limit)
                return 0;
        }
    }
    if (recipe.inputs.empty())
        return limit;
    if (recipe.inputs.size() == 1) {
        auto const& input = recipe.inputs.front();
        return input.count()
                   ? std::min(limit, get_count_of_item(stock, input, recipe.matchInputParameters) /
                                         input.count())
                   : limit;
    }
    if (recipe.matchInputParameters)
        return ingredient_batch_limit(recipe.inputs, stock.byParameters, limit,
                                      [](ItemDescriptor const& input) { return input.singular(); });
    return ingredient_batch_limit(recipe.inputs, stock.byName, limit,
                                  [](ItemDescriptor const& input) -> String const& {
                                      return input.name();
                                  });
}

ItemRecipe
ItemDatabase::get_precise_recipe_for_materials(String const& group,
                                               std::span<std::shared_ptr<Item> const> bag,
                                               StringMap<std::uint64_t> const& currencies) const {
    RecipeStock stock;
    if (bag.size() <= 1) {
        stock = normalize_bag(bag);
    } else {
        // Different slots can refer to the same physical stack. Count it only once.
        using Slot = std::reference_wrapper<std::shared_ptr<Item> const>;
        HashSet<Slot, std::hash<std::shared_ptr<Item>>, std::equal_to<std::shared_ptr<Item>>> seen;
        for (auto const& item : bag) {
            if (item && !item->empty() && seen.add(std::cref(item)))
                stock.add(item->descriptor());
        }
    }
    std::optional<std::reference_wrapper<ItemRecipe const>> best;
    // Each count is 64-bit, and several distinct ingredient counts can add a carry.
    using Score = std::pair<std::size_t, std::uint64_t>;
    Score bestScore{};
    for (auto const& recipe : recipes_) {
        if (!recipe.groups.contains(group) || !can_make_recipe(recipe, stock, currencies))
            continue;
        if (!std::ranges::all_of(bag, [&](std::shared_ptr<Item> const& item) {
                return !item || item->empty() ||
                       std::ranges::any_of(recipe.inputs, [&](ItemDescriptor const& input) {
                           return item->matches(input, recipe.matchInputParameters);
                       });
            }))
            continue;
        Score score{};
        for (auto const& input : recipe.inputs) {
            score.second += input.count();
            score.first += score.second < input.count();
        }
        if (!best || score > bestScore ||
            (score == bestScore && recipe.sourcePath.utf8() < best->get().sourcePath.utf8())) {
            best = std::cref(recipe);
            bestScore = score;
        }
    }
    return best ? best->get() : ItemRecipe{};
}

std::expected<ItemRecipe, StarException> ItemDatabase::parse_recipe(Json const& config) const {
    RecipeDefaultDuration defaultDuration;
    return parse_recipe_(config, defaultDuration);
}

std::expected<ItemRecipe, StarException>
ItemDatabase::parse_recipe_(Json const& config, RecipeDefaultDuration& defaultDuration) const {
    auto parsed = [&]() -> std::expected<ItemRecipe, StarException> {
        ItemRecipe res;
        auto currencies =
            config.get("currencyInputs", JsonObject()).and_then([](Json const& value) {
                return json_to_map_v<StringMap<std::uint64_t>>(value, [](Json const& entry) {
                    return entry.as<std::uint64_t>();
                });
            });
        if (!currencies)
            return std::unexpected(std::move(currencies.error()));
        res.currencyInputs = std::move(*currencies);
        auto inputs = config.get<JsonArray>("input");
        if (!inputs)
            return std::unexpected(std::move(inputs.error()));
        for (auto const& input : *inputs) {
            auto id = ItemDescriptor::create(input);
            if (!id)
                return std::unexpected(std::move(id.error()));
            auto type = item_type(id->name());
            if (!type)
                return std::unexpected(std::move(type.error()));
            if (*type == ItemType::CurrencyItem) {
                auto shared = item_shared(*id, {}, {});
                if (!shared)
                    return std::unexpected(std::move(shared.error()));
                auto currency = as<CurrencyItem>(std::move(*shared));
                if (!currency)
                    return std::unexpected(
                        RecipeException::format("Recipe input '{}' did not produce a currency item",
                                                id->name()));
                auto& total = res.currencyInputs[currency->currency_type()];
                auto value = currency->currency_value();
                if (value &&
                    id->count() > (std::numeric_limits<std::uint64_t>::max() - total) / value)
                    return std::unexpected(
                        RecipeException("Currency requirement exceeds supported range"));
                total += id->count() * value;
            } else {
                res.inputs.push_back(std::move(*id));
            }
        }
        auto outputConfig = config.get("output");
        if (!outputConfig)
            return std::unexpected(std::move(outputConfig.error()));
        auto output = ItemDescriptor::create(*outputConfig);
        if (!output)
            return std::unexpected(std::move(output.error()));
        if (output->is_empty())
            return std::unexpected(RecipeException("Recipe requires a nonempty output"));
        res.output = std::move(*output);
        auto duration = config.opt<float>("duration");
        if (!duration)
            return std::unexpected(std::move(duration.error()));
        if (*duration) {
            res.duration = **duration;
        } else {
            if (!defaultDuration) {
                defaultDuration.emplace(
                    assets_->json("/items/defaultParameters.config:defaultCraftDuration")
                        .and_then(&Json::as<float>)
                        .transform_error([&assets = *assets_](StarException error) {
                            return assets.with_asset_context(std::move(error),
                                                             "/items/defaultParameters.config",
                                                             "Loading recipe defaults");
                        }));
            }
            if (!*defaultDuration)
                return std::unexpected(defaultDuration->error());
            res.duration = **defaultDuration;
        }
        auto groups = config.get("groups", JsonArray()).and_then([](Json const& value) {
            return value.as<StringSet>();
        });
        if (!groups)
            return std::unexpected(std::move(groups.error()));
        res.groups = std::move(*groups);
        auto outputItem = item_shared(res.output, {}, {});
        if (!outputItem)
            return std::unexpected(std::move(outputItem.error()));
        if (!*outputItem)
            return std::unexpected(RecipeException("Recipe output did not produce an item"));
        res.outputRarity = (*outputItem)->rarity();
        auto filter = gui_filter_string(*outputItem);
        if (!filter)
            return std::unexpected(std::move(filter.error()));
        res.guiFilterString = std::move(*filter);
        auto collectables =
            config.get("collectables", JsonObject()).and_then([](Json const& value) {
                return json_to_map_v<StringMap<String>>(value, [](Json const& entry) {
                    return entry.as<String>();
                });
            });
        if (!collectables)
            return std::unexpected(std::move(collectables.error()));
        res.collectables = std::move(*collectables);
        auto match = config.get<bool>("matchInputParameters", false);
        if (!match)
            return std::unexpected(std::move(match.error()));
        res.matchInputParameters = *match;
        return res;
    }();
    if (!parsed && parsed.error().is<JsonException>())
        return std::unexpected(RecipeException("Recipe missing required ingredient",
                                               ExceptionDiagnostic(parsed.error())));
    return parsed;
}

HashSet<ItemRecipe> const& ItemDatabase::all_recipes() const {
    return recipes_;
}

HashSet<ItemRecipe> ItemDatabase::all_recipes(StringSet const& types) const {
    HashSet<ItemRecipe> result;
    for (auto const& recipe : recipes_) {
        if (recipe.groups.has_intersection(types))
            result.add(recipe);
    }
    return result;
}

std::expected<std::shared_ptr<Item>, StarException>
ItemDatabase::apply_augment(std::shared_ptr<Item> const& item, AugmentItem& augment) const {
    if (!item)
        return item;
    std::unique_lock locker(luaMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    LuaBaseComponent script(root_);
    auto setup = [&]() -> std::expected<void, StarException> {
        auto removed = script.remove_callbacks("root");
        if (!removed)
            return std::unexpected(std::move(removed.error()));
        auto rootCallbacks = lua_bindings::make_root_callbacks(root_, std::cref(*this));
        if (!rootCallbacks)
            return std::unexpected(std::move(rootCallbacks.error()));
        if (auto added = script.add_callbacks("root", std::move(*rootCallbacks)); !added)
            return std::unexpected(std::move(added.error()));
        if (auto set = script.set_lua_root(luaRoot_); !set)
            return std::unexpected(std::move(set.error()));
        auto scripts = augment.augment_scripts();
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        if (auto set = script.set_scripts(std::move(*scripts)); !set)
            return std::unexpected(std::move(set.error()));
        auto itemCallbacks = lua_bindings::make_item_callbacks(augment);
        if (!itemCallbacks)
            return std::unexpected(std::move(itemCallbacks.error()));
        if (auto added = script.add_callbacks("item", std::move(*itemCallbacks)); !added)
            return std::unexpected(std::move(added.error()));
        auto configCallbacks =
            lua_bindings::make_config_callbacks([&augment](String const& name, Json const& def) {
                return augment.instance_value(name, def);
            });
        if (!configCallbacks)
            return std::unexpected(std::move(configCallbacks.error()));
        return script.add_callbacks("config", std::move(*configCallbacks));
    }();
    if (!setup)
        return std::unexpected(std::move(setup.error()));
    auto luaResult =
        invoke_item_script<LuaTupleReturn<Json, std::optional<std::uint64_t>>>(script, [&] {
            return script.invoke<
                LuaTupleReturn<Json, std::optional<std::uint64_t>>>("apply",
                                                                    item->descriptor().to_json());
        });
    locker.unlock();
    if (!luaResult)
        return std::unexpected(std::move(luaResult.error()));
    if (*luaResult && !std::get<0>(**luaResult).is_null()) {
        auto taken = augment.take(std::get<1>(**luaResult).value_or(1));
        if (!taken)
            return std::unexpected(std::move(taken.error()));
        auto descriptor = ItemDescriptor::create(std::get<0>(**luaResult));
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        return ItemDatabase::item(std::move(*descriptor), {}, {}, false);
    }
    return item;
}

std::expected<bool, StarException> ItemDatabase::age_item(std::shared_ptr<Item>& item,
                                                          double aging) const {
    if (!item)
        return false;
    auto data = item_data_(item->name());
    if (!data)
        return std::unexpected(std::move(data.error()));
    if ((*data)->agingScripts.empty())
        return false;
    ItemDescriptor original = item->descriptor();
    std::unique_lock locker(luaMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    LuaBaseComponent script(root_);
    auto removed = script.remove_callbacks("root");
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    auto callbacks = lua_bindings::make_root_callbacks(root_, std::cref(*this));
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    if (auto added = script.add_callbacks("root", std::move(*callbacks)); !added)
        return std::unexpected(std::move(added.error()));
    if (auto set = script.set_lua_root(luaRoot_); !set)
        return std::unexpected(std::move(set.error()));
    if (auto set = script.set_scripts((*data)->agingScripts); !set)
        return std::unexpected(std::move(set.error()));
    auto agedJson = invoke_item_script<Json>(script, [&] {
        return script.invoke<Json>("ageItem", original.to_json(), aging);
    });
    locker.unlock();
    if (!agedJson)
        return std::unexpected(std::move(agedJson.error()));
    if (!*agedJson)
        return false;
    auto aged = ItemDescriptor::create(**agedJson);
    if (!aged)
        return std::unexpected(std::move(aged.error()));
    if (*aged != original) {
        auto replacement = ItemDatabase::item(*aged, {}, {}, false);
        if (!replacement)
            return std::unexpected(std::move(replacement.error()));
        item = std::move(*replacement);
        return true;
    }
    return false;
}

List<String> ItemDatabase::all_items() const {
    return items_.keys();
}

std::expected<std::shared_ptr<Item>, StarException>
ItemDatabase::create_item_(ItemType type, ItemConfig const& config) const {
    switch (type) {
        case ItemType::Generic:
            return GenericItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::LiquidItem:
            return LiquidItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::MaterialItem:
            return MaterialItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::ObjectItem:
            return ObjectItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::CurrencyItem:
            return CurrencyItem::create(root_, config.config, config.directory);
        case ItemType::MiningTool:
            return MiningTool::create(root_, config.config, config.directory, config.parameters);
        case ItemType::Flashlight:
            return Flashlight::create(root_, config.config, config.directory, config.parameters);
        case ItemType::WireTool:
            return WireTool::create(root_, config.config, config.directory, config.parameters);
        case ItemType::BeamMiningTool:
            return BeamMiningTool::create(root_, config.config, config.directory,
                                          config.parameters);
        case ItemType::PaintingBeamTool:
            return PaintingBeamTool::create(root_, config.config, config.directory,
                                            config.parameters);
        case ItemType::TillingTool:
            return TillingTool::create(root_, config.config, config.directory, config.parameters);
        case ItemType::HarvestingTool:
            return HarvestingTool::create(root_, config.config, config.directory,
                                          config.parameters);
        case ItemType::HeadArmor:
            return HeadArmor::create(root_, config.config, config.directory, config.parameters);
        case ItemType::ChestArmor:
            return ChestArmor::create(root_, config.config, config.directory, config.parameters);
        case ItemType::LegsArmor:
            return LegsArmor::create(root_, config.config, config.directory, config.parameters);
        case ItemType::BackArmor:
            return BackArmor::create(root_, config.config, config.directory, config.parameters);
        case ItemType::Consumable:
            return ConsumableItem::create(root_, config.config, config.directory,
                                          config.parameters);
        case ItemType::Blueprint:
            return BlueprintItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::Codex:
            return CodexItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::InspectionTool:
            return InspectionTool::create(root_, config.config, config.directory,
                                          config.parameters);
        case ItemType::InstrumentItem:
            return InstrumentItem::create(root_, config.config, config.directory,
                                          config.parameters);
        case ItemType::ThrownItem:
            return ThrownItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::UnlockItem:
            return UnlockItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::ActiveItem:
            return ActiveItem::create(root_, config.config, config.directory, config.parameters);
        case ItemType::AugmentItem:
            return AugmentItem::create(root_, config.config, config.directory, config.parameters);
        default:
            return std::unexpected(
                ItemException::format("Unknown item type {}", static_cast<int>(type)));
    }
}

std::expected<std::shared_ptr<Item>, StarException>
ItemDatabase::try_create_item_(ItemDescriptor const& descriptor, std::optional<float> level,
                               std::optional<std::uint64_t> seed, bool ignoreInvalid) const {
    auto construct = [&](ItemData const& entry, Json parameters, std::optional<float> itemLevel,
                         std::optional<std::uint64_t> itemSeed) {
        auto item = build_item_config_(entry, std::move(parameters), itemLevel, itemSeed)
                        .and_then([&](ItemConfig const& config) {
                            AssetReferenceScope reference(entry.origin);
                            return create_item_(entry.type, config);
                        });
        if (item)
            (*item)->origin_ = entry.origin;
        return item;
    };
    auto instantiate =
        [&](ItemDescriptor const& current) -> std::expected<std::shared_ptr<Item>, StarException> {
        auto data =
            items_.get(current.name())
                .transform([](std::reference_wrapper<std::shared_ptr<ItemData const> const> entry) {
                    return entry.get();
                });
        if (!data)
            return std::unexpected(std::move(data.error()));
        auto const& entry = **data;
        auto item = construct(entry, current.parameters(), level, seed);
        if (!item && !entry.sourcePath.empty()) {
            return std::unexpected(assets_->with_asset_context(std::move(item.error()),
                                                               entry.sourcePath,
                                                               "Constructing item"));
        }
        return item;
    };
    auto initial = [&]() -> std::expected<std::shared_ptr<Item>, StarException> {
        std::optional<ItemDescriptor> restored;
        if (descriptor.name() == "perfectlygenericitem") {
            auto stored = descriptor.parameters().find("genericItemStorage");
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            if (*stored) {
                auto decoded = ItemDescriptor::create((*stored)->get());
                if (!decoded)
                    return std::unexpected(std::move(decoded.error()));
                restored = std::move(*decoded);
            }
        }
        auto result = instantiate(restored ? *restored : descriptor);
        if (!result)
            return std::unexpected(std::move(result.error()));
        (*result)->set_count(descriptor.count());
        return result;
    }();
    if (initial || ignoreInvalid)
        return initial;
    StarException originalError = std::move(initial.error());
    std::shared_ptr<Item> result;
    auto rebuilt =
        rebuilder_->rebuild(descriptor.to_json(), originalError,
                            [&](Json const& store) -> std::expected<void, StarException> {
                                auto recoveredDescriptor = ItemDescriptor::create(store);
                                if (!recoveredDescriptor)
                                    return std::unexpected(std::move(recoveredDescriptor.error()));
                                auto recovered = instantiate(*recoveredDescriptor);
                                if (!recovered)
                                    return std::unexpected(std::move(recovered.error()));
                                (*recovered)->set_count(recoveredDescriptor->count());
                                result = std::move(*recovered);
                                return {};
                            });
    if (!rebuilt)
        return std::unexpected(std::move(rebuilt.error()));
    if (*rebuilt)
        return result;
    auto logged =
        root_.logger().error_exception(Star::format("Could not {} item '{}' (count {})",
                                                    descriptor.name() == "perfectlygenericitem"
                                                        ? "re-instantiate"
                                                        : "instantiate",
                                                    descriptor.name(), descriptor.count()),
                                       ExceptionDiagnostic(originalError));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    if (root_.logger().loggable(LogLevel::Debug)) {
        auto descriptorText = descriptor.to_json().repr();
        if (!descriptorText)
            return std::unexpected(std::move(descriptorText.error()));
        if (auto details = root_.logger().debug("Item descriptor: {}", *descriptorText); !details)
            return std::unexpected(std::move(details.error()));
    }
    auto fallbackData = item_data_("perfectlygenericitem");
    if (!fallbackData)
        return std::unexpected(std::move(fallbackData.error()));
    Json fallbackParameters = descriptor.parameters();
    auto fallbackLevel = level;
    auto fallbackSeed = seed;
    if (descriptor.name() != "perfectlygenericitem") {
        auto stored = descriptor.to_json().erase("count");
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        fallbackParameters =
            JsonObject{{"genericItemStorage", std::move(*stored)},
                       {"shortdescription", descriptor.name()},
                       {"description", "Reinstall the parent mod to return this item to normal"}};
        fallbackLevel.reset();
        fallbackSeed.reset();
    }
    auto fallback =
        construct(**fallbackData, std::move(fallbackParameters), fallbackLevel, fallbackSeed);
    if (!fallback)
        return std::unexpected(std::move(fallback.error()));
    (*fallback)->set_count(descriptor.count());
    return fallback;
}

std::expected<std::shared_ptr<ItemDatabase::ItemData const>, StarException>
ItemDatabase::item_data_(String const& name) const {
    if (auto entry = items_.find_ref(name))
        return entry->get();
    return std::unexpected(ItemException::format("No such item '{}'", name));
}

std::expected<void, StarException> ItemDatabase::add_item_set_(Assets const& assets, ItemType type,
                                                               ItemPaths const& files) {
    for (auto const& assetFile : files) {
        auto const& file = assetFile.string();
        auto loaded = [&]() -> std::expected<std::pair<String, ItemData>, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto name = config->get<String>("itemName");
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto friendlyName = config->get<String>("shortdescription", {});
            if (!friendlyName)
                return std::unexpected(std::move(friendlyName.error()));
            auto tags = config->get("itemTags", JsonArray{}).and_then([](Json const& value) {
                return value.as<StringSet>();
            });
            if (!tags)
                return std::unexpected(std::move(tags.error()));
            auto scripts =
                config->get("itemAgingScripts", JsonArray{}).and_then([](Json const& value) {
                    return value.as<StringList>();
                });
            if (!scripts)
                return std::unexpected(std::move(scripts.error()));
            auto directory = AssetPath::directory(file);
            for (auto& script : *scripts)
                script = AssetPath::relative_to(directory, script);
            return std::pair(std::move(*name),
                             ItemData{type, std::move(*friendlyName), std::move(*tags),
                                      std::move(*scripts), std::move(*config), std::move(directory),
                                      file, assets.origin(file), true});
        }();
        if (!loaded)
            return std::unexpected(
                ItemException(Star::format("Could not load item asset {}", file),
                              ExceptionDiagnostic(
                                  assets.with_asset_context(std::move(loaded.error()), file,
                                                            "Loading item asset"))));
        auto [entry, inserted] = items_.try_emplace(std::move(loaded->first));
        if (!inserted)
            return std::unexpected(
                assets.with_asset_context(ItemException::format("Duplicate item name '{}' found",
                                                                entry->first),
                                          file, "Loading item asset"));
        entry->second = std::make_shared<ItemData const>(std::move(loaded->second));
    }
    return {};
}

std::expected<void, StarException> ItemDatabase::add_object_drop_item_(Assets const& assets,
                                                                       Logger& logger,
                                                                       ObjectConfig const& object) {
    auto const& objectConfig = object.config;
    auto name = objectConfig.get<String>("objectName");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto friendlyName = objectConfig.get<String>("shortdescription", {});
    if (!friendlyName)
        return std::unexpected(std::move(friendlyName.error()));
    auto tags = objectConfig.get("itemTags", JsonArray{}).and_then([](Json const& value) {
        return value.as<StringSet>();
    });
    if (!tags)
        return std::unexpected(std::move(tags.error()));
    auto scripts =
        objectConfig.get("itemAgingScripts", JsonArray{}).and_then([](Json const& value) {
            return value.as<StringList>();
        });
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    auto config = objectConfig.as<JsonObject>();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (!config->contains("inventoryIcon")) {
        auto icon = assets.json("/objects/defaultParameters.config:missingIcon");
        if (!icon)
            return std::unexpected(assets.with_asset_context(std::move(icon.error()),
                                                             "/objects/defaultParameters.config",
                                                             "Loading object item defaults"));
        (*config)["inventoryIcon"] = std::move(*icon);
        auto logged = logger.warn("Missing inventoryIcon for {}, using default", *name);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    (*config)["itemName"] = *name;
    if (!config->contains("tooltipKind"))
        (*config)["tooltipKind"] = "object";
    if (!config->contains("printable"))
        (*config)["printable"] = config->contains("price");
    // Object scripts cannot run in the fireable ObjectItem's script context.
    config->remove("scripts");
    auto [entry, inserted] = items_.try_emplace(std::move(*name));
    if (!inserted)
        return std::unexpected(
            ItemException::format("Object drop '{}' shares name with existing item", entry->first));
    entry->second = std::make_shared<ItemData const>(
        ItemData{ItemType::ObjectItem, std::move(*friendlyName), std::move(*tags),
                 std::move(*scripts), std::move(*config), AssetPath::directory(object.path),
                 object.path, object.origin});
    return {};
}

std::expected<void, StarException> ItemDatabase::scan_items_(Assets const& assets) {
    static constexpr auto ITEM_SETS = std::to_array<std::pair<ItemType, std::string_view>>(
        {{ItemType::Generic, "item"},
         {ItemType::LiquidItem, "liqitem"},
         {ItemType::MaterialItem, "matitem"},
         {ItemType::MiningTool, "miningtool"},
         {ItemType::Flashlight, "flashlight"},
         {ItemType::WireTool, "wiretool"},
         {ItemType::BeamMiningTool, "beamaxe"},
         {ItemType::TillingTool, "tillingtool"},
         {ItemType::PaintingBeamTool, "painttool"},
         {ItemType::HarvestingTool, "harvestingtool"},
         {ItemType::HeadArmor, "head"},
         {ItemType::ChestArmor, "chest"},
         {ItemType::LegsArmor, "legs"},
         {ItemType::BackArmor, "back"},
         {ItemType::CurrencyItem, "currency"},
         {ItemType::Consumable, "consumable"},
         {ItemType::Blueprint, "blueprint"},
         {ItemType::InspectionTool, "inspectiontool"},
         {ItemType::InstrumentItem, "instrument"},
         {ItemType::ThrownItem, "thrownitem"},
         {ItemType::UnlockItem, "unlock"},
         {ItemType::ActiveItem, "activeitem"},
         {ItemType::AugmentItem, "augment"}});
    std::array<ItemPaths, ITEM_SETS.size()> filesByType;
    for (std::size_t i = 0; i < ITEM_SETS.size(); ++i) {
        auto files = assets.scan_extension(ITEM_SETS[i].second);
        if (!files)
            return std::unexpected(std::move(files.error()));
        filesByType[i] = ItemPaths(files->get().begin(), files->get().end());
    }
    auto queued = assets.queue_jsons(std::views::join(filesByType));
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    for (std::size_t i = 0; i < ITEM_SETS.size(); ++i) {
        auto added = add_item_set_(assets, ITEM_SETS[i].first, filesByType[i]);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

std::expected<void, StarException>
ItemDatabase::add_object_items_(ResourceInputs<ItemDatabase> const& inputs, Logger& logger) {
    auto const& assets = inputs.get<Assets>();
    auto const& objects = inputs.get<ObjectDatabase>();
    std::optional<ObjectDatabase::OrientationInputs> const
        orientations(std::in_place, assets, inputs.get<MaterialDatabase>(),
                     inputs.get<ImageMetadataDatabase>());
    for (auto const& objectName : objects.all_objects()) {
        auto config = objects.get_config_(objectName, orientations);
        if (!config)
            return std::unexpected(std::move(config.error()));
        if ((*config)->hasObjectItem) {
            auto added = add_object_drop_item_(assets, logger, **config);
            if (!added)
                return std::unexpected(assets.with_asset_context(std::move(added.error()),
                                                                 (*config)->path,
                                                                 "Loading object drop item"));
        }
    }
    return {};
}

std::expected<void, StarException> ItemDatabase::scan_recipes_(Assets const& assets,
                                                               Logger& logger) {
    auto files = assets.scan_extension("recipe");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    RecipeDefaultDuration defaultDuration;
    for (auto const& assetFile : files->get()) {
        auto const& file = assetFile.string();
        auto recipe = assets.json(file).and_then(
            [&](Json const& config) { return parse_recipe_(config, defaultDuration); });
        if (recipe) {
            recipe->sourcePath = file;
            recipes_.add(std::move(*recipe));
        } else {
            auto logged =
                logger.error_exception(Star::format("Could not load recipe {}", file),
                                       ExceptionDiagnostic(
                                           assets.with_asset_context(std::move(recipe.error()),
                                                                     file, "Loading recipe")));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    return {};
}

std::expected<void, StarException> ItemDatabase::add_blueprints_(Assets const& assets,
                                                                 Logger& logger) {

    struct BlueprintDefaults {
        String description;
        String shortDescription;
        Json category;
    };
    auto loadDefaults = [&]() -> std::expected<BlueprintDefaults, StarException> {
        auto config = assets.json("/blueprint.config");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto description = config->get<String>("description");
        if (!description)
            return std::unexpected(std::move(description.error()));
        auto shortDescription = config->get<String>("shortdescription");
        if (!shortDescription)
            return std::unexpected(std::move(shortDescription.error()));
        auto category = config->get<String>("category");
        if (!category)
            return std::unexpected(std::move(category.error()));
        return BlueprintDefaults{std::move(*description), std::move(*shortDescription),
                                 std::move(*category)};
    };
    // Check defaults only when a generated blueprint is needed. Keep a failed
    // result too, so each affected recipe can report the original asset error.
    std::optional<std::expected<BlueprintDefaults, StarException>> defaults;
    for (auto const& recipe : recipes_) {
        auto const& baseDesc = recipe.output;
        auto baseItem = item_shared(baseDesc, {}, {});
        if (!baseItem)
            return std::unexpected(std::move(baseItem.error()));
        if (!*baseItem)
            continue;
        auto const& base = **baseItem;
        String blueprintName = Star::format("{}-recipe", base.name());
        if (items_.contains(blueprintName))
            continue;
        auto baseData = item_data_(baseDesc.name());
        auto created = [&]() -> std::expected<void, StarException> {
            if (!baseData)
                return std::unexpected(std::move(baseData.error()));
            if (!defaults) {
                defaults.emplace(loadDefaults().transform_error([&](StarException error) {
                    return assets.with_asset_context(std::move(error), "/blueprint.config",
                                                     "Loading blueprint defaults");
                }));
            }
            if (!*defaults)
                return std::unexpected(defaults->error());

            auto friendlyName = base.friendly_name();
            auto description = (*defaults)->description.replace("<item>", friendlyName);
            if (!description)
                return std::unexpected(std::move(description.error()));
            auto shortDescription = (*defaults)->shortDescription.replace("<item>", friendlyName);
            if (!shortDescription)
                return std::unexpected(std::move(shortDescription.error()));
            JsonObject config{{"recipe", baseDesc.singular().to_json()},
                              {"description", std::move(*description)},
                              {"shortdescription", *shortDescription},
                              {"category", (*defaults)->category},
                              {"itemName", blueprintName}};
            auto icon = base.instance_value("inventoryIcon", false);
            if (!icon)
                return std::unexpected(std::move(icon.error()));
            if (*icon) {
                auto inventoryIcon = base.instance_value("inventoryIcon");
                if (!inventoryIcon)
                    return std::unexpected(std::move(inventoryIcon.error()));
                config["inventoryIcon"] = std::move(*inventoryIcon);
            }
            auto rarity = enum_name<RARITY_NAMES>(base.rarity());
            if (!rarity)
                return std::unexpected(std::move(rarity.error()));
            config["rarity"] = String(*rarity);
            config["price"] = base.price();
            // Generated blueprints have no item file. The recipe defines this item;
            // the output's directory is only for resolving relative resources.
            items_.insert(std::move(blueprintName),
                          std::make_shared<ItemData const>(
                              ItemData{ItemType::Blueprint,
                                       std::move(*shortDescription),
                                       {},
                                       {},
                                       std::move(config),
                                       (*baseData)->directory,
                                       {},
                                       assets.origin(recipe.sourcePath)}));
            return {};
        }();
        if (!created) {
            auto error = std::move(created.error());
            if (baseData && !(*baseData)->sourcePath.empty())
                error = assets.with_asset_context(std::move(error), (*baseData)->sourcePath,
                                                  "Creating blueprint item");
            auto logged = logger.error_exception("Could not create blueprint item from recipe",
                                                 ExceptionDiagnostic(error));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    return {};
}

std::expected<void, StarException>
ItemDatabase::add_codexes_(Assets const& assets, CodexDatabase const& database, Logger& logger) {
    auto config = assets.json("/codex.config");
    if (!config)
        return std::unexpected(assets.with_asset_context(std::move(config.error()), "/codex.config",
                                                         "Loading codex item defaults"));

    // Only non-conflicting books need the defaults; a failure is reported for each affected book.
    std::optional<std::expected<Json, StarException>> defaults;
    constexpr std::string_view SUFFIX = "-codex";
    for (auto const& [id, book] : database.entries()) {
        String name;
        name.reserve(id.utf8().size() + SUFFIX.size());
        name.append(id);
        name.append(SUFFIX);
        auto [entry, inserted] = items_.try_emplace(std::move(name));
        if (!inserted) {
            auto logged = logger.warn("Couldn't create codex item {} because an item with "
                                      "that name is already defined",
                                      entry->first);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        if (!defaults) {
            defaults.emplace(
                config->get("defaultItemConfig").transform_error([&](StarException error) {
                    return assets.with_asset_context(std::move(error), "/codex.config",
                                                     "Loading codex item defaults");
                }));
        }
        auto merged = defaults->and_then(
            [&](Json const& base) { return json_merge_object(base, book->item_config()); });
        if (!merged) {
            items_.erase(entry);
            auto logged =
                logger.error_exception(Star::format("Could not create item for codex {}", id),
                                       ExceptionDiagnostic(
                                           assets.with_asset_context(std::move(merged.error()),
                                                                     book->directory() +
                                                                         book->filename(),
                                                                     "Creating codex item")));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        merged->insert_or_assign("itemName", entry->first);
        merged->insert_or_assign("codexId", id);
        merged->insert_or_assign("shortdescription", book->title());
        merged->insert_or_assign("description", book->description());
        merged->insert_or_assign("codexIcon", book->icon());
        auto path = book->directory() + book->filename();
        auto origin = assets.origin(path);
        entry->second = std::make_shared<ItemData const>(ItemData{ItemType::Codex,
                                                                  book->title(),
                                                                  {},
                                                                  {},
                                                                  std::move(*merged),
                                                                  book->directory(),
                                                                  std::move(path),
                                                                  std::move(origin)});
    }
    return {};
}

}  // namespace Star
