import star.format;
import std;
import star.data_stream;
import star.bi_map;
import star.json;
import star.string;

import star.light_source;
import star.data_stream_extra;

namespace Star {

std::expected<LightType, StarException> parse_light_type(Json const& config) {
    auto type = config.opt<String>("lightType");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type)
        return enum_value<LIGHT_TYPE_NAMES>(**type);

    auto pointLight = config.get<bool>("pointLight", false);
    if (!pointLight)
        return std::unexpected(std::move(pointLight.error()));
    return *pointLight ? LightType::Point : LightType::Spread;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& stream, LightSource const& lightSource) {
    return stream << lightSource.position << lightSource.color << lightSource.type
                  << lightSource.pointBeam << lightSource.beamAngle << lightSource.beamAmbience;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& stream, LightSource& lightSource) {
    LightSource decoded;
    auto result = stream >> decoded.position >> decoded.color >> decoded.type >>
                  decoded.pointBeam >> decoded.beamAngle >> decoded.beamAmbience;
    if (result)
        lightSource = decoded;
    return result;
}

}  // namespace Star
