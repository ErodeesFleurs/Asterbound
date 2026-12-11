#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
import std;
import star.application;
import star.string;
import star.list;
import star.format;
import star.platform_services_pc;
import star.user_generated_content_service;
import star.user_generated_content_service_pc_steam;

namespace Star {
namespace {

void query_subscriptions(ISteamUGC* ugc, List<PublishedFileId_t>& ids) {
    auto count = SteamAPI_ISteamUGC_GetNumSubscribedItems(ugc, false);
    ids.resize(count);
    if (count)
        ids.resize(SteamAPI_ISteamUGC_GetSubscribedItems(ugc, ids.data(), count, false));
}

bool needs_download(uint32 itemState) {
    return !(itemState & k_EItemStateInstalled) || (itemState & k_EItemStateNeedsUpdate);
}

}  // namespace

SteamUserGeneratedContentService::SteamUserGeneratedContentService(
    std::shared_ptr<PcPlatformServicesState> state)
    : state_(std::move(state)),
      appId_(SteamAPI_ISteamUtils_GetAppID(SteamAPI_SteamUtils())),
      callbackDownloadResult_(state_->steamDispatch, *this,
                              &SteamUserGeneratedContentService::on_download_result_) {}

List<UserGeneratedContentService::Content>
SteamUserGeneratedContentService::subscribed_content() const {
    auto* ugc = SteamAPI_SteamUGC();
    List<PublishedFileId_t> ids;
    query_subscriptions(ugc, ids);
    List<Content> content;
    content.reserve(ids.size());
    for (auto id : ids) {
        auto& [contentId, directory] = content.emplace_back(String(Star::to_string(id)));
        if (SteamAPI_ISteamUGC_GetItemState(ugc, id) & k_EItemStateInstalled) {
            char path[4096];
            if (SteamAPI_ISteamUGC_GetItemInstallInfo(ugc, id, nullptr, path, sizeof(path),
                                                      nullptr)) {
                directory->emplace(path);
            } else {
                directory = std::unexpected(
                    ApplicationException::
                        format("Steam could not obtain installation info for content {}",
                               contentId));
            }
        }
    }
    return content;
}

std::expected<UserGeneratedContentService::UGCState, StarException>
SteamUserGeneratedContentService::trigger_content_download() {
    if (downloadError_)
        return std::unexpected(*downloadError_);
    auto* ugc = SteamAPI_SteamUGC();
    auto& ids = subscriptionIds_;
    query_subscriptions(ugc, ids);

    if (std::exchange(hasPendingFailure_, false)) {
        // A failed callback can arrive before the next poll notices an unsubscribe.
        for (auto id : ids) {
            auto entry = downloadStates_.find(id);
            if (entry == downloadStates_.end())
                continue;
            auto result = entry->second.result;
            if (result && *result != k_EResultOK) {
                downloadError_ =
                    ApplicationException::format("Steam download of content {} failed with code {}",
                                                 id, static_cast<int>(*result));
                return std::unexpected(*downloadError_);
            }
        }
    }

    auto requiresDownload = [&](auto id) {
        return needs_download(SteamAPI_ISteamUGC_GetItemState(ugc, id));
    };
    auto firstNeeded = ids.end();
    if (!std::exchange(checkedUgc_, true)) {
        firstNeeded = std::ranges::find_if(ids, requiresDownload);
        if (firstNeeded == ids.end())
            return UGCState::NoDownload;
    }

    subscriptionMark_ = !subscriptionMark_;
    bool waiting = false;
    for (auto it = ids.begin(); it != ids.end(); ++it) {
        auto id = *it;
        auto [entry, inserted] = downloadStates_.try_emplace(id);
        auto& [result, mark] = entry->second;
        mark = subscriptionMark_;
        if (inserted) {
            // On the first poll the prefix, including the first stale item, is known.
            bool required = firstNeeded != ids.end() && it <= firstNeeded ? it == firstNeeded
                                                                          : requiresDownload(id);
            if (required) {
                if (!SteamAPI_ISteamUGC_DownloadItem(ugc, id, true)) {
                    downloadError_ =
                        ApplicationException::format("Steam rejected download of content {}", id);
                    return std::unexpected(*downloadError_);
                }
                auto itemState = SteamAPI_ISteamUGC_GetItemState(ugc, id);
                if (!needs_download(itemState) &&
                    !(itemState & (k_EItemStateDownloading | k_EItemStateDownloadPending)))
                    result = k_EResultOK;
            } else {
                result = k_EResultOK;
            }
        }
        waiting |= !result.has_value();
    }

    // The map contains the union of the previous and current subscription snapshots.
    if (ids.size() < downloadStates_.size()) {
        for (auto entry = downloadStates_.begin(); entry != downloadStates_.end();) {
            if (entry->second.subscriptionMark != subscriptionMark_)
                entry = downloadStates_.erase(entry);
            else
                ++entry;
        }
    }
    return waiting ? UGCState::InProgress : UGCState::Finished;
}

std::expected<void, StarException>
SteamUserGeneratedContentService::on_download_result_(DownloadItemResult_t& result) {
    if (result.m_unAppID != appId_ || downloadError_)
        return {};
    auto entry = downloadStates_.find(result.m_nPublishedFileId);
    if (entry == downloadStates_.end() || entry->second.result)
        return {};
    entry->second.result = result.m_eResult;
    hasPendingFailure_ |= result.m_eResult != k_EResultOK;
    return {};
}

}  // namespace Star
