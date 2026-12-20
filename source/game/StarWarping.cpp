import std;
import star.string;
import star.string_view;
import star.format;
import star.text_formatter;
import star.hash;
import star.json;
import star.json_extra;
import star.strong_typedef;
import star.data_stream;
import star.uuid;
import star.vector;
import star.celestial_coordinate;
import star.bi_map;
import star.game_types;
import star.warping;
import star.data_stream_extra;
import star.lexical_cast;

namespace Star {

extern std::expected<EnumMap<WarpMode>, StarException> const WARP_MODE_NAMES =
    EnumMap<WarpMode>::create({{WarpMode::None, "None"},
                               {WarpMode::BeamOnly, "BeamOnly"},
                               {WarpMode::DeployOnly, "DeployOnly"},
                               {WarpMode::BeamOrDeploy, "BeamOrDeploy"}});

template <>
[[nodiscard]] std::expected<ClientShipWorldId, StarException>
DataStream::read<ClientShipWorldId>() {
    auto uuid = read<Uuid>();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    return ClientShipWorldId(std::move(*uuid));
}

template <>
[[nodiscard]] std::expected<ClientCustomWorldId, StarException>
DataStream::read<ClientCustomWorldId>() {
    auto uuid = read<Uuid>();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto name = read<String>();
    if (!name)
        return std::unexpected(std::move(name.error()));
    return ClientCustomWorldId(std::move(*uuid), std::move(*name));
}

template <>
[[nodiscard]] std::expected<WarpToPlayer, StarException> DataStream::read<WarpToPlayer>() {
    auto uuid = read<Uuid>();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    return WarpToPlayer(std::move(*uuid));
}

InstanceWorldId::InstanceWorldId() = default;

InstanceWorldId::InstanceWorldId(String instance, std::optional<Uuid> uuid,
                                 std::optional<float> level)
    : instance(std::move(instance)),
      uuid(std::move(uuid)),
      level(std::move(level)) {}

namespace {
// Public fields and the binary stream admit any float bit pattern. Sort absence
// first and NaNs last, keep numeric order (including infinities), and give both
// zeros and all NaNs a single key each. Use the same key for equality and hashing
// without floating comparisons, which fast-math can miscompile for these values.
std::uint32_t instance_level_key(std::optional<float> const& level) {
    static_assert(std::numeric_limits<float>::is_iec559);
    constexpr std::uint32_t SIGN_BIT = 0x80000000u;
    constexpr std::uint32_t INFINITY_MAGNITUDE = 0x7f800000u;
    if (!level)
        return 0;
    auto bits = std::bit_cast<std::uint32_t>(*level);
    if ((bits & ~SIGN_BIT) > INFINITY_MAGNITUDE)
        return std::numeric_limits<std::uint32_t>::max();
    return bits > SIGN_BIT ? ~bits : bits | SIGN_BIT;
}
}  // namespace

bool InstanceWorldId::operator==(InstanceWorldId const& rhs) const {
    return std::tie(instance, uuid) == std::tie(rhs.instance, rhs.uuid) &&
           instance_level_key(level) == instance_level_key(rhs.level);
}

bool InstanceWorldId::operator<(InstanceWorldId const& rhs) const {
    if (auto order = std::tie(instance, uuid) <=> std::tie(rhs.instance, rhs.uuid); order != 0)
        return order < 0;
    return instance_level_key(level) < instance_level_key(rhs.level);
}

std::size_t ValueHash<InstanceWorldId>::operator()(InstanceWorldId const& id) const {
    return hash_of(id.instance, id.uuid, instance_level_key(id.level));
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, InstanceWorldId& instanceWorldId) {
    InstanceWorldId decoded;
    auto result = ds >> decoded.instance >> decoded.uuid >> decoded.level;
    if (!result)
        return std::unexpected(std::move(result.error()));
    instanceWorldId = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, InstanceWorldId const& instanceWorldId) {
    return ds << instanceWorldId.instance << instanceWorldId.uuid << instanceWorldId.level;
}

ClientCustomWorldId::ClientCustomWorldId(Uuid uuid, String name)
    : uuid(std::move(uuid)),
      name(std::move(name)) {}

bool ClientCustomWorldId::operator==(ClientCustomWorldId const& rhs) const {
    return std::tie(uuid, name) == std::tie(rhs.uuid, rhs.name);
}

bool ClientCustomWorldId::operator<(ClientCustomWorldId const& rhs) const {
    return std::tie(uuid, name) < std::tie(rhs.uuid, rhs.name);
}

std::size_t ValueHash<ClientCustomWorldId>::operator()(ClientCustomWorldId const& id) const {
    return hash_of(id.uuid, id.name);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ClientCustomWorldId& clientWorldId) {
    auto decoded = ds.read<ClientCustomWorldId>();
    if (!decoded)
        return std::unexpected(std::move(decoded.error()));
    clientWorldId = std::move(*decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ClientCustomWorldId const& clientWorldId) {
    return ds << clientWorldId.uuid << clientWorldId.name;
}

std::expected<void, StarException> write_text(TextBuffer& output, InstanceWorldId const& worldId) {
    if (worldId.level && *worldId.level < 0.0f)
        return std::unexpected(
            StarException::format("InstanceWorldId level component cannot be negative"));
    output.append("InstanceWorld:");
    append_text(output, worldId.instance);
    output.push_back(':');
    if (worldId.uuid)
        append_text(output, worldId.uuid->hex());
    else
        output.push_back('-');
    output.push_back(':');
    if (worldId.level)
        std::format_to(std::back_inserter(output), "{}", *worldId.level);
    else
        output.push_back('-');
    return {};
}

std::expected<void, StarException> write_text(TextBuffer& output, WorldId const& worldId) {
    if (std::holds_alternative<InstanceWorldId>(worldId)) {
        return write_text(output, std::get<InstanceWorldId>(worldId));
    } else if (std::holds_alternative<CelestialWorldId>(worldId)) {
        output.append("CelestialWorld:");
        write_text(output, std::get<CelestialWorldId>(worldId));
    } else if (std::holds_alternative<ClientShipWorldId>(worldId)) {
        output.append("ClientShipWorld:");
        write_text(output, std::get<ClientShipWorldId>(worldId));
    } else if (std::holds_alternative<CustomWorldId>(worldId)) {
        output.append("CustomWorld:");
        write_text(output, std::get<CustomWorldId>(worldId));
    } else if (std::holds_alternative<ClientCustomWorldId>(worldId)) {
        write_text(output, std::get<ClientCustomWorldId>(worldId));
    } else {
        output.append("Nowhere");
    }
    return {};
}

std::expected<String, StarException> print_world_id(WorldId const& worldId) {
    TextBuffer output;
    auto written = write_text(output, worldId);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return String(std::move(output).str());
}

namespace {

// An absent separator is distinct from a present but empty suffix ("world=").
std::pair<std::string_view, std::optional<std::string_view>> split_once(std::string_view text,
                                                                        char separator) {
    auto pos = text.find(separator);
    if (pos == text.npos)
        return {text, std::nullopt};
    return {text.substr(0, pos), text.substr(pos + 1)};
}

std::expected<WorldId, StarException> parse_world_text(std::string_view printedId) {
    if (printedId.empty())
        return WorldId();
    auto [type, body] = split_once(printedId, ':');
    enum class Kind { Instance, Celestial, Ship, Custom, ClientCustom, Nowhere };
    auto kind = [&]() -> std::expected<Kind, StarException> {
        constexpr std::pair<std::string_view, Kind> NAMES[] =
            {{"InstanceWorld", Kind::Instance},         {"CelestialWorld", Kind::Celestial},
             {"ClientShipWorld", Kind::Ship},           {"CustomWorld", Kind::Custom},
             {"ClientCustomWorld", Kind::ClientCustom}, {"Nowhere", Kind::Nowhere}};
        for (auto const& [name, value] : NAMES) {
            auto matches = StringView(type).equals_ignore_case(name);
            if (!matches)
                return std::unexpected(std::move(matches.error()));
            if (*matches)
                return value;
        }
        return std::unexpected(StarException::format("Improper WorldId type '{}'", type));
    }();
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    if (*kind == Kind::Nowhere)
        return WorldId();
    if (!body)
        return std::unexpected(StarException::format("Missing WorldId body for '{}'", type));
    if (*kind == Kind::Instance) {
        auto [instance, rest] = split_once(*body, ':');
        auto [uuidText, levelText] = split_once(rest.value_or(std::string_view{}), ':');
        InstanceWorldId result{String(instance), {}, {}};
        if (!uuidText.empty() && uuidText != "-") {
            auto uuid = Uuid::from_hex(uuidText);
            if (!uuid)
                return std::unexpected(std::move(uuid.error()));
            result.uuid = std::move(*uuid);
        }
        if (levelText && !levelText->empty() && *levelText != "-") {
            auto level = lexical_cast<float>(*levelText);
            if (!level)
                return std::unexpected(std::move(level.error()));
            if (*level < 0)
                return std::unexpected(
                    StarException::format("InstanceWorldId level component cannot be negative"));
            result.level = *level;
        }
        return result;
    } else if (*kind == Kind::Celestial) {
        auto coordinate = CelestialCoordinate::create(String(*body));
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        return CelestialWorldId(std::move(*coordinate));
    } else if (*kind == Kind::Ship) {
        auto uuid = Uuid::from_hex(*body);
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        return ClientShipWorldId(std::move(*uuid));
    } else if (*kind == Kind::Custom) {
        return CustomWorldId(*body);
    } else {
        auto [uuidText, name] = split_once(*body, ':');
        if (!name)
            return std::unexpected(
                StarException::format("Wrong number of parts in ClientCustomWorldId"));
        auto uuid = Uuid::from_hex(uuidText);
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        return ClientCustomWorldId(std::move(*uuid), String(*name));
    }
}

}  // namespace

std::expected<WorldId, StarException> parse_world_id(String const& printedId) {
    return parse_world_text(printedId.utf8());
}

void write_text(TextBuffer& output, CelestialWorldId const& worldId) {
    append_text(output, static_cast<CelestialCoordinate const&>(worldId));
}

void write_text(TextBuffer& output, ClientShipWorldId const& worldId) {
    append_text(output, static_cast<Uuid const&>(worldId).hex());
}

void write_text(TextBuffer& output, CustomWorldId const& worldId) {
    append_text(output, static_cast<String const&>(worldId));
}

void write_text(TextBuffer& output, ClientCustomWorldId const& worldId) {
    output.append("ClientCustomWorld:");
    append_text(output, worldId.uuid.hex());
    output.push_back(':');
    append_text(output, worldId.name);
}

Json spawn_target_to_json(SpawnTarget const& spawnTarget) {
    if (std::holds_alternative<SpawnTargetUniqueEntity>(spawnTarget))
        return std::get<SpawnTargetUniqueEntity>(spawnTarget);
    else if (std::holds_alternative<SpawnTargetPosition>(spawnTarget))
        return json_from_vec2f(std::get<SpawnTargetPosition>(spawnTarget));
    else if (std::holds_alternative<SpawnTargetX>(spawnTarget))
        return Json(std::get<SpawnTargetX>(spawnTarget).value);
    else
        return Json();
}

std::expected<SpawnTarget, StarException> spawn_target_from_json(Json const& v) {
    if (v.is_null()) {
        return SpawnTarget();
    } else if (v.is_type(Json::Type::String)) {
        auto text = v.to_string();
        if (!text)
            return std::unexpected(std::move(text.error()));
        return SpawnTargetUniqueEntity(std::move(*text));
    } else if (v.is_type(Json::Type::Float)) {
        auto x = v.to_float();
        if (!x)
            return std::unexpected(std::move(x.error()));
        return SpawnTargetX(*x);
    } else {
        auto position = json_to_vec2f(v);
        if (!position)
            return std::unexpected(std::move(position.error()));
        return SpawnTargetPosition(*position);
    }
}

namespace {

void append_spawn_target(TextBuffer& output, SpawnTarget const& target) {
    if (auto entity = std::get_if<SpawnTargetUniqueEntity>(&target))
        output.append(entity->utf8());
    else if (auto pos = std::get_if<SpawnTargetPosition>(&target))
        std::format_to(std::back_inserter(output), "{}.{}", (*pos)[0], (*pos)[1]);
    else if (auto x = std::get_if<SpawnTargetX>(&target))
        std::format_to(std::back_inserter(output), "{}", x->value);
}

}  // namespace

String print_spawn_target(SpawnTarget const& spawnTarget) {
    TextBuffer output;
    append_spawn_target(output, spawnTarget);
    return String(std::move(output).str());
}

WarpToWorld::WarpToWorld() = default;

WarpToWorld::WarpToWorld(WorldId world, SpawnTarget target)
    : world(std::move(world)),
      target(std::move(target)) {}

std::expected<WarpToWorld, StarException> WarpToWorld::create(Json v) {
    WarpToWorld result;
    if (v) {
        auto worldText = v.get_string("world");
        if (!worldText)
            return std::unexpected(std::move(worldText.error()));
        auto world = parse_world_id(*worldText);
        if (!world)
            return std::unexpected(std::move(world.error()));
        auto targetJson = v.get("target");
        if (!targetJson)
            return std::unexpected(std::move(targetJson.error()));
        auto target = spawn_target_from_json(*targetJson);
        if (!target)
            return std::unexpected(std::move(target.error()));
        result.world = std::move(*world);
        result.target = std::move(*target);
    }
    return result;
}

bool WarpToWorld::operator==(WarpToWorld const& rhs) const {
    return std::tie(world, target) == std::tie(rhs.world, rhs.target);
}

WarpToWorld::operator bool() const {
    return !std::holds_alternative<std::monostate>(world);
}

std::expected<Json, StarException> WarpToWorld::to_json() const {
    auto printed = print_world_id(world);
    if (!printed)
        return std::unexpected(std::move(printed.error()));
    return JsonObject{{"world", std::move(*printed)}, {"target", spawn_target_to_json(target)}};
}

namespace {

constexpr std::pair<std::string_view, WarpAlias> WARP_ALIASES[] = {{"Return", WarpAlias::Return},
                                                                   {"OrbitedWorld",
                                                                    WarpAlias::OrbitedWorld},
                                                                   {"OwnShip", WarpAlias::OwnShip}};

std::string_view alias_name(WarpAlias alias) {
    for (auto [name, value] : WARP_ALIASES) {
        if (value == alias)
            return name;
    }
    return {};
}

std::expected<SpawnTarget, StarException> parse_spawn_target(std::string_view text) {
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (!text.empty() && digit(text.front())) {
        auto end = text.data() + text.size();
        int x{};
        auto first = std::from_chars(text.data(), end, x);
        if (first.ptr == end) {
            if (first.ec != std::errc{})
                return std::unexpected(
                    StarException::format("Warp X coordinate out of range: {}", text));
            return SpawnTargetX(x);
        }
        if (*first.ptr == '.' && first.ptr + 1 != end && digit(first.ptr[1])) {
            int y{};
            auto second = std::from_chars(first.ptr + 1, end, y);
            if (second.ptr == end) {
                if (first.ec != std::errc{} || second.ec != std::errc{})
                    return std::unexpected(
                        StarException::format("Warp position out of range: {}", text));
                return SpawnTargetPosition(Vec2F(x, y));
            }
        }
    }
    return SpawnTargetUniqueEntity(text);
}

}  // namespace

std::expected<WarpAction, StarException> parse_warp_action(String const& warpString) {
    StringView text(warpString);
    for (auto [name, alias] : WARP_ALIASES) {
        auto matches = text.equals_ignore_case(name);
        if (!matches)
            return std::unexpected(std::move(matches.error()));
        if (*matches)
            return alias;
    }
    auto isPlayer = text.starts_with("Player:", String::CaseInsensitive);
    if (!isPlayer)
        return std::unexpected(std::move(isPlayer.error()));
    if (*isPlayer) {
        auto uuid = Uuid::from_hex(*split_once(text.utf8(), ':').second);
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        return WarpToPlayer(std::move(*uuid));
    }
    auto [worldText, targetText] = split_once(text.utf8(), '=');
    auto world = parse_world_text(worldText);
    if (!world)
        return std::unexpected(std::move(world.error()));
    if (!targetText)
        return WarpToWorld(std::move(*world), {});
    auto target = parse_spawn_target(*targetText);
    if (!target)
        return std::unexpected(std::move(target.error()));
    return WarpToWorld(std::move(*world), std::move(*target));
}

std::expected<String, StarException> print_warp_action(WarpAction const& warpAction) {
    if (auto alias = std::get_if<WarpAlias>(&warpAction)) {
        if (auto name = alias_name(*alias); !name.empty())
            return String(name);
    } else if (std::holds_alternative<WarpToPlayer>(warpAction)) {
        return Star::format("Player:{}", std::get<WarpToPlayer>(warpAction).hex());
    } else if (std::holds_alternative<WarpToWorld>(warpAction)) {
        auto const& warpToWorld = std::get<WarpToWorld>(warpAction);
        TextBuffer output;
        if (auto written = write_text(output, warpToWorld.world); !written)
            return std::unexpected(std::move(written.error()));
        if (!std::holds_alternative<std::monostate>(warpToWorld.target)) {
            output.push_back('=');
            append_spawn_target(output, warpToWorld.target);
        }
        return String(std::move(output).str());
    }

    return "UnknownWarpAction";
}

std::expected<JsonObject, StarException> warp_action_to_json(WarpAction const& warpAction) {
    if (auto alias = std::get_if<WarpAlias>(&warpAction)) {
        auto out = JsonObject{{"actionKind", "Alias"}};
        if (auto name = alias_name(*alias); !name.empty())
            out.set("actionAlias", String(name));
        return out;
    } else if (std::holds_alternative<WarpToPlayer>(warpAction)) {
        return JsonObject{{"actionKind", "Player"},
                          {"uuid", std::get<WarpToPlayer>(warpAction).hex()}};
    } else if (std::holds_alternative<WarpToWorld>(warpAction)) {
        auto const& warpToWorld = std::get<WarpToWorld>(warpAction);
        auto printed = print_world_id(warpToWorld.world);
        if (!printed)
            return std::unexpected(std::move(printed.error()));
        auto out = JsonObject{{"actionKind", "World"}, {"worldId", std::move(*printed)}};
        if (!std::holds_alternative<std::monostate>(warpToWorld.target))
            out.set("spawnTarget", spawn_target_to_json(warpToWorld.target));
        return out;
    }

    return JsonObject{{"actionKind", "UnknownWarpAction"}};
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, WarpToWorld& warpToWorld) {
    WarpToWorld decoded;
    auto result = ds >> decoded.world >> decoded.target;
    if (!result)
        return std::unexpected(std::move(result.error()));
    warpToWorld = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, WarpToWorld const& warpToWorld) {
    return ds << warpToWorld.world << warpToWorld.target;
}

}  // namespace Star
