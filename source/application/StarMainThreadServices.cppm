module;
import std;
import star.format;
import star.string;
import star.json;
import star.list;
import star.set;
import star.host_address;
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
    std::expected<UnlockResult, StarException> unlock_achievement(String const& name) override {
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

    std::expected<void, StarException> set_join_policy(bool accepting,
                                                       JoinTarget const& target) override {
        return dispatcher_.invoke([&] { return service_->set_join_policy(accepting, target); });
    }
    std::expected<void, StarException> withdraw_join_policy() override {
        return dispatcher_.invoke([&] { return service_->withdraw_join_policy(); });
    }
    std::expected<void, StarException>
    set_activity_data(std::string_view title, std::string_view details, std::int64_t startTime,
                      std::optional<std::pair<std::uint16_t, std::uint16_t>> players) override {
        return dispatcher_.invoke(
            [&] { return service_->set_activity_data(title, details, startTime, players); });
    }
    std::expected<PollEvent, StarException> poll(PollPhase phase) override {
        return dispatcher_.invoke([&] { return service_->poll(phase); });
    }
    List<std::unique_ptr<P2PSocket>> accept_p2_p_connections() override {
        // Socket ownership is transferable: the service contract explicitly permits
        // a socket and its service to be used on different threads.
        return dispatcher_.invoke([&] { return service_->accept_p2_p_connections(); });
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

    List<Content> subscribed_content() const override {
        return dispatcher_.invoke([&] { return service_->subscribed_content(); });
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

template <typename Proxy, typename Service>
std::shared_ptr<Service> make_proxy(MainThreadDispatcher& dispatcher,
                                    std::shared_ptr<Service> service) {
    return service ? std::make_shared<Proxy>(dispatcher, std::move(service)) : nullptr;
}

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
        return {make_proxy<MainStatisticsService>(dispatcher, std::move(statistics)),
                make_proxy<MainP2PNetworkingService>(dispatcher, std::move(p2p)),
                make_proxy<MainUserGeneratedContentService>(dispatcher, std::move(ugc)),
                make_proxy<MainDesktopService>(dispatcher, std::move(desktop))};
    }
};

}  // namespace Star

export module star.main_thread_services;
export namespace Star {
using ::Star::MainThreadServices;
}
