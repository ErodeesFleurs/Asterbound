import star.format;
import std;
import star.string;
import star.data_stream;
import star.json;
import star.json_extra;
import star.poly;
import star.math_common;
import star.data_stream_extra;

import star.force_regions;

import star.vector;
import star.line;
import star.rect;
namespace Star {
namespace {

std::expected<PolyF, StarException> parse_region_polygon(Json const& json) {
    auto hasPoly = json.contains("polyRegion");
    if (!hasPoly)
        return std::unexpected(std::move(hasPoly.error()));
    if (*hasPoly)
        return json.get("polyRegion").and_then(json_to_polyf);
    return json.get("rectRegion").and_then(json_to_rectf).transform([](RectF const& rect) {
        return PolyF(rect);
    });
}

bool finite_point(Vec2F const& point) {
    return is_finite(point[0]) && is_finite(point[1]);
}

std::string_view invalid_region_reason(DirectionalForceRegion const& region) {
    if (!std::ranges::all_of(region.region, finite_point))
        return "Force region polygon coordinates must be finite";
    if ((region.xTargetVelocity && !is_finite(*region.xTargetVelocity)) ||
        (region.yTargetVelocity && !is_finite(*region.yTargetVelocity)) ||
        !is_finite(region.controlForce))
        return "Directional force region velocities and controlForce must be finite";
    return {};
}

std::string_view invalid_region_reason(RadialForceRegion const& region) {
    if (!is_finite(region.innerRadius) || !is_finite(region.outerRadius) ||
        region.innerRadius < 0 || region.outerRadius < region.innerRadius)
        return "Radial force region requires finite radii with 0 <= innerRadius <= outerRadius";
    if (!finite_point(region.center))
        return "Radial force region center must be finite";
    auto bounds = region.bounding_box();
    if (!finite_point(bounds.min()) || !finite_point(bounds.max()))
        return "Radial force region bounds must be finite";
    if (!is_finite(region.targetRadialVelocity) || !is_finite(region.controlForce))
        return "Radial force region targetRadialVelocity and controlForce must be finite";
    return {};
}

std::string_view invalid_region_reason(GradientForceRegion const& region) {
    if (!std::ranges::all_of(region.region, finite_point))
        return "Force region polygon coordinates must be finite";
    if (!finite_point(region.gradient.min()) || !finite_point(region.gradient.max()))
        return "Force region gradient coordinates must be finite";
    auto length = region.gradient.length();
    if (!is_finite(length) || length <= 0)
        return "Force region gradient must have a finite, positive length";
    if (!is_finite(region.baseTargetVelocity) || !is_finite(region.baseControlForce))
        return "Gradient force region baseTargetVelocity and baseControlForce must be finite";
    return {};
}

template <physics_force_region Region>
std::expected<Region, StarException> checked_json_region(Region region) {
    if (auto reason = invalid_region_reason(region); !reason.empty())
        return std::unexpected(JsonException(std::string(reason)));
    return region;
}

template <physics_force_region Region>
std::expected<std::reference_wrapper<DataStream>, StarException>
commit_region_read(std::expected<std::reference_wrapper<DataStream>, StarException> read,
                   Region& decoded, Region& destination) {
    if (!read)
        return read;
    if (auto reason = invalid_region_reason(decoded); !reason.empty())
        return std::unexpected(DataStreamException(std::string(reason)));
    destination = std::move(decoded);
    return read;
}

}  // namespace

PhysicsCategoryFilter PhysicsCategoryFilter::whitelist(StringSet categories) {
    return PhysicsCategoryFilter(Whitelist, std::move(categories));
}

PhysicsCategoryFilter PhysicsCategoryFilter::blacklist(StringSet categories) {
    return PhysicsCategoryFilter(Blacklist, std::move(categories));
}

PhysicsCategoryFilter::PhysicsCategoryFilter(Type type, StringSet categories)
    : type(type),
      categories(std::move(categories)) {}

bool PhysicsCategoryFilter::check(StringSet const& otherCategories) const {
    return (type == Whitelist) == categories.has_intersection(otherCategories);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, PhysicsCategoryFilter& pcf) {
    auto type = ds.read<std::underlying_type_t<PhysicsCategoryFilter::Type>>();
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type != PhysicsCategoryFilter::Whitelist && *type != PhysicsCategoryFilter::Blacklist)
        return std::unexpected(DataStreamException("Invalid physics category filter type"));
    auto categories = ds.read<StringSet>();
    if (!categories)
        return std::unexpected(std::move(categories.error()));
    pcf = PhysicsCategoryFilter(static_cast<PhysicsCategoryFilter::Type>(*type),
                                std::move(*categories));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, PhysicsCategoryFilter const& pcf) {
    return ds << pcf.type << pcf.categories;
}

std::expected<PhysicsCategoryFilter, StarException>
json_to_physics_category_filter(Json const& json) {
    auto whitelist = json.opt("categoryWhitelist");
    if (!whitelist)
        return std::unexpected(std::move(whitelist.error()));
    auto blacklist = json.opt("categoryBlacklist");
    if (!blacklist)
        return std::unexpected(std::move(blacklist.error()));
    if (*whitelist && *blacklist)
        return std::unexpected(JsonException::format(
            "Cannot specify both a physics category whitelist and blacklist"));
    if (*whitelist) {
        auto categories = json_to_string_set(**whitelist);
        if (!categories)
            return std::unexpected(std::move(categories.error()));
        return PhysicsCategoryFilter::whitelist(std::move(*categories));
    }
    if (*blacklist) {
        auto categories = json_to_string_set(**blacklist);
        if (!categories)
            return std::unexpected(std::move(categories.error()));
        return PhysicsCategoryFilter::blacklist(std::move(*categories));
    }
    return PhysicsCategoryFilter();
}

std::expected<DirectionalForceRegion, StarException>
DirectionalForceRegion::from_json(Json const& json) {
    auto polygon = parse_region_polygon(json);
    if (!polygon)
        return std::unexpected(std::move(polygon.error()));
    auto xTargetVelocity = json.opt_float("xTargetVelocity");
    if (!xTargetVelocity)
        return std::unexpected(std::move(xTargetVelocity.error()));
    auto yTargetVelocity = json.opt_float("yTargetVelocity");
    if (!yTargetVelocity)
        return std::unexpected(std::move(yTargetVelocity.error()));
    auto controlForce = json.get_float("controlForce");
    if (!controlForce)
        return std::unexpected(std::move(controlForce.error()));
    auto filter = json_to_physics_category_filter(json);
    if (!filter)
        return std::unexpected(std::move(filter.error()));
    return checked_json_region(DirectionalForceRegion{std::move(*polygon), *xTargetVelocity,
                                                      *yTargetVelocity, *controlForce,
                                                      std::move(*filter)});
}

RectF DirectionalForceRegion::bounding_box() const {
    return region.bounding_box();
}

void DirectionalForceRegion::translate(Vec2F const& pos) {
    region.translate(pos);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DirectionalForceRegion& dfr) {
    DirectionalForceRegion decoded;
    auto read = ds >> decoded.region >> decoded.xTargetVelocity >> decoded.yTargetVelocity >>
                decoded.controlForce >> decoded.categoryFilter;
    return commit_region_read(std::move(read), decoded, dfr);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DirectionalForceRegion const& dfr) {
    return ds << dfr.region << dfr.xTargetVelocity << dfr.yTargetVelocity << dfr.controlForce
              << dfr.categoryFilter;
}

std::expected<RadialForceRegion, StarException> RadialForceRegion::from_json(Json const& json) {
    Vec2F center{};
    auto centerConfig = json.opt("center");
    if (!centerConfig)
        return std::unexpected(std::move(centerConfig.error()));
    if (*centerConfig) {
        auto parsed = json_to_vec2f(**centerConfig);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        center = *parsed;
    }
    auto outerRadius = json.get_float("outerRadius");
    if (!outerRadius)
        return std::unexpected(std::move(outerRadius.error()));
    auto innerRadius = json.get_float("innerRadius");
    if (!innerRadius)
        return std::unexpected(std::move(innerRadius.error()));
    auto targetRadialVelocity = json.get_float("targetRadialVelocity");
    if (!targetRadialVelocity)
        return std::unexpected(std::move(targetRadialVelocity.error()));
    auto controlForce = json.get_float("controlForce");
    if (!controlForce)
        return std::unexpected(std::move(controlForce.error()));
    auto filter = json_to_physics_category_filter(json);
    if (!filter)
        return std::unexpected(std::move(filter.error()));
    return checked_json_region(RadialForceRegion{center, *outerRadius, *innerRadius,
                                                 *targetRadialVelocity, *controlForce,
                                                 std::move(*filter)});
}

RectF RadialForceRegion::bounding_box() const {
    auto extent = Vec2F::filled(outerRadius);
    return RectF(center - extent, center + extent);
}

void RadialForceRegion::translate(Vec2F const& pos) {
    center += pos;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, RadialForceRegion& rfr) {
    RadialForceRegion decoded;
    auto read = ds >> decoded.center >> decoded.outerRadius >> decoded.innerRadius >>
                decoded.targetRadialVelocity >> decoded.controlForce >> decoded.categoryFilter;
    return commit_region_read(std::move(read), decoded, rfr);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, RadialForceRegion const& rfr) {
    return ds << rfr.center << rfr.outerRadius << rfr.innerRadius << rfr.targetRadialVelocity
              << rfr.controlForce << rfr.categoryFilter;
}

std::expected<GradientForceRegion, StarException> GradientForceRegion::from_json(Json const& json) {
    auto polygon = parse_region_polygon(json);
    if (!polygon)
        return std::unexpected(std::move(polygon.error()));
    auto gradient = json.get("gradient").and_then(json_to_line2f);
    if (!gradient)
        return std::unexpected(std::move(gradient.error()));
    auto baseTargetVelocity = json.get_float("baseTargetVelocity");
    if (!baseTargetVelocity)
        return std::unexpected(std::move(baseTargetVelocity.error()));
    auto baseControlForce = json.get_float("baseControlForce");
    if (!baseControlForce)
        return std::unexpected(std::move(baseControlForce.error()));
    auto filter = json_to_physics_category_filter(json);
    if (!filter)
        return std::unexpected(std::move(filter.error()));
    return checked_json_region(GradientForceRegion{std::move(*polygon), *gradient,
                                                   *baseTargetVelocity, *baseControlForce,
                                                   std::move(*filter)});
}

RectF GradientForceRegion::bounding_box() const {
    return region.bounding_box();
}

void GradientForceRegion::translate(Vec2F const& pos) {
    region.translate(pos);
    gradient.translate(pos);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, GradientForceRegion& gfr) {
    GradientForceRegion decoded;
    auto read = ds >> decoded.region >> decoded.gradient >> decoded.baseTargetVelocity >>
                decoded.baseControlForce >> decoded.categoryFilter;
    return commit_region_read(std::move(read), decoded, gfr);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, GradientForceRegion const& gfr) {
    return ds << gfr.region << gfr.gradient << gfr.baseTargetVelocity << gfr.baseControlForce
              << gfr.categoryFilter;
}

std::expected<PhysicsForceRegion, StarException> json_to_physics_force_region(Json const& json) {
    auto type = json.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto directional = type->equals_ignore_case("DirectionalForceRegion");
    if (!directional)
        return std::unexpected(std::move(directional.error()));
    if (*directional)
        return DirectionalForceRegion::from_json(json);
    auto radial = type->equals_ignore_case("RadialForceRegion");
    if (!radial)
        return std::unexpected(std::move(radial.error()));
    if (*radial)
        return RadialForceRegion::from_json(json);
    auto gradient = type->equals_ignore_case("GradientForceRegion");
    if (!gradient)
        return std::unexpected(std::move(gradient.error()));
    if (*gradient)
        return GradientForceRegion::from_json(json);
    return std::unexpected(JsonException::format("No such physics force region type '{}'", *type));
}

}  // namespace Star
