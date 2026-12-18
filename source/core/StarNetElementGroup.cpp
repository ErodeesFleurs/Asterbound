import std;
import star.data_stream;
import star.format;
import star.data_stream_devices;

import star.net_element;
import star.net_element_group;

import star.net_compatibility;
namespace Star {

std::span<NetElementGroup::GroupEntry const>
NetElementGroup::visible_bounds_(NetCompatibilityRules const& rules) const {
    // Both endpoints are visible; interior entries still need filtering. The
    // resulting span distinguishes zero, one and multiple without an exact count.
    std::span<GroupEntry const> entries = elements_;
    while (!entries.empty() && !entries.front().first.get().check_with_rules(rules))
        entries = entries.subspan(1);
    while (entries.size() > 1 && !entries.back().first.get().check_with_rules(rules))
        entries = entries.first(entries.size() - 1);
    return entries;
}

std::expected<void, StarException> NetElementGroup::add_net_element(NetElement& element,
                                                                    bool propagateInterpolation) {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((!elements_.any(
            [&element](GroupEntry const& p) { return &p.first.get() == &element; })));
    }

    bind_net_child(element, version_);
    if (interpolationEnabled_ && propagateInterpolation) {
        auto result = element.enable_net_interpolation(extrapolationHint_);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    elements_.emplace_back(std::ref(element), propagateInterpolation);
    return {};
}

void NetElementGroup::clear_net_elements() {
    elements_.clear();
}

void NetElementGroup::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    version_ = version;
    for (auto& p : elements_)
        bind_net_child(p.first.get(), version_);
}

std::expected<void, StarException> NetElementGroup::net_store(DataStream& ds,
                                                              NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    for (auto& p : elements_) {
        if (p.first.get().check_with_rules(rules)) {
            auto result = p.first.get().net_store(ds, rules);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<void, StarException> NetElementGroup::net_load(DataStream& ds,
                                                             NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    for (auto& p : elements_) {
        if (p.first.get().check_with_rules(rules)) {
            auto result = p.first.get().net_load(ds, rules);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<void, StarException>
NetElementGroup::enable_net_interpolation(float extrapolationHint) {
    interpolationEnabled_ = true;
    extrapolationHint_ = extrapolationHint;
    for (auto& p : elements_) {
        if (p.second) {
            auto result = p.first.get().enable_net_interpolation(extrapolationHint);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<void, StarException> NetElementGroup::disable_net_interpolation() {
    interpolationEnabled_ = false;
    extrapolationHint_ = 0;
    for (auto& p : elements_) {
        if (p.second) {
            auto result = p.first.get().disable_net_interpolation();
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<void, StarException> NetElementGroup::tick_net_interpolation(float dt) {
    if (interpolationEnabled_) {
        for (auto& p : elements_) {
            auto result = p.first.get().tick_net_interpolation(dt);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<bool, StarException>
NetElementGroup::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                 NetCompatibilityRules rules) const {
    if (!check_with_rules(rules) || (version_ && !version_->get().delta_mask(fromVersion)))
        return false;

    auto entries = visible_bounds_(rules);
    if (entries.empty())
        return false;
    if (entries.size() == 1)
        return entries.front().first.get().write_net_delta(ds, fromVersion, rules);

    bool deltaWritten = false;
    std::uint64_t index = 0;
    buffer_.set_stream_compatibility_version(rules);
    for (auto const& entry : entries) {
        auto& element = entry.first.get();
        if (!element.check_with_rules(rules))
            continue;
        ++index;
        // A preceding codec can publish another field during this traversal.
        if (version_ && !(version_->get().delta_mask(fromVersion) & element.delta_mask()))
            continue;

        auto written = element.write_net_delta(buffer_, fromVersion, rules);
        if (!written) {
            buffer_.clear();
            return std::unexpected(std::move(written.error()));
        }
        if (*written) {
            deltaWritten = true;
            auto indexResult = ds.write_vlq_u(index);
            if (!indexResult) {
                buffer_.clear();
                return std::unexpected(std::move(indexResult.error()));
            }
            auto bytesResult = ds.write_bytes(buffer_.data());
            buffer_.clear();
            if (!bytesResult)
                return std::unexpected(std::move(bytesResult.error()));
        }
    }
    if (deltaWritten) {
        auto result = ds.write_vlq_u(0);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return deltaWritten;
}

std::expected<void, StarException> NetElementGroup::read_net_delta(DataStream& ds,
                                                                   float interpolationTime,
                                                                   NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    auto entries = visible_bounds_(rules);
    if (entries.empty())
        return std::unexpected(IOException("read_net_delta called on empty NetElementGroup"));
    if (entries.size() == 1)
        return entries.front().first.get().read_net_delta(ds, interpolationTime, rules);
    auto indexResult = ds.read_vlq_u();
    if (!indexResult)
        return std::unexpected(std::move(indexResult.error()));
    std::uint64_t readIndex = *indexResult;
    std::uint64_t i = 0;
    for (auto const& element : entries) {
        if (!element.first.get().check_with_rules(rules))
            continue;
        if (readIndex == 0 || readIndex - 1 > i) {
            if (interpolationEnabled_) {
                auto result = element.first.get().blank_net_delta(interpolationTime);
                if (!result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (readIndex - 1 == i) {
            auto result = element.first.get().read_net_delta(ds, interpolationTime, rules);
            if (!result)
                return std::unexpected(std::move(result.error()));
            auto next = ds.read_vlq_u();
            if (!next)
                return std::unexpected(std::move(next.error()));
            readIndex = *next;
        } else {
            return std::unexpected(
                IOException("group indexes out of order in NetElementGroup::read_net_delta"));
        }
        ++i;
    }
    if (readIndex != 0)
        return std::unexpected(
            IOException("group index out of range in NetElementGroup::read_net_delta"));
    return {};
}

std::expected<void, StarException> NetElementGroup::blank_net_delta(float interpolationTime) {
    if (interpolationEnabled_) {
        for (auto& p : elements_) {
            auto result = p.first.get().blank_net_delta(interpolationTime);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

}  // namespace Star
