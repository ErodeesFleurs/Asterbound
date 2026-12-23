#include "gtest/gtest.h"

import std;
import star.format;
import star.game_types;
import star.inspection_tool;
import star.list;
import star.string;
import star.test_check;

using namespace Star;

namespace {

TEST(PlayerScanDelivery, ChatFailureRetriesOnlyUnacknowledgedStages) {
    using ScanEvent = InspectionTool::ScanEvent;
    InspectionDelivery delivery;
    delivery.append({{"first", ScanEvent{"shared", 1}},
                     {"middle", ScanEvent{"shared", 2}},
                     {"tail", std::nullopt}});
    List<EntityId> events;
    StringList recorded;
    StringList attemptedChat;
    StringList publishedChat;
    auto dispatch = [&](ScanEvent const& event) -> std::expected<void, StarException> {
        events.push_back(event.entityId);
        return {};
    };
    auto record = [&](String const& name) { recorded.push_back(name); };
    bool failChat = true;
    auto chat = [&](String const& message) -> std::expected<void, StarException> {
        attemptedChat.push_back(message);
        if (message == "middle" && std::exchange(failChat, false)) {
            auto nested = delivery.deliver(dispatch, record,
                                           [](String const&) -> std::expected<void, StarException> {
                                               return std::unexpected(StarException(
                                                   "recursive delivery must not run"));
                                           });
            test_check(nested == true, "nested delivery leaves the in-flight result alone");
            return std::unexpected(StarException("chat publication failed"));
        }
        publishedChat.push_back(message);
        return {};
    };

    auto failed = delivery.deliver(dispatch, record, chat);
    if (!test_check(!failed, "delivery must surface the middle chat failure"))
        return;
    test_check(std::string_view(failed.error().what()).contains("chat publication failed"),
               failed.error().what());
    test_check(events == List<EntityId>{1, 2},
               "two distinct same-name scans reach the quest before chat fails");
    test_check(recorded == StringList{"shared", "shared"},
               "both quest acknowledgements reached the log consumer");
    test_check(publishedChat == StringList{"first"}, "only the first chat completed");

    test_check(delivery.deliver(dispatch, record, chat) == true,
               "retry finishes the retained suffix");
    test_check(events == List<EntityId>{1, 2},
               "retry sends neither acknowledged quest events nor a chat-only event");
    test_check(recorded == StringList{"shared", "shared"},
               "retry does not repeat acknowledged log commits");
    test_check(attemptedChat == StringList{"first", "middle", "middle", "tail"},
               "retry starts at failed chat and preserves FIFO");
    test_check(publishedChat == StringList{"first", "middle", "tail"},
               "each chat publishes exactly once");
    test_check(delivery.deliver(dispatch, record, chat) == true, "empty delivery succeeds");
    test_check(publishedChat.size() == 3, "drained batch does not publish again");

    delivery.append({{"old world", ScanEvent{"retired", 2}}, {"old suffix"}});
    auto retire = [&](ScanEvent const&) -> std::expected<void, StarException> {
        delivery.clear();
        delivery.append({{"new world", ScanEvent{"fresh", 2}}});
        return {};
    };
    test_check(delivery.deliver(retire, record, chat) == false,
               "retiring the world terminates in-flight delivery");
    test_check(recorded.size() == 2, "retired event never reaches the log");
    test_check(publishedChat.size() == 3, "retired batch never publishes chat");
    test_check(delivery.deliver(dispatch, record, chat) == true,
               "new world can deliver on the same queue");
    test_check(recorded == StringList{"shared", "shared", "fresh"},
               "new world gets only its own log entry");
    test_check(publishedChat == StringList{"first", "middle", "tail", "new world"},
               "new world gets only its own chat");
}

}  // namespace
