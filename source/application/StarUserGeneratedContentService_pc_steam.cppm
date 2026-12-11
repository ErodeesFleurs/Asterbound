module;

#include "steam/steam_api.h"
import std;
import star.format;
import star.list;
import star.map;
import star.user_generated_content_service;
import star.platform_services_pc;
import star.steam_dispatch;

namespace Star {

class SteamUserGeneratedContentService final : public UserGeneratedContentService {
public:
    SteamUserGeneratedContentService(std::shared_ptr<PcPlatformServicesState> state);

    [[nodiscard]] List<Content> subscribed_content() const override;
    [[nodiscard]] std::expected<UserGeneratedContentService::UGCState, StarException>
    trigger_content_download() override;
private:
    std::expected<void, StarException> on_download_result_(DownloadItemResult_t& result);

    struct DownloadState {
        std::optional<EResult> result;
        bool subscriptionMark = false;
    };

    std::shared_ptr<PcPlatformServicesState> state_;
    AppId_t appId_;
    SteamCallback<SteamUserGeneratedContentService, DownloadItemResult_t> callbackDownloadResult_;

    List<PublishedFileId_t> subscriptionIds_;
    HashMap<PublishedFileId_t, DownloadState> downloadStates_;
    std::optional<StarException> downloadError_;

    bool checkedUgc_ = false;
    bool subscriptionMark_ = false;
    bool hasPendingFailure_ = false;
};

}  // namespace Star

export module star.user_generated_content_service_pc_steam;

export namespace Star {
using ::Star::SteamUserGeneratedContentService;
}
