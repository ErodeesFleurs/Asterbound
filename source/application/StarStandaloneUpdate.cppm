module;
#include "SDL3/SDL_process.h"
import std;
import star.application_controller;
import star.string;

export module star.standalone_update;

export namespace Star {

// Owned exclusively by the client logic thread, including all pipe operations.
class StandaloneUpdate {
public:
    void capture_launch(StringList const& arguments);
    StandaloneUpdateState state() const {
        return state_;
    }
    void start(String const& targetVersion);
    // True only after a complete COMMIT was written; the caller must then quit.
    bool poll();
    void cancel();
    void shutdown() {
        process_.reset();
    }
private:
    void close_input_(StandaloneUpdateState afterExit);

    StandaloneUpdateState state_ = StandaloneUpdateState::Unsupported;
#ifdef STAR_SYSTEM_WINDOWS
    std::filesystem::path tempDirectory_;
#endif
    StandaloneUpdateState afterExit_ = StandaloneUpdateState::Failed;
    std::filesystem::path client_;
    String workingDirectory_;
    StringList arguments_;
    std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> process_{nullptr,
                                                                         SDL_DestroyProcess};
    std::size_t readyBytes_ = 0;
};

}  // namespace Star
