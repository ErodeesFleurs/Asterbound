module;

import std;
import star.format;
import star.string;
import star.json;

namespace Star {

class LuaContext;
class LuaRoot;
class Root;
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
    create(Root& root, String const& id,
           std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog = {});
    explicit Rebuilder(ConstructionKey);
    ~Rebuilder();

    using AttemptCallback = std::function<std::expected<void, StarException>(Json const&)>;
    [[nodiscard]]
    std::expected<bool, StarException> rebuild(Json store, StarException last_error,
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
    std::shared_ptr<LuaRoot> m_lua_root;
    mutable std::recursive_mutex m_lua_mutex;
    std::vector<LuaContext> m_contexts;
};

}  // namespace Star

export module star.rebuilder;

export namespace Star {
using ::Star::LuaContext;
using ::Star::LuaRoot;
using ::Star::Rebuilder;
using ::Star::repair_loader;
}  // namespace Star
