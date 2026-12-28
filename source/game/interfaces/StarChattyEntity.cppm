module;
import std;
import star.format;
import star.type_identity;
import star.list;
import star.vector;
import star.entity;
import star.chat_action;
import star.string;
import star.map;
import star.json;
import star.lua;
import star.lua_converters;

namespace Star {

class ChattyEntity : public virtual Entity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ChattyEntity, Entity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ChattyEntity>();
    }

    [[nodiscard]] virtual std::expected<Vec2F, StarException> mouth_position() const = 0;
    [[nodiscard]] virtual std::expected<Vec2F, StarException> mouth_position(bool) const = 0;
    virtual List<ChatAction> pull_pending_chat_actions() = 0;
protected:
    template <typename Submit>
    [[nodiscard]] static std::expected<void, StarException>
    register_speech_callbacks(LuaCallbacks& callbacks, Submit submit) {
        using Tags = std::optional<StringMap<String>>;
        auto say = [submit](String line, Tags const& tags, Json const& config,
                            String const& portrait) -> std::expected<bool, StarException> {
            if (tags)
                line = line.replace_tags(*tags, false);
            if (line.empty())
                return false;
            if (auto added = submit(line, config, portrait); !added)
                return std::unexpected(std::move(added.error()));
            return true;
        };
        return callbacks.register_all(
            bind_callback("say", [say](String line, Tags const& tags, Json const& config) {
                return say(std::move(line), tags, config, {});
            }),
            bind_callback("sayPortrait", [say](String line, String portrait, Tags const& tags,
                                               Json const& config) {
                return say(std::move(line), tags, config, portrait);
            }));
    }
};

}  // namespace Star

export module star.chatty_entity;

export namespace Star {
using ::Star::ChattyEntity;
}
