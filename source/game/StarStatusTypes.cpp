import star.format;
import std;
import star.string;
import star.json;
import star.json_extra;
import star.data_stream;
import star.status_types;
import star.data_stream_extra;

namespace Star {

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, StatBaseMultiplier& value) {
    return ds >> value.stat_name >> value.base_multiplier;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, StatBaseMultiplier const& value) {
    return ds << value.stat_name << value.base_multiplier;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, StatValueModifier& value) {
    return ds >> value.stat_name >> value.value;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, StatValueModifier const& value) {
    return ds << value.stat_name << value.value;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, StatEffectiveMultiplier& value) {
    return ds >> value.stat_name >> value.effective_multiplier;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, StatEffectiveMultiplier const& value) {
    return ds << value.stat_name << value.effective_multiplier;
}

std::expected<StatModifier, StarException> json_to_stat_modifier(Json const& config) {
    auto stat_name = config.get_string("stat");
    if (!stat_name)
        return std::unexpected(std::move(stat_name.error()));
    auto base_multiplier = config.opt_float("baseMultiplier");
    if (!base_multiplier)
        return std::unexpected(std::move(base_multiplier.error()));
    if (*base_multiplier)
        return StatModifier(StatBaseMultiplier{.stat_name = std::move(*stat_name),
                                               .base_multiplier = **base_multiplier});
    auto amount = config.opt_float("amount");
    if (!amount)
        return std::unexpected(std::move(amount.error()));
    if (*amount)
        return StatModifier(
            StatValueModifier{.stat_name = std::move(*stat_name), .value = **amount});
    auto effective_multiplier = config.opt_float("effectiveMultiplier");
    if (!effective_multiplier)
        return std::unexpected(std::move(effective_multiplier.error()));
    if (*effective_multiplier)
        return StatModifier(
            StatEffectiveMultiplier{.stat_name = std::move(*stat_name),
                                    .effective_multiplier = **effective_multiplier});
    return std::unexpected(JsonException("Could not find 'baseMultiplier' or 'effectiveMultiplier' "
                                         "or 'amount' element in stat effect config"));
}

std::expected<Json, StarException> json_from_stat_modifier(StatModifier const& modifier) {
    if (std::holds_alternative<StatBaseMultiplier>(modifier)) {
        auto const& value = std::get<StatBaseMultiplier>(modifier);
        return JsonObject{{"stat", value.stat_name}, {"baseMultiplier", value.base_multiplier}};
    }
    if (std::holds_alternative<StatValueModifier>(modifier)) {
        auto const& value = std::get<StatValueModifier>(modifier);
        return JsonObject{{"stat", value.stat_name}, {"amount", value.value}};
    }
    if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
        auto const& value = std::get<StatEffectiveMultiplier>(modifier);
        return JsonObject{{"stat", value.stat_name},
                          {"effectiveMultiplier", value.effective_multiplier}};
    }
    return std::unexpected(JsonException(
        "No 'baseMultiplier', 'amount', or 'effectiveMultiplier' member found in json"));
}

std::expected<PersistentStatusEffect, StarException>
json_to_persistent_status_effect(Json const& config) {
    if (config.is_type(Json::Type::String)) {
        auto name = config.to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return PersistentStatusEffect(std::move(*name));
    }
    if (config.is_type(Json::Type::Object)) {
        auto modifier = json_to_stat_modifier(config);
        if (!modifier)
            return std::unexpected(std::move(modifier.error()));
        return PersistentStatusEffect(std::move(*modifier));
    }
    return std::unexpected(JsonException("Json is wrong type for persistent stat effect config"));
}

std::expected<Json, StarException>
json_from_persistent_status_effect(PersistentStatusEffect const& effect) {
    if (std::holds_alternative<UniqueStatusEffect>(effect))
        return Json(std::get<UniqueStatusEffect>(effect));
    if (std::holds_alternative<StatModifier>(effect))
        return json_from_stat_modifier(std::get<StatModifier>(effect));
    return Json();
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, EphemeralStatusEffect& value) {
    return ds >> value.unique_effect >> value.duration;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, EphemeralStatusEffect const& value) {
    return ds << value.unique_effect << value.duration;
}

std::expected<EphemeralStatusEffect, StarException>
json_to_ephemeral_status_effect(Json const& config) {
    if (config.is_type(Json::Type::String)) {
        auto name = config.to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return EphemeralStatusEffect{.unique_effect = std::move(*name), .duration = {}};
    }
    if (config.is_type(Json::Type::Object)) {
        auto name = config.get_string("effect");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto duration = config.opt_float("duration");
        if (!duration)
            return std::unexpected(std::move(duration.error()));
        return EphemeralStatusEffect{.unique_effect = std::move(*name), .duration = *duration};
    }
    return std::unexpected(JsonException("Json is wrong type for ephemeral stat effect config"));
}

Json json_from_ephemeral_status_effect(EphemeralStatusEffect const& effect) {
    return JsonObject{{"effect", effect.unique_effect},
                      {"duration", json_from_optional(effect.duration)}};
}

}  // namespace Star
