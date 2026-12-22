#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
import std;
import star.format;
import star.json;
import star.math_common;
import star.string;
import star.application;
import star.statistics_service;
import star.steam_dispatch;

import star.platform_services_pc;
import star.statistics_service_pc_steam;
import star.logging;

namespace Star {

SteamStatisticsService::SteamStatisticsService(ConstructionKey,
                                               std::shared_ptr<PcPlatformServicesState> state)
    : state_(std::move(state)),
      appId_(SteamAPI_ISteamUtils_GetAppID(SteamAPI_SteamUtils())),
      callbackUserStatsStored_(state_->steamDispatch, *this,
                               &SteamStatisticsService::on_user_stats_stored_),
      callbackAchievementStored_(state_->steamDispatch, *this,
                                 &SteamStatisticsService::on_achievement_stored_) {}

std::expected<std::shared_ptr<SteamStatisticsService>, StarException>
SteamStatisticsService::create(std::shared_ptr<PcPlatformServicesState> state) {
    auto service = std::make_shared<SteamStatisticsService>(ConstructionKey{}, std::move(state));
    auto refreshed = service->refresh();
    if (!refreshed) {
        auto logged = service->state_->logger.error("Steam statistics unavailable: {}",
                                                    refreshed.error().what());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return service;
}

std::expected<bool, StarException> SteamStatisticsService::status() const {
    return status_;
}

bool SteamStatisticsService::supports_events() const {
    return false;
}

namespace {

char const* steam_api_name(String const& name) {
    auto const& bytes = name.utf8();
    return bytes.contains('\0') ? nullptr : bytes.c_str();
}

}  // namespace

std::expected<bool, StarException>
SteamStatisticsService::set_stat(String const& name, String const& type, Json const& value) {
    auto const apiName = steam_api_name(name);
    if (!apiName)
        return false;

    if (type == "int") {
        auto converted = value.as<std::int64_t>();
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        if (!std::in_range<std::int32_t>(*converted))
            return false;
        return SteamAPI_ISteamUserStats_SetStatInt32(SteamAPI_SteamUserStats(), apiName,
                                                     static_cast<std::int32_t>(*converted));
    }
    if (type == "float") {
        auto converted = value.as<double>();
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        constexpr double MAX = std::numeric_limits<float>::max();
        if (!is_finite(*converted) || *converted < -MAX || *converted > MAX)
            return false;
        return SteamAPI_ISteamUserStats_SetStatFloat(SteamAPI_SteamUserStats(), apiName,
                                                     static_cast<float>(*converted));
    }
    return false;
}

Json SteamStatisticsService::get_stat(String const& name, String const& type, Json fallback) const {
    auto const apiName = steam_api_name(name);
    if (!apiName)
        return fallback;

    if (type == "int") {
        std::int32_t intValue = 0;
        if (SteamAPI_ISteamUserStats_GetStatInt32(SteamAPI_SteamUserStats(), apiName, &intValue))
            return Json(intValue);
    }

    if (type == "float") {
        float floatValue = 0.0f;
        if (SteamAPI_ISteamUserStats_GetStatFloat(SteamAPI_SteamUserStats(), apiName, &floatValue))
            return Json(floatValue);
    }

    return fallback;
}

bool SteamStatisticsService::report_event(String const&, Json const&) {
    // Steam doesn't support events
    return false;
}

std::expected<StatisticsService::UnlockResult, StarException>
SteamStatisticsService::unlock_achievement(String const& name) {
    auto const apiName = steam_api_name(name);
    if (!apiName)
        return UnlockResult::Rejected;
    // Even vanilla defines local achievements that Steam never published.
    // Only a complete catalog can distinguish these from a temporary SDK failure.
    if (achievementNames_.empty())
        read_achievements_(nullptr);
    if (!achievementNames_.empty() && !achievementNames_.contains(name)) {
        retryingUnlocks_.erase(name);
        return UnlockResult::Rejected;
    }
    if (SteamAPI_ISteamUserStats_SetAchievement(SteamAPI_SteamUserStats(), apiName)) {
        retryingUnlocks_.erase(name);
        return UnlockResult::Accepted;
    }
    if (!retryingUnlocks_.contains(name)) {
        auto logged = state_->logger.warn("Cannot set Steam achievement {}; will retry", name);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        retryingUnlocks_.add(name);
    }
    return UnlockResult::Retry;
}

void SteamStatisticsService::read_achievements_(StringSet* unlocked) const {
    auto const stats = SteamAPI_SteamUserStats();
    auto const count = SteamAPI_ISteamUserStats_GetNumAchievements(stats);
    achievementNames_.clear();
    for (std::uint32_t i = 0; i < count; ++i) {
        auto const name = SteamAPI_ISteamUserStats_GetAchievementName(stats, i);
        if (!name || !*name)
            continue;
        auto entry = achievementNames_.emplace(std::string_view(name)).first;
        bool achieved = false;
        if (unlocked && SteamAPI_ISteamUserStats_GetAchievement(stats, name, &achieved) && achieved)
            unlocked->add(*entry);
    }
    if (achievementNames_.size() != count)
        achievementNames_.clear();
}

StringSet SteamStatisticsService::achievements_unlocked() const {
    StringSet unlocked;
    read_achievements_(&unlocked);
    return unlocked;
}

std::expected<void, StarException> SteamStatisticsService::refresh() {
    if (!SteamAPI_ISteamUser_BLoggedOn(SteamAPI_SteamUser())) {
        status_ = std::unexpected(ApplicationException("Not logged in"));
        return std::unexpected(status_.error());
    }
    // Steamworks 1.61+ preloads local stats and achievements before launch.
    achievementNames_.clear();
    status_ = true;
    return {};
}

std::expected<void, StarException> SteamStatisticsService::flush() {
    if (!SteamAPI_ISteamUserStats_StoreStats(SteamAPI_SteamUserStats()))
        return std::unexpected(ApplicationException("Steam StoreStats was rejected"));
    return {};
}

bool SteamStatisticsService::reset() {
    if (!SteamAPI_ISteamUserStats_ResetAllStats(SteamAPI_SteamUserStats(), true))
        return false;
    retryingUnlocks_.clear();
    return true;
}

std::expected<void, StarException>
SteamStatisticsService::on_user_stats_stored_(UserStatsStored_t& callback) {
    if (callback.m_nGameID != appId_)
        return {};

    if (callback.m_eResult == k_EResultOK) {
        return state_->logger.debug("Steam StoreStats successful");
    }

    if (callback.m_eResult == k_EResultInvalidParam) {
        // Steam reverted one or more stale stats or values that violated a constraint.
        return state_->logger.info("Steam StoreStats: Some stats were rejected by Steam");
    }

    status_ = std::unexpected(ApplicationException::format("Steam StoreStats failed with code {}",
                                                           static_cast<int>(callback.m_eResult)));
    return {};
}

std::expected<void, StarException>
SteamStatisticsService::on_achievement_stored_(UserAchievementStored_t& callback) {
    if (callback.m_nGameID != appId_)
        return {};

    return state_->logger.debug("Steam achievement {} stored successfully",
                                callback.m_rgchAchievementName);
}

}  // namespace Star
