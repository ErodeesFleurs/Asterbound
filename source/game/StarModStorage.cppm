module;

import std;
import star.format;
import star.string;
import star.json;
import star.logging;
import star.thread;

namespace Star {

// Root owns this service and must keep its Logger alive through destruction.
// The mutex serializes all state changes and complete disk commits, making
// flush a barrier for every change accepted before it acquires the mutex.
class ModStorage {
public:
    static constexpr std::size_t MAX_MOD_DATA_SIZE = 4uz * 1024 * 1024;
    static constexpr auto WRITE_DELAY = std::chrono::milliseconds(2000);

    [[nodiscard]] static std::expected<std::unique_ptr<ModStorage>, StarException>
    create(Logger& logger, String directory);
    ~ModStorage();

    ModStorage(ModStorage const&) = delete;
    ModStorage& operator=(ModStorage const&) = delete;

    [[nodiscard]] std::expected<Json, StarException> get(String const& mod, String const& key);
    [[nodiscard]] std::expected<void, StarException> set(String const& mod, String const& key,
                                                         Json const& value);
    [[nodiscard]] std::expected<JsonArray, StarException> keys(String const& mod);
    [[nodiscard]] std::expected<void, StarException> clear(String const& mod);
    [[nodiscard]] std::expected<void, StarException> flush();
private:
    struct Entry {
        Json value;
        std::string keyJson;
        std::string valueJson;
        std::size_t size() const {
            return keyJson.size() + 1 + valueJson.size();
        }
    };
    struct ModData {
        std::unordered_map<String, Entry, ValueHash<String>> entries;
        String filename;
        // Complete compact object size, including braces, colons and commas.
        std::size_t bytes = 2;
        bool dirty = false;
    };

    ModStorage(Logger& logger, String directory);
    [[nodiscard]] std::expected<std::reference_wrapper<ModData>, StarException>
    load_(String const& mod);
    [[nodiscard]] static std::expected<void, StarException>
    insert_new_entry_(ModData& data, String const& key, Json const& value);
    void mark_dirty_(ModData& data);
    void set_write_deadline_(std::optional<std::chrono::steady_clock::time_point> deadline);
    [[nodiscard]] std::expected<void, StarException> flush_locked_();
    [[nodiscard]] std::expected<void, StarException> run_();

    Logger& logger_;
    String directory_;
    std::mutex mutex_;
    std::condition_variable condition_;
    std::unordered_map<String, ModData, ValueHash<String>> mods_;
    // Engaged iff at least one loaded namespace is dirty.
    std::optional<std::chrono::steady_clock::time_point> nextWrite_;
    bool stop_ = false;
    // Declared last so joining always precedes destruction of borrowed state.
    ThreadFunction<void> thread_;
};

}  // namespace Star

export module star.mod_storage;

export namespace Star {
using ::Star::ModStorage;
}
