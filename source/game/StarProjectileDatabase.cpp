import std;
import star.asset_path;
import star.assets;
import star.bi_map;
import star.byte_array;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.entity;
import star.entity_rendering_types;
import star.force_regions;
import star.format;
import star.game_types;
import star.json;
import star.json_extra;
import star.light_source;
import star.list;
import star.logging;
import star.math_common;
import star.movement_controller;
import star.net_compatibility;
import star.physics_entity;
import star.poly;
import star.projectile;
import star.projectile_database;
import star.root;
import star.set;
import star.status_types;
import star.string;
import star.string_view;

namespace Star {

namespace {

template <typename Field, typename Value>
concept field_assignable_from = requires(Field& field, Value&& value) { field = std::move(value); };

template <typename Field, typename Value>
requires field_assignable_from<Field, Value>
std::expected<void, StarException> assign_field(Field& field,
                                                std::expected<Value, StarException> value) {
    if (!value)
        return std::unexpected(std::move(value.error()));
    field = std::move(*value);
    return {};
}

constexpr auto max_projectile_frames = std::uint64_t{std::numeric_limits<int>::max()} + 1;

std::expected<unsigned, StarException> read_frame_count(Json const& config, String const& key,
                                                        unsigned minimum) {
    auto count = config.get_double(key, minimum);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!is_finite(*count) || *count < minimum || *count > max_projectile_frames ||
        std::trunc(*count) != *count)
        return std::unexpected(
            ProjectileDatabaseException::format("{} must be an integer between {} and {}", key,
                                                minimum, max_projectile_frames));
    return static_cast<unsigned>(*count);
}

std::expected<MovementParameters, StarException> parse_movement_parameters(Json const& settings) {
    auto has_categories = settings.contains("physicsEffectCategories");
    if (!has_categories)
        return std::unexpected(std::move(has_categories.error()));
    auto parameters = MovementParameters::create(settings);
    // Explicit null is treated by the movement parser, not as an absent key.
    if (parameters && !*has_categories)
        parameters->physics_effect_categories = StringSet{"projectile"};
    return parameters;
}

template <typename T, typename Parse>
concept projectile_parser_for =
    std::invocable<Parse&, Json const&> &&
    std::same_as<std::invoke_result_t<Parse&, Json const&>, std::expected<T, StarException>>;

template <typename T, typename Parse>
requires projectile_parser_for<T, Parse>
std::expected<std::vector<std::pair<T, bool>>, StarException>
read_physics_templates(Json const& config, String const& key, Parse parse) {
    auto entry = config.find(key);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    std::vector<std::pair<T, bool>> templates;
    if (!*entry)
        return templates;
    auto object = (*entry)->get().iterate_object();
    if (!object)
        return std::unexpected(std::move(object.error()));

    using Entry =
        std::pair<std::reference_wrapper<String const>, std::reference_wrapper<Json const>>;
    std::vector<Entry> entries;
    entries.reserve(object->container->size());
    for (auto const& [name, definition] : *object)
        entries.emplace_back(std::cref(name), std::cref(definition));
    std::ranges::sort(entries, {},
                      [](Entry const& value) -> String const& { return value.first.get(); });

    templates.reserve(entries.size());
    for (auto const& value : entries) {
        auto const& definition = value.second.get();
        auto parsed = parse(definition);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        auto enabled = definition.get_bool("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        templates.emplace_back(std::move(*parsed), *enabled);
    }
    return templates;
}

std::expected<ProjectilePhysicsTemplates, StarException> read_physics(Json const& config) {
    auto forces = read_physics_templates<PhysicsForceRegion>(config, "physicsForces",
                                                             json_to_physics_force_region);
    if (!forces)
        return std::unexpected(std::move(forces.error()));
    auto collisions =
        read_physics_templates<PhysicsMovingCollision>(config, "physicsCollisions",
                                                       PhysicsMovingCollision::fromJson);
    if (!collisions)
        return std::unexpected(std::move(collisions.error()));
    return ProjectilePhysicsTemplates{std::move(*forces), std::move(*collisions)};
}

}  // namespace

std::expected<ProjectileAnimationTiming, StarException>
ProjectileConfig::animation_timing(double raw_cycle) const {
    if (frame_number == 0 ||
        std::uint64_t{frame_number} + windup_frames + winddown_frames > max_projectile_frames)
        return std::unexpected(ProjectileDatabaseException(
            "Total projectile frame count must be representable by signed frame indices"));
    // A single static frame has no transitions to time (the stock hive bomb uses zero).
    if (raw_cycle == 0 && frame_number == 1 && windup_frames == 0 && winddown_frames == 0)
        return ProjectileAnimationTiming{};
    if (!is_finite(raw_cycle) || raw_cycle <= 0.0 || raw_cycle > std::numeric_limits<float>::max())
        return std::unexpected(ProjectileDatabaseException(
            "Projectile animationCycle must be finite, positive and representable as a float"));
    float cycle = static_cast<float>(raw_cycle);
    float time_per_frame = cycle / static_cast<float>(frame_number);
    float windup_duration = time_per_frame * static_cast<float>(windup_frames);
    float winddown_duration = time_per_frame * static_cast<float>(winddown_frames);
    auto finite = classify_finite(time_per_frame, windup_duration, winddown_duration);
    if (!finite[0] || time_per_frame <= 0.0f || !finite[1] || !finite[2])
        return std::unexpected(ProjectileDatabaseException(
            "Projectile animationCycle and frame counts yield invalid frame durations"));
    return ProjectileAnimationTiming{cycle, time_per_frame, windup_duration, winddown_duration};
}

std::expected<MovementParameters, StarException>
ProjectileConfig::merge_movement_parameters(Json const& overrides) const {
    return parse_movement_parameters(json_merge(movement_settings, overrides));
}

std::expected<std::shared_ptr<ProjectileDatabase>, StarException>
ProjectileDatabase::create(Root& root) {
    struct MakeShared final : ProjectileDatabase {
        explicit MakeShared(Root& root) : ProjectileDatabase(root) {}
    };
    auto database = std::make_shared<MakeShared>(root);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan_extension("projectile");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = (*assets)->queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& scanned_file : files->get()) {
        String const& file = scanned_file.string();
        auto config = read_config(**assets, file);
        if (!config) {
            if (auto logged =
                    root.logger().error_exception(Star::format("Could not read projectile '{}'",
                                                               file),
                                                  ExceptionDiagnostic(config.error()));
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        auto const& type_name = (*config)->type_name;
        if (!database->m_configs.try_emplace(type_name, std::move(*config)).second) {
            auto error = (*assets)->with_asset_context(ProjectileDatabaseException::
                                                           format("Duplicate projectile asset "
                                                                  "typeName {}. configfile {}",
                                                                  type_name, file),
                                                       file, "Loading projectile");
            if (auto logged = root.logger().error_exception("Error loading projectile",
                                                            ExceptionDiagnostic(error));
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    return database;
}

StringList ProjectileDatabase::all_projectile_types() const {
    return m_configs.keys();
}

bool ProjectileDatabase::is_projectile(String const& type_name) const {
    return m_configs.contains(type_name);
}

std::expected<std::reference_wrapper<std::shared_ptr<const ProjectileConfig> const>, StarException>
ProjectileDatabase::find_config(String const& type) const {
    if (auto config = m_configs.find_ref(type))
        return *config;
    return std::unexpected(
        ProjectileDatabaseException::format("Unknown projectile with typeName {}.", type));
}

std::expected<Json, StarException> ProjectileDatabase::projectile_config(String const& type) const {
    auto config = find_config(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get()->config;
}

std::expected<String, StarException>
ProjectileDatabase::damage_kind_image(String const& type) const {
    auto config = find_config(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get()->damage_kind_image;
}

std::expected<float, StarException>
ProjectileDatabase::gravity_multiplier(String const& type) const {
    auto config = find_config(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get()->gravity_multiplier;
}

std::expected<std::shared_ptr<Projectile>, StarException>
ProjectileDatabase::create_projectile(String const& type, Json const& parameters) const {
    auto config = find_config(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return Projectile::create(m_root, config->get(), parameters);
}

std::expected<std::shared_ptr<Projectile>, StarException>
ProjectileDatabase::net_load_projectile(ByteArray const& net_store,
                                        NetCompatibilityRules rules) const {
    DataStreamReader ds(net_store.span());
    ds.set_stream_compatibility_version(rules);
    auto type_name = ds.read<String>();
    if (!type_name)
        return std::unexpected(std::move(type_name.error()));
    auto config = find_config(*type_name);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return Projectile::create(m_root, config->get(), ds, rules);
}

std::expected<std::shared_ptr<const ProjectileConfig>, StarException>
ProjectileDatabase::read_config(Assets const& assets, String const& path) {
    auto loaded = [&]() -> std::expected<std::shared_ptr<const ProjectileConfig>, StarException> {
        auto document = assets.json(path);
        if (!document)
            return std::unexpected(std::move(document.error()));
        Json const& json = *document;
        auto config = std::make_shared<ProjectileConfig>();

        if (auto read = assign_field(config->type_name, json.get_string("projectileName")); !read)
            return std::unexpected(std::move(read.error()));
        config->directory = AssetPath::directory(path);
        if (auto read = assign_field(config->description, json.get_string("description", ""));
            !read)
            return std::unexpected(std::move(read.error()));

        auto bound_box = json.opt("boundBox");
        if (!bound_box)
            return std::unexpected(std::move(bound_box.error()));
        if (*bound_box) {
            if (auto read = assign_field(config->bound_box, json_to_rectf(**bound_box)); !read)
                return std::unexpected(std::move(read.error()));
        }

        auto physics_type = json.get_string("physics", "default");
        if (!physics_type)
            return std::unexpected(std::move(physics_type.error()));
        auto movement_settings = json.opt("movementSettings");
        if (!movement_settings)
            return std::unexpected(std::move(movement_settings.error()));
        if (*movement_settings) {
            if (auto object = (*movement_settings)->object_ptr(); !object)
                return std::unexpected(std::move(object.error()));
        }
        auto physics_path = Star::format("/projectiles/physics.config:{}", *physics_type);
        auto physics = assets.json(physics_path);
        if (!physics)
            return std::unexpected(assets.with_asset_context(std::move(physics.error()),
                                                             physics_path,
                                                             "Loading projectile physics"));
        // Even an absent asset movement patch was historically an empty object, not null.
        config->movement_settings = *movement_settings ? json_merge(*physics, **movement_settings)
                                    : physics->is_type(Json::Type::Object) ? std::move(*physics)
                                                                           : Json(JsonObject{});
        config->default_movement =
            parse_movement_parameters(config->movement_settings)
                .transform_error([&](StarException error) {
                    return assets.with_asset_context(std::move(error), path,
                                                     "Loading projectile movement");
                });
        config->gravity_multiplier =
            config->movement_settings.get_float("gravityMultiplier", 1.0f)
                .transform_error([&](StarException error) {
                    return assets.with_asset_context(std::move(error), path,
                                                     "Reading projectile gravity");
                });

        if (auto read =
                assign_field(config->initial_speed, json.get_float("speed", config->initial_speed));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->acceleration,
                                     json.get_float("acceleration", config->acceleration));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->power, json.get_float("power", config->power)); !read)
            return std::unexpected(std::move(read.error()));
        auto damage_poly = json.find("damagePoly");
        if (!damage_poly)
            return std::unexpected(std::move(damage_poly.error()));
        if (*damage_poly) {
            if (auto read = assign_field(config->damage_poly, json_to_polyf((*damage_poly)->get()));
                !read)
                return std::unexpected(std::move(read.error()));
            config->damage_poly.scale(1.0f / tile_pixels);
        }
        if (auto read = assign_field(config->piercing, json.get_bool("piercing", config->piercing));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->falldown, json.get_bool("falldown", config->falldown));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->bounces, json.get_int("bounces", config->bounces));
            !read)
            return std::unexpected(std::move(read.error()));

        if (auto read =
                assign_field(config->action_on_collide, json.get_array("actionOnCollide", {}));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->action_on_reap, json.get_array("actionOnReap", {}));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->action_on_hit, json.get_array("actionOnHit", {}));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->action_on_timeout, json.get_array("actionOnTimeout", {}));
            !read)
            return std::unexpected(std::move(read.error()));
        auto periodic_actions = json.get_array("periodicActions", {});
        if (!periodic_actions)
            return std::unexpected(std::move(periodic_actions.error()));
        config->periodic_actions.reserve(periodic_actions->size());
        for (auto& action : *periodic_actions) {
            auto time = action.get_float("time");
            if (!time)
                return std::unexpected(std::move(time.error()));
            auto repeat = action.get_bool("repeat", true);
            if (!repeat)
                return std::unexpected(std::move(repeat.error()));
            config->periodic_actions.emplace_back(*time, *repeat, std::move(action));
        }

        auto image = json.get_string("image");
        if (!image)
            return std::unexpected(std::move(image.error()));
        config->image = AssetPath::relative_to(path, *image);
        if (auto read =
                assign_field(config->frame_number, read_frame_count(json, "frameNumber", 1));
            !read)
            return std::unexpected(std::move(read.error()));
        auto raw_cycle = json.get_double("animationCycle", config->animation_cycle);
        if (!raw_cycle)
            return std::unexpected(std::move(raw_cycle.error()));
        if (auto read = assign_field(config->animation_loops,
                                     json.get_bool("animationLoops", config->animation_loops));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->windup_frames, read_frame_count(json, "windupFrames", 0));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->intangible_windup,
                                     json.get_bool("intangibleWindup", config->intangible_windup));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->winddown_frames, read_frame_count(json, "winddownFrames", 0));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->intangible_winddown,
                             json.get_bool("intangibleWinddown", config->intangible_winddown));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->flippable, json.get_bool("flippable", config->flippable));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->orientation_locked,
                             json.get_bool("orientationLocked", config->orientation_locked));
            !read)
            return std::unexpected(std::move(read.error()));
        auto timing = config->animation_timing(*raw_cycle);
        if (!timing)
            return std::unexpected(std::move(timing.error()));
        config->animation_cycle = timing->cycle;

        if (auto read =
                assign_field(config->fullbright, json.get_bool("fullbright", config->fullbright));
            !read)
            return std::unexpected(std::move(read.error()));
        auto render_layer = json.get_string("renderLayer", "Projectile");
        if (!render_layer)
            return std::unexpected(std::move(render_layer.error()));
        if (auto read = assign_field(config->render_layer, parse_render_layer(*render_layer));
            !read)
            return std::unexpected(std::move(read.error()));

        auto light_color = json.get("lightColor", JsonArray{0, 0, 0});
        if (!light_color)
            return std::unexpected(std::move(light_color.error()));
        if (auto read = assign_field(config->light_color, json_to_color(*light_color)); !read)
            return std::unexpected(std::move(read.error()));
        auto light_position = json.get("lightPosition", JsonArray{0, 0});
        if (!light_position)
            return std::unexpected(std::move(light_position.error()));
        if (auto read = assign_field(config->light_position, json_to_vec2f(*light_position)); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->light_type, parse_light_type(json)); !read)
            return std::unexpected(std::move(read.error()));

        if (auto read =
                assign_field(config->persistent_audio, json.get_string("persistentAudio", ""));
            !read)
            return std::unexpected(std::move(read.error()));
        float default_ttl =
            config->animation_loops ? config->time_to_live : config->animation_cycle;
        if (auto read =
                assign_field(config->time_to_live, json.get_float("timeToLive", default_ttl));
            !read)
            return std::unexpected(std::move(read.error()));

        if (auto read =
                assign_field(config->damage_kind_image, json.get_string("damageKindImage", ""));
            !read)
            return std::unexpected(std::move(read.error()));
        if (!config->damage_kind_image.empty())
            config->damage_kind_image =
                AssetPath::relative_to(config->directory, config->damage_kind_image);
        if (auto read = assign_field(config->damage_kind, json.get_string("damageKind", "")); !read)
            return std::unexpected(std::move(read.error()));
        auto damage_type = json.get_string("damageType", "damage");
        if (!damage_type)
            return std::unexpected(std::move(damage_type.error()));
        config->damage_type =
            enum_value<DamageTypeNames>(*damage_type).transform_error([&](StarException error) {
                return assets.with_asset_context(std::move(error), path,
                                                 "Reading projectile damage type");
            });
        if (auto read = assign_field(config->damage_team, json.get("damageTeam", Json())); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->damage_repeat_group, json.opt_string("damageRepeatGroup"));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->damage_repeat_timeout, json.opt_float("damageRepeatTimeout"));
            !read)
            return std::unexpected(std::move(read.error()));

        auto status_effects = json.opt("statusEffects");
        if (!status_effects)
            return std::unexpected(std::move(status_effects.error()));
        if (*status_effects) {
            auto effects = (*status_effects)->iterate_array();
            if (!effects)
                return std::unexpected(std::move(effects.error()));
            config->status_effects.reserve(effects->container->size());
            for (auto const& effect : *effects) {
                auto parsed = json_to_ephemeral_status_effect(effect);
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                config->status_effects.push_back(std::move(*parsed));
            }
        }

        auto emitters = json.get_array("emitters", {});
        if (!emitters)
            return std::unexpected(std::move(emitters.error()));
        if (auto read = assign_field(config->emitters, json_to_string_set(std::move(*emitters)));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->hydrophobic,
                                     json.get_bool("hydrophobic", config->hydrophobic));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->ray_check_to_source,
                             json.get_bool("rayCheckToSource", config->ray_check_to_source));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->knockback, json.get_float("knockback", config->knockback));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->knockback_directional,
                             json.get_bool("knockbackDirectional", config->knockback_directional));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->only_hit_terrain,
                                     json.get_bool("onlyHitTerrain", config->only_hit_terrain));
            !read)
            return std::unexpected(std::move(read.error()));

        auto entity_mode = json.get_string("clientEntityMode", "ClientMasterAllowed");
        if (!entity_mode)
            return std::unexpected(std::move(entity_mode.error()));
        if (!ClientEntityModeNames)
            return std::unexpected(ClientEntityModeNames.error());
        auto parsed_mode = ClientEntityModeNames->get_left(*entity_mode);
        if (!parsed_mode)
            return std::unexpected(std::move(parsed_mode.error()));
        config->client_entity_mode = parsed_mode->get();
        if (auto read =
                assign_field(config->master_only, json.get_bool("masterOnly", config->master_only));
            !read)
            return std::unexpected(std::move(read.error()));

        auto scripts = json.get("scripts", JsonArray());
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        if (auto read = assign_field(config->scripts, json_to_string_list(*scripts)); !read)
            return std::unexpected(std::move(read.error()));
        for (auto& script : config->scripts)
            script = AssetPath::relative_to(path, script);

        config->physics_templates = read_physics(json).transform_error([&](StarException error) {
            return assets.with_asset_context(std::move(error), path,
                                             "Loading projectile force and collision templates");
        });

        auto persistent_effects = json.opt("persistentStatusEffects");
        if (!persistent_effects)
            return std::unexpected(std::move(persistent_effects.error()));
        if (*persistent_effects) {
            auto effects = (*persistent_effects)->iterate_array();
            if (!effects)
                return std::unexpected(std::move(effects.error()));
            config->persistent_status_effects.reserve(effects->container->size());
            for (auto const& effect : *effects) {
                auto parsed = json_to_persistent_status_effect(effect);
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                config->persistent_status_effects.push_back(std::move(*parsed));
            }
        }
        auto status_area = json.get("statusEffectArea", JsonArray());
        if (!status_area)
            return std::unexpected(std::move(status_area.error()));
        if (auto read = assign_field(config->status_effect_area, json_to_polyf(*status_area));
            !read)
            return std::unexpected(std::move(read.error()));

        config->config = std::move(*document);
        return std::shared_ptr<const ProjectileConfig>(std::move(config));
    }();
    if (!loaded)
        return std::unexpected(
            assets.with_asset_context(std::move(loaded.error()), path, "Loading projectile"));
    return loaded;
}

}  // namespace Star
