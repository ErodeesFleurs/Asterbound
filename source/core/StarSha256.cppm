module;
#include "StarSodium.hpp"
import star.string;
import star.byte_array;
import std;

export module star.sha256;

export namespace Star {

class Sha256Hasher {
public:
    Sha256Hasher() noexcept;

    // After compute(), any push (even an empty one) starts a new message.
    void push(std::span<char const> data);
    void push(String const& data);
    void push(ByteArray const& data);

    // Finalizes the digest once; subsequent reads produce the same 32 bytes.
    void compute(std::span<char, 32> destination);
    ByteArray compute();
private:
    crypto_hash_sha256_state state_{};
    std::optional<std::array<char, crypto_hash_sha256_BYTES>> digest_;
};

void sha256(std::span<char const> source, std::span<char, 32> destination);
ByteArray sha256(std::span<char const> source);
ByteArray sha256(ByteArray const& in);
ByteArray sha256(String const& in);

}  // namespace Star

namespace Star {

static_assert(crypto_hash_sha256_BYTES == 32);

Sha256Hasher::Sha256Hasher() noexcept {
    if (!detail::sodium_ready())
        std::terminate();
    crypto_hash_sha256_init(&state_);
}

void Sha256Hasher::push(std::span<char const> data) {
    if (digest_) {
        crypto_hash_sha256_init(&state_);
        digest_.reset();
    }
    crypto_hash_sha256_update(&state_, reinterpret_cast<unsigned char const*>(data.data()),
                              data.size());
}

void Sha256Hasher::push(String const& data) {
    push(std::span<char const>(data.utf8()));
}

void Sha256Hasher::push(ByteArray const& data) {
    push(data.span());
}

ByteArray Sha256Hasher::compute() {
    ByteArray destination;
    destination.resize(32);
    compute(destination.span().first<32>());
    return destination;
}

void Sha256Hasher::compute(std::span<char, 32> destination) {
    if (!digest_)
        crypto_hash_sha256_final(&state_,
                                 reinterpret_cast<unsigned char*>(digest_.emplace().data()));
    std::ranges::copy(*digest_, destination.begin());
}

void sha256(std::span<char const> source, std::span<char, 32> destination) {
    if (!detail::sodium_ready())
        std::terminate();
    crypto_hash_sha256(reinterpret_cast<unsigned char*>(destination.data()),
                       reinterpret_cast<unsigned char const*>(source.data()), source.size());
}

ByteArray sha256(std::span<char const> source) {
    ByteArray digest;
    digest.resize(crypto_hash_sha256_BYTES);
    sha256(source, digest.span().first<32>());
    return digest;
}

ByteArray sha256(ByteArray const& in) {
    return sha256(in.span());
}

ByteArray sha256(String const& in) {
    return sha256(std::span<char const>(in.utf8()));
}

}  // namespace Star
