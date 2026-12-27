import std;
import star.format;
import star.data_stream;

import star.net_element_group;
import star.net_element_sync_group;

import star.net_compatibility;
namespace Star {

std::expected<void, StarException>
NetElementSyncGroup::enable_net_interpolation(float extrapolationHint) {
    {
        if (auto result = NetElementGroup::enable_net_interpolation(extrapolationHint); !result)
            return result;
    }
    if (hasRecentChanges_) {
        if (auto result = net_elements_need_load(false); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> NetElementSyncGroup::disable_net_interpolation() {
    {
        if (auto result = NetElementGroup::disable_net_interpolation(); !result)
            return result;
    }
    if (hasRecentChanges_) {
        if (auto result = net_elements_need_load(false); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> NetElementSyncGroup::tick_net_interpolation(float dt) {
    {
        if (auto result = NetElementGroup::tick_net_interpolation(dt); !result)
            return result;
    }
    if (hasRecentChanges_) {
        recentDeltaTime_ -= dt;
        if (net_interpolation_enabled()) {
            if (auto result = net_elements_need_load(false); !result)
                return result;
        }

        if (recentDeltaTime_ < 0.0f && recentDeltaWasBlank_)
            hasRecentChanges_ = false;
    }
    return {};
}

std::expected<void, StarException>
NetElementSyncGroup::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    {
        if (auto result = const_cast<NetElementSyncGroup&>(*this).net_elements_need_store();
            !result)
            return result;
    }
    return NetElementGroup::net_store(ds, rules);
}

std::expected<void, StarException> NetElementSyncGroup::net_load(DataStream& ds,
                                                                 NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    {
        if (auto result = NetElementGroup::net_load(ds, rules); !result)
            return result;
    }
    {
        if (auto result = net_elements_need_load(true); !result)
            return result;
    }
    return {};
}

std::expected<bool, StarException>
NetElementSyncGroup::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                     NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return false;
    {
        if (auto result = const_cast<NetElementSyncGroup&>(*this).net_elements_need_store();
            !result)
            return std::unexpected(std::move(result.error()));
    }
    return NetElementGroup::write_net_delta(ds, fromVersion, rules);
}

std::expected<void, StarException>
NetElementSyncGroup::read_net_delta(DataStream& ds, float interpolationTime,
                                    NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    {
        if (auto result = NetElementGroup::read_net_delta(ds, interpolationTime, rules); !result)
            return result;
    }

    hasRecentChanges_ = true;
    recentDeltaTime_ = interpolationTime;
    recentDeltaWasBlank_ = false;

    {
        if (auto result = net_elements_need_load(false); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> NetElementSyncGroup::blank_net_delta(float interpolationTime) {
    {
        if (auto result = NetElementGroup::blank_net_delta(interpolationTime); !result)
            return result;
    }

    if (!recentDeltaWasBlank_) {
        recentDeltaTime_ = interpolationTime;
        recentDeltaWasBlank_ = true;
    }

    if (hasRecentChanges_ && net_interpolation_enabled()) {
        if (auto result = net_elements_need_load(false); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> NetElementSyncGroup::net_elements_need_load(bool) {
    return {};
}

std::expected<void, StarException> NetElementSyncGroup::net_elements_need_store() {
    return {};
}

void NetElementCallbackGroup::set_needs_load_callback(
    std::function<std::expected<void, StarException>(bool)> needsLoadCallback) {
    netElementsNeedLoad_ = std::move(needsLoadCallback);
}

void NetElementCallbackGroup::set_needs_store_callback(
    std::function<std::expected<void, StarException>()> needsStoreCallback) {
    netElementsNeedStore_ = std::move(needsStoreCallback);
}

std::expected<void, StarException> NetElementCallbackGroup::net_elements_need_load(bool load) {
    if (netElementsNeedLoad_)
        return netElementsNeedLoad_(load);
    return {};
}

std::expected<void, StarException> NetElementCallbackGroup::net_elements_need_store() {
    if (netElementsNeedStore_)
        return netElementsNeedStore_();
    return {};
}

}  // namespace Star
