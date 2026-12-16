module;

import std;
import star.format;
import star.string;
import star.json;

namespace Star {

class LuaContext;
class LuaRoot;
class Root;
class Assets;
class ItemDatabase;

template <typename Loader>
concept repair_loader = requires(Loader& load, Json const& store) {
    {
        load(store)
    } -> std::same_as<std::expected<typename std::invoke_result_t<Loader&, Json const&>::value_type,
                                    StarException>>;
    requires std::is_move_assignable_v<std::invoke_result_t<Loader&, Json const&>>;
};

class Rebuilder {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<Rebuilder>, StarException>
    create(Assets const& assets, Root& root, String const& id,
           std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = {});
    explicit Rebuilder(ConstructionKey);
    ~Rebuilder();

    using AttemptCallback = std::function<std::expected<void, StarException>(Json const&)>;
    [[nodiscard]]
    std::expected<bool, StarException> rebuild(Json store, StarException lastError,
                                               AttemptCallback attempt) const;

    template <repair_loader Loader>
    [[nodiscard]] auto load_with_repair(Json const& store, Loader&& load) const
        -> std::invoke_result_t<Loader&, Json const&> {
        auto result = load(store);
        if (result)
            return result;
        auto repaired = rebuild(store, result.error(),
                                [&](Json const& candidate) -> std::expected<void, StarException> {
                                    result = load(candidate);
                                    if (!result)
                                        return std::unexpected(result.error());
                                    return {};
                                });
        if (!repaired)
            return std::unexpected(std::move(repaired.error()));
        return result;
    }
private:
    std::shared_ptr<LuaRoot> luaRoot_;
    mutable std::recursive_mutex luaMutex_;
    std::vector<LuaContext> contexts_;
};

}  // namespace Star

export module star.rebuilder;

export namespace Star {
using ::Star::LuaContext;
using ::Star::LuaRoot;
using ::Star::Rebuilder;
using ::Star::repair_loader;
}  // namespace Star
