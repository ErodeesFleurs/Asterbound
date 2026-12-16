module;
import std;
import star.format;
import star.json;
import star.string;

namespace Star {
class Assets;
class Configuration;
class Logger;
class ModStorage;

// The logger, storage directory and defaults outlive this service. Configuration
// slots and provisional source IDs belong to individual content generations.
class PersistenceRuntime final {
public:
    using SourceIds = std::unordered_map<std::string, String>;
    using ProvisionalIds = std::optional<std::reference_wrapper<SourceIds>>;

    PersistenceRuntime(Logger& logger, String const& storageDirectory, Json const& defaults,
                       std::optional<String> const& runtimeConfigFile);
    PersistenceRuntime(PersistenceRuntime const&) = delete;
    PersistenceRuntime& operator=(PersistenceRuntime const&) = delete;
    ~PersistenceRuntime();

    [[nodiscard]] std::expected<void, StarException> initialize();
    // Stop the writer after all borrowers have drained, while the logger is live.
    void shutdown();
    String to_storage_path(String const& path) const;

    // Share the generation's lazy-load failure ticket and synchronization.
    template <typename Slot>
    [[nodiscard]] std::expected<std::shared_ptr<Configuration>, StarException>
    configuration(Slot& slot) {
        auto ticket = slot.failures.load(std::memory_order_acquire);
        std::lock_guard lock(slot.mutex);
        return slot.load_locked(logger_, ticket, [this] { return load_configuration_(); });
    }
    [[nodiscard]] std::shared_ptr<Configuration> configuration_copy(Json current) const;

    // Take this lock before selecting the configuration to save. A transaction
    // takes it before the content index and queue locks, then commits identities
    // last. Both persistence locks stay held until publication is complete.
    class ConfigurationLock final {
    public:
        [[nodiscard]] std::expected<void, StarException>
        write_config(std::shared_ptr<Configuration> const& config);
        [[nodiscard]] std::expected<void, StarException> commit(SourceIds& provisional,
                                                                bool replaceConfig);
    private:
        friend class PersistenceRuntime;
        explicit ConfigurationLock(PersistenceRuntime& owner);
        PersistenceRuntime& owner_;
        std::lock_guard<std::mutex> configuration_;
        std::unique_lock<std::mutex> storage_;
    };
    [[nodiscard]] ConfigurationLock lock_configuration() &;

    [[nodiscard]] std::expected<std::reference_wrapper<ModStorage>, StarException> mod_storage() &;

    template <typename Provisional>
    [[nodiscard]] std::expected<std::reference_wrapper<String const>, StarException>
    mod_storage_id(Assets const& assets, String const& sourcePath, Provisional&& provisional) & {
        std::lock_guard lock(modStorageMutex_);
        if (auto id = modStorageIds_.find(sourcePath.utf8()); id != modStorageIds_.end())
            return std::cref(id->second);
        // Resolve validation state under the same lock as publication, never
        // selecting the candidate's table just before its nodes move out.
        return assign_source_id_(assets, sourcePath, provisional());
    }
private:
    [[nodiscard]] std::expected<std::reference_wrapper<String const>, StarException>
    assign_source_id_(Assets const& assets, String const& sourcePath, ProvisionalIds provisional);
    [[nodiscard]] std::expected<std::shared_ptr<Configuration>, StarException>
    load_configuration_();
    [[nodiscard]] std::expected<Json, StarException> read_configuration_(String const& path) const;
    [[nodiscard]] std::expected<void, StarException> write_config_(Configuration const& config);

    Logger& logger_;
    String const& storageDirectory_;
    Json const& defaults_;
    std::optional<String> runtimeConfigFile_;
    std::mutex configurationMutex_;
    std::optional<String> lastWrittenConfigText_;
    std::weak_ptr<JsonObject const> lastSavedConfigRoot_;
    std::optional<std::uint64_t> savedConfigRevision_;

    std::mutex modStorageMutex_;
    SourceIds modStorageIds_;
    // Views borrow immutable values in the node-based map above.
    std::unordered_set<std::string_view> modStorageUsedIds_;
    std::unique_ptr<ModStorage> modStorage_;
};
}  // namespace Star

export module star.persistence_runtime;
export namespace Star {
using ::Star::PersistenceRuntime;
}  // namespace Star
