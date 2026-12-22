import std;
import star.animation_timing;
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
import star.json_diagnostic;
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
import star.resource_graph;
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

constexpr auto MAX_PROJECTILE_FRAMES = std::uint64_t{std::numeric_limits<int>::max()} + 1;

std::expected<unsigned, StarException> read_frame_count(Json const& config, String const& key,
                                                        unsigned minimum) {
    auto count = config.get_double(key, minimum);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!is_finite(*count) || *count < minimum || *count > MAX_PROJECTILE_FRAMES ||
        std::trunc(*count) != *count)
        return std::unexpected(
            ProjectileDatabaseException::format("{} must be an integer between {} and {}", key,
                                                minimum, MAX_PROJECTILE_FRAMES));
    return static_cast<unsigned>(*count);
}

std::expected<MovementParameters, StarException> parse_movement_parameters(Json const& settings) {
    auto hasCategories = settings.contains("physicsEffectCategories");
    if (!hasCategories)
        return std::unexpected(std::move(hasCategories.error()));
    auto parameters = MovementParameters::create(settings);
    // Explicit null is treated by the movement parser, not as an absent key.
    if (parameters && !*hasCategories)
        parameters->physicsEffectCategories = StringSet{"projectile"};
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
                                                       PhysicsMovingCollision::from_json);
    if (!collisions)
        return std::unexpected(std::move(collisions.error()));
    return ProjectilePhysicsTemplates{std::move(*forces), std::move(*collisions)};
}

}  // namespace

std::expected<ProjectileAnimationTiming, StarException>
ProjectileConfig::animation_timing(double rawCycle) const {
    if (frameNumber == 0 ||
        std::uint64_t{frameNumber} + windupFrames + winddownFrames > MAX_PROJECTILE_FRAMES)
        return std::unexpected(ProjectileDatabaseException(
            "Total projectile frame count must be representable by signed frame indices"));
    auto cycle = checked_animation_cycle(rawCycle);
    if (!cycle)
        return std::unexpected(
            ProjectileDatabaseException::format("Projectile '{}' animationCycle {} must be finite "
                                                "and representable as a float",
                                                typeName, rawCycle));
    // Static shots skip both timed phases, even when the sprite sheet has more frames.
    // Test the original value so positive durations that underflow still fail below.
    if (rawCycle <= 0.0)
        return ProjectileAnimationTiming{};
    float timePerFrame = *cycle / static_cast<float>(frameNumber);
    float windupDuration = timePerFrame * static_cast<float>(windupFrames);
    float winddownDuration = timePerFrame * static_cast<float>(winddownFrames);
    auto finite = classify_finite(timePerFrame, windupDuration, winddownDuration);
    if (!finite[0] || timePerFrame <= 0.0f || !finite[1] || !finite[2])
        return std::unexpected(
            ProjectileDatabaseException::
                format("Projectile '{}' animationCycle {} yields invalid durations for {} frames "
                       "({} windup, {} winddown)",
                       typeName, rawCycle, frameNumber, windupFrames, winddownFrames));
    return ProjectileAnimationTiming{*cycle, timePerFrame, windupDuration, winddownDuration};
}

std::expected<MovementParameters, StarException>
ProjectileConfig::merge_movement_parameters(Json const& overrides) const {
    return parse_movement_parameters(json_merge(movementSettings, overrides));
}

std::expected<std::shared_ptr<ProjectileDatabase>, StarException>
ProjectileDatabase::create(ResourceInputs<ProjectileDatabase> const& inputs, Root& root) {
    struct MakeShared final : ProjectileDatabase {
        explicit MakeShared(Root& root) : ProjectileDatabase(root) {}
    };
    auto database = std::make_shared<MakeShared>(root);
    auto const& assets = inputs.get<Assets>();
    auto files = assets.scan_extension("projectile");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    auto defaults = MovementParameters::sensible_defaults(assets);
    for (auto const& scannedFile : files->get()) {
        String const& file = scannedFile.string();
        auto config = read_config_(assets, file, defaults);
        if (!config) {
            if (auto logged =
                    root.logger().error_exception(Star::format("Could not read projectile '{}'",
                                                               file),
                                                  ExceptionDiagnostic(config.error()));
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        auto const& typeName = (*config)->typeName;
        if (!database->configs_.try_emplace(typeName, std::move(*config)).second) {
            auto error = assets.with_asset_context(ProjectileDatabaseException::
                                                       format("Duplicate projectile asset "
                                                              "typeName {}. configfile {}",
                                                              typeName, file),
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
    return configs_.keys();
}

bool ProjectileDatabase::is_projectile(String const& typeName) const {
    return configs_.contains(typeName);
}

std::expected<std::reference_wrapper<std::shared_ptr<const ProjectileConfig> const>, StarException>
ProjectileDatabase::find_config_(String const& type) const {
    if (auto config = configs_.find_ref(type))
        return *config;
    return std::unexpected(
        ProjectileDatabaseException::format("Unknown projectile with typeName {}.", type));
}

std::expected<Json, StarException> ProjectileDatabase::projectile_config(String const& type) const {
    auto config = find_config_(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get()->config;
}

std::expected<String, StarException>
ProjectileDatabase::damage_kind_image(String const& type) const {
    auto config = find_config_(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get()->damageKindImage;
}

std::expected<float, StarException>
ProjectileDatabase::gravity_multiplier(String const& type) const {
    auto config = find_config_(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get()->gravityMultiplier;
}

std::expected<std::shared_ptr<Projectile>, StarException>
ProjectileDatabase::create_projectile(String const& type, Json const& parameters) const {
    auto config = find_config_(type);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return Projectile::create(root_, config->get(), parameters);
}

std::expected<std::shared_ptr<Projectile>, StarException>
ProjectileDatabase::net_load_projectile(ByteArray const& netStore,
                                        NetCompatibilityRules rules) const {
    DataStreamReader ds(netStore.span());
    ds.set_stream_compatibility_version(rules);
    auto typeName = ds.read<String>();
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto config = find_config_(*typeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return Projectile::create(root_, config->get(), ds, rules);
}

std::expected<std::shared_ptr<const ProjectileConfig>, StarException>
ProjectileDatabase::read_config_(Assets const& assets, String const& path,
                                 std::expected<MovementParameters, StarException> const& defaults) {
    auto loaded = [&]() -> std::expected<std::shared_ptr<const ProjectileConfig>, StarException> {
        auto document = assets.json(path);
        if (!document)
            return std::unexpected(std::move(document.error()));
        Json const& json = *document;
        auto config = std::make_shared<ProjectileConfig>();

        if (auto read = assign_field(config->typeName, json.get_string("projectileName")); !read)
            return std::unexpected(std::move(read.error()));
        config->directory = AssetPath::directory(path);
        if (auto read = assign_field(config->description, json.get_string("description", ""));
            !read)
            return std::unexpected(std::move(read.error()));

        auto boundBox = json.opt("boundBox");
        if (!boundBox)
            return std::unexpected(std::move(boundBox.error()));
        if (*boundBox) {
            if (auto read = assign_field(config->boundBox, json_to_rectf(**boundBox)); !read)
                return std::unexpected(std::move(read.error()));
        }

        auto physicsType = json.get_string("physics", "default");
        if (!physicsType)
            return std::unexpected(std::move(physicsType.error()));
        auto movementSettings = json.opt("movementSettings");
        if (!movementSettings)
            return std::unexpected(std::move(movementSettings.error()));
        if (*movementSettings) {
            if (auto object = (*movementSettings)->object_ptr(); !object)
                return std::unexpected(
                    json_diagnostic::child<JsonObject>(std::move(object.error()), json,
                                                       String("movementSettings")));
        }
        auto physicsPath = Star::format("/projectiles/physics.config:{}", *physicsType);
        auto physics = assets.json(physicsPath);
        if (!physics)
            return std::unexpected(assets.with_asset_context(std::move(physics.error()),
                                                             physicsPath,
                                                             "Loading projectile physics"));
        // Even an absent asset movement patch was historically an empty object, not null.
        config->movementSettings = *movementSettings ? json_merge(*physics, **movementSettings)
                                   : physics->is_type(Json::Type::Object) ? std::move(*physics)
                                                                          : Json(JsonObject{});
        // A null patch inherits the physics template. Attribute a bad field to
        // the asset that actually supplied it, not always the projectile.
        auto movementError = [&](StarException error, std::string_view operation) {
            auto const& detail = error.diagnostic_summary()->json;
            if (*movementSettings && detail && detail->first &&
                std::holds_alternative<std::string>(detail->first->part)) {
                auto field = (*movementSettings)->find(std::get<std::string>(detail->first->part));
                if (field && *field && !(*field)->get().is_null())
                    return assets.with_asset_context(json_diagnostic::at(std::move(error),
                                                                         "movementSettings"),
                                                     path, operation);
            }
            return assets.with_asset_context(std::move(error), physicsPath, operation);
        };
        config->defaultMovement =
            parse_movement_parameters(config->movementSettings)
                .transform_error([&](StarException error) {
                    return movementError(std::move(error), "Loading projectile movement");
                });
        // Resolve once per immutable catalog entry, in the catalog's asset
        // generation. A malformed template still permits an instance override.
        if (config->defaultMovement) {
            if (defaults)
                config->defaultMovement = defaults->merge(*config->defaultMovement);
            else
                config->defaultMovement = std::unexpected(defaults.error());
        }
        config->gravityMultiplier =
            config->movementSettings.get_float("gravityMultiplier", 1.0f)
                .transform_error([&](StarException error) {
                    return movementError(json_diagnostic::at(std::move(error), "gravityMultiplier"),
                                         "Reading projectile gravity");
                });

        if (auto read =
                assign_field(config->initialSpeed, json.get_float("speed", config->initialSpeed));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->acceleration,
                                     json.get_float("acceleration", config->acceleration));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->power, json.get_float("power", config->power)); !read)
            return std::unexpected(std::move(read.error()));
        auto damagePoly = json.find("damagePoly");
        if (!damagePoly)
            return std::unexpected(std::move(damagePoly.error()));
        if (*damagePoly) {
            if (auto read = assign_field(config->damagePoly, json_to_polyf((*damagePoly)->get()));
                !read)
                return std::unexpected(std::move(read.error()));
            config->damagePoly.scale(1.0f / TILE_PIXELS);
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
                assign_field(config->actionOnCollide, json.get_array("actionOnCollide", {}));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->actionOnReap, json.get_array("actionOnReap", {}));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->actionOnHit, json.get_array("actionOnHit", {})); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->actionOnTimeout, json.get_array("actionOnTimeout", {}));
            !read)
            return std::unexpected(std::move(read.error()));
        auto periodicActions = json.get_array("periodicActions", {});
        if (!periodicActions)
            return std::unexpected(std::move(periodicActions.error()));
        config->periodicActions.reserve(periodicActions->size());
        for (auto& action : *periodicActions) {
            auto time = action.get_float("time");
            if (!time)
                return std::unexpected(std::move(time.error()));
            auto repeat = action.get_bool("repeat", true);
            if (!repeat)
                return std::unexpected(std::move(repeat.error()));
            config->periodicActions.emplace_back(*time, *repeat, std::move(action));
        }

        auto image = json.get_string("image");
        if (!image)
            return std::unexpected(std::move(image.error()));
        config->image = AssetPath::relative_to(path, *image);
        if (auto read = assign_field(config->frameNumber, read_frame_count(json, "frameNumber", 1));
            !read)
            return std::unexpected(std::move(read.error()));
        auto rawCycle = json.get_double("animationCycle", config->animationCycle);
        if (!rawCycle)
            return std::unexpected(std::move(rawCycle.error()));
        if (auto read = assign_field(config->animationLoops,
                                     json.get_bool("animationLoops", config->animationLoops));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->windupFrames, read_frame_count(json, "windupFrames", 0));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->intangibleWindup,
                                     json.get_bool("intangibleWindup", config->intangibleWindup));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->winddownFrames, read_frame_count(json, "winddownFrames", 0));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->intangibleWinddown,
                             json.get_bool("intangibleWinddown", config->intangibleWinddown));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->flippable, json.get_bool("flippable", config->flippable));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->orientationLocked,
                                     json.get_bool("orientationLocked", config->orientationLocked));
            !read)
            return std::unexpected(std::move(read.error()));
        auto timing = config->animation_timing(*rawCycle);
        if (!timing)
            return std::unexpected(std::move(timing.error()));
        config->animationCycle = timing->cycle;

        if (auto read =
                assign_field(config->fullbright, json.get_bool("fullbright", config->fullbright));
            !read)
            return std::unexpected(std::move(read.error()));
        auto renderLayer = json.get_string("renderLayer", "Projectile");
        if (!renderLayer)
            return std::unexpected(std::move(renderLayer.error()));
        if (auto read = assign_field(config->renderLayer, parse_render_layer(*renderLayer)); !read)
            return std::unexpected(std::move(read.error()));

        auto lightColor = json.get("lightColor", JsonArray{0, 0, 0});
        if (!lightColor)
            return std::unexpected(std::move(lightColor.error()));
        if (auto read = assign_field(config->lightColor, json_to_color(*lightColor)); !read)
            return std::unexpected(std::move(read.error()));
        auto lightPosition = json.get("lightPosition", JsonArray{0, 0});
        if (!lightPosition)
            return std::unexpected(std::move(lightPosition.error()));
        if (auto read = assign_field(config->lightPosition, json_to_vec2f(*lightPosition)); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->lightType, parse_light_type(json)); !read)
            return std::unexpected(std::move(read.error()));

        if (auto read =
                assign_field(config->persistentAudio, json.get_string("persistentAudio", ""));
            !read)
            return std::unexpected(std::move(read.error()));
        float defaultTtl = config->animationLoops ? config->timeToLive : config->animationCycle;
        if (auto read = assign_field(config->timeToLive, json.get_float("timeToLive", defaultTtl));
            !read)
            return std::unexpected(std::move(read.error()));

        if (auto read =
                assign_field(config->damageKindImage, json.get_string("damageKindImage", ""));
            !read)
            return std::unexpected(std::move(read.error()));
        if (!config->damageKindImage.empty())
            config->damageKindImage =
                AssetPath::relative_to(config->directory, config->damageKindImage);
        if (auto read = assign_field(config->damageKind, json.get_string("damageKind", "")); !read)
            return std::unexpected(std::move(read.error()));
        auto damageType = json.get_string("damageType", "damage");
        if (!damageType)
            return std::unexpected(std::move(damageType.error()));
        config->damageType =
            enum_value<DAMAGE_TYPE_NAMES>(*damageType).transform_error([&](StarException error) {
                return assets.with_asset_context(std::move(error), path,
                                                 "Reading projectile damage type");
            });
        if (auto read = assign_field(config->damageTeam, json.get("damageTeam", Json())); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->damageRepeatGroup, json.opt_string("damageRepeatGroup"));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->damageRepeatTimeout, json.opt_float("damageRepeatTimeout"));
            !read)
            return std::unexpected(std::move(read.error()));

        auto statusEffects = json.opt("statusEffects");
        if (!statusEffects)
            return std::unexpected(std::move(statusEffects.error()));
        if (*statusEffects) {
            auto effects = (*statusEffects)->iterate_array();
            if (!effects)
                return std::unexpected(std::move(effects.error()));
            config->statusEffects.reserve(effects->container->size());
            for (auto const& effect : *effects) {
                auto parsed = json_to_ephemeral_status_effect(effect);
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                config->statusEffects.push_back(std::move(*parsed));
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
        if (auto read = assign_field(config->rayCheckToSource,
                                     json.get_bool("rayCheckToSource", config->rayCheckToSource));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->knockback, json.get_float("knockback", config->knockback));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                assign_field(config->knockbackDirectional,
                             json.get_bool("knockbackDirectional", config->knockbackDirectional));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = assign_field(config->onlyHitTerrain,
                                     json.get_bool("onlyHitTerrain", config->onlyHitTerrain));
            !read)
            return std::unexpected(std::move(read.error()));

        auto entityMode = json.get_string("clientEntityMode", "ClientMasterAllowed");
        if (!entityMode)
            return std::unexpected(std::move(entityMode.error()));
        auto parsedMode = enum_value<CLIENT_ENTITY_MODE_NAMES>(*entityMode);
        if (!parsedMode)
            return std::unexpected(std::move(parsedMode.error()));
        config->clientEntityMode = *parsedMode;
        if (auto read =
                assign_field(config->masterOnly, json.get_bool("masterOnly", config->masterOnly));
            !read)
            return std::unexpected(std::move(read.error()));

        auto scripts = json.get("scripts", JsonArray());
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        if (auto read = assign_field(config->scripts, json_to_string_list(*scripts)); !read)
            return std::unexpected(json_diagnostic::at(std::move(read.error()), "scripts"));
        for (auto& script : config->scripts)
            script = AssetPath::relative_to(path, script);

        config->physicsTemplates = read_physics(json).transform_error([&](StarException error) {
            return assets.with_asset_context(std::move(error), path,
                                             "Loading projectile force and collision templates");
        });

        auto persistentEffects = json.opt("persistentStatusEffects");
        if (!persistentEffects)
            return std::unexpected(std::move(persistentEffects.error()));
        if (*persistentEffects) {
            auto effects = (*persistentEffects)->iterate_array();
            if (!effects)
                return std::unexpected(std::move(effects.error()));
            config->persistentStatusEffects.reserve(effects->container->size());
            for (auto const& effect : *effects) {
                auto parsed = json_to_persistent_status_effect(effect);
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                config->persistentStatusEffects.push_back(std::move(*parsed));
            }
        }
        auto statusArea = json.get("statusEffectArea", JsonArray());
        if (!statusArea)
            return std::unexpected(std::move(statusArea.error()));
        if (auto read = assign_field(config->statusEffectArea, json_to_polyf(*statusArea)); !read)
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
