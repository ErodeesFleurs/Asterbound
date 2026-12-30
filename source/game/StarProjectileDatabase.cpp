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
import star.color;
import star.json_schema;
import star.rect;
import star.vector;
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

constexpr auto MAX_PROJECTILE_FRAMES = std::uint64_t{std::numeric_limits<int>::max()} + 1;

constexpr auto frame_count(std::string_view key, unsigned ProjectileConfig::* target,
                           unsigned minimum) {
    auto decode = [key, minimum](Json const& value) -> std::expected<unsigned, StarException> {
        auto count = value.as<double>();
        if (!count)
            return std::unexpected(std::move(count.error()));
        if (!is_finite(*count) || *count < minimum || *count > MAX_PROJECTILE_FRAMES ||
            std::trunc(*count) != *count)
            return std::unexpected(
                ProjectileDatabaseException::format("{} must be an integer between {} and {}", key,
                                                    minimum, MAX_PROJECTILE_FRAMES));
        return static_cast<unsigned>(*count);
    };
    return json_fields::read_defaulted(key, target, minimum, decode);
}

auto periodic_actions(Json const& actions) {
    using namespace json_fields;
    using Action = std::tuple<float, bool, Json>;
    auto decode = [](Json const& action) -> std::expected<Action, StarException> {
        struct Timing {
            float time;
            bool repeat;
        } timing;
        static constexpr auto SPEC =
            json_read_schema(read_required("time", &Timing::time),
                             read_defaulted("repeat", &Timing::repeat, true));
        if (auto read = SPEC.read_into(action, timing); !read)
            return std::unexpected(std::move(read.error()));
        return Action{timing.time, timing.repeat, action};
    };
    return json_to_list<Action>(actions, decode);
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
        auto enabled = definition.get<bool>("enabled", true);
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

        using namespace json_fields;
        using C = ProjectileConfig;
        static constexpr auto IDENTITY =
            json_read_schema(read_required("projectileName", &C::typeName),
                             read_defaulted("description", &C::description, {}),
                             read_defaulted("boundBox", &C::boundBox,
                                            [](C const& c) { return c.boundBox; }));
        if (auto read = IDENTITY.read_into(json, *config); !read)
            return std::unexpected(std::move(read.error()));
        auto physicsType = json.get<String>("physics", "default");
        if (!physicsType)
            return std::unexpected(std::move(physicsType.error()));
        config->origin = assets.origin(path);
        config->directory = AssetPath::directory(path);
        auto movementSettings = json.opt("movementSettings");
        if (!movementSettings)
            return std::unexpected(std::move(movementSettings.error()));
        if (*movementSettings) {
            if (auto object = (*movementSettings)->object_ref(); !object)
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
            config->movementSettings.get<float>("gravityMultiplier", 1.0f)
                .transform_error([&](StarException error) {
                    return movementError(std::move(error), "Reading projectile gravity");
                });

        constexpr auto DAMAGE_POLY = [](Json const& value) {
            auto poly = value.as<PolyF>();
            if (poly)
                poly->scale(1.0f / TILE_PIXELS);
            return poly;
        };
        static constexpr auto BEHAVIOR =
            json_read_schema(read_defaulted("speed", &C::initialSpeed,
                                            [](C const& c) { return c.initialSpeed; }),
                             read_defaulted("acceleration", &C::acceleration, 0.0f),
                             read_defaulted("power", &C::power, 1.0f),
                             read_if_present("damagePoly", &C::damagePoly, DAMAGE_POLY),
                             read_defaulted("piercing", &C::piercing, false),
                             read_defaulted("falldown", &C::falldown, false),
                             read_defaulted("bounces", &C::bounces, 0, json_decode<std::int64_t>),
                             read_defaulted("actionOnCollide", &C::actionOnCollide, {}),
                             read_defaulted("actionOnReap", &C::actionOnReap, {}),
                             read_defaulted("actionOnHit", &C::actionOnHit, {}),
                             read_defaulted("actionOnTimeout", &C::actionOnTimeout, {}),
                             read_defaulted("periodicActions", &C::periodicActions, {},
                                            periodic_actions),
                             read_required("image", &C::image),
                             frame_count("frameNumber", &C::frameNumber, 1));
        if (auto read = BEHAVIOR.read_into(json, *config); !read)
            return std::unexpected(std::move(read.error()));
        config->image = AssetPath::relative_to(path, config->image);

        // Validate the original double only after all frame counts have been read.
        auto rawCycle = json.get<double>("animationCycle", config->animationCycle);
        if (!rawCycle)
            return std::unexpected(std::move(rawCycle.error()));
        static constexpr auto ANIMATION =
            json_read_schema(read_defaulted("animationLoops", &C::animationLoops, true),
                             frame_count("windupFrames", &C::windupFrames, 0),
                             read_defaulted("intangibleWindup", &C::intangibleWindup, false),
                             frame_count("winddownFrames", &C::winddownFrames, 0),
                             read_defaulted("intangibleWinddown", &C::intangibleWinddown, false),
                             read_defaulted("flippable", &C::flippable, false),
                             read_defaulted("orientationLocked", &C::orientationLocked, false));
        if (auto read = ANIMATION.read_into(json, *config); !read)
            return std::unexpected(std::move(read.error()));
        auto timing = config->animation_timing(*rawCycle);
        if (!timing)
            return std::unexpected(std::move(timing.error()));
        config->animationCycle = timing->cycle;

        constexpr auto RENDER_LAYER = [](Json const& value) {
            return value.as<String>().and_then(
                [](String const& name) { return parse_render_layer(name); });
        };
        // Only absence selects these defaults; explicit null must still decode.
        config->lightColor = Color::rgb(0, 0, 0);
        static constexpr auto LIGHTING =
            json_read_schema(read_defaulted("fullbright", &C::fullbright, false),
                             read_defaulted("renderLayer", &C::renderLayer, RENDER_LAYER_PROJECTILE,
                                            RENDER_LAYER),
                             read_if_present("lightColor", &C::lightColor),
                             read_if_present("lightPosition", &C::lightPosition));
        if (auto read = LIGHTING.read_into(json, *config); !read)
            return std::unexpected(std::move(read.error()));
        auto lightType = parse_light_type(json);
        if (!lightType)
            return std::unexpected(std::move(lightType.error()));
        config->lightType = *lightType;

        static constexpr auto LIFETIME =
            json_read_schema(read_defaulted("persistentAudio", &C::persistentAudio, {}),
                             read_defaulted("timeToLive", &C::timeToLive,
                                            [](C const& c) {
                                                return c.animationLoops ? c.timeToLive
                                                                        : c.animationCycle;
                                            }),
                             read_defaulted("damageKindImage", &C::damageKindImage, {}),
                             read_defaulted("damageKind", &C::damageKind, {}));
        if (auto read = LIFETIME.read_into(json, *config); !read)
            return std::unexpected(std::move(read.error()));
        if (!config->damageKindImage.empty())
            config->damageKindImage =
                AssetPath::relative_to(config->directory, config->damageKindImage);
        auto damageType = json.get<String>("damageType", "damage");
        if (!damageType)
            return std::unexpected(std::move(damageType.error()));
        config->damageType =
            enum_value<DAMAGE_TYPE_NAMES>(*damageType).transform_error([&](StarException error) {
                return assets.with_asset_context(std::move(error), path,
                                                 "Reading projectile damage type");
            });
        constexpr auto STATUS_EFFECTS = [](Json const& value) {
            return json_to_list<EphemeralStatusEffect>(value, json_to_ephemeral_status_effect);
        };
        static constexpr auto COMBAT =
            json_read_schema(read_if_present("damageTeam", &C::damageTeam),
                             read_optional("damageRepeatGroup", &C::damageRepeatGroup),
                             read_optional("damageRepeatTimeout", &C::damageRepeatTimeout),
                             read_defaulted("statusEffects", &C::statusEffects, {}, STATUS_EFFECTS),
                             read_defaulted("emitters", &C::emitters, {}),
                             read_defaulted("hydrophobic", &C::hydrophobic, false),
                             read_defaulted("rayCheckToSource", &C::rayCheckToSource, false),
                             read_defaulted("knockback", &C::knockback, 0.0f),
                             read_defaulted("knockbackDirectional", &C::knockbackDirectional,
                                            false),
                             read_defaulted("onlyHitTerrain", &C::onlyHitTerrain, false),
                             read_defaulted("clientEntityMode", &C::clientEntityMode,
                                            ClientEntityMode::ClientMasterAllowed,
                                            enum_codec<CLIENT_ENTITY_MODE_NAMES>().decode),
                             read_defaulted("masterOnly", &C::masterOnly, false),
                             read_if_present("scripts", &C::scripts));
        if (auto read = COMBAT.read_into(json, *config); !read)
            return std::unexpected(std::move(read.error()));
        for (auto& script : config->scripts)
            script = AssetPath::relative_to(path, script);

        config->physicsTemplates = read_physics(json).transform_error([&](StarException error) {
            return assets.with_asset_context(std::move(error), path,
                                             "Loading projectile force and collision templates");
        });

        constexpr auto PERSISTENT_EFFECTS = [](Json const& value) {
            return json_to_list<PersistentStatusEffect>(value, json_to_persistent_status_effect);
        };
        static constexpr auto EFFECTS =
            json_read_schema(read_defaulted("persistentStatusEffects", &C::persistentStatusEffects,
                                            {}, PERSISTENT_EFFECTS),
                             read_if_present("statusEffectArea", &C::statusEffectArea));
        if (auto read = EFFECTS.read_into(json, *config); !read)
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
