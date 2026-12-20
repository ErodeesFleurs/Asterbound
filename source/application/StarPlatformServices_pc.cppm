module;

#ifdef STAR_ENABLE_STEAM_INTEGRATION
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
#include "discord/discord.h"
#endif
import std;
import star.format;
import star.thread;
import star.input_event;
import star.application;
import star.string;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.logging;

#ifdef STAR_ENABLE_STEAM_INTEGRATION
import star.steam_dispatch;
#endif

namespace Star {

class PcPlatformServices;

struct PcPlatformServicesState {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
private:
    // The SDK can log during core destruction, so the mailbox outlives the core.
    std::mutex discordErrorMutex_;
    std::optional<StarException> discordError_;
public:
#endif
    [[nodiscard]] static std::expected<std::shared_ptr<PcPlatformServicesState>, StarException>
    create(Logger& logger);
    ~PcPlatformServicesState();
    Logger& logger;
    bool steamIsFlatpak = false;

#ifdef STAR_ENABLE_STEAM_INTEGRATION
    [[nodiscard]] std::expected<void, StarException>
    on_game_overlay_activated(GameOverlayActivated_t& callback);
    SteamDispatch steamDispatch;
    SteamCallback<PcPlatformServicesState, GameOverlayActivated_t> callbackGameOverlayActivated;

    bool steamAvailable = false;
#endif
    std::optional<StarException> steamError;

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    // The core stays owned through shutdown. Session state and the disconnect
    // handler are protected by discordMutex, including during SDK dispatch.
    bool discordAvailable = false;
    std::function<void()> discordDisconnected;
    bool discord_stopped(discord::Result result);
    void publish_discord_error(StarException error);
    [[nodiscard]] std::optional<StarException> take_discord_error();

    // Must lock discordMutex before accessing any of the managers when not inside
    // a discord callback.
    std::mutex discordMutex;

    std::unique_ptr<discord::Core> discordCore;

    std::optional<discord::User> discordCurrentUser;
    ThreadFunction<void> discordEventThread;
    std::optional<std::promise<void>> discordEventStop;
#endif

    bool overlayActive = false;
private:
    explicit PcPlatformServicesState(Logger& logger);
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::expected<void, StarException> run_discord_(std::future<void> stop);
#endif
    std::expected<void, StarException> initialize_();
};

class PcPlatformServices {
public:
    // Any command line arguments that start with '+platform' will be stripped
    // out and passed here
    [[nodiscard]] static std::expected<std::unique_ptr<PcPlatformServices>, StarException>
    create(Logger& logger, String const& path, StringList platformArguments);

    std::shared_ptr<StatisticsService> statistics_service() const;
    std::shared_ptr<P2PNetworkingService> p2p_networking_service() const;
    std::shared_ptr<UserGeneratedContentService> user_generated_content_service() const;
    std::shared_ptr<DesktopService> desktop_service() const;
    bool steam_is_flatpak() const;

    // Will return true if there is an in-game overlay active.  This is important
    // because the cursor must be visible when such an overlay is active,
    // regardless of the ApplicationController setting.
    bool overlay_active() const;

    [[nodiscard]] std::expected<void, StarException> update();
private:
    PcPlatformServices() = default;

    std::shared_ptr<PcPlatformServicesState> state_;

    std::shared_ptr<StatisticsService> statisticsService_;
    std::shared_ptr<P2PNetworkingService> p2pNetworkingService_;
    std::shared_ptr<UserGeneratedContentService> userGeneratedContentService_;
    std::shared_ptr<DesktopService> desktopService_;
};

}  // namespace Star

export module star.platform_services_pc;

export namespace Star {
using ::Star::PcPlatformServices;
using ::Star::PcPlatformServicesState;
}  // namespace Star
