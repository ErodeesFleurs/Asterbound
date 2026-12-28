module;
import std;
import star.algorithm;
import star.format;
import star.json;
import star.json_extra;
import star.id_map;
import star.lua;
import star.casting;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.rpc_promise;
import star.a_star;
import star.set;
import star.string;

import star.lua_game_converters;
import star.drawable;
import star.item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
import star.interaction_types;
import star.tile_damage;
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
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;

module star.item_lua_bindings;

namespace Star {

namespace {

template <typename Resolve>
requires std::invocable<Resolve const&> &&
         (std::same_as<std::invoke_result_t<Resolve const&>, Item&> ||
          std::same_as<std::invoke_result_t<Resolve const&>, std::shared_ptr<Item>>)
std::expected<LuaCallbacks, StarException> bind_item_callbacks(Resolve resolve) {
    LuaCallbacks callbacks;
    auto bindItem = [&resolve]<typename Action>(String name, Action action) {
        return [&]<typename... Args>(std::type_identity<std::tuple<Item&, Args...>>) {
            return bind_callback(std::move(name), [resolve, action](Args&&... args) {
                // Pin the current slot until this call returns, even if reentrant Lua replaces it.
                decltype(auto) item = resolve();
                if constexpr (std::same_as<decltype(item), Item&>)
                    return action(item, std::forward<Args>(args)...);
                else
                    return action(*item, std::forward<Args>(args)...);
            });
        }(std::type_identity<typename FunctionTraits<Action>::ArgumentTypes>{});
    };

    auto stackBindings = callbacks.register_all(

        bindItem("name", [](Item& item) -> String { return item.name(); }),
        bindItem("count", [](Item& item) -> std::size_t { return item.count(); }),
        bindItem("setCount",
                 [](Item& item, std::size_t count) -> std::size_t {
                     return item.set_count(count);
                 }),
        bindItem("maxStack", [](Item& item) -> std::size_t { return item.max_stack(); }),
        bindItem("matches",
                 [](Item& item, Json const& desc,
                    std::optional<bool> exactMatch) -> std::expected<bool, StarException> {
                     auto itemDesc = ItemDescriptor::create(desc);
                     if (!itemDesc)
                         return std::unexpected(std::move(itemDesc.error()));
                     return item.matches(*itemDesc, exactMatch.value_or(false));
                 }),
        bindItem("consume",
                 [](Item& item, std::size_t count) -> bool { return item.consume(count); }),
        bindItem("empty", [](Item& item) -> bool { return item.empty(); }));
    if (!stackBindings)
        return std::unexpected(std::move(stackBindings.error()));

    auto descriptionBindings = callbacks.register_all(

        bindItem("descriptor", [](Item& item) -> Json { return item.descriptor().to_json(); }),
        bindItem("description", [](Item& item) -> String { return item.description(); }),
        bindItem("friendlyName", [](Item& item) -> String { return item.friendly_name(); }),
        bindItem("rarity", [](Item& item) -> int { return static_cast<int>(item.rarity()); }),
        bindItem("rarityString",
                 [](Item& item) -> std::expected<String, StarException> {
                     auto name = enum_name<RARITY_NAMES>(item.rarity());
                     if (!name)
                         return std::unexpected(std::move(name.error()));
                     return String(*name);
                 }),
        bindItem("price", [](Item& item) -> std::size_t { return item.price(); }),
        bindItem("fuelAmount", [](Item& item) -> std::expected<Json, StarException> {
            auto amount = item.instance_value("fuelAmount", 0).and_then(&Json::as<std::uint64_t>);
            if (!amount)
                return std::unexpected(std::move(amount.error()));
            return Json(static_cast<unsigned>(*amount));
        }));
    if (!descriptionBindings)
        return std::unexpected(std::move(descriptionBindings.error()));

    auto appearanceBindings = callbacks.register_all(

        bindItem("iconDrawables",
                 [](Item& item) -> std::expected<Json, StarException> {
                     auto drawables = item.icon_drawables();
                     if (!drawables)
                         return std::unexpected(std::move(drawables.error()));
                     return json_from_list<Drawable>(*drawables, [](Drawable const& drawable) {
                         return drawable.to_json();
                     });
                 }),
        bindItem("dropDrawables",
                 [](Item& item) -> std::expected<Json, StarException> {
                     auto drawables = item.drop_drawables(std::nullopt);
                     if (!drawables)
                         return std::unexpected(std::move(drawables.error()));
                     return json_from_list<Drawable>(*drawables, [](Drawable const& drawable) {
                         return drawable.to_json();
                     });
                 }),
        bindItem("largeImage", [](Item& item) -> String { return item.large_image(); }),
        bindItem("tooltipKind", [](Item& item) -> String { return item.tooltip_kind(); }),
        bindItem("category", [](Item& item) -> String { return item.category(); }),
        bindItem("pickupSound", [](Item& item) -> std::expected<String, StarException> {
            return item.pickup_sound();
        }));
    if (!appearanceBindings)
        return std::unexpected(std::move(appearanceBindings.error()));

    auto propertyBindings = callbacks.register_all(

        bindItem("twoHanded", [](Item& item) -> bool { return item.two_handed(); }),
        bindItem("timeToLive", [](Item& item) -> float { return item.time_to_live(); }),
        bindItem("learnBlueprintsOnPickup",
                 [](Item& item) -> std::expected<Json, StarException> {
                     return json_from_list<ItemDescriptor>(item.learn_blueprints_on_pickup(),
                                                           [](ItemDescriptor const& descriptor) {
                                                               return descriptor.to_json();
                                                           });
                 }),
        bindItem("hasItemTag",
                 [](Item& item, String const& itemTag) -> std::expected<bool, StarException> {
                     return item.has_item_tag(itemTag);
                 }),
        bindItem("pickupQuestTemplates", [](Item& item) -> std::expected<Json, StarException> {
            auto templates = item.pickup_quest_templates();
            if (!templates)
                return std::unexpected(std::move(templates.error()));
            return json_from_list<QuestArcDescriptor>(*templates,
                                                      [](QuestArcDescriptor const& descriptor) {
                                                          return descriptor.to_json();
                                                      });
        }));
    if (!propertyBindings)
        return std::unexpected(std::move(propertyBindings.error()));
    return callbacks;
}

}  // namespace

std::expected<LuaCallbacks, StarException> lua_bindings::make_item_callbacks(Item& item) {
    return bind_item_callbacks([&item]() -> Item& { return item; });
}

std::expected<LuaCallbacks, StarException> lua_bindings::make_item_slot_callbacks(
    std::reference_wrapper<std::shared_ptr<Item> const> itemSlot) {
    return bind_item_callbacks([itemSlot] { return itemSlot.get(); });
}

}  // namespace Star
