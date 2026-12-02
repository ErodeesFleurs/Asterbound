import std;
import star.assets;
import star.bi_map;
import star.format;
import star.json;
import star.math_common;
import star.radio_message_database;
import star.root;
import star.string;

namespace Star {

namespace {

auto const RADIO_MESSAGE_TYPE_NAMES = EnumMap<RadioMessageType>::create({
    {RadioMessageType::Generic, "generic"},
    {RadioMessageType::Mission, "mission"},
    {RadioMessageType::Quest, "quest"},
    {RadioMessageType::Tutorial, "tutorial"},
});

String const SPECIES_AI_KEY = "speciesAiMessage";
String const SPECIES_KEY = "speciesMessage";

Json without_species_variants(Json const& config) {
    if (!config.is_type(Json::Type::Object))
        return config;
    auto members = config.object_ptr();
    if (!(**members).contains(SPECIES_AI_KEY) && !(**members).contains(SPECIES_KEY))
        return config;
    JsonObject stripped = **members;
    stripped.erase(SPECIES_AI_KEY);
    stripped.erase(SPECIES_KEY);
    return stripped;
}

template <typename Definition>
requires std::same_as<std::remove_const_t<Definition>, RadioMessageDefinition>
auto& select_payload(Definition& definition, String const& shipSpecies,
                     String const& playerSpecies) {
    auto selected = std::ref(definition);
    for (;;) {
        auto variant = selected.get().speciesAiMessage.find_ref(shipSpecies);
        if (!variant)
            variant = selected.get().speciesMessage.find_ref(playerSpecies);
        if (!variant)
            return selected.get().payload;
        selected = *variant;
    }
}

std::expected<String, StarException> read_payload_string(Json const& config, String const& key,
                                                         bool materialize) {
    if (!materialize) {
        auto field = config.find(key);
        if (!field)
            return std::unexpected(std::move(field.error()));
        if (*field && (*field)->get().is_type(Json::Type::String))
            return String();
    }
    return config.get_string(key);
}

std::expected<std::int64_t, StarException> read_portrait_frames(Json const& config) {
    auto field = config.get("portraitFrames");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (field->is_type(Json::Type::Float)) {
        auto value = field->to_double();
        // Keep the Json::to_int diagnostic, but classify before the fast-math conversion.
        if (!is_finite(*value))
            return std::unexpected(
                JsonException::format("Cannot convert out-of-range float {} to int", *value));
    }
    return field->to_int();
}

std::expected<float, StarException> checked_timing(double value, std::string_view key) {
    if (is_finite(value) && value >= 0.0 && value <= std::numeric_limits<float>::max()) {
        float const narrowed = static_cast<float>(value);
        if (value == 0.0 || narrowed != 0.0f)
            return narrowed;
    }
    return std::unexpected(
        RadioMessageDatabaseException::
            format("{} must be a finite, nonnegative float in radio message config!", key));
}

}  // namespace

RadioMessageDatabase::RadioMessageDatabase(Json defaults)
    : defaults_(std::move(defaults)),
      inheritedDefaults_(without_species_variants(defaults_)) {}

std::expected<std::shared_ptr<RadioMessageDatabase>, StarException>
RadioMessageDatabase::create(Root& root) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (!RADIO_MESSAGE_TYPE_NAMES)
        return std::unexpected(RADIO_MESSAGE_TYPE_NAMES.error());
    auto defaults = (*assets)->json("/radiomessages.config:messageDefaults");
    if (!defaults)
        return std::unexpected((*assets)->with_asset_context(std::move(defaults.error()),
                                                             "/radiomessages.config",
                                                             "Loading radio message defaults"));
    auto result =
        std::shared_ptr<RadioMessageDatabase>(new RadioMessageDatabase(std::move(*defaults)));
    auto files = (*assets)->scan_extension("radiomessages");
    if (!files)
        return std::unexpected(std::move(files.error()));
    for (auto const& assetFile : files->get()) {
        auto const& file = assetFile.string();
        auto loaded = [&]() -> std::expected<void, StarException> {
            auto messages = (*assets)->json(file);
            if (!messages)
                return std::unexpected(std::move(messages.error()));
            auto entries = messages->iterate_object();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& pair : *entries) {
                if (result->radioMessages_.contains(pair.first))
                    return std::unexpected(RadioMessageDatabaseException(
                        Star::format("Duplicate radiomessage {} in file {}", pair.first, file)));
                RadioMessageDefinition message;
                auto parsed =
                    result->parse_radio_message_(pair.second, result->defaults_,
                                                 std::cref(pair.first), std::ref(message));
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                result->radioMessages_.try_emplace(pair.first, std::move(message));
            }
            return {};
        }();
        if (!loaded)
            return std::unexpected(
                RadioMessageDatabaseException(Star::format("Error loading radiomessages file {}",
                                                           file),
                                              (*assets)
                                                  ->with_asset_context(std::move(loaded.error()),
                                                                       file,
                                                                       "Loading radio messages")));
    }
    return result;
}

std::expected<std::reference_wrapper<RadioMessageDefinition const>, StarException>
RadioMessageDatabase::find_radio_message_(Json const& config) const {
    auto name = config.string_ptr();
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (auto definition = radioMessages_.find_ref(**name))
        return *definition;
    return std::unexpected(
        RadioMessageDatabaseException::format("Unknown radio message {}", **name));
}

std::expected<RadioMessage, StarException>
RadioMessageDatabase::resolve_radio_message(Json const& config, String const& shipSpecies,
                                            String const& playerSpecies) const {
    if (config.is_type(Json::Type::String)) {
        auto definition = find_radio_message_(config);
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        return select_payload(definition->get(), shipSpecies, playerSpecies);
    }
    RadioMessageDefinition definition;
    auto parsed = parse_radio_message_(config, defaults_, {}, std::ref(definition));
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    return std::move(select_payload(definition, shipSpecies, playerSpecies));
}

std::expected<void, StarException>
RadioMessageDatabase::validate_radio_message(Json const& config) const {
    return parse_radio_message_(config, defaults_, {}, {});
}

std::expected<void, StarException> RadioMessageDatabase::parse_radio_message_(
    Json const& config, Json const& defaults,
    std::optional<std::reference_wrapper<String const>> messageId,
    std::optional<std::reference_wrapper<RadioMessageDefinition>> output) const {
    if (config.is_type(Json::Type::String)) {
        auto definition = find_radio_message_(config);
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        if (output)
            output->get() = definition->get();
        return {};
    }
    if (!config.is_type(Json::Type::Object))
        return std::unexpected(RadioMessageDatabaseException(
            "Invalid radio message specification; expected message name or configuration."));
    auto mergedConfig = json_merge(defaults, config);
    auto configuredId = mergedConfig.get_string("messageId", "");
    if (!configuredId)
        return std::unexpected(std::move(configuredId.error()));
    if ((messageId ? messageId->get() : *configuredId).empty())
        return std::unexpected(
            RadioMessageDatabaseException("Custom radio messages must specify a messageId!"));
    auto typeName = mergedConfig.get_string("type");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto type = RADIO_MESSAGE_TYPE_NAMES->find_left_ref(*typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (!*type)
        return std::unexpected(RadioMessageDatabaseException(
            Star::format("Unknown radio message type '{}'", *typeName)));
    auto messageType = (*type)->get();
    // Mission messages may repeat when the mission is replayed.
    auto unique = messageType == RadioMessageType::Mission ? config.get_bool("unique", false)
                                                           : mergedConfig.get_bool("unique");
    if (!unique)
        return std::unexpected(std::move(unique.error()));
    auto important = mergedConfig.get_bool("important");
    if (!important)
        return std::unexpected(std::move(important.error()));
    auto text = read_payload_string(mergedConfig, "text", output.has_value());
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto senderName = read_payload_string(mergedConfig, "senderName", output.has_value());
    if (!senderName)
        return std::unexpected(std::move(senderName.error()));
    auto portraitImage = read_payload_string(mergedConfig, "portraitImage", output.has_value());
    if (!portraitImage)
        return std::unexpected(std::move(portraitImage.error()));
    auto portraitFrames = read_portrait_frames(mergedConfig);
    if (!portraitFrames)
        return std::unexpected(std::move(portraitFrames.error()));
    auto portraitSpeed = mergedConfig.get_double("portraitSpeed");
    if (!portraitSpeed)
        return std::unexpected(std::move(portraitSpeed.error()));
    auto textSpeed = mergedConfig.get_double("textSpeed");
    if (!textSpeed)
        return std::unexpected(std::move(textSpeed.error()));
    auto persistTime = mergedConfig.get_double("persistTime");
    if (!persistTime)
        return std::unexpected(std::move(persistTime.error()));
    auto chatterSound = read_payload_string(mergedConfig, "chatterSound", output.has_value());
    if (!chatterSound)
        return std::unexpected(std::move(chatterSound.error()));

    // Only branches need an inheritable config. Strip both tables once, and do
    // not reintroduce the root defaults' tables when parsing a descendant.
    std::optional<Json> inherited;
    for (auto const& key : {std::cref(SPECIES_AI_KEY), std::cref(SPECIES_KEY)}) {
        auto table = mergedConfig.find(key.get());
        if (!table)
            return std::unexpected(std::move(table.error()));
        if (!*table)
            continue;
        auto variants = (*table)->get().iterate_object();
        if (!variants)
            return std::unexpected(std::move(variants.error()));
        if (variants->container->empty())
            continue;
        std::optional<std::reference_wrapper<StringMap<RadioMessageDefinition>>> overrides;
        if (output) {
            auto& definition = output->get();
            overrides = std::ref(key.get() == SPECIES_AI_KEY ? definition.speciesAiMessage
                                                             : definition.speciesMessage);
            overrides->get().reserve(variants->container->size());
        }
        for (auto const& [species, variant] : *variants) {
            if (!inherited)
                inherited.emplace(without_species_variants(config));
            auto nestedConfig = json_merge(*inherited, variant);
            if (overrides) {
                RadioMessageDefinition nested;
                auto parsed = parse_radio_message_(nestedConfig, inheritedDefaults_, messageId,
                                                   std::ref(nested));
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                overrides->get().try_emplace(species, std::move(nested));
            } else {
                auto parsed = parse_radio_message_(nestedConfig, inheritedDefaults_, messageId, {});
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
            }
        }
    }
    if (*portraitFrames <= 0 || !std::in_range<int>(*portraitFrames))
        return std::unexpected(
            RadioMessageDatabaseException::
                format("Invalid portraitFrames {} in radio message config!", *portraitFrames));
    auto checkedPortraitSpeed = checked_timing(*portraitSpeed, "portraitSpeed");
    if (!checkedPortraitSpeed)
        return std::unexpected(std::move(checkedPortraitSpeed.error()));
    auto checkedTextSpeed = checked_timing(*textSpeed, "textSpeed");
    if (!checkedTextSpeed)
        return std::unexpected(std::move(checkedTextSpeed.error()));
    auto checkedPersistTime = checked_timing(*persistTime, "persistTime");
    if (!checkedPersistTime)
        return std::unexpected(std::move(checkedPersistTime.error()));
    if (*checkedTextSpeed != 0.0f && *checkedPortraitSpeed == 0.0f)
        return std::unexpected(RadioMessageDatabaseException(
            "portraitSpeed must be positive while radio message text scrolls!"));

    if (output) {
        output->get().payload = RadioMessage{
            .messageId = messageId ? messageId->get() : std::move(*configuredId),
            .type = messageType,
            .unique = *unique,
            .important = *important,
            .text = std::move(*text),
            .senderName = std::move(*senderName),
            .portraitImage = std::move(*portraitImage),
            .portraitFrames = static_cast<int>(*portraitFrames),
            .portraitSpeed = *checkedPortraitSpeed,
            .textSpeed = *checkedTextSpeed,
            .persistTime = *checkedPersistTime,
            .chatterSound = std::move(*chatterSound),
        };
    }
    return {};
}

}  // namespace Star
