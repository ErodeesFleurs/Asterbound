module;
import std;
import star.format;
import star.string;
import star.json;
import star.list;
import star.set;
import star.host_address;
import star.rpc_promise;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.main_thread_dispatcher;

namespace Star {
namespace {

class MainStatisticsService final : public StatisticsService {
public:
    MainStatisticsService(MainThreadDispatcher& dispatcher,
                          std::shared_ptr<StatisticsService> service)
        : dispatcher_(dispatcher),
          service_(std::move(service)) {}

    std::expected<bool, StarException> status() const override {
        return dispatcher_.invoke([&] { return service_->status(); });
    }
    bool supports_events() const override {
        return dispatcher_.invoke([&] { return service_->supports_events(); });
    }
    std::expected<bool, StarException> set_stat(String const& name, String const& type,
                                                Json const& value) override {
        return dispatcher_.invoke([&] { return service_->set_stat(name, type, value); });
    }
    Json get_stat(String const& name, String const& type, Json fallback) const override {
        return dispatcher_.invoke(
            [&] { return service_->get_stat(name, type, std::move(fallback)); });
    }
    bool report_event(String const& name, Json const& fields) override {
        return dispatcher_.invoke([&] { return service_->report_event(name, fields); });
    }
    std::expected<bool, StarException> unlock_achievement(String const& name) override {
        return dispatcher_.invoke([&] { return service_->unlock_achievement(name); });
    }
    StringSet achievements_unlocked() const override {
        return dispatcher_.invoke([&] { return service_->achievements_unlocked(); });
    }
    std::expected<void, StarException> refresh() override {
        return dispatcher_.invoke([&] { return service_->refresh(); });
    }
    std::expected<void, StarException> flush() override {
        return dispatcher_.invoke([&] { return service_->flush(); });
    }
    bool reset() override {
        return dispatcher_.invoke([&] { return service_->reset(); });
    }
private:
    MainThreadDispatcher& dispatcher_;
    std::shared_ptr<StatisticsService> service_;
};

class MainP2PNetworkingService final : public P2PNetworkingService {
public:
    MainP2PNetworkingService(MainThreadDispatcher& dispatcher,
                             std::shared_ptr<P2PNetworkingService> service)
        : dispatcher_(dispatcher),
          service_(std::move(service)) {}

    std::expected<void, StarException> set_join_unavailable() override {
        return dispatcher_.invoke([&] { return service_->set_join_unavailable(); });
    }
    std::expected<void, StarException> set_join_local(std::uint32_t capacity) override {
        return dispatcher_.invoke([&] { return service_->set_join_local(capacity); });
    }
    std::expected<void, StarException> set_join_remote(HostAddressWithPort location) override {
        return dispatcher_.invoke([&] { return service_->set_join_remote(std::move(location)); });
    }
    std::expected<void, StarException>
    set_activity_data(std::string_view title, std::string_view details, std::int64_t startTime,
                      std::optional<std::pair<std::uint16_t, std::uint16_t>> players) override {
        return dispatcher_.invoke(
            [&] { return service_->set_activity_data(title, details, startTime, players); });
    }
    std::variant<std::monostate, P2PNetworkingPeerId, HostAddressWithPort>
    pull_pending_join() override {
        return dispatcher_.invoke([&] { return service_->pull_pending_join(); });
    }
    std::optional<std::pair<String, RpcPromiseKeeper<P2PJoinRequestReply>>>
    pull_join_request() override {
        return dispatcher_.invoke([&] { return service_->pull_join_request(); });
    }
    void set_accepting_p2_p_connections(bool accepting) override {
        dispatcher_.invoke([&] { service_->set_accepting_p2_p_connections(accepting); });
    }
    List<std::unique_ptr<P2PSocket>> accept_p2_p_connections() override {
        // Socket ownership is transferable: the service contract explicitly permits
        // a socket and its service to be used on different threads.
        return dispatcher_.invoke([&] { return service_->accept_p2_p_connections(); });
    }
    std::expected<void, StarException> update() override {
        return dispatcher_.invoke([&] { return service_->update(); });
    }
    std::expected<std::unique_ptr<P2PSocket>, StarException>
    connect_to_peer(P2PNetworkingPeerId peerId) override {
        return dispatcher_.invoke([&] { return service_->connect_to_peer(std::move(peerId)); });
    }
private:
    MainThreadDispatcher& dispatcher_;
    std::shared_ptr<P2PNetworkingService> service_;
};

class MainUserGeneratedContentService final : public UserGeneratedContentService {
public:
    MainUserGeneratedContentService(MainThreadDispatcher& dispatcher,
                                    std::shared_ptr<UserGeneratedContentService> service)
        : dispatcher_(dispatcher),
          service_(std::move(service)) {}

    StringList subscribed_content_ids() const override {
        return dispatcher_.invoke([&] { return service_->subscribed_content_ids(); });
    }
    std::expected<std::optional<String>, StarException>
    content_download_directory(String const& contentId) const override {
        return dispatcher_.invoke([&] { return service_->content_download_directory(contentId); });
    }
    std::expected<UGCState, StarException> trigger_content_download() override {
        return dispatcher_.invoke([&] { return service_->trigger_content_download(); });
    }
private:
    MainThreadDispatcher& dispatcher_;
    std::shared_ptr<UserGeneratedContentService> service_;
};

class MainDesktopService final : public DesktopService {
public:
    MainDesktopService(MainThreadDispatcher& dispatcher, std::shared_ptr<DesktopService> service)
        : dispatcher_(dispatcher),
          service_(std::move(service)) {}

    void open_url(String const& url) override {
        dispatcher_.invoke([&] { service_->open_url(url); });
    }
private:
    MainThreadDispatcher& dispatcher_;
    std::shared_ptr<DesktopService> service_;
};

}  // namespace

// Keep this container on main until the application and its sockets have shut
// down. Its retained proxies also make final SDK service releases main-owned.
struct MainThreadServices {
    std::shared_ptr<StatisticsService> statistics;
    std::shared_ptr<P2PNetworkingService> p2p;
    std::shared_ptr<UserGeneratedContentService> ugc;
    std::shared_ptr<DesktopService> desktop;

    static MainThreadServices create(MainThreadDispatcher& dispatcher,
                                     std::shared_ptr<StatisticsService> statistics,
                                     std::shared_ptr<P2PNetworkingService> p2p,
                                     std::shared_ptr<UserGeneratedContentService> ugc,
                                     std::shared_ptr<DesktopService> desktop) {
        MainThreadServices result;
        if (statistics)
            result.statistics =
                std::make_shared<MainStatisticsService>(dispatcher, std::move(statistics));
        if (p2p)
            result.p2p = std::make_shared<MainP2PNetworkingService>(dispatcher, std::move(p2p));
        if (ugc)
            result.ugc =
                std::make_shared<MainUserGeneratedContentService>(dispatcher, std::move(ugc));
        if (desktop)
            result.desktop = std::make_shared<MainDesktopService>(dispatcher, std::move(desktop));
        return result;
    }
};

}  // namespace Star

export module star.main_thread_services;
export namespace Star {
using ::Star::MainThreadServices;
}
