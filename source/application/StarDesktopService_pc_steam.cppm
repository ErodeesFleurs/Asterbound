module;

import std;
import star.string;
import star.desktop_service;


namespace Star {
struct PcPlatformServicesState;

class SteamDesktopService final : public DesktopService {
public:
    SteamDesktopService(std::shared_ptr<PcPlatformServicesState> state);

    void open_url(String const& url) override;
private:
    std::shared_ptr<PcPlatformServicesState> state_;
};

}  // namespace Star

export module star.desktop_service_pc_steam;

export namespace Star {
using ::Star::SteamDesktopService;
}
