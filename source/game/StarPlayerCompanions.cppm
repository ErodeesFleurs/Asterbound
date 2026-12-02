module;
import std;
import star.format;
import star.drawable;
import star.json;
import star.list;
import star.lua;
import star.lua_components;
import star.message_types;
import star.string;
import star.uuid;

namespace Star {

class Root;
class Player;
class World;

class Companion {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    Companion(ConstructionKey, Json json, List<Drawable> portrait, bool portraitUsesImageMetadata)
        : json_(std::move(json)),
          portrait_(std::move(portrait)),
          portraitUsesImageMetadata_(portraitUsesImageMetadata) {}

    [[nodiscard]] static std::expected<std::shared_ptr<Companion const>, StarException>
    create(Root& root, Json const& json);
    [[nodiscard]] Json const& to_json() const& {
        return json_;
    }
    Json const& to_json() const&& = delete;

    [[nodiscard]] std::expected<Uuid, StarException> pod_uuid() const;
    [[nodiscard]] std::expected<std::optional<String>, StarException> name() const;
    [[nodiscard]] std::expected<std::optional<String>, StarException> description() const;

    [[nodiscard]] List<Drawable> const& portrait() const& {
        return portrait_;
    }
    List<Drawable> const& portrait() const&& = delete;

    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource(String const& name) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_max(String const& name) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException> stat(String const& name) const;
private:
    friend class PlayerCompanions;

    // A successful null result means the original portrait is still current.
    [[nodiscard]] std::expected<std::shared_ptr<Companion const>, StarException>
    refresh_portrait_(Root& root) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    status_value_(String const& group, String const& name) const;

    Json json_;
    List<Drawable> portrait_;
    bool portraitUsesImageMetadata_;
};

using CompanionGroup = List<std::shared_ptr<Companion const>>;

class PlayerCompanions {
public:
    PlayerCompanions(Root& root, Json const& config);

    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& store);
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;

    // The owning snapshot remains valid across reloads and category replacements.
    [[nodiscard]] std::shared_ptr<CompanionGroup const>
    category_snapshot(String const& category) const;
    [[nodiscard]] std::shared_ptr<Companion const> first_companion(String const& category) const;

    [[nodiscard]] std::expected<void, StarException> init(Player& player, World& world);
    [[nodiscard]] std::expected<void, StarException> uninit();

    [[nodiscard]] std::expected<void, StarException> dismiss_companion(String const& category,
                                                                       Uuid const& podUuid);

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args = {});
    [[nodiscard]] std::expected<void, StarException> update(float dt);
private:
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_companions_callbacks_();
    [[nodiscard]] std::expected<std::shared_ptr<CompanionGroup const>, StarException>
    decode_category_(String const& category, JsonArray const& entries) const;

    Root& root_;
    Json config_;
    StringMap<std::shared_ptr<CompanionGroup const>> companions_;
    LuaStoredEntityScript scriptComponent_;
};

}  // namespace Star

export module star.player_companions;

export namespace Star {
using ::Star::Companion;
using ::Star::CompanionGroup;
using ::Star::PlayerCompanions;
}  // namespace Star
