module;

import std;
import star.string;
import star.format;
import star.json;

namespace Star {

class Root;

struct StagehandDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "StagehandDatabaseException";
    }
};
using StagehandDatabaseException = StarError<StagehandDatabaseExceptionTag, StarException>;

class Stagehand;

class StagehandDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit StagehandDatabase(ConstructionKey, Root& root) : m_root(root) {}
    [[nodiscard]] static std::expected<std::shared_ptr<StagehandDatabase>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<Stagehand>, StarException>
    create_stagehand(String const& stagehand_type, Json const& overrides = {}) const;
private:
    [[nodiscard]] std::expected<void, StarException> register_type(Json&& config);

    Root& m_root;
    StringMap<Json> m_stagehand_types;
};

}  // namespace Star

export module star.stagehand_database;

export namespace Star {
using ::Star::StagehandDatabaseExceptionTag;
using ::Star::StagehandDatabaseException;
using ::Star::Stagehand;
using ::Star::StagehandDatabase;
}  // namespace Star
