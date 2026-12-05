module;
import std;
import star.format;

namespace Star {

struct StaticVectorSizeExceptionTag {
    static constexpr std::string_view name() {
        return "StaticVectorSizeException";
    }
};
using StaticVectorSizeException = StarError<StaticVectorSizeExceptionTag, StarException>;

// Stack allocated vector of elements with a dynamic size which must be less
// than a given maximum.  Acts like a vector with a built-in allocator of a
// maximum size. Capacity rejection is an explicit diagnostic.
template <typename Element, std::size_t fixedCapacity>
class StaticVector {
public:
    using iterator = typename std::span<Element>::iterator;
    using const_iterator = typename std::span<Element const>::iterator;

    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;

    using value_type = Element;

    using reference = Element&;
    using const_reference = Element const&;

    static constexpr std::size_t capacity() noexcept {
        return fixedCapacity;
    }
    static constexpr std::size_t max_size() noexcept {
        return fixedCapacity;
    }

    StaticVector();
    StaticVector(StaticVector const& other);
    StaticVector(StaticVector&& other);
    template <typename OtherElement, std::size_t otherCapacity>
    [[nodiscard]]
    static std::expected<StaticVector, StarException>
    create(StaticVector<OtherElement, otherCapacity> const& other);
    template <class Iterator>
    [[nodiscard]]
    static std::expected<StaticVector, StarException> create(Iterator first, Iterator last);
    [[nodiscard]]
    static std::expected<StaticVector, StarException> create(std::size_t size,
                                                             Element const& value = Element());
    [[nodiscard]]
    static std::expected<StaticVector, StarException> create(std::initializer_list<Element> list);
    ~StaticVector();

    StaticVector& operator=(StaticVector const& other);
    StaticVector& operator=(StaticVector&& other);
    [[nodiscard]]
    std::expected<void, StarException> assign(std::initializer_list<Element> list);

    std::size_t size() const;
    bool empty() const;
    [[nodiscard]]
    std::expected<void, StarException> resize(std::size_t size, Element const& e = Element());

    [[nodiscard]]
    std::expected<std::reference_wrapper<Element>, StarException> at(std::size_t i);
    [[nodiscard]]
    std::expected<std::reference_wrapper<Element const>, StarException> at(std::size_t i) const;

    reference operator[](std::size_t i);
    const_reference operator[](std::size_t i) const;

    const_iterator begin() const;
    const_iterator end() const;

    iterator begin();
    iterator end();

    const_reverse_iterator rbegin() const;
    const_reverse_iterator rend() const;

    reverse_iterator rbegin();
    reverse_iterator rend();

    // Pointer to internal data, always valid even if empty.
    Element const* data() const;
    Element* data();

    [[nodiscard]]
    std::expected<void, StarException> push_back(Element e);
    [[nodiscard]]
    std::expected<void, StarException> pop_back();

    [[nodiscard]]
    std::expected<iterator, StarException> insert(iterator pos, Element e);
    template <typename Iterator>
    [[nodiscard]]
    std::expected<iterator, StarException> insert(iterator pos, Iterator begin, Iterator end);
    [[nodiscard]]
    std::expected<iterator, StarException> insert(iterator pos,
                                                  std::initializer_list<Element> list);

    template <typename... Args>
    [[nodiscard]]
    std::expected<void, StarException> emplace(iterator pos, Args&&... args);

    template <typename... Args>
    [[nodiscard]]
    std::expected<void, StarException> emplace_back(Args&&... args);

    void clear();

    iterator erase(iterator pos);
    iterator erase(iterator first, iterator last);

    bool operator==(StaticVector const& other) const;
    bool operator!=(StaticVector const& other) const;
    bool operator<(StaticVector const& other) const;
private:
    template <typename... Args>
    void append_known_(Args&&... args) {
        std::construct_at(data() + size_, std::forward<Args>(args)...);
        ++size_;
    }
    void discard_back_() {
        --size_;
        std::destroy_at(data() + size_);
    }
    std::size_t size_ = 0;
    alignas(Element)
        std::byte elements_[fixedCapacity ? fixedCapacity * sizeof(Element) : alignof(Element)];
};

template <typename Element, std::size_t fixedCapacity>
StaticVector<Element, fixedCapacity>::StaticVector() {}

template <typename Element, std::size_t fixedCapacity>
StaticVector<Element, fixedCapacity>::~StaticVector() {
    clear();
}

template <typename Element, std::size_t fixedCapacity>
StaticVector<Element, fixedCapacity>::StaticVector(StaticVector const& other) : StaticVector() {
    for (auto const& e : other)
        append_known_(e);
}

template <typename Element, std::size_t fixedCapacity>
StaticVector<Element, fixedCapacity>::StaticVector(StaticVector&& other) : StaticVector() {
    for (auto& e : other)
        append_known_(std::move(e));
}

template <typename Element, std::size_t fixedCapacity>
template <typename OtherElement, std::size_t otherCapacity>
auto StaticVector<Element, fixedCapacity>::create(
    StaticVector<OtherElement, otherCapacity> const& other)
    -> std::expected<StaticVector, StarException> {
    return create(other.begin(), other.end());
}

template <typename Element, std::size_t fixedCapacity>
template <class Iterator>
auto StaticVector<Element, fixedCapacity>::create(Iterator first, Iterator last)
    -> std::expected<StaticVector, StarException> {
    StaticVector result;
    auto inserted = result.insert(result.begin(), first, last);
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return result;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::create(std::size_t size, Element const& value)
    -> std::expected<StaticVector, StarException> {
    StaticVector result;
    auto resized = result.resize(size, value);
    if (!resized)
        return std::unexpected(std::move(resized.error()));
    return result;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::create(std::initializer_list<Element> list)
    -> std::expected<StaticVector, StarException> {
    return create(list.begin(), list.end());
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::operator=(StaticVector const& other) -> StaticVector& {
    if (this == &other)
        return *this;

    auto overlap = std::min(size_, other.size());
    std::copy_n(other.begin(), overlap, begin());
    while (size_ < other.size())
        append_known_(other[size_]);
    while (size_ > other.size())
        discard_back_();

    return *this;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::operator=(StaticVector&& other) -> StaticVector& {
    if (this == &other)
        return *this;

    auto overlap = std::min(size_, other.size());
    std::move(other.begin(), other.begin() + overlap, begin());
    while (size_ < other.size())
        append_known_(std::move(other[size_]));
    while (size_ > other.size())
        discard_back_();

    return *this;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::assign(std::initializer_list<Element> list)
    -> std::expected<void, StarException> {
    if (list.size() > fixedCapacity)
        return std::unexpected(
            StaticVectorSizeException::format("StaticVector assignment size {} out of range {}",
                                              list.size(), fixedCapacity));
    auto overlap = std::min(size_, list.size());
    std::copy_n(list.begin(), overlap, begin());
    while (size_ < list.size())
        append_known_(list.begin()[size_]);
    while (size_ > list.size())
        discard_back_();
    return {};
}

template <typename Element, std::size_t fixedCapacity>
std::size_t StaticVector<Element, fixedCapacity>::size() const {
    return size_;
}

template <typename Element, std::size_t fixedCapacity>
bool StaticVector<Element, fixedCapacity>::empty() const {
    return size_ == 0;
}

template <typename Element, std::size_t fixedCapacity>
std::expected<void, StarException> StaticVector<Element, fixedCapacity>::resize(std::size_t size,
                                                                                Element const& e) {
    if (size > fixedCapacity)
        return std::unexpected(
            StaticVectorSizeException::format("StaticVector::resize({}) out of range {}", size,
                                              fixedCapacity));
    while (size_ > size)
        discard_back_();
    while (size_ < size)
        append_known_(e);
    return {};
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::at(std::size_t i)
    -> std::expected<std::reference_wrapper<Element>, StarException> {
    if (i >= size_)
        return std::unexpected(
            OutOfRangeException::format("out of range in StaticVector::at({})", i));
    return std::reference_wrapper<Element>(data()[i]);
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::at(std::size_t i) const
    -> std::expected<std::reference_wrapper<Element const>, StarException> {
    if (i >= size_)
        return std::unexpected(
            OutOfRangeException::format("out of range in StaticVector::at({})", i));
    return std::reference_wrapper<Element const>(data()[i]);
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::operator[](std::size_t i) -> reference {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((i < size_));
    }
    return data()[i];
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::operator[](std::size_t i) const -> const_reference {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((i < size_));
    }
    return data()[i];
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::begin() const -> const_iterator {
    return std::span(data(), capacity()).begin();
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::end() const -> const_iterator {
    return begin() + size_;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::begin() -> iterator {
    return std::span(data(), capacity()).begin();
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::end() -> iterator {
    return begin() + size_;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::rbegin() const -> const_reverse_iterator {
    return const_reverse_iterator(end());
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::rend() const -> const_reverse_iterator {
    return const_reverse_iterator(begin());
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::rbegin() -> reverse_iterator {
    return reverse_iterator(end());
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::rend() -> reverse_iterator {
    return reverse_iterator(begin());
}

template <typename Element, std::size_t fixedCapacity>
Element const* StaticVector<Element, fixedCapacity>::data() const {
    return reinterpret_cast<Element const*>(elements_);
}

template <typename Element, std::size_t fixedCapacity>
Element* StaticVector<Element, fixedCapacity>::data() {
    return reinterpret_cast<Element*>(elements_);
}

template <typename Element, std::size_t fixedCapacity>
std::expected<void, StarException> StaticVector<Element, fixedCapacity>::push_back(Element e) {
    return emplace_back(std::move(e));
}

template <typename Element, std::size_t fixedCapacity>
std::expected<void, StarException> StaticVector<Element, fixedCapacity>::pop_back() {
    if (size_ == 0)
        return std::unexpected(
            OutOfRangeException("StaticVector::pop_back called on empty StaticVector"));
    discard_back_();
    return {};
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::insert(iterator pos, Element e)
    -> std::expected<iterator, StarException> {
    auto index = static_cast<std::size_t>(pos - begin());
    auto inserted = emplace(pos, std::move(e));
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return begin() + index;
}

template <typename Element, std::size_t fixedCapacity>
template <typename Iterator>
auto StaticVector<Element, fixedCapacity>::insert(iterator pos, Iterator first, Iterator last)
    -> std::expected<iterator, StarException> {
    auto index = static_cast<std::size_t>(pos - begin());
    auto previousSize = size();
    if constexpr (std::forward_iterator<Iterator>) {
        if (static_cast<std::size_t>(std::distance(first, last)) > fixedCapacity - previousSize)
            return std::unexpected(
                StaticVectorSizeException::
                    format("StaticVector::insert would extend StaticVector beyond size {}",
                           fixedCapacity));
    }
    for (; first != last; ++first) {
        auto added = emplace_back(*first);
        if (!added) {
            while (size() > previousSize)
                discard_back_();
            return std::unexpected(std::move(added.error()));
        }
    }
    std::rotate(begin() + index, begin() + previousSize, end());
    return begin() + index;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::insert(iterator pos, std::initializer_list<Element> list)
    -> std::expected<iterator, StarException> {
    return insert(pos, list.begin(), list.end());
}

template <typename Element, std::size_t fixedCapacity>
template <typename... Args>
std::expected<void, StarException> StaticVector<Element, fixedCapacity>::emplace(iterator pos,
                                                                                 Args&&... args) {
    auto index = static_cast<std::size_t>(pos - begin());
    if (size_ == fixedCapacity)
        return std::unexpected(
            StaticVectorSizeException::
                format("StaticVector::emplace would extend StaticVector beyond size {}",
                       fixedCapacity));
    Element value(std::forward<Args>(args)...);
    if (index == size()) {
        append_known_(std::move(value));
        return {};
    }
    append_known_(std::move(*(end() - 1)));
    std::move_backward(begin() + index, end() - 2, end() - 1);
    operator[](index) = std::move(value);
    return {};
}

template <typename Element, std::size_t fixedCapacity>
template <typename... Args>
std::expected<void, StarException>
StaticVector<Element, fixedCapacity>::emplace_back(Args&&... args) {
    if (size_ == fixedCapacity)
        return std::unexpected(
            StaticVectorSizeException::
                format("StaticVector::emplace_back would extend StaticVector beyond size {}",
                       fixedCapacity));
    append_known_(std::forward<Args>(args)...);
    return {};
}

template <typename Element, std::size_t fixedCapacity>
void StaticVector<Element, fixedCapacity>::clear() {
    while (size_ != 0)
        discard_back_();
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::erase(iterator pos) -> iterator {
    std::size_t index = pos - begin();
    // Move assignments may change size_; keep the live bound for each shift.
    for (std::size_t i = index; i < size_ - 1; ++i)
        operator[](i) = std::move(operator[](i + 1));
    discard_back_();
    return begin() + index;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticVector<Element, fixedCapacity>::erase(iterator first, iterator last) -> iterator {
    std::size_t startIndex = first - begin();
    std::size_t endIndex = last - begin();
    std::size_t toRemove = endIndex - startIndex;
    if (toRemove == 0)
        return first;
    // Move assignments may append elements that must also be shifted.
    for (std::size_t i = endIndex; i < size_; ++i)
        operator[](startIndex + (i - endIndex)) = std::move(operator[](i));
    while (toRemove--)
        discard_back_();
    return begin() + startIndex;
}

template <typename Element, std::size_t fixedCapacity>
bool StaticVector<Element, fixedCapacity>::operator==(StaticVector const& other) const {
    if (this == &other)
        return true;

    if (size_ != other.size_)
        return false;
    // Preserve the original nonfinite comparison behavior under fast-math.
    if constexpr (std::is_floating_point_v<Element>) {
        for (std::size_t i = 0; i < size_; ++i) {
            if (operator[](i) != other[i])
                return false;
        }
        return true;
    } else {
        return std::equal(begin(), end(), other.begin(),
                          [](Element const& left, Element const& right) {
                              if (left != right)
                                  return false;
                              return true;
                          });
    }
}

template <typename Element, std::size_t fixedCapacity>
bool StaticVector<Element, fixedCapacity>::operator!=(StaticVector const& other) const {
    return !operator==(other);
}

template <typename Element, std::size_t fixedCapacity>
bool StaticVector<Element, fixedCapacity>::operator<(StaticVector const& other) const {
    // Preserve the original nonfinite comparison behavior under fast-math.
    if constexpr (std::is_floating_point_v<Element>) {
        for (std::size_t i = 0; i < size_; ++i) {
            if (i >= other.size())
                return false;

            Element const& a = operator[](i);
            Element const& b = other[i];

            if (a < b)
                return true;
            else if (b < a)
                return false;
        }

        return size_ < other.size();
    } else {
        return std::lexicographical_compare(begin(), end(), other.begin(), other.end(),
                                            [](Element const& left, Element const& right) {
                                                if (left < right)
                                                    return true;
                                                return false;
                                            });
    }
}

}  // namespace Star

export module star.static_vector;

export namespace Star {
using ::Star::StaticVectorSizeExceptionTag;
using ::Star::StaticVectorSizeException;
using ::Star::StaticVector;
}  // namespace Star
