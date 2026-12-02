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
import star.json;
import star.string;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;

#ifdef STAR_ENABLE_STEAM_INTEGRATION
import star.steam_dispatch;
#endif

import star.platform_services_pc;

namespace Star {

class SteamStatisticsService : public StatisticsService {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    SteamStatisticsService(ConstructionKey, std::shared_ptr<PcPlatformServicesState> state);
    [[nodiscard]] static std::expected<std::shared_ptr<SteamStatisticsService>, StarException>
    create(std::shared_ptr<PcPlatformServicesState> state);

    bool initialized() const override;
    std::optional<StarException> error() const override;

    [[nodiscard]] std::expected<bool, StarException>
    set_stat(String const& name, String const& type, Json const& value) override;
    Json get_stat(String const& name, String const& type, Json fallback) const override;

    bool report_event(String const& name, Json const& fields) override;

    [[nodiscard]] std::expected<bool, StarException>
    unlock_achievement(String const& name) override;
    StringSet achievements_unlocked() const override;

    [[nodiscard]] std::expected<void, StarException> refresh() override;
    [[nodiscard]] std::expected<void, StarException> flush() override;
    bool reset() override;
private:
    std::expected<void, StarException> on_user_stats_stored(UserStatsStored_t& callback);
    std::expected<void, StarException> on_achievement_stored(UserAchievementStored_t& callback);

    std::shared_ptr<PcPlatformServicesState> m_state;
    std::uint64_t m_app_id;
    bool m_initialized = false;
    std::optional<StarException> m_error;
    SteamCallback<SteamStatisticsService, UserStatsStored_t> m_callback_user_stats_stored;
    SteamCallback<SteamStatisticsService, UserAchievementStored_t> m_callback_achievement_stored;
};

}  // namespace Star

export module star.statistics_service_pc_steam;

export namespace Star {
using ::Star::SteamStatisticsService;
}
