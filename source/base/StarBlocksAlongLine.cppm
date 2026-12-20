module;
import std;
import star.format;
import star.math_common;
import star.vector;

namespace Star {

template <typename Visitor>
concept block_visitor = requires(Visitor& visitor) {
    { std::invoke(visitor, int{}, int{}) } -> std::same_as<std::expected<bool, StarException>>;
};

namespace block_line_detail {
template <block_visitor Visitor>
bool visitor_present(Visitor const& visitor) {
    if constexpr (std::is_pointer_v<Visitor>)
        return visitor != nullptr;
    else
        return true;
}

template <typename Signature>
requires block_visitor<std::function<Signature>>
bool visitor_present(std::function<Signature> const& visitor) {
    return static_cast<bool>(visitor);
}

inline bool in_cell_range(double coordinate) {
    return coordinate >= std::numeric_limits<int>::min() &&
           coordinate < double(std::numeric_limits<int>::max()) + 1.0;
}

inline int float_unit_exponent(float value) {
    auto const bits = std::bit_cast<std::uint32_t>(value) & 0x7fff'ffff;
    if (bits == 0)
        return 0;
    return std::max(1, static_cast<int>(bits >> 23)) - 150;
}

inline bool exact_double_cursor(float originX, float originY, float dx, float dy) {
    int const unitX = float_unit_exponent(dx);
    int const unitY = float_unit_exponent(dy);
    // Each first distance lies in [0, 1]. Its lattice unit is the finer of
    // the origin's unit and one cell. After either step the determinant's
    // magnitude never grows beyond max(dx, dy), and its lattice stays fixed.
    int const unit = std::min(std::min(0, float_unit_exponent(originX)) + unitY,
                              std::min(0, float_unit_exponent(originY)) + unitX);
    return std::numeric_limits<float>::digits + std::max(unitX, unitY) - unit <=
           std::numeric_limits<double>::digits;
}

using WideUnsigned = unsigned __int128;
using WideSigned = __int128;

struct Dyadic {
    std::uint64_t magnitude;
    int exponent;
    bool negative;
};

// Decode the exact input, including subnormals; do not perform floating-point
// arithmetic in the crossing predicate.
inline Dyadic dyadic(double value) {
    auto const bits = std::bit_cast<std::uint64_t>(value);
    int const encodedExponent = (bits >> 52) & 0x7ff;
    auto magnitude = bits & ((std::uint64_t{1} << 52) - 1);
    if (encodedExponent != 0)
        magnitude |= std::uint64_t{1} << 52;
    if (magnitude == 0)
        return {};
    int const zeros = std::countr_zero(magnitude);
    return {magnitude >> zeros, std::max(1, encodedExponent) - 1075 + zeros, (bits >> 63) != 0};
}

struct DyadicProduct {
    WideUnsigned magnitude;
    int exponent;
    bool negative;

    std::uint64_t word(int lowBit) const {
        int const shift = lowBit - exponent;
        if (shift >= 128 || shift <= -64)
            return 0;
        if (shift >= 0)
            return static_cast<std::uint64_t>(magnitude >> shift);
        return static_cast<std::uint64_t>(magnitude) << -shift;
    }
};

inline DyadicProduct product(Dyadic value, Dyadic positive, bool subtract) {
    return {WideUnsigned(value.magnitude) * positive.magnitude, value.exponent + positive.exponent,
            value.negative != subtract};
}

inline std::int64_t boundary(int cell, int step) {
    return step > 0 ? std::int64_t{cell} + 1 : -std::int64_t{cell};
}

inline Dyadic integer_dyadic(std::int64_t value) {
    return {static_cast<std::uint64_t>(value < 0 ? -value : value), 0, value < 0};
}

struct SplitDeterminant {
    WideSigned whole;
    bool fractional;
};

// Split the signed sum at the requested binary place: whole is rounded down,
// even for negative sums. Carry signed base-2^64 words across the fractional
// part, retaining whether any of its exact bits are nonzero.
inline SplitDeterminant split_determinant(std::array<DyadicProduct, 4> const& terms, int splitBit) {
    int lowBit = splitBit;
    WideSigned whole = 0;
    for (auto const& term : terms) {
        if (term.magnitude == 0)
            continue;
        lowBit = std::min(lowBit, term.exponent);
        int const shift = splitBit - term.exponent;
        WideSigned const integer = shift < 0     ? WideSigned(term.magnitude << -shift)
                                   : shift < 128 ? WideSigned(term.magnitude >> shift)
                                                 : 0;
        whole += term.negative ? -integer : integer;
    }

    WideSigned carry = 0;
    std::uint64_t fraction = 0;
    lowBit = splitBit - ((splitBit - lowBit + 63) / 64) * 64;
    for (; lowBit < splitBit; lowBit += 64) {
        WideSigned sum = carry;
        for (auto const& term : terms) {
            WideSigned const word = term.word(lowBit);
            sum += term.negative ? -word : word;
        }
        fraction |= static_cast<std::uint64_t>(sum);
        carry = sum >> 64;
    }
    return {whole + carry, fraction != 0};
}

struct GridCrossings {
    Dyadic originX;
    Dyadic originY;
    int stepX;
    int stepY;

    std::array<DyadicProduct, 4> terms(int x, int y, Dyadic dx, Dyadic dy) const {
        return {product(integer_dyadic(boundary(x, stepX)), dy, false), product(originX, dy, true),
                product(integer_dyadic(boundary(y, stepY)), dx, true), product(originY, dx, false)};
    }

    // If the delta exponents are too far apart for a native integer cursor,
    // compare the same determinant without truncating the exponent range.
    [[gnu::pure, gnu::noinline]]
    std::strong_ordering compare(int x, int y, Dyadic dx, Dyadic dy) const noexcept {
        auto const products = terms(x, y, dx, dy);
        int splitBit = products[0].exponent;
        for (auto const& term : products)
            splitBit = std::max(splitBit, term.exponent);
        auto const [whole, fractional] = split_determinant(products, splitBit + 128);
        if (whole != 0)
            return whole <=> 0;
        return fractional ? std::strong_ordering::greater : std::strong_ordering::equal;
    }
};

struct CrossingCursor {
    std::int64_t error;
    std::int64_t dx;
    std::int64_t dy;
};

[[gnu::pure]] inline std::optional<CrossingCursor>
make_cursor(GridCrossings const& crossings, int x, int y, Dyadic dx, Dyadic dy) noexcept {
    int const commonExponent = std::min(dx.exponent, dy.exponent);
    int const shiftX = dx.exponent - commonExponent;
    int const shiftY = dy.exponent - commonExponent;
    int const deltaBits =
        std::max(std::bit_width(dx.magnitude) + shiftX, std::bit_width(dy.magnitude) + shiftY);
    // Reserve a sign bit and one bit to represent any nonzero fraction.
    if (deltaBits > 62)
        return std::nullopt;

    dx = {dx.magnitude << shiftX, 0, false};
    dy = {dy.magnitude << shiftY, 0, false};
    auto const [whole, fractional] = split_determinant(crossings.terms(x, y, dx, dy), 0);
    // The integer part changes by exact integers at each step, so a single
    // bit suffices to distinguish a true tie from any positive remainder.
    return CrossingCursor{static_cast<std::int64_t>(whole * 2 + fractional),
                          static_cast<std::int64_t>(dx.magnitude * 2),
                          static_cast<std::int64_t>(dy.magnitude * 2)};
}

struct GridSpan {
    int x;
    int y;
    int endX;
    int endY;
};

template <block_visitor Visitor>
std::expected<bool, StarException> walk_tail(GridSpan span, Visitor& visitor) {
    auto walk_one = [&](int& cell, int last) -> std::expected<bool, StarException> {
        int const step = cell < last ? 1 : -1;
        while (cell != last) {
            cell += step;
            auto visited = std::invoke(visitor, int(span.x), int(span.y));
            if (!visited || !*visited)
                return visited;
        }
        return true;
    };
    return span.x != span.endX ? walk_one(span.x, span.endX) : walk_one(span.y, span.endY);
}

template <typename Difference, block_visitor Visitor>
[[gnu::always_inline]] inline std::expected<bool, StarException>
walk_cursor(GridSpan span, Difference error, Difference dx, Difference dy, Visitor& visitor) {
#pragma clang fp reassociate(off) contract(off)
    auto& [x, y, endX, endY] = span;
    int const stepX = x < endX ? 1 : -1;
    int const stepY = y < endY ? 1 : -1;
    // Equal increments keep an exact tie at every corner until an axis ends.
    if (error == 0 && dx == dy) {
        auto const countX = std::abs(std::int64_t{endX} - x);
        auto const countY = std::abs(std::int64_t{endY} - y);
        for (auto remaining = std::min(countX, countY); remaining > 0; --remaining) {
            x += stepX;
            y += stepY;
            auto visited = std::invoke(visitor, int(x), int(y));
            if (!visited || !*visited)
                return visited;
        }
        return walk_tail(span, visitor);
    }

    for (;;) {
        // At an endpoint corner, only axes whose floored cells differ may advance.
        if (x == endX) {
            if (y == endY)
                return true;
            y += stepY;
        } else if (y == endY) {
            x += stepX;
        } else if (error > 0) {
            y += stepY;
            error -= dx;
        } else if (error < 0) {
            x += stepX;
            error += dy;
        } else {
            x += stepX;
            y += stepY;
            error = dy - dx;
        }

        auto visited = std::invoke(visitor, int(x), int(y));
        if (!visited || !*visited)
            return visited;
    }
}

template <block_visitor Visitor>
[[gnu::cold, gnu::noinline]] std::expected<bool, StarException>
walk_exact(GridSpan span, double originX, double originY, double deltaX, double deltaY,
           Visitor& visitor) {
    auto& [x, y, endX, endY] = span;
    int const stepX = x < endX ? 1 : -1;
    int const stepY = y < endY ? 1 : -1;
    GridCrossings const crossings{dyadic(stepX > 0 ? originX : -originX),
                                  dyadic(stepY > 0 ? originY : -originY), stepX, stepY};
    auto const dx = dyadic(std::abs(deltaX));
    auto const dy = dyadic(std::abs(deltaY));
    if (auto cursor = make_cursor(crossings, x, y, dx, dy))
        return walk_cursor(span, cursor->error, cursor->dx, cursor->dy, visitor);

    do {
        auto const order = crossings.compare(x, y, dx, dy);
        if (order <= 0)
            x += stepX;
        if (order >= 0)
            y += stepY;

        auto visited = std::invoke(visitor, int(x), int(y));
        if (!visited || !*visited)
            return visited;
    } while (x != endX && y != endY);
    return walk_tail(span, visitor);
}
}  // namespace block_line_detail

// Visit both floored endpoints; at an interior corner step diagonally. False
// stops at the current cell, and a visitor error is returned unchanged.
template <finite_classifiable Scalar, block_visitor Visitor>
[[nodiscard]] std::expected<bool, StarException>
for_each_block_along_line(Vector<Scalar, 2> const& origin, Vector<Scalar, 2> const& delta,
                          Visitor&& visitor) {
    if (!block_line_detail::visitor_present(visitor))
        return std::unexpected(StarException("Empty block traversal callback"));

    // Check the inputs before any fast-math arithmetic: using a NaN or
    // infinity in origin + delta can invalidate even a later bitwise check.
    auto finite = classify_finite(origin[0], origin[1], delta[0], delta[1]);
    if (std::ranges::find(finite, false) != finite.end() ||
        !block_line_detail::in_cell_range(origin[0]) ||
        !block_line_detail::in_cell_range(origin[1]))
        return std::unexpected(
            OutOfRangeException("Block traversal exceeds the finite cell range"));

    // With an int-range origin, adding any finite float/double delta cannot
    // overflow its format. Round in the caller's precision before flooring.
    Vector<Scalar, 2> const end = origin + delta;
    if (!block_line_detail::in_cell_range(end[0]) || !block_line_detail::in_cell_range(end[1]))
        return std::unexpected(
            OutOfRangeException("Block traversal exceeds the finite cell range"));

    Scalar const originX = origin[0];
    Scalar const originY = origin[1];
    Vector<Scalar, 2> const rayDelta = delta;
    int const x = static_cast<int>(std::floor(double(originX)));
    int const y = static_cast<int>(std::floor(double(originY)));

    auto first = std::invoke(visitor, int(x), int(y));
    if (!first || !*first)
        return first;

    int const endX = static_cast<int>(std::floor(double(end[0])));
    int const endY = static_cast<int>(std::floor(double(end[1])));
    block_line_detail::GridSpan const span{x, y, endX, endY};
    if (x == endX || y == endY)
        return block_line_detail::walk_tail(span, visitor);

    if constexpr (std::same_as<Scalar, float>) {
        if (block_line_detail::exact_double_cursor(originX, originY, rayDelta[0], rayDelta[1])) {
#pragma clang fp reassociate(off) contract(off)
            double const dx = std::abs(double(rayDelta[0]));
            double const dy = std::abs(double(rayDelta[1]));
            double const firstX = x < endX ? (double(x) + 1) - originX : double(originX) - x;
            double const firstY = y < endY ? (double(y) + 1) - originY : double(originY) - y;
            return block_line_detail::walk_cursor(span, firstX * dy - firstY * dx, dx, dy, visitor);
        }
    }
    return block_line_detail::walk_exact(span, double(originX), double(originY),
                                         double(rayDelta[0]), double(rayDelta[1]), visitor);
}

}  // namespace Star

export module star.blocks_along_line;

export namespace Star {
using ::Star::block_visitor;
using ::Star::for_each_block_along_line;
}  // namespace Star
