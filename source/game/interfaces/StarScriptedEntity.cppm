module;
import std;
import star.format;
import star.type_identity;
import star.string;
import star.json;
import star.id_map;
import star.casting;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.lua;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;

namespace Star {

// All ScriptedEntity methods should only be called on master entities
class ScriptedEntity : public virtual Entity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ScriptedEntity, Entity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ScriptedEntity>();
    }

    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    dispatch_script(String const& function, LuaVariadic<LuaValue> const& args) {
        EntityTraceScope trace(*this, "callScriptedEntity", function.utf8());
        auto result = call_script(function, args);
        if (!result)
            return std::unexpected(
                with_entity_context(std::move(result.error()), *this, "callScript"));
        return result;
    }

    // Missing/unloaded script contexts return an empty optional; execution errors
    // are returned separately without losing the diagnostic.
    [[nodiscard]] virtual std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& func, LuaVariadic<LuaValue> const& args) = 0;

    [[nodiscard]] virtual std::expected<std::optional<LuaValue>, StarException>
    eval_script(String const& code) = 0;
};

}  // namespace Star

export module star.scripted_entity;

export namespace Star {
using ::Star::ScriptedEntity;
}
