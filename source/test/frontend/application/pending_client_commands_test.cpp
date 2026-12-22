import std;
import star.client_command_processor;
import star.format;
import star.json;
import star.list;
import star.map;
import star.rpc_promise;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

TEST(PendingClientCommands, DeliversPrefixBeforeDiagnosticAndDefersReentrantSubmissions) {
    PendingClientCommands pending;
    StringList replies;
    auto [waiting, keeper] = RpcPromise<Json>::make_pair();
    pending.push(std::move(waiting));
    pending.push(RpcPromise<Json>::make_fulfilled(Json("first")));
    int attempts = 0;
    auto retry = RpcPromise<Json>::make_fulfilled(Json("retried"))
                     .wrap([&](Json value) -> std::expected<Json, StarException> {
                         if (++attempts == 1) {
                             for (unsigned i = 0; i != 32; ++i)
                                 pending.push(RpcPromise<Json>::make_fulfilled(Json()));
                             pending.push(RpcPromise<Json>::make_fulfilled(Json("new")));
                             StringList nested;
                             EXPECT_TRUE(pending.poll(nested));
                             EXPECT_TRUE(nested.empty());
                             return std::unexpected(StarException("query diagnostic"));
                         }
                         pending.push(RpcPromise<Json>::make_fulfilled(Json("next tick")));
                         return value;
                     });
    ASSERT_TRUE(retry);
    pending.push(std::move(*retry));
    pending.push(RpcPromise<Json>::make_fulfilled(Json()));
    auto object = Json(JsonObject{{"z", 1}, {"a", 2}});
    auto printed = object.repr(1, true);
    ASSERT_TRUE(printed);
    pending.push(RpcPromise<Json>::make_fulfilled(std::move(object)));
    pending.push(RpcPromise<Json>::make_failed("remote failure"));
    auto [cancelled, canceller] = RpcPromise<Json>::make_pair();
    ASSERT_TRUE(canceller.cancel("stopped").value_or(false));
    pending.push(std::move(cancelled));

    auto first = pending.poll(replies);
    ASSERT_FALSE(first);
    EXPECT_NE(std::string_view(first.error().what()).find("query diagnostic"),
              std::string_view::npos);
    EXPECT_EQ(replies, (StringList{"first"}));
    replies.clear();
    ASSERT_TRUE(pending.poll(replies));
    EXPECT_EQ(replies, (StringList{"retried", *printed, "Error: remote failure",
                                   "Cancelled: stopped", "new"}));
    ASSERT_EQ(attempts, 2);
    ASSERT_TRUE(keeper.fulfill(Json("last")));
    replies.clear();
    ASSERT_TRUE(pending.poll(replies));
    ASSERT_TRUE(pending.poll(replies));
    EXPECT_EQ(replies, (StringList{"last", "next tick"}));
}
