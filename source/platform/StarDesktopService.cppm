module;

import std;
import star.string;

namespace Star {

class DesktopService {
public:
    ~DesktopService() = default;

    // Submits an open request; the provider does not confirm that the page was displayed.
    virtual void open_url(String const& url) = 0;
};

}  // namespace Star

export module star.desktop_service;

export namespace Star {
using ::Star::DesktopService;
}
