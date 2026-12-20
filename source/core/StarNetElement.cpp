import std;
import star.format;
import star.data_stream;

import star.net_element;

namespace Star {

std::uint64_t NetElementVersion::current() const {
    return version_;
}

std::uint64_t NetElementVersion::increment() {
    return ++version_;
}

void NetElement::bind_net_child(
    NetElement& element, std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    if (version) {
        auto const& clock = version->get();
        switch (element.delta_tracking()) {
            case DeltaTracking::Untracked:
                // Even a callback installed deep in an existing group must force
                // traversal from the root. Keep this conservative after removal.
                clock.requiresVisit_ = true;
                break;
            case DeltaTracking::Field:
                // Excess fields share the last bit. Their exact versions still
                // decide what is written, including after dynamic replacements.
                element.deltaMask_ = std::uint32_t{1} << clock.nextBit_;
                if (clock.nextBit_ < 31)
                    ++clock.nextBit_;
                break;
            case DeltaTracking::Group:
                break;
        }
    }
    element.init_net_version(version);
}

std::expected<void, StarException> NetElement::enable_net_interpolation(float) {
    return {};
}

std::expected<void, StarException> NetElement::disable_net_interpolation() {
    return {};
}

std::expected<void, StarException> NetElement::tick_net_interpolation(float) {
    return {};
}

std::expected<void, StarException> NetElement::blank_net_delta(float) {
    return {};
}

}  // namespace Star
