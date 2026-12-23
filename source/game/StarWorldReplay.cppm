module;

import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.content_runtime;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.entity;
import star.entity_factory;
import star.entity_map;
import star.falling_blocks_agent;
import star.file;
import star.format;
import star.game_types;
import star.io_device;
import star.json;
import star.json_extra;
import star.list;
import star.math_common;
import star.net_compatibility;
import star.net_packets;
import star.plant_drop;
import star.projectile;
import star.random;
import star.rect;
import star.replay_identity;
import star.root;
import star.set;
import star.simulation_graph;
import star.sky;
import star.sky_types;
import star.string;
import star.tile_damage;
import star.tile_sector_array;
import star.vector;
import star.warping;
import star.weather;
import star.world_server;
import star.world_services;
import star.world_storage;
import star.world_tiles;

export module star.world_replay;

export namespace Star {

// Packet blobs use the current stream layout. Version 1 predates the
// WorldStart permission suffix and cannot be decoded with that layout.
inline constexpr std::uint32_t WORLD_REPLAY_FORMAT_VERSION = 2;

struct WorldReplayRandomState {
    std::array<std::uint32_t, 256> data{};
    std::uint32_t carry = 0;
    std::uint8_t index = 0;
    bool operator==(WorldReplayRandomState const&) const = default;
};

struct WorldReplayContentIdentity {
    std::uint64_t publication = 0;
    std::array<std::uint8_t, 32> digest{};
    bool operator==(WorldReplayContentIdentity const&) const = default;
};

struct WorldReplayFieldDigest {
    String path;
    std::uint64_t digest = 0;
    bool operator==(WorldReplayFieldDigest const&) const = default;
};

struct WorldReplayPhaseDigest {
    TickPhase phase = TickPhase::Timers;
    std::uint64_t digest = 0;
    std::vector<WorldReplayFieldDigest> fields;
};

struct WorldReplayStep {
    std::uint64_t step = 0;
    float dt = 0.0f;
    std::uint32_t executed = 0;
    bool interrupted = false;
    std::optional<TickPhase> failedPhase;
    std::optional<String> error;
    std::vector<WorldReplayPhaseDigest> phases;
};

struct WorldReplayRuntime {
    std::uint64_t clockStep = 0;
    double elapsed = 0.0;
    String worldId;
    WorldServerFidelity fidelity = WorldServerFidelity::Medium;
    bool spawningEnabled = true;
    bool tileProtectionEnabled = true;
    std::uint64_t skySeed = 0;
    double skyEpochTime = 0.0;
    float skyAltitude = 0.0f;
    std::uint8_t skyType = 0;
    WorldReplayRandomState gameplayRandom;
    WorldReplayRandomState presentationRandom;
    ByteArray liquidState;
    ByteArray fallingState;
    ByteArray storageState;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> loadedSectors;
};

struct WorldReplayInitialState {
    WorldReplayRuntime runtime;
    WorldChunks chunks;
    std::vector<WorldReplayFieldDigest> fields;
    std::uint64_t digest = 0;
};

enum class WorldReplayInputKind : std::uint8_t {
    Update = 0,
    IncomingPackets,
    OutgoingPackets,
    AddClient,
    RemoveClient,
    SetFidelity,
    SetSpawningEnabled,
    SetPause,
    SetWorldId,
    GenerateRegion,
    SignalRegion,
    Sync,
    ExternalCommit
};

struct WorldReplayEvent {
    WorldReplayInputKind kind = WorldReplayInputKind::Update;
    std::size_t stepIndex = 0;
    float dt = 0.0f;
    ConnectionId client = 0;
    bool expectedBool = true;
    std::optional<String> expectedError;
    std::vector<ByteArray> packets;
    SpawnTarget spawnTarget;
    bool isLocal = false;
    bool isAdmin = false;
    NetCompatibilityRules rules;
    ClientSubWorldId subWorld = MAIN_CLIENT_WORLD_ID;
    WorldServerFidelity fidelity = WorldServerFidelity::Medium;
    bool flag = false;
    String text;
    RectI region;
    std::shared_ptr<WorldReplayInitialState> checkpoint;
};

struct WorldReplayResult {
    bool matched = true;
    std::uint64_t stepsReplayed = 0;
    std::uint64_t stepsExpected = 0;
    std::optional<std::uint64_t> tick;
    std::optional<TickPhase> phase;
    std::optional<String> field;
    std::optional<std::uint64_t> expectedDigest;
    std::optional<std::uint64_t> actualDigest;
    String diagnostic;
};

namespace replay_detail {

struct ReplayWriter {
    ByteArray bytes;

    void raw(std::span<char const> value) {
        bytes.append(value);
    }
    void byte(std::uint8_t value) {
        bytes.push_back(static_cast<char>(value));
    }
    void u16(std::uint16_t value) {
        byte(static_cast<std::uint8_t>(value));
        byte(static_cast<std::uint8_t>(value >> 8));
    }
    void u32(std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            byte(static_cast<std::uint8_t>(value >> (i * 8)));
    }
    void u64(std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i)
            byte(static_cast<std::uint8_t>(value >> (i * 8)));
    }
    void f32(float value) {
        u32(std::bit_cast<std::uint32_t>(value));
    }
    void f64(double value) {
        u64(std::bit_cast<std::uint64_t>(value));
    }
    void boolean(bool value) {
        byte(value ? 1 : 0);
    }
    void blob(ByteArray const& value) {
        u64(static_cast<std::uint64_t>(value.size()));
        raw(value.span());
    }
    void text(String const& value) {
        auto const& utf8 = value.utf8();
        u64(static_cast<std::uint64_t>(utf8.size()));
        raw(std::span<char const>(utf8.data(), utf8.size()));
    }
    ByteArray take() {
        return std::move(bytes);
    }
};

struct ReplayReader {
    std::span<char const> bytes;
    std::size_t position = 0;

    [[nodiscard]] std::size_t remaining() const noexcept {
        return bytes.size() - position;
    }
    [[nodiscard]] std::expected<std::uint8_t, StarException> u8() {
        if (remaining() < 1)
            return std::unexpected(StarException("World replay is truncated"));
        return static_cast<std::uint8_t>(bytes[position++]);
    }
    [[nodiscard]] std::expected<std::uint16_t, StarException> u16() {
        if (remaining() < 2)
            return std::unexpected(StarException("World replay is truncated"));
        std::uint16_t value = 0;
        for (unsigned i = 0; i < 2; ++i)
            value |=
                static_cast<std::uint16_t>(static_cast<std::uint8_t>(bytes[position++]) << (i * 8));
        return value;
    }
    [[nodiscard]] std::expected<std::uint32_t, StarException> u32() {
        if (remaining() < 4)
            return std::unexpected(StarException("World replay is truncated"));
        std::uint32_t value = 0;
        for (unsigned i = 0; i < 4; ++i)
            value |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[position++]))
                     << (i * 8);
        return value;
    }
    [[nodiscard]] std::expected<std::uint64_t, StarException> u64() {
        if (remaining() < 8)
            return std::unexpected(StarException("World replay is truncated"));
        std::uint64_t value = 0;
        for (unsigned i = 0; i < 8; ++i)
            value |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(bytes[position++]))
                     << (i * 8);
        return value;
    }
    [[nodiscard]] std::expected<float, StarException> f32() {
        auto bits = u32();
        if (!bits)
            return std::unexpected(std::move(bits.error()));
        return std::bit_cast<float>(*bits);
    }
    [[nodiscard]] std::expected<double, StarException> f64() {
        auto bits = u64();
        if (!bits)
            return std::unexpected(std::move(bits.error()));
        return std::bit_cast<double>(*bits);
    }
    [[nodiscard]] std::expected<bool, StarException> boolean() {
        auto value = u8();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (*value > 1)
            return std::unexpected(StarException("World replay contains a non-boolean byte"));
        return *value != 0;
    }
    [[nodiscard]] std::expected<std::span<char const>, StarException> take(std::size_t count) {
        if (count > remaining())
            return std::unexpected(StarException("World replay is truncated"));
        auto result = bytes.subspan(position, count);
        position += count;
        return result;
    }
    [[nodiscard]] std::expected<ByteArray, StarException> blob(std::size_t maximum = (std::size_t{1}
                                                                                      << 30)) {
        auto size = u64();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (*size > remaining() || *size > maximum)
            return std::unexpected(StarException("World replay contains an invalid byte length"));
        auto span = take(static_cast<std::size_t>(*size));
        if (!span)
            return std::unexpected(std::move(span.error()));
        return ByteArray(*span);
    }
    [[nodiscard]] std::expected<String, StarException> text(std::size_t maximum = (std::size_t{1}
                                                                                   << 20)) {
        auto value = blob(maximum);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return String(std::string_view(value->span().data(), value->size()));
    }
    [[nodiscard]] std::size_t count(std::size_t minimumBytes) const {
        return minimumBytes ? remaining() / minimumBytes : remaining();
    }
    void requireEnd() const {
        // Callers inspect at_end through this expected-returning helper.
    }
    [[nodiscard]] std::expected<void, StarException> end() const {
        if (remaining() != 0)
            return std::unexpected(StarException("World replay contains trailing bytes"));
        return {};
    }
};

template <typename T, bool IsEnum = std::is_enum_v<T>>
struct ReplayRawType {
    using type = T;
};
template <typename T>
struct ReplayRawType<T, true> {
    using type = std::underlying_type_t<T>;
};

struct FieldHash {
    std::uint64_t value = 0xcbf29ce484222325ull;

    void byte(std::uint8_t part) {
        value ^= part;
        value *= 0x100000001b3ull;
    }
    void raw(std::span<char const> bytes) {
        for (char part : bytes)
            byte(static_cast<std::uint8_t>(part));
    }
    template <typename T>
    requires((std::integral<T> || std::is_enum_v<T>) && !std::same_as<std::remove_cv_t<T>, bool>)
    void scalar(T input) {
        using Raw = typename ReplayRawType<T>::type;
        using Unsigned = std::make_unsigned_t<Raw>;
        Unsigned bits = static_cast<Unsigned>(static_cast<Raw>(input));
        for (std::size_t i = 0; i < sizeof(Unsigned); ++i)
            byte(static_cast<std::uint8_t>(bits >> (i * 8)));
    }
    void boolean(bool input) {
        byte(input ? 1 : 0);
    }
    void f32(float input) {
        scalar(std::bit_cast<std::uint32_t>(input));
    }
    void f64(double input) {
        scalar(std::bit_cast<std::uint64_t>(input));
    }
    void text(String const& input) {
        auto const& utf8 = input.utf8();
        scalar<std::uint64_t>(utf8.size());
        raw(std::span<char const>(utf8.data(), utf8.size()));
    }
    void blob(ByteArray const& input) {
        scalar<std::uint64_t>(input.size());
        raw(input.span());
    }
};

struct FieldDifference {
    bool differs = false;
    String field;
    std::optional<std::uint64_t> expected;
    std::optional<std::uint64_t> actual;
    String diagnostic;
};

[[nodiscard]] inline std::uint64_t fold_fields(std::vector<WorldReplayFieldDigest> const& fields) {
    FieldHash hash;
    hash.scalar<std::uint64_t>(fields.size());
    for (auto const& field : fields) {
        hash.text(field.path);
        hash.scalar(field.digest);
    }
    return hash.value;
}

[[nodiscard]] inline FieldDifference
compare_fields(std::vector<WorldReplayFieldDigest> const& expected,
               std::vector<WorldReplayFieldDigest> const& actual, String const& prefix) {
    FieldDifference result;
    auto qualify = [&](String const& path) {
        if (prefix.empty())
            return path;
        return String(Star::format("{}.{}", prefix, path.utf8()));
    };
    auto count = std::min(expected.size(), actual.size());
    for (std::size_t i = 0; i < count; ++i) {
        if (expected[i].path != actual[i].path) {
            result.differs = true;
            result.field = qualify(expected[i].path);
            result.expected = expected[i].digest;
            result.actual = actual[i].digest;
            result.diagnostic = String(
                Star::format("first differing field '{}' (expected path '{}', actual path '{}')",
                             result.field.utf8(), expected[i].path.utf8(), actual[i].path.utf8()));
            return result;
        }
        if (expected[i].digest != actual[i].digest) {
            result.differs = true;
            result.field = qualify(expected[i].path);
            result.expected = expected[i].digest;
            result.actual = actual[i].digest;
            result.diagnostic =
                String(Star::format("first differing field '{}' expected 0x{:x} actual 0x{:x}",
                                    result.field.utf8(), expected[i].digest, actual[i].digest));
            return result;
        }
    }
    if (expected.size() != actual.size()) {
        result.differs = true;
        if (expected.size() > actual.size()) {
            result.field = qualify(expected[count].path);
            result.expected = expected[count].digest;
            result.diagnostic = String(Star::format("missing field '{}' (expected digest 0x{:x})",
                                                    result.field.utf8(), expected[count].digest));
        } else {
            result.field = qualify(actual[count].path);
            result.actual = actual[count].digest;
            result.diagnostic = String(Star::format("unexpected field '{}' (actual digest 0x{:x})",
                                                    result.field.utf8(), actual[count].digest));
        }
    }
    return result;
}

}  // namespace replay_detail

namespace replay_detail {

[[nodiscard]] inline WorldReplayRandomState to_replay_state(RandomSourceState const& state) {
    WorldReplayRandomState result;
    result.data = state.data;
    result.carry = state.carry;
    result.index = state.index;
    return result;
}

[[nodiscard]] inline RandomSourceState to_random_state(WorldReplayRandomState const& state) {
    RandomSourceState result;
    result.data = state.data;
    result.carry = state.carry;
    result.index = state.index;
    return result;
}

inline void write_random(ReplayWriter& writer, WorldReplayRandomState const& state) {
    for (auto value : state.data)
        writer.u32(value);
    writer.u32(state.carry);
    writer.byte(state.index);
}

[[nodiscard]] inline std::expected<WorldReplayRandomState, StarException>
read_random(ReplayReader& reader) {
    WorldReplayRandomState state;
    for (auto& value : state.data) {
        auto read = reader.u32();
        if (!read)
            return std::unexpected(std::move(read.error()));
        value = *read;
    }
    auto carry = reader.u32();
    if (!carry)
        return std::unexpected(std::move(carry.error()));
    state.carry = *carry;
    auto index = reader.u8();
    if (!index)
        return std::unexpected(std::move(index.error()));
    state.index = *index;
    return state;
}

inline void write_fields(ReplayWriter& writer, std::vector<WorldReplayFieldDigest> const& fields) {
    writer.u32(static_cast<std::uint32_t>(fields.size()));
    for (auto const& field : fields) {
        writer.text(field.path);
        writer.u64(field.digest);
    }
}

[[nodiscard]] inline std::expected<std::vector<WorldReplayFieldDigest>, StarException>
read_fields(ReplayReader& reader) {
    auto count = reader.u32();
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count > 262144u || *count > reader.count(12))
        return std::unexpected(StarException("World replay has an invalid field count"));
    std::vector<WorldReplayFieldDigest> fields;
    fields.reserve(*count);
    for (std::uint32_t i = 0; i < *count; ++i) {
        auto path = reader.text(4096);
        if (!path)
            return std::unexpected(std::move(path.error()));
        if (path->empty())
            return std::unexpected(StarException("World replay field path is empty"));
        auto digest = reader.u64();
        if (!digest)
            return std::unexpected(std::move(digest.error()));
        fields.push_back({std::move(*path), *digest});
    }
    return fields;
}

inline void write_chunks(ReplayWriter& writer, WorldChunks const& chunks) {
    std::vector<std::pair<ByteArray, std::optional<ByteArray>>> entries;
    entries.reserve(chunks.size());
    for (auto const& [key, value] : chunks)
        entries.emplace_back(key, value);
    std::sort(entries.begin(), entries.end(),
              [](auto const& left, auto const& right) { return left.first < right.first; });
    writer.u32(static_cast<std::uint32_t>(entries.size()));
    for (auto const& [key, value] : entries) {
        writer.blob(key);
        writer.boolean(value.has_value());
        if (value)
            writer.blob(*value);
    }
}

[[nodiscard]] inline std::expected<WorldChunks, StarException> read_chunks(ReplayReader& reader) {
    auto count = reader.u32();
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count > 1000000u || *count > reader.count(5))
        return std::unexpected(StarException("World replay has an invalid chunk count"));
    WorldChunks chunks;
    for (std::uint32_t i = 0; i < *count; ++i) {
        auto key = reader.blob();
        if (!key)
            return std::unexpected(std::move(key.error()));
        auto present = reader.boolean();
        if (!present)
            return std::unexpected(std::move(present.error()));
        std::optional<ByteArray> value;
        if (*present) {
            auto blob = reader.blob();
            if (!blob)
                return std::unexpected(std::move(blob.error()));
            value = std::move(*blob);
        }
        auto added = chunks.add(std::move(*key), std::move(value));
        if (!added)
            return std::unexpected(StarException("World replay has a duplicate chunk key"));
    }
    return chunks;
}

inline void write_optional_error(ReplayWriter& writer, std::optional<String> const& error) {
    writer.boolean(error.has_value());
    if (error)
        writer.text(*error);
}

[[nodiscard]] inline std::expected<std::optional<String>, StarException>
read_optional_error(ReplayReader& reader) {
    auto present = reader.boolean();
    if (!present)
        return std::unexpected(std::move(present.error()));
    if (!*present)
        return std::optional<String>();
    auto text = reader.text(65536);
    if (!text)
        return std::unexpected(std::move(text.error()));
    return std::optional<String>(std::move(*text));
}

inline void write_rect(ReplayWriter& writer, RectI const& rect) {
    writer.u32(static_cast<std::uint32_t>(rect.x_min()));
    writer.u32(static_cast<std::uint32_t>(rect.y_min()));
    writer.u32(static_cast<std::uint32_t>(rect.x_max()));
    writer.u32(static_cast<std::uint32_t>(rect.y_max()));
}

[[nodiscard]] inline std::expected<RectI, StarException> read_rect(ReplayReader& reader) {
    std::array<std::int32_t, 4> values{};
    for (auto& value : values) {
        auto read = reader.u32();
        if (!read)
            return std::unexpected(std::move(read.error()));
        value = std::bit_cast<std::int32_t>(*read);
    }
    if (values[0] > values[2] || values[1] > values[3])
        return std::unexpected(StarException("World replay has an invalid rectangle"));
    return RectI(values[0], values[1], values[2], values[3]);
}

inline void write_rules(ReplayWriter& writer, NetCompatibilityRules const& rules) {
    writer.u32(rules.version());
    writer.boolean(rules.is_admin());
    writer.boolean(rules.supports_status_effect_names());
    writer.boolean(rules.supports_sub_world_retirement());
}

[[nodiscard]] inline std::expected<NetCompatibilityRules, StarException>
read_rules(ReplayReader& reader) {
    auto version = reader.u32();
    if (!version)
        return std::unexpected(std::move(version.error()));
    auto admin = reader.boolean();
    if (!admin)
        return std::unexpected(std::move(admin.error()));
    auto names = reader.boolean();
    if (!names)
        return std::unexpected(std::move(names.error()));
    auto retirement = reader.boolean();
    if (!retirement)
        return std::unexpected(std::move(retirement.error()));
    auto rules = NetCompatibilityRules(*version, *admin)
                     .with_status_effect_names(*names)
                     .with_sub_world_retirement(*retirement);
    if (rules.is_admin() != *admin || rules.supports_status_effect_names() != *names ||
        rules.supports_sub_world_retirement() != *retirement)
        return std::unexpected(
            StarException("World replay has invalid network compatibility rules"));
    return rules;
}

inline void write_spawn_target(ReplayWriter& writer, SpawnTarget const& target) {
    writer.byte(static_cast<std::uint8_t>(target.index()));
    if (auto value = std::get_if<SpawnTargetUniqueEntity>(&target))
        writer.text(*value);
    else if (auto value = std::get_if<SpawnTargetPosition>(&target)) {
        writer.f32((*value)[0]);
        writer.f32((*value)[1]);
    } else if (auto value = std::get_if<SpawnTargetX>(&target))
        writer.f32((*value).value);
}

[[nodiscard]] inline std::expected<SpawnTarget, StarException>
read_spawn_target(ReplayReader& reader) {
    auto index = reader.u8();
    if (!index)
        return std::unexpected(std::move(index.error()));
    switch (*index) {
        case 0:
            return SpawnTarget(std::monostate{});
        case 1:
            {
                auto text = reader.text(1024);
                if (!text)
                    return std::unexpected(std::move(text.error()));
                return SpawnTarget(SpawnTargetUniqueEntity(std::move(*text)));
            }
        case 2:
            {
                auto x = reader.f32();
                if (!x)
                    return std::unexpected(std::move(x.error()));
                auto y = reader.f32();
                if (!y)
                    return std::unexpected(std::move(y.error()));
                if (!is_finite(*x) || !is_finite(*y))
                    return std::unexpected(
                        StarException("World replay has a nonfinite spawn position"));
                return SpawnTarget(SpawnTargetPosition(Vec2F(*x, *y)));
            }
        case 3:
            {
                auto x = reader.f32();
                if (!x)
                    return std::unexpected(std::move(x.error()));
                if (!is_finite(*x))
                    return std::unexpected(StarException("World replay has a nonfinite spawn X"));
                return SpawnTarget(SpawnTargetX(*x));
            }
        default:
            return std::unexpected(StarException("World replay has an invalid spawn target"));
    }
}

inline void write_runtime(ReplayWriter& writer, WorldReplayRuntime const& runtime) {
    writer.u64(runtime.clockStep);
    writer.f64(runtime.elapsed);
    writer.text(runtime.worldId);
    writer.byte(static_cast<std::uint8_t>(runtime.fidelity));
    writer.boolean(runtime.spawningEnabled);
    writer.boolean(runtime.tileProtectionEnabled);
    writer.u64(runtime.skySeed);
    writer.f64(runtime.skyEpochTime);
    writer.f32(runtime.skyAltitude);
    writer.byte(runtime.skyType);
    write_random(writer, runtime.gameplayRandom);
    write_random(writer, runtime.presentationRandom);
    writer.blob(runtime.liquidState);
    writer.blob(runtime.fallingState);
    writer.blob(runtime.storageState);
    writer.u32(static_cast<std::uint32_t>(runtime.loadedSectors.size()));
    for (auto const& [x, y] : runtime.loadedSectors) {
        writer.u32(x);
        writer.u32(y);
    }
}

[[nodiscard]] inline std::expected<WorldReplayRuntime, StarException>
read_runtime(ReplayReader& reader) {
    WorldReplayRuntime runtime;
    auto clockStep = reader.u64();
    if (!clockStep)
        return std::unexpected(std::move(clockStep.error()));
    runtime.clockStep = *clockStep;
    auto elapsed = reader.f64();
    if (!elapsed)
        return std::unexpected(std::move(elapsed.error()));
    if (!is_finite(*elapsed) || *elapsed < 0.0)
        return std::unexpected(StarException("World replay has an invalid elapsed time"));
    runtime.elapsed = *elapsed;
    auto worldId = reader.text(4096);
    if (!worldId)
        return std::unexpected(std::move(worldId.error()));
    runtime.worldId = std::move(*worldId);
    auto fidelity = reader.u8();
    if (!fidelity)
        return std::unexpected(std::move(fidelity.error()));
    if (*fidelity > static_cast<std::uint8_t>(WorldServerFidelity::High))
        return std::unexpected(StarException("World replay has an invalid fidelity"));
    runtime.fidelity = static_cast<WorldServerFidelity>(*fidelity);
    auto spawning = reader.boolean();
    if (!spawning)
        return std::unexpected(std::move(spawning.error()));
    runtime.spawningEnabled = *spawning;
    auto protection = reader.boolean();
    if (!protection)
        return std::unexpected(std::move(protection.error()));
    runtime.tileProtectionEnabled = *protection;
    auto skySeed = reader.u64();
    if (!skySeed)
        return std::unexpected(std::move(skySeed.error()));
    runtime.skySeed = *skySeed;
    auto skyEpoch = reader.f64();
    if (!skyEpoch)
        return std::unexpected(std::move(skyEpoch.error()));
    if (!is_finite(*skyEpoch))
        return std::unexpected(StarException("World replay has a nonfinite sky epoch"));
    runtime.skyEpochTime = *skyEpoch;
    auto altitude = reader.f32();
    if (!altitude)
        return std::unexpected(std::move(altitude.error()));
    if (!is_finite(*altitude))
        return std::unexpected(StarException("World replay has a nonfinite sky altitude"));
    runtime.skyAltitude = *altitude;
    auto skyType = reader.u8();
    if (!skyType)
        return std::unexpected(std::move(skyType.error()));
    if (*skyType > static_cast<std::uint8_t>(SkyType::Space))
        return std::unexpected(StarException("World replay has an invalid sky type"));
    runtime.skyType = *skyType;
    auto gameplayRandom = read_random(reader);
    if (!gameplayRandom)
        return std::unexpected(std::move(gameplayRandom.error()));
    runtime.gameplayRandom = *gameplayRandom;
    auto presentationRandom = read_random(reader);
    if (!presentationRandom)
        return std::unexpected(std::move(presentationRandom.error()));
    runtime.presentationRandom = *presentationRandom;
    auto liquid = reader.blob();
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    runtime.liquidState = std::move(*liquid);
    auto falling = reader.blob();
    if (!falling)
        return std::unexpected(std::move(falling.error()));
    runtime.fallingState = std::move(*falling);
    auto storage = reader.blob();
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    runtime.storageState = std::move(*storage);
    auto sectorCount = reader.u32();
    if (!sectorCount)
        return std::unexpected(std::move(sectorCount.error()));
    if (*sectorCount > reader.count(8))
        return std::unexpected(StarException("World replay has an invalid loaded-sector count"));
    runtime.loadedSectors.reserve(*sectorCount);
    for (std::uint32_t i = 0; i < *sectorCount; ++i) {
        auto x = reader.u32();
        if (!x)
            return std::unexpected(std::move(x.error()));
        auto y = reader.u32();
        if (!y)
            return std::unexpected(std::move(y.error()));
        std::pair<std::uint32_t, std::uint32_t> sector{*x, *y};
        if (!runtime.loadedSectors.empty() && !(runtime.loadedSectors.back() < sector))
            return std::unexpected(
                StarException("World replay loaded sectors are not strictly sorted"));
        runtime.loadedSectors.push_back(sector);
    }
    return runtime;
}

inline void write_initial_state(ReplayWriter& writer, WorldReplayInitialState const& state) {
    write_runtime(writer, state.runtime);
    write_chunks(writer, state.chunks);
    write_fields(writer, state.fields);
    writer.u64(state.digest);
}

[[nodiscard]] inline std::expected<WorldReplayInitialState, StarException>
read_initial_state(ReplayReader& reader) {
    WorldReplayInitialState state;
    auto runtime = read_runtime(reader);
    if (!runtime)
        return std::unexpected(std::move(runtime.error()));
    state.runtime = std::move(*runtime);
    auto chunks = read_chunks(reader);
    if (!chunks)
        return std::unexpected(std::move(chunks.error()));
    state.chunks = std::move(*chunks);
    auto fields = read_fields(reader);
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    state.fields = std::move(*fields);
    auto digest = reader.u64();
    if (!digest)
        return std::unexpected(std::move(digest.error()));
    state.digest = *digest;
    return state;
}

[[nodiscard]] inline std::expected<ByteArray, StarException>
encode_packet_blob(Packet const& packet) {
    DataStreamBuffer stream;
    stream.set_stream_compatibility_version(OPEN_PROTOCOL_VERSION);
    if (auto written = stream.write(packet.type()); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = packet.write(stream); !written)
        return std::unexpected(std::move(written.error()));
    ByteArray blob;
    blob.push_back(static_cast<char>(packet.compression_mode()));
    blob.append(stream.take_data());
    return blob;
}

[[nodiscard]] inline std::expected<std::shared_ptr<Packet>, StarException>
decode_packet_blob(ByteArray const& blob) {
    if (blob.size() < 2)
        return std::unexpected(StarException("World replay packet blob is truncated"));
    auto mode = static_cast<PacketCompressionMode>(static_cast<std::uint8_t>(blob[0]));
    if (mode != PacketCompressionMode::Disabled && mode != PacketCompressionMode::Automatic &&
        mode != PacketCompressionMode::Enabled)
        return std::unexpected(
            StarException("World replay packet has an invalid compression mode"));
    ByteArray payload;
    payload.resize(blob.size() - 1);
    std::memcpy(payload.span().data(), blob.span().subspan(1).data(), payload.size());
    DataStreamBuffer stream(std::move(payload));
    stream.set_stream_compatibility_version(OPEN_PROTOCOL_VERSION);
    PacketType type = PacketType::ProtocolRequest;
    if (auto read = stream.read(type); !read)
        return std::unexpected(std::move(read.error()));
    auto packet = create_packet(type);
    if (!packet)
        return std::unexpected(std::move(packet.error()));
    (*packet)->set_compression_mode(mode);
    if (auto read = (*packet)->read(stream); !read)
        return std::unexpected(std::move(read.error()));
    auto ended = stream.at_end();
    if (!ended)
        return std::unexpected(std::move(ended.error()));
    if (!*ended)
        return std::unexpected(StarException("World replay packet has trailing bytes"));
    return packet;
}

inline void write_packet_list(ReplayWriter& writer, std::vector<ByteArray> const& packets) {
    writer.u32(static_cast<std::uint32_t>(packets.size()));
    for (auto const& packet : packets)
        writer.blob(packet);
}

[[nodiscard]] inline std::expected<std::vector<ByteArray>, StarException>
read_packet_list(ReplayReader& reader) {
    auto count = reader.u32();
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count > 65536u || *count > reader.count(5))
        return std::unexpected(StarException("World replay has an invalid packet count"));
    std::vector<ByteArray> packets;
    packets.reserve(*count);
    for (std::uint32_t i = 0; i < *count; ++i) {
        auto blob = reader.blob();
        if (!blob)
            return std::unexpected(std::move(blob.error()));
        auto valid = decode_packet_blob(*blob);
        if (!valid)
            return std::unexpected(StarException(
                Star::format("World replay contains an invalid packet: {}", valid.error().what())));
        packets.push_back(std::move(*blob));
    }
    return packets;
}

inline void write_step(ReplayWriter& writer, WorldReplayStep const& step) {
    writer.u64(step.step);
    writer.f32(step.dt);
    writer.u32(step.executed);
    writer.boolean(step.interrupted);
    writer.byte(step.failedPhase ? static_cast<std::uint8_t>(*step.failedPhase) : 255);
    write_optional_error(writer, step.error);
    writer.u32(static_cast<std::uint32_t>(step.phases.size()));
    for (auto const& phase : step.phases) {
        writer.byte(static_cast<std::uint8_t>(phase.phase));
        writer.u64(phase.digest);
        write_fields(writer, phase.fields);
    }
}

[[nodiscard]] inline std::expected<WorldReplayStep, StarException> read_step(ReplayReader& reader) {
    WorldReplayStep step;
    auto number = reader.u64();
    if (!number)
        return std::unexpected(std::move(number.error()));
    step.step = *number;
    auto dt = reader.f32();
    if (!dt)
        return std::unexpected(std::move(dt.error()));
    if (!is_finite(*dt) || *dt < 0.0f)
        return std::unexpected(StarException("World replay has an invalid tick delta"));
    step.dt = *dt;
    auto executed = reader.u32();
    if (!executed)
        return std::unexpected(std::move(executed.error()));
    if (*executed & ~((1u << static_cast<unsigned>(TickPhase::Count)) - 1u))
        return std::unexpected(StarException("World replay has invalid executed phases"));
    step.executed = *executed;
    auto interrupted = reader.boolean();
    if (!interrupted)
        return std::unexpected(std::move(interrupted.error()));
    step.interrupted = *interrupted;
    auto failed = reader.u8();
    if (!failed)
        return std::unexpected(std::move(failed.error()));
    if (*failed != 255) {
        if (*failed >= static_cast<std::uint8_t>(TickPhase::Count))
            return std::unexpected(StarException("World replay has an invalid failed phase"));
        step.failedPhase = static_cast<TickPhase>(*failed);
    }
    auto error = read_optional_error(reader);
    if (!error)
        return std::unexpected(std::move(error.error()));
    step.error = std::move(*error);
    auto phaseCount = reader.u32();
    if (!phaseCount)
        return std::unexpected(std::move(phaseCount.error()));
    if (*phaseCount > static_cast<std::uint32_t>(TickPhase::Count))
        return std::unexpected(StarException("World replay has too many phases in one step"));
    std::array<bool, static_cast<std::size_t>(TickPhase::Count)> seen{};
    step.phases.reserve(*phaseCount);
    for (std::uint32_t i = 0; i < *phaseCount; ++i) {
        auto phase = reader.u8();
        if (!phase)
            return std::unexpected(std::move(phase.error()));
        if (*phase >= static_cast<std::uint8_t>(TickPhase::Count) || seen[*phase])
            return std::unexpected(StarException("World replay has an invalid phase"));
        seen[*phase] = true;
        auto digest = reader.u64();
        if (!digest)
            return std::unexpected(std::move(digest.error()));
        auto fields = read_fields(reader);
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        step.phases.push_back({static_cast<TickPhase>(*phase), *digest, std::move(*fields)});
    }
    return step;
}

inline void write_event(ReplayWriter& writer, WorldReplayEvent const& event) {
    writer.byte(static_cast<std::uint8_t>(event.kind));
    switch (event.kind) {
        case WorldReplayInputKind::Update:
            writer.u32(static_cast<std::uint32_t>(event.stepIndex));
            break;
        case WorldReplayInputKind::IncomingPackets:
        case WorldReplayInputKind::OutgoingPackets:
            writer.u16(event.client);
            write_optional_error(writer, event.expectedError);
            writer.boolean(event.expectedBool);
            write_packet_list(writer, event.packets);
            break;
        case WorldReplayInputKind::AddClient:
            writer.u16(event.client);
            write_spawn_target(writer, event.spawnTarget);
            writer.boolean(event.isLocal);
            writer.boolean(event.isAdmin);
            write_rules(writer, event.rules);
            writer.u16(event.subWorld);
            write_optional_error(writer, event.expectedError);
            writer.boolean(event.expectedBool);
            break;
        case WorldReplayInputKind::RemoveClient:
            writer.u16(event.client);
            write_optional_error(writer, event.expectedError);
            writer.boolean(event.expectedBool);
            write_packet_list(writer, event.packets);
            break;
        case WorldReplayInputKind::SetFidelity:
            writer.byte(static_cast<std::uint8_t>(event.fidelity));
            write_optional_error(writer, event.expectedError);
            break;
        case WorldReplayInputKind::SetSpawningEnabled:
            writer.boolean(event.flag);
            break;
        case WorldReplayInputKind::SetPause:
            writer.boolean(event.flag);
            break;
        case WorldReplayInputKind::SetWorldId:
            writer.text(event.text);
            break;
        case WorldReplayInputKind::GenerateRegion:
            write_rect(writer, event.region);
            write_optional_error(writer, event.expectedError);
            break;
        case WorldReplayInputKind::SignalRegion:
            write_rect(writer, event.region);
            write_optional_error(writer, event.expectedError);
            writer.boolean(event.expectedBool);
            break;
        case WorldReplayInputKind::Sync:
            write_optional_error(writer, event.expectedError);
            break;
        case WorldReplayInputKind::ExternalCommit:
            if (event.checkpoint)
                write_initial_state(writer, *event.checkpoint);
            else
                write_initial_state(writer, {});
            break;
    }
}

[[nodiscard]] inline std::expected<WorldReplayEvent, StarException>
read_event(ReplayReader& reader, std::vector<WorldReplayStep>& steps, std::size_t& nextStepIndex) {
    WorldReplayEvent event;
    auto kind = reader.u8();
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    if (*kind > static_cast<std::uint8_t>(WorldReplayInputKind::ExternalCommit))
        return std::unexpected(StarException("World replay has an invalid event kind"));
    event.kind = static_cast<WorldReplayInputKind>(*kind);
    switch (event.kind) {
        case WorldReplayInputKind::Update:
            {
                auto index = reader.u32();
                if (!index)
                    return std::unexpected(std::move(index.error()));
                if (*index != nextStepIndex || *index >= steps.size())
                    return std::unexpected(
                        StarException("World replay has an out-of-order or missing update"));
                event.stepIndex = *index;
                event.dt = steps[*index].dt;
                ++nextStepIndex;
                break;
            }
        case WorldReplayInputKind::IncomingPackets:
        case WorldReplayInputKind::OutgoingPackets:
            {
                auto client = reader.u16();
                if (!client)
                    return std::unexpected(std::move(client.error()));
                event.client = *client;
                auto error = read_optional_error(reader);
                if (!error)
                    return std::unexpected(std::move(error.error()));
                event.expectedError = std::move(*error);
                auto expected = reader.boolean();
                if (!expected)
                    return std::unexpected(std::move(expected.error()));
                event.expectedBool = *expected;
                auto packets = read_packet_list(reader);
                if (!packets)
                    return std::unexpected(std::move(packets.error()));
                event.packets = std::move(*packets);
                break;
            }
        case WorldReplayInputKind::AddClient:
            {
                auto client = reader.u16();
                if (!client)
                    return std::unexpected(std::move(client.error()));
                event.client = *client;
                auto target = read_spawn_target(reader);
                if (!target)
                    return std::unexpected(std::move(target.error()));
                event.spawnTarget = std::move(*target);
                auto local = reader.boolean();
                if (!local)
                    return std::unexpected(std::move(local.error()));
                event.isLocal = *local;
                auto admin = reader.boolean();
                if (!admin)
                    return std::unexpected(std::move(admin.error()));
                event.isAdmin = *admin;
                auto rules = read_rules(reader);
                if (!rules)
                    return std::unexpected(std::move(rules.error()));
                event.rules = *rules;
                auto subWorld = reader.u16();
                if (!subWorld)
                    return std::unexpected(std::move(subWorld.error()));
                event.subWorld = *subWorld;
                auto error = read_optional_error(reader);
                if (!error)
                    return std::unexpected(std::move(error.error()));
                event.expectedError = std::move(*error);
                auto expected = reader.boolean();
                if (!expected)
                    return std::unexpected(std::move(expected.error()));
                event.expectedBool = *expected;
                break;
            }
        case WorldReplayInputKind::RemoveClient:
            {
                auto client = reader.u16();
                if (!client)
                    return std::unexpected(std::move(client.error()));
                event.client = *client;
                auto error = read_optional_error(reader);
                if (!error)
                    return std::unexpected(std::move(error.error()));
                event.expectedError = std::move(*error);
                auto expected = reader.boolean();
                if (!expected)
                    return std::unexpected(std::move(expected.error()));
                event.expectedBool = *expected;
                auto packets = read_packet_list(reader);
                if (!packets)
                    return std::unexpected(std::move(packets.error()));
                event.packets = std::move(*packets);
                break;
            }
        case WorldReplayInputKind::SetFidelity:
            {
                auto fidelity = reader.u8();
                if (!fidelity)
                    return std::unexpected(std::move(fidelity.error()));
                if (*fidelity > static_cast<std::uint8_t>(WorldServerFidelity::High))
                    return std::unexpected(
                        StarException("World replay has an invalid fidelity event"));
                event.fidelity = static_cast<WorldServerFidelity>(*fidelity);
                auto error = read_optional_error(reader);
                if (!error)
                    return std::unexpected(std::move(error.error()));
                event.expectedError = std::move(*error);
                break;
            }
        case WorldReplayInputKind::SetSpawningEnabled:
        case WorldReplayInputKind::SetPause:
            {
                auto flag = reader.boolean();
                if (!flag)
                    return std::unexpected(std::move(flag.error()));
                event.flag = *flag;
                break;
            }
        case WorldReplayInputKind::SetWorldId:
            {
                auto text = reader.text(4096);
                if (!text)
                    return std::unexpected(std::move(text.error()));
                event.text = std::move(*text);
                break;
            }
        case WorldReplayInputKind::GenerateRegion:
            {
                auto region = read_rect(reader);
                if (!region)
                    return std::unexpected(std::move(region.error()));
                event.region = *region;
                auto error = read_optional_error(reader);
                if (!error)
                    return std::unexpected(std::move(error.error()));
                event.expectedError = std::move(*error);
                break;
            }
        case WorldReplayInputKind::SignalRegion:
            {
                auto region = read_rect(reader);
                if (!region)
                    return std::unexpected(std::move(region.error()));
                event.region = *region;
                auto error = read_optional_error(reader);
                if (!error)
                    return std::unexpected(std::move(error.error()));
                event.expectedError = std::move(*error);
                auto expected = reader.boolean();
                if (!expected)
                    return std::unexpected(std::move(expected.error()));
                event.expectedBool = *expected;
                break;
            }
        case WorldReplayInputKind::Sync:
            {
                auto error = read_optional_error(reader);
                if (!error)
                    return std::unexpected(std::move(error.error()));
                event.expectedError = std::move(*error);
                break;
            }
        case WorldReplayInputKind::ExternalCommit:
            {
                auto checkpoint = read_initial_state(reader);
                if (!checkpoint)
                    return std::unexpected(std::move(checkpoint.error()));
                event.checkpoint =
                    std::make_shared<WorldReplayInitialState>(std::move(*checkpoint));
                break;
            }
    }
    return event;
}

[[nodiscard]] inline std::expected<std::vector<ByteArray>, StarException>
encode_packets(List<std::shared_ptr<Packet>> const& packets) {
    std::vector<ByteArray> result;
    result.reserve(packets.size());
    for (auto const& packet : packets) {
        auto encoded = encode_packet_blob(*packet);
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        result.push_back(std::move(*encoded));
    }
    return result;
}

[[nodiscard]] inline std::expected<List<std::shared_ptr<Packet>>, StarException>
decode_packets(std::vector<ByteArray> const& packets) {
    List<std::shared_ptr<Packet>> result;
    result.reserve(packets.size());
    for (auto const& packet : packets) {
        auto decoded = decode_packet_blob(packet);
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        result.push_back(std::move(*decoded));
    }
    return result;
}

[[nodiscard]] inline std::expected<void, StarException> hash_json(FieldHash& hash,
                                                                  Json const& json) {
    DataStreamBuffer stream;
    if (auto written = stream.write(json); !written)
        return std::unexpected(std::move(written.error()));
    hash.blob(stream.data());
    return {};
}

[[nodiscard]] inline std::expected<WorldReplayContentIdentity, StarException>
capture_content_identity(Root& root) {
    auto digest = replay_content_digest(root);
    if (!digest)
        return std::unexpected(std::move(digest.error()));
    if (digest->size() != 32)
        return std::unexpected(StarException("Replay content digest must be 32 bytes"));
    WorldReplayContentIdentity identity;
    identity.publication = root.content().publication();
    for (std::size_t i = 0; i < identity.digest.size(); ++i)
        identity.digest[i] = static_cast<std::uint8_t>((*digest)[i]);
    return identity;
}

[[nodiscard]] inline std::expected<void, StarException> validate_representable(WorldServer& world) {
    if (WorldReplayAccess::client_count(world) != 0)
        return std::unexpected(
            StarException("World replay recording requires a world with no active clients"));
    if (WorldReplayAccess::script_context_count(world) != 0 ||
        WorldReplayAccess::script_callback_count(world) != 0)
        return std::unexpected(
            StarException("World replay recording cannot capture live world script contexts"));
    if (WorldReplayAccess::has_pending_timers(world))
        return std::unexpected(
            StarException("World replay recording cannot capture live world timers"));
    if (!WorldReplayAccess::weather_pristine(world))
        return std::unexpected(
            StarException("World replay recording requires pristine weather state"));
    auto const& sky = WorldReplayAccess::sky(world);
    if (sky.flying() || sky.in_hyperspace())
        return std::unexpected(StarException("World replay recording cannot capture a flying sky"));
    return {};
}

[[nodiscard]] inline std::expected<WorldReplayRuntime, StarException>
capture_runtime(WorldServer& world) {
    WorldReplayRuntime runtime;
    runtime.clockStep = WorldReplayAccess::step(world);
    runtime.elapsed = WorldReplayAccess::elapsed(world);
    runtime.worldId = world.world_id();
    runtime.fidelity = world.fidelity();
    runtime.spawningEnabled = WorldReplayAccess::spawning_enabled(world);
    runtime.tileProtectionEnabled = WorldReplayAccess::tile_protection_enabled(world);
    auto const& sky = WorldReplayAccess::sky(world);
    runtime.skySeed = sky.seed();
    runtime.skyEpochTime = sky.epoch_time();
    runtime.skyAltitude = sky.altitude();
    runtime.skyType = static_cast<std::uint8_t>(sky.type());
    auto& root = world.root();
    runtime.gameplayRandom = to_replay_state(root.random().capture_state());
    runtime.presentationRandom = to_replay_state(root.presentation_random().capture_state());
    auto liquid = WorldReplayAccess::capture_liquid(world);
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    runtime.liquidState = std::move(*liquid);
    auto falling = WorldReplayAccess::capture_falling(world);
    if (!falling)
        return std::unexpected(std::move(falling.error()));
    runtime.fallingState = std::move(*falling);
    auto storage = WorldReplayAccess::capture_storage(world);
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    runtime.storageState = std::move(*storage);
    runtime.loadedSectors = WorldReplayAccess::loaded_sectors(world);
    return runtime;
}

[[nodiscard]] inline std::expected<void, StarException>
restore_runtime(WorldServer& world, WorldReplayRuntime const& runtime) {
    world.set_world_id(runtime.worldId);
    if (auto fidelity = world.set_fidelity(runtime.fidelity); !fidelity)
        return fidelity;
    world.set_spawning_enabled(runtime.spawningEnabled);
    world.set_tile_protection_enabled(runtime.tileProtectionEnabled);
    auto& sky = WorldReplayAccess::sky(world);
    if (sky.seed() != runtime.skySeed)
        return std::unexpected(
            StarException(Star::format("Replay sky seed mismatch: expected {} actual {}",
                                       runtime.skySeed, sky.seed())));
    sky.set_type(static_cast<SkyType>(runtime.skyType));
    sky.set_epoch_time(runtime.skyEpochTime);
    sky.set_altitude(runtime.skyAltitude);
    WorldReplayAccess::restore_clock(world, runtime.clockStep, runtime.elapsed);
    if (auto restored =
            WorldReplayAccess::restore_storage(world, runtime.loadedSectors, runtime.storageState);
        !restored)
        return restored;
    if (auto restored = WorldReplayAccess::restore_liquid(world, runtime.liquidState); !restored)
        return restored;
    if (auto restored = WorldReplayAccess::restore_falling(world, runtime.fallingState); !restored)
        return restored;
    auto& root = world.root();
    root.random().restore_state(to_random_state(runtime.gameplayRandom));
    root.presentation_random().restore_state(to_random_state(runtime.presentationRandom));
    return {};
}

[[nodiscard]] inline WorldReplayPhaseDigest
make_phase_digest(TickPhase phase, std::vector<WorldReplayFieldDigest> fields) {
    FieldHash hash;
    hash.scalar(phase);
    hash.scalar<std::uint64_t>(fields.size());
    for (auto const& field : fields) {
        hash.text(field.path);
        hash.scalar(field.digest);
    }
    return {phase, hash.value, std::move(fields)};
}

inline void hash_tile_damage(FieldHash& hash, TileDamageStatus const& damage) {
    hash.f32(damage.damage_percentage());
    hash.f32(damage.damage_effect_percentage());
    auto source = damage.source_position();
    hash.f32(source[0]);
    hash.f32(source[1]);
    hash.scalar(damage.damage_type());
    hash.boolean(damage.harvested());
    hash.boolean(damage.damaged());
    hash.boolean(damage.dead());
}

[[nodiscard]] inline std::expected<void, StarException>
capture_fields(WorldServer& world, std::vector<WorldReplayFieldDigest>& fields) {
    fields.clear();
    auto add = [&](String path, FieldHash const& hash) {
        fields.push_back({std::move(path), hash.value});
    };
    {
        FieldHash hash;
        hash.scalar(WorldReplayAccess::step(world));
        hash.f64(WorldReplayAccess::elapsed(world));
        hash.scalar(WorldReplayAccess::publication(world));
        add("clock", hash);
    }
    {
        FieldHash hash;
        hash.text(world.world_id());
        hash.scalar(world.fidelity());
        hash.boolean(WorldReplayAccess::spawning_enabled(world));
        hash.boolean(WorldReplayAccess::tile_protection_enabled(world));
        auto timers = WorldReplayAccess::timer_remaining(world);
        hash.scalar<std::uint64_t>(timers.size());
        for (auto remaining : timers)
            hash.f32(remaining);
        add("world", hash);
    }
    {
        FieldHash hash;
        auto state = world.root().random().capture_state();
        hash.blob([&] {
            ByteArray bytes;
            bytes.append(std::span<char const>(reinterpret_cast<char const*>(state.data.data()),
                                               sizeof(state.data)));
            return bytes;
        }());
        hash.scalar(state.carry);
        hash.scalar(state.index);
        add("rng.gameplay", hash);
    }
    {
        auto metadata = WorldReplayAccess::metadata(world);
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto object = metadata->as<JsonObject>();
        if (!object)
            return std::unexpected(std::move(object.error()));
        for (auto const& [key, value] : *object) {
            FieldHash hash;
            if (auto hashed = hash_json(hash, value); !hashed)
                return std::unexpected(std::move(hashed.error()));
            add(String(Star::format("metadata.{}", key.utf8())), hash);
        }
    }
    {
        FieldHash hash;
        auto const& sky = WorldReplayAccess::sky(world);
        hash.scalar(sky.seed());
        hash.scalar(sky.type());
        hash.f64(sky.epoch_time());
        hash.f32(sky.altitude());
        hash.f32(sky.day_length());
        hash.scalar(sky.day());
        hash.f32(sky.time_of_day());
        hash.f32(sky.space_level());
        hash.boolean(sky.is_day_time());
        hash.f32(sky.day_level());
        hash.f32(sky.day_cycle());
        hash.f32(sky.sky_alpha());
        hash.boolean(sky.flying());
        hash.scalar(sky.flying_type());
        hash.f32(sky.warp_progress());
        hash.scalar(sky.warp_phase());
        hash.boolean(sky.in_hyperspace());
        add("sky", hash);
    }
    {
        auto weather = WorldReplayAccess::weather(world);
        if (!weather)
            return std::unexpected(std::move(weather.error()));
        auto object = weather->as<JsonObject>();
        if (!object)
            return std::unexpected(std::move(object.error()));
        for (auto const& [key, value] : *object) {
            FieldHash hash;
            if (auto hashed = hash_json(hash, value); !hashed)
                return std::unexpected(std::move(hashed.error()));
            add(String(Star::format("weather.{}", key.utf8())), hash);
        }
    }
    {
        auto liquid = WorldReplayAccess::capture_liquid(world);
        if (!liquid)
            return std::unexpected(std::move(liquid.error()));
        FieldHash hash;
        hash.blob(*liquid);
        add("liquid", hash);
    }
    {
        auto falling = WorldReplayAccess::capture_falling(world);
        if (!falling)
            return std::unexpected(std::move(falling.error()));
        FieldHash hash;
        hash.blob(*falling);
        add("falling", hash);
    }
    {
        auto storage = WorldReplayAccess::capture_storage(world);
        if (!storage)
            return std::unexpected(std::move(storage.error()));
        FieldHash hash;
        hash.blob(*storage);
        add("storage", hash);
    }
    {
        auto const& tiles = WorldReplayAccess::tiles(world);
        auto sectors = tiles.loaded_sectors();
        sectors.sort([](auto const& left, auto const& right) {
            if (left[0] != right[0])
                return left[0] < right[0];
            return left[1] < right[1];
        });
        FieldHash sectorsHash;
        sectorsHash.scalar<std::uint64_t>(sectors.size());
        for (auto const& sector : sectors) {
            sectorsHash.scalar<std::uint64_t>(sector[0]);
            sectorsHash.scalar<std::uint64_t>(sector[1]);
        }
        add("tiles.sectors", sectorsHash);
        for (auto const& sector : sectors) {
            FieldHash hash;
            auto region = tiles.sector_region(sector);
            for (int y = region.y_min(); y < region.y_max(); ++y) {
                for (int x = region.x_min(); x < region.x_max(); ++x) {
                    auto const& tile = tiles.tile({x, y});
                    hash.scalar(tile.foreground);
                    hash.scalar(tile.foregroundHueShift);
                    hash.scalar(tile.foregroundMod);
                    hash.scalar(tile.foregroundModHueShift);
                    hash.scalar(tile.foregroundColorVariant);
                    hash.scalar(tile.background);
                    hash.scalar(tile.backgroundHueShift);
                    hash.scalar(tile.backgroundMod);
                    hash.scalar(tile.backgroundModHueShift);
                    hash.scalar(tile.backgroundColorVariant);
                    hash.scalar(tile.collision);
                    hash.scalar(tile.objectCollision);
                    hash.scalar(tile.liquid.liquid);
                    hash.f32(tile.liquid.level);
                    hash.f32(tile.liquid.pressure);
                    hash.boolean(tile.liquid.source);
                    hash.scalar(tile.dungeonId);
                    hash.scalar(tile.blockBiomeIndex);
                    hash.scalar(tile.environmentBiomeIndex);
                    hash.boolean(tile.biomeTransition);
                    hash.boolean(tile.rootSource.has_value());
                    if (tile.rootSource) {
                        hash.scalar((*tile.rootSource)[0]);
                        hash.scalar((*tile.rootSource)[1]);
                    }
                    hash_tile_damage(hash, tile.foregroundDamage);
                    hash_tile_damage(hash, tile.backgroundDamage);
                }
            }
            add(String(Star::format("tiles.{}.{}", sector[0], sector[1])), hash);
        }
    }
    {
        auto const& entityMap = WorldReplayAccess::entities(world);
        auto ids = entityMap.entity_ids();
        std::sort(ids.begin(), ids.end());
        FieldHash idHash;
        idHash.scalar<std::uint64_t>(ids.size());
        for (auto id : ids)
            idHash.scalar(id);
        add("entities", idHash);
        auto factory = world.root().content().get<EntityFactory>();
        if (!factory)
            return std::unexpected(std::move(factory.error()));
        for (auto id : ids) {
            auto entity = entityMap.entity(id);
            if (!entity)
                continue;
            FieldHash hash;
            hash.scalar(entity->entity_id());
            hash.scalar(entity->entity_type());
            auto mode = entity->entity_mode();
            hash.boolean(mode.has_value());
            if (mode)
                hash.scalar(*mode);
            hash.boolean(entity->persistent());
            hash.boolean(entity->keep_alive());
            auto unique = entity->unique_id();
            hash.boolean(unique.has_value());
            if (unique)
                hash.text(*unique);
            auto position = entity->position();
            hash.f32(position[0]);
            hash.f32(position[1]);
            auto bounds = entity->meta_bound_box();
            hash.f32(bounds.x_min());
            hash.f32(bounds.y_min());
            hash.f32(bounds.x_max());
            hash.f32(bounds.y_max());
            auto collision = entity->collision_area();
            hash.f32(collision.x_min());
            hash.f32(collision.y_min());
            hash.f32(collision.x_max());
            hash.f32(collision.y_max());
            auto team = entity->get_team().to_json();
            if (!team)
                return std::unexpected(std::move(team.error()));
            if (auto hashed = hash_json(hash, *team); !hashed)
                return std::unexpected(std::move(hashed.error()));
            if (entity->entity_type() == EntityType::Projectile) {
                auto projectile = as<Projectile>(entity);
                if (!projectile)
                    return std::unexpected(
                        StarException("Replay found a projectile with the wrong runtime type"));
                auto state = projectile->snapshot_net_state();
                if (!state)
                    return std::unexpected(std::move(state.error()));
                hash.blob(state->first);
                hash.scalar(state->second);
            } else if (entity->entity_type() == EntityType::PlantDrop) {
                auto drop = as<PlantDrop>(entity);
                if (!drop)
                    return std::unexpected(
                        StarException("Replay found a plant drop with the wrong runtime type"));
                auto state = drop->snapshot_net_state();
                if (!state)
                    return std::unexpected(std::move(state.error()));
                hash.blob(state->first);
                hash.scalar(state->second);
            } else {
                auto stored = (*factory)->disk_store_entity(entity);
                if (!stored)
                    return std::unexpected(std::move(stored.error()));
                if (auto hashed = hash_json(hash, *stored); !hashed)
                    return std::unexpected(std::move(hashed.error()));
            }
            add(String(Star::format("entities.{}", id)), hash);
        }
    }
    return {};
}

}  // namespace replay_detail

class WorldReplayRecording {
public:
    static constexpr std::uint32_t VERSION = WORLD_REPLAY_FORMAT_VERSION;

    [[nodiscard]] std::uint32_t format_version() const noexcept {
        return formatVersion_;
    }
    [[nodiscard]] WorldReplayContentIdentity const& content_identity() const noexcept {
        return content_;
    }
    [[nodiscard]] WorldReplayInitialState const& initial_state() const noexcept {
        return initial_;
    }
    [[nodiscard]] std::vector<WorldReplayStep> const& steps() const noexcept {
        return steps_;
    }
    [[nodiscard]] std::vector<WorldReplayStep>& steps() noexcept {
        return steps_;
    }
    [[nodiscard]] std::size_t event_count() const noexcept {
        return events_.size();
    }

    [[nodiscard]] ByteArray serialize() const;
    [[nodiscard]] std::expected<void, StarException> save(IODevice& device) const;
    [[nodiscard]] std::expected<void, StarException> save(String const& path) const;
    [[nodiscard]] static std::expected<WorldReplayRecording, StarException> load(IODevice& device);
    [[nodiscard]] static std::expected<WorldReplayRecording, StarException>
    load(String const& path);
    [[nodiscard]] static std::expected<WorldReplayRecording, StarException>
    parse(std::span<char const> data);
    [[nodiscard]] static std::expected<WorldReplayRecording, StarException>
    parse(std::span<std::byte const> data);
private:
    friend class WorldReplayRecorder;
    friend class WorldReplayPlayer;
    std::uint32_t formatVersion_ = VERSION;
    WorldReplayContentIdentity content_;
    WorldReplayInitialState initial_;
    std::vector<WorldReplayEvent> events_;
    std::vector<WorldReplayStep> steps_;
};

namespace replay_detail {

inline constexpr std::array<char, 8> REPLAY_MAGIC{'A', 'B', 'R', 'E', 'P', 'L', 'A', 'Y'};

}  // namespace replay_detail

inline ByteArray WorldReplayRecording::serialize() const {
    replay_detail::ReplayWriter writer;
    writer.raw(std::span<char const>(replay_detail::REPLAY_MAGIC.data(),
                                     replay_detail::REPLAY_MAGIC.size()));
    writer.u32(formatVersion_);
    writer.u64(content_.publication);
    writer.raw(std::span<char const>(reinterpret_cast<char const*>(content_.digest.data()),
                                     content_.digest.size()));
    replay_detail::write_initial_state(writer, initial_);
    writer.u32(static_cast<std::uint32_t>(steps_.size()));
    for (auto const& step : steps_)
        replay_detail::write_step(writer, step);
    writer.u32(static_cast<std::uint32_t>(events_.size()));
    for (auto const& event : events_)
        replay_detail::write_event(writer, event);
    return writer.take();
}

inline std::expected<WorldReplayRecording, StarException>
WorldReplayRecording::parse(std::span<char const> data) {
    replay_detail::ReplayReader reader{data};
    auto magic = reader.take(replay_detail::REPLAY_MAGIC.size());
    if (!magic)
        return std::unexpected(std::move(magic.error()));
    if (!std::equal(magic->begin(), magic->end(), replay_detail::REPLAY_MAGIC.begin()))
        return std::unexpected(StarException("World replay has an invalid header"));
    auto version = reader.u32();
    if (!version)
        return std::unexpected(std::move(version.error()));
    if (*version != WORLD_REPLAY_FORMAT_VERSION)
        return std::unexpected(
            StarException(Star::format("Unsupported world replay version {} (expected {})",
                                       *version, WORLD_REPLAY_FORMAT_VERSION)));
    WorldReplayRecording recording;
    recording.formatVersion_ = *version;
    auto publication = reader.u64();
    if (!publication)
        return std::unexpected(std::move(publication.error()));
    recording.content_.publication = *publication;
    auto digest = reader.take(recording.content_.digest.size());
    if (!digest)
        return std::unexpected(std::move(digest.error()));
    for (std::size_t i = 0; i < recording.content_.digest.size(); ++i)
        recording.content_.digest[i] = static_cast<std::uint8_t>((*digest)[i]);
    auto initial = replay_detail::read_initial_state(reader);
    if (!initial)
        return std::unexpected(std::move(initial.error()));
    recording.initial_ = std::move(*initial);
    auto stepCount = reader.u32();
    if (!stepCount)
        return std::unexpected(std::move(stepCount.error()));
    if (*stepCount > 1000000u || *stepCount > reader.count(12))
        return std::unexpected(StarException("World replay has an invalid step count"));
    recording.steps_.reserve(*stepCount);
    for (std::uint32_t i = 0; i < *stepCount; ++i) {
        auto step = replay_detail::read_step(reader);
        if (!step)
            return std::unexpected(std::move(step.error()));
        recording.steps_.push_back(std::move(*step));
    }
    auto eventCount = reader.u32();
    if (!eventCount)
        return std::unexpected(std::move(eventCount.error()));
    if (*eventCount > 1000000u || *eventCount > reader.remaining())
        return std::unexpected(StarException("World replay has an invalid event count"));
    recording.events_.reserve(*eventCount);
    std::size_t nextStepIndex = 0;
    for (std::uint32_t i = 0; i < *eventCount; ++i) {
        auto event = replay_detail::read_event(reader, recording.steps_, nextStepIndex);
        if (!event)
            return std::unexpected(std::move(event.error()));
        recording.events_.push_back(std::move(*event));
    }
    if (nextStepIndex != recording.steps_.size())
        return std::unexpected(StarException("World replay has unreferenced update steps"));
    if (auto ended = reader.end(); !ended)
        return std::unexpected(std::move(ended.error()));
    return recording;
}

inline std::expected<WorldReplayRecording, StarException>
WorldReplayRecording::parse(std::span<std::byte const> data) {
    return parse(std::span<char const>(reinterpret_cast<char const*>(data.data()), data.size()));
}

inline std::expected<void, StarException> WorldReplayRecording::save(IODevice& device) const {
    if (!device.is_writable())
        return std::unexpected(StarException("World replay destination is not writable"));
    auto bytes = serialize();
    if (auto written = device.write_full(bytes.span()); !written)
        return written;
    return device.sync();
}

inline std::expected<void, StarException> WorldReplayRecording::save(String const& path) const {
    auto bytes = serialize();
    return File::overwrite_file_with_rename(bytes, path);
}

inline std::expected<WorldReplayRecording, StarException>
WorldReplayRecording::load(IODevice& device) {
    if (!device.is_readable())
        return std::unexpected(StarException("World replay source is not readable"));
    auto position = device.pos();
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto size = device.size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (*position < 0 || *size < *position)
        return std::unexpected(StarException("World replay source has an invalid position"));
    auto length = static_cast<std::uint64_t>(*size - *position);
    if (length > (std::uint64_t{1} << 31))
        return std::unexpected(StarException("World replay source is too large"));
    ByteArray bytes(static_cast<std::size_t>(length), '\0');
    if (auto read = device.read_full(bytes.span()); !read)
        return std::unexpected(std::move(read.error()));
    return parse(std::span<char const>(bytes.span().data(), bytes.size()));
}

inline std::expected<WorldReplayRecording, StarException>
WorldReplayRecording::load(String const& path) {
    auto file = File::open(path, IOMode::Read);
    if (!file)
        return std::unexpected(std::move(file.error()));
    return load(**file);
}

struct WorldReplayBorrow {
    explicit WorldReplayBorrow(WorldServer& world) : value(world) {}
    WorldReplayBorrow(WorldReplayBorrow const&) = default;
    WorldReplayBorrow(WorldReplayBorrow&&) noexcept = default;
    WorldServer& value;
    WorldServer* operator->() const noexcept {
        return std::addressof(value);
    }
    WorldServer& operator*() const noexcept {
        return value;
    }
    WorldServer& get() const noexcept {
        return value;
    }
};

struct RootReplayBorrow {
    explicit RootReplayBorrow(Root& root) : value(root) {}
    RootReplayBorrow(RootReplayBorrow const&) = default;
    RootReplayBorrow(RootReplayBorrow&&) noexcept = default;
    Root& value;
    Root* operator->() const noexcept {
        return std::addressof(value);
    }
    Root& operator*() const noexcept {
        return value;
    }
    Root& get() const noexcept {
        return value;
    }
};

class WorldReplayRecorder {
public:
    explicit WorldReplayRecorder(WorldServer& world) : world_(world) {}
    WorldReplayRecorder(WorldReplayRecorder const&) = delete;
    WorldReplayRecorder& operator=(WorldReplayRecorder const&) = delete;
    WorldReplayRecorder(WorldReplayRecorder&&) noexcept = default;
    WorldReplayRecorder& operator=(WorldReplayRecorder&&) noexcept = delete;

    [[nodiscard]] static std::expected<WorldReplayRecorder, StarException>
    attach(WorldServer& world);
    [[nodiscard]] std::expected<void, StarException> update(float dt);
    [[nodiscard]] std::expected<void, StarException>
    handle_incoming_packets(ConnectionId clientId, List<std::shared_ptr<Packet>> const& packets);
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
    get_outgoing_packets(ConnectionId clientId);
    [[nodiscard]] std::expected<bool, StarException>
    add_client(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
               bool isAdmin = false, NetCompatibilityRules netRules = {},
               ClientSubWorldId subWorldId = MAIN_CLIENT_WORLD_ID);
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
    remove_client(ConnectionId clientId);
    [[nodiscard]] std::expected<void, StarException> set_fidelity(WorldServerFidelity fidelity);
    void set_spawning_enabled(bool spawningEnabled);
    void set_pause(bool pause);
    void set_world_id(String worldId);
    [[nodiscard]] std::expected<void, StarException> generate_region(RectI const& region);
    [[nodiscard]] std::expected<bool, StarException> signal_region(RectI const& region);
    [[nodiscard]] std::expected<void, StarException> sync();
    [[nodiscard]] std::expected<void, StarException> capture_external();
    [[nodiscard]] std::expected<void, StarException> capture_external(WorldServer const& world);
    [[nodiscard]] std::expected<WorldReplayRecording, StarException> finish() &&;
private:
    WorldReplayBorrow world_;
    WorldReplayContentIdentity content_;
    WorldReplayInitialState initial_;
    std::vector<WorldReplayEvent> events_;
    std::vector<WorldReplayStep> steps_;
    bool finished_ = false;
    bool broken_ = false;
};

namespace replay_detail {

struct PhaseObserverScope {
    SimulationExecutor::PhaseObserver previous;
    explicit PhaseObserverScope(SimulationExecutor::PhaseObserver observer)
        : previous(std::exchange(SimulationExecutor::phase_observer(), std::move(observer))) {}
    ~PhaseObserverScope() {
        SimulationExecutor::phase_observer() = std::move(previous);
    }
    PhaseObserverScope(PhaseObserverScope const&) = delete;
    PhaseObserverScope& operator=(PhaseObserverScope const&) = delete;
};

}  // namespace replay_detail

inline std::expected<WorldReplayRecorder, StarException>
WorldReplayRecorder::attach(WorldServer& world) {
    if (auto valid = replay_detail::validate_representable(world); !valid)
        return std::unexpected(std::move(valid.error()));
    auto chunks = world.read_chunks();
    if (!chunks)
        return std::unexpected(std::move(chunks.error()));
    auto content = replay_detail::capture_content_identity(world.root());
    if (!content)
        return std::unexpected(std::move(content.error()));
    WorldReplayRecorder recorder(world);
    recorder.content_ = *content;
    recorder.initial_.chunks = std::move(*chunks);
    auto runtime = replay_detail::capture_runtime(world);
    if (!runtime)
        return std::unexpected(std::move(runtime.error()));
    recorder.initial_.runtime = std::move(*runtime);
    if (auto fields = replay_detail::capture_fields(world, recorder.initial_.fields); !fields)
        return std::unexpected(std::move(fields.error()));
    recorder.initial_.digest = replay_detail::fold_fields(recorder.initial_.fields);
    return recorder;
}

inline std::expected<void, StarException> WorldReplayRecorder::update(float dt) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    std::vector<WorldReplayPhaseDigest> phases;
    std::optional<StarException> observationError;
    TickTrace lastTrace{};
    bool sawPhase = false;
    std::optional<StarException> updateError;
    {
        replay_detail::PhaseObserverScope scope([&](TickTrace const& trace, TickPhase phase) {
            lastTrace = trace;
            sawPhase = true;
            std::vector<WorldReplayFieldDigest> fields;
            auto captured = replay_detail::capture_fields(*world_, fields);
            if (!captured) {
                if (!observationError)
                    observationError = std::move(captured.error());
                return;
            }
            phases.push_back(replay_detail::make_phase_digest(phase, std::move(fields)));
        });
        if (auto updated = world_->update(dt); !updated)
            updateError = std::move(updated.error());
    }
    if (observationError) {
        broken_ = true;
        return std::unexpected(std::move(*observationError));
    }
    WorldReplayStep step;
    step.step = world_->current_step();
    step.dt = dt;
    if (sawPhase) {
        step.executed = lastTrace.executed;
        step.interrupted = lastTrace.interrupted;
        step.failedPhase = lastTrace.failed;
    }
    auto last = world_->last_tick();
    if (last.step == step.step && sawPhase) {
        step.executed = last.executed;
        step.interrupted = last.interrupted;
        step.failedPhase = last.failed;
    }
    step.phases = std::move(phases);
    if (updateError)
        step.error = String(updateError->what());
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::Update;
    event.stepIndex = steps_.size();
    event.dt = dt;
    steps_.push_back(std::move(step));
    events_.push_back(std::move(event));
    if (updateError)
        return std::unexpected(std::move(*updateError));
    return {};
}

inline std::expected<void, StarException>
WorldReplayRecorder::handle_incoming_packets(ConnectionId clientId,
                                             List<std::shared_ptr<Packet>> const& packets) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto encoded = replay_detail::encode_packets(packets);
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    auto result = world_->handle_incoming_packets(clientId, packets);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::IncomingPackets;
    event.client = clientId;
    event.packets = std::move(*encoded);
    if (!result) {
        event.expectedBool = false;
        event.expectedError = String(result.error().what());
    } else {
        event.expectedBool = true;
    }
    events_.push_back(std::move(event));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

inline std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldReplayRecorder::get_outgoing_packets(ConnectionId clientId) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto result = world_->get_outgoing_packets(clientId);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::OutgoingPackets;
    event.client = clientId;
    if (!result) {
        event.expectedBool = false;
        event.expectedError = String(result.error().what());
    } else {
        auto encoded = replay_detail::encode_packets(*result);
        if (!encoded) {
            broken_ = true;
            return std::unexpected(std::move(encoded.error()));
        }
        event.expectedBool = true;
        event.packets = std::move(*encoded);
    }
    events_.push_back(std::move(event));
    return result;
}

inline std::expected<bool, StarException>
WorldReplayRecorder::add_client(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
                                bool isAdmin, NetCompatibilityRules netRules,
                                ClientSubWorldId subWorldId) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto result = world_->add_client(clientId, spawnTarget, isLocal, isAdmin, netRules, subWorldId);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::AddClient;
    event.client = clientId;
    event.spawnTarget = spawnTarget;
    event.isLocal = isLocal;
    event.isAdmin = isAdmin;
    event.rules = netRules;
    event.subWorld = subWorldId;
    if (!result) {
        event.expectedBool = false;
        event.expectedError = String(result.error().what());
    } else {
        event.expectedBool = *result;
    }
    events_.push_back(std::move(event));
    return result;
}

inline std::expected<List<std::shared_ptr<Packet>>, StarException>
WorldReplayRecorder::remove_client(ConnectionId clientId) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto result = world_->remove_client(clientId);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::RemoveClient;
    event.client = clientId;
    if (!result) {
        event.expectedBool = false;
        event.expectedError = String(result.error().what());
    } else {
        auto encoded = replay_detail::encode_packets(*result);
        if (!encoded) {
            broken_ = true;
            return std::unexpected(std::move(encoded.error()));
        }
        event.expectedBool = true;
        event.packets = std::move(*encoded);
    }
    events_.push_back(std::move(event));
    return result;
}

inline std::expected<void, StarException>
WorldReplayRecorder::set_fidelity(WorldServerFidelity fidelity) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto result = world_->set_fidelity(fidelity);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::SetFidelity;
    event.fidelity = fidelity;
    if (!result)
        event.expectedError = String(result.error().what());
    events_.push_back(std::move(event));
    return result;
}

inline void WorldReplayRecorder::set_spawning_enabled(bool spawningEnabled) {
    if (finished_ || broken_)
        return;
    world_->set_spawning_enabled(spawningEnabled);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::SetSpawningEnabled;
    event.flag = spawningEnabled;
    events_.push_back(std::move(event));
}

inline void WorldReplayRecorder::set_pause(bool pause) {
    if (finished_ || broken_)
        return;
    world_->set_pause(pause);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::SetPause;
    event.flag = pause;
    events_.push_back(std::move(event));
}

inline void WorldReplayRecorder::set_world_id(String worldId) {
    if (finished_ || broken_)
        return;
    world_->set_world_id(worldId);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::SetWorldId;
    event.text = std::move(worldId);
    events_.push_back(std::move(event));
}

inline std::expected<void, StarException>
WorldReplayRecorder::generate_region(RectI const& region) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto result = world_->generate_region(region);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::GenerateRegion;
    event.region = region;
    if (!result)
        event.expectedError = String(result.error().what());
    events_.push_back(std::move(event));
    return result;
}

inline std::expected<bool, StarException> WorldReplayRecorder::signal_region(RectI const& region) {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto result = world_->signal_region(region);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::SignalRegion;
    event.region = region;
    if (!result) {
        event.expectedBool = false;
        event.expectedError = String(result.error().what());
    } else {
        event.expectedBool = *result;
    }
    events_.push_back(std::move(event));
    return result;
}

inline std::expected<void, StarException> WorldReplayRecorder::sync() {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    auto result = world_->sync();
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::Sync;
    if (!result)
        event.expectedError = String(result.error().what());
    events_.push_back(std::move(event));
    return result;
}

inline std::expected<void, StarException>
WorldReplayRecorder::capture_external(WorldServer const& world) {
    if (&world != &world_.get())
        return std::unexpected(
            StarException("World replay external checkpoint belongs to another world"));
    return capture_external();
}

inline std::expected<void, StarException> WorldReplayRecorder::capture_external() {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    if (!steps_.empty())
        return std::unexpected(StarException(
            "World replay external checkpoints are only representable before simulation ticks"));
    if (auto valid = replay_detail::validate_representable(*world_); !valid)
        return std::unexpected(std::move(valid.error()));
    auto checkpoint = std::make_shared<WorldReplayInitialState>();
    auto chunks = world_->read_chunks();
    if (!chunks)
        return std::unexpected(std::move(chunks.error()));
    checkpoint->chunks = std::move(*chunks);
    auto runtime = replay_detail::capture_runtime(*world_);
    if (!runtime)
        return std::unexpected(std::move(runtime.error()));
    checkpoint->runtime = std::move(*runtime);
    if (auto fields = replay_detail::capture_fields(*world_, checkpoint->fields); !fields)
        return std::unexpected(std::move(fields.error()));
    checkpoint->digest = replay_detail::fold_fields(checkpoint->fields);
    WorldReplayEvent event;
    event.kind = WorldReplayInputKind::ExternalCommit;
    event.checkpoint = std::move(checkpoint);
    events_.push_back(std::move(event));
    return {};
}

inline std::expected<WorldReplayRecording, StarException> WorldReplayRecorder::finish() && {
    if (finished_ || broken_)
        return std::unexpected(StarException("World replay recorder is not active"));
    WorldReplayRecording recording;
    recording.formatVersion_ = WORLD_REPLAY_FORMAT_VERSION;
    recording.content_ = content_;
    recording.initial_ = std::move(initial_);
    recording.events_ = std::move(events_);
    recording.steps_ = std::move(steps_);
    finished_ = true;
    return recording;
}

class WorldReplayPlayer {
public:
    WorldReplayPlayer(WorldReplayPlayer const&) = delete;
    WorldReplayPlayer& operator=(WorldReplayPlayer const&) = delete;
    WorldReplayPlayer(WorldReplayPlayer&& other) noexcept;
    WorldReplayPlayer& operator=(WorldReplayPlayer&&) = delete;
    ~WorldReplayPlayer();

    [[nodiscard]] static std::expected<WorldReplayPlayer, StarException>
    create(Root& root, WorldReplayRecording const& recording);
    [[nodiscard]] std::expected<WorldReplayResult, StarException> run();
    [[nodiscard]] std::shared_ptr<WorldServer> const& world() const noexcept {
        return world_;
    }
    void close();
private:
    WorldReplayPlayer(Root& root, WorldReplayRecording recording)
        : root_(root),
          recording_(std::move(recording)) {}
    RootReplayBorrow root_;
    WorldReplayRecording recording_;
    std::shared_ptr<WorldServer> world_;
    std::optional<RandomSourceState> restoreGameplayRandom_;
    std::optional<RandomSourceState> restorePresentationRandom_;
};

inline WorldReplayPlayer::WorldReplayPlayer(WorldReplayPlayer&& other) noexcept
    : root_(other.root_),
      recording_(std::move(other.recording_)),
      world_(std::move(other.world_)),
      restoreGameplayRandom_(std::exchange(other.restoreGameplayRandom_, std::nullopt)),
      restorePresentationRandom_(std::exchange(other.restorePresentationRandom_, std::nullopt)) {}

inline WorldReplayPlayer::~WorldReplayPlayer() {
    close();
}

inline void WorldReplayPlayer::close() {
    if (world_) {
        (void)world_->close();
        world_.reset();
    }
    if (restoreGameplayRandom_) {
        root_->random().restore_state(*restoreGameplayRandom_);
        restoreGameplayRandom_.reset();
    }
    if (restorePresentationRandom_) {
        root_->presentation_random().restore_state(*restorePresentationRandom_);
        restorePresentationRandom_.reset();
    }
}

inline std::expected<WorldReplayPlayer, StarException>
WorldReplayPlayer::create(Root& root, WorldReplayRecording const& recording) {
    if (recording.formatVersion_ != WORLD_REPLAY_FORMAT_VERSION)
        return std::unexpected(StarException("World replay has an unsupported format version"));
    auto const savedGameplayRandom = root.random().capture_state();
    auto const savedPresentationRandom = root.presentation_random().capture_state();
    auto restoreRootRandom = [&] {
        root.random().restore_state(savedGameplayRandom);
        root.presentation_random().restore_state(savedPresentationRandom);
    };
    auto content = replay_detail::capture_content_identity(root);
    if (!content) {
        restoreRootRandom();
        return std::unexpected(std::move(content.error()));
    }
    if (*content != recording.content_) {
        restoreRootRandom();
        return std::unexpected(
            StarException(Star::format("World replay content identity mismatch (expected "
                                       "publication {}, digest differs)",
                                       recording.content_.publication)));
    }
    auto world = WorldServer::create(root, recording.initial_.chunks);
    if (!world) {
        restoreRootRandom();
        return std::unexpected(std::move(world.error()));
    }
    auto fail = [&](StarException error) -> std::unexpected<StarException> {
        (void)(*world)->close();
        restoreRootRandom();
        return std::unexpected(std::move(error));
    };
    if (auto restored = replay_detail::restore_runtime(**world, recording.initial_.runtime);
        !restored)
        return fail(std::move(restored.error()));
    std::vector<WorldReplayFieldDigest> fields;
    if (auto captured = replay_detail::capture_fields(**world, fields); !captured)
        return fail(std::move(captured.error()));
    if (auto difference =
            replay_detail::compare_fields(recording.initial_.fields, fields, "initial");
        difference.differs)
        return fail(StarException(difference.diagnostic.utf8()));
    auto digest = replay_detail::fold_fields(fields);
    if (digest != recording.initial_.digest)
        return fail(StarException(
            Star::format("World replay initial digest mismatch expected 0x{:x} actual 0x{:x}",
                         recording.initial_.digest, digest)));
    WorldReplayPlayer player(root, recording);
    player.restoreGameplayRandom_ = savedGameplayRandom;
    player.restorePresentationRandom_ = savedPresentationRandom;
    player.world_ = std::move(*world);
    return player;
}

namespace replay_detail {

inline WorldReplayResult& divergence(WorldReplayResult& result, std::optional<std::uint64_t> tick,
                                     std::optional<TickPhase> phase, String field,
                                     String diagnostic) {
    result.matched = false;
    result.tick = tick;
    result.phase = phase;
    result.field = std::move(field);
    if (tick && phase)
        result.diagnostic = String(
            Star::format("tick {}, phase {}: {}", *tick, unsigned(*phase), diagnostic.utf8()));
    else
        result.diagnostic = std::move(diagnostic);
    return result;
}

[[nodiscard]] inline std::expected<bool, StarException>
compare_packets(List<std::shared_ptr<Packet>> const& actual, std::vector<ByteArray> const& expected,
                std::size_t eventIndex, WorldReplayResult& result) {
    auto encoded = encode_packets(actual);
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    if (encoded->size() != expected.size()) {
        divergence(result, std::nullopt, std::nullopt,
                   String(Star::format("event.{}.packets", eventIndex)),
                   String(Star::format("packet count expected {} actual {}", expected.size(),
                                       encoded->size())));
        return false;
    }
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if ((*encoded)[i] != expected[i]) {
            auto offset = (*encoded)[i].mismatch_index(expected[i]);
            divergence(result, std::nullopt, std::nullopt,
                       String(Star::format("event.{}.packet.{}", eventIndex, i)),
                       String(
                           Star::format("packet bytes differ at offset {} (expected {} actual {})",
                                        offset, expected[i].size(), (*encoded)[i].size())));
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline std::expected<bool, StarException>
compare_operation(bool hasError, String const& error, bool hasExpectedError,
                  std::optional<String> const& expectedError, bool actualBool, bool expectedBool,
                  bool compareBool, std::size_t eventIndex, WorldReplayResult& result) {
    if (hasExpectedError) {
        if (!hasError) {
            divergence(result, std::nullopt, std::nullopt,
                       String(Star::format("event.{}.error", eventIndex)),
                       String(Star::format("expected failure '{}' but replay succeeded",
                                           expectedError->utf8())));
            return false;
        }
        if (error != *expectedError) {
            divergence(result, std::nullopt, std::nullopt,
                       String(Star::format("event.{}.error", eventIndex)),
                       String(Star::format("failure text expected '{}' actual '{}'",
                                           expectedError->utf8(), error.utf8())));
            return false;
        }
        return true;
    }
    if (hasError) {
        divergence(result, std::nullopt, std::nullopt,
                   String(Star::format("event.{}.error", eventIndex)),
                   String(Star::format("unexpected replay failure '{}'", error.utf8())));
        return false;
    }
    if (compareBool && actualBool != expectedBool) {
        divergence(result, std::nullopt, std::nullopt,
                   String(Star::format("event.{}.result", eventIndex)),
                   String(Star::format("result expected {} actual {}",
                                       expectedBool ? "true" : "false",
                                       actualBool ? "true" : "false")));
        return false;
    }
    return true;
}

}  // namespace replay_detail

inline std::expected<WorldReplayResult, StarException> WorldReplayPlayer::run() {
    if (!world_)
        return std::unexpected(StarException("World replay player has no world"));
    WorldReplayResult result;
    result.stepsExpected = recording_.steps_.size();
    std::size_t nextStep = 0;
    for (std::size_t eventIndex = 0; eventIndex < recording_.events_.size(); ++eventIndex) {
        auto const& event = recording_.events_[eventIndex];
        switch (event.kind) {
            case WorldReplayInputKind::Update:
                {
                    auto const& expectedStep = recording_.steps_[event.stepIndex];
                    std::vector<WorldReplayPhaseDigest> actualPhases;
                    std::optional<StarException> observationError;
                    std::optional<StarException> updateError;
                    bool sawPhase = false;
                    {
                        replay_detail::PhaseObserverScope scope(
                            [&](TickTrace const&, TickPhase phase) {
                                sawPhase = true;
                                std::vector<WorldReplayFieldDigest> fields;
                                auto captured = replay_detail::capture_fields(*world_, fields);
                                if (!captured) {
                                    if (!observationError)
                                        observationError = std::move(captured.error());
                                    return;
                                }
                                actualPhases.push_back(
                                    replay_detail::make_phase_digest(phase, std::move(fields)));
                            });
                        if (auto updated = world_->update(expectedStep.dt); !updated)
                            updateError = std::move(updated.error());
                    }
                    if (observationError)
                        return std::unexpected(std::move(*observationError));
                    if (world_->current_step() != expectedStep.step) {
                        return replay_detail::
                            divergence(result, expectedStep.step, std::nullopt,
                                       String("clock.step"),
                                       String(Star::format("step expected {} actual {}",
                                                           expectedStep.step,
                                                           world_->current_step())));
                    }
                    if (actualPhases.size() != expectedStep.phases.size()) {
                        return replay_detail::
                            divergence(result, expectedStep.step, std::nullopt, String("phases"),
                                       String(Star::format("phase count expected {} actual {}",
                                                           expectedStep.phases.size(),
                                                           actualPhases.size())));
                    }
                    for (std::size_t i = 0; i < expectedStep.phases.size(); ++i) {
                        auto const& expectedPhase = expectedStep.phases[i];
                        auto const& actualPhase = actualPhases[i];
                        if (expectedPhase.phase != actualPhase.phase) {
                            return replay_detail::
                                divergence(result, expectedStep.step, expectedPhase.phase,
                                           String(Star::format("phase.{}", i)),
                                           String(Star::format("phase expected {} actual {}",
                                                               static_cast<unsigned>(
                                                                   expectedPhase.phase),
                                                               static_cast<unsigned>(
                                                                   actualPhase.phase))));
                        }
                        if (expectedPhase.digest != actualPhase.digest) {
                            auto difference =
                                replay_detail::compare_fields(expectedPhase.fields,
                                                              actualPhase.fields, String());
                            if (difference.differs) {
                                auto out =
                                    replay_detail::divergence(result, expectedStep.step,
                                                              expectedPhase.phase,
                                                              std::move(difference.field),
                                                              std::move(difference.diagnostic));
                                out.expectedDigest = difference.expected;
                                out.actualDigest = difference.actual;
                                return out;
                            }
                            auto out =
                                replay_detail::divergence(result, expectedStep.step,
                                                          expectedPhase.phase,
                                                          String("phaseDigest"),
                                                          String(
                                                              Star::format("phase digest expected "
                                                                           "0x{:x} actual 0x{:x}",
                                                                           expectedPhase.digest,
                                                                           actualPhase.digest)));
                            out.expectedDigest = expectedPhase.digest;
                            out.actualDigest = actualPhase.digest;
                            return out;
                        }
                    }
                    bool hasActualError = updateError.has_value();
                    String actualError = hasActualError ? String(updateError->what()) : String();
                    if (bool hasExpectedError = expectedStep.error.has_value();
                        hasExpectedError != hasActualError) {
                        return replay_detail::
                            divergence(result, expectedStep.step, expectedStep.failedPhase,
                                       String("error"),
                                       hasExpectedError
                                           ? String(Star::format("expected failure '{}' but replay "
                                                                 "succeeded",
                                                                 expectedStep.error->utf8()))
                                           : String(Star::format("unexpected replay failure '{}'",
                                                                 actualError.utf8())));
                    }
                    if (hasActualError && actualError != *expectedStep.error) {
                        return replay_detail::
                            divergence(result, expectedStep.step, expectedStep.failedPhase,
                                       String("error"),
                                       String(Star::format("failure text expected '{}' actual '{}'",
                                                           expectedStep.error->utf8(),
                                                           actualError.utf8())));
                    }
                    if (sawPhase) {
                        auto trace = world_->last_tick();
                        if (trace.step == expectedStep.step &&
                            (trace.executed != expectedStep.executed ||
                             trace.interrupted != expectedStep.interrupted ||
                             trace.failed != expectedStep.failedPhase)) {
                            return replay_detail::
                                divergence(result, expectedStep.step, expectedStep.failedPhase,
                                           String("phaseOutcome"),
                                           String(Star::format("phase outcome expected executed={} "
                                                               "interrupted={} failed={} "
                                                               "actual executed={} interrupted={} "
                                                               "failed={}",
                                                               expectedStep.executed,
                                                               expectedStep.interrupted,
                                                               expectedStep.failedPhase
                                                                   ? static_cast<int>(
                                                                         *expectedStep.failedPhase)
                                                                   : -1,
                                                               trace.executed, trace.interrupted,
                                                               trace.failed
                                                                   ? static_cast<int>(*trace.failed)
                                                                   : -1)));
                        }
                    }
                    ++nextStep;
                    ++result.stepsReplayed;
                    break;
                }
            case WorldReplayInputKind::IncomingPackets:
                {
                    auto packets = replay_detail::decode_packets(event.packets);
                    if (!packets)
                        return std::unexpected(std::move(packets.error()));
                    auto handled = world_->handle_incoming_packets(event.client, *packets);
                    bool hasError = !handled.has_value();
                    String error = hasError ? String(handled.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError, false,
                                                          event.expectedBool, false, eventIndex,
                                                          result))
                        return result;
                    break;
                }
            case WorldReplayInputKind::OutgoingPackets:
                {
                    auto outgoing = world_->get_outgoing_packets(event.client);
                    bool hasError = !outgoing.has_value();
                    String error = hasError ? String(outgoing.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError, !hasError,
                                                          event.expectedBool, false, eventIndex,
                                                          result))
                        return result;
                    if (!hasError) {
                        auto compared = replay_detail::compare_packets(*outgoing, event.packets,
                                                                       eventIndex, result);
                        if (!compared)
                            return std::unexpected(std::move(compared.error()));
                        if (!*compared)
                            return result;
                    }
                    break;
                }
            case WorldReplayInputKind::AddClient:
                {
                    auto added = world_->add_client(event.client, event.spawnTarget, event.isLocal,
                                                    event.isAdmin, event.rules, event.subWorld);
                    bool hasError = !added.has_value();
                    String error = hasError ? String(added.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError, !hasError && *added,
                                                          event.expectedBool, true, eventIndex,
                                                          result))
                        return result;
                    break;
                }
            case WorldReplayInputKind::RemoveClient:
                {
                    auto removed = world_->remove_client(event.client);
                    bool hasError = !removed.has_value();
                    String error = hasError ? String(removed.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError, !hasError,
                                                          event.expectedBool, false, eventIndex,
                                                          result))
                        return result;
                    if (!hasError) {
                        auto compared = replay_detail::compare_packets(*removed, event.packets,
                                                                       eventIndex, result);
                        if (!compared)
                            return std::unexpected(std::move(compared.error()));
                        if (!*compared)
                            return result;
                    }
                    break;
                }
            case WorldReplayInputKind::SetFidelity:
                {
                    auto fidelity = world_->set_fidelity(event.fidelity);
                    bool hasError = !fidelity.has_value();
                    String error = hasError ? String(fidelity.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError, false, true, false,
                                                          eventIndex, result))
                        return result;
                    break;
                }
            case WorldReplayInputKind::SetSpawningEnabled:
                world_->set_spawning_enabled(event.flag);
                break;
            case WorldReplayInputKind::SetPause:
                world_->set_pause(event.flag);
                break;
            case WorldReplayInputKind::SetWorldId:
                world_->set_world_id(event.text);
                break;
            case WorldReplayInputKind::GenerateRegion:
                {
                    auto generated = world_->generate_region(event.region);
                    bool hasError = !generated.has_value();
                    String error = hasError ? String(generated.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError, false, true, false,
                                                          eventIndex, result))
                        return result;
                    break;
                }
            case WorldReplayInputKind::SignalRegion:
                {
                    auto signaled = world_->signal_region(event.region);
                    bool hasError = !signaled.has_value();
                    String error = hasError ? String(signaled.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError,
                                                          !hasError && *signaled,
                                                          event.expectedBool, true, eventIndex,
                                                          result))
                        return result;
                    break;
                }
            case WorldReplayInputKind::Sync:
                {
                    auto synced = world_->sync();
                    bool hasError = !synced.has_value();
                    String error = hasError ? String(synced.error().what()) : String();
                    if (!replay_detail::compare_operation(hasError, error,
                                                          event.expectedError.has_value(),
                                                          event.expectedError, false, true, false,
                                                          eventIndex, result))
                        return result;
                    break;
                }
            case WorldReplayInputKind::ExternalCommit:
                {
                    if (!event.checkpoint)
                        return std::unexpected(
                            StarException("World replay external checkpoint is missing"));
                    auto const savedGameplay = root_->random().capture_state();
                    auto const savedPresentation = root_->presentation_random().capture_state();
                    auto replacement = WorldServer::create(*root_, event.checkpoint->chunks);
                    if (!replacement) {
                        root_->random().restore_state(savedGameplay);
                        root_->presentation_random().restore_state(savedPresentation);
                        return std::unexpected(std::move(replacement.error()));
                    }
                    auto fail = [&](StarException failure) -> std::unexpected<StarException> {
                        (void)(*replacement)->close();
                        root_->random().restore_state(savedGameplay);
                        root_->presentation_random().restore_state(savedPresentation);
                        return std::unexpected(std::move(failure));
                    };
                    if (auto restored = replay_detail::restore_runtime(**replacement,
                                                                       event.checkpoint->runtime);
                        !restored)
                        return fail(std::move(restored.error()));
                    std::vector<WorldReplayFieldDigest> fields;
                    if (auto captured = replay_detail::capture_fields(**replacement, fields);
                        !captured)
                        return fail(std::move(captured.error()));
                    auto prefix = String(Star::format("event.{}.initial", eventIndex));
                    if (auto difference =
                            replay_detail::compare_fields(event.checkpoint->fields, fields, prefix);
                        difference.differs) {
                        (void)(*replacement)->close();
                        auto out = replay_detail::divergence(result, std::nullopt, std::nullopt,
                                                             std::move(difference.field),
                                                             std::move(difference.diagnostic));
                        out.expectedDigest = difference.expected;
                        out.actualDigest = difference.actual;
                        return out;
                    }
                    if (auto digest = replay_detail::fold_fields(fields);
                        digest != event.checkpoint->digest) {
                        (void)(*replacement)->close();
                        auto out =
                            replay_detail::divergence(result, std::nullopt, std::nullopt,
                                                      String(Star::format("event.{}.initial.digest",
                                                                          eventIndex)),
                                                      String(Star::format("initial digest expected "
                                                                          "0x{:x} actual 0x{:x}",
                                                                          event.checkpoint->digest,
                                                                          digest)));
                        out.expectedDigest = event.checkpoint->digest;
                        out.actualDigest = digest;
                        return out;
                    }
                    (void)world_->close();
                    world_.reset();
                    world_ = std::move(*replacement);
                    root_->random().restore_state(
                        replay_detail::to_random_state(event.checkpoint->runtime.gameplayRandom));
                    root_->presentation_random().restore_state(replay_detail::to_random_state(
                        event.checkpoint->runtime.presentationRandom));
                    break;
                }
        }
    }
    if (nextStep != recording_.steps_.size())
        return std::unexpected(StarException("World replay did not execute every recorded step"));
    return result;
}

}  // namespace Star
