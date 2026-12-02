module;
#define OV_EXCLUDE_STATIC_CALLBACKS
#include "vorbis/codec.h"
#include "vorbis/vorbisfile.h"
import std;
import star.io_device;
import star.format;

export module star.io_device_callbacks;

export namespace Star {

// Native Vorbis callbacks return native sentinels. The owning C++ boundary must
// consume take_error() after each codec call before interpreting codec statuses.
// Borrows its device; device and adapter addresses stay fixed until codec teardown.
class IODeviceCallbacks {
public:
    [[nodiscard]] static std::expected<IODeviceCallbacks, StarException> create(IODevice& device);
    IODeviceCallbacks(IODeviceCallbacks const&) = delete;
    IODeviceCallbacks& operator=(IODeviceCallbacks const&) = delete;
    IODeviceCallbacks(IODeviceCallbacks&&) = default;
    IODeviceCallbacks& operator=(IODeviceCallbacks&&) = default;

    [[nodiscard]] std::optional<StarException> take_error();

    [[nodiscard]] static constexpr ov_callbacks callbacks() noexcept {
        return {.read_func = read_, .seek_func = seek_, .close_func = nullptr, .tell_func = tell_};
    }
private:
    static std::size_t read_(void* destination, std::size_t size, std::size_t count, void* source);
    static int seek_(void* source, ogg_int64_t offset, int whence);
    static long tell_(void* source);

    explicit IODeviceCallbacks(IODevice& device) : device_(device) {}
    std::reference_wrapper<IODevice> device_;
    std::optional<StarException> error_;
};

}  // namespace Star

namespace Star {

std::expected<IODeviceCallbacks, StarException> IODeviceCallbacks::create(IODevice& device) {
    if (!device.is_open()) {
        auto opened = device.open(IOMode::Read);
        if (!opened)
            return std::unexpected(std::move(opened.error()));
    }
    return IODeviceCallbacks(device);
}

std::optional<StarException> IODeviceCallbacks::take_error() {
    return std::exchange(error_, std::nullopt);
}

std::size_t IODeviceCallbacks::read_(void* destination, std::size_t size, std::size_t count,
                                     void* source) {
    auto& state = *static_cast<IODeviceCallbacks*>(source);
    if (state.error_ || !size || !count)
        return 0;
    if (count > std::numeric_limits<std::size_t>::max() / size) {
        state.error_ = IOException("Vorbis read request exceeds addressable size");
        return 0;
    }
    auto read = state.device_.get().read({static_cast<char*>(destination), size * count});
    if (!read) {
        state.error_ = std::move(read.error());
        return 0;
    }
    return *read / size;
}

int IODeviceCallbacks::seek_(void* source, ogg_int64_t offset, int whence) {
    auto& state = *static_cast<IODeviceCallbacks*>(source);
    if (state.error_)
        return -1;
    if (whence < IOSeek::Absolute || whence > IOSeek::End) {
        state.error_ = IOException("Invalid Vorbis seek origin");
        return -1;
    }
    auto moved = state.device_.get().seek(offset, static_cast<IOSeek>(whence));
    if (!moved) {
        state.error_ = std::move(moved.error());
        return -1;
    }
    return 0;
}

long IODeviceCallbacks::tell_(void* source) {
    auto& state = *static_cast<IODeviceCallbacks*>(source);
    if (state.error_)
        return -1;
    auto position = state.device_.get().pos();
    if (!position) {
        state.error_ = std::move(position.error());
        return -1;
    }
    if (*position < 0 || *position > std::numeric_limits<long>::max()) {
        state.error_ = IOException("Vorbis stream position exceeds callback range");
        return -1;
    }
    return static_cast<long>(*position);
}

}  // namespace Star
