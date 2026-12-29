import std;
import star.assets;
import star.cellular_liquid;
import star.color;
import star.either;
import star.format;
import star.item_descriptor;
import star.json;
import star.json_codec;
import star.json_extra;
import star.json_schema;
import star.liquid_types;
import star.liquids_database;
import star.material_database;
import star.math_common;
import star.string;
import star.vector;

namespace Star {

namespace {

template <std::unsigned_integral Number>
std::expected<Number, StarException>
checked_unsigned(std::expected<std::uint64_t, StarException> value, std::string_view field) {
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!std::in_range<Number>(*value))
        return std::unexpected(LiquidException::format("{} value {} is out of range [0, {}]", field,
                                                       *value, std::numeric_limits<Number>::max()));
    return static_cast<Number>(*value);
}

std::expected<void, StarException> load_interactions(Json const& config,
                                                     MaterialDatabase const& materialDatabase,
                                                     LiquidSettings& settings) {
    auto interactionsNode = config.find("interactions");
    if (!interactionsNode)
        return std::unexpected(std::move(interactionsNode.error()));
    if (!*interactionsNode || (*interactionsNode)->get().is_null())
        return {};
    auto interactions = (*interactionsNode)->get().iterate_array();
    if (!interactions)
        return std::unexpected(std::move(interactions.error()));

    // Targets and results may refer to liquids registered later. Each target's last result wins.
    for (auto const& interaction : *interactions) {
        auto otherId =
            checked_unsigned<LiquidId>(interaction.get<std::uint64_t>("liquid"), "liquid");
        if (!otherId)
            return std::unexpected(std::move(otherId.error()));
        auto materialResult = interaction.opt<String>("materialResult");
        if (!materialResult)
            return std::unexpected(std::move(materialResult.error()));
        if (*materialResult) {
            auto material = materialDatabase.material_id(**materialResult);
            if (!material)
                return std::unexpected(std::move(material.error()));
            settings.interactions.insert_or_assign(*otherId, make_left(*material));
        } else {
            auto liquidResult = interaction.opt<std::uint64_t>("liquidResult");
            if (!liquidResult)
                return std::unexpected(std::move(liquidResult.error()));
            if (!*liquidResult)
                return std::unexpected(
                    LiquidException::format("Neither materialResult nor liquidResult specified in "
                                            "liquid interaction of liquid {}",
                                            settings.id));
            auto resultId = checked_unsigned<LiquidId>(**liquidResult, "liquidResult");
            if (!resultId)
                return std::unexpected(std::move(resultId.error()));
            settings.interactions.insert_or_assign(*otherId, make_right(*resultId));
        }
    }
    return {};
}

}  // namespace

std::expected<float, StarException> load_liquid_bucket_size(Assets const& assets) {
    String const path = "/items/defaultParameters.config:liquidItems.bucketSize";
    auto config = assets.json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto size = config->as<double>();
    if (!size)
        return std::unexpected(
            assets.with_asset_context(std::move(size.error()), path, "Loading liquid bucket size"));
    if (is_finite(*size) && *size > 0.0 && *size <= std::numeric_limits<float>::max()) {
        auto bucketSize = static_cast<float>(*size);
        if (bucketSize > 0.0f)
            return bucketSize;
    }
    return std::unexpected(
        assets.with_asset_context(LiquidException(
                                      "liquidItems.bucketSize must be a finite, positive float"),
                                  path, "Loading liquid bucket size"));
}

std::expected<std::shared_ptr<LiquidsDatabase>, StarException>
LiquidsDatabase::create(Assets const& assets, MaterialDatabase const& materialDatabase) {
    struct MakeShared final : LiquidsDatabase {};
    auto result = std::make_shared<MakeShared>();
    auto loadEngineParameters = [&]() -> std::expected<void, StarException> {
        auto config = assets.json("/liquids.config");
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto engine = config->get("liquidEngineParameters");
        if (!engine)
            return std::unexpected(std::move(engine.error()));
        using namespace json_fields;
        using Params = LiquidCellEngineParameters;
        constexpr auto fields =
            json_read_schema(read_required("lateralMoveFactor", &Params::lateralMoveFactor),
                             read_required("spreadOverfillUpFactor",
                                           &Params::spreadOverfillUpFactor),
                             read_required("spreadOverfillLateralFactor",
                                           &Params::spreadOverfillLateralFactor),
                             read_required("spreadOverfillDownFactor",
                                           &Params::spreadOverfillDownFactor),
                             read_required("pressureEqualizeFactor",
                                           &Params::pressureEqualizeFactor),
                             read_required("pressureMoveFactor", &Params::pressureMoveFactor),
                             read_required("maximumPressureLevelImbalance",
                                           &Params::maximumPressureLevelImbalance),
                             read_required("minimumLivenPressureChange",
                                           &Params::minimumLivenPressureChange),
                             read_required("minimumLivenLevelChange",
                                           &Params::minimumLivenLevelChange),
                             read_required("minimumLiquidLevel", &Params::minimumLiquidLevel),
                             read_required("interactTransformationLevel",
                                           &Params::interactTransformationLevel));
        if (auto read = fields.read_into(*engine, result->liquidEngineParameters_); !read)
            return read;
        auto backgroundDrain = config->get<float>("backgroundDrain");
        if (!backgroundDrain)
            return std::unexpected(std::move(backgroundDrain.error()));
        result->backgroundDrain_ = *backgroundDrain;
        return {};
    };
    auto engineParameters = loadEngineParameters();
    if (!engineParameters)
        return std::unexpected(assets.with_asset_context(std::move(engineParameters.error()),
                                                         "/liquids.config",
                                                         "Loading liquid engine parameters"));
    result->liquidNames_.try_emplace("empty", EMPTY_LIQUID_ID);
    auto liquids = assets.scan_extension("liquid");
    if (!liquids)
        return std::unexpected(std::move(liquids.error()));
    if (auto queued = assets.queue_jsons(liquids->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    result->settings_.reserve(std::min(liquids->get().size(), result->settingSlots_.size() - 1));

    for (auto const& path : liquids->get()) {
        auto const& file = path.string();
        auto readFile = [&]() -> std::expected<void, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            using namespace json_fields;
            constexpr auto definition =
                json_read_schema(read_required("liquidId", &LiquidSettings::id,
                                               [](Json const& value) {
                                                   return checked_unsigned<
                                                       LiquidId>(value.as<std::uint64_t>(),
                                                                 "liquidId");
                                               }),
                                 read_required("name", &LiquidSettings::name),
                                 read_defaulted("description", &LiquidSettings::description, {}),
                                 read_required("tickDelta", &LiquidSettings::tickDelta,
                                               [](Json const& value) {
                                                   return checked_unsigned<
                                                       unsigned>(value.as<std::uint64_t>(),
                                                                 "tickDelta");
                                               }),
                                 read_required("color", &LiquidSettings::liquidColor),
                                 read_defaulted("radiantLight", &LiquidSettings::radiantLightLevel,
                                                {}, [](Json const& value) {
                                                    return json_decode<Vec3B>(value).transform(
                                                        [](Vec3B light) {
                                                            return Color::rgb(light).to_rgb_f();
                                                        });
                                                }));
            auto& entry = result->settings_.emplace_back();
            if (auto read = definition.read_into(*config, entry); !read)
                return read;
            auto itemDrop = config->get("itemDrop", {}).and_then([](Json const& spec) {
                return ItemDescriptor::create(spec);
            });
            if (!itemDrop)
                return std::unexpected(std::move(itemDrop.error()));
            entry.itemDrop = std::move(*itemDrop);
            auto statusEffects = config->get<JsonArray>("statusEffects", {});
            if (!statusEffects)
                return std::unexpected(std::move(statusEffects.error()));
            entry.statusEffects = std::move(*statusEffects);
            if (auto interactions = load_interactions(*config, materialDatabase, entry);
                !interactions)
                return interactions;

            if (entry.id == EMPTY_LIQUID_ID)
                return std::unexpected(
                    LiquidException::format("Reserved liquidId {} in '{}': the built-in 'empty' "
                                            "liquid already uses it",
                                            entry.id, file));
            if (auto previous = result->liquid_settings(entry.id)) {
                auto const& originalPath = previous->get().path;
                return std::unexpected(
                    assets.with_original_declaration(LiquidException::
                                                         format("Duplicate liquidId {} in '{}', "
                                                                "first declared in '{}'",
                                                                entry.id, file, originalPath),
                                                     originalPath, "Loading liquid"));
            }
            auto [nameEntry, inserted] = result->liquidNames_.try_emplace(entry.name, entry.id);
            if (!inserted) {
                if (nameEntry->second == EMPTY_LIQUID_ID)
                    return std::unexpected(
                        LiquidException::format("Reserved liquid name '{}' in '{}': the built-in "
                                                "'empty' liquid already uses it",
                                                entry.name, file));
                auto const& originalPath = result->liquid_settings(nameEntry->second)->get().path;
                return std::unexpected(
                    assets.with_original_declaration(LiquidException::
                                                         format("Duplicate liquid name '{}' in "
                                                                "'{}', first declared in '{}'",
                                                                entry.name, file, originalPath),
                                                     originalPath, "Loading liquid"));
            }
            entry.path = file;
            entry.config = std::move(*config);
            result->settingSlots_[entry.id] = static_cast<LiquidId>(result->settings_.size());
            return {};
        };
        auto loaded = readFile();
        if (!loaded)
            return std::unexpected(
                assets
                    .with_asset_context(LiquidException(Star::format("Error loading liquid file {}",
                                                                     file),
                                                        loaded.error()),
                                        file, "Loading liquid"));
    }

    std::ranges::sort(result->settings_, {}, [](LiquidSettings const& entry) { return entry.id; });
    LiquidId slot = 0;
    for (auto const& entry : result->settings_)
        result->settingSlots_[entry.id] = ++slot;
    return result;
}

LiquidCellEngineParameters LiquidsDatabase::liquid_engine_parameters() const {
    return liquidEngineParameters_;
}

StringList LiquidsDatabase::liquid_names() const {
    return liquidNames_.keys();
}

std::expected<LiquidId, StarException> LiquidsDatabase::liquid_id(String const& name) const {
    auto id = liquidNames_.get(name);
    if (!id)
        return std::unexpected(std::move(id.error()));
    return id->get();
}

std::expected<String, StarException> LiquidsDatabase::liquid_name(LiquidId liquidId) const {
    if (liquidId == EMPTY_LIQUID_ID)
        return "empty";
    if (auto settings = liquid_settings(liquidId))
        return settings->get().name;
    return std::unexpected(LiquidException::format("invalid liquid id {}", liquidId));
}

std::expected<String, StarException>
LiquidsDatabase::liquid_description(LiquidId liquidId, String const& species) const {
    if (liquidId == EMPTY_LIQUID_ID)
        return String();
    if (auto settings = liquid_settings(liquidId)) {
        auto const& entry = settings->get();
        auto description = entry.config.opt<String>(Star::format("{}Description", species));
        if (!description)
            return std::unexpected(std::move(description.error()));
        if (*description)
            return std::move(**description);
        return entry.description;
    }
    return std::unexpected(LiquidException::format("invalid liquid id {}", liquidId));
}

std::expected<String, StarException> LiquidsDatabase::liquid_description(LiquidId liquidId) const {
    if (liquidId == EMPTY_LIQUID_ID)
        return String();
    if (auto settings = liquid_settings(liquidId))
        return settings->get().description;
    return std::unexpected(LiquidException::format("invalid liquid id {}", liquidId));
}

std::optional<LiquidInteractionResult> LiquidsDatabase::interact(LiquidId target,
                                                                 LiquidId other) const {
    if (auto settings = liquid_settings(target))
        return settings->get().interactions.maybe(other);
    return {};
}

}  // namespace Star
