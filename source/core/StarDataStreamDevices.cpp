import star.data_stream_devices;
import std;
import star.io_device;
import star.data_stream;
import star.buffer;

import star.byte_array;
import star.format;
import star.vlq;
import star.memory;
namespace Star {

std::expected<std::size_t, StarException> DataStreamReader::read_vlq_u(std::uint64_t& value) {
    auto position = buffer_.pos();
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto bytes = buffer_.span();
    if (!buffer_.is_readable() || *position < 0 || std::uint64_t(*position) >= bytes.size())
        return DataStream::read_vlq_u(value);
    bytes = bytes.subspan(static_cast<std::size_t>(*position));
    std::uint64_t decoded = 0;
    auto count = Star::read_vlq_u(decoded, bytes);
    auto consumed = count == npos ? std::min(bytes.size(), MAX_VLQ_BYTES) : count;
    auto advanced = buffer_.seek(static_cast<StreamOffset>(consumed), IOSeek::Relative);
    if (!advanced)
        return std::unexpected(std::move(advanced.error()));
    if (count != npos) {
        value = decoded;
        return consumed;
    }
    if (consumed == MAX_VLQ_BYTES)
        return std::unexpected(DataStreamException("Error reading VLQ encoded integer!"));
    // The old byte-wise path attempts the first missing byte and keeps its error.
    std::array<char, 1> missing;
    auto result = buffer_.read_full(missing);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::unexpected(DataStreamException("Error reading VLQ encoded integer!"));
}

DataStreamFunctions::DataStreamFunctions(
    std::function<std::expected<std::size_t, StarException>(std::span<char>)> reader,
    std::function<std::expected<std::size_t, StarException>(std::span<char const>)> writer)
    : reader_(std::move(reader)),
      writer_(std::move(writer)) {}

[[nodiscard]] std::expected<void, StarException>
DataStreamFunctions::read_data(std::span<char> data) {
    if (!reader_)
        return std::unexpected(DataStreamException("DataStreamFunctions no read function given"));
    auto result = reader_(data);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result != data.size())
        return std::unexpected(EofException("DataStreamFunctions did not read full length"));
    return {};
}

[[nodiscard]] std::expected<void, StarException>
DataStreamFunctions::write_data(std::span<char const> data) {
    if (!writer_)
        return std::unexpected(DataStreamException("DataStreamFunctions no write function given"));
    auto result = writer_(data);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result != data.size())
        return std::unexpected(EofException("DataStreamFunctions did not write full length"));
    return {};
}

DataStreamIODevice::DataStreamIODevice(IODevice& device) : device_(device) {}

[[nodiscard]] std::expected<void, StarException> DataStreamIODevice::seek(std::size_t pos,
                                                                          IOSeek mode) {
    if (!std::in_range<StreamOffset>(pos))
        return std::unexpected(IOException("Error, seek position out of range"));
    return device_.seek(static_cast<StreamOffset>(pos), mode);
}

[[nodiscard]] std::expected<bool, StarException> DataStreamIODevice::at_end() {
    return device_.at_end();
}

[[nodiscard]] std::expected<StreamOffset, StarException> DataStreamIODevice::pos() {
    return device_.pos();
}

[[nodiscard]] std::expected<void, StarException>
DataStreamIODevice::read_data(std::span<char> data) {
    return device_.read_full(data);
}

[[nodiscard]] std::expected<void, StarException>
DataStreamIODevice::write_data(std::span<char const> data) {
    return device_.write_full(data);
}

DataStreamBuffer::DataStreamBuffer() = default;

DataStreamBuffer::DataStreamBuffer(std::size_t initialSize) : DataStreamBuffer() {
    reset(initialSize);
}

DataStreamBuffer::DataStreamBuffer(ByteArray b) : DataStreamBuffer() {
    reset(std::move(b));
}

[[nodiscard]] std::expected<void, StarException> DataStreamBuffer::resize(std::size_t size) {
    if (!std::in_range<StreamOffset>(size))
        return std::unexpected(IOException("Error, buffer size out of range"));
    return buffer_.resize(static_cast<StreamOffset>(size));
}

void DataStreamBuffer::reserve(std::size_t size) {
    buffer_.reserve(size);
}

void DataStreamBuffer::clear() {
    buffer_.clear();
}

ByteArray& DataStreamBuffer::data() {
    return buffer_.data();
}

ByteArray const& DataStreamBuffer::data() const {
    return buffer_.data();
}

ByteArray DataStreamBuffer::take_data() {
    return buffer_.take_data();
}

std::span<char> DataStreamBuffer::span() {
    return buffer_.span();
}

std::span<char const> DataStreamBuffer::span() const {
    return buffer_.span();
}

std::size_t DataStreamBuffer::size() const {
    return buffer_.data_size();
}

bool DataStreamBuffer::empty() const {
    return buffer_.empty();
}

[[nodiscard]] std::expected<void, StarException> DataStreamBuffer::seek(std::size_t pos,
                                                                        IOSeek mode) {
    if (!std::in_range<StreamOffset>(pos))
        return std::unexpected(IOException("Error, seek position out of range"));
    return buffer_.seek(static_cast<StreamOffset>(pos), mode);
}

[[nodiscard]] std::expected<bool, StarException> DataStreamBuffer::at_end() {
    return buffer_.at_end();
}

[[nodiscard]] std::expected<std::size_t, StarException> DataStreamBuffer::pos() {
    auto result = buffer_.pos();
    if (!result)
        return std::unexpected(std::move(result.error()));
    return static_cast<std::size_t>(*result);
}

void DataStreamBuffer::reset(std::size_t newSize) {
    buffer_.reset(newSize);
}

void DataStreamBuffer::reset(ByteArray b) {
    buffer_.reset(std::move(b));
}

[[nodiscard]] std::expected<void, StarException> DataStreamBuffer::read_data(std::span<char> data) {
    return buffer_.read_full(data);
}

[[nodiscard]] std::expected<void, StarException>
DataStreamBuffer::write_data(std::span<char const> data) {
    return buffer_.write_full(data);
}

DataStreamExternalBuffer::DataStreamExternalBuffer() : buffer_() {}

DataStreamExternalBuffer::DataStreamExternalBuffer(std::span<char const> externalData)
    : DataStreamExternalBuffer() {
    reset(externalData);
}

std::span<char const> DataStreamExternalBuffer::span() const {
    return buffer_.span();
}

std::size_t DataStreamExternalBuffer::size() const {
    return buffer_.data_size();
}

bool DataStreamExternalBuffer::empty() const {
    return buffer_.empty();
}

[[nodiscard]] std::expected<void, StarException> DataStreamExternalBuffer::seek(std::size_t pos,
                                                                                IOSeek mode) {
    if (!std::in_range<StreamOffset>(pos))
        return std::unexpected(IOException("Error, seek position out of range"));
    return buffer_.seek(static_cast<StreamOffset>(pos), mode);
}

[[nodiscard]] std::expected<bool, StarException> DataStreamExternalBuffer::at_end() {
    return buffer_.at_end();
}

[[nodiscard]] std::expected<std::size_t, StarException> DataStreamExternalBuffer::pos() {
    auto result = buffer_.pos();
    if (!result)
        return std::unexpected(std::move(result.error()));
    return static_cast<std::size_t>(*result);
}

[[nodiscard]] std::expected<std::size_t, StarException> DataStreamExternalBuffer::remaining() {
    auto result = pos();
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result > buffer_.data_size())
        return std::unexpected(EofException("Error, buffer position is past end"));
    return buffer_.data_size() - *result;
}

void DataStreamExternalBuffer::reset(std::span<char const> externalData) {
    buffer_.reset(externalData);
}

[[nodiscard]] std::expected<void, StarException>
DataStreamExternalBuffer::read_data(std::span<char> data) {
    return buffer_.read_full(data);
}
[[nodiscard]] std::expected<void, StarException>
DataStreamExternalBuffer::write_data(std::span<char const> data) {
    return buffer_.write_full(data);
}
}  // namespace Star
