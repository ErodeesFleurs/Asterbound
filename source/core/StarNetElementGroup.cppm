module;
import std;
import star.format;
import star.type_identity;
import star.net_compatibility;
import star.list;
import star.data_stream;
import star.set;
import star.data_stream_devices;

import star.net_element;

namespace Star {

// A static group of NetElements that itself is a NetElement and serializes
// changes based on the order in which elements are added.  All participants
// must externally add elements of the correct type in the correct order.
class NetElementGroup : public NetElement {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<NetElementGroup, NetElement>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<NetElementGroup>();
    }

    DeltaTracking delta_tracking() const noexcept override {
        return DeltaTracking::Group;
    }

    NetElementGroup() = default;

    NetElementGroup(NetElementGroup const&) = delete;
    NetElementGroup& operator=(NetElementGroup const&) = delete;

    // Add an element to the group.
    [[nodiscard]] std::expected<void, StarException>
    add_net_element(NetElement& element, bool propagateInterpolation = true);

    // Register in wire order. On failure the successfully added prefix stays registered.
    [[nodiscard]] std::expected<void, StarException>
    add_net_elements(std::initializer_list<std::reference_wrapper<NetElement>> elements,
                     bool propagateInterpolation = true);

    // Removes all previously added elements
    void clear_net_elements();

    // Visit the immediate children of a full record in wire order. The caller
    // must synchronize working state first and must not edit group membership.
    template <typename Visitor>
    requires std::same_as<std::invoke_result_t<Visitor&, NetElement const&>,
                          std::expected<void, StarException>>
    [[nodiscard]] std::expected<void, StarException>
    try_for_each_net_element(NetCompatibilityRules rules, Visitor&& visit) const {
        if (!check_with_rules(rules))
            return {};
        for (auto const& entry : elements_) {
            auto const& element = entry.first.get();
            if (element.check_with_rules(rules)) {
                if (auto result = std::invoke(visit, element); !result)
                    return result;
            }
        }
        return {};
    }

    void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>> version =
                              std::nullopt) override;

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_net_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
    [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    blank_net_delta(float interpolationTime) override;

    std::optional<std::reference_wrapper<NetElementVersion const>> net_version() const;
    bool net_interpolation_enabled() const;
    float net_extrapolation_hint() const;
private:
    using GroupEntry = std::pair<std::reference_wrapper<NetElement>, bool>;
    std::span<GroupEntry const> visible_bounds_(NetCompatibilityRules const& rules) const;

    List<GroupEntry> elements_;
    std::optional<std::reference_wrapper<NetElementVersion const>> version_ = std::nullopt;
    bool interpolationEnabled_ = false;
    float extrapolationHint_ = 0.0f;

    mutable DataStreamBuffer buffer_;
};

inline std::optional<std::reference_wrapper<NetElementVersion const>>
NetElementGroup::net_version() const {
    return version_;
}

inline bool NetElementGroup::net_interpolation_enabled() const {
    return interpolationEnabled_;
}

inline float NetElementGroup::net_extrapolation_hint() const {
    return extrapolationHint_;
}

}  // namespace Star

export module star.net_element_group;

export namespace Star {
using ::Star::NetElementGroup;
}
