module;
import std;
import star.json;
import star.json_extra;
import star.algorithm;
import star.id_map;
import star.string;
import star.strong_typedef;
import star.data_stream;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.rpc_promise;
import star.a_star;
import star.logging;
import star.output_proxy;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.format;
import star.random;
import star.periodic;
import star.periodic_function;
import star.lua;

import star.lua_root;
import star.lua_components;
import star.lua_animation_component;
import star.status_types;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.pane;
import star.list_widget;
import star.label_widget;
import star.image_widget;
import star.progress_widget;
import star.animation;
import star.item_slot_widget;
import star.previewable_item;
import star.item;
import star.effect_source_item;
import star.swingable_item;
import star.armors;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.light_source;
import star.entity;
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
import star.status_effect_item;
import star.fireable_item;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.networked_animator;
import star.entity_rendering_types;
import star.entity_rendering;
import star.object;

export module star.item_tooltip;
import star.stored_functions;

import star.object_item;
import star.status_effect_database;
import star.object_database;

export namespace Star { namespace item_tooltip_builder {
[[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
build_item_tooltip(GuiContext& context, std::shared_ptr<Item> const& item,
                   std::shared_ptr<Player> const& viewer = {});

[[nodiscard]] std::expected<void, StarException>
build_item_description(GuiContext& context, std::shared_ptr<Widget> const& container,
                       std::shared_ptr<Item> const& item);
[[nodiscard]] std::expected<void, StarException>
build_item_description_inner(GuiContext& context, std::shared_ptr<Widget> const& container,
                             std::shared_ptr<Item> const& item, String const& tooltipKind,
                             String& title, String& subtitle,
                             std::shared_ptr<Player> const& viewer = {});
}; }  // namespace Star::item_tooltip_builder

namespace Star {

std::expected<std::shared_ptr<Pane>, StarException>
item_tooltip_builder::build_item_tooltip(GuiContext& context, std::shared_ptr<Item> const& item,
                                         std::shared_ptr<Player> const& viewer) {
    if (!item) {
        return {};
    } else {
        auto createResult770 = Pane::create(context);
        if (!createResult770)
            return std::unexpected(std::move(createResult770.error()));
        std::shared_ptr<Pane> tooltip = std::move(*createResult770);
        tooltip->remove_all_children();

        String title;
        String subTitle;

        String tooltipKind = item->tooltip_kind();

        if (tooltipKind.empty())
            tooltipKind = "base";
        {
            auto endsWithResult771 = tooltipKind.ends_with(".tooltip");
            if (!endsWithResult771)
                return std::unexpected(std::move(endsWithResult771.error()));
            if (!std::move(*endsWithResult771))
                tooltipKind = "/interface/tooltips/" + tooltipKind + ".tooltip";
        }

        auto buildItemDescriptionInnerResult772 =
            build_item_description_inner(context, tooltip, item, tooltipKind, title, subTitle,
                                         viewer);
        if (!buildItemDescriptionInnerResult772)
            return std::unexpected(std::move(buildItemDescriptionInnerResult772.error()));

        auto createResult773 =
            ItemSlotWidget::create(context, item, "/interface/inventory/portrait.png");
        if (!createResult773)
            return std::unexpected(std::move(createResult773.error()));
        auto titleIcon = std::move(*createResult773);
        titleIcon->set_backing_image_affinity(true, true);
        titleIcon->show_rarity(false);
        auto setTitleResult774 = tooltip->set_title(titleIcon, title, subTitle);
        if (!setTitleResult774)
            return std::unexpected(std::move(setTitleResult774.error()));

        return tooltip;
    }
}

std::expected<void, StarException>
item_tooltip_builder::build_item_description(GuiContext& context,
                                             std::shared_ptr<Widget> const& container,
                                             std::shared_ptr<Item> const& item) {
    String tooltipKind = item->tooltip_kind();

    if (tooltipKind.empty())
        tooltipKind = "base";
    {
        auto endsWithResult775 = tooltipKind.ends_with(".itemdescription");
        if (!endsWithResult775)
            return std::unexpected(std::move(endsWithResult775.error()));
        if (!std::move(*endsWithResult775))
            tooltipKind = "/interface/itemdescriptions/" + tooltipKind + ".itemdescription";
    }

    String title;
    String subTitle;
    auto buildItemDescriptionInnerResult776 =
        build_item_description_inner(context, container, item, tooltipKind, title, subTitle);
    if (!buildItemDescriptionInnerResult776)
        return std::unexpected(std::move(buildItemDescriptionInnerResult776.error()));

    return {};
}

[[nodiscard]] std::expected<String, StarException> category_display_name(GuiContext& context,
                                                                         String const& category) {
    auto assetsResult777 = context.root().assets();
    if (!assetsResult777)
        return std::unexpected(std::move(assetsResult777.error()));
    auto jsonResult778 = std::move(*assetsResult777)->json("/items/categories.config:labels");
    if (!jsonResult778)
        return std::unexpected(std::move(jsonResult778.error()));
    Json categories = std::move(*jsonResult778);
    auto getStringResult779 = categories.get_string(category, category);
    if (!getStringResult779)
        return std::unexpected(std::move(getStringResult779.error()));
    return std::move(*getStringResult779);
}

namespace {

[[nodiscard]] std::expected<void, StarException>
describe_persistent_effects(Root& root, Assets const& assets, ListWidget& statusList,
                            List<PersistentStatusEffect> const& effects) {
    std::shared_ptr<StatusEffectDatabase const> catalog;
    std::optional<Json> statsConfig;

    auto appendStat = [&](String const& statName,
                          std::invocable auto makeLabel) -> std::expected<void, StarException> {
        if (!statsConfig) {
            auto loaded = assets.json("/interface/stats/stats.config");
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            statsConfig.emplace(std::move(*loaded));
        }

        auto stat = statsConfig->find(statName);
        if (!stat)
            return std::unexpected(std::move(stat.error()));
        if (!*stat)
            return {};

        auto row = statusList.add_item();
        if (!row)
            return std::unexpected(std::move(row.error()));
        auto image = (*row)->require_child<ImageWidget>("statusImage");
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto icon = (*stat)->get().get_string("icon");
        if (!icon)
            return std::unexpected(std::move(icon.error()));
        if (auto setImage = (*image)->set_image(*icon); !setImage)
            return setImage;
        if (auto setLabel = (*row)->set_label("statusLabel", makeLabel()); !setLabel)
            return std::unexpected(std::move(setLabel.error()));
        return {};
    };

    for (auto const& effect : effects) {
        if (std::holds_alternative<UniqueStatusEffect>(effect)) {
            if (!catalog) {
                auto loaded = root.status_effect_database();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                catalog = std::move(*loaded);
            }

            auto definition = catalog->unique_effect_config(std::get<UniqueStatusEffect>(effect));
            if (!definition)
                return std::unexpected(std::move(definition.error()));
            auto const& config = definition->get();
            if (!config.icon)
                continue;

            auto row = statusList.add_item();
            if (!row)
                return std::unexpected(std::move(row.error()));
            if (auto setLabel = (*row)->set_label("statusLabel", config.label); !setLabel)
                return std::unexpected(std::move(setLabel.error()));
            auto image = (*row)->require_child<ImageWidget>("statusImage");
            if (!image)
                return std::unexpected(std::move(image.error()));
            if (auto setImage = (*image)->set_image(*config.icon); !setImage)
                return setImage;
        } else if (std::holds_alternative<StatModifier>(effect)) {
            auto appended = std::visit(
                [&]<typename Modifier>(
                    Modifier const& modifier) -> std::expected<void, StarException> {
                    if constexpr (std::same_as<Modifier, StatValueModifier>) {
                        return appendStat(modifier.statName, [&] {
                            return Star::format("{}{:.2f}", modifier.value < 0 ? "-" : "",
                                                modifier.value);
                        });
                    } else if constexpr (std::same_as<Modifier, StatBaseMultiplier>) {
                        return appendStat(modifier.statName, [&] {
                            return Star::format("{:.1f}%", (modifier.baseMultiplier - 1) * 100);
                        });
                    } else if constexpr (std::same_as<Modifier, StatEffectiveMultiplier>) {
                        return appendStat(modifier.statName, [&] {
                            return Star::format("{:.1f}%",
                                                (modifier.effectiveMultiplier - 1) * 100);
                        });
                    } else {
                        static_assert(std::same_as<Modifier, std::monostate>);
                        return {};
                    }
                },
                std::get<StatModifier>(effect));
            if (!appended)
                return appended;
        }
    }
    return {};
}

}  // namespace

std::expected<void, StarException> item_tooltip_builder::build_item_description_inner(
    GuiContext& context, std::shared_ptr<Widget> const& container,
    std::shared_ptr<Item> const& item, String const& tooltipKind, String& title, String& subTitle,
    std::shared_ptr<Player> const& viewer) {
    GuiReader reader(context);
    auto& root = context.root();
    auto assetsResult780 = root.assets();
    if (!assetsResult780)
        return std::unexpected(std::move(assetsResult780.error()));
    auto assets = std::move(*assetsResult780);
    title = item->friendly_name();
    auto categoryDisplayNameResult781 = category_display_name(context, item->category());
    if (!categoryDisplayNameResult781)
        return std::unexpected(std::move(categoryDisplayNameResult781.error()));
    subTitle = std::move(*categoryDisplayNameResult781);
    String description = item->description();

    auto jsonResult782 = assets->json(tooltipKind);
    if (!jsonResult782)
        return std::unexpected(std::move(jsonResult782.error()));
    auto constructResult783 = reader.construct(std::move(*jsonResult782), *container);
    if (!constructResult783)
        return std::unexpected(std::move(constructResult783.error()));

    {
        auto containsChildResult784 = container->contains_child("icon");
        if (!containsChildResult784)
            return std::unexpected(std::move(containsChildResult784.error()));
        if (std::move(*containsChildResult784)) {
            auto fetchChildResult785 = container->fetch_child<ItemSlotWidget>("icon");
            if (!fetchChildResult785)
                return std::unexpected(std::move(fetchChildResult785.error()));
            std::move(*fetchChildResult785)->set_item(item);
        }
    }

    auto setLabelResult786 = container->set_label("nameLabel", item->name());
    if (!setLabelResult786)
        return std::unexpected(std::move(setLabelResult786.error()));
    auto setLabelResult787 = container->set_label("countLabel", Star::to_string(item->count()));
    if (!setLabelResult787)
        return std::unexpected(std::move(setLabelResult787.error()));

    auto rarityName = enum_name<RARITY_NAMES>(item->rarity());
    if (!rarityName)
        return std::unexpected(std::move(rarityName.error()));
    auto rarityTitle = String(*rarityName).title_case();
    if (!rarityTitle)
        return std::unexpected(std::move(rarityTitle.error()));
    auto rarityLabel = container->set_label("rarityLabel", std::move(*rarityTitle));
    if (!rarityLabel)
        return std::unexpected(std::move(rarityLabel.error()));

    if (item->two_handed()) {
        auto setLabelResult792 = container->set_label("handednessLabel", "2-Handed");
        if (!setLabelResult792)
            return std::unexpected(std::move(setLabelResult792.error()));

    } else {
        auto setLabelResult793 = container->set_label("handednessLabel", "1-Handed");
        if (!setLabelResult793)
            return std::unexpected(std::move(setLabelResult793.error()));
    }

    auto instanceValueResult794 = item->instance_value("fuelAmount", 0);
    if (!instanceValueResult794)
        return std::unexpected(std::move(instanceValueResult794.error()));
    auto toUIntResult795 = std::move(*instanceValueResult794).to_uint();
    if (!toUIntResult795)
        return std::unexpected(std::move(toUIntResult795.error()));
    auto setLabelResult796 =
        container->set_label("countLabel",
                             Star::to_string(std::move(*toUIntResult795) * item->count()));
    if (!setLabelResult796)
        return std::unexpected(std::move(setLabelResult796.error()));
    auto priceLabelUpdated =
        container->set_label("priceLabel", Star::to_string(static_cast<int>(item->price())));
    if (!priceLabelUpdated)
        return std::unexpected(std::move(priceLabelUpdated.error()));

    if (auto objectItem = as<ObjectItem>(item)) {
        auto objectDescription = [&]() -> std::expected<void, StarException> {
            auto objectDatabaseResult798 = context.root().object_database();
            if (!objectDatabaseResult798)
                return std::unexpected(std::move(objectDatabaseResult798.error()));
            auto objectName = objectItem->object_name();
            if (!objectName)
                return std::unexpected(std::move(objectName.error()));
            auto objectParameters = objectItem->object_parameters();
            if (!objectParameters)
                return std::unexpected(std::move(objectParameters.error()));
            auto createObjectResult799 =
                std::move(*objectDatabaseResult798)->create_object(*objectName, *objectParameters);
            if (!createObjectResult799)
                return std::unexpected(std::move(createObjectResult799.error()));
            auto object = std::move(*createObjectResult799);

            {
                auto containsChildResult800 = container->contains_child("objectImage");
                if (!containsChildResult800)
                    return std::unexpected(std::move(containsChildResult800.error()));
                if (std::move(*containsChildResult800)) {
                    auto cursorHintDrawablesResult801 = object->cursor_hint_drawables();
                    if (!cursorHintDrawablesResult801)
                        return std::unexpected(std::move(cursorHintDrawablesResult801.error()));
                    auto drawables = std::move(*cursorHintDrawablesResult801);
                    auto fetchChildResult802 = container->fetch_child<ImageWidget>("objectImage");
                    if (!fetchChildResult802)
                        return std::unexpected(std::move(fetchChildResult802.error()));
                    auto setDrawablesResult803 =
                        std::move(*fetchChildResult802)->set_drawables(drawables);
                    if (!setDrawablesResult803)
                        return std::unexpected(std::move(setDrawablesResult803.error()));
                }
            }

            if (objectItem->tooltip_kind() == "container") {
                auto instanceValueResult804 = objectItem->instance_value("slotCount");
                if (!instanceValueResult804)
                    return std::unexpected(std::move(instanceValueResult804.error()));
                auto reprResult805 = std::move(*instanceValueResult804).repr();
                if (!reprResult805)
                    return std::unexpected(std::move(reprResult805.error()));
                auto setLabelResult806 =
                    container->set_label("slotCountLabel",
                                         Star::format("Holds {} Items", std::move(*reprResult805)));
                if (!setLabelResult806)
                    return std::unexpected(std::move(setLabelResult806.error()));
            }

            auto shortDescriptionResult807 = object->short_description();
            if (!shortDescriptionResult807)
                return std::unexpected(std::move(shortDescriptionResult807.error()));
            title = std::move(*shortDescriptionResult807);
            auto categoryDisplayNameResult808 = category_display_name(context, object->category());
            if (!categoryDisplayNameResult808)
                return std::unexpected(std::move(categoryDisplayNameResult808.error()));
            subTitle = std::move(*categoryDisplayNameResult808);
            auto descriptionResult809 = object->description();
            if (!descriptionResult809)
                return std::unexpected(std::move(descriptionResult809.error()));
            description = std::move(*descriptionResult809);
            return {};
        }();
        if (!objectDescription) {
            auto logged =
                context.root()
                    .logger()
                    .error("Failed to instantiate object for object item tooltip. {}",
                           Star::output_exception(ExceptionDiagnostic(objectDescription.error()),
                                                  false));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
    } else {
        {
            auto containsChildResult810 = container->contains_child("objectImage");
            if (!containsChildResult810)
                return std::unexpected(std::move(containsChildResult810.error()));
            if (std::move(*containsChildResult810)) {
                auto fetchChildResult811 = container->fetch_child<ImageWidget>("objectImage");
                if (!fetchChildResult811)
                    return std::unexpected(std::move(fetchChildResult811.error()));
                auto objectImage = std::move(*fetchChildResult811);
                if (auto previewable = as<PreviewableItem>(item)) {
                    if (is<ArmorItem>(previewable)) {
                        objectImage->disable_scissoring();
                        std::shared_ptr<Player> armorViewer;
                        {
                            auto jsonResult812 =
                                assets->json("/interface.config:tooltip.previewArmorWith");
                            if (!jsonResult812)
                                return std::unexpected(std::move(jsonResult812.error()));
                            auto toStringResult813 = std::move(*jsonResult812).to_string();
                            if (!toStringResult813)
                                return std::unexpected(std::move(toStringResult813.error()));
                            if (std::move(*toStringResult813) == "player")
                                armorViewer = viewer;
                        }
                        auto previewResult814 =
                            previewable->preview(context.tile_drawer(), armorViewer);
                        if (!previewResult814)
                            return std::unexpected(std::move(previewResult814.error()));
                        auto setDrawablesResult815 =
                            objectImage->set_drawables(std::move(*previewResult814));
                        if (!setDrawablesResult815)
                            return std::unexpected(std::move(setDrawablesResult815.error()));
                    } else {
                        auto previewResult816 = previewable->preview(context.tile_drawer(), viewer);
                        if (!previewResult816)
                            return std::unexpected(std::move(previewResult816.error()));
                        auto setDrawablesResult817 =
                            objectImage->set_drawables(std::move(*previewResult816));
                        if (!setDrawablesResult817)
                            return std::unexpected(std::move(setDrawablesResult817.error()));
                    }
                } else {
                    auto iconDrawablesResult818 = item->icon_drawables();
                    if (!iconDrawablesResult818)
                        return std::unexpected(std::move(iconDrawablesResult818.error()));
                    auto drawables = std::move(*iconDrawablesResult818);
                    auto setDrawablesResult819 = objectImage->set_drawables(drawables);
                    if (!setDrawablesResult819)
                        return std::unexpected(std::move(setDrawablesResult819.error()));
                }
            }
        }
    }

    auto instanceValueResult820 = item->instance_value("tooltipFields", JsonObject());
    if (!instanceValueResult820)
        return std::unexpected(std::move(instanceValueResult820.error()));
    auto tooltipFields = std::move(*instanceValueResult820);
    {
        auto objectEntries = tooltipFields.iterate_object();
        if (!objectEntries)
            return std::unexpected(std::move(objectEntries.error()));
        for (auto const& pair : std::move(*objectEntries)) {
            {
                auto equalsIgnoreCaseResult822 = pair.first.equals_ignore_case("subtitle");
                if (!equalsIgnoreCaseResult822)
                    return std::unexpected(std::move(equalsIgnoreCaseResult822.error()));
                if (std::move(*equalsIgnoreCaseResult822)) {
                    auto toStringResult823 = pair.second.to_string();
                    if (!toStringResult823)
                        return std::unexpected(std::move(toStringResult823.error()));
                    subTitle = std::move(*toStringResult823);
                }
            }
            {
                auto endsWithResult824 = pair.first.ends_with("Label");
                if (!endsWithResult824)
                    return std::unexpected(std::move(endsWithResult824.error()));
                if (std::move(*endsWithResult824)) {
                    std::optional<String> conditional827;
                    if (pair.second.type() == Json::Type::String) {
                        auto toStringResult825 = pair.second.to_string();
                        if (!toStringResult825)
                            return std::unexpected(std::move(toStringResult825.error()));
                        conditional827.emplace(std::move(*toStringResult825));
                    } else {
                        auto reprResult826 = pair.second.repr();
                        if (!reprResult826)
                            return std::unexpected(std::move(reprResult826.error()));
                        conditional827.emplace(std::move(*reprResult826));
                    }
                    auto setLabelResult828 =
                        container->set_label(pair.first, std::move(*conditional827));
                    if (!setLabelResult828)
                        return std::unexpected(std::move(setLabelResult828.error()));
                }
            }
            {
                auto endsWithResult829 = pair.first.ends_with("Image");
                if (!endsWithResult829)
                    return std::unexpected(std::move(endsWithResult829.error()));
                bool condition831 = static_cast<bool>(std::move(*endsWithResult829));
                if (condition831) {
                    auto containsChildResult830 = container->contains_child(pair.first);
                    if (!containsChildResult830)
                        return std::unexpected(std::move(containsChildResult830.error()));
                    condition831 = static_cast<bool>(std::move(*containsChildResult830));
                }
                if (condition831) {
                    if (pair.second.is_type(Json::Type::String)) {
                        auto fetchChildResult832 = container->fetch_child<ImageWidget>(pair.first);
                        if (!fetchChildResult832)
                            return std::unexpected(std::move(fetchChildResult832.error()));
                        auto toStringResult833 = pair.second.to_string();
                        if (!toStringResult833)
                            return std::unexpected(std::move(toStringResult833.error()));
                        auto setImageResult834 = std::move(*fetchChildResult832)
                                                     ->set_image(std::move(*toStringResult833));
                        if (!setImageResult834)
                            return std::unexpected(std::move(setImageResult834.error()));

                    } else {
                        List<Drawable> drawables;
                        {
                            auto toArrayResult835 = pair.second.to_array();
                            if (!toArrayResult835)
                                return std::unexpected(std::move(toArrayResult835.error()));
                            for (auto const& drawable : std::move(*toArrayResult835)) {
                                auto imageMetadata = context.root().image_metadata_database();
                                if (!imageMetadata)
                                    return std::unexpected(std::move(imageMetadata.error()));
                                auto decodedDrawable =
                                    Drawable::create(*std::move(*imageMetadata), drawable);
                                if (!decodedDrawable)
                                    return std::unexpected(std::move(decodedDrawable.error()));
                                drawables.push_back(std::move(*decodedDrawable));
                            }
                        }
                        auto fetchChildResult838 = container->fetch_child<ImageWidget>(pair.first);
                        if (!fetchChildResult838)
                            return std::unexpected(std::move(fetchChildResult838.error()));
                        auto setDrawablesResult839 =
                            std::move(*fetchChildResult838)->set_drawables(drawables);
                        if (!setDrawablesResult839)
                            return std::unexpected(std::move(setDrawablesResult839.error()));
                    }
                }
            }
        }
    }

    if (auto fireable = as<FireableItem>(item)) {
        auto setLabelResult840 =
            container->set_label("cooldownTimeLabel",
                                 Star::format("{:.2f}", fireable->cooldown_time()));
        if (!setLabelResult840)
            return std::unexpected(std::move(setLabelResult840.error()));
        auto setLabelResult841 =
            container->set_label("windupTimeLabel",
                                 Star::format("{:.2f}", fireable->windup_time()));
        if (!setLabelResult841)
            return std::unexpected(std::move(setLabelResult841.error()));
        auto setLabelResult842 =
            container->set_label("speedLabel",
                                 Star::format("{:.2f}", 1.0f / (fireable->cooldown_time() +
                                                                fireable->windup_time())));
        if (!setLabelResult842)
            return std::unexpected(std::move(setLabelResult842.error()));
    }

    {
        auto containsChildResult843 = container->contains_child("largeImage");
        if (!containsChildResult843)
            return std::unexpected(std::move(containsChildResult843.error()));
        if (std::move(*containsChildResult843)) {
            auto fetchChildResult844 = container->fetch_child<ImageWidget>("largeImage");
            if (!fetchChildResult844)
                return std::unexpected(std::move(fetchChildResult844.error()));
            auto setImageResult845 =
                std::move(*fetchChildResult844)->set_image(item->large_image());
            if (!setImageResult845)
                return std::unexpected(std::move(setImageResult845.error()));
        }
    }

    auto setLabelResult846 = container->set_label("descriptionLabel", description);
    if (!setLabelResult846)
        return std::unexpected(std::move(setLabelResult846.error()));
    auto setLabelResult847 = container->set_label("friendlyNameLabel", title);
    if (!setLabelResult847)
        return std::unexpected(std::move(setLabelResult847.error()));

    {
        auto hasStatusList = container->contains_child("statusList");
        if (!hasStatusList)
            return std::unexpected(std::move(hasStatusList.error()));
        if (*hasStatusList) {
            if (auto statusItem = as<StatusEffectItem>(item)) {
                auto effects = statusItem->status_effects();
                if (!effects)
                    return std::unexpected(std::move(effects.error()));
                if (!effects->empty()) {
                    auto statusList = container->require_child<ListWidget>("statusList");
                    if (!statusList)
                        return std::unexpected(std::move(statusList.error()));
                    if (auto described =
                            describe_persistent_effects(root, *assets, **statusList, *effects);
                        !described)
                        return described;
                }
            }
        }
    }

    {
        auto instanceValueResult851 = item->instance_value("acceptsAugmentType", false);
        if (!instanceValueResult851)
            return std::unexpected(std::move(instanceValueResult851.error()));
        if (std::move(*instanceValueResult851)) {
            {
                auto fetchChildResult852 = container->fetch_child<LabelWidget>("augmentNameLabel");
                if (!fetchChildResult852)
                    return std::unexpected(std::move(fetchChildResult852.error()));
                if (auto augmentLabel = std::move(*fetchChildResult852)) {
                    {
                        auto instanceValueResult853 = item->instance_value("currentAugment");
                        if (!instanceValueResult853)
                            return std::unexpected(std::move(instanceValueResult853.error()));
                        if (auto currentAugment = std::move(*instanceValueResult853)) {
                            auto getStringResult854 =
                                currentAugment.get_string("displayName", "???");
                            if (!getStringResult854)
                                return std::unexpected(std::move(getStringResult854.error()));
                            auto setLabelResult855 =
                                container->set_label("augmentNameLabel",
                                                     std::move(*getStringResult854));
                            if (!setLabelResult855)
                                return std::unexpected(std::move(setLabelResult855.error()));
                            {
                                auto fetchChildResult856 =
                                    container->fetch_child<ImageWidget>("augmentIconImage");
                                if (!fetchChildResult856)
                                    return std::unexpected(std::move(fetchChildResult856.error()));
                                if (auto augmentIcon = std::move(*fetchChildResult856)) {
                                    auto getStringResult857 =
                                        currentAugment.get_string("displayIcon", "");
                                    if (!getStringResult857)
                                        return std::unexpected(
                                            std::move(getStringResult857.error()));
                                    auto setImageResult858 =
                                        augmentIcon->set_image(std::move(*getStringResult857));
                                    if (!setImageResult858)
                                        return std::unexpected(
                                            std::move(setImageResult858.error()));
                                }
                            }
                            augmentLabel->set_color(Color::PALETTE_WHITE);
                        } else {
                            auto setLabelResult859 =
                                container->set_label("augmentNameLabel", "NO AUGMENT INSERTED");
                            if (!setLabelResult859)
                                return std::unexpected(std::move(setLabelResult859.error()));
                            {
                                auto fetchChildResult860 =
                                    container->fetch_child<ImageWidget>("augmentIconImage");
                                if (!fetchChildResult860)
                                    return std::unexpected(std::move(fetchChildResult860.error()));
                                if (auto augmentIcon = std::move(*fetchChildResult860)) {
                                    auto setImageResult861 = augmentIcon->set_image("");
                                    if (!setImageResult861)
                                        return std::unexpected(
                                            std::move(setImageResult861.error()));
                                }
                            }
                            augmentLabel->set_color(Color::PALETTE_GRAY);
                        }
                    }
                }
            }
        }
    }

    auto setLabelResult862 = container->set_label("title", title);
    if (!setLabelResult862)
        return std::unexpected(std::move(setLabelResult862.error()));
    auto setLabelResult863 = container->set_label("subTitle", subTitle);
    if (!setLabelResult863)
        return std::unexpected(std::move(setLabelResult863.error()));
    {
        auto containsChildResult864 = container->contains_child("titleIcon");
        if (!containsChildResult864)
            return std::unexpected(std::move(containsChildResult864.error()));
        if (std::move(*containsChildResult864)) {
            auto fetchChildResult865 = container->fetch_child<ItemSlotWidget>("titleIcon");
            if (!fetchChildResult865)
                return std::unexpected(std::move(fetchChildResult865.error()));
            auto titleIcon = std::move(*fetchChildResult865);
            titleIcon->set_item(item);
        }
    }
    return {};
}
}  // namespace Star
