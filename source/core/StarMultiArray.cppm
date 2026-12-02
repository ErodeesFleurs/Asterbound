module;
import std;
import star.format;
import star.text_formatter;
import star.list;
import star.array;
import star.optional;

namespace Star {

struct MultiArrayExceptionTag {
    static constexpr std::string_view name() {
        return "MultiArrayException";
    }
};
using MultiArrayException = StarError<MultiArrayExceptionTag, StarException>;

template <std::size_t rank, typename... Dimensions>
concept multi_array_dimensions =
    sizeof...(Dimensions) == rank &&
    ((std::integral<Dimensions> && !std::same_as<std::remove_cv_t<Dimensions>, bool> &&
      std::convertible_to<Dimensions, std::size_t>) &&
     ...);

template <typename Reference, typename Source>
concept multi_array_assignable = requires(Reference&& element, Source&& source) {
    std::forward<Reference>(element) = std::forward<Source>(source);
};

template <typename Op, typename Index, typename Reference>
concept multi_array_callback = requires(Op& op, Index& index, Reference&& element) {
    std::invoke(op, index, std::forward<Reference>(element));
};

// Owning, last-axis-contiguous storage, matching std::layout_right. Element
// references follow the storage's reference type, including vector<bool> proxies.
template <typename ElementT, std::size_t arrayRank>
requires(arrayRank > 0)
class MultiArray {
public:
    using Storage = List<ElementT>;
    using Element = ElementT;
    static constexpr std::size_t RANK = arrayRank;
    using IndexArray = Array<std::size_t, RANK>;
    using SizeArray = Array<std::size_t, RANK>;
    using Extents = std::dextents<std::size_t, RANK>;
    using View = std::mdspan<Element, Extents, std::layout_right>;
    using ConstView = std::mdspan<Element const, Extents, std::layout_right>;
    using iterator = typename Storage::iterator;
    using const_iterator = typename Storage::const_iterator;
    using value_type = Element;
    using reference = typename Storage::reference;
    using const_reference = typename Storage::const_reference;

    MultiArray() = default;
    MultiArray(MultiArray const&)
    requires std::is_copy_constructible_v<Element>
    = default;
    MultiArray& operator=(MultiArray const&)
    requires(std::is_copy_constructible_v<Element> && std::is_copy_assignable_v<Element>)
    = default;

    MultiArray(MultiArray&& other) noexcept : data_(std::move(other.data_)), shape_(other.shape_) {
        other.clear();
    }

    MultiArray& operator=(MultiArray&& other) noexcept {
        if (this != std::addressof(other)) {
            data_ = std::move(other.data_);
            shape_ = other.shape_;
            other.clear();
        }
        return *this;
    }

    explicit MultiArray(SizeArray const& shape)
    requires(std::is_default_constructible_v<Element> && std::is_move_constructible_v<Element>)
    {
        require_success_(set_size(shape));
    }

    explicit MultiArray(SizeArray const& shape, Element const& value)
    requires(std::is_copy_constructible_v<Element> && std::is_move_constructible_v<Element>)
    {
        require_success_(set_size(shape, value));
    }

    template <typename... Dimensions>
    requires(multi_array_dimensions<RANK, Dimensions...> &&
             std::is_default_constructible_v<Element> && std::is_move_constructible_v<Element>)
    explicit MultiArray(Dimensions... dimensions) {
        auto shape = checked_dimensions_(dimensions...);
        if (!shape) {
            Star::fatal_error(shape.error().what(), false);
            return;
        }
        require_success_(set_size(*shape));
    }

    SizeArray const& extents() const noexcept {
        return shape_;
    }
    std::size_t extent(std::size_t dimension) const noexcept {
        return shape_[dimension];
    }
    std::size_t size() const noexcept {
        return data_.size();
    }
    bool empty() const noexcept {
        return data_.empty();
    }
    std::size_t capacity() const noexcept {
        return data_.capacity();
    }
    std::size_t max_size() const noexcept {
        return data_.max_size();
    }

    void clear() {
        data_.clear();
        shape_.fill(0);
    }

    // Preserve the coordinate intersection; initialize only newly added cells.
    [[nodiscard]] std::expected<void, StarException> resize(SizeArray const& shape)
    requires(std::is_default_constructible_v<Element> && std::is_move_constructible_v<Element> &&
             (std::is_constructible_v<Element, const_reference> ||
              multi_array_assignable<reference, const_reference>))
    {
        auto count = checked_size_(shape);
        if (!count)
            return std::unexpected(std::move(count.error()));
        return resize_impl_(shape, *count, [](Storage& data, std::size_t count) {
            data.resize(data.size() + count);
        });
    }

    [[nodiscard]] std::expected<void, StarException> resize(SizeArray const& shape,
                                                            Element const& value)
    requires(std::is_copy_constructible_v<Element> && std::is_move_constructible_v<Element>)
    {
        auto count = checked_size_(shape);
        if (!count)
            return std::unexpected(std::move(count.error()));
        return resize_impl_(shape, *count, [&](Storage& data, std::size_t count) {
            data.resize(data.size() + count, value);
        });
    }

    template <typename... Dimensions>
    requires(multi_array_dimensions<RANK, Dimensions...> &&
             std::is_default_constructible_v<Element> && std::is_move_constructible_v<Element> &&
             (std::is_constructible_v<Element, const_reference> ||
              multi_array_assignable<reference, const_reference>))
    [[nodiscard]] std::expected<void, StarException> resize(Dimensions... dimensions) {
        auto shape = checked_dimensions_(dimensions...);
        if (!shape)
            return std::unexpected(std::move(shape.error()));
        return resize(*shape);
    }

    void fill(Element const& element)
    requires multi_array_assignable<reference, Element const&>
    {
        std::fill(data_.begin(), data_.end(), element);
    }

    // Linear vector resize: retain the old prefix, initialize appended cells only.
    // Unlike resize(), this does not preserve multidimensional coordinates.
    [[nodiscard]] std::expected<void, StarException> set_size(SizeArray const& shape)
    requires(std::is_default_constructible_v<Element> && std::is_move_constructible_v<Element>)
    {
        auto count = checked_size_(shape);
        if (!count)
            return std::unexpected(std::move(count.error()));
        data_.resize(*count);
        shape_ = shape;
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> set_size(SizeArray const& shape,
                                                              Element const& value)
    requires(std::is_copy_constructible_v<Element> && std::is_move_constructible_v<Element>)
    {
        auto count = checked_size_(shape);
        if (!count)
            return std::unexpected(std::move(count.error()));
        data_.resize(*count, value);
        shape_ = shape;
        return {};
    }

    template <typename... Dimensions>
    requires(multi_array_dimensions<RANK, Dimensions...> &&
             std::is_default_constructible_v<Element> && std::is_move_constructible_v<Element>)
    [[nodiscard]] std::expected<void, StarException> set_size(Dimensions... dimensions) {
        auto shape = checked_dimensions_(dimensions...);
        if (!shape)
            return std::unexpected(std::move(shape.error()));
        return set_size(*shape);
    }

    reference operator[](std::size_t index) {
        return data_[index];
    }
    const_reference operator[](std::size_t index) const {
        return data_[index];
    }
    reference operator()(IndexArray const& index) {
        return data_[linear_index_(index)];
    }
    const_reference operator()(IndexArray const& index) const {
        return data_[linear_index_(index)];
    }

    template <typename... Dimensions>
    requires multi_array_dimensions<RANK, Dimensions...>
    reference operator()(Dimensions... dimensions) {
        return (*this)(unchecked_dimensions_(dimensions...));
    }

    template <typename... Dimensions>
    requires multi_array_dimensions<RANK, Dimensions...>
    const_reference operator()(Dimensions... dimensions) const {
        return (*this)(unchecked_dimensions_(dimensions...));
    }

    [[nodiscard]] std::expected<std::reference_wrapper<Element>, StarException>
    at(IndexArray const& index) &
    requires std::same_as<reference, Element&>
    {
        if (!contains_(index))
            return std::unexpected(
                MultiArrayException(Star::format("Out of bounds on MultiArray::at({})", index)));
        return std::reference_wrapper<Element>(data_[linear_index_(index)]);
    }

    [[nodiscard]] std::expected<std::reference_wrapper<Element const>, StarException>
    at(IndexArray const& index) const&
    requires std::same_as<const_reference, Element const&>
    {
        if (!contains_(index))
            return std::unexpected(
                MultiArrayException(Star::format("Out of bounds on MultiArray::at({})", index)));
        return std::reference_wrapper<Element const>(data_[linear_index_(index)]);
    }

    void at(IndexArray const&) && = delete;
    void at(IndexArray const&) const&& = delete;

    template <typename... Dimensions>
    requires(multi_array_dimensions<RANK, Dimensions...> && std::same_as<reference, Element&>)
    [[nodiscard]] std::expected<std::reference_wrapper<Element>, StarException>
    at(Dimensions... dimensions) & {
        auto index = checked_dimensions_(dimensions...);
        if (!index)
            return std::unexpected(std::move(index.error()));
        return at(*index);
    }

    template <typename... Dimensions>
    requires(multi_array_dimensions<RANK, Dimensions...> &&
             std::same_as<const_reference, Element const&>)
    [[nodiscard]] std::expected<std::reference_wrapper<Element const>, StarException>
    at(Dimensions... dimensions) const& {
        auto index = checked_dimensions_(dimensions...);
        if (!index)
            return std::unexpected(std::move(index.error()));
        return at(*index);
    }

    template <typename... Dimensions>
    requires multi_array_dimensions<RANK, Dimensions...>
    void at(Dimensions...) && = delete;
    template <typename... Dimensions>
    requires multi_array_dimensions<RANK, Dimensions...>
    void at(Dimensions...) const&& = delete;

    [[nodiscard]] std::expected<void, StarException> set(IndexArray const& index, Element element)
    requires multi_array_assignable<reference, Element&&>
    {
        if (!contains_(index))
            return std::unexpected(
                MultiArrayException(Star::format("Out of bounds on MultiArray::set({})", index)));
        data_[linear_index_(index)] = std::move(element);
        return {};
    }

    Element get(IndexArray const& index, Element def = Element()) const
    requires std::is_constructible_v<Element, const_reference>
    {
        if (!contains_(index)) {
            if constexpr (std::is_move_constructible_v<Element>)
                return Element(std::move(def));
            else
                return Element(std::as_const(def));
        }
        return Element(data_[linear_index_(index)]);
    }

    [[nodiscard]] std::expected<void, StarException> set_resize(IndexArray const& index,
                                                                Element element)
    requires(std::is_default_constructible_v<Element> && std::is_move_constructible_v<Element> &&
             (std::is_constructible_v<Element, const_reference> ||
              multi_array_assignable<reference, const_reference>) &&
             multi_array_assignable<reference, Element &&>)
    {
        SizeArray shape;
        for (std::size_t dim = 0; dim < RANK; ++dim) {
            if (index[dim] >= max_size())
                return std::unexpected(
                    MultiArrayException("MultiArray::set_resize index exceeds max_size"));
            shape[dim] = std::max(shape_[dim], index[dim] + 1);
        }
        auto resized = resize(shape);
        if (!resized)
            return std::unexpected(std::move(resized.error()));
        data_[linear_index_(index)] = std::move(element);
        return {};
    }

    // Copy assignment, clipped to the coordinate intersection of both arrays.
    [[nodiscard]] std::expected<void, StarException> copy_from(MultiArray const& source)
    requires multi_array_assignable<reference, const_reference>
    {
        SizeArray widths;
        for (std::size_t dim = 0; dim < RANK; ++dim)
            widths[dim] = std::min(shape_[dim], source.shape_[dim]);
        return copy_region(source, IndexArray::filled(0), widths, IndexArray::filled(0));
    }

    // sourceMax is exclusive. Empty regions still require valid bounds. Identical
    // self-regions are no-ops; other overlapping self-regions are rejected.
    [[nodiscard]] std::expected<void, StarException>
    copy_region(MultiArray const& source, IndexArray const& sourceMin, IndexArray const& sourceMax,
                IndexArray const& targetMin)
    requires multi_array_assignable<reference, const_reference>
    {
        SizeArray widths;
        bool isEmpty = false;
        bool identical = true;
        bool overlaps = true;
        for (std::size_t dim = 0; dim < RANK; ++dim) {
            if (sourceMin[dim] > sourceMax[dim] || sourceMax[dim] > source.shape_[dim] ||
                targetMin[dim] > shape_[dim])
                return std::unexpected(
                    MultiArrayException("MultiArray::copy_region bounds are invalid"));
            widths[dim] = sourceMax[dim] - sourceMin[dim];
            if (widths[dim] > shape_[dim] - targetMin[dim])
                return std::unexpected(
                    MultiArrayException("MultiArray::copy_region exceeds target extents"));
            isEmpty = isEmpty || widths[dim] == 0;
            identical = identical && sourceMin[dim] == targetMin[dim];
            overlaps = overlaps && sourceMin[dim] < targetMin[dim] + widths[dim] &&
                       targetMin[dim] < sourceMax[dim];
        }
        if (isEmpty)
            return {};
        if (this == std::addressof(source)) {
            if (identical)
                return {};
            if (overlaps)
                return std::unexpected(
                    MultiArrayException("MultiArray::copy_region overlapping self-copy"));
        }
        auto sourceStrides = strides_(source.shape_);
        auto targetStrides = strides_(shape_);
        copy_region_impl_(source, widths, sourceStrides, targetStrides,
                          source.linear_index_(sourceMin), linear_index_(targetMin), 0);
        return {};
    }

    // Unchecked region traversal: min and widths must describe an in-bounds region.
    // Callbacks are borrowed and invoked as lvalues, never copied or moved.
    template <typename Self, typename Op>
    requires(
        std::same_as<std::remove_cvref_t<Self>, MultiArray> &&
        multi_array_callback<Op, IndexArray, decltype(std::declval<Self&>().data_[std::size_t{}])>)
    void for_each(this Self&& self, IndexArray const& min, SizeArray const& widths, Op&& op) {
        for (std::size_t dim = 0; dim < RANK; ++dim) {
            if constexpr (Star::DEBUG_ENABLED)
                Star::star_assert_failed(min[dim] <= self.shape_[dim] &&
                                         widths[dim] <= self.shape_[dim] - min[dim]);
            if (widths[dim] == 0)
                return;
        }
        auto arrayStrides = strides_(self.shape_);
        IndexArray index = min;
        for_each_impl_<0>(self, min, widths, arrayStrides, op, index, self.linear_index_(min));
    }

    template <typename Self, typename Op>
    requires(
        std::same_as<std::remove_cvref_t<Self>, MultiArray> &&
        multi_array_callback<Op, IndexArray, decltype(std::declval<Self&>().data_[std::size_t{}])>)
    void for_each(this Self&& self, Op&& op) {
        self.for_each(IndexArray::filled(0), self.shape_, std::forward<Op>(op));
    }

    void print(TextBuffer& output) const
    requires std::same_as<OptionalDiagnosticResult<Element>, void>
    {
        sub_print_(output, IndexArray(), 0);
    }

    // Bounded non-owning borrows of real-reference storage (not bool proxies).
    // Keep the owner alive; reacquire after resize, clear, move or replacement.
    std::span<Element> elements() &
    requires std::same_as<reference, Element&>
    {
        return data_;
    }
    std::span<Element const> elements() const&
    requires std::same_as<const_reference, Element const&>
    {
        return data_;
    }
    std::span<Element> elements() && = delete;
    std::span<Element const> elements() const&& = delete;

    View view() &
    requires std::same_as<reference, Element&>
    {
        return View(elements().data(), Extents(std::span<std::size_t const, RANK>(shape_)));
    }
    ConstView view() const&
    requires std::same_as<const_reference, Element const&>
    {
        return ConstView(elements().data(), Extents(std::span<std::size_t const, RANK>(shape_)));
    }
    View view() && = delete;
    ConstView view() const&& = delete;
private:
    static void require_success_(std::expected<void, StarException> result) {
        if (!result)
            Star::fatal_error(result.error().what(), false);
    }

    template <std::integral Dimension>
    static bool dimension_representable_(Dimension value) {
        if constexpr (std::is_signed_v<Dimension>)
            if (value < 0)
                return false;
        if constexpr (std::numeric_limits<Dimension>::digits >
                      std::numeric_limits<std::size_t>::digits)
            if (value > static_cast<Dimension>(std::numeric_limits<std::size_t>::max()))
                return false;
        return true;
    }

    template <typename... Dimensions>
    requires multi_array_dimensions<RANK, Dimensions...>
    static std::expected<SizeArray, StarException> checked_dimensions_(Dimensions... dimensions) {
        if (!(dimension_representable_(dimensions) && ...))
            return std::unexpected(MultiArrayException(
                "MultiArray dimensions must be representable nonnegative integers"));
        return SizeArray{static_cast<std::size_t>(dimensions)...};
    }

    template <typename... Dimensions>
    requires multi_array_dimensions<RANK, Dimensions...>
    static IndexArray unchecked_dimensions_(Dimensions... dimensions) {
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed((dimension_representable_(dimensions) && ...));
        return IndexArray{static_cast<std::size_t>(dimensions)...};
    }

    std::expected<std::size_t, StarException> checked_size_(SizeArray const& shape) const {
        bool isEmpty = false;
        auto maximum = max_size();
        for (auto extent : shape) {
            if (extent > maximum)
                return std::unexpected(MultiArrayException("MultiArray extent exceeds max_size"));
            isEmpty = isEmpty || extent == 0;
        }
        if (isEmpty)
            return 0;
        std::size_t count = 1;
        for (auto extent : shape) {
            if (count > maximum / extent)
                return std::unexpected(
                    MultiArrayException("MultiArray extent product exceeds max_size"));
            count *= extent;
        }
        return count;
    }

    bool contains_(IndexArray const& index) const {
        for (std::size_t dim = 0; dim < RANK; ++dim)
            if (index[dim] >= shape_[dim])
                return false;
        return true;
    }

    std::size_t linear_index_(IndexArray const& index) const {
        std::size_t offset = 0;
        for (std::size_t dim = 0; dim < RANK; ++dim) {
            if constexpr (Star::DEBUG_ENABLED)
                Star::star_assert_failed(index[dim] < shape_[dim]);
            offset = offset * shape_[dim] + index[dim];
        }
        return offset;
    }

    // Only needed for nonempty shapes, whose checked cardinality bounds all strides.
    static SizeArray strides_(SizeArray const& shape) {
        SizeArray result;
        result[RANK - 1] = 1;
        for (std::size_t dim = RANK - 1; dim != 0; --dim)
            result[dim - 1] = result[dim] * shape[dim];
        return result;
    }

    template <typename Append>
    requires std::invocable<Append&, Storage&, std::size_t>
    std::expected<void, StarException> resize_impl_(SizeArray const& shape, std::size_t count,
                                                    Append&& append) {
        if (shape == shape_)
            return {};
        if (count == 0) {
            data_.clear();
            shape_ = shape;
            return {};
        }
        bool linear = data_.empty();
        if (!linear) {
            linear = true;
            for (std::size_t dim = 1; dim < RANK; ++dim)
                linear = linear && shape[dim] == shape_[dim];
        }
        if (linear) {
            if (count < data_.size()) {
                if constexpr (std::is_default_constructible_v<Element>) {
                    data_.resize(count);
                } else {
                    while (data_.size() > count)
                        data_.pop_back();
                }
            } else {
                append(data_, count - data_.size());
            }
            shape_ = shape;
            return {};
        }

        Storage data;
        data.reserve(count);
        auto sourceStrides = strides_(shape_);
        resize_region_impl_<0>(data, shape, sourceStrides, append, 0, true);
        data_ = std::move(data);
        shape_ = shape;
        return {};
    }

    template <std::size_t dimension, typename Append>
    requires(dimension < RANK && std::invocable<Append&, Storage&, std::size_t>)
    void resize_region_impl_(Storage& data, SizeArray const& shape, SizeArray const& sourceStrides,
                             Append& append, std::size_t sourceOffset, bool sourceValid) const {
        if constexpr (dimension == RANK - 1) {
            auto copied = sourceValid ? std::min(shape[dimension], shape_[dimension]) : 0;
            if (copied != 0) {
                auto first = data_.cbegin() + sourceOffset;
                if constexpr (std::is_constructible_v<Element, const_reference> &&
                              std::is_copy_assignable_v<Element> &&
                              std::is_move_assignable_v<Element>) {
                    // Construct the preserved row in bulk without initializing it first.
                    data.insert(data.end(), first, first + copied);
                } else if constexpr (std::is_constructible_v<Element, const_reference>) {
                    for (std::size_t i = 0; i < copied; ++i, ++first)
                        data.emplace_back(*first);
                } else {
                    // Copy-assignment-only elements need live destination objects.
                    auto targetOffset = data.size();
                    append(data, copied);
                    std::copy_n(first, copied, data.begin() + targetOffset);
                }
            }
            append(data, shape[dimension] - copied);
        } else {
            for (std::size_t i = 0; i < shape[dimension]; ++i) {
                bool valid = sourceValid && i < shape_[dimension];
                resize_region_impl_<dimension + 1>(data, shape, sourceStrides, append,
                                                   valid
                                                       ? sourceOffset + i * sourceStrides[dimension]
                                                       : 0,
                                                   valid);
            }
        }
    }

    void copy_region_impl_(MultiArray const& source, SizeArray const& widths,
                           SizeArray const& sourceStrides, SizeArray const& targetStrides,
                           std::size_t sourceOffset, std::size_t targetOffset, std::size_t dim)
    requires multi_array_assignable<reference, const_reference>
    {
        if (dim == RANK - 1) {
            std::copy_n(source.data_.cbegin() + sourceOffset, widths[dim],
                        data_.begin() + targetOffset);
            return;
        }
        for (std::size_t i = 0; i < widths[dim]; ++i) {
            copy_region_impl_(source, widths, sourceStrides, targetStrides, sourceOffset,
                              targetOffset, dim + 1);
            if (i + 1 < widths[dim]) {
                sourceOffset += sourceStrides[dim];
                targetOffset += targetStrides[dim];
            }
        }
    }

    template <std::size_t dimension, typename Self, typename Op>
    requires(
        dimension < RANK &&
        (std::same_as<Self, MultiArray> || std::same_as<Self, MultiArray const>) &&
        multi_array_callback<Op, IndexArray, decltype(std::declval<Self&>().data_[std::size_t{}])>)
    static void for_each_impl_(Self& self, IndexArray const& min, SizeArray const& widths,
                               SizeArray const& arrayStrides, Op& op, IndexArray& index,
                               std::size_t offset) {
        if constexpr (dimension == RANK - 1) {
            auto element = self.data_.begin() + offset;
            for (std::size_t i = 0; i < widths[dimension]; ++i, ++element) {
                index[dimension] = min[dimension] + i;
                std::invoke(op, index, *element);
            }
        } else {
            for (std::size_t i = 0; i < widths[dimension]; ++i) {
                index[dimension] = min[dimension] + i;
                for_each_impl_<dimension + 1>(self, min, widths, arrayStrides, op, index,
                                              offset + i * arrayStrides[dimension]);
            }
        }
    }

    void sub_print_(TextBuffer& output, IndexArray index, std::size_t dim) const
    requires std::same_as<OptionalDiagnosticResult<Element>, void>
    {
        if (dim == RANK - 1) {
            for (std::size_t i = 0; i < shape_[dim]; ++i) {
                index[dim] = i;
                auto&& value = data_[linear_index_(index)];
                append_text(output, optional_diagnostic_value(value));
                output.push_back(' ');
            }
            output.push_back('\n');
        } else {
            for (std::size_t i = 0; i < shape_[dim]; ++i) {
                index[dim] = i;
                sub_print_(output, index, dim + 1);
            }
            output.push_back('\n');
        }
    }

    Storage data_;
    SizeArray shape_;
};

using MultiArray2I = MultiArray<int, 2>;
using MultiArray2S = MultiArray<std::size_t, 2>;
using MultiArray2U = MultiArray<unsigned, 2>;
using MultiArray2F = MultiArray<float, 2>;
using MultiArray2D = MultiArray<double, 2>;
using MultiArray3I = MultiArray<int, 3>;
using MultiArray3S = MultiArray<std::size_t, 3>;
using MultiArray3U = MultiArray<unsigned, 3>;
using MultiArray3F = MultiArray<float, 3>;
using MultiArray3D = MultiArray<double, 3>;
using MultiArray4I = MultiArray<int, 4>;
using MultiArray4S = MultiArray<std::size_t, 4>;
using MultiArray4U = MultiArray<unsigned, 4>;
using MultiArray4F = MultiArray<float, 4>;
using MultiArray4D = MultiArray<double, 4>;

template <typename Element, std::size_t rank>
requires(rank > 0 && std::same_as<OptionalDiagnosticResult<Element>, void>)
void write_text(TextBuffer& output, MultiArray<Element, rank> const& array) {
    array.print(output);
}

}  // namespace Star

export module star.multi_array;

export template <typename Element, std::size_t rank>
requires(rank > 0 && std::same_as<Star::OptionalDiagnosticResult<Element>, void>)
struct std::formatter<Star::MultiArray<Element, rank>> : Star::TextFormatter {};

export namespace Star {
using ::Star::MultiArrayExceptionTag;
using ::Star::MultiArrayException;
using ::Star::multi_array_dimensions;
using ::Star::multi_array_assignable;
using ::Star::multi_array_callback;
using ::Star::MultiArray;
using ::Star::MultiArray2I;
using ::Star::MultiArray2S;
using ::Star::MultiArray2U;
using ::Star::MultiArray2F;
using ::Star::MultiArray2D;
using ::Star::MultiArray3I;
using ::Star::MultiArray3S;
using ::Star::MultiArray3U;
using ::Star::MultiArray3F;
using ::Star::MultiArray3D;
using ::Star::MultiArray4I;
using ::Star::MultiArray4S;
using ::Star::MultiArray4U;
using ::Star::MultiArray4F;
using ::Star::MultiArray4D;
using ::Star::write_text;
}  // namespace Star
