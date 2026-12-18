module;
import std;
import star.type_identity;
import star.net_compatibility;
import star.version;
import star.data_stream;
import star.format;

namespace Star {

// Monotonically increasing NetElementVersion shared between all NetElements in
// a network.
class NetElementVersion {
public:
    std::uint64_t current() const;
    std::uint64_t increment();

    // The mask covers only the most recent change version. Older cursors still
    // need each field's history; publishing to one peer never clears the mask.
    std::uint32_t delta_mask(std::uint64_t fromVersion) const noexcept {
        if (requiresVisit_ || !fromVersion || fromVersion < latestChange_)
            return ~std::uint32_t{};
        return fromVersion == latestChange_ ? changed_ : 0;
    }
private:
    friend class NetElement;

    std::uint64_t version_ = 0;
    mutable std::uint64_t latestChange_ = 0;
    mutable std::uint32_t changed_ = 0;
    mutable unsigned char nextBit_ = 0;
    mutable bool requiresVisit_ = false;
};

// Primary interface for the composable network synchronizable element system.
class NetElement {
public:
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<NetElement>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<NetElement>();
    }

    virtual ~NetElement() = default;

    // A network of NetElements will have a shared monotonically increasing
    // NetElementVersion.  When elements are updated, they will mark the version
    // number at the time they are updated so that a delta can be constructed
    // that contains only changes since any past version.
    virtual void init_net_version(
        std::optional<std::reference_wrapper<NetElementVersion const>> version = std::nullopt) = 0;

    // Full store / load of the entire element.
    [[nodiscard]] virtual std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules) const = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    net_load(DataStream& ds, NetCompatibilityRules rules) = 0;

    // Enables interpolation mode.  If interpolation mode is enabled, then
    // NetElements will delay presenting incoming delta data for the
    // interpolationTime parameter given in read_net_delta, and smooth between
    // received values.  When interpolation is enabled, tick_net_interpolation must
    // be periodically called to smooth values forward in time.  If
    // extrapolationHint is given, this may be used as a hint for the amount of
    // time to extrapolate forward if no deltas are received.
    [[nodiscard]] virtual std::expected<void, StarException>
    enable_net_interpolation(float extrapolationHint = 0.0f);
    [[nodiscard]] virtual std::expected<void, StarException> disable_net_interpolation();
    [[nodiscard]] virtual std::expected<void, StarException> tick_net_interpolation(float dt);

    // Write all the state changes that have happened since (and including)
    // fromVersion. The normal way to use this would be to call write_net_delta with
    // the version at the time of the *last* call to write_net_delta, + 1.  If
    // fromVersion is 0, this will always write the full state. Should return
    // true if a delta was needed and was written to DataStream, false otherwise.
    [[nodiscard]] virtual std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules) const = 0;
    // Read a delta written by write_net_delta. interpolationTime is the time in
    // the future that data from this delta should be delayed and smoothed into,
    // if interpolation is enabled.
    [[nodiscard]] virtual std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) = 0;
    // When extrapolating, it is important to notify when a delta WOULD have been
    // received even if no deltas are produced, so no extrapolation takes place.
    [[nodiscard]] virtual std::expected<void, StarException>
    blank_net_delta(float interpolationTime);

    // Only passive writers may be skipped. A writer that pulls external state
    // or performs work even on a blank delta must remain untracked.
    enum class DeltaTracking { Untracked, Field, Group };
    virtual DeltaTracking delta_tracking() const noexcept {
        return DeltaTracking::Untracked;
    }
    std::uint32_t delta_mask() const noexcept {
        return deltaMask_;
    }

    VersionNumber compatibility_version() const;
    void set_compatibility_version(VersionNumber version);
    bool check_with_rules(NetCompatibilityRules const& rules) const;
protected:
    static void bind_net_child(NetElement& element,
                               std::optional<std::reference_wrapper<NetElementVersion const>> version);

    std::uint64_t mark_net_update(
        std::optional<std::reference_wrapper<NetElementVersion const>> const& version) const noexcept {
        if (!version)
            return 0;
        auto const& clock = version->get();
        if (clock.latestChange_ != clock.version_) {
            clock.latestChange_ = clock.version_;
            clock.changed_ = 0;
        }
        clock.changed_ |= deltaMask_;
        return clock.version_;
    }
private:
    VersionNumber netCompatibilityVersion_ = ANY_VERSION;
    std::uint32_t deltaMask_ = ~std::uint32_t{};
};

inline VersionNumber NetElement::compatibility_version() const {
    return netCompatibilityVersion_;
}

inline void NetElement::set_compatibility_version(VersionNumber version) {
    netCompatibilityVersion_ = version;
}

inline bool NetElement::check_with_rules(NetCompatibilityRules const& rules) const {
    if (netCompatibilityVersion_ != ANY_VERSION)
        return rules.version() >= netCompatibilityVersion_;
    return true;
}

}  // namespace Star

export module star.net_element;

export namespace Star {
using ::Star::NetElementVersion;
using ::Star::NetElement;
}  // namespace Star
