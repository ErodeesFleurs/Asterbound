#ifdef STAR_ENABLE_STEAM_INTEGRATION
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
#endif
import star.string;
import star.desktop_service_pc_steam;

namespace Star {

void SteamDesktopService::open_url(String const& url) {
    SteamAPI_ISteamFriends_ActivateGameOverlayToWebPage(
        SteamAPI_SteamFriends(), url.utf8().c_str(), k_EActivateGameOverlayToWebPageMode_Default);
}

}  // namespace Star
