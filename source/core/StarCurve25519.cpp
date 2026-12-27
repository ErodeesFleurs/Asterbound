module;
#include "StarSodium.hpp"
import std;
import star.format;
import star.secure_random;

module star.curve25519;

namespace Star::curve25519 {
namespace {

static_assert(PUBLIC_KEY_SIZE == crypto_sign_PUBLICKEYBYTES);
static_assert(SECRET_KEY_SIZE == crypto_sign_SEEDBYTES);
static_assert(SIGNATURE_SIZE == crypto_sign_BYTES);
static_assert(SECRET_KEY_SIZE + PUBLIC_KEY_SIZE == crypto_sign_SECRETKEYBYTES);

struct SeedBuffer {
    SecretKey bytes{};

    SeedBuffer() = default;
    SeedBuffer(SeedBuffer const&) = delete;
    SeedBuffer& operator=(SeedBuffer const&) = delete;
    ~SeedBuffer() {
        sodium_memzero(bytes.data(), bytes.size());
    }
};

template <class Byte>
concept signature_byte = std::same_as<Byte, char> || std::same_as<Byte, std::uint8_t>;

template <signature_byte Byte>
bool verify_signature(std::span<Byte const> signature, PublicKey const& publicKey,
                      std::span<char const> message) {
    if (signature.size() != SIGNATURE_SIZE)
        return false;
    // Only the native boundary changes byte representation; no payload copies.
    if (crypto_core_ed25519_is_valid_point(
            reinterpret_cast<unsigned char const*>(signature.data())) != 1)
        return false;
    return crypto_sign_verify_detached(reinterpret_cast<unsigned char const*>(signature.data()),
                                       reinterpret_cast<unsigned char const*>(message.data()),
                                       message.size(), publicKey.data()) == 0;
}

}  // namespace

std::expected<KeySet, StarException> KeySet::create() {
    if (!detail::sodium_ready())
        return std::unexpected(StarException("Could not initialize libsodium 1.0.21 or newer."));
    SeedBuffer seed;
    if (auto filled =
            secure_random_fill({reinterpret_cast<char*>(seed.bytes.data()), seed.bytes.size()});
        !filled)
        return std::unexpected(std::move(filled.error()));
    return from_seed(seed.bytes);
}

std::expected<KeySet, StarException>
KeySet::from_seed(std::span<std::uint8_t const, SECRET_KEY_SIZE> seed) {
    if (!detail::sodium_ready())
        return std::unexpected(StarException("Could not initialize libsodium 1.0.21 or newer."));
    KeySet keySet;
    if (crypto_sign_seed_keypair(keySet.publicKeyBytes_.data(), keySet.privateKeyBytes_.data(),
                                 seed.data()) != 0)
        return std::unexpected(StarException("Could not derive Ed25519 identity."));
    keySet.initialized_ = true;
    return keySet;
}

KeySet::KeySet(KeySet&& other) noexcept
    : publicKeyBytes_(other.publicKeyBytes_),
      privateKeyBytes_(other.privateKeyBytes_),
      initialized_(std::exchange(other.initialized_, false)) {
    sodium_memzero(other.privateKeyBytes_.data(), other.privateKeyBytes_.size());
    other.publicKeyBytes_.fill(0);
}

KeySet& KeySet::operator=(KeySet&& other) noexcept {
    if (this != &other) {
        sodium_memzero(privateKeyBytes_.data(), privateKeyBytes_.size());
        publicKeyBytes_ = other.publicKeyBytes_;
        privateKeyBytes_ = other.privateKeyBytes_;
        initialized_ = std::exchange(other.initialized_, false);
        sodium_memzero(other.privateKeyBytes_.data(), other.privateKeyBytes_.size());
        other.publicKeyBytes_.fill(0);
    }
    return *this;
}

KeySet::~KeySet() {
    sodium_memzero(privateKeyBytes_.data(), privateKeyBytes_.size());
}

PublicKey const& KeySet::public_key() const& noexcept {
    if (!initialized_)
        std::terminate();
    return publicKeyBytes_;
}

Signature KeySet::sign(std::span<char const> message) const {
    if (!initialized_)
        std::terminate();
    Signature signature;
    // Only the C ABI boundary adapts byte spans to native pointer arguments.
    if (crypto_sign_detached(signature.data(), nullptr,
                             reinterpret_cast<unsigned char const*>(message.data()), message.size(),
                             privateKeyBytes_.data()) != 0)
        std::terminate();
    return signature;
}

Verifier::Verifier(std::span<std::uint8_t const, PUBLIC_KEY_SIZE> publicKey) noexcept {
    std::ranges::copy(publicKey, publicKeyBytes_.begin());
}

std::expected<Verifier, StarException> Verifier::create(std::span<std::uint8_t const> publicKey) {
    if (publicKey.size() != PUBLIC_KEY_SIZE)
        return std::unexpected(StarException("Ed25519 public key must contain 32 bytes."));
    if (!detail::sodium_ready())
        return std::unexpected(StarException("Could not initialize libsodium 1.0.21 or newer."));
    if (crypto_core_ed25519_is_valid_point(publicKey.data()) != 1)
        return std::unexpected(
            StarException("Ed25519 public key is not a canonical main-subgroup point."));
    return Verifier(std::span<std::uint8_t const, PUBLIC_KEY_SIZE>(publicKey));
}

bool Verifier::verify(std::span<std::uint8_t const> signature,
                      std::span<char const> message) const {
    return verify_signature(signature, publicKeyBytes_, message);
}

bool Verifier::verify(std::span<char const> signature, std::span<char const> message) const {
    return verify_signature(signature, publicKeyBytes_, message);
}

bool verify(std::span<std::uint8_t const> signature, std::span<std::uint8_t const> publicKey,
            std::span<char const> message) {
    if (signature.size() != SIGNATURE_SIZE || publicKey.size() != PUBLIC_KEY_SIZE)
        return false;
    if (!detail::sodium_ready())
        return false;
    if (crypto_core_ed25519_is_valid_point(publicKey.data()) != 1 ||
        crypto_core_ed25519_is_valid_point(signature.data()) != 1)
        return false;
    return crypto_sign_verify_detached(signature.data(),
                                       reinterpret_cast<unsigned char const*>(message.data()),
                                       message.size(), publicKey.data()) == 0;
}

}  // namespace Star::curve25519
