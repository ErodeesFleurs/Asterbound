module;
import std;
import star.list;
import star.set;
import star.data_stream;
import star.format;
import star.net_compatibility;
import star.byte_array;

import star.id_map;
import star.data_stream_extra;
import star.data_stream_devices;

import star.net_element;
import star.net_change_history;

import star.math_common;
import star.algorithm;
namespace Star {

template <typename Element>
concept dynamic_net_element =
    std::derived_from<Element, NetElement> && std::same_as<Element, std::remove_cv_t<Element>>;

template <typename Visitor, typename ElementRef>
concept fallible_net_element_visitor =
    std::invocable<Visitor&, ElementRef> &&
    std::same_as<std::invoke_result_t<Visitor&, ElementRef>, std::expected<void, StarException>>;

// A dynamic group of NetElements that manages creation and destruction of
// individual elements, that is itself a NetElement.  Element changes are not
// delayed by the interpolation delay, they will always happen immediately, but
// this does not inhibit the Elements themselves from handling their own delta
// update delays normally.
template <dynamic_net_element Element>
class NetElementDynamicGroup : public NetElement {
public:
    using ElementId = std::uint32_t;
    static ElementId const NULL_ELEMENT_ID = 0;

    DeltaTracking delta_tracking() const noexcept override {
        return DeltaTracking::Group;
    }

    NetElementDynamicGroup()
    requires std::default_initializable<Element>
        : createElement_([]() -> std::expected<std::shared_ptr<Element>, StarException> {
              return std::make_shared<Element>();
          }) {}

    explicit NetElementDynamicGroup(
        std::function<std::expected<std::shared_ptr<Element>, StarException>()> createElement)
        : createElement_(std::move(createElement)) {}

    NetElementDynamicGroup(NetElementDynamicGroup const&) = delete;
    NetElementDynamicGroup& operator=(NetElementDynamicGroup const&) = delete;

    // Must not call add_net_element / remove_net_element when being used as a slave,
    // id errors will result.
    [[nodiscard]] std::expected<ElementId, StarException>
    add_net_element(std::shared_ptr<Element> element);
    // Prepare must not edit this group. A failed preparation preserves its elements and wire history.
    template <std::invocable Prepare>
    requires std::same_as<std::invoke_result_t<Prepare>, std::expected<void, StarException>>
    [[nodiscard]] std::expected<void, StarException>
    replace_net_elements(std::shared_ptr<Element> element, Prepare&& prepare);
    void remove_net_element(ElementId id);

    // Remove all elements
    void clear_net_elements();

    List<ElementId> net_element_ids() const;
    [[nodiscard]] std::expected<std::shared_ptr<Element>, StarException>
    get_net_element(ElementId id) const;
    // For synchronous mutation only; do not retain across changes to group membership.
    [[nodiscard]] std::expected<std::reference_wrapper<Element>, StarException>
    get_net_element_ref(ElementId id) &;
    // Borrows the element with the largest ID, matching net_elements().last().
    [[nodiscard]] std::expected<std::reference_wrapper<Element>, StarException>
    last_net_element() const&;
    std::expected<std::reference_wrapper<Element>, StarException>
    last_net_element() const&& = delete;
    // Owns only the largest-ID element and preserves the error from net_elements().last().
    [[nodiscard]] std::expected<std::shared_ptr<Element>, StarException>
    last_net_element_owner() const;

    std::size_t net_element_count() const {
        return idMap_.size();
    }

    // Borrow elements synchronously in ascending ID order. Callbacks must not
    // retain references or modify group membership, including by reentry.
    template <typename Visitor>
    requires std::same_as<std::invoke_result_t<Visitor&, Element&>, void>
    void for_each_net_element(Visitor&& visit) {
        for (auto const& entry : idMap_)
            std::invoke(visit, *entry.second);
    }

    template <typename Visitor>
    requires std::same_as<std::invoke_result_t<Visitor&, Element const&>, void>
    void for_each_net_element(Visitor&& visit) const {
        for (auto const& entry : idMap_)
            std::invoke(visit, std::as_const(*entry.second));
    }

    // Same borrowing contract as for_each_net_element; return the first error.
    template <fallible_net_element_visitor<Element&> Visitor>
    [[nodiscard]] std::expected<void, StarException> try_for_each_net_element(Visitor&& visit) {
        for (auto const& entry : idMap_) {
            if (auto result = std::invoke(visit, *entry.second); !result)
                return result;
        }
        return {};
    }

    template <fallible_net_element_visitor<Element const&> Visitor>
    [[nodiscard]] std::expected<void, StarException>
    try_for_each_net_element(Visitor&& visit) const {
        for (auto const& entry : idMap_) {
            if (auto result = std::invoke(visit, std::as_const(*entry.second)); !result)
                return result;
        }
        return {};
    }

    // Same borrowing contract as for_each_net_element; stop at the first match.
    template <std::predicate<Element const&> Predicate>
    [[nodiscard]] bool any_net_element(Predicate&& predicate) const {
        for (auto const& entry : idMap_) {
            if (std::invoke(predicate, std::as_const(*entry.second)))
                return true;
        }
        return false;
    }

    List<std::shared_ptr<Element>> net_elements() const;

    void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>> version =
                              std::nullopt) override;

    // Values are never interpolated, but they will be delayed for the given
    // interpolationTime passed to read_net_delta().
    [[nodiscard]] std::expected<void, StarException>
    enable_net_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
    [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    // Count length-prefixed children without staging their payloads in buffer_.
    [[nodiscard]] std::expected<std::size_t, StarException>
    net_store_size(NetCompatibilityRules rules) const;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;

    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;
    [[nodiscard]] std::expected<void, StarException>
    blank_net_delta(float interpolationTime = 0.0f) override;
private:
    using Reset = std::monostate;
    struct Remove {
        ElementId id;
        friend auto operator<<(DataStream& ds, Remove const& change) {
            return ds << change.id;
        }
        friend auto operator>>(DataStream& ds, Remove& change) {
            return ds >> change.id;
        }
    };
    struct Add {
        ElementId id;
        friend auto operator<<(DataStream& ds, Add const& change) {
            return ds << change.id;
        }
        friend auto operator>>(DataStream& ds, Add& change) {
            return ds >> change.id;
        }
    };
    // These slots are the wire tags. An Add header is followed by a length-prefixed
    // child record on the wire, never in the history: each peer gets the live state.
    using ElementChange = std::variant<Reset, Remove, Add>;

    using ElementMap = IdMap<ElementId, std::shared_ptr<Element>>;

    template <typename WriteChild>
    [[nodiscard]] std::expected<void, StarException>
    store_elements_(DataStream& ds, NetCompatibilityRules rules, WriteChild&& writeChild) const;

    void add_change_data_(ElementChange change);
    [[nodiscard]] std::expected<void, StarException> load_element_(ElementId id, ByteArray&& bytes,
                                                                   NetCompatibilityRules rules);

    [[nodiscard]] std::expected<void, StarException>
    ready_element_(std::shared_ptr<Element> const& element);

    std::function<std::expected<std::shared_ptr<Element>, StarException>()> createElement_;
    std::optional<std::reference_wrapper<NetElementVersion const>> netVersion_ = std::nullopt;
    bool interpolationEnabled_ = false;
    float extrapolationHint_ = 0.0f;

    ElementMap idMap_ = ElementMap::template with_range<1, std::numeric_limits<ElementId>::max()>();

    detail::NetChangeHistory<ElementChange> changeData_;

    mutable DataStreamBuffer buffer_;
    mutable HashSet<ElementId> receivedDeltaIds_;
};

template <dynamic_net_element Element>
[[nodiscard]] auto
NetElementDynamicGroup<Element>::add_net_element(std::shared_ptr<Element> element)
    -> std::expected<ElementId, StarException> {
    {
        auto result = ready_element_(element);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    auto id = idMap_.emplace(std::move(element));
    if (!id)
        return std::unexpected(std::move(id.error()));
    add_change_data_(Add{*id});
    return *id;
}

template <dynamic_net_element Element>
template <std::invocable Prepare>
requires std::same_as<std::invoke_result_t<Prepare>, std::expected<void, StarException>>
std::expected<void, StarException>
NetElementDynamicGroup<Element>::replace_net_elements(std::shared_ptr<Element> element,
                                                      Prepare&& prepare) {
    if (auto result = ready_element_(element); !result)
        return std::unexpected(std::move(result.error()));

    auto size = idMap_.size();
    if (size == std::numeric_limits<ElementId>::max())
        return std::unexpected(IdMapException("No id space left in dynamic net element group"));

    std::shared_ptr<Element> previous;
    List<std::shared_ptr<Element>> remaining;
    if (size > 1)
        remaining.reserve(size - 1);
    if (auto result = std::invoke(std::forward<Prepare>(prepare)); !result)
        return std::unexpected(std::move(result.error()));

    // There is room for the candidate without removing or reusing any existing ID.
    auto id = idMap_.emplace(std::move(element));
    if (!id)
        return std::unexpected(std::move(id.error()));
    // Displaced elements may reenter the group when released. Finish all
    // structural changes and record Remove(s) before Add before releasing them.
    for (auto it = idMap_.begin(); it != idMap_.end();) {
        if (auto oldId = it->first; oldId != *id) {
            if (previous)
                remaining.push_back(std::move(it->second));
            else
                previous = std::move(it->second);
            it = idMap_.erase(it);
            add_change_data_(Remove{oldId});
        } else {
            ++it;
        }
    }
    add_change_data_(Add{*id});
    return {};
}

template <dynamic_net_element Element>
void NetElementDynamicGroup<Element>::remove_net_element(ElementId id) {
    // Finish erasing the node before releasing the element: its destructor can reenter the group.
    idMap_.try_extract_value(id);
    add_change_data_(Remove{id});
}

template <dynamic_net_element Element>
void NetElementDynamicGroup<Element>::clear_net_elements() {
    // Snapshot the original ids in removal order. Destructors may add or remove elements.
    for (auto const& id : net_element_ids())
        remove_net_element(id);
}

template <dynamic_net_element Element>
auto NetElementDynamicGroup<Element>::net_element_ids() const -> List<ElementId> {
    return idMap_.keys();
}

template <dynamic_net_element Element>
[[nodiscard]] auto NetElementDynamicGroup<Element>::get_net_element(ElementId id) const
    -> std::expected<std::shared_ptr<Element>, StarException> {
    auto element = idMap_.get(id);
    if (!element)
        return std::unexpected(std::move(element.error()));
    return element->get();
}

template <dynamic_net_element Element>
auto NetElementDynamicGroup<Element>::get_net_element_ref(
    ElementId id) & -> std::expected<std::reference_wrapper<Element>, StarException> {
    auto element = idMap_.get(id);
    if (!element)
        return std::unexpected(std::move(element.error()));
    return std::ref(*element->get());
}

template <dynamic_net_element Element>
auto NetElementDynamicGroup<Element>::last_net_element()
    const& -> std::expected<std::reference_wrapper<Element>, StarException> {
    if (idMap_.empty())
        return std::unexpected(IOException("Dynamic net element group is empty"));
    return std::ref(*std::prev(idMap_.end())->second);
}

template <dynamic_net_element Element>
auto NetElementDynamicGroup<Element>::last_net_element_owner() const
    -> std::expected<std::shared_ptr<Element>, StarException> {
    if (idMap_.empty())
        return std::unexpected(OutOfRangeException("last() called on empty list"));
    return std::prev(idMap_.end())->second;
}

template <dynamic_net_element Element>
auto NetElementDynamicGroup<Element>::net_elements() const -> List<std::shared_ptr<Element>> {
    return idMap_.values();
}

template <dynamic_net_element Element>
void NetElementDynamicGroup<Element>::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    netVersion_ = version;
    changeData_.reset();

    add_change_data_(Reset{});
    for (auto& pair : idMap_) {
        bind_net_child(*pair.second, netVersion_);
        add_change_data_(Add{pair.first});
    }
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::enable_net_interpolation(float extrapolationHint) {
    interpolationEnabled_ = true;
    extrapolationHint_ = extrapolationHint;
    for (auto& p : idMap_) {
        auto result = p.second->enable_net_interpolation(extrapolationHint);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::disable_net_interpolation() {
    interpolationEnabled_ = false;
    extrapolationHint_ = 0.0f;
    for (auto& p : idMap_) {
        auto result = p.second->disable_net_interpolation();
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::tick_net_interpolation(float dt) {
    for (auto& p : idMap_) {
        auto result = p.second->tick_net_interpolation(dt);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::net_store(DataStream& ds, NetCompatibilityRules rules) const {
    buffer_.set_stream_compatibility_version(rules);
    return store_elements_(ds, rules, [&](Element const& child) {
        struct ClearBuffer {
            DataStreamBuffer& buffer;
            ~ClearBuffer() {
                buffer.clear();
            }
        } clear{buffer_};
        if (auto result = child.net_store(buffer_, rules); !result)
            return result;
        return ds.write(buffer_.data());
    });
}

template <dynamic_net_element Element>
std::expected<std::size_t, StarException>
NetElementDynamicGroup<Element>::net_store_size(NetCompatibilityRules rules) const {
    std::size_t size = 0;
    DataStreamFunctions counter({}, [&](std::span<char const> bytes) {
        size += bytes.size();
        return bytes.size();
    });
    counter.set_stream_compatibility_version(rules);
    auto result = store_elements_(counter, rules, [&](Element const& child) {
        auto start = size;
        auto stored = child.net_store(counter, rules);
        if (!stored)
            return stored;
        // A ByteArray has a VLQ length. Only the count matters, so add its
        // prefix after the child instead of materializing it to learn its size.
        return counter.write_vlq_u(size - start).transform([](auto) {});
    });
    if (!result)
        return std::unexpected(std::move(result.error()));
    return size;
}

template <dynamic_net_element Element>
template <typename WriteChild>
std::expected<void, StarException>
NetElementDynamicGroup<Element>::store_elements_(DataStream& ds, NetCompatibilityRules rules,
                                                WriteChild&& writeChild) const {
    if (!check_with_rules(rules))
        return {};
    if (auto result = ds.write_vlq_u(idMap_.size()); !result)
        return std::unexpected(std::move(result.error()));
    for (auto const& [id, child] : idMap_) {
        if (auto result = ds.write_vlq_u(id); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = writeChild(*child); !result)
            return result;
    }
    return {};
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::net_load(DataStream& ds, NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    changeData_.reset(netVersion_ ? netVersion_->get().current() : 0);
    idMap_.clear();
    add_change_data_(Reset{});
    auto count = ds.read_vlq_u();
    if (!count)
        return std::unexpected(std::move(count.error()));
    for (std::uint64_t i = 0; i < *count; ++i) {
        auto id = ds.read_vlq_u();
        if (!id)
            return std::unexpected(std::move(id.error()));
        if (*id == NULL_ELEMENT_ID || *id > std::numeric_limits<ElementId>::max())
            return std::unexpected(IOException("Invalid dynamic net element id"));
        auto bytes = ds.read<ByteArray>();
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        if (auto result = load_element_(static_cast<ElementId>(*id), std::move(*bytes), rules);
            !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<bool, StarException>
NetElementDynamicGroup<Element>::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                                 NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return false;
    struct ClearBuffer {
        DataStreamBuffer& buffer;
        ~ClearBuffer() {
            buffer.clear();
        }
    } clear{buffer_};
    if (fromVersion < changeData_.floor()) {
        {
            auto result = ds.write<bool>(true);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        {
            auto result = net_store(ds, rules);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        return true;

    } else {
        bool deltaWritten = false;
        auto writeCode = [&](std::uint64_t code) -> std::expected<void, StarException> {
            if (!deltaWritten) {
                deltaWritten = true;
                {
                    auto result = ds.write<bool>(false);
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
            }
            if (auto result = ds.write_vlq_u(code); !result)
                return std::unexpected(std::move(result.error()));
            return {};
        };

        for (auto const& change : changeData_.suffix(fromVersion)) {
            if (std::holds_alternative<Add>(change)) {
                auto element = idMap_.find_ref(std::get<Add>(change).id);
                if (!element)
                    continue;
                if (auto result = writeCode(1); !result)
                    return std::unexpected(std::move(result.error()));
                buffer_.set_stream_compatibility_version(rules);
                if (auto result = element->get()->net_store(buffer_, rules); !result)
                    return std::unexpected(std::move(result.error()));
                if (auto result = ds.write(change); !result)
                    return std::unexpected(std::move(result.error()));
                if (auto result = ds.write(buffer_.data()); !result)
                    return std::unexpected(std::move(result.error()));
                buffer_.clear();
            } else {
                if (auto result = writeCode(1); !result)
                    return std::unexpected(std::move(result.error()));
                if (auto result = ds.write(change); !result)
                    return std::unexpected(std::move(result.error()));
            }
        }

        buffer_.set_stream_compatibility_version(rules);
        for (auto& p : idMap_) {
            auto written = p.second->write_net_delta(buffer_, fromVersion, rules);
            if (!written)
                return std::unexpected(std::move(written.error()));
            if (*written) {
                if (auto result = writeCode(std::uint64_t{p.first} + 1); !result)
                    return std::unexpected(std::move(result.error()));
                if (auto result = ds.write_bytes(buffer_.data()); !result)
                    return std::unexpected(std::move(result.error()));
                buffer_.clear();
            }
        }

        if (deltaWritten) {
            auto result = ds.write_vlq_u(0);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }

        return deltaWritten;
    }
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::read_net_delta(DataStream& ds, float interpolationTime,
                                                NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    receivedDeltaIds_.clear();
    struct ClearIds {
        HashSet<ElementId>& ids;
        ~ClearIds() {
            ids.clear();
        }
    } clear{receivedDeltaIds_};
    auto full = ds.read<bool>();
    if (!full)
        return std::unexpected(std::move(full.error()));
    if (*full)
        return net_load(ds, rules);
    while (true) {
        auto code = ds.read_vlq_u();
        if (!code)
            return std::unexpected(std::move(code.error()));
        if (*code == 0)
            break;
        if (*code == 1) {
            auto change = ds.read<ElementChange>();
            if (!change)
                return std::unexpected(std::move(change.error()));
            if (std::holds_alternative<Add>(*change)) {
                auto bytes = ds.read<ByteArray>();
                if (!bytes)
                    return std::unexpected(std::move(bytes.error()));
                auto id = std::get<Add>(*change).id;
                if (id == NULL_ELEMENT_ID)
                    return std::unexpected(IOException("Invalid dynamic net element id"));
                if (auto result = load_element_(id, std::move(*bytes), rules); !result)
                    return std::unexpected(std::move(result.error()));
            } else if (std::holds_alternative<Remove>(*change)) {
                remove_net_element(std::get<Remove>(*change).id);
            } else {
                idMap_.clear();
                add_change_data_(Reset{});
            }
        } else {
            if (*code - 1 > std::numeric_limits<ElementId>::max())
                return std::unexpected(IOException("Dynamic net element id out of range"));
            ElementId id = static_cast<ElementId>(*code - 1);
            auto element = idMap_.get(id);
            if (!element)
                return std::unexpected(std::move(element.error()));
            {
                auto result = element->get()->read_net_delta(ds, interpolationTime, rules);
                if (!result)
                    return std::unexpected(std::move(result.error()));
            }
            if (interpolationEnabled_)
                receivedDeltaIds_.add(id);
        }
    }
    if (interpolationEnabled_) {
        for (auto& p : idMap_) {
            if (!receivedDeltaIds_.contains(p.first)) {
                auto result = p.second->blank_net_delta(interpolationTime);
                if (!result)
                    return std::unexpected(std::move(result.error()));
            }
        }
    }
    return {};
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::blank_net_delta(float interpolationTime) {
    if (interpolationEnabled_) {
        for (auto& p : idMap_) {
            auto result = p.second->blank_net_delta(interpolationTime);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

template <dynamic_net_element Element>
void NetElementDynamicGroup<Element>::add_change_data_(ElementChange change) {
    changeData_.append(mark_net_update(netVersion_), std::move(change));
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::load_element_(ElementId id, ByteArray&& bytes,
                                               NetCompatibilityRules rules) {
    if (!createElement_)
        return std::unexpected(IOException("Missing dynamic net element factory"));
    auto element = createElement_();
    if (!element)
        return std::unexpected(std::move(element.error()));
    if (!*element)
        return std::unexpected(IOException("Null dynamic net element"));
    DataStreamBuffer buffer(std::move(bytes));
    buffer.set_stream_compatibility_version(rules);
    if (auto result = (*element)->net_load(buffer, rules); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ready_element_(*element); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = idMap_.try_emplace(id, std::move(*element)); !result)
        return std::unexpected(std::move(result.error()));
    add_change_data_(Add{id});
    return {};
}

template <dynamic_net_element Element>
[[nodiscard]] std::expected<void, StarException>
NetElementDynamicGroup<Element>::ready_element_(std::shared_ptr<Element> const& element) {
    if (!element)
        return std::unexpected(IOException("Null dynamic net element"));
    bind_net_child(*element, netVersion_);
    if (interpolationEnabled_)
        return element->enable_net_interpolation(extrapolationHint_);
    return element->disable_net_interpolation();
}

}  // namespace Star

export module star.net_element_dynamic_group;

export namespace Star {
using ::Star::dynamic_net_element;
using ::Star::fallible_net_element_visitor;
using ::Star::NetElementDynamicGroup;
}  // namespace Star
