import star.format;
import std;
import star.string;
import star.string_view;
import star.data_stream;
import star.bi_map;
import star.json;
import star.json_diagnostic;
import star.game_types;
import star.data_stream_extra;
import star.interaction_types;

namespace Star {

namespace {
constexpr auto ACTION_NAMES = std::to_array<std::pair<InteractActionType, std::string_view>>(
    {{InteractActionType::None, "None"},
     {InteractActionType::OpenContainer, "OpenContainer"},
     {InteractActionType::SitDown, "SitDown"},
     {InteractActionType::OpenCraftingInterface, "OpenCraftingInterface"},
     {InteractActionType::OpenSongbookInterface, "OpenSongbookInterface"},
     {InteractActionType::OpenNpcCraftingInterface, "OpenNpcCraftingInterface"},
     {InteractActionType::OpenMerchantInterface, "OpenMerchantInterface"},
     {InteractActionType::OpenAiInterface, "OpenAiInterface"},
     {InteractActionType::OpenTeleportDialog, "OpenTeleportDialog"},
     {InteractActionType::ShowPopup, "ShowPopup"},
     {InteractActionType::ScriptPane, "ScriptPane"},
     {InteractActionType::Message, "Message"}});
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, InteractRequest& request) {
    InteractRequest decoded;
    auto status = ds >> decoded.sourceId >> decoded.sourcePosition >> decoded.targetId >>
                  decoded.interactPosition;
    if (status)
        request = decoded;
    return status;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, InteractRequest const& request) {
    return ds << request.sourceId << request.sourcePosition << request.targetId
              << request.interactPosition;
}

std::expected<InteractActionType, StarException> parse_interact_action_type(StringView name) {
    return enum_value<ACTION_NAMES>(name);
}

bool can_open_from_inventory(InteractActionType type) noexcept {
    switch (type) {
        case InteractActionType::OpenCraftingInterface:
        case InteractActionType::OpenSongbookInterface:
        case InteractActionType::OpenNpcCraftingInterface:
        case InteractActionType::OpenMerchantInterface:
        case InteractActionType::OpenAiInterface:
        case InteractActionType::OpenTeleportDialog:
        case InteractActionType::ShowPopup:
        case InteractActionType::ScriptPane:
            return true;
        default:
            return false;
    }
}

std::expected<InteractAction, StarException> InteractAction::create(StringView typeName,
                                                                    EntityId entityId, Json data) {
    auto type = parse_interact_action_type(typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    return InteractAction{*type, entityId, std::move(data)};
}

std::expected<InteractAction, StarException> interact_action_from_script(Json const& result,
                                                                         EntityId entityId) {
    if (result.is_type(Json::Type::String)) {
        auto name = result.string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return InteractAction::create(name->get(), entityId, {});
    }
    auto first = json_detail::require_index(result, 0);
    if (!first)
        return std::unexpected(json_diagnostic::child<String>(std::move(first.error()), result, 0));
    auto name = first->get().string_ref();
    if (!name)
        return std::unexpected(json_diagnostic::child<String>(std::move(name.error()), result, 0));
    // A missing payload must be diagnosed before looking up even an unknown name.
    auto data = result.get(1);
    if (!data)
        return std::unexpected(std::move(data.error()));
    return InteractAction::create(name->get(), entityId, std::move(*data));
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, InteractAction& action) {
    InteractAction decoded;
    auto status = ds >> decoded.type >> decoded.entityId >> decoded.data;
    if (status)
        action = std::move(decoded);
    return status;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, InteractAction const& action) {
    return ds << action.type << action.entityId << action.data;
}

}  // namespace Star
