import std;
import star.io_device;
import star.string;
import star.buffer;
import star.format;

import star.byte_array;
namespace Star {
namespace {
std::expected<std::size_t, StarException>
buffer_seek_position(std::size_t current, std::size_t size, StreamOffset offset, IOSeek mode) {
    StreamOffset base = 0;
    if (mode == IOSeek::Relative)
        base = current;
    else if (mode == IOSeek::End) {
        if (!std::in_range<StreamOffset>(size))
            return std::unexpected(IOException("Error, seek position out of range"));
        base = size;
        if (offset == std::numeric_limits<StreamOffset>::min())
            return std::unexpected(IOException("Error, seek position out of range"));
        offset = -offset;
    }
    if ((offset > 0 && base > std::numeric_limits<StreamOffset>::max() - offset) ||
        (offset < 0 && (offset == std::numeric_limits<StreamOffset>::min() || base < -offset)))
        return std::unexpected(IOException("Error, seek position out of range"));
    auto position = base + offset;
    if (position < 0 || !std::in_range<std::size_t>(position))
        return std::unexpected(IOException("Error, seek position out of range"));
    return static_cast<std::size_t>(position);
}
}  // namespace

Buffer::Buffer() : pos_(0) {
    set_mode(IOMode::ReadWrite);
}

Buffer::Buffer(std::size_t initialSize) : Buffer() {
    reset(initialSize);
}

Buffer::Buffer(ByteArray b) : Buffer() {
    reset(std::move(b));
}

Buffer::Buffer(Buffer const& buffer) : Buffer() {
    operator=(buffer);
}

Buffer::Buffer(Buffer&& buffer) : Buffer() {
    operator=(std::move(buffer));
}

[[nodiscard]] std::expected<StreamOffset, StarException> Buffer::pos() {
    return pos_;
}

[[nodiscard]] std::expected<void, StarException> Buffer::seek(StreamOffset pos, IOSeek mode) {
    auto position = buffer_seek_position(pos_, bytes_.size(), pos, mode);
    if (!position)
        return std::unexpected(std::move(position.error()));
    pos_ = *position;
    return {};
}

[[nodiscard]] std::expected<void, StarException> Buffer::resize(StreamOffset size) {
    if (size < 0 || !std::in_range<std::size_t>(size))
        return std::unexpected(IOException("Error, buffer size out of range"));
    data().resize(static_cast<std::size_t>(size));
    return {};
}

[[nodiscard]] std::expected<bool, StarException> Buffer::at_end() {
    return pos_ >= bytes_.size();
}

[[nodiscard]] std::expected<std::size_t, StarException> Buffer::read(std::span<char> data) {
    auto result = do_read_(pos_, data);
    if (!result)
        return std::unexpected(std::move(result.error()));
    pos_ += *result;
    return *result;
}

[[nodiscard]] std::expected<std::size_t, StarException> Buffer::write(std::span<char const> data) {
    auto result = do_write_(pos_, data);
    if (!result)
        return std::unexpected(std::move(result.error()));
    pos_ += *result;
    return *result;
}

[[nodiscard]] std::expected<std::size_t, StarException>
Buffer::read_absolute(StreamOffset readPosition, std::span<char> data) {
    if (readPosition < 0 || !std::in_range<std::size_t>(readPosition))
        return std::unexpected(IOException("Error, readPosition out of range"));
    return do_read_(static_cast<std::size_t>(readPosition), data);
}

[[nodiscard]] std::expected<std::size_t, StarException>
Buffer::write_absolute(StreamOffset writePosition, std::span<char const> data) {
    if (writePosition < 0 || !std::in_range<std::size_t>(writePosition))
        return std::unexpected(IOException("Error, writePosition out of range"));
    return do_write_(static_cast<std::size_t>(writePosition), data);
}

[[nodiscard]] std::expected<void, StarException> Buffer::open(IOMode mode) {
    set_mode(mode);
    if (mode & IOMode::Write && mode & IOMode::Truncate)
        bytes_.resize(0);
    if (mode & IOMode::Append)
        pos_ = bytes_.size();
    return {};
}

[[nodiscard]] std::expected<String, StarException> Buffer::device_name() const {
    return Star::format("Buffer <{:#x}>", reinterpret_cast<std::uintptr_t>(this));
}

[[nodiscard]] std::expected<StreamOffset, StarException> Buffer::size() {
    if (!std::in_range<StreamOffset>(bytes_.size()))
        return std::unexpected(IOException("Error, buffer size out of range"));
    return static_cast<StreamOffset>(bytes_.size());
}

ByteArray& Buffer::data() {
    return bytes_;
}

ByteArray const& Buffer::data() const {
    return bytes_;
}

ByteArray Buffer::take_data() {
    ByteArray ret = std::move(bytes_);
    reset(0);
    return ret;
}

std::size_t Buffer::data_size() const {
    return bytes_.size();
}

void Buffer::reserve(std::size_t size) {
    data().reserve(size);
}

void Buffer::clear() {
    pos_ = 0;
    bytes_.clear();
}

bool Buffer::empty() const {
    return bytes_.empty();
}

void Buffer::reset(std::size_t newSize) {
    pos_ = 0;
    bytes_.fill(newSize, 0);
}

void Buffer::reset(ByteArray b) {
    pos_ = 0;
    bytes_ = std::move(b);
}

Buffer& Buffer::operator=(Buffer const& buffer) = default;

Buffer& Buffer::operator=(Buffer&& buffer) {
    IODevice::operator=(buffer);
    pos_ = buffer.pos_;
    bytes_ = std::move(buffer.bytes_);

    buffer.pos_ = 0;
    buffer.bytes_ = ByteArray();

    return *this;
}

[[nodiscard]] std::expected<std::size_t, StarException> Buffer::do_read_(std::size_t pos,
                                                                         std::span<char> data) {
    auto len = data.size();
    if (len == 0)
        return 0;

    if (!is_readable())
        return std::unexpected(IOException("Error, read called on non-readable Buffer"));

    if (pos >= bytes_.size())
        return 0;

    auto source = bytes_.span().subspan(pos, std::min(bytes_.size() - pos, len));
    std::ranges::copy(source, data.begin());
    return source.size();
}

[[nodiscard]] std::expected<std::size_t, StarException>
Buffer::do_write_(std::size_t pos, std::span<char const> data) {
    auto len = data.size();
    if (len == 0)
        return 0;

    if (!is_writable())
        return std::unexpected(EofException("Error, write called on non-writable Buffer"));

    if (len > static_cast<std::size_t>(std::numeric_limits<StreamOffset>::max()) ||
        pos > static_cast<std::size_t>(std::numeric_limits<StreamOffset>::max()) - len)
        return std::unexpected(IOException("Error, write position out of range"));

    bytes_.write_from(data, pos);
    return len;
}

ExternalBuffer::ExternalBuffer() : pos_(0), bytes_() {
    set_mode(IOMode::Read);
}

ExternalBuffer::ExternalBuffer(std::span<char const> externalData) : ExternalBuffer() {
    reset(externalData);
}

[[nodiscard]] std::expected<StreamOffset, StarException> ExternalBuffer::pos() {
    return pos_;
}

[[nodiscard]] std::expected<void, StarException> ExternalBuffer::seek(StreamOffset pos,
                                                                      IOSeek mode) {
    auto position = buffer_seek_position(pos_, bytes_.size(), pos, mode);
    if (!position)
        return std::unexpected(std::move(position.error()));
    pos_ = *position;
    return {};
}

[[nodiscard]] std::expected<bool, StarException> ExternalBuffer::at_end() {
    return pos_ >= bytes_.size();
}

[[nodiscard]] std::expected<std::size_t, StarException> ExternalBuffer::read(std::span<char> data) {
    auto result = do_read_(pos_, data);
    if (!result)
        return std::unexpected(std::move(result.error()));
    pos_ += *result;
    return *result;
}

[[nodiscard]] std::expected<std::size_t, StarException>
ExternalBuffer::write(std::span<char const>) {
    return std::unexpected(IOException("Error, ExternalBuffer is not writable"));
}

[[nodiscard]] std::expected<std::size_t, StarException>
ExternalBuffer::read_absolute(StreamOffset readPosition, std::span<char> data) {
    if (readPosition < 0 || !std::in_range<std::size_t>(readPosition))
        return std::unexpected(IOException("Error, readPosition out of range"));
    return do_read_(static_cast<std::size_t>(readPosition), data);
}

[[nodiscard]] std::expected<std::size_t, StarException>
ExternalBuffer::write_absolute(StreamOffset, std::span<char const>) {
    return std::unexpected(IOException("Error, ExternalBuffer is not writable"));
}

[[nodiscard]] std::expected<String, StarException> ExternalBuffer::device_name() const {
    return Star::format("ExternalBuffer <{:#x}>", reinterpret_cast<std::uintptr_t>(this));
}

[[nodiscard]] std::expected<StreamOffset, StarException> ExternalBuffer::size() {
    if (!std::in_range<StreamOffset>(bytes_.size()))
        return std::unexpected(IOException("Error, buffer size out of range"));
    return static_cast<StreamOffset>(bytes_.size());
}

std::size_t ExternalBuffer::data_size() const {
    return bytes_.size();
}

bool ExternalBuffer::empty() const {
    return bytes_.empty();
}

ExternalBuffer::operator bool() const {
    return !bytes_.empty();
}

void ExternalBuffer::reset(std::span<char const> externalData) {
    pos_ = 0;
    bytes_ = externalData;
}

[[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException> Buffer::clone() {
    auto cloned = std::make_unique<Buffer>(*this);
    // Reset position to 0 while preserving mode and data.
    cloned->pos_ = 0;
    return cloned;
}

[[nodiscard]] std::expected<std::unique_ptr<IODevice>, StarException> ExternalBuffer::clone() {
    return std::make_unique<ExternalBuffer>(*this);
}

[[nodiscard]] std::expected<std::size_t, StarException>
ExternalBuffer::do_read_(std::size_t pos, std::span<char> data) {
    auto len = data.size();
    if (!is_readable())
        return std::unexpected(IOException("Error, read called on non-readable Buffer"));
    if (len == 0)
        return 0;

    if (pos >= bytes_.size())
        return 0;

    auto source = bytes_.subspan(pos, std::min(bytes_.size() - pos, len));
    std::ranges::copy(source, data.begin());
    return source.size();
}

}  // namespace Star
