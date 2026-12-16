import star.json;
import star.json_extra;
import star.set;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.game_types;
import star.strong_typedef;
import star.vector;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.random;
import star.logging;

import star.item;
import star.memory;
import star.format;
import star.drawable;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;

namespace Star {

namespace {
std::expected<void, StarException> normalize_icon_drawables(ImageMetadataDatabase const& metadata,
                                                            List<Drawable>& drawables) {
    auto bounds = Drawable::bound_box_all(metadata, drawables, true);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    if (!bounds->is_empty()) {
        auto offset = -bounds->center();
        float zoom = 16.0f / std::max(bounds->width(), bounds->height());
        for (auto& drawable : drawables) {
            drawable.translate(offset);
            if (zoom < 1)
                drawable.scale(zoom);
        }
    }
    return {};
}
}  // namespace

Item::Item(Root& root)
    : root_(root),
      count_(1),
      maxStack_(0),
      rarity_(),
      twoHanded_(false),
      timeToLive_(0),
      price_(0) {}

std::expected<void, StarException> Item::initialize(Json config, String directory,
                                                    Json parameters) {
    config_ = std::move(config);
    directory_ = std::move(directory);
    parameters_ = std::move(parameters);
    if (!parameters_.is_type(Json::Type::Object))
        return std::unexpected(ItemException("Item parameters not an object"));
    auto name = config_.get_string("itemName");
    if (!name)
        return std::unexpected(std::move(name.error()));
    name_ = std::move(*name);

    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto defaults = (*assets)->json("/items/defaultParameters.config");
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    auto defaultMaxStack =
        defaults->get("defaultMaxStack").and_then([](Json const& value) { return value.to_int(); });
    if (!defaultMaxStack)
        return std::unexpected(std::move(defaultMaxStack.error()));
    auto maxStack = instance_value("maxStack", *defaultMaxStack).and_then([](Json const& value) {
        return value.to_int();
    });
    if (!maxStack)
        return std::unexpected(std::move(maxStack.error()));
    maxStack_ = *maxStack;
    auto shortDescription = instance_value("shortdescription", "").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!shortDescription)
        return std::unexpected(std::move(shortDescription.error()));
    shortDescription_ = std::move(*shortDescription);
    auto description = instance_value("description", "").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!description)
        return std::unexpected(std::move(description.error()));
    description_ = std::move(*description);
    auto rarity =
        instance_value("rarity").and_then([](Json const& value) { return value.to_string(); });
    if (!rarity)
        return std::unexpected(std::move(rarity.error()));
    auto rarityValue = enum_value<RARITY_NAMES>(*rarity);
    if (!rarityValue)
        return std::unexpected(std::move(rarityValue.error()));
    rarity_ = *rarityValue;

    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto loadIcon = [&](Json const& icon) -> std::expected<List<Drawable>, StarException> {
        List<Drawable> drawables;
        if (icon.type() == Json::Type::Array) {
            auto array = icon.iterate_array();
            if (!array)
                return std::unexpected(std::move(array.error()));
            for (auto imageConfig : *array) {
                auto image = imageConfig.opt_string("image");
                if (!image)
                    return std::unexpected(std::move(image.error()));
                if (*image) {
                    auto relative =
                        imageConfig.set("image", AssetPath::relative_to(directory_, **image));
                    if (!relative)
                        return std::unexpected(std::move(relative.error()));
                    imageConfig = std::move(*relative);
                }
                auto drawable = Drawable::create(**metadata, imageConfig);
                if (!drawable)
                    return std::unexpected(std::move(drawable.error()));
                drawables.push_back(std::move(*drawable));
            }
        } else {
            auto image = icon.to_string();
            if (!image)
                return std::unexpected(std::move(image.error()));
            auto drawable =
                Drawable::make_image(**metadata, AssetPath::relative_to(directory_, *image), 1.0f,
                                     true, Vec2F());
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            drawables.push_back(std::move(*drawable));
        }
        return drawables;
    };
    auto missingIcon = defaults->get("missingIcon");
    if (!missingIcon)
        return std::unexpected(std::move(missingIcon.error()));
    auto inventoryIcon = instance_value("inventoryIcon", *missingIcon);
    if (!inventoryIcon)
        return std::unexpected(std::move(inventoryIcon.error()));
    auto icons = loadIcon(*inventoryIcon);
    if (!icons)
        return std::unexpected(std::move(icons.error()));
    if (auto result = normalize_icon_drawables(**metadata, *icons); !result)
        return result;
    iconDrawables_ = std::move(*icons);
    auto secondaryIcon = instance_value("secondaryIcon", Json());
    if (!secondaryIcon)
        return std::unexpected(std::move(secondaryIcon.error()));
    if (secondaryIcon->is_type(Json::Type::Array) || secondaryIcon->is_type(Json::Type::String)) {
        auto secondary = loadIcon(*secondaryIcon);
        if (!secondary)
            return std::unexpected(std::move(secondary.error()));
        if (auto result = normalize_icon_drawables(**metadata, *secondary); !result)
            return result;
        secondaryIconDrawables_ = std::move(*secondary);
    } else {
        secondaryIconDrawables_.reset();
    }

    auto twoHanded = instance_value("twoHanded", false).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!twoHanded)
        return std::unexpected(std::move(twoHanded.error()));
    twoHanded_ = *twoHanded;
    auto defaultPrice = defaults->get("defaultPrice");
    if (!defaultPrice)
        return std::unexpected(std::move(defaultPrice.error()));
    auto price = instance_value("price", *defaultPrice).and_then([](Json const& value) {
        return value.to_int();
    });
    if (!price)
        return std::unexpected(std::move(price.error()));
    price_ = *price;
    auto tooltipKind = instance_value("tooltipKind", "").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!tooltipKind)
        return std::unexpected(std::move(tooltipKind.error()));
    tooltipKind_ = std::move(*tooltipKind);
    auto largeImage = instance_value("largeImage");
    if (!largeImage)
        return std::unexpected(std::move(largeImage.error()));
    if (!largeImage->is_null()) {
        auto image = largeImage->to_string();
        if (!image)
            return std::unexpected(std::move(image.error()));
        largeImage_ = AssetPath::relative_to(directory_, *image);
    }
    auto category = instance_value("category", "").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!category)
        return std::unexpected(std::move(category.error()));
    category_ = std::move(*category);
    auto pickupSounds = config_.get("pickupSounds", JsonArray{}).and_then([](Json const& value) {
        return json_to_string_set(value);
    });
    if (!pickupSounds)
        return std::unexpected(std::move(pickupSounds.error()));
    pickupSounds_ = std::move(*pickupSounds);
    if (pickupSounds_.empty()) {
        auto sounds = defaults->get("pickupSounds").and_then([](Json const& value) {
            return json_to_string_set(value);
        });
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        pickupSounds_ = std::move(*sounds);
    }
    auto defaultTimeToLive = defaults->get("defaultTimeToLive").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!defaultTimeToLive)
        return std::unexpected(std::move(defaultTimeToLive.error()));
    auto timeToLive =
        instance_value("timeToLive", *defaultTimeToLive).and_then([](Json const& value) {
            return value.to_float();
        });
    if (!timeToLive)
        return std::unexpected(std::move(timeToLive.error()));
    timeToLive_ = *timeToLive;
    auto blueprints =
        instance_value("learnBlueprintsOnPickup", JsonArray{}).and_then([](Json const& value) {
            return json_to_string_list(value);
        });
    if (!blueprints)
        return std::unexpected(std::move(blueprints.error()));
    for (auto const& blueprint : *blueprints) {
        auto descriptor = ItemDescriptor::create(Json(blueprint));
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        learnBlueprintsOnPickup_.push_back(std::move(*descriptor));
    }
    auto collectables =
        instance_value("collectablesOnPickup", JsonObject{}).and_then([](Json const& value) {
            return value.iterate_object();
        });
    if (!collectables)
        return std::unexpected(std::move(collectables.error()));
    for (auto const& pair : *collectables) {
        auto value = pair.second.to_string();
        if (!value)
            return std::unexpected(std::move(value.error()));
        collectablesOnPickup_[pair.first] = std::move(*value);
    }
    return {};
}

Item::~Item() = default;

Root& Item::root() const {
    return root_.get();
}

String Item::name() const {
    return name_;
}

std::uint64_t Item::count() const {
    return count_;
}

std::uint64_t Item::set_count(std::uint64_t count, bool overfill) {
    if (overfill)
        count_ = count;
    else
        count_ = std::min(count, maxStack_);
    return count - count_;
}

bool Item::stackable_with(std::optional<std::reference_wrapper<Item const>> item) const {
    return item && matches(item->get(), true);
}

std::uint64_t Item::max_stack() const {
    return maxStack_;
}

std::uint64_t Item::could_stack(std::optional<std::reference_wrapper<Item const>> item) const {
    if (count_ >= maxStack_ || !item || !item->get().count() || !stackable_with(item))
        return 0;
    return std::min(maxStack_ - count_, item->get().count());
}

bool Item::stack_with(std::optional<std::reference_wrapper<Item>> item) {
    std::uint64_t taken = could_stack(item);

    if (taken > 0 && item->get().consume(taken)) {
        count_ += taken;
        return true;
    } else {
        return false;
    }
}

bool Item::matches(ItemDescriptor const& descriptor, bool exactMatch) const {
    return descriptor.name() == name_ && (!exactMatch || descriptor.parameters() == parameters_);
}

bool Item::matches(Item const& other, bool exactMatch) const {
    return other.name_ == name_ && (!exactMatch || other.parameters_ == parameters_);
}

bool Item::consume(std::uint64_t count) {
    if (count_ >= count) {
        count_ -= count;
        return true;
    } else {
        return false;
    }
}

std::expected<std::shared_ptr<Item>, StarException> Item::take(std::uint64_t max) {
    std::uint64_t takeCount = std::min(count_, max);
    if (takeCount == 0)
        return std::shared_ptr<Item>();
    auto newItems = clone();
    if (!newItems)
        return std::unexpected(std::move(newItems.error()));
    if (*newItems) {
        auto overflow = (*newItems)->set_count(takeCount, false);
        if (overflow == takeCount)
            return std::shared_ptr<Item>();
        count_ -= takeCount - overflow;
        return std::move(*newItems);
    }
    auto logged = root().logger().warn("Could not clone {}, not moving {} items as requested.",
                                       friendly_name(), takeCount);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return std::shared_ptr<Item>();
}

bool Item::empty() const {
    return count_ == 0;
}

ItemDescriptor Item::descriptor() const {
    return ItemDescriptor(name_, count_, parameters_);
}

String Item::description() const {
    return description_;
}

String Item::friendly_name() const {
    return shortDescription_;
}

Rarity Item::rarity() const {
    return rarity_;
}

Item::IconView Item::primary_icon() const {
    return {{}, iconDrawables_};
}

Item::IconView Item::display_icon(bool secondary) const& {
    if (secondary && secondaryIconDrawables_)
        return {{}, *secondaryIconDrawables_};
    return primary_icon();
}

std::expected<List<Drawable>, StarException> Item::icon_drawables() const {
    auto const icon = primary_icon();
    List<Drawable> result;
    result.reserve(icon.layers.size() + icon.underlay.has_value());
    if (icon.underlay)
        result.push_back(icon.underlay->get());
    result.append_range(icon.layers);
    return result;
}

std::expected<std::optional<List<Drawable>>, StarException> Item::secondary_drawables() const {
    return secondaryIconDrawables_;
}

bool Item::has_secondary_drawables() const {
    return secondaryIconDrawables_.has_value();
}

std::expected<List<Drawable>, StarException>
Item::drop_drawables(std::optional<std::reference_wrapper<TileDrawer>>) const {
    auto drawables = icon_drawables();
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    Drawable::scale_all(*drawables, 1.0f / TILE_PIXELS);
    return drawables;
}

bool Item::two_handed() const {
    return twoHanded_;
}

float Item::time_to_live() const {
    return timeToLive_;
}

std::uint64_t Item::price() const {
    return price_ * count();
}

String Item::tooltip_kind() const {
    return tooltipKind_;
}

String Item::large_image() const {
    return largeImage_;
}

String Item::category() const {
    return category_;
}

std::expected<String, StarException> Item::pickup_sound() const {
    auto sound = root().random().sample_ref(pickupSounds_);
    if (!sound)
        return std::unexpected(std::move(sound.error()));
    return sound->get();
}

void Item::set_max_stack(std::uint64_t maxStack) {
    maxStack_ = maxStack;
}

void Item::set_description(String const& description) {
    description_ = description;
}

void Item::set_short_description(String const& description) {
    shortDescription_ = description;
}

void Item::set_rarity(Rarity rarity) {
    rarity_ = rarity;
}

void Item::set_price(std::uint64_t price) {
    price_ = price;
}

std::expected<void, StarException> Item::set_icon_drawables(List<Drawable> drawables) {
    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    if (auto result = normalize_icon_drawables(**metadata, drawables); !result)
        return result;
    iconDrawables_ = std::move(drawables);
    return {};
}

std::expected<void, StarException>
Item::set_secondary_icon_drawables(std::optional<List<Drawable>> drawables) {
    if (!drawables) {
        secondaryIconDrawables_.reset();
        return {};
    }
    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    if (auto result = normalize_icon_drawables(**metadata, *drawables); !result)
        return result;
    secondaryIconDrawables_ = std::move(drawables);
    return {};
}

void Item::set_two_handed(bool twoHanded) {
    twoHanded_ = twoHanded;
}

void Item::set_time_to_live(float timeToLive) {
    timeToLive_ = timeToLive;
}

std::expected<List<QuestArcDescriptor>, StarException> Item::pickup_quest_templates() const {
    auto templates =
        instance_value("pickupQuestTemplates", JsonArray{}).and_then([](Json const& value) {
            return value.iterate_array();
        });
    if (!templates)
        return std::unexpected(std::move(templates.error()));
    List<QuestArcDescriptor> result;
    for (auto const& quest : *templates) {
        auto descriptor = QuestArcDescriptor::from_json(root(), quest);
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        result.push_back(std::move(*descriptor));
    }
    return result;
}

std::expected<StringSet, StarException> Item::item_tags() const {
    return config_.get("itemTags", JsonArray{}).and_then([](Json const& value) {
        return json_to_string_set(value);
    });
}

std::expected<bool, StarException> Item::has_item_tag(String const& itemTag) const {
    auto configTags = config_.find("itemTags");
    if (!configTags)
        return std::unexpected(std::move(configTags.error()));
    if (!*configTags)
        return false;
    auto tags = (**configTags).get().iterate_array();
    if (!tags)
        return std::unexpected(std::move(tags.error()));
    bool found = false;
    for (auto const& entry : *tags) {
        auto tag = entry.string_ptr();
        if (!tag)
            return std::unexpected(std::move(tag.error()));
        found |= **tag == itemTag;
    }
    return found;
}

std::expected<Json, StarException> Item::instance_value(String const& name, Json const& def) const {
    return json_merge_query_def(name, def, config_, parameters_);
}

std::expected<Json, StarException> Item::instance_value_of_type(String const& name, Json::Type type,
                                                                Json const& def) const {
    auto value = instance_value(name, def);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (value->is_type(type))
        return value;
    return def;
}

std::expected<Json, StarException> Item::instance_values() const {
    auto parameters = parameters_.to_object();
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return config_.set_all(std::move(*parameters));
}

Json Item::config() const {
    return config_;
}

Json Item::parameters() const {
    return parameters_;
}

std::expected<void, StarException> Item::set_instance_value(String const& name, Json const& value) {
    auto current = parameters_.get(name, {});
    if (!current)
        return std::unexpected(std::move(current.error()));
    if (*current != value) {
        auto parameters = parameters_.set(name, value);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        parameters_ = std::move(*parameters);
    }
    return {};
}

String const& Item::directory() const& {
    return directory_;
}

List<ItemDescriptor> const& Item::learn_blueprints_on_pickup() const& {
    return learnBlueprintsOnPickup_;
}

StringMap<String> const& Item::collectables_on_pickup() const& {
    return collectablesOnPickup_;
}

std::expected<std::shared_ptr<GenericItem>, StarException>
GenericItem::create(Root& root, Json const& config, String const& directory,
                    Json const& parameters) {
    auto item = std::make_shared<GenericItem>(ConstructionKey{}, root);
    auto initialized = item->initialize(config, directory, parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> GenericItem::clone() const {
    return std::make_shared<GenericItem>(*this);
}

bool Item::items_equal(std::optional<std::reference_wrapper<Item const>> a,
                       std::optional<std::reference_wrapper<Item const>> b) {
    if (!a && !b)  // Both are null
        return true;
    if (a && b)  // Both aren't null, compare
        return a->get().stackable_with(b);
    else  // One is null, so not equal
        return false;
}

}  // namespace Star
