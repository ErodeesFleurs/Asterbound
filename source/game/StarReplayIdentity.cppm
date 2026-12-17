module;
import std;
import star.asset_source;
import star.assets;
import star.byte_array;
import star.configuration;
import star.content_runtime;
import star.format;
import star.json;
import star.list;
import star.root;
import star.sha256;
import star.string;

export module star.replay_identity;

export namespace Star {
// Offline only. The legacy handshake digest includes sizes but misses equal-length edits.
// Use logical names instead of absolute provider directories so recordings are portable.
[[nodiscard]] inline std::expected<ByteArray, StarException> replay_content_digest(Root& root) {
    auto binding = root.content().pin();
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = root.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto settings = (*config)->current_configuration().repr(0, true);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto paths = (*assets)->scan("");
    if (!paths)
        return std::unexpected(std::move(paths.error()));
    std::ranges::sort(*paths, {}, [](String const& path) { return std::string_view(path.utf8()); });
    Sha256Hasher hash;
    auto number = [&](std::uint64_t value) {
        if constexpr (std::endian::native == std::endian::big)
            value = std::byteswap(value);
        hash.push(std::bit_cast<std::array<char, 8>>(value));
    };
    auto text = [&](String const& value) {
        number(value.utf8().size());
        hash.push(value);
    };
    auto input = [&](AssetFingerprint::Input const& entry) {
        text(entry.path);
        hash.push(entry.metadata.bytes);
        hash.push(entry.payload.bytes);
        number(entry.size);
        number(entry.image);
    };
    text(*settings);
    number(paths->size());
    for (auto const& path : *paths) {
        auto fingerprint = (*assets)->fingerprint(path);
        if (!fingerprint)
            return std::unexpected(std::move(fingerprint.error()));
        if (!*fingerprint)
            return std::unexpected(StarException("Asset vanished while fingerprinting replay"));
        text(path);
        input((**fingerprint).primary);
        number((**fingerprint).patches.size());
        for (auto const& patch : (**fingerprint).patches)
            input(patch);
    }
    return hash.compute();
}
}  // namespace Star
