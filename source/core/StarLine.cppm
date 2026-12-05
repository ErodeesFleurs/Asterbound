module;
import std;
import star.text_formatter;
import star.hash;

import star.math_common;
import star.vector;
import star.matrix3;

namespace Star {

template <typename T>
concept line_scalar =
    (std::integral<T> || std::floating_point<T>) && !std::same_as<std::remove_cv_t<T>, bool>;

template <line_scalar T, std::size_t dimensionCount>
requires(dimensionCount > 0)
class Line {
public:
    using VectorType = Vector<T, dimensionCount>;

    struct IntersectResult {
        // Whether or not the two objects intersect
        bool intersects;
        // Where the intersection is (minimum value if intersection occurs in more
        // than one point.)
        VectorType point;
        // T value where intersection occurs, 0 is min, 1 is max
        T t;
        // Whether or not the two lines, if they were infinite lines, are the exact
        // same line
        bool coincides;
        // Whether or not the intersection is a glancing one, meaning the other
        // line isn't actually skewered, it's just barely touching Coincidental
        // lines are always glancing intersections.
        bool glances;
    };

    constexpr Line() = default;

    template <line_scalar T2>
    requires std::constructible_from<VectorType, Vector<T2, dimensionCount> const&>
    explicit Line(Line<T2, dimensionCount> const& line) : min_(line.min()),
                                                          max_(line.max()) {}

    constexpr Line(VectorType const& a, VectorType const& b) : min_(a), max_(b) {}

    VectorType direction() const {
        return diff().normalized();
    }

    T length() const {
        return diff().magnitude();
    }

    T angle() const
    requires(dimensionCount == 2)
    {
        return diff().angle();
    }

    VectorType eval(T t) const {
        return min_ + diff() * t;
    }

    VectorType diff() const {
        return (max_ - min_);
    }

    VectorType center() const {
        return (min_ + max_) / 2;
    }

    void set_center(VectorType c) {
        translate(c - center());
    }

    VectorType& min() {
        return min_;
    }

    VectorType& max() {
        return max_;
    }

    VectorType const& min() const {
        return min_;
    }

    VectorType const& max() const {
        return max_;
    }

    bool make_positive() {
        if (max_ < min_) {
            reverse();
            return true;
        }
        return false;
    }

    void reverse() {
        std::swap(min_, max_);
    }

    Line reversed() const {
        return Line(max_, min_);
    }

    void translate(VectorType const& trans) {
        min_ += trans;
        max_ += trans;
    }

    Line translated(VectorType const& trans) const {
        return Line(min_ + trans, max_ + trans);
    }

    void scale(VectorType const& s, VectorType const& c = VectorType()) {
        min_ = vmult(min_ - c, s) + c;
        max_ = vmult(max_ - c, s) + c;
    }

    void scale(T s, VectorType const& c = VectorType()) {
        scale(VectorType::filled(s), c);
    }

    bool operator==(Line const& rhs) const {
        return std::tie(min_, max_) == std::tie(rhs.min_, rhs.max_);
    }

    bool operator<(Line const& rhs) const {
        return std::tie(min_, max_) < std::tie(rhs.min_, rhs.max_);
    }

    IntersectResult intersection(Line const& other, bool infinite = false) const
    requires(dimensionCount == 2)
    {
        return intersection_impl_<true>(other, infinite);
    }

    bool intersects(Line const& other, bool infinite = false) const
    requires(dimensionCount == 2)
    {
        return intersection_impl_<false>(other, infinite);
    }

    // Returns t value for closest point on the line.  t value is *not* clamped
    // from 0.0 to 1.0
    T line_projection(VectorType const& l2) const
    requires(dimensionCount == 2)
    {
        VectorType d = diff();
        return ((l2[0] - min()[0]) * d[0] + (l2[1] - min()[1]) * d[1]) / d.magnitude_squared();
    }

    T distance_to(VectorType const& l, bool infinite = false) const
    requires(dimensionCount == 2)
    {
        auto t = line_projection(l);
        if (!infinite)
            t = std::clamp<T>(t, 0, 1);
        return vmag(l - eval(t));
    }

    void rotate(T angle, VectorType const& rotationCenter = VectorType())
    requires(dimensionCount == 2)
    {
        auto rotMatrix = Mat3F::rotation(angle, rotationCenter);
        min() = rotMatrix.transform_point(min());
        max() = rotMatrix.transform_point(max());
    }

    template <line_scalar T2>
    void transform(Matrix3<T2> const& transform)
    requires(dimensionCount == 2)
    {
        min() = transform.transform_point(min());
        max() = transform.transform_point(max());
    }

    template <line_scalar T2>
    Line transformed(Matrix3<T2> const& transform) const
    requires(dimensionCount == 2)
    {
        return Line(transform.transform_point(min()), transform.transform_point(max()));
    }

    void flip_horizontal(T horizontalPos)
    requires(dimensionCount == 2)
    {
        min_[0] = horizontalPos + (horizontalPos - min_[0]);
        max_[0] = horizontalPos + (horizontalPos - max_[0]);
    }

    void flip_vertical(T verticalPos)
    requires(dimensionCount == 2)
    {
        min_[1] = verticalPos + (verticalPos - min_[1]);
        max_[1] = verticalPos + (verticalPos - max_[1]);
    }
private:
    template <bool full>
    std::conditional_t<full, IntersectResult, bool> intersection_impl_(Line const& other,
                                                                       bool infinite) const
    requires(dimensionCount == 2)
    {
        // Endpoint order is observable for coincident lines; do not normalize it here.
        auto const& a = min_;
        auto const& b = max_;
        auto const& c = other.min_;
        auto const& d = other.max_;
        auto ab = diff();
        auto cd = other.diff();
        T denom = ab ^ cd;
        [[maybe_unused]] std::conditional_t<full, IntersectResult, bool> result;
        if (near_zero(denom)) {
            T xNumer = (a ^ b) * cd[0] - (c ^ d) * ab[0];
            T yNumer = (a ^ b) * cd[1] - (c ^ d) * ab[1];
            if (near_zero(xNumer) && near_zero(yNumer)) {
                bool hit = infinite || (a >= c && a <= d) || (c >= a && c <= b);
                if constexpr (!full) {
                    return hit;
                } else {
                    result.intersects = hit;
                    if (hit)
                        result.point = infinite ? VectorType::filled(-std::numeric_limits<T>::max())
                                                : (a < c ? c : a);
                    if (a < c) {
                        if (c[0] != a[0])
                            result.t = (c[0] - a[0]) / ab[0];
                        else
                            result.t = (c[1] - a[1]) / ab[1];
                    } else if (a > d) {
                        if (d[0] != a[0])
                            result.t = (d[0] - a[0]) / ab[0];
                        else
                            result.t = (d[1] - a[1]) / ab[1];
                    } else {
                        result.t = 0;
                    }
                    result.coincides = true;
                    result.glances = hit;
                }
            } else {
                if constexpr (!full) {
                    return false;
                } else {
                    result.intersects = false;
                    result.t = std::numeric_limits<T>::max();
                    result.point = VectorType();
                    result.coincides = false;
                    result.glances = false;
                }
            }
        } else {
            T ta = ((c - a) ^ cd) / denom;
            T tb = ((c - a) ^ ab) / denom;
            bool hit = infinite || (ta >= 0 && ta <= 1.0 && tb >= 0 && tb <= 1.0);
            if constexpr (!full) {
                return hit;
            } else {
                result.intersects = hit;
                result.t = ta;
                result.point = VectorType(ta * (b[0] - a[0]) + a[0], ta * (b[1] - a[1]) + a[1]);
                result.coincides = false;
                result.glances = !infinite && hit &&
                                 (near_zero(ta) || near_equal(ta, T{1}) || near_zero(tb) ||
                                  near_equal(tb, T{1}));
            }
        }
        if constexpr (full)
            return result;
    }

    VectorType min_;
    VectorType max_;
};

using Line2F = Line<float, 2>;
using Line2D = Line<double, 2>;
using Line2I = Line<int, 2>;

template <line_scalar T, std::size_t dimensionCount>
requires nonfallible_text_writable<Vector<T, dimensionCount>>
void write_text(TextBuffer& output, Line<T, dimensionCount> const& line) {
    output.push_back('[');
    append_text(output, line.min());
    output.append(", ");
    append_text(output, line.max());
    output.push_back(']');
}

template <line_scalar T, std::size_t dimensionCount>
struct ValueHash<Line<T, dimensionCount>> {
    std::size_t operator()(Line<T, dimensionCount> const& line) const {
        std::size_t hashval = 0;
        hash_combine(hashval, vectorHasher(line.min()));
        hash_combine(hashval, vectorHasher(line.max()));
        return hashval;
    }
    Star::ValueHash<typename Line<T, dimensionCount>::VectorType> vectorHasher;
};

}  // namespace Star

export module star.line;

export namespace Star {
template <line_scalar T, std::size_t dimensionCount>
struct ValueHash<Line<T, dimensionCount>>;
}

export template <Star::line_scalar T, std::size_t dimensionCount>
requires Star::nonfallible_text_writable<Star::Vector<T, dimensionCount>>
struct std::formatter<Star::Line<T, dimensionCount>> : Star::TextFormatter {};

export namespace Star {
using ::Star::ValueHash;
using ::Star::Line;
using ::Star::Line2D;
using ::Star::Line2F;
using ::Star::Line2I;
using ::Star::line_scalar;
using ::Star::write_text;
}  // namespace Star
