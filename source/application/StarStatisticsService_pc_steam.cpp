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
import star.statistics_service_pc_steam;
import star.logging;

namespace Star {

SteamStatisticsService::SteamStatisticsService(ConstructionKey,
                                               std::shared_ptr<PcPlatformServicesState> state)
    : m_state(std::move(state)),
      m_app_id(SteamAPI_ISteamUtils_GetAppID(SteamAPI_SteamUtils())),
      m_callback_user_stats_stored(m_state->steamDispatch, *this,
                                   &SteamStatisticsService::on_user_stats_stored),
      m_callback_achievement_stored(m_state->steamDispatch, *this,
                                    &SteamStatisticsService::on_achievement_stored) {}

std::expected<std::shared_ptr<SteamStatisticsService>, StarException>
SteamStatisticsService::create(std::shared_ptr<PcPlatformServicesState> state) {
    auto service = std::make_shared<SteamStatisticsService>(ConstructionKey{}, std::move(state));
    auto refreshed = service->refresh();
    if (!refreshed) {
        auto logged = service->m_state->logger.error("Steam statistics unavailable: {}",
                                                     refreshed.error().what());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return service;
}

bool SteamStatisticsService::initialized() const {
    return m_initialized;
}

std::optional<StarException> SteamStatisticsService::error() const {
    return m_error;
}

std::expected<bool, StarException>
SteamStatisticsService::set_stat(String const& name, String const& type, Json const& value) {
    if (type == "int") {
        auto converted = value.to_int();
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        if (!std::in_range<std::int32_t>(*converted))
            return false;
        return SteamAPI_ISteamUserStats_SetStatInt32(SteamAPI_SteamUserStats(), name.utf8().c_str(),
                                                     static_cast<std::int32_t>(*converted));
    }
    if (type == "float") {
        auto converted = value.to_float();
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        return SteamAPI_ISteamUserStats_SetStatFloat(SteamAPI_SteamUserStats(), name.utf8().c_str(),
                                                     *converted);
    }
    return false;
}

Json SteamStatisticsService::get_stat(String const& name, String const& type, Json fallback) const {
    if (type == "int") {
        std::int32_t int_value = 0;
        if (SteamAPI_ISteamUserStats_GetStatInt32(SteamAPI_SteamUserStats(), name.utf8().c_str(),
                                                  &int_value))
            return Json(int_value);
    }

    if (type == "float") {
        float float_value = 0.0f;
        if (SteamAPI_ISteamUserStats_GetStatFloat(SteamAPI_SteamUserStats(), name.utf8().c_str(),
                                                  &float_value))
            return Json(float_value);
    }

    return fallback;
}

bool SteamStatisticsService::report_event(String const&, Json const&) {
    // Steam doesn't support events
    return false;
}

std::expected<bool, StarException> SteamStatisticsService::unlock_achievement(String const& name) {
    if (!SteamAPI_ISteamUserStats_SetAchievement(SteamAPI_SteamUserStats(), name.utf8().c_str())) {
        auto logged = m_state->logger.error("Cannot set Steam achievement {}", name);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return false;
    }
    return true;
}

StringSet SteamStatisticsService::achievements_unlocked() const {
    StringSet achievements;
    auto const count = SteamAPI_ISteamUserStats_GetNumAchievements(SteamAPI_SteamUserStats());
    for (std::uint32_t i = 0; i < count; ++i) {
        String achievement(std::string_view(
            SteamAPI_ISteamUserStats_GetAchievementName(SteamAPI_SteamUserStats(), i)));

        bool unlocked = false;
        if (SteamAPI_ISteamUserStats_GetAchievement(SteamAPI_SteamUserStats(),
                                                    achievement.utf8().c_str(), &unlocked) &&
            unlocked) {
            achievements.add(std::move(achievement));
        }
    }
    return achievements;
}

std::expected<void, StarException> SteamStatisticsService::refresh() {
    if (!SteamAPI_ISteamUser_BLoggedOn(SteamAPI_SteamUser())) {
        m_error = ApplicationException("Not logged in");
        return std::unexpected(*m_error);
    }
    // Steamworks 1.61+ preloads local stats and achievements before launch.
    m_initialized = true;
    m_error.reset();
    return {};
}

std::expected<void, StarException> SteamStatisticsService::flush() {
    if (!SteamAPI_ISteamUserStats_StoreStats(SteamAPI_SteamUserStats()))
        return std::unexpected(ApplicationException("Steam StoreStats was rejected"));
    return {};
}

bool SteamStatisticsService::reset() {
    return SteamAPI_ISteamUserStats_ResetAllStats(SteamAPI_SteamUserStats(), true);
}

std::expected<void, StarException>
SteamStatisticsService::on_user_stats_stored(UserStatsStored_t& callback) {
    if (callback.m_nGameID != m_app_id)
        return {};

    if (callback.m_eResult == k_EResultOK) {
        return m_state->logger.debug("Steam StoreStats successful");
    }

    if (callback.m_eResult == k_EResultInvalidParam) {
        // Steam reverted one or more stale stats or values that violated a constraint.
        return m_state->logger.info("Steam StoreStats: Some stats were rejected by Steam");
    }

    m_error = ApplicationException::format("Steam StoreStats failed with code {}",
                                           static_cast<int>(callback.m_eResult));
    return {};
}

std::expected<void, StarException>
SteamStatisticsService::on_achievement_stored(UserAchievementStored_t& callback) {
    if (callback.m_nGameID != m_app_id)
        return {};

    return m_state->logger.debug("Steam achievement {} stored successfully",
                                 callback.m_rgchAchievementName);
}

}  // namespace Star
