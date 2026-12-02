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
        String object_name;
        EntityId entity_id;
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
    std::expected<void, StarException> update(float dt, FireMode fire_mode, bool shifting,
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
    std::expected<InspectionResult, StarException> inspect(Vec2F const& position);

    [[nodiscard]]
    std::expected<float, StarException>
    inspection_level(std::shared_ptr<InspectableEntity> const& inspectable) const;
    [[nodiscard]]
    std::expected<float, StarException> point_inspection_level(Vec2F const& position) const;
    [[nodiscard]]
    std::expected<bool, StarException>
    has_line_of_sight(Vec2I const& position, Set<Vec2I> const& target_spaces = {}) const;

    [[nodiscard]]
    std::expected<String, StarException> inspection_failure_text(String const& failure_type,
                                                                 String const& species) const;

    void reset_attachment();

    float m_current_angle = 0;
    Vec2F m_current_position;

    String m_image;
    HandheldLight m_light;

    bool m_show_highlights;
    bool m_allow_scanning;
    bool m_require_line_of_sight;

    Vec2F m_inspection_angles;
    Vec2F m_inspection_ranges;
    float m_ambient_inspection_radius;
    std::size_t m_full_inspection_spaces;
    float m_minimum_inspection_level;
    std::optional<HashSet<EntityType>> m_inspectable_type_filter;

    FireMode m_last_fire_mode = FireMode::None;
    List<InspectionResult> m_inspection_results;
    std::uint64_t m_attachment_generation = 0;
};

// Owns scan output independently of the equipped tool. The event (including
// the log commit) and the chat action have separate acknowledgement points.
class InspectionDelivery {
public:
    void append(List<InspectionTool::InspectionResult> results) {
        if (results.empty())
            return;
        if (m_results.empty())
            m_results = std::move(results);
        else
            m_results.append_range(std::move(results));
    }

    void clear() {
        m_results.clear();
        m_next = 0;
        ++m_generation;
    }

    bool delivering() const {
        return m_delivering;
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
        if (m_delivering || m_results.empty())
            return true;
        m_delivering = true;
        auto release = make_scope_exit([&] { m_delivering = false; });
        auto const generation = m_generation;
        auto const end = m_results.size();
        while (m_next < end) {
            // No references into the queue cross a callback that can append or clear it.
            auto result = std::move(m_results[m_next]);
            if (result.event) {
                auto delivered = std::invoke(dispatch, std::as_const(*result.event));
                if (m_generation != generation)
                    return false;
                if (!delivered) {
                    m_results[m_next] = std::move(result);
                    return std::unexpected(std::move(delivered.error()));
                }
                std::invoke(record, std::as_const(result.event->object_name));
                if (m_generation != generation)
                    return false;
                result.event.reset();
            }

            auto published = std::invoke(chat, std::as_const(result.message));
            if (m_generation != generation)
                return false;
            if (!published) {
                m_results[m_next] = std::move(result);
                return std::unexpected(std::move(published.error()));
            }
            ++m_next;
        }
        if (m_next == m_results.size()) {
            m_results.clear();
            m_next = 0;
        }
        return true;
    }
private:
    List<InspectionTool::InspectionResult> m_results;
    std::size_t m_next = 0;
    std::uint64_t m_generation = 0;
    bool m_delivering = false;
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
    item->m_image = AssetPath::relative_to(directory, *image);
    // Inspection and scanning assets express the two offsets in tiles.
    auto light = parse_handheld_light(*item, 1.0f);
    if (!light)
        return std::unexpected(std::move(light.error()));
    item->m_light = *light;
    for (auto const& [key, target] :
         {std::pair{std::string_view("showHighlights"), std::ref(item->m_show_highlights)},
          std::pair{std::string_view("allowScanning"), std::ref(item->m_allow_scanning)}}) {
        auto value =
            item->instance_value(key).and_then([](Json const& value) { return value.to_bool(); });
        if (!value)
            return std::unexpected(std::move(value.error()));
        target.get() = *value;
    }
    auto line_of_sight = item->instance_value("requireLineOfSight", true);
    if (!line_of_sight)
        return std::unexpected(std::move(line_of_sight.error()));
    item->m_require_line_of_sight = *line_of_sight == Json(true);
    for (auto const& [key, target] :
         {std::pair{std::string_view("inspectionAngles"), std::ref(item->m_inspection_angles)},
          std::pair{std::string_view("inspectionRanges"), std::ref(item->m_inspection_ranges)}}) {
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
    item->m_ambient_inspection_radius = *ambient;
    auto spaces = item->instance_value("fullInspectionSpaces").and_then([](Json const& value) {
        return value.to_uint();
    });
    if (!spaces)
        return std::unexpected(std::move(spaces.error()));
    item->m_full_inspection_spaces = *spaces;
    auto minimum = item->instance_value("minimumInspectionLevel").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!minimum)
        return std::unexpected(std::move(minimum.error()));
    item->m_minimum_inspection_level = *minimum;
    auto filter = item->instance_value("inspectableTypeFilter");
    if (!filter)
        return std::unexpected(std::move(filter.error()));
    if (filter->is_type(Json::Type::Array)) {
        auto values = filter->to_array();
        if (!values)
            return std::unexpected(std::move(values.error()));
        item->m_inspectable_type_filter.emplace();
        for (auto const& value : *values) {
            if (!value.is_type(Json::Type::String))
                continue;
            auto name = value.to_string();
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (!EntityTypeNames)
                return std::unexpected(EntityTypeNames.error());
            auto type = EntityTypeNames->find_left_ref(*name);
            if (!type)
                return std::unexpected(std::move(type.error()));
            if (*type)
                item->m_inspectable_type_filter->add((*type)->get());
        }
    }
    return item;
}

InspectionTool::InspectionTool(InspectionTool const& other)
    : Item(other),
      m_image(other.m_image),
      m_light(other.m_light),
      m_show_highlights(other.m_show_highlights),
      m_allow_scanning(other.m_allow_scanning),
      m_require_line_of_sight(other.m_require_line_of_sight),
      m_inspection_angles(other.m_inspection_angles),
      m_inspection_ranges(other.m_inspection_ranges),
      m_ambient_inspection_radius(other.m_ambient_inspection_radius),
      m_full_inspection_spaces(other.m_full_inspection_spaces),
      m_minimum_inspection_level(other.m_minimum_inspection_level),
      m_inspectable_type_filter(other.m_inspectable_type_filter) {}

std::expected<std::shared_ptr<Item>, StarException> InspectionTool::clone() const {
    return std::make_shared<InspectionTool>(*this);
}

std::expected<void, StarException> InspectionTool::init(ToolUserEntity& owner, ToolHand hand) {
    reset_attachment();
    return ToolUserItem::init(owner, hand);
}

std::expected<void, StarException> InspectionTool::uninit() {
    reset_attachment();
    return ToolUserItem::uninit();
}

void InspectionTool::reset_attachment() {
    m_current_angle = 0;
    m_current_position = {};
    m_last_fire_mode = FireMode::None;
    m_inspection_results.clear();
    ++m_attachment_generation;
}

std::expected<void, StarException> InspectionTool::update(float, FireMode fire_mode, bool,
                                                          HashSet<MoveControlType> const&) {
    auto const generation = m_attachment_generation;
    auto pose = aimed_hand(m_light.light_offset);
    if (m_attachment_generation != generation)
        return {};
    if (!pose)
        return std::unexpected(std::move(pose.error()));
    m_current_angle = pose->angle;
    m_current_position = pose->position;
    root().spatialLogger().log_point("world", m_current_position, {0, 0, 255, 255});
    if (fire_mode != m_last_fire_mode && fire_mode != FireMode::None) {
        auto result = inspect(pose->aim_position);
        if (m_attachment_generation != generation)
            return {};
        if (!result)
            return std::unexpected(std::move(result.error()));
        m_inspection_results.push_back(std::move(*result));
    }
    m_last_fire_mode = fire_mode;
    return {};
}

std::expected<List<Drawable>, StarException> InspectionTool::drawables() const {
    auto metadata = root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable = Drawable::make_image(**metadata, m_image, 1.0f / tile_pixels, true,
                                         m_light.drawable_offset);
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    return List<Drawable>{std::move(*drawable)};
}

std::expected<void, StarException>
InspectionTool::append_light_sources(List<LightSource>& lights) const {
    return append_handheld_light(lights, m_light);
}

std::expected<float, StarException> InspectionTool::inspection_highlight_level(
    std::shared_ptr<InspectableEntity> const& inspectable) const {
    if (m_show_highlights)
        return inspection_level(inspectable);
    return 0;
}

List<InspectionTool::InspectionResult> InspectionTool::take_inspection_results() {
    return std::exchange(m_inspection_results, {});
}

std::expected<float, StarException>
InspectionTool::inspection_level(std::shared_ptr<InspectableEntity> const& inspectable) const {
    if (!initialized() || !inspectable->inspectable())
        return 0;

    if (m_inspectable_type_filter &&
        !m_inspectable_type_filter->contains(inspectable->entity_type()))
        return 0;

    if (auto tile_entity = as<TileEntity>(inspectable)) {
        float total_level = 0;

        // convert spaces to a set of world positions
        Set<Vec2I> space_set;
        for (auto space : tile_entity->spaces())
            space_set.add(tile_entity->tile_position() + space);

        for (auto space : space_set) {
            auto point_level = point_inspection_level(center_of_tile(space));
            if (!point_level)
                return std::unexpected(std::move(point_level.error()));
            if (*point_level > 0) {
                auto line_of_sight = has_line_of_sight(space, space_set);
                if (!line_of_sight)
                    return std::unexpected(std::move(line_of_sight.error()));
                if (*line_of_sight)
                    total_level += *point_level;
            }
        }
        return std::clamp(total_level / std::min(space_set.size(), m_full_inspection_spaces), 0.0f,
                          1.0f);
    } else
        return point_inspection_level(inspectable->position());
}

std::expected<float, StarException>
InspectionTool::point_inspection_level(Vec2F const& position) const {
    auto item_world = world();
    if (!item_world)
        return std::unexpected(std::move(item_world.error()));
    Vec2F gdiff = item_world->get().geometry().diff(position, m_current_position);
    float gdist = gdiff.magnitude();
    float angle_factor =
        (std::abs(angle_difference(gdiff.angle(), m_current_angle)) - m_inspection_angles[0]) /
        (m_inspection_angles[1] - m_inspection_angles[0]);
    float dist_factor =
        (gdist - m_inspection_ranges[0]) / (m_inspection_ranges[1] - m_inspection_ranges[0]);
    float ambient_factor = gdist / m_ambient_inspection_radius;
    return 1 -
           std::clamp(std::max(dist_factor, std::min(ambient_factor, angle_factor)), 0.0f, 1.0f);
}

std::expected<bool, StarException>
InspectionTool::has_line_of_sight(Vec2I const& position, Set<Vec2I> const& target_spaces) const {
    if (!m_require_line_of_sight)
        return true;
    auto item_world = world();
    if (!item_world)
        return std::unexpected(std::move(item_world.error()));
    auto collisions = item_world->get().collidingTilesAlongLine(center_of_tile(m_current_position),
                                                                center_of_tile(position));
    if (!collisions)
        return std::unexpected(std::move(collisions.error()));
    for (auto collision : *collisions) {
        if (collision != position && !target_spaces.contains(collision))
            return false;
    }
    return true;
}

std::expected<InspectionTool::InspectionResult, StarException>
InspectionTool::inspect(Vec2F const& position) {
    auto item_owner = owner();
    if (!item_owner)
        return std::unexpected(std::move(item_owner.error()));
    auto species = item_owner->get().species();
    auto check = [&](std::shared_ptr<InspectableEntity> const& entity)
        -> std::expected<std::optional<InspectionResult>, StarException> {
        if (m_inspectable_type_filter &&
            !m_inspectable_type_filter->contains(entity->entity_type()))
            return {};
        if (entity->inspectable()) {
            auto level = inspection_level(entity);
            if (!level)
                return std::unexpected(std::move(level.error()));
            if (*level >= m_minimum_inspection_level) {
                auto description = entity->inspection_description(species);
                if (!description)
                    return std::unexpected(std::move(description.error()));
                InspectionResult result{.message = std::move(*description).value_or(String{})};
                if (m_allow_scanning) {
                    auto log_name = entity->inspection_log_name();
                    if (!log_name)
                        return std::unexpected(std::move(log_name.error()));
                    if (*log_name)
                        result.event.emplace(ScanEvent{std::move(**log_name), entity->entityId()});
                }
                return result;
            }
        }
        return {};
    };
    auto item_world = world();
    if (!item_world)
        return std::unexpected(std::move(item_world.error()));
    WorldGeometry geometry = item_world->get().geometry();
    auto candidates =
        item_world->get()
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
                                          auto hit_poly = entity->hit_poly();
                                          if (!hit_poly)
                                              return std::unexpected(std::move(hit_poly.error()));
                                          if (!*hit_poly)
                                              return false;
                                          return geometry.poly_contains(**hit_poly, position);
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
    auto at_tile = item_world->get().atTile<InspectableEntity>(Vec2I::floor(position));
    if (!at_tile)
        return std::unexpected(std::move(at_tile.error()));
    for (auto const& entity : *at_tile) {
        auto result = check(entity);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return std::move(**result);
    }
    auto line_of_sight = has_line_of_sight(Vec2I::floor(position));
    if (!line_of_sight)
        return std::unexpected(std::move(line_of_sight.error()));
    bool out_of_range = !*line_of_sight;
    if (!out_of_range) {
        auto level = point_inspection_level(center_of_tile(position));
        if (!level)
            return std::unexpected(std::move(level.error()));
        out_of_range = *level < m_minimum_inspection_level;
    }
    auto message_result = [](String message) {
        return InspectionResult{.message = std::move(message)};
    };
    if (out_of_range)
        return inspection_failure_text("outOfRangeText", species).transform(message_result);
    MaterialId fg_material =
        item_world->get().material(Vec2I::floor(position), TileLayer::Foreground);
    MaterialId fg_mod = item_world->get().mod(Vec2I(position.floor()), TileLayer::Foreground);
    auto material_database = root().material_database();
    if (!material_database)
        return std::unexpected(std::move(material_database.error()));
    if (is_real_material(fg_material)) {
        auto description = is_real_mod(fg_mod)
                               ? (*material_database)->mod_description(fg_mod, species)
                               : (*material_database)->material_description(fg_material, species);
        return std::move(description).transform(message_result);
    }
    auto liquid_level = item_world->get().liquidLevel(Vec2I::floor(position));
    auto liquids_database = root().liquids_database();
    if (!liquids_database)
        return std::unexpected(std::move(liquids_database.error()));
    if (liquid_level.liquid != empty_liquid_id)
        return (*liquids_database)
            ->liquid_description(liquid_level.liquid, species)
            .transform(message_result);
    MaterialId bg_material =
        item_world->get().material(Vec2I::floor(position), TileLayer::Background);
    MaterialId bg_mod = item_world->get().mod(Vec2I(position.floor()), TileLayer::Background);
    if (is_real_material(bg_material)) {
        auto description = is_real_mod(bg_mod)
                               ? (*material_database)->mod_description(bg_mod, species)
                               : (*material_database)->material_description(bg_material, species);
        return std::move(description).transform(message_result);
    }
    return inspection_failure_text("nothingThereText", species).transform(message_result);
}

std::expected<String, StarException>
InspectionTool::inspection_failure_text(String const& failure_type, String const& species) const {
    auto failure_text = instance_value(failure_type);
    if (!failure_text)
        return std::unexpected(std::move(failure_text.error()));
    auto contains = failure_text->contains(species);
    if (!contains)
        return std::unexpected(std::move(contains.error()));
    auto options = failure_text->get_array(*contains ? species : String("default"));
    if (!options)
        return std::unexpected(std::move(options.error()));
    auto option = options->wrap(root().random().next_u64());
    if (!option)
        return std::unexpected(std::move(option.error()));
    return option->get().to_string();
}

}  // namespace Star
