module;
import std;
import star.assets;
import star.asset_path;
import star.asset_source;
import star.bi_map;
import star.byte_array;
import star.format;
import star.file;
import star.image;
import star.json;
import star.list;
import star.string;

namespace Star {

// Compare the components of the effective fingerprint in place. A shared
// frozen index proves equality; across different indexes compare each changed
// input once, not once per patch target. Never use the length-based wire digest.
struct AssetChanges {
    std::vector<CaseInsensitiveString> paths;
    StringList membership;
    bool sources = false;
    bool permissions = false;

    [[nodiscard]] static std::expected<AssetChanges, StarException>
    between(Assets const& before, Assets const& after, StringList const& edited) {
        AssetChanges result;
        using Hints = std::unordered_set<CaseInsensitiveString, CaseInsensitiveStringHash,
                                         CaseInsensitiveStringCompare>;
        std::optional<Hints> hints;
        if (!edited.empty()) {
            hints.emplace().reserve(edited.size());
            for (auto const& path : edited) {
                auto name = std::string_view(path.utf8());
                if (!name.starts_with('/'))
                    return std::unexpected(
                        AssetException::format("Expected virtual asset path: '{}'", path));
                auto key = CaseInsensitiveString::create(AssetPath::split(path).basePath);
                if (!key)
                    return std::unexpected(std::move(key.error()));
                hints->insert(std::move(*key));
            }
        }
        // The two physical walks below already emit each folded key at most
        // once. Keep its indexed spelling and add only unmatched manual hints.
        auto appendHints = [&] {
            if (hints && !hints->empty()) {
                result.paths.reserve(result.paths.size() + hints->size());
                while (!hints->empty())
                    result.paths.push_back(std::move(hints->extract(hints->begin()).value()));
            }
        };

        result.permissions =
            before.settings_.allowRemoteAssets != after.settings_.allowRemoteAssets;
        if (std::addressof(before) == std::addressof(after)) {
            appendHints();
            return result;
        }
        result.sources = before.assetSources_ != after.assetSources_ ||
                         before.assetSourcePaths_.size() != after.assetSourcePaths_.size();

        // A single changed patch may be applied to many targets. Compare each
        // provider once, borrowing names from the two live generations.
        struct Provider {
            std::shared_ptr<AssetSource> current;
            std::unordered_set<std::string_view> changed;
        };
        std::unordered_map<std::shared_ptr<AssetSource>, Provider> providers;
        auto equalEntry = [](AssetSource::FileEntry const& a, AssetSource::FileEntry const& b) {
            if (a.index() != b.index())
                return false;
            if (a == b)
                return true;
            using Bytes = std::shared_ptr<AssetBlob const>;
            if (std::holds_alternative<Bytes>(a)) {
                auto const& left = *std::get<Bytes>(a);
                auto const& right = *std::get<Bytes>(b);
                // Independent lineages need not share the same interner.
                return left.hash == right.hash && left.bytes == right.bytes;
            }
            auto const& left = *std::get<std::shared_ptr<Image const>>(a);
            auto const& right = *std::get<std::shared_ptr<Image const>>(b);
            return left.size() == right.size() && left.pixel_format() == right.pixel_format() &&
                   std::ranges::equal(left.span(), right.span());
        };
        for (auto const& [path, previous] : before.assetSourcePaths_) {
            auto replacement = after.assetSourcePaths_.find_right_ref(path);
            if (!replacement) {
                result.sources = true;
                continue;
            }
            auto const& current = replacement->get();
            if (previous == current) {
                providers.try_emplace(previous, current);
                continue;
            }
            auto a = previous->snapshot_();
            auto b = current->snapshot_();
            using Files = std::reference_wrapper<AssetSource::Entries const>;
            auto oldMetadata = before.metadataHashes_.find(previous);
            auto newMetadata = after.metadataHashes_.find(current);
            if (!std::holds_alternative<Files>(a) || !std::holds_alternative<Files>(b) ||
                oldMetadata == before.metadataHashes_.end() ||
                newMetadata == after.metadataHashes_.end() ||
                oldMetadata->second != newMetadata->second ||
                previous->metadata() != current->metadata()) {
                // A new archive handle, even with identical extents, is not
                // proof of equal payloads. Live providers have no old bytes.
                // Invalidate their effective inputs without reading whole paks.
                result.sources = true;
                continue;
            }
            auto& provider = providers.try_emplace(previous, current).first->second;
            auto const& left = std::get<Files>(a).get();
            auto const& right = std::get<Files>(b).get();
            auto changed = [&](String const& name, Assets const& assets, auto const& source) {
                provider.changed.emplace(name.utf8());
                if (result.sources)
                    return;
                // sourceBytes can read a non-winning provider or an erased
                // path. Invalidate those reads without marking an unchanged
                // winner dirty merely because its shadow changed.
                auto key = CaseInsensitiveStringView::create(name);
                auto effective = key ? assets.files_.find(*key) : assets.files_.end();
                if (effective == assets.files_.end() || effective->second.source != source ||
                    effective->second.sourceName != name)
                    result.sources = true;
            };
            for (auto const& [name, data] : left) {
                auto found = right.find(name);
                if (found == right.end() || !equalEntry(data, found->second))
                    changed(name, before, previous);
            }
            for (auto const& [name, data] : right)
                if (!left.contains(name))
                    changed(name, after, current);
        }
        auto sameProvider = [&](auto const& previous, auto const& current, String const& path) {
            auto found = providers.find(previous);
            if (found == providers.end() || found->second.current != current)
                return false;
            auto const& changed = found->second.changed;
            if (changed.empty())
                return true;
            std::string_view name = path.utf8();
            auto separator = name.find_first_of(":?");
            return !changed.contains(name) &&
                   (separator == name.npos || !changed.contains(name.substr(0, separator)));
        };
        auto equivalent = [&](Assets::AssetFileDescriptor const& a,
                              Assets::AssetFileDescriptor const& b) {
            return a.sourceName == b.sourceName && sameProvider(a.source, b.source, a.sourceName) &&
                   std::ranges::equal(a.patchSources, b.patchSources,
                                      [&](auto const& x, auto const& y) {
                                          return x.first == y.first &&
                                                 sameProvider(x.second, y.second, x.first);
                                      });
        };
        for (auto const& [key, file] : before.files_) {
            auto found = after.files_.find(key);
            if (found == after.files_.end()) {
                result.membership.push_back(key.string());
            } else {
                if (key.string() != found->first.string()) {
                    result.membership.push_back(key.string());
                    result.membership.push_back(found->first.string());
                }
                if (equivalent(file, found->second))
                    continue;
            }
            if (hints)
                hints->erase(key);
            result.paths.push_back(key);
        }
        for (auto const& [key, file] : after.files_) {
            if (!before.files_.contains(key)) {
                if (hints)
                    hints->erase(key);
                result.paths.push_back(key);
                result.membership.push_back(key.string());
            }
        }
        appendHints();
        return result;
    }
};
}  // namespace Star

export module star.asset_changes;
export namespace Star {
using ::Star::AssetChanges;
}  // namespace Star
