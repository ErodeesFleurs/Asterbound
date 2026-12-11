module;
import std;
import star.string;
import star.application;

namespace Star {
int run_main_application(std::unique_ptr<Application> application, StringList cmdLineArgs);
}

export module star.main_application;

export namespace Star {
using ::Star::run_main_application;
}
