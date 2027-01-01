import std;
import star.io_device;
import star.string;
import star.format;
import star.byte_array;

namespace Star {

IODevice::IODevice(IOMode mode) : mode_(mode) {}
IODevice::~IODevice() = default;

std::expected<void, StarException> IODevice::resize(StreamOffset) {
    return std::unexpected(IOException("resize not supported"));
}

std::expected<void, StarException> IODevice::read_full(std::span<char> data) {
    auto count = read(data);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count != data.size()) {
        auto end = at_end();
        if (!end)
            return std::unexpected(std::move(end.error()));
        if (*end)
            return std::unexpected(
                EofException("Failed to read full buffer in read_full, eof reached."));
        return std::unexpected(IOException("Failed to read full buffer in read_full"));
    }
    return {};
}

std::expected<void, StarException> IODevice::write_full(std::span<char const> data) {
    auto count = write(data);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count != data.size()) {
        auto end = at_end();
        if (!end)
            return std::unexpected(std::move(end.error()));
        if (*end)
            return std::unexpected(
                EofException("Failed to write full buffer in write_full, eof reached."));
        return std::unexpected(IOException("Failed to write full buffer in write_full"));
    }
    return {};
}

std::expected<void, StarException> IODevice::open(IOMode mode) {
    if (mode != mode_) {
        auto name = device_name();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return std::unexpected(IOException::format("Cannot reopen device '{}'", *name));
    }
    return {};
}

std::expected<void, StarException> IODevice::close() {
    mode_ = IOMode::Closed;
    return {};
}

std::expected<void, StarException> IODevice::sync() {
    return {};
}

std::expected<String, StarException> IODevice::device_name() const {
    return Star::format("IODevice <{}>", (void*)this);
}

std::expected<bool, StarException> IODevice::at_end() {
    auto position = pos();
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto length = size();
    if (!length)
        return std::unexpected(std::move(length.error()));
    return *position >= *length;
}

std::expected<StreamOffset, StarException> IODevice::size() {
    auto stored = pos();
    if (!stored)
        return std::unexpected(IOException("Cannot call size() on IODevice", stored.error()));
    auto moved = seek(0, IOSeek::End);
    if (!moved)
        return std::unexpected(IOException("Cannot call size() on IODevice", moved.error()));
    auto length = pos();
    auto restored = seek(*stored);
    if (!length)
        return std::unexpected(IOException("Cannot call size() on IODevice", length.error()));
    if (!restored)
        return std::unexpected(
            IOException("Cannot restore position after size() on IODevice", restored.error()));
    return *length;
}

std::expected<std::size_t, StarException> IODevice::read_absolute(StreamOffset readPosition,
                                                                  std::span<char> data) {
    auto stored = pos();
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    if (auto moved = seek(readPosition); !moved)
        return std::unexpected(std::move(moved.error()));
    auto count = read(data);
    auto restored = seek(*stored);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!restored)
        return std::unexpected(std::move(restored.error()));
    return *count;
}

std::expected<std::size_t, StarException> IODevice::write_absolute(StreamOffset writePosition,
                                                                   std::span<char const> data) {
    auto stored = pos();
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    if (auto moved = seek(writePosition); !moved)
        return std::unexpected(std::move(moved.error()));
    auto count = write(data);
    auto restored = seek(*stored);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!restored)
        return std::unexpected(std::move(restored.error()));
    return *count;
}

namespace {
constexpr bool absolute_range_fits(StreamOffset position, std::size_t size) noexcept {
    // The last byte may be at the maximum offset; no end cursor is needed.
    return !size || (std::in_range<StreamOffset>(size - 1) &&
                     position <= std::numeric_limits<StreamOffset>::max() -
                                     static_cast<StreamOffset>(size - 1));
}
}  // namespace

std::expected<void, StarException> IODevice::read_full_absolute(StreamOffset position,
                                                                std::span<char> data) {
    if (!absolute_range_fits(position, data.size()))
        return std::unexpected(IOException("Absolute read position overflow"));
    while (!data.empty()) {
        auto count = read_absolute(position, data);
        if (!count)
            return std::unexpected(std::move(count.error()));
        if (*count == 0 || *count > data.size())
            return std::unexpected(IOException("Failed to read full buffer in read_full_absolute"));
        data = data.subspan(*count);
        if (!data.empty())
            position += static_cast<StreamOffset>(*count);
    }
    return {};
}

std::expected<void, StarException> IODevice::write_full_absolute(StreamOffset position,
                                                                 std::span<char const> data) {
    if (!absolute_range_fits(position, data.size()))
        return std::unexpected(IOException("Absolute write position overflow"));
    while (!data.empty()) {
        auto count = write_absolute(position, data);
        if (!count)
            return std::unexpected(std::move(count.error()));
        if (*count == 0 || *count > data.size())
            return std::unexpected(
                IOException("Failed to write full buffer in write_full_absolute"));
        data = data.subspan(*count);
        if (!data.empty())
            position += static_cast<StreamOffset>(*count);
    }
    return {};
}

std::expected<ByteArray, StarException> IODevice::read_bytes(std::size_t size) {
    ByteArray bytes;
    bytes.resize(size);
    if (size) {
        if (auto result = read_full(bytes); !result)
            return std::unexpected(std::move(result.error()));
    }
    return bytes;
}

std::expected<void, StarException> IODevice::write_bytes(ByteArray const& bytes) {
    return write_full(bytes);
}

std::expected<ByteArray, StarException> IODevice::read_bytes_absolute(StreamOffset position,
                                                                      std::size_t size) {
    ByteArray bytes;
    bytes.resize(size);
    if (size) {
        if (auto result = read_full_absolute(position, bytes); !result)
            return std::unexpected(std::move(result.error()));
    }
    return bytes;
}

void IODevice::set_mode(IOMode mode) {
    mode_ = mode;
}
IODevice::IODevice(IODevice const& rhs) : mode_(rhs.mode()) {}
IODevice& IODevice::operator=(IODevice const& rhs) {
    mode_ = rhs.mode();
    return *this;
}

}  // namespace Star
