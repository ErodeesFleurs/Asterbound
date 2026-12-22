module;

import std;
import star.string;
import star.format;
import star.json;
import star.resource_graph;

namespace Star {

class Root;
struct AssetOrigin;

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
    explicit StagehandDatabase(ConstructionKey, Root& root) : root_(root) {}
    [[nodiscard]] static std::expected<std::shared_ptr<StagehandDatabase>, StarException>
    create(ResourceInputs<StagehandDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<Stagehand>, StarException>
    create_stagehand(String const& stagehandType, Json const& overrides = {}) const;
private:
    struct Definition {
        Json config;
        std::shared_ptr<AssetOrigin const> origin;
    };
    [[nodiscard]] std::expected<void, StarException> register_type_(Definition definition);

    Root& root_;
    StringMap<Definition> stagehandTypes_;
};

}  // namespace Star

export module star.stagehand_database;

export namespace Star {
using ::Star::StagehandDatabaseExceptionTag;
using ::Star::StagehandDatabaseException;
using ::Star::Stagehand;
using ::Star::StagehandDatabase;
}  // namespace Star
