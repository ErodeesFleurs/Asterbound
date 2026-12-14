module;

#include "steam/steam_api.h"
import std;
import star.format;
import star.json;
import star.string;
import star.statistics_service;
import star.steam_dispatch;

namespace Star {
struct PcPlatformServicesState;

class SteamStatisticsService : public StatisticsService {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    SteamStatisticsService(ConstructionKey, std::shared_ptr<PcPlatformServicesState> state);
    [[nodiscard]] static std::expected<std::shared_ptr<SteamStatisticsService>, StarException>
    create(std::shared_ptr<PcPlatformServicesState> state);

    [[nodiscard]] std::expected<bool, StarException> status() const override;
    bool supports_events() const override;

    [[nodiscard]] std::expected<bool, StarException>
    set_stat(String const& name, String const& type, Json const& value) override;
    Json get_stat(String const& name, String const& type, Json fallback) const override;

    bool report_event(String const& name, Json const& fields) override;

    [[nodiscard]] std::expected<UnlockResult, StarException>
    unlock_achievement(String const& name) override;
    StringSet achievements_unlocked() const override;

    [[nodiscard]] std::expected<void, StarException> refresh() override;
    [[nodiscard]] std::expected<void, StarException> flush() override;
    bool reset() override;
private:
    void read_achievements_(StringSet* unlocked) const;
    std::expected<void, StarException> on_user_stats_stored_(UserStatsStored_t& callback);
    std::expected<void, StarException> on_achievement_stored_(UserAchievementStored_t& callback);

    std::shared_ptr<PcPlatformServicesState> state_;
    std::uint64_t appId_;
    std::expected<bool, StarException> status_ = false;
    mutable StringSet achievementNames_;
    StringSet retryingUnlocks_;
    SteamCallback<SteamStatisticsService, UserStatsStored_t> callbackUserStatsStored_;
    SteamCallback<SteamStatisticsService, UserAchievementStored_t> callbackAchievementStored_;
};

}  // namespace Star

export module star.statistics_service_pc_steam;

export namespace Star {
using ::Star::SteamStatisticsService;
}
