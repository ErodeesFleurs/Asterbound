module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.json_extra;
import star.math_common;
import star.algorithm;
import star.random;
import star.id_map;
import star.list;
import star.bi_map;
import star.data_stream;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.rect;
import star.a_star;
import star.audio;
import star.thread;
import star.map;
import star.set;
import star.vector;
import star.color;
import star.string;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.game_types;
import star.liquid_types;
import star.material_types;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;

import star.collision_block;
import star.item_descriptor;
import star.item;
import star.pointable_item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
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
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;

import star.light_source;
import star.entity_rendering;
import star.inspectable_entity;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

export module star.inspection_tool;
import star.liquids_database;
import star.material_database;

export namespace Star {

class InspectionTool : public Item, public PointableItem, public ToolUserItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<InspectionTool, Item, PointableItem, ToolUserItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<InspectionTool>();
    }

    struct ScanEvent {
        String objectName;
        EntityId entityId;
    };

    struct InspectionResult {
        String message;
        std::optional<ScanEvent> event = {};
    };

    InspectionTool(InspectionTool const& other);

    [[nodiscard]]
    static std::expected<std::shared_ptr<InspectionTool>, StarException>
    create(Root& root, Json const& config, String const& directory,
           Json const& parameters = JsonObject());

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<void, StarException> init(ToolUserEntity& owner, ToolHand hand) override;
    [[nodiscard]]
    std::expected<void, StarException> uninit() override;
    [[nodiscard]]
    std::expected<void, StarException> update(float dt, FireMode fireMode, bool shifting,
                                              HashSet<MoveControlType> const& moves) override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;

    [[nodiscard]]
    std::expected<void, StarException> append_light_sources(List<LightSource>& lights) const;

    [[nodiscard]]
    std::expected<float, StarException>
    inspection_highlight_level(std::shared_ptr<InspectableEntity> const& inspectable) const;

    List<InspectionResult> take_inspection_results();
private:
    explicit InspectionTool(Root& root) : Item(root) {}
    [[nodiscard]]
    std::expected<InspectionResult, StarException> inspect_(Vec2F const& position);

    [[nodiscard]]
    std::expected<float, StarException>
    inspection_level_(std::shared_ptr<InspectableEntity> const& inspectable) const;
    [[nodiscard]]
    std::expected<float, StarException> point_inspection_level_(Vec2F const& position) const;
    [[nodiscard]]
    std::expected<bool, StarException>
    has_line_of_sight_(Vec2I const& position, Set<Vec2I> const& targetSpaces = {}) const;

    [[nodiscard]]
    std::expected<String, StarException> inspection_failure_text_(String const& failureType,
                                                                  String const& species) const;

    void reset_attachment_();

    float currentAngle_ = 0;
    Vec2F currentPosition_;

    String image_;
    HandheldLight light_;

    bool showHighlights_;
    bool allowScanning_;
    bool requireLineOfSight_;

    Vec2F inspectionAngles_;
    Vec2F inspectionRanges_;
    float ambientInspectionRadius_;
    std::size_t fullInspectionSpaces_;
    float minimumInspectionLevel_;
    std::optional<HashSet<EntityType>> inspectableTypeFilter_;

    FireMode lastFireMode_ = FireMode::None;
    List<InspectionResult> inspectionResults_;
    std::uint64_t attachmentGeneration_ = 0;
};

// Owns scan output independently of the equipped tool. The event (including
// the log commit) and the chat action have separate acknowledgement points.
class InspectionDelivery {
public:
    void append(List<InspectionTool::InspectionResult> results) {
        if (results.empty())
            return;
        if (results_.empty())
            results_ = std::move(results);
        else
            results_.append_range(std::move(results));
    }

    void clear() {
        results_.clear();
        next_ = 0;
        ++generation_;
    }

    bool delivering() const {
        return delivering_;
    }

    // Returns false if a callback retired this world/character's queue.
    template <typename Dispatch, typename Record, typename Chat>
    requires std::same_as<std::invoke_result_t<Dispatch&, InspectionTool::ScanEvent const&>,
                          std::expected<void, StarException>> &&
             std::same_as<std::invoke_result_t<Record&, String const&>, void> &&
             std::same_as<std::invoke_result_t<Chat&, String const&>,
                          std::expected<void, StarException>>
    [[nodiscard]] std::expected<bool, StarException> deliver(Dispatch&& dispatch, Record&& record,
                                                             Chat&& chat) {
        if (delivering_ || results_.empty())
            return true;
        delivering_ = true;
        auto release = make_scope_exit([&] { delivering_ = false; });
        auto const generation = generation_;
        auto const end = results_.size();
        while (next_ < end) {
            // No references into the queue cross a callback that can append or clear it.
            auto result = std::move(results_[next_]);
            if (result.event) {
                auto delivered = std::invoke(dispatch, std::as_const(*result.event));
                if (generation_ != generation)
                    return false;
                if (!delivered) {
                    results_[next_] = std::move(result);
                    return std::unexpected(std::move(delivered.error()));
                }
                std::invoke(record, std::as_const(result.event->objectName));
                if (generation_ != generation)
                    return false;
                result.event.reset();
            }

            auto published = std::invoke(chat, std::as_const(result.message));
            if (generation_ != generation)
                return false;
            if (!published) {
                results_[next_] = std::move(result);
                return std::unexpected(std::move(published.error()));
            }
            ++next_;
        }
        if (next_ == results_.size()) {
            results_.clear();
            next_ = 0;
        }
        return true;
    }
private:
    List<InspectionTool::InspectionResult> results_;
    std::size_t next_ = 0;
    std::uint64_t generation_ = 0;
    bool delivering_ = false;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<InspectionTool>, StarException>
InspectionTool::create(Root& root, Json const& config, String const& directory,
                       Json const& parameters) {
    auto item = std::shared_ptr<InspectionTool>(new InspectionTool(root));
    auto initialized = item->initialize(config, directory, parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto image =
        item->instance_value("image").and_then([](Json const& value) { return value.to_string(); });
    if (!image)
        return std::unexpected(std::move(image.error()));
    item->image_ = AssetPath::relative_to(directory, *image);
    // Inspection and scanning assets express the two offsets in tiles.
    auto light = parse_handheld_light(*item, 1.0f);
    if (!light)
        return std::unexpected(std::move(light.error()));
    item->light_ = *light;
    for (auto const& [key, target] :
         {std::pair{std::string_view("showHighlights"), std::ref(item->showHighlights_)},
          std::pair{std::string_view("allowScanning"), std::ref(item->allowScanning_)}}) {
        auto value =
            item->instance_value(key).and_then([](Json const& value) { return value.to_bool(); });
        if (!value)
            return std::unexpected(std::move(value.error()));
        target.get() = *value;
    }
    auto lineOfSight = item->instance_value("requireLineOfSight", true);
    if (!lineOfSight)
        return std::unexpected(std::move(lineOfSight.error()));
    item->requireLineOfSight_ = *lineOfSight == Json(true);
    for (auto const& [key, target] :
         {std::pair{std::string_view("inspectionAngles"), std::ref(item->inspectionAngles_)},
          std::pair{std::string_view("inspectionRanges"), std::ref(item->inspectionRanges_)}}) {
        auto value = item->instance_value(key).and_then(json_to_vec2f);
        if (!value)
            return std::unexpected(std::move(value.error()));
        target.get() = *value;
    }
    auto ambient = item->instance_value("ambientInspectionRadius").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!ambient)
        return std::unexpected(std::move(ambient.error()));
    item->ambientInspectionRadius_ = *ambient;
    auto spaces = item->instance_value("fullInspectionSpaces").and_then([](Json const& value) {
        return value.to_uint();
    });
    if (!spaces)
        return std::unexpected(std::move(spaces.error()));
    item->fullInspectionSpaces_ = *spaces;
    auto minimum = item->instance_value("minimumInspectionLevel").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!minimum)
        return std::unexpected(std::move(minimum.error()));
    item->minimumInspectionLevel_ = *minimum;
    auto filter = item->instance_value("inspectableTypeFilter");
    if (!filter)
        return std::unexpected(std::move(filter.error()));
    if (filter->is_type(Json::Type::Array)) {
        auto values = filter->to_array();
        if (!values)
            return std::unexpected(std::move(values.error()));
        item->inspectableTypeFilter_.emplace();
        for (auto const& value : *values) {
            if (!value.is_type(Json::Type::String))
                continue;
            auto name = value.to_string();
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (!ENTITY_TYPE_NAMES)
                return std::unexpected(ENTITY_TYPE_NAMES.error());
            auto type = ENTITY_TYPE_NAMES->find_left_ref(*name);
            if (!type)
                return std::unexpected(std::move(type.error()));
            if (*type)
                item->inspectableTypeFilter_->add((*type)->get());
        }
    }
    return item;
}

InspectionTool::InspectionTool(InspectionTool const& other)
    : Item(other),
      image_(other.image_),
      light_(other.light_),
      showHighlights_(other.showHighlights_),
      allowScanning_(other.allowScanning_),
      requireLineOfSight_(other.requireLineOfSight_),
      inspectionAngles_(other.inspectionAngles_),
      inspectionRanges_(other.inspectionRanges_),
      ambientInspectionRadius_(other.ambientInspectionRadius_),
      fullInspectionSpaces_(other.fullInspectionSpaces_),
      minimumInspectionLevel_(other.minimumInspectionLevel_),
      inspectableTypeFilter_(other.inspectableTypeFilter_) {}

std::expected<std::shared_ptr<Item>, StarException> InspectionTool::clone() const {
    return std::make_shared<InspectionTool>(*this);
}

std::expected<void, StarException> InspectionTool::init(ToolUserEntity& owner, ToolHand hand) {
    reset_attachment_();
    return ToolUserItem::init(owner, hand);
}

std::expected<void, StarException> InspectionTool::uninit() {
    reset_attachment_();
    return ToolUserItem::uninit();
}

void InspectionTool::reset_attachment_() {
    currentAngle_ = 0;
    currentPosition_ = {};
    lastFireMode_ = FireMode::None;
    inspectionResults_.clear();
    ++attachmentGeneration_;
}

std::expected<void, StarException> InspectionTool::update(float, FireMode fireMode, bool,
                                                          HashSet<MoveControlType> const&) {
    auto const generation = attachmentGeneration_;
    auto pose = aimed_hand(light_.lightOffset);
    if (attachmentGeneration_ != generation)
        return {};
    if (!pose)
        return std::unexpected(std::move(pose.error()));
    currentAngle_ = pose->angle;
    currentPosition_ = pose->position;
    root().spatial_logger().log_point("world", currentPosition_, {0, 0, 255, 255});
    if (fireMode != lastFireMode_ && fireMode != FireMode::None) {
        auto result = inspect_(pose->aimPosition);
        if (attachmentGeneration_ != generation)
            return {};
        if (!result)
            return std::unexpected(std::move(result.error()));
        inspectionResults_.push_back(std::move(*result));
    }
    lastFireMode_ = fireMode;
    return {};
}

std::expected<List<Drawable>, StarException> InspectionTool::drawables() const {
    auto metadata = root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable =
        Drawable::make_image(**metadata, image_, 1.0f / TILE_PIXELS, true, light_.drawableOffset);
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    return List<Drawable>{std::move(*drawable)};
}

std::expected<void, StarException>
InspectionTool::append_light_sources(List<LightSource>& lights) const {
    return append_handheld_light(lights, light_);
}

std::expected<float, StarException> InspectionTool::inspection_highlight_level(
    std::shared_ptr<InspectableEntity> const& inspectable) const {
    if (showHighlights_)
        return inspection_level_(inspectable);
    return 0;
}

List<InspectionTool::InspectionResult> InspectionTool::take_inspection_results() {
    return std::exchange(inspectionResults_, {});
}

std::expected<float, StarException>
InspectionTool::inspection_level_(std::shared_ptr<InspectableEntity> const& inspectable) const {
    if (!initialized() || !inspectable->inspectable())
        return 0;

    if (inspectableTypeFilter_ && !inspectableTypeFilter_->contains(inspectable->entity_type()))
        return 0;

    if (auto tileEntity = as<TileEntity>(inspectable)) {
        float totalLevel = 0;

        // convert spaces to a set of world positions
        Set<Vec2I> spaceSet;
        for (auto space : tileEntity->spaces())
            spaceSet.add(tileEntity->tile_position() + space);

        for (auto space : spaceSet) {
            auto pointLevel = point_inspection_level_(center_of_tile(space));
            if (!pointLevel)
                return std::unexpected(std::move(pointLevel.error()));
            if (*pointLevel > 0) {
                auto lineOfSight = has_line_of_sight_(space, spaceSet);
                if (!lineOfSight)
                    return std::unexpected(std::move(lineOfSight.error()));
                if (*lineOfSight)
                    totalLevel += *pointLevel;
            }
        }
        return std::clamp(totalLevel / std::min(spaceSet.size(), fullInspectionSpaces_), 0.0f,
                          1.0f);
    } else
        return point_inspection_level_(inspectable->position());
}

std::expected<float, StarException>
InspectionTool::point_inspection_level_(Vec2F const& position) const {
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    Vec2F gdiff = itemWorld->get().geometry().diff(position, currentPosition_);
    float gdist = gdiff.magnitude();
    float angleFactor =
        (std::abs(angle_difference(gdiff.angle(), currentAngle_)) - inspectionAngles_[0]) /
        (inspectionAngles_[1] - inspectionAngles_[0]);
    float distFactor =
        (gdist - inspectionRanges_[0]) / (inspectionRanges_[1] - inspectionRanges_[0]);
    float ambientFactor = gdist / ambientInspectionRadius_;
    return 1 - std::clamp(std::max(distFactor, std::min(ambientFactor, angleFactor)), 0.0f, 1.0f);
}

std::expected<bool, StarException>
InspectionTool::has_line_of_sight_(Vec2I const& position, Set<Vec2I> const& targetSpaces) const {
    if (!requireLineOfSight_)
        return true;
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    auto collisions = itemWorld->get().colliding_tiles_along_line(center_of_tile(currentPosition_),
                                                                  center_of_tile(position));
    if (!collisions)
        return std::unexpected(std::move(collisions.error()));
    for (auto collision : *collisions) {
        if (collision != position && !targetSpaces.contains(collision))
            return false;
    }
    return true;
}

std::expected<InspectionTool::InspectionResult, StarException>
InspectionTool::inspect_(Vec2F const& position) {
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto species = itemOwner->get().species();
    auto check = [&](std::shared_ptr<InspectableEntity> const& entity)
        -> std::expected<std::optional<InspectionResult>, StarException> {
        if (inspectableTypeFilter_ && !inspectableTypeFilter_->contains(entity->entity_type()))
            return {};
        if (entity->inspectable()) {
            auto level = inspection_level_(entity);
            if (!level)
                return std::unexpected(std::move(level.error()));
            if (*level >= minimumInspectionLevel_) {
                auto description = entity->inspection_description(species);
                if (!description)
                    return std::unexpected(std::move(description.error()));
                InspectionResult result{.message = std::move(*description).value_or(String{})};
                if (allowScanning_) {
                    auto logName = entity->inspection_log_name();
                    if (!logName)
                        return std::unexpected(std::move(logName.error()));
                    if (*logName)
                        result.event.emplace(ScanEvent{std::move(**logName), entity->entity_id()});
                }
                return result;
            }
        }
        return {};
    };
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    WorldGeometry geometry = itemWorld->get().geometry();
    auto candidates =
        itemWorld->get()
            .query<InspectableEntity>(RectF::with_center(position, Vec2F()),
                                      [&](std::shared_ptr<InspectableEntity> const& entity)
                                          -> std::expected<bool, StarException> {
                                          if (entity->entity_type() == EntityType::Object)
                                              return false;
                                          auto contained =
                                              geometry.rect_contains(entity->meta_bound_box()
                                                                         .translated(
                                                                             entity->position()),
                                                                     position);
                                          if (!contained)
                                              return std::unexpected(std::move(contained.error()));
                                          if (!*contained)
                                              return false;
                                          auto hitPoly = entity->hit_poly();
                                          if (!hitPoly)
                                              return std::unexpected(std::move(hitPoly.error()));
                                          if (!*hitPoly)
                                              return false;
                                          return geometry.poly_contains(**hitPoly, position);
                                      });
    if (!candidates)
        return std::unexpected(std::move(candidates.error()));
    for (auto const& entity : *candidates) {
        auto result = check(entity);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return std::move(**result);
    }
    auto atTile = itemWorld->get().at_tile<InspectableEntity>(Vec2I::floor(position));
    if (!atTile)
        return std::unexpected(std::move(atTile.error()));
    for (auto const& entity : *atTile) {
        auto result = check(entity);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return std::move(**result);
    }
    auto lineOfSight = has_line_of_sight_(Vec2I::floor(position));
    if (!lineOfSight)
        return std::unexpected(std::move(lineOfSight.error()));
    bool outOfRange = !*lineOfSight;
    if (!outOfRange) {
        auto level = point_inspection_level_(center_of_tile(position));
        if (!level)
            return std::unexpected(std::move(level.error()));
        outOfRange = *level < minimumInspectionLevel_;
    }
    auto messageResult = [](String message) {
        return InspectionResult{.message = std::move(message)};
    };
    if (outOfRange)
        return inspection_failure_text_("outOfRangeText", species).transform(messageResult);
    MaterialId fgMaterial =
        itemWorld->get().material(Vec2I::floor(position), TileLayer::Foreground);
    MaterialId fgMod = itemWorld->get().mod(Vec2I(position.floor()), TileLayer::Foreground);
    auto materialDatabase = root().material_database();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));
    if (is_real_material(fgMaterial)) {
        auto description = is_real_mod(fgMod)
                               ? (*materialDatabase)->mod_description(fgMod, species)
                               : (*materialDatabase)->material_description(fgMaterial, species);
        return std::move(description).transform(messageResult);
    }
    auto liquidLevel = itemWorld->get().liquid_level(Vec2I::floor(position));
    auto liquidsDatabase = root().liquids_database();
    if (!liquidsDatabase)
        return std::unexpected(std::move(liquidsDatabase.error()));
    if (liquidLevel.liquid != EMPTY_LIQUID_ID)
        return (*liquidsDatabase)
            ->liquid_description(liquidLevel.liquid, species)
            .transform(messageResult);
    MaterialId bgMaterial =
        itemWorld->get().material(Vec2I::floor(position), TileLayer::Background);
    MaterialId bgMod = itemWorld->get().mod(Vec2I(position.floor()), TileLayer::Background);
    if (is_real_material(bgMaterial)) {
        auto description = is_real_mod(bgMod)
                               ? (*materialDatabase)->mod_description(bgMod, species)
                               : (*materialDatabase)->material_description(bgMaterial, species);
        return std::move(description).transform(messageResult);
    }
    return inspection_failure_text_("nothingThereText", species).transform(messageResult);
}

std::expected<String, StarException>
InspectionTool::inspection_failure_text_(String const& failureType, String const& species) const {
    auto failureText = instance_value(failureType);
    if (!failureText)
        return std::unexpected(std::move(failureText.error()));
    auto contains = failureText->contains(species);
    if (!contains)
        return std::unexpected(std::move(contains.error()));
    auto options = failureText->get_array(*contains ? species : String("default"));
    if (!options)
        return std::unexpected(std::move(options.error()));
    auto option = options->wrap(root().random().next_u64());
    if (!option)
        return std::unexpected(std::move(option.error()));
    return option->get().to_string();
}

}  // namespace Star
