module;
import std;
import star.format;
import star.algorithm;

namespace Star {

template <typename T>
concept small_vector_value =
    std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>;

template <typename T, std::size_t sizeLimit>
concept small_vector_capacity = small_vector_value<T> && requires {
    sizeof(T);
} && sizeLimit <= static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / sizeof(T);

template <typename T, typename... Args>
concept small_vector_constructible = small_vector_value<T> && std::constructible_from<T, Args...>;

template <typename T, typename From>
concept small_vector_assignable =
    small_vector_constructible<T, From> && std::is_assignable_v<T&, From>;

template <typename T>
concept small_vector_relocatable = small_vector_assignable<T, T&&>;

template <typename T>
concept small_vector_equality =
    requires(T const& left, T const& right) { (left != right) ? true : false; };

template <typename T>
concept small_vector_order =
    requires(T const& left, T const& right) { (left < right) ? true : false; };

// Inline storage and a capacity-aware heap owner; no stored raw ownership or
// borrowed cursor state. Iterators and data() retain their contiguous interface.
template <small_vector_value Element, std::size_t inlineCapacity>
requires small_vector_capacity<Element, inlineCapacity>
class SmallVector {
public:
    using value_type = Element;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = value_type&;
    using const_reference = value_type const&;
    using iterator = typename std::span<value_type>::iterator;
    using const_iterator = typename std::span<value_type const>::iterator;
    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;

    SmallVector() {}
    SmallVector(SmallVector const& other)
    requires small_vector_constructible<value_type, const_reference>
        : SmallVector(other.begin(), other.end()) {}

    // Heap ownership transfers even after shrinking below inline capacity.
    SmallVector(SmallVector&& other)
    requires small_vector_constructible<value_type, value_type&&>
    {
        if (other.heap_) {
            heap_ = std::move(other.heap_);
            size_ = std::exchange(other.size_, 0);
        } else {
            for (auto& value : other)
                emplace_back(std::move(value));
            other.clear();
        }
    }

    template <small_vector_value OtherElement, std::size_t otherCapacity>
    requires small_vector_capacity<OtherElement, otherCapacity> &&
             small_vector_constructible<value_type, OtherElement const&>
    SmallVector(SmallVector<OtherElement, otherCapacity> const& other)
        : SmallVector(other.begin(), other.end()) {}

    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    requires small_vector_constructible<value_type, std::iter_reference_t<Iterator>>
    SmallVector(Iterator first, Sentinel last) {
        if constexpr (std::forward_iterator<Iterator>) {
            auto count = range_size_(first, last);
            reserve(count);
            if constexpr (std::contiguous_iterator<Iterator> &&
                          std::is_trivially_constructible_v<value_type,
                                                            std::iter_reference_t<Iterator>>) {
                std::uninitialized_copy_n(first, count, data());
                size_ = count;
                return;
            }
        }
        for (; first != last; ++first)
            emplace_back(*first);
    }

    SmallVector(size_type count, const_reference value = value_type())
    requires small_vector_constructible<value_type, const_reference>
    {
        resize(count, value);
    }

    SmallVector(std::initializer_list<value_type> values)
    requires small_vector_constructible<value_type, const_reference>
        : SmallVector(values.begin(), values.end()) {}

    ~SmallVector() {
        clear();
    }

    SmallVector& operator=(SmallVector const& other)
    requires small_vector_assignable<value_type, const_reference>
    {
        if (this == &other)
            return *this;
        reserve(other.size());
        auto overlap = std::min(size(), other.size());
        std::copy_n(other.begin(), overlap, begin());
        while (size() < other.size())
            emplace_back(other[size()]);
        while (size() > other.size())
            discard_back_();
        return *this;
    }

    SmallVector& operator=(SmallVector&& other)
    requires small_vector_relocatable<value_type>
    {
        if (this == &other)
            return *this;
        if (other.heap_) {
            clear();
            heap_ = std::move(other.heap_);
            size_ = std::exchange(other.size_, 0);
        } else {
            auto overlap = std::min(size(), other.size());
            std::move(other.begin(), other.begin() + overlap, begin());
            while (size() < other.size())
                emplace_back(std::move(other[size()]));
            while (size() > other.size())
                discard_back_();
            other.clear();
        }
        return *this;
    }

    SmallVector& operator=(std::initializer_list<value_type> values)
    requires small_vector_assignable<value_type, const_reference>
    {
        reserve(values.size());
        auto overlap = std::min(size(), values.size());
        std::copy_n(values.begin(), overlap, begin());
        while (size() < values.size())
            emplace_back(values.begin()[size()]);
        while (size() > values.size())
            discard_back_();
        return *this;
    }

    size_type size() const noexcept {
        return size_;
    }
    bool empty() const noexcept {
        return size_ == 0;
    }
    size_type capacity() const noexcept {
        return heap_ ? heap_.get_deleter().capacity : inlineCapacity;
    }
    static constexpr size_type max_size() noexcept {
        return static_cast<size_type>(std::numeric_limits<difference_type>::max()) /
               sizeof(value_type);
    }

    void resize(size_type count, const_reference value = value_type())
    requires small_vector_constructible<value_type, const_reference>
    {
        while (size() > count)
            discard_back_();
        if (size() == count)
            return;
        auto fill = std::cref(value);
        if (count > capacity()) {
            // Rebase a fill element onto its new storage before copying it.
            auto address = std::addressof(value);
            auto less = std::less<value_type const*>{};
            if (!less(address, data()) && less(address, data() + size())) {
                auto index = address - data();
                reserve(count);
                fill = std::cref(data()[index]);
            } else {
                reserve(count);
            }
        }
        if constexpr (std::is_trivially_copy_constructible_v<value_type>) {
            std::uninitialized_fill_n(data() + size(), count - size(), fill.get());
            size_ = count;
        } else {
            while (size() < count)
                emplace_back(fill.get());
        }
    }

    void reserve(size_type requested)
    requires small_vector_constructible<value_type, value_type&&>
    {
        if (requested > capacity())
            publish_growth_(allocate_growth_(requested), size());
    }

    [[nodiscard]] std::expected<std::reference_wrapper<value_type>, StarException>
    at(size_type index) {
        if (index >= size())
            return std::unexpected(
                OutOfRangeException::format("out of range in SmallVector::at({})", index));
        return std::ref(data()[index]);
    }
    [[nodiscard]] std::expected<std::reference_wrapper<value_type const>, StarException>
    at(size_type index) const {
        if (index >= size())
            return std::unexpected(
                OutOfRangeException::format("out of range in SmallVector::at({})", index));
        return std::cref(data()[index]);
    }
    reference operator[](size_type index) {
        if constexpr (DEBUG_ENABLED)
            star_assert_failed(index < size());
        return data()[index];
    }
    const_reference operator[](size_type index) const {
        if constexpr (DEBUG_ENABLED)
            star_assert_failed(index < size());
        return data()[index];
    }

    // Bound cursors by storage so that appending without reallocation preserves them.
    iterator begin() noexcept {
        return std::span(data(), capacity()).begin();
    }
    const_iterator begin() const noexcept {
        return std::span(data(), capacity()).begin();
    }
    iterator end() noexcept {
        return begin() + size();
    }
    const_iterator end() const noexcept {
        return begin() + size();
    }
    reverse_iterator rbegin() noexcept {
        return reverse_iterator(end());
    }
    const_reverse_iterator rbegin() const noexcept {
        return const_reverse_iterator(end());
    }
    reverse_iterator rend() noexcept {
        return reverse_iterator(begin());
    }
    const_reverse_iterator rend() const noexcept {
        return const_reverse_iterator(begin());
    }

    // Inline storage has a stable non-null address, including zero capacity.
    value_type* data() noexcept {
        return heap_ ? heap_.get() : reinterpret_cast<value_type*>(inline_.data());
    }
    value_type const* data() const noexcept {
        return heap_ ? heap_.get() : reinterpret_cast<value_type const*>(inline_.data());
    }

    void push_back(value_type value)
    requires small_vector_constructible<value_type, value_type&&>
    {
        emplace_back(std::move(value));
    }
    [[nodiscard]] std::expected<void, StarException> pop_back() {
        if (empty())
            return std::unexpected(
                OutOfRangeException("SmallVector::pop_back called on empty SmallVector"));
        discard_back_();
        return {};
    }

    iterator insert(iterator position, value_type value)
    requires small_vector_relocatable<value_type>
    {
        auto index = static_cast<size_type>(position - begin());
        emplace(position, std::move(value));
        return begin() + index;
    }
    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    requires small_vector_constructible<value_type, std::iter_reference_t<Iterator>> &&
             small_vector_relocatable<value_type>
    iterator insert(iterator position, Iterator first, Sentinel last) {
        auto index = static_cast<size_type>(position - begin());
        auto previousSize = size();
        if constexpr (std::forward_iterator<Iterator> || std::sized_sentinel_for<Sentinel, Iterator>) {
            auto requested = checked_add_(previousSize, range_size_(first, last));
            if (requested > capacity()) {
                auto replacement = allocate_growth_(requested);
                auto tail = replacement.get() + previousSize;
                for (; first != last; ++first)
                    std::construct_at(tail++, *first);
                publish_growth_(std::move(replacement), requested);
            } else {
                for (; first != last; ++first)
                    emplace_back(*first);
            }
        } else {
            for (; first != last && size() < capacity(); ++first)
                emplace_back(*first);
            if (first != last) {
                // A single-pass adaptor may still be reading the original storage.
                SmallVector<value_type, 0> suffix(std::move(first), last);
                reserve(checked_add_(size(), suffix.size()));
                for (auto& item : suffix)
                    emplace_back(std::move(item));
            }
        }
        std::rotate(begin() + index, begin() + previousSize, end());
        return begin() + index;
    }
    iterator insert(iterator position, std::initializer_list<value_type> values)
    requires small_vector_constructible<value_type, const_reference> &&
             small_vector_relocatable<value_type>
    {
        return insert(position, values.begin(), values.end());
    }

    template <typename... Args>
    requires small_vector_constructible<value_type, Args&&...> &&
             small_vector_relocatable<value_type>
    void emplace(iterator position, Args&&... args) {
        auto index = static_cast<size_type>(position - begin());
        value_type value(std::forward<Args>(args)...);
        reserve(checked_add_(size(), 1));
        if (index == size()) {
            emplace_back(std::move(value));
            return;
        }
        emplace_back(std::move(*(end() - 1)));
        std::move_backward(begin() + index, end() - 2, end() - 1);
        operator[](index) = std::move(value);
    }
    template <typename... Args>
    requires small_vector_constructible<value_type, Args&&...> &&
             small_vector_constructible<value_type, value_type&&>
    void emplace_back(Args&&... args) {
        if (size() == capacity()) {
            auto requested = checked_add_(size(), 1);
            auto replacement = allocate_growth_(requested);
            std::construct_at(replacement.get() + size(), std::forward<Args>(args)...);
            publish_growth_(std::move(replacement), requested);
            return;
        }
        std::construct_at(data() + size(), std::forward<Args>(args)...);
        ++size_;
    }

    void clear() {
        while (!empty())
            discard_back_();
    }
    iterator erase(iterator position)
    requires small_vector_relocatable<value_type>
    {
        auto index = static_cast<size_type>(position - begin());
        // Assignments may append without reallocating: retain the live size bound.
        for (size_type i = index; i < size() - 1; ++i)
            operator[](i) = std::move(operator[](i + 1));
        discard_back_();
        return begin() + index;
    }
    iterator erase(iterator first, iterator last)
    requires small_vector_relocatable<value_type>
    {
        auto startIndex = static_cast<size_type>(first - begin());
        auto endIndex = static_cast<size_type>(last - begin());
        auto count = endIndex - startIndex;
        if (count == 0)
            return first;
        for (size_type i = endIndex; i < size(); ++i)
            operator[](startIndex + i - endIndex) = std::move(operator[](i));
        while (count--)
            discard_back_();
        return begin() + startIndex;
    }

    bool operator==(SmallVector const& other) const
    requires small_vector_equality<value_type>
    {
        if (this == &other)
            return true;
        if (size() != other.size())
            return false;
        if constexpr (std::is_floating_point_v<value_type>) {
            // Preserve floating comparison under production fast-math.
            for (size_type i = 0; i < size(); ++i)
                if (operator[](i) != other[i])
                    return false;
            return true;
        } else {
            return std::equal(begin(), end(), other.begin(),
                              [](const_reference left, const_reference right) -> bool {
                                  if (left != right)
                                      return false;
                                  return true;
                              });
        }
    }
    bool operator<(SmallVector const& other) const
    requires small_vector_order<value_type>
    {
        if constexpr (std::is_floating_point_v<value_type>) {
            for (size_type i = 0; i < size(); ++i) {
                if (i >= other.size())
                    return false;
                if (operator[](i) < other[i])
                    return true;
                else if (other[i] < operator[](i))
                    return false;
            }
            return size() < other.size();
        } else {
            return std::lexicographical_compare(begin(), end(), other.begin(), other.end(),
                                                [](const_reference left,
                                                   const_reference right) -> bool {
                                                    if (left < right)
                                                        return true;
                                                    return false;
                                                });
        }
    }
private:
    struct StorageDeleter {
        size_type capacity = 0;
        void operator()(value_type* allocation) const noexcept {
            std::allocator<value_type>{}.deallocate(allocation, capacity);
        }
    };
    using StorageOwner = std::unique_ptr<value_type[], StorageDeleter>;

    StorageOwner allocate_growth_(size_type requested) const {
        if (requested > max_size())
            fatal_error("SmallVector capacity exceeds max_size", false);
        auto grown = capacity() > max_size() / 2 ? max_size() : capacity() * 2;
        auto count = std::max(grown, requested);
        return StorageOwner(std::allocator<value_type>{}.allocate(count), StorageDeleter{count});
    }
    // Construct any new tail first: its arguments can borrow elements or their subobjects.
    void publish_growth_(StorageOwner replacement, size_type newSize) {
        auto previous = std::span<value_type>(data(), size());
        for (size_type i = 0; i < previous.size(); ++i)
            std::construct_at(replacement.get() + i, std::move(previous[i]));
        auto previousOwner = std::move(heap_);
        heap_ = std::move(replacement);
        size_ = newSize;
        std::destroy_n(previous.data(), previous.size());
    }
    static size_type checked_add_(size_type size, size_type extra) {
        if (extra > max_size() - size)
            fatal_error("SmallVector capacity exceeds max_size", false);
        return size + extra;
    }
    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    static size_type range_size_(Iterator const& first, Sentinel last) {
        auto count = std::ranges::distance(first, last);
        if (!std::in_range<size_type>(count) || static_cast<size_type>(count) > max_size())
            fatal_error("SmallVector capacity exceeds max_size", false);
        return static_cast<size_type>(count);
    }
    void discard_back_() {
        --size_;
        std::destroy_at(data() + size());
    }

    alignas(value_type) std::array<std::byte, inlineCapacity ? inlineCapacity * sizeof(value_type)
                                                             : alignof(value_type)> inline_;
    StorageOwner heap_{nullptr, StorageDeleter{0}};
    size_type size_ = 0;
};

}  // namespace Star

export module star.small_vector;

export namespace Star {
using ::Star::small_vector_assignable;
using ::Star::small_vector_capacity;
using ::Star::small_vector_constructible;
using ::Star::small_vector_equality;
using ::Star::small_vector_order;
using ::Star::small_vector_relocatable;
using ::Star::small_vector_value;
using ::Star::SmallVector;
}  // namespace Star
