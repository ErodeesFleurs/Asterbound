import std;
// xclang 23 crashes emitting LuaCallbacks::~LuaCallbacks here without the component BMI.
import star.lua_components;
import star.format;
import star.hash;
import star.string;
import star.string_view;
import star.map;
import star.ordered_map;
import star.list;
import star.json;
import star.logging;
import star.root_base;
import star.configuration;
import star.root;
import star.game_test;
import star.lua;
import star.lua_converters;
import star.random;
import star.lua_http_bindings;
import star.tcp;
import star.socket;
import star.host_address;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

const GameTestRegistration
    LUA_HTTP_CANCELLATION("RootTest", "LuaHttpCancellation", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "http");
        ASSERT_TRUE(settings) << settings.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{}));
        auto session = std::make_shared<LuaHttpSession>(**root);
        auto callbacks = lua_bindings::make_http_callbacks(session, true);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto context = (*engine)->create_context();
        ASSERT_TRUE(context) << context.error().what();
        ASSERT_TRUE(context->set_callbacks("http", *callbacks));
        auto lua = [&](String const& script) -> testing::AssertionResult {
            if (auto result = context->eval<void>(script); !result)
                return testing::AssertionFailure() << result.error().what();
            return testing::AssertionSuccess();
        };
        auto listener = TcpSocket::listen((*root)->logger(), {HostAddress::localhost(), 0});
        ASSERT_TRUE(listener) << listener.error().what();
        ASSERT_TRUE((*listener)->set_non_blocking(true));
        ASSERT_TRUE(context->set_path("url", Star::format("http://127.0.0.1:{}/",
                                                          (*listener)->local_address().port())));
        ASSERT_TRUE(lua("unavailable = http.get(url); assert(unavailable:status() == 'failed')"));
        ASSERT_TRUE(session->set_approval_available(true));
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(lua(R"LUA(
    for _, p in ipairs({
      http.createRequest("HEAD", url),
      http.get("http://"),
      http.get("file:///example"),
      http.get("https://user@example.test/"),
      http.get(url .. "\0suffix"),
      http.get(url, {headers = {hOsT = "other.example"}}),
      http.get(url, {headers = {[":authority"] = "example.test"}}),
      http.get(url, {headers = {["Not A Token"] = "value"}}),
      http.get(url, {headers = {["X-Label"] = "embedded\0byte"}}),
      http.get(url, {headers = {["X-Label"] = "carriage\rreturn"}}),
      http.get(url, {headers = {["X-Label"] = "line\nbreak"}}),
      http.get(url, {timeout = -1}),
      http.get(url, {timeout = 2147483647})
    }) do
      assert(p:status() == "failed" and p:error() ~= nil)
    end
  )LUA"));
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(lua("ipv6 = http.get('http://[::1]:8080/?a=b')"));
        auto ipv6 = session->approval();
        ASSERT_TRUE(ipv6);
        EXPECT_EQ(ipv6->domain, String("[::1]"));
        ASSERT_TRUE(lua("assert(ipv6:cancel())"));
        ASSERT_FALSE(session->approval());

        ASSERT_TRUE(lua(R"LUA(
    first = http.get(url)
    second = http.get("https://MiXeD.Example:8443?x=1")
    third = http.get("http://third.example/")
    same = http.get("http://mixed.example/another-path")
    assert(first:status() == "pending" and second:status() == "pending")
  )LUA"));
        auto first = session->approval();
        ASSERT_TRUE(first);
        EXPECT_EQ(first->domain, String("127.0.0.1"));
        ASSERT_TRUE(lua(R"LUA(
    assert(first:cancel() and not first:cancel())
    assert(first:finished() and first:failed() and first:cancelled())
    assert(not first:succeeded() and first:result() == nil and first:error() ~= nil)
    reissued = http.get(url)
  )LUA"));
        auto second = session->approval();
        ASSERT_TRUE(second);
        EXPECT_EQ(second->domain, String("mixed.example"));
        ASSERT_TRUE(
            lua("sibling = http.get('https://MIXED.example/last'); assert(sibling:cancel())"));
        ASSERT_EQ(session->approval(), second);
        ASSERT_TRUE(session->resolve_approval(second->id, false, true));
        ASSERT_TRUE(lua(R"LUA(
    assert(second:status() == "failed" and not second:cancelled())
    assert(same:status() == "failed" and not http.isTrusted("mixed.example"))
    assert(third:status() == "pending" and reissued:status() == "pending")
  )LUA"));
        auto third = session->approval();
        ASSERT_TRUE(third);
        EXPECT_EQ(third->domain, String("third.example"));
        // A preference edit while a prompt is open must not turn a failed Remember
        // into authorization, a stuck queue, or a native UI callback failure.
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", Json(false)));
        ASSERT_TRUE(session->resolve_approval(third->id, true, true));
        ASSERT_TRUE(lua(
            "assert(third:failed() and not third:cancelled() and reissued:status() == 'pending')"));
        EXPECT_EQ((*configuration)->get_path("safe.luaHttp.trustedSites"), Json(false));
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{}));
        auto reissued = session->approval();
        ASSERT_TRUE(reissued);
        ASSERT_EQ(reissued->domain, first->domain);
        ASSERT_NE(reissued->id, first->id);
        ASSERT_TRUE(session->resolve_approval(first->id, true, true));
        ASSERT_EQ(session->approval(), reissued);
        ASSERT_TRUE(
            lua("assert(reissued:status() == 'pending' and not http.isTrusted('127.0.0.1'))"));
        ASSERT_TRUE(session->resolve_approval(reissued->id, false, false));
        ASSERT_FALSE(session->approval());

        // A discarded Lua value must neither abandon a live request nor outlive its scope.
        std::stop_source discardedScope;
        (*engine)->set_promise_lifetime(discardedScope.get_token());
        ASSERT_TRUE(lua("http.get(url)"));
        ASSERT_TRUE((*engine)->collect_garbage());
        auto discarded = session->approval();
        ASSERT_TRUE(discarded);
        discardedScope.request_stop();
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(session->resolve_approval(discarded->id, true, true));
        ASSERT_TRUE(lua("assert(http.get(url):cancelled())"));
        ASSERT_FALSE(session->approval());
        (*engine)->set_promise_lifetime({});

        ASSERT_TRUE(lua("withdrawn = http.get(url); queued = http.get('http://queued.example/')"));
        auto withdrawn = session->approval();
        ASSERT_TRUE(withdrawn);
        ASSERT_TRUE(session->set_approval_available(false));
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(lua("assert(withdrawn:status() == 'failed' and queued:status() == 'failed')"));
        ASSERT_TRUE(session->set_approval_available(true));
        ASSERT_TRUE(lua("stop_pending = http.get(url)"));
        auto stopPending = session->approval();
        ASSERT_TRUE(stopPending);
        ASSERT_TRUE(session->resolve_approval(withdrawn->id, true, true));
        ASSERT_EQ(session->approval(), stopPending);
        ASSERT_TRUE(session->stop());
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(session->resolve_approval(stopPending->id, true, true));
        ASSERT_TRUE(session->poll());
        ASSERT_TRUE(lua("assert(stop_pending:cancelled() and http.get(url):cancelled() and "
                        "first:cancelled())"));
        EXPECT_EQ((*configuration)->get_path("safe.luaHttp.trustedSites"), Json(JsonArray{}));
        // After joining, a stale approval cannot have left a connection in the backlog.
        auto unexpectedConnection = (*listener)->accept((*root)->logger());
        ASSERT_TRUE(unexpectedConnection) << unexpectedConnection.error().what();
        ASSERT_FALSE(*unexpectedConnection);

        session = std::make_shared<LuaHttpSession>(**root);
        auto liveCallbacks = lua_bindings::make_http_callbacks(session, true);
        ASSERT_TRUE(liveCallbacks) << liveCallbacks.error().what();
        ASSERT_TRUE(context->set_path("http", LUA_NIL));
        ASSERT_TRUE(context->set_callbacks("http", *liveCallbacks));
        ASSERT_TRUE(session->set_approval_available(true));
        ASSERT_TRUE(
            (*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{"Known.Example"}));
        ASSERT_TRUE(
            lua("assert(http.isTrusted('known.example') and http.isTrusted('KNOWN.EXAMPLE'))"));
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{}));
        ASSERT_TRUE(lua("assert(not http.isTrusted('KNOWN.EXAMPLE'))"));
        auto acceptRequest = [&](std::string_view method = "GET", std::string_view body = {},
                                 std::string_view expectedHeader = {})
            -> std::expected<std::unique_ptr<TcpSocket>, StarException> {
            auto ready = (*listener)->wait_for_data(false, std::chrono::steady_clock::now() +
                                                               std::chrono::seconds(5));
            if (!ready)
                return std::unexpected(std::move(ready.error()));
            auto socket = (*listener)->accept((*root)->logger());
            if (!socket)
                return std::unexpected(std::move(socket.error()));
            if (!*socket)
                return std::unexpected(StarException("HTTP loopback request was not accepted"));
            if (auto timeout = (*socket)->set_timeout(5000); !timeout)
                return std::unexpected(std::move(timeout.error()));
            std::string headers;
            while (headers.find("\r\n\r\n") == std::string::npos) {
                std::array<char, 1024> buffer;
                auto received = (*socket)->receive(buffer);
                if (!received)
                    return std::unexpected(std::move(received.error()));
                if (!*received)
                    return std::unexpected(
                        StarException("HTTP loopback closed before request headers"));
                headers.append(buffer.data(), *received);
            }
            if (!headers.starts_with(std::format("{} / HTTP/", method)))
                return std::unexpected(StarException("Incorrect HTTP request line"));
            auto bodyOffset = headers.find("\r\n\r\n") + 4;
            if (!expectedHeader.empty() &&
                !std::string_view(headers).substr(0, bodyOffset).contains(expectedHeader))
                return std::unexpected(StarException("Missing expected HTTP request header"));
            while (headers.size() - bodyOffset < body.size()) {
                std::array<char, 1024> buffer;
                auto received = (*socket)->receive(buffer);
                if (!received)
                    return std::unexpected(std::move(received.error()));
                if (!*received)
                    return std::unexpected(StarException("Truncated HTTP request body"));
                headers.append(buffer.data(), *received);
            }
            if (std::string_view(headers).substr(bodyOffset) != body)
                return std::unexpected(StarException("Incorrect HTTP request body"));
            return std::move(*socket);
        };
        auto respond = [](TcpSocket& socket, std::string_view status, std::string_view body,
                          std::string_view headers = {}) -> std::expected<void, StarException> {
            auto response =
                std::format("HTTP/1.1 {}\r\n{}Content-Length: {}\r\nConnection: close\r\n\r\n{}",
                            status, headers, body.size(), body);
            std::span<char const> remaining(response.data(), response.size());
            while (!remaining.empty()) {
                auto sent = socket.send(remaining);
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
                if (!*sent)
                    return std::unexpected(StarException("HTTP loopback send made no progress"));
                remaining = remaining.subspan(*sent);
            }
            socket.close();
            return {};
        };
        auto awaitResponse = [&]() -> testing::AssertionResult {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (std::chrono::steady_clock::now() < deadline) {
                auto finished = context->eval<bool>("return response:finished()");
                if (!finished)
                    return testing::AssertionFailure() << finished.error().what();
                if (*finished)
                    return testing::AssertionSuccess();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return testing::AssertionFailure() << "HTTP response did not settle";
        };

        std::stop_source activeScope;
        (*engine)->set_promise_lifetime(activeScope.get_token());
        ASSERT_TRUE(lua("active = http.get(url, {timeout = 5})"));
        auto current = session->approval();
        ASSERT_TRUE(current);
        ASSERT_EQ(current->domain, String("127.0.0.1"));
        ASSERT_TRUE(session->resolve_approval(current->id, true, true));
        ASSERT_TRUE(lua("assert(http.isTrusted('127.0.0.1'))"));
        ASSERT_EQ((*configuration)->get_path("safe.luaHttp.trustedSites"),
                  Json(JsonArray{"127.0.0.1"}));
        auto active = acceptRequest();
        ASSERT_TRUE(active) << active.error().what();
        (*engine)->set_promise_lifetime({});
        ASSERT_TRUE(lua("response = http.get(url, {timeout = 5}); successful = response"));
        ASSERT_FALSE(session->approval());
        auto successful = acceptRequest();
        ASSERT_TRUE(successful) << successful.error().what();
        activeScope.request_stop();
        (*active)->close();  // Late native completion cannot overwrite scope cancellation.
        ASSERT_TRUE(respond(**successful, "503 Test", "null"));
        ASSERT_TRUE(awaitResponse());
        ASSERT_TRUE(lua(R"LUA(
    assert(active:cancelled() and active:result() == nil)
    assert(successful:succeeded() and not successful:failed() and not successful:cancel())
    assert(successful:result().status == 503 and successful:result().body == "null")
  )LUA"));
        for (std::string_view body : {std::string_view{}, std::string_view{"a\0b", 3}}) {
            ASSERT_TRUE(lua("response = http.get(url, {timeout = 5})"));
            auto peer = acceptRequest();
            ASSERT_TRUE(peer) << peer.error().what();
            ASSERT_TRUE(respond(**peer, "200 OK", body));
            ASSERT_TRUE(awaitResponse());
            ASSERT_TRUE(
                body.empty()
                    ? lua("assert(response:succeeded() and response:result().body == '')")
                    : lua(R"(assert(response:succeeded() and response:result().body == "a\0b"))"));
        }
        for (std::string_view method : {"GET", "POST", "PUT", "DELETE", "PATCH"}) {
            ASSERT_TRUE(lua(Star::format(
                R"(response = http.createRequest("{}", url, {{body = "a\0b", headers = {{["X-Label"] = "one\ttwo"}}}}))",
                method)));
            auto body = method == "DELETE" || method == "GET" ? std::string_view{}
                                                              : std::string_view{"a\0b", 3};
            auto peer = acceptRequest(method, body, "\r\nX-Label: one\ttwo\r\n");
            ASSERT_TRUE(peer) << peer.error().what();
            ASSERT_TRUE(respond(**peer, "200 OK", "ack"));
            ASSERT_TRUE(awaitResponse());
            ASSERT_TRUE(lua("assert(response:succeeded() and response:result().body == 'ack')"));
        }

        // Even another URL on the same trusted loopback server must not be fetched implicitly.
        ASSERT_TRUE(lua("response = http.get(url, {timeout = 3})"));
        auto redirect = acceptRequest();
        ASSERT_TRUE(redirect) << redirect.error().what();
        ASSERT_TRUE(respond(**redirect, "302 Found", "moved", "Location: /next\r\n"));
        ASSERT_TRUE(awaitResponse());
        ASSERT_TRUE(
            lua("assert(response:result().status == 302 and response:result().body == 'moved')"));
        auto followed = (*listener)->accept((*root)->logger());
        ASSERT_TRUE(followed) << followed.error().what();
        ASSERT_FALSE(*followed);

        // Keep the peer silent. A regression waiting for the infinite request timeout
        // must fail rather than hang the test: the watchdog closes the peer as a last resort.
        ASSERT_TRUE(lua("hanging = http.get(url, {timeout = 0})"));
        auto hanging = acceptRequest();
        ASSERT_TRUE(hanging) << hanging.error().what();
        std::promise<void> stopped;
        bool fallbackUsed = false;
        std::jthread watchdog([&, done = stopped.get_future()] {
            if (done.wait_for(std::chrono::seconds(8)) == std::future_status::timeout) {
                fallbackUsed = true;
                (*hanging)->close();
            }
        });
        auto stopResult = session->stop();
        stopped.set_value();
        watchdog.join();
        ASSERT_FALSE(fallbackUsed) << "Session stop needed peer-side EOF";
        ASSERT_TRUE(stopResult) << stopResult.error().what();
        ASSERT_TRUE(session->poll());
        ASSERT_TRUE(
            lua("assert(hanging:cancelled() and active:cancelled() and successful:succeeded())"));
    });

}  // namespace
