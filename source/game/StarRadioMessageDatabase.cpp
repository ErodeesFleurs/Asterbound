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

auto const radio_message_type_names = EnumMap<RadioMessageType>::create({
    {RadioMessageType::Generic, "generic"},
    {RadioMessageType::Mission, "mission"},
    {RadioMessageType::Quest, "quest"},
    {RadioMessageType::Tutorial, "tutorial"},
});

String const species_ai_key = "speciesAiMessage";
String const species_key = "speciesMessage";

Json without_species_variants(Json const& config) {
    if (!config.is_type(Json::Type::Object))
        return config;
    auto members = config.object_ptr();
    if (!(**members).contains(species_ai_key) && !(**members).contains(species_key))
        return config;
    JsonObject stripped = **members;
    stripped.erase(species_ai_key);
    stripped.erase(species_key);
    return stripped;
}

template <typename Definition>
requires std::same_as<std::remove_const_t<Definition>, RadioMessageDefinition>
auto& select_payload(Definition& definition, String const& ship_species,
                     String const& player_species) {
    auto selected = std::ref(definition);
    for (;;) {
        auto variant = selected.get().species_ai_message.find_ref(ship_species);
        if (!variant)
            variant = selected.get().species_message.find_ref(player_species);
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
    : m_defaults(std::move(defaults)),
      m_inherited_defaults(without_species_variants(m_defaults)) {}

std::expected<std::shared_ptr<RadioMessageDatabase>, StarException>
RadioMessageDatabase::create(Root& root) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (!radio_message_type_names)
        return std::unexpected(radio_message_type_names.error());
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
    for (auto const& asset_file : files->get()) {
        auto const& file = asset_file.string();
        auto loaded = [&]() -> std::expected<void, StarException> {
            auto messages = (*assets)->json(file);
            if (!messages)
                return std::unexpected(std::move(messages.error()));
            auto entries = messages->iterate_object();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            for (auto const& pair : *entries) {
                if (result->m_radio_messages.contains(pair.first))
                    return std::unexpected(RadioMessageDatabaseException(
                        Star::format("Duplicate radiomessage {} in file {}", pair.first, file)));
                RadioMessageDefinition message;
                auto parsed = result->parse_radio_message(pair.second, result->m_defaults,
                                                          std::cref(pair.first), std::ref(message));
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                result->m_radio_messages.try_emplace(pair.first, std::move(message));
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
RadioMessageDatabase::find_radio_message(Json const& config) const {
    auto name = config.string_ptr();
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (auto definition = m_radio_messages.find_ref(**name))
        return *definition;
    return std::unexpected(
        RadioMessageDatabaseException::format("Unknown radio message {}", **name));
}

std::expected<RadioMessage, StarException>
RadioMessageDatabase::resolve_radio_message(Json const& config, String const& ship_species,
                                            String const& player_species) const {
    if (config.is_type(Json::Type::String)) {
        auto definition = find_radio_message(config);
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        return select_payload(definition->get(), ship_species, player_species);
    }
    RadioMessageDefinition definition;
    auto parsed = parse_radio_message(config, m_defaults, {}, std::ref(definition));
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    return std::move(select_payload(definition, ship_species, player_species));
}

std::expected<void, StarException>
RadioMessageDatabase::validate_radio_message(Json const& config) const {
    return parse_radio_message(config, m_defaults, {}, {});
}

std::expected<void, StarException> RadioMessageDatabase::parse_radio_message(
    Json const& config, Json const& defaults,
    std::optional<std::reference_wrapper<String const>> message_id,
    std::optional<std::reference_wrapper<RadioMessageDefinition>> output) const {
    if (config.is_type(Json::Type::String)) {
        auto definition = find_radio_message(config);
        if (!definition)
            return std::unexpected(std::move(definition.error()));
        if (output)
            output->get() = definition->get();
        return {};
    }
    if (!config.is_type(Json::Type::Object))
        return std::unexpected(RadioMessageDatabaseException(
            "Invalid radio message specification; expected message name or configuration."));
    auto merged_config = json_merge(defaults, config);
    auto configured_id = merged_config.get_string("messageId", "");
    if (!configured_id)
        return std::unexpected(std::move(configured_id.error()));
    if ((message_id ? message_id->get() : *configured_id).empty())
        return std::unexpected(
            RadioMessageDatabaseException("Custom radio messages must specify a messageId!"));
    auto type_name = merged_config.get_string("type");
    if (!type_name)
        return std::unexpected(std::move(type_name.error()));
    auto type = radio_message_type_names->find_left_ref(*type_name);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (!*type)
        return std::unexpected(RadioMessageDatabaseException(
            Star::format("Unknown radio message type '{}'", *type_name)));
    auto message_type = (*type)->get();
    // Mission messages may repeat when the mission is replayed.
    auto unique = message_type == RadioMessageType::Mission ? config.get_bool("unique", false)
                                                            : merged_config.get_bool("unique");
    if (!unique)
        return std::unexpected(std::move(unique.error()));
    auto important = merged_config.get_bool("important");
    if (!important)
        return std::unexpected(std::move(important.error()));
    auto text = read_payload_string(merged_config, "text", output.has_value());
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto sender_name = read_payload_string(merged_config, "senderName", output.has_value());
    if (!sender_name)
        return std::unexpected(std::move(sender_name.error()));
    auto portrait_image = read_payload_string(merged_config, "portraitImage", output.has_value());
    if (!portrait_image)
        return std::unexpected(std::move(portrait_image.error()));
    auto portrait_frames = read_portrait_frames(merged_config);
    if (!portrait_frames)
        return std::unexpected(std::move(portrait_frames.error()));
    auto portrait_speed = merged_config.get_double("portraitSpeed");
    if (!portrait_speed)
        return std::unexpected(std::move(portrait_speed.error()));
    auto text_speed = merged_config.get_double("textSpeed");
    if (!text_speed)
        return std::unexpected(std::move(text_speed.error()));
    auto persist_time = merged_config.get_double("persistTime");
    if (!persist_time)
        return std::unexpected(std::move(persist_time.error()));
    auto chatter_sound = read_payload_string(merged_config, "chatterSound", output.has_value());
    if (!chatter_sound)
        return std::unexpected(std::move(chatter_sound.error()));

    // Only branches need an inheritable config. Strip both tables once, and do
    // not reintroduce the root defaults' tables when parsing a descendant.
    std::optional<Json> inherited;
    for (auto const& key : {std::cref(species_ai_key), std::cref(species_key)}) {
        auto table = merged_config.find(key.get());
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
            overrides = std::ref(key.get() == species_ai_key ? definition.species_ai_message
                                                             : definition.species_message);
            overrides->get().reserve(variants->container->size());
        }
        for (auto const& [species, variant] : *variants) {
            if (!inherited)
                inherited.emplace(without_species_variants(config));
            auto nested_config = json_merge(*inherited, variant);
            if (overrides) {
                RadioMessageDefinition nested;
                auto parsed = parse_radio_message(nested_config, m_inherited_defaults, message_id,
                                                  std::ref(nested));
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                overrides->get().try_emplace(species, std::move(nested));
            } else {
                auto parsed =
                    parse_radio_message(nested_config, m_inherited_defaults, message_id, {});
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
            }
        }
    }
    if (*portrait_frames <= 0 || !std::in_range<int>(*portrait_frames))
        return std::unexpected(
            RadioMessageDatabaseException::
                format("Invalid portraitFrames {} in radio message config!", *portrait_frames));
    auto checked_portrait_speed = checked_timing(*portrait_speed, "portraitSpeed");
    if (!checked_portrait_speed)
        return std::unexpected(std::move(checked_portrait_speed.error()));
    auto checked_text_speed = checked_timing(*text_speed, "textSpeed");
    if (!checked_text_speed)
        return std::unexpected(std::move(checked_text_speed.error()));
    auto checked_persist_time = checked_timing(*persist_time, "persistTime");
    if (!checked_persist_time)
        return std::unexpected(std::move(checked_persist_time.error()));
    if (*checked_text_speed != 0.0f && *checked_portrait_speed == 0.0f)
        return std::unexpected(RadioMessageDatabaseException(
            "portraitSpeed must be positive while radio message text scrolls!"));

    if (output) {
        output->get().payload = RadioMessage{
            .message_id = message_id ? message_id->get() : std::move(*configured_id),
            .type = message_type,
            .unique = *unique,
            .important = *important,
            .text = std::move(*text),
            .sender_name = std::move(*sender_name),
            .portrait_image = std::move(*portrait_image),
            .portrait_frames = static_cast<int>(*portrait_frames),
            .portrait_speed = *checked_portrait_speed,
            .text_speed = *checked_text_speed,
            .persist_time = *checked_persist_time,
            .chatter_sound = std::move(*chatter_sound),
        };
    }
    return {};
}

}  // namespace Star
