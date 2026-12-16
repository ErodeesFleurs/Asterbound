module;

import star.json;
import star.data_stream;
import star.thread;
import std;
import star.string;
import star.list;
import star.map;
import star.lua;
import star.format;
import star.version;
import star.lua_root;
import star.resource_graph;

namespace Star {
class Assets;
class Root;
class ItemDatabase;

struct VersionedJsonExceptionTag {
    static constexpr std::string_view name() {
        return "VersionedJsonException";
    }
};
using VersionedJsonException = StarError<VersionedJsonExceptionTag, StarException>;
struct VersioningDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "VersioningDatabaseException";
    }
};
using VersioningDatabaseException = StarError<VersioningDatabaseExceptionTag, StarException>;

struct VersionedJson {
    static std::string_view const MAGIC;
    static std::size_t const MAGIC_STRING_SIZE;
    static VersionNumber const SUB_VERSIONING;

    // Writes and reads a binary file containing a versioned json with a magic
    // header marking it as a starbound versioned json file.  Writes using a
    // safe write/flush/swap.
    [[nodiscard]] static std::expected<VersionedJson, StarException>
    read_file(String const& filename);
    [[nodiscard]] static std::expected<void, StarException>
    write_file(VersionedJson const& versionedJson, String const& filename);

    // One body followed by its optional trailer. Entity sectors instead group
    // all bodies before all trailers; their stream operators remain body-only.
    [[nodiscard]] static std::expected<VersionedJson, StarException> read_record(DataStream& ds);
    [[nodiscard]] std::expected<void, StarException> write_record(DataStream& ds) const;
    [[nodiscard]] static std::expected<void, StarException>
    write_sub_versioning(DataStream& ds, VersionedJson const& versionedJson);
    [[nodiscard]] static std::expected<void, StarException>
    read_sub_versioning(DataStream& ds, VersionedJson& versionedJson);

    // Writes and reads a json containing a versioned json
    // This allows embedding versioned metadata within a file
    [[nodiscard]] static std::expected<VersionedJson, StarException> from_json(Json const& source);
    Json to_json() const;

    bool empty() const;

    // Returns a VersionedJsonException if the identifier does not match.
    [[nodiscard]] std::expected<void, StarException>
    expect_identifier(String const& expectedIdentifier) const;

    String identifier;
    VersionNumber version;
    Json content;
    StringMap<VersionNumber> subVersions;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, VersionedJson& versionedJson);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, VersionedJson const& versionedJson);

class VersioningDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<VersioningDatabase>, StarException>
    create(ResourceInputs<VersioningDatabase> const& inputs, Root& root);

    // Converts the given content Json to a VersionedJson by marking it with the
    // given identifier and the current version configured in the versioning
    // config file.
    [[nodiscard]] std::expected<VersionedJson, StarException>
    make_current_versioned_json(String const& identifier, Json const& content) const;

    // Only the configured main version and installed sub-identifiers matter.
    // Unknown mod metadata is preserved, not treated as a reason to migrate.
    [[nodiscard]] std::expected<bool, StarException>
    versioned_json_current(VersionedJson const& versionedJson) const;

    // Run sub-version scripts at every reached main version, including the last.
    // Script failures and incomplete migration chains return VersioningDatabaseException.
    [[nodiscard]] std::expected<VersionedJson, StarException>
    update_versioned_json(VersionedJson const& versionedJson) const;
    [[nodiscard]] std::expected<VersionedJson, StarException> update_versioned_json(
        VersionedJson const& versionedJson,
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const;

    // Convenience method, checkts the versionedJson expected identifier and then
    // brings the given versionedJson up to date and returns the content.
    [[nodiscard]] std::expected<Json, StarException>
    load_versioned_json(VersionedJson const& versionedJson, String const& expectedIdentifier) const;
    [[nodiscard]] std::expected<Json, StarException> load_versioned_json(
        VersionedJson const& versionedJson, String const& expectedIdentifier,
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const;
    // Accumulates whether any of a caller's related records ran migration scripts.
    [[nodiscard]] std::expected<Json, StarException>
    load_versioned_json(VersionedJson const& versionedJson, String const& expectedIdentifier,
                        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
                        std::optional<std::reference_wrapper<bool>> migrationUsed) const;
private:
    explicit VersioningDatabase(Root& root) : root_(root) {}
    [[nodiscard]] std::expected<void, StarException> init_(Assets const& assets);
    struct VersionUpdateScript {
        String script;
        VersionNumber fromVersion;
        VersionNumber toVersion;
    };

    class Migration;

    Root& root_;
    mutable std::recursive_mutex luaMutex_;
    std::shared_ptr<LuaRoot> luaRoot_;

    // Catalogs are initialized before publication and never changed afterward.
    StringMap<VersionNumber> currentVersions_;
    StringMap<List<VersionUpdateScript>> versionUpdateScripts_;

    StringMap<StringMap<VersionNumber>> currentSubVersions_;
    StringMap<HashMap<VersionNumber, StringMap<List<VersionUpdateScript>>>>
        subVersionUpdateScripts_;
};

}  // namespace Star

export module star.versioning_database;

export namespace Star {
using ::Star::VersionNumber;
using ::Star::VersionedJson;
using ::Star::VersionedJsonExceptionTag;
using ::Star::VersionedJsonException;
using ::Star::VersioningDatabaseExceptionTag;
using ::Star::VersioningDatabaseException;
using ::Star::VersioningDatabase;
using ::Star::operator>>;
using ::Star::operator<<;
}  // namespace Star
