module;
import std;
import star.format;

export module star.curve25519;

export namespace Star::curve25519 {

inline constexpr std::size_t PUBLIC_KEY_SIZE = 32;
inline constexpr std::size_t SECRET_KEY_SIZE = 32;
inline constexpr std::size_t SIGNATURE_SIZE = 64;

using PublicKey = std::array<std::uint8_t, PUBLIC_KEY_SIZE>;
using SecretKey = std::array<std::uint8_t, SECRET_KEY_SIZE>;
using Signature = std::array<std::uint8_t, SIGNATURE_SIZE>;

// An initialized application identity, with exclusive ownership of its secret.
class KeySet {
public:
    [[nodiscard]] static std::expected<KeySet, StarException> create();
    [[nodiscard]] static std::expected<KeySet, StarException>
    from_seed(std::span<std::uint8_t const, SECRET_KEY_SIZE> seed);

    KeySet(KeySet const&) = delete;
    KeySet& operator=(KeySet const&) = delete;
    KeySet(KeySet&& other) noexcept;
    KeySet& operator=(KeySet&& other) noexcept;
    ~KeySet();

    PublicKey const& public_key() const& noexcept;
    PublicKey const& public_key() const&& = delete;
    Signature sign(std::span<char const> message) const;
private:
    KeySet() = default;

    PublicKey publicKeyBytes_{};
    // libsodium's signing key is the seed followed by its public key.
    std::array<std::uint8_t, SECRET_KEY_SIZE + PUBLIC_KEY_SIZE> privateKeyBytes_{};
    bool initialized_ = false;
};

// Reuses validated public-key bytes, not an undocumented native point cache.
class Verifier {
public:
    [[nodiscard]] static std::expected<Verifier, StarException>
    create(std::span<std::uint8_t const> publicKey);
    [[nodiscard]] bool verify(std::span<std::uint8_t const> signature,
                              std::span<char const> message) const;
    [[nodiscard]] bool verify(std::span<char const> signature, std::span<char const> message) const;
private:
    explicit Verifier(std::span<std::uint8_t const, PUBLIC_KEY_SIZE> publicKey) noexcept;

    PublicKey publicKeyBytes_;
};

[[nodiscard]] bool verify(std::span<std::uint8_t const> signature,
                          std::span<std::uint8_t const> publicKey, std::span<char const> message);

}  // namespace Star::curve25519