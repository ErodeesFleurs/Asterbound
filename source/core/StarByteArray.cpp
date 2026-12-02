import std;
import star.text_formatter;
import star.format;
import star.string;
import star.byte_array;
import star.memory;
import star.encode;

import star.algorithm;
namespace Star {

ByteArray ByteArray::from_string(std::string_view str) {
    return ByteArray(std::span<char const>(str));
}

ByteArray ByteArray::from_string_with_null(std::string_view str) {
    ByteArray ba;
    ba.resize(checked_size_sum_(str.size(), 1));
    if (!str.empty())
        std::memcpy(ba.span().data(), str.data(), str.size());
    ba[str.size()] = 0;
    return ba;
}

ByteArray ByteArray::with_reserve(std::size_t capacity) {
    ByteArray bytes;
    bytes.reserve(capacity);
    return bytes;
}

ByteArray::ByteArray(std::size_t size, char c) {
    fill(size, c);
}

ByteArray::ByteArray(std::span<char const> data) {
    resize(data.size());
    if (!data.empty())
        std::memcpy(span().data(), data.data(), data.size());
}

ByteArray::ByteArray(ByteArray const& b) : ByteArray(b.span()) {}

ByteArray::ByteArray(ByteArray&& b) noexcept
    : storage_(std::move(b.storage_)),
      size_(std::exchange(b.size_, 0)) {}

ByteArray& ByteArray::operator=(ByteArray const& b) {
    if (&b != this) {
        resize(b.size_);
        if (size_ != 0)
            std::memcpy(span().data(), b.span().data(), size_);
    }

    return *this;
}

ByteArray& ByteArray::operator=(ByteArray&& b) noexcept {
    if (&b != this) {
        storage_ = std::move(b.storage_);
        size_ = std::exchange(b.size_, 0);
    }

    return *this;
}

void ByteArray::reset() {
    storage_ = {};
    size_ = 0;
}

void ByteArray::reserve(std::size_t newCapacity) {
    if (newCapacity <= capacity())
        return;
    if (newCapacity > max_size())
        Star::fatal_error("ByteArray capacity exceeds max_size", false);
    if (capacity() != 0) {
        auto grown = capacity() > max_size() / 2 ? max_size() : capacity() * 2;
        newCapacity = std::max({grown, newCapacity, std::size_t{8}});
    }
    if (!storage_.resize(newCapacity))
        Star::fatal_error("Could not allocate ByteArray capacity", false);
}

void ByteArray::shrink_to_fit() {
    if (size_ != capacity() && !storage_.resize(size_))
        Star::fatal_error("Could not shrink ByteArray capacity", false);
}

void ByteArray::resize(std::size_t size, char f) {
    if (size_ == size)
        return;

    std::size_t oldSize = size_;
    resize(size);
    if (size_ > oldSize)
        std::memset(span().subspan(oldSize).data(), f, size_ - oldSize);
}

void ByteArray::fill(std::size_t s, char c) {
    if (s != npos)
        resize(s);

    if (size_ == 0)
        return;

    std::memset(span().data(), c, size_);
}

void ByteArray::fill(char c) {
    fill(npos, c);
}

ByteArray ByteArray::substr(std::size_t b, std::size_t s) const {
    if (b == 0 && s >= size_) {
        return ByteArray(*this);
    } else if (b >= size_) {
        return ByteArray();
    } else {
        // Clamp the length against the bytes remaining after the offset; adding
        // b + s can overflow.
        return ByteArray(span().subspan(b, std::min(s, size_ - b)));
    }
}

void ByteArray::remove_prefix(std::size_t s) {
    if (s >= size_) {
        clear();
    } else {
        std::memmove(span().data(), span().subspan(s).data(), size_ - s);
        resize(size_ - s);
    }
}

void ByteArray::remove_suffix(std::size_t s) {
    if (s >= size_)
        clear();
    else
        resize(size_ - s);
}

std::size_t ByteArray::mismatch_index(const ByteArray& b) const {
    auto size = std::min(size_, b.size());
    if (size == 0)
        return 0;
    auto mismatch = std::mismatch(begin(), begin() + size, b.begin());
    return static_cast<std::size_t>(mismatch.first - begin());
}

int ByteArray::compare(const ByteArray& b) const {
    auto commonSize = std::min(size_, b.size_);
    if (commonSize != 0) {
        int comparison = std::memcmp(span().data(), b.span().data(), commonSize);
        if (comparison != 0)
            return (comparison > 0) - (comparison < 0);
    }
    return (size_ > b.size_) - (size_ < b.size_);
}

ByteArray ByteArray::bit_and(ByteArray const& rhs, bool extend) const {
    return combine([](char a, char b) { return a & b; }, rhs, extend);
}

ByteArray ByteArray::bit_or(ByteArray const& rhs, bool extend) const {
    return combine([](char a, char b) { return a | b; }, rhs, extend);
}

ByteArray ByteArray::bit_xor(ByteArray const& rhs, bool extend) const {
    return combine([](char a, char b) { return a ^ b; }, rhs, extend);
}

void ByteArray::insert(std::size_t pos, char byte) {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((pos <= size_));
    }
    auto oldSize = size_;
    resize(checked_size_sum_(oldSize, 1));
    std::memmove(span().subspan(pos + 1).data(), span().subspan(pos).data(), oldSize - pos);
    (*this)[pos] = byte;
}

ByteArray::iterator ByteArray::insert(const_iterator pos, char byte) & {
    auto d = static_cast<std::size_t>(pos - std::as_const(*this).begin());
    insert(d, byte);
    return begin() + d;
}

bool ByteArray::operator<(const ByteArray& b) const {
    return compare(b) < 0;
}

bool ByteArray::operator==(const ByteArray& b) const {
    return size_ == b.size_ &&
           (size_ == 0 || std::memcmp(span().data(), b.span().data(), size_) == 0);
}

bool ByteArray::operator!=(const ByteArray& b) const {
    return !(*this == b);
}

void write_text(TextBuffer& buffer, ByteArray const& b) {
    buffer.append("0x");
    std::array<char, 256> encoded;
    auto remaining = b.span();
    while (!remaining.empty()) {
        auto input = remaining.first(std::min(remaining.size(), encoded.size() / 2));
        auto size = hex_encode(input, encoded);
        buffer.append(std::string_view(encoded.data(), size));
        remaining = remaining.subspan(input.size());
    }
}

}  // namespace Star
