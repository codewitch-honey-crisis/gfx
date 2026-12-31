#ifndef GFX_POSITIONING_HPP
#define GFX_POSITIONING_HPP
/// @file gfx_positioning.hpp
/// Points, sizes, rectangles and paths.
///
/// Scalar types (pointx, sizex, rectx) copy by default: a plain verb returns a
/// modified copy and is [[nodiscard]], so a 2.x-style call that expected
/// mutation produces a warning. The `_in_place` verb mutates and returns `*this`.
///
/// Paths are views over caller storage and never copy their points, so every
/// path operation is in place and exists only in its `_in_place` form.
#include "gfx_core.hpp"
#include "gfx_math.hpp"

namespace gfx {
namespace helpers {
// the smallest and largest values of a coordinate type. (htcw_bits'
// num_metrics<int16_t>::max comes out -1: (mask << 1) >> 1 promotes to int,
// so the shift back keeps the top bit.)
// (split by signedness so neither form is compiled for the other: MSVC warns
// about a negated unsigned in the branch a conditional never takes.)
template <typename T, bool Signed = (T(-1) < T(0))>
struct pos_limits {
    using unsigned_type = bits::unsignedx<T>;
    static constexpr bool is_signed = true;
    static constexpr T max = T(unsigned_type(unsigned_type(~unsigned_type(0)) >> 1));
    static constexpr T min = T(-max - 1);
};
template <typename T>
struct pos_limits<T, false> {
    using unsigned_type = bits::unsignedx<T>;
    static constexpr bool is_signed = false;
    static constexpr T max = T(unsigned_type(~unsigned_type(0)));
    static constexpr T min = T(0);
};
#ifndef GFX_NO_FLOATING_POINT
template <>
struct pos_limits<float, true> {
    static constexpr bool is_signed = true;
    static constexpr float max = 3.402823466e+38f;
    static constexpr float min = -3.402823466e+38f;
};
#endif
}  // namespace helpers

namespace helpers {
template <typename T, int Frac>
struct pos_limits<math::fixed<T, Frac>, true> {
    static constexpr bool is_signed = true;
    static constexpr math::fixed<T, Frac> max = math::fixed<T, Frac>::from_raw(pos_limits<T>::max);
    static constexpr math::fixed<T, Frac> min = math::fixed<T, Frac>::from_raw(pos_limits<T>::min);
};
template <typename T, typename = void>
struct is_integer_like { static constexpr bool value = false; };
template <typename T>
inline constexpr bool is_integer_like_v = is_integer_like<T>::value;
template <typename T>
struct is_integer_like<T, enable_if_t<(T(1) / T(2) == T(0))>> { static constexpr bool value = true; };
// What the positioning types need of a coordinate type, for the plain types
// and for math::fixed: the signed form, the value an integer (the raw value)
// for exact products, conversions between types (a fixed value rounds to an
// integer) and float.
template <typename T>
struct pos_traits {
    using signed_type = bits::signedx<T>;
    static constexpr T raw(T v) { return v; }
    static constexpr size_t whole(T v) { return size_t(v); }
    template <typename U>
    static constexpr U to(T v) { return U(v); }
#ifndef GFX_NO_FLOATING_POINT
    static constexpr float real(T v) { return float(v); }
#endif
};
template <typename T, int Frac>
struct pos_traits<math::fixed<T, Frac>> {
    static_assert(T(-1) < T(0), "Fixed-point coordinates must be signed");
    using signed_type = math::fixed<T, Frac>;
    static constexpr T raw(signed_type v) { return v.raw; }
    static constexpr size_t whole(signed_type v) { return size_t((v.round)()); }
    template <typename U>
    static constexpr U to(signed_type v) {
#ifndef GFX_NO_FLOATING_POINT
        if constexpr (is_floating_v<U>) {
            return U(v.to_float());
        } else
#endif
            if constexpr (is_integer_like_v<U>) {
            return U((v.round)());
        } else {
            return U(v);
        }
    }
#ifndef GFX_NO_FLOATING_POINT
    static constexpr float real(signed_type v) { return v.to_float(); }
#endif
};
template <typename U, typename T>
constexpr U pos_to(T v) { return pos_traits<T>::template to<U>(v); }
}  // namespace helpers

namespace helpers {
// wide enough for products of two coordinate differences
template <typename T>
using pos_wide_t = conditional_t<is_floating_v<T>, T, conditional_t<(sizeof(T) <= 2), int32_t, int64_t>>;
}  // namespace helpers

template <typename T>
struct rectx;

/// @brief A 2D point.
/// @tparam T the coordinate type (int16_t, uint16_t, int32_t, uint32_t or float)
template <typename T>
struct pointx final {
    /// @brief This type.
    using type = pointx;
    /// @brief The coordinate type.
    using value_type = T;
    /// @brief The signed counterpart of the coordinate type, used for offsets.
    using signed_type = typename helpers::pos_traits<value_type>::signed_type;
    /// @brief The x coordinate.
    T x;
    /// @brief The y coordinate.
    T y;
    /// @brief Constructs the point (0,0).
    constexpr pointx() : x(0), y(0) {}
    /// @brief Constructs a point at (x,y).
    /// @param x the x coordinate
    /// @param y the y coordinate
    constexpr pointx(T x, T y) : x(x), y(y) {}
    /// @brief Converts to a point with another coordinate type (for example
    /// `(spoint16)pt`, `(pointr)pt`). Values out of range wrap or truncate.
    /// @return the converted point
    template <typename U>
    constexpr explicit operator pointx<U>() const { return pointx<U>(helpers::pos_to<U>(x), helpers::pos_to<U>(y)); }
    /// @brief True if both coordinates are equal.
    /// @param rhs the other operand
    /// @return true if both coordinates are equal
    constexpr bool operator==(const type& rhs) const { return x == rhs.x && y == rhs.y; }
    /// @brief True if either coordinate differs.
    /// @param rhs the other operand
    /// @return true if either coordinate differs
    constexpr bool operator!=(const type& rhs) const { return !(*this == rhs); }

    /// @brief Returns a copy moved by (dx,dy).
    /// @param dx the horizontal offset
    /// @param dy the vertical offset
    /// @return a copy moved by (dx,dy)
    [[nodiscard]] constexpr pointx offset(signed_type dx, signed_type dy) const { return type(T(x + dx), T(y + dy)); }
    /// @brief Returns a copy moved by adjust.
    /// @param adjust the adjustment
    /// @return a copy moved by adjust
    [[nodiscard]] constexpr pointx offset(pointx<signed_type> adjust) const { return offset(adjust.x, adjust.y); }
    /// @brief Moves this point by (dx,dy).
    /// @param dx the horizontal offset
    /// @param dy the vertical offset
    /// @return *this
    constexpr type& offset_in_place(signed_type dx, signed_type dy) {
        x = T(x + dx);
        y = T(y + dy);
        return *this;
    }
    /// @brief Moves this point by adjust.
    /// @param adjust the adjustment
    /// @return *this
    constexpr type& offset_in_place(pointx<signed_type> adjust) { return offset_in_place(adjust.x, adjust.y); }

    /// @brief The point with both coordinates at the type's minimum.
    static const pointx min_;
    /// @brief The point (0,0).
    static const pointx zero;
    /// @brief The point with both coordinates at the type's maximum.
    static const pointx max_;
};
// pointx's constants. Declared const in the class (it can't hold a constexpr
// member of its own type) and defined constexpr here. clang won't fold this
// generic definition in constant expressions, so gfx's coordinate types get
// explicit specializations at the end of this file, which every compiler
// folds; other T are constexpr on gcc and work at runtime everywhere.
template <typename T>
constexpr pointx<T> pointx<T>::min_{helpers::pos_limits<T>::min, helpers::pos_limits<T>::min};
template <typename T>
constexpr pointx<T> pointx<T>::zero{T(0), T(0)};
template <typename T>
constexpr pointx<T> pointx<T>::max_{helpers::pos_limits<T>::max, helpers::pos_limits<T>::max};

/// @brief A width and height.
/// @tparam T the value type (int16_t, uint16_t, int32_t, uint32_t or float)
template <typename T>
struct sizex final {
    /// @brief This type.
    using type = sizex;
    /// @brief The value type.
    using value_type = T;
    /// @brief The signed counterpart of the value type, used for adjustments.
    using signed_type = typename helpers::pos_traits<value_type>::signed_type;
    /// @brief The width.
    T width;
    /// @brief The height.
    T height;
    /// @brief Constructs a 0x0 size.
    constexpr sizex() : width(0), height(0) {}
    /// @brief Constructs a size of width x height.
    /// @param width the width
    /// @param height the height
    constexpr sizex(T width, T height) : width(width), height(height) {}

    /// @brief Returns a copy with dw added to the width and dh to the height.
    /// @param dw the width change
    /// @param dh the height change
    /// @return a copy with dw added to the width and dh to the height
    [[nodiscard]] constexpr sizex inflate(signed_type dw, signed_type dh) const { return sizex(T(width + dw), T(height + dh)); }
    /// @brief Adds dw to the width and dh to the height.
    /// @param dw the width change
    /// @param dh the height change
    /// @return *this
    constexpr type& inflate_in_place(signed_type dw, signed_type dh) {
        width = T(width + dw);
        height = T(height + dh);
        return *this;
    }
    /// @brief Returns a copy with width and height swapped.
    /// @return a copy with width and height swapped
    [[nodiscard]] constexpr sizex flip() const { return {height, width}; }
    /// @brief Swaps width and height.
    /// @return *this
    constexpr type& flip_in_place() {
        const T t = width;
        width = height;
        height = t;
        return *this;
    }
    /// @brief Returns the rectangle at (0,0) with this size.
    /// @return the rectangle at (0,0) with this size
    [[nodiscard]] constexpr rectx<T> bounds() const;

    /// @brief Converts to a size with another value type. Values out of range wrap or truncate.
    /// @return the converted size
    template <typename U>
    constexpr explicit operator sizex<U>() const { return sizex<U>(helpers::pos_to<U>(width), helpers::pos_to<U>(height)); }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief The width divided by the height.
    /// @return the width divided by the height
    constexpr float aspect_ratio() const { return helpers::pos_traits<T>::real(width) / helpers::pos_traits<T>::real(height); }
#endif
    /// @brief True if width and height are equal.
    /// @param rhs the other operand
    /// @return true if width and height are equal
    constexpr bool operator==(const sizex& rhs) const { return width == rhs.width && height == rhs.height; }
    /// @brief True if width or height differs.
    /// @param rhs the other operand
    /// @return true if width or height differs
    constexpr bool operator!=(const sizex& rhs) const { return !(*this == rhs); }
    /// @brief width * height.
    /// @return the area
    constexpr size_t area() const { return helpers::pos_traits<T>::whole(width) * helpers::pos_traits<T>::whole(height); }

    /// @brief The size with both values at the type's minimum.
    static const sizex min_;
    /// @brief The size 0x0.
    static const sizex zero;
    /// @brief The size with both values at the type's maximum.
    static const sizex max_;
};
// sizex's constants, as pointx's (see there; specialized at the end of this
// file for gfx's coordinate types).
template <typename T>
constexpr sizex<T> sizex<T>::min_{helpers::pos_limits<T>::min, helpers::pos_limits<T>::min};
template <typename T>
constexpr sizex<T> sizex<T>::zero{T(0), T(0)};
template <typename T>
constexpr sizex<T> sizex<T>::max_{helpers::pos_limits<T>::max, helpers::pos_limits<T>::max};

/// @brief Describes which axes of a rectangle run backward (x1 > x2 or y1 > y2).
enum struct rect_orientation {
    /// @brief x1 <= x2 and y1 <= y2.
    normalized = 0,
    /// @brief At least one axis is flipped.
    denormalized = 1,
    /// @brief x1 > x2.
    flipped_horizontal = 2 | denormalized,
    /// @brief y1 > y2.
    flipped_vertical = 4 | denormalized,
    /// @brief x1 > x2 and y1 > y2.
    flipped_all = flipped_horizontal | flipped_vertical
};

/// @brief A rectangle with inclusive corners (x1,y1) and (x2,y2). The corners may be
/// in either order; a flipped rectangle draws mirrored where drawing supports it.
/// @tparam T the coordinate type (int16_t, uint16_t, int32_t, uint32_t or float)
template <typename T>
struct rectx final {
    /// @brief This type.
    using type = rectx;
    /// @brief The coordinate type.
    using value_type = T;
    /// @brief The signed counterpart of the coordinate type, used for offsets.
    using signed_type = typename helpers::pos_traits<value_type>::signed_type;
    /// @brief The first corner's x.
    T x1;
    /// @brief The first corner's y.
    T y1;
    /// @brief The second corner's x (inclusive).
    T x2;
    /// @brief The second corner's y (inclusive).
    T y2;
    /// @brief Constructs the single-pixel rectangle at (0,0).
    constexpr rectx() : x1(0), y1(0), x2(0), y2(0) {}
    /// @brief Constructs a rectangle from inclusive corners.
    /// @param x1 the first x coordinate
    /// @param y1 the first y coordinate
    /// @param x2 the second x coordinate
    /// @param y2 the second y coordinate
    constexpr rectx(T x1, T y1, T x2, T y2) : x1(x1), y1(y1), x2(x2), y2(y2) {}
    /// @brief Constructs a rectangle at location with the given size.
    /// @param location the top left corner
    /// @param size the size
    constexpr rectx(pointx<T> location, sizex<T> size)
        : x1(location.x), y1(location.y), x2(T(location.x + size.width - T(1))), y2(T(location.y + size.height - T(1))) {}
    /// @brief Constructs a rectangle from two inclusive corner points.
    /// @param point1 one corner
    /// @param point2 the opposite corner
    constexpr rectx(pointx<T> point1, pointx<T> point2) : x1(point1.x), y1(point1.y), x2(point2.x), y2(point2.y) {}
    /// @brief Constructs a square around center, with distance from the center to each side.
    /// Useful as the bounds of a circle.
    /// @param center the center
    /// @param distance half the square's side
    constexpr rectx(pointx<T> center, T distance)
        : x1(T(center.x - distance)), y1(T(center.y - distance)), x2(T(center.x + distance - T(1))), y2(T(center.y + distance - T(1))) {}

    /// @brief True if all four coordinates are equal.
    /// @param rhs the other operand
    /// @return true if all four coordinates are equal
    constexpr bool operator==(const type& rhs) const { return x1 == rhs.x1 && y1 == rhs.y1 && x2 == rhs.x2 && y2 == rhs.y2; }
    /// @brief True if any coordinate differs.
    /// @param rhs the other operand
    /// @return true if any coordinate differs
    constexpr bool operator!=(const type& rhs) const { return !(*this == rhs); }

    /// @brief The smaller x.
    /// @return the smaller x
    constexpr T left() const { return (x1 <= x2) ? x1 : x2; }
    /// @brief The larger x.
    /// @return the larger x
    constexpr T right() const { return (x1 > x2) ? x1 : x2; }
    /// @brief The smaller y.
    /// @return the smaller y
    constexpr T top() const { return (y1 <= y2) ? y1 : y2; }
    /// @brief The larger y.
    /// @return the larger y
    constexpr T bottom() const { return (y1 > y2) ? y1 : y2; }
    /// @brief The width, counting both edges.
    /// @return the width, counting both edges
    constexpr T width() const { return x2 >= x1 ? T(x2 - x1 + T(1)) : T(x1 - x2 + T(1)); }
    /// @brief The height, counting both edges.
    /// @return the height, counting both edges
    constexpr T height() const { return y2 >= y1 ? T(y2 - y1 + T(1)) : T(y1 - y2 + T(1)); }
    /// @brief The corner (x1,y1).
    /// @return the corner (x1,y1)
    constexpr pointx<T> point1() const { return pointx<T>(x1, y1); }
    /// @brief The corner (x2,y2).
    /// @return the corner (x2,y2)
    constexpr pointx<T> point2() const { return pointx<T>(x2, y2); }
    /// @brief The top left corner, regardless of orientation.
    /// @return the top left corner, regardless of orientation
    constexpr pointx<T> top_left() const { return pointx<T>(left(), top()); }
    /// @brief The top right corner, regardless of orientation.
    /// @return the top right corner, regardless of orientation
    constexpr pointx<T> top_right() const { return pointx<T>(right(), top()); }
    /// @brief The bottom left corner, regardless of orientation.
    /// @return the bottom left corner, regardless of orientation
    constexpr pointx<T> bottom_left() const { return pointx<T>(left(), bottom()); }
    /// @brief The bottom right corner, regardless of orientation.
    /// @return the bottom right corner, regardless of orientation
    constexpr pointx<T> bottom_right() const { return pointx<T>(right(), bottom()); }
    /// @brief The top left corner.
    /// @return the top left corner
    constexpr pointx<T> location() const { return top_left(); }
    /// @brief The width and height.
    /// @return the width and height
    constexpr sizex<T> dimensions() const { return sizex<T>(width(), height()); }
    /// @brief width() * height().
    /// @return the area
    constexpr size_t area() const { return helpers::pos_traits<T>::whole(width()) * helpers::pos_traits<T>::whole(height()); }
    /// @brief The step (+1 or -1) that moves x1 toward x2.
    /// @return the step (+1 or -1) that moves x1 toward x2
    constexpr signed_type delta_x() const { return x2 >= x1 ? signed_type(1) : signed_type(-1); }
    /// @brief The step (+1 or -1) that moves y1 toward y2.
    /// @return the step (+1 or -1) that moves y1 toward y2
    constexpr signed_type delta_y() const { return y2 >= y1 ? signed_type(1) : signed_type(-1); }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief The width divided by the height.
    /// @return the width divided by the height
    constexpr float aspect_ratio() const { return helpers::pos_traits<T>::real(width()) / helpers::pos_traits<T>::real(height()); }
#endif

    /// @brief True if pt lies inside or on the edge of the rectangle.
    /// @param pt the point
    /// @return true if pt lies inside or on the edge of the rectangle
    constexpr bool intersects(pointx<T> pt) const {
        return pt.x >= left() && pt.x <= right() && pt.y >= top() && pt.y <= bottom();
    }
    /// @brief True if the two rectangles share at least one point.
    /// @param rect the other rectangle
    /// @return true if the two rectangles share at least one point
    constexpr bool intersects(const rectx& rect) const {
        return left() <= rect.right() && right() >= rect.left() && top() <= rect.bottom() && bottom() >= rect.top();
    }
    /// @brief True if this rectangle entirely contains other.
    /// @param other the other value
    /// @return true if this rectangle entirely contains other
    constexpr bool contains(const rectx& other) const { return intersects(other.point1()) && intersects(other.point2()); }

    /// @brief Which axes run backward.
    /// @return the orientation
    constexpr rect_orientation orientation() const {
        int result = (int)rect_orientation::normalized;
        if (x1 > x2) result |= (int)rect_orientation::flipped_horizontal;
        if (y1 > y2) result |= (int)rect_orientation::flipped_vertical;
        return (rect_orientation)result;
    }

    /// @brief Moves every side outward by dx (left and right) and dy (top and bottom),
    /// keeping the orientation. Negative values shrink. The width grows by 2*dx.
    /// @param dx the horizontal offset
    /// @param dy the vertical offset
    /// @return *this
    constexpr type& inflate_in_place(signed_type dx, signed_type dy) {
        if (x1 <= x2) { x1 = T(x1 - dx); x2 = T(x2 + dx); } else { x1 = T(x1 + dx); x2 = T(x2 - dx); }
        if (y1 <= y2) { y1 = T(y1 - dy); y2 = T(y2 + dy); } else { y1 = T(y1 + dy); y2 = T(y2 - dy); }
        return *this;
    }
    /// @brief Moves every side outward by adjust.width and adjust.height.
    /// @param adjust the adjustment
    /// @return *this
    constexpr type& inflate_in_place(sizex<signed_type> adjust) { return inflate_in_place(adjust.width, adjust.height); }
    /// @brief Returns a copy with every side moved outward by dx and dy.
    /// @param dx the horizontal offset
    /// @param dy the vertical offset
    /// @return a copy with every side moved outward by dx and dy
    [[nodiscard]] constexpr rectx inflate(signed_type dx, signed_type dy) const { return rectx(*this).inflate_in_place(dx, dy); }
    /// @brief Returns a copy with every side moved outward by adjust.
    /// @param adjust the adjustment
    /// @return a copy with every side moved outward by adjust
    [[nodiscard]] constexpr rectx inflate(sizex<signed_type> adjust) const { return inflate(adjust.width, adjust.height); }

    /// @brief Moves the rectangle by (dx,dy).
    /// @param dx the horizontal offset
    /// @param dy the vertical offset
    /// @return *this
    constexpr type& offset_in_place(signed_type dx, signed_type dy) {
        x1 = T(x1 + dx); y1 = T(y1 + dy); x2 = T(x2 + dx); y2 = T(y2 + dy);
        return *this;
    }
    /// @brief Moves the rectangle by adjust.
    /// @param adjust the adjustment
    /// @return *this
    constexpr type& offset_in_place(pointx<signed_type> adjust) { return offset_in_place(adjust.x, adjust.y); }
    /// @brief Returns a copy moved by (dx,dy).
    /// @param dx the horizontal offset
    /// @param dy the vertical offset
    /// @return a copy moved by (dx,dy)
    [[nodiscard]] constexpr rectx offset(signed_type dx, signed_type dy) const { return rectx(*this).offset_in_place(dx, dy); }
    /// @brief Returns a copy moved by adjust.
    /// @param adjust the adjustment
    /// @return a copy moved by adjust
    [[nodiscard]] constexpr rectx offset(pointx<signed_type> adjust) const { return offset(adjust.x, adjust.y); }

    /// @brief Moves the rectangle horizontally so it is centered within bounds.
    /// @param bounds the bounding rectangle
    /// @return *this
    constexpr type& center_horizontal_in_place(const rectx& bounds) {
        offset_in_place(signed_type(bounds.left() - left() + (bounds.width() - width()) / 2), signed_type(0));
        return *this;
    }
    /// @brief Moves the rectangle vertically so it is centered within bounds.
    /// @param bounds the bounding rectangle
    /// @return *this
    constexpr type& center_vertical_in_place(const rectx& bounds) {
        offset_in_place(signed_type(0), signed_type(bounds.top() - top() + (bounds.height() - height()) / 2));
        return *this;
    }
    /// @brief Moves the rectangle so it is centered within bounds.
    /// @param bounds the bounding rectangle
    /// @return *this
    constexpr type& center_in_place(const rectx& bounds) { return center_horizontal_in_place(bounds).center_vertical_in_place(bounds); }
    /// @brief Returns a copy centered horizontally within bounds.
    /// @param bounds the bounding rectangle
    /// @return a copy centered horizontally within bounds
    [[nodiscard]] constexpr rectx center_horizontal(const rectx& bounds) const { return rectx(*this).center_horizontal_in_place(bounds); }
    /// @brief Returns a copy centered vertically within bounds.
    /// @param bounds the bounding rectangle
    /// @return a copy centered vertically within bounds
    [[nodiscard]] constexpr rectx center_vertical(const rectx& bounds) const { return rectx(*this).center_vertical_in_place(bounds); }
    /// @brief Returns a copy centered within bounds.
    /// @param bounds the bounding rectangle
    /// @return a copy centered within bounds
    [[nodiscard]] constexpr rectx center(const rectx& bounds) const { return rectx(*this).center_in_place(bounds); }

    /// @brief Swaps corners as needed so that x1 <= x2 and y1 <= y2.
    /// @return *this
    constexpr type& normalize_in_place() {
        if (x1 > x2) { const T t = x1; x1 = x2; x2 = t; }
        if (y1 > y2) { const T t = y1; y1 = y2; y2 = t; }
        return *this;
    }
    /// @brief Returns a normalized copy (x1 <= x2 and y1 <= y2).
    /// @return a normalized copy (x1 <= x2 and y1 <= y2)
    [[nodiscard]] constexpr rectx normalize() const { return rectx(*this).normalize_in_place(); }

    /// @brief Normalizes, then moves the rectangle so its top left is at least (0,0).
    /// @return *this
    constexpr type& clamp_top_left_to_at_least_zero_in_place() {
        normalize_in_place();
        if constexpr (helpers::pos_limits<T>::is_signed) {
            offset_in_place(x1 < T(0) ? signed_type(-x1) : signed_type(0), y1 < T(0) ? signed_type(-y1) : signed_type(0));
        }
        return *this;
    }
    /// @brief Returns a normalized copy moved so its top left is at least (0,0).
    /// @return a normalized copy moved so its top left is at least (0,0)
    [[nodiscard]] constexpr rectx clamp_top_left_to_at_least_zero() const { return rectx(*this).clamp_top_left_to_at_least_zero_in_place(); }

    /// @brief Clips the rectangle to bounds, keeping its orientation. The result is
    /// only meaningful when the rectangles intersect.
    /// @param bounds the bounding rectangle
    /// @return *this
    constexpr type& crop_in_place(const rectx& bounds) {
        T& lx = x1 <= x2 ? x1 : x2;
        T& hx = x1 <= x2 ? x2 : x1;
        T& ly = y1 <= y2 ? y1 : y2;
        T& hy = y1 <= y2 ? y2 : y1;
        if (lx < bounds.left()) lx = bounds.left();
        if (hx > bounds.right()) hx = bounds.right();
        if (ly < bounds.top()) ly = bounds.top();
        if (hy > bounds.bottom()) hy = bounds.bottom();
        return *this;
    }
    /// @brief Returns a copy clipped to bounds, keeping its orientation.
    /// @param bounds the bounding rectangle
    /// @return a copy clipped to bounds, keeping its orientation
    [[nodiscard]] constexpr rectx crop(const rectx& bounds) const { return rectx(*this).crop_in_place(bounds); }

    /// @brief Swaps x1 and x2.
    /// @return *this
    constexpr type& flip_horizontal_in_place() { const T t = x1; x1 = x2; x2 = t; return *this; }
    /// @brief Swaps y1 and y2.
    /// @return *this
    constexpr type& flip_vertical_in_place() { const T t = y1; y1 = y2; y2 = t; return *this; }
    /// @brief Swaps both corners.
    /// @return *this
    constexpr type& flip_all_in_place() { return flip_horizontal_in_place().flip_vertical_in_place(); }
    /// @brief Returns a copy with x1 and x2 swapped.
    /// @return a copy with x1 and x2 swapped
    [[nodiscard]] constexpr rectx flip_horizontal() const { return rectx(x2, y1, x1, y2); }
    /// @brief Returns a copy with y1 and y2 swapped.
    /// @return a copy with y1 and y2 swapped
    [[nodiscard]] constexpr rectx flip_vertical() const { return rectx(x1, y2, x2, y1); }
    /// @brief Returns a copy with both corners swapped.
    /// @return a copy with both corners swapped
    [[nodiscard]] constexpr rectx flip_all() const { return rectx(x2, y2, x1, y1); }

    /// @brief Grows to the smallest normalized rectangle containing both rectangles.
    /// @param other the other value
    /// @return *this
    constexpr type& merge_in_place(const rectx& other) {
        const rectx o = other.normalize();
        normalize_in_place();
        if (o.x1 < x1) x1 = o.x1;
        if (o.x2 > x2) x2 = o.x2;
        if (o.y1 < y1) y1 = o.y1;
        if (o.y2 > y2) y2 = o.y2;
        return *this;
    }
    /// @brief Returns the smallest normalized rectangle containing both rectangles.
    /// @param other the other value
    /// @return the smallest normalized rectangle containing both rectangles
    [[nodiscard]] constexpr rectx merge(const rectx& other) const { return rectx(*this).merge_in_place(other); }

    /// @brief Splits this rectangle into the pieces left over after removing split_rect.
    /// @param split_rect the area to cut out
    /// @param out_count the capacity of out_rects
    /// @param out_rects receives up to 4 non-overlapping pieces
    /// @return the number of pieces written (0 if the rectangles don't intersect)
    constexpr size_t split(const rectx& split_rect, size_t out_count, rectx* out_rects) const {
        if (0 == out_count || !intersects(split_rect)) return 0;
        size_t result = 0;
        if (split_rect.top() > top()) {
            out_rects[result++] = rectx(left(), top(), right(), T(split_rect.top() - T(1)));
            if (result == out_count) return result;
        }
        const T mid_top = split_rect.top() > top() ? split_rect.top() : top();
        const T mid_bottom = split_rect.bottom() < bottom() ? split_rect.bottom() : bottom();
        if (split_rect.left() > left()) {
            out_rects[result++] = rectx(left(), mid_top, T(split_rect.left() - T(1)), mid_bottom);
            if (result == out_count) return result;
        }
        if (split_rect.right() < right()) {
            out_rects[result++] = rectx(T(split_rect.right() + T(1)), mid_top, right(), mid_bottom);
            if (result == out_count) return result;
        }
        if (split_rect.bottom() < bottom()) {
            out_rects[result++] = rectx(left(), T(split_rect.bottom() + T(1)), right(), bottom());
        }
        return result;
    }
    /// @brief Splits this rectangle into the pieces left over after removing split_rect.
    /// @param split_rect the area to cut out
    /// @param out receives up to 4 non-overlapping pieces (its size is the capacity)
    /// @return the number of pieces written (0 if the rectangles don't intersect)
    constexpr size_t split(const rectx& split_rect, array_view<rectx> out) const { return split(split_rect, out.size(), out.data()); }

    /// @brief Converts to a rectangle with another coordinate type. Values out of range wrap or truncate.
    /// @return the converted rectangle
    template <typename U>
    constexpr explicit operator rectx<U>() const { return rectx<U>(helpers::pos_to<U>(x1), helpers::pos_to<U>(y1), helpers::pos_to<U>(x2), helpers::pos_to<U>(y2)); }
};

template <typename T>
constexpr rectx<T> sizex<T>::bounds() const {
    return rectx<T>(pointx<T>(T(0), T(0)), *this);
}

namespace helpers {
// a path's storage: an array_view in RAM, or a read-only PROGMEM view
template <typename PointT, memory_space Space>
using path_view_t = conditional_t<Space == memory_space::ram, array_view<PointT>, progmem_array_view<PointT, Space>>;
}  // namespace helpers

/// @brief A view over a caller-owned array of points. Nothing here copies or allocates.
/// Use pathx<T> for a mutable view and const_pathx<T> for a read-only one; a
/// mutable path converts implicitly to a const one. progmem_pathx<T> is a
/// read-only view of a PROGMEM array: its points are read with memcpy_P and
/// returned by value, by its iterators too, and it has no data(). Where flash reads
/// like RAM (no GFX_HAS_PROGMEM), it is const_pathx<T>.
/// @tparam PointT pointx<T>, or const pointx<T> for a read-only view
/// @tparam Space where the points live
template <typename PointT, memory_space Space = memory_space::ram>
struct basic_path final : helpers::path_view_t<PointT, Space> {
    /// @brief The view of the points it is.
    using view_type = helpers::path_view_t<PointT, Space>;
    static_assert(Space == memory_space::ram || helpers::is_const_v<PointT>, "A PROGMEM path is read-only: use a const point type");

   private:
    static view_type view_from(progmem_address points, size_t size) {
        if constexpr (Space == memory_space::ram) {
            return view_type(static_cast<PointT*>(points.pointer()), size);
        } else {
            return view_type(points, size);
        }
    }

   public:
    /// @brief The point type, without const.
    using point_type = helpers::remove_const_t<PointT>;
    /// @brief The coordinate type.
    using value_type = typename point_type::value_type;
    /// @brief The signed counterpart of the coordinate type, used for offsets.
    using signed_type = typename helpers::pos_traits<value_type>::signed_type;
    /// @brief True for a read-only view.
    static constexpr bool is_const_path = helpers::is_const_v<PointT>;

    // size(), empty(), subview(), operator[], front(), back(), begin() and end() come from
    // the view, and in RAM data() does too. value_type is a coordinate here, and not the
    // element: that's point_type

    /// @brief Constructs an empty path.
    constexpr basic_path() : view_type() {}
    /// @brief Constructs a view of size points starting at points.
    /// @param size the number of points
    /// @param points the points
    constexpr basic_path(size_t size, PointT* points) : view_type(points, size) {}
    /// @brief Constructs a read-only view of size points in flash, at
    /// GFX_PROGMEM_ADDRESS(array). Use it for progmem_pathx; on an AVR with
    /// more than 64 KB of flash it reaches all of flash. Where flash reads
    /// like RAM, it is a plain view of the array.
    /// @param size the number of points
    /// @param points the points
    template <typename P = PointT, typename = helpers::enable_if_t<helpers::is_const_v<P>>>
    basic_path(size_t size, progmem_address points) : view_type(view_from(points, size)) {}
    /// @brief Constructs a view of a whole array, taking its size from the array type.
    /// @param points the points
    /// @return the result
    template <size_t N>
    constexpr basic_path(PointT (&points)[N]) : view_type(points, N) {}
    /// @brief Converts a mutable path to a read-only one (in RAM).
    /// @param rhs the other operand
    template <typename P = PointT, typename = helpers::enable_if_t<helpers::is_const_v<P> && Space == memory_space::ram>>
    constexpr basic_path(const basic_path<point_type>& rhs) : view_type(rhs.data(), rhs.size()) {}

    /// @brief The smallest normalized rectangle containing every point; (0,0,0,0) when empty.
    /// @return the smallest normalized rectangle containing every point; (0,0,0,0) when empty
    constexpr rectx<value_type> bounds() const {
        if (0 == this->size()) return rectx<value_type>();
        const point_type first = (*this)[0];
        rectx<value_type> result(first, first);
        for (size_t i = 1; i < this->size(); ++i) {
            const point_type p = (*this)[i];
            if (p.x < result.x1) result.x1 = p.x;
            if (p.x > result.x2) result.x2 = p.x;
            if (p.y < result.y1) result.y1 = p.y;
            if (p.y > result.y2) result.y2 = p.y;
        }
        return result;
    }
    /// @brief The size of bounds(); 0x0 when empty.
    /// @return the size of bounds(); 0x0 when empty
    constexpr sizex<value_type> dimensions() const {
        return 0 == this->size() ? sizex<value_type>() : bounds().dimensions();
    }
    /// @brief Tests a point against the path.
    /// @param location the point to test
    /// @param polygon when true, treat the path as a closed polygon and also
    ///   return true for points inside it (even-odd rule)
    /// @return true if location is on a vertex or edge, or inside when polygon is true
    constexpr bool intersects(point_type location, bool polygon = false) const {
        using w = helpers::pos_wide_t<value_type>;
        using tr = helpers::pos_traits<value_type>;
        if (0 == this->size()) return false;
        size_t j = this->size() - 1;
        bool inside = false;
        for (size_t i = 0; i < this->size(); ++i) {
            const point_type pi = (*this)[i];
            const point_type pj = (*this)[j];
            if (location.x == pi.x && location.y == pi.y) return true;
            if ((pi.y > location.y) != (pj.y > location.y)) {
                const w cross = (w(tr::raw(location.x)) - w(tr::raw(pi.x))) * (w(tr::raw(pj.y)) - w(tr::raw(pi.y))) - (w(tr::raw(pj.x)) - w(tr::raw(pi.x))) * (w(tr::raw(location.y)) - w(tr::raw(pi.y)));
                if (cross == 0) return true;
                if ((cross < 0) != (pj.y < pi.y)) inside = !inside;
            }
            j = i;
        }
        return inside && polygon;
    }

    /// @brief Moves every point by (dx,dy). Mutable paths only.
    /// @param dx the horizontal offset
    /// @param dy the vertical offset
    /// @return *this
    template <typename P = PointT, typename = helpers::enable_if_t<!helpers::is_const_v<P>>>
    constexpr basic_path& offset_in_place(signed_type dx, signed_type dy) {
        for (size_t i = 0; i < this->size(); ++i) (*this)[i].offset_in_place(dx, dy);
        return *this;
    }
    /// @brief Moves every point by adjust. Mutable paths only.
    /// @param adjust the adjustment
    /// @return *this
    template <typename P = PointT, typename = helpers::enable_if_t<!helpers::is_const_v<P>>>
    constexpr basic_path& offset_in_place(pointx<signed_type> adjust) {
        return offset_in_place(adjust.x, adjust.y);
    }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief Multiplies every x by sx and every y by sy, about the origin. Mutable paths only.
    /// @param sx the sx
    /// @param sy the sy
    /// @return *this
    template <typename P = PointT, typename = helpers::enable_if_t<!helpers::is_const_v<P>>>
    constexpr basic_path& scale_in_place(float sx, float sy) {
        for (size_t i = 0; i < this->size(); ++i) {
            (*this)[i].x = helpers::pos_to<value_type>(helpers::pos_traits<value_type>::real((*this)[i].x) * sx);
            (*this)[i].y = helpers::pos_to<value_type>(helpers::pos_traits<value_type>::real((*this)[i].y) * sy);
        }
        return *this;
    }
    /// @brief Multiplies every coordinate by s, about the origin. Mutable paths only.
    /// @param s the s
    /// @return *this
    template <typename P = PointT, typename = helpers::enable_if_t<!helpers::is_const_v<P>>>
    constexpr basic_path& scale_in_place(float s) {
        return scale_in_place(s, s);
    }
#endif
};

/// @brief A mutable path of pointx<T>.
template <typename T> using pathx = basic_path<pointx<T>>;
/// @brief A read-only path of pointx<T>.
template <typename T> using const_pathx = basic_path<const pointx<T>>;
/// @brief A read-only path of pointx<T> over a PROGMEM array (const_pathx<T> where
/// flash reads like RAM).
template <typename T> using progmem_pathx = basic_path<const pointx<T>, memory_space::progmem>;

/// @brief A point with 16-bit signed coordinates.
using spoint16 = pointx<int16_t>;
/// @brief A size with 16-bit signed values.
using ssize16 = sizex<int16_t>;
/// @brief A rectangle with 16-bit signed coordinates.
using srect16 = rectx<int16_t>;
/// @brief A mutable path with 16-bit signed coordinates.
using spath16 = pathx<int16_t>;
/// @brief A read-only path with 16-bit signed coordinates.
using const_spath16 = const_pathx<int16_t>;
/// @brief A read-only path with 16-bit signed coordinates over a PROGMEM array.
using progmem_spath16 = progmem_pathx<int16_t>;
/// @brief A point with 16-bit unsigned coordinates.
using point16 = pointx<uint16_t>;
/// @brief A size with 16-bit unsigned values.
using size16 = sizex<uint16_t>;
/// @brief The size of a w by h rectangle after r.
/// @param size the size before turning
/// @param r the rotation
/// @return size, with width and height swapped when r turns by an odd number of quarters
constexpr size16 rotate_size(size16 size, rotation r) { return rotation_swaps_axes(r) ? size16(size.height, size.width) : size; }
/// @brief A rectangle with 16-bit unsigned coordinates.
using rect16 = rectx<uint16_t>;
/// @brief A mutable path with 16-bit unsigned coordinates.
using path16 = pathx<uint16_t>;
/// @brief A read-only path with 16-bit unsigned coordinates.
using const_path16 = const_pathx<uint16_t>;
/// @brief A read-only path with 16-bit unsigned coordinates over a PROGMEM array.
using progmem_path16 = progmem_pathx<uint16_t>;

// 32-bit coordinates are supported by all positioning types. Drawing still
// takes 16-bit geometry.
/// @brief A point with 32-bit signed coordinates.
using spoint32 = pointx<int32_t>;
/// @brief A size with 32-bit signed values.
using ssize32 = sizex<int32_t>;
/// @brief A rectangle with 32-bit signed coordinates.
using srect32 = rectx<int32_t>;
/// @brief A mutable path with 32-bit signed coordinates.
using spath32 = pathx<int32_t>;
/// @brief A read-only path with 32-bit signed coordinates.
using const_spath32 = const_pathx<int32_t>;
/// @brief A read-only path with 32-bit signed coordinates over a PROGMEM array.
using progmem_spath32 = progmem_pathx<int32_t>;
/// @brief A point with 32-bit unsigned coordinates.
using point32 = pointx<uint32_t>;
/// @brief A size with 32-bit unsigned values.
using size32 = sizex<uint32_t>;
/// @brief A rectangle with 32-bit unsigned coordinates.
using rect32 = rectx<uint32_t>;
/// @brief A mutable path with 32-bit unsigned coordinates.
using path32 = pathx<uint32_t>;
/// @brief A read-only path with 32-bit unsigned coordinates.
using const_path32 = const_pathx<uint32_t>;
/// @brief A read-only path with 32-bit unsigned coordinates over a PROGMEM array.
using progmem_path32 = progmem_pathx<uint32_t>;

#ifndef GFX_NO_FLOATING_POINT
/// @brief A point with floating point coordinates.
using pointr = pointx<float>;
/// @brief A size with floating point values.
using sizer = sizex<float>;
/// @brief A rectangle with floating point coordinates.
using rectr = rectx<float>;
/// @brief A mutable path with floating point coordinates.
using pathr = pathx<float>;
/// @brief A read-only path with floating point coordinates.
using const_pathr = const_pathx<float>;
/// @brief A read-only path with floating point coordinates over a PROGMEM array.
using progmem_pathr = progmem_pathx<float>;
#endif

/// @cond
/// @brief A point in fixed24_8.
using pointfx = pointx<fixed24_8>;
/// @brief A size in fixed24_8.
using sizefx = sizex<fixed24_8>;
/// @brief A rectangle in fixed24_8.
using rectfx = rectx<fixed24_8>;
/// @brief A path of fixed24_8 points.
using pathfx = pathx<fixed24_8>;
/// @brief A read-only path of fixed24_8 points.
using const_pathfx = const_pathx<fixed24_8>;
/// @brief A read-only path of fixed24_8 points in PROGMEM.
using progmem_pathfx = progmem_pathx<fixed24_8>;

struct coord_point;
namespace helpers {
// the pixel a 24.8 coordinate lies in, saturated to int16_t
constexpr int16_t coord_pixel(int32_t raw) {
    raw >>= 8;
    return int16_t(raw < -32768 ? -32768 : raw > 32767 ? 32767 : raw);
}
// a point of any coordinate type, and one that can only be whole pixels
template <typename T>
struct point_traits {
    static constexpr bool value = false, whole = false;
};
template <typename T>
struct point_traits<pointx<T>> {
    static constexpr bool value = true, whole = is_integer_like_v<T>;
};
template <>
struct point_traits<coord_point> {
    static constexpr bool value = true, whole = false;
};
template <typename T>
constexpr bool is_point_v = point_traits<T>::value;
template <typename T>
constexpr bool is_whole_point_v = point_traits<T>::whole;
}  // namespace helpers

/// @brief A point as the anti-aliased draws take it, in 24.8. It converts
/// implicitly from a point of any coordinate type.
struct coord_point final {
    /// @brief The x coordinate.
    coord x;
    /// @brief The y coordinate.
    coord y;
    /// @brief The origin.
    constexpr coord_point() : x(), y() {}
    /// @brief A point from its coordinates.
    /// @param x_ the x coordinate
    /// @param y_ the y coordinate
    constexpr coord_point(coord x_, coord y_) : x(x_), y(y_) {}
    /// @brief A point of any coordinate type.
    /// @param point the point
    template <typename T>
    constexpr coord_point(const pointx<T>& point) : x(point.x), y(point.y) {}
};

/// @brief A point in 16.16, as gradients, textures and matrices take it. It
/// converts implicitly from a point of any coordinate type.
struct scalar_point final {
    /// @brief The x coordinate.
    scalar x;
    /// @brief The y coordinate.
    scalar y;
    /// @brief The origin.
    constexpr scalar_point() : x(), y() {}
    /// @brief A point from its coordinates.
    /// @param x_ the x coordinate
    /// @param y_ the y coordinate
    constexpr scalar_point(scalar x_, scalar y_) : x(x_), y(y_) {}
    /// @brief A point of any coordinate type.
    /// @param point the point
    template <typename T>
    constexpr scalar_point(const pointx<T>& point) : x(point.x), y(point.y) {}
};

/// @brief A rectangle as the anti-aliased draws take it, in 24.8. It converts
/// implicitly from a rectangle of any coordinate type (srect16, rect16,
/// rectfx, rectr).
///
/// The one rule for every coordinate type is the integer one: (x1, y1) and
/// (x2, y2) are pixels, both inside the rectangle, so a fill reaches x2 + 1
/// and a stroke's center line runs half a pixel in, through pixel centers. A
/// whole number draws the same whatever its type, and a fraction moves the
/// edge by that much. gfx::geometry is the other kind: it uses coordinates
/// exactly as given, as SVG does.
struct coord_rect final {
    /// @brief The first x coordinate.
    coord x1;
    /// @brief The first y coordinate.
    coord y1;
    /// @brief The second x coordinate.
    coord x2;
    /// @brief The second y coordinate.
    coord y2;
    /// @brief The pixel at the origin.
    constexpr coord_rect() : x1(), y1(), x2(), y2() {}
    /// @brief A rectangle from its corners.
    /// @param x1_ the first x coordinate
    /// @param y1_ the first y coordinate
    /// @param x2_ the second x coordinate
    /// @param y2_ the second y coordinate
    constexpr coord_rect(coord x1_, coord y1_, coord x2_, coord y2_) : x1(x1_), y1(y1_), x2(x2_), y2(y2_) {}
    /// @brief A rectangle of any coordinate type.
    /// @param rect the rectangle
    template <typename T>
    constexpr coord_rect(const rectx<T>& rect) : x1(rect.x1), y1(rect.y1), x2(rect.x2), y2(rect.y2) {}
    /// @brief This with its corners in order.
    /// @return this with x1 <= x2 and y1 <= y2
    [[nodiscard]] constexpr coord_rect normalize() const {
        const bool h = x1.raw > x2.raw, v = y1.raw > y2.raw;
        return coord_rect(h ? x2 : x1, v ? y2 : y1, h ? x1 : x2, v ? y1 : y2);
    }
    /// @brief The pixels the rectangle touches.
    /// @return the smallest whole-pixel rectangle around this, corners in order
    constexpr srect16 pixels() const {
        const coord_rect r = normalize();
        return srect16(helpers::coord_pixel(r.x1.raw), helpers::coord_pixel(r.y1.raw), helpers::coord_pixel(r.x2.raw + 255), helpers::coord_pixel(r.y2.raw + 255));
    }
};

/// @brief Two points in 16.16, held as a rectangle's corners, as linear_gradient
/// takes them. It converts implicitly from a rectangle of any coordinate type.
/// The corners are used exactly as given: the order is kept, so (x1, y1) can be
/// to the right of (x2, y2) or below it, and nothing is moved to pixel centers.
struct scalar_rect final {
    /// @brief The first x coordinate.
    scalar x1;
    /// @brief The first y coordinate.
    scalar y1;
    /// @brief The second x coordinate.
    scalar x2;
    /// @brief The second y coordinate.
    scalar y2;
    /// @brief Both points at the origin.
    constexpr scalar_rect() : x1(), y1(), x2(), y2() {}
    /// @brief A rectangle from its corners.
    /// @param x1_ the first x coordinate
    /// @param y1_ the first y coordinate
    /// @param x2_ the second x coordinate
    /// @param y2_ the second y coordinate
    constexpr scalar_rect(scalar x1_, scalar y1_, scalar x2_, scalar y2_) : x1(x1_), y1(y1_), x2(x2_), y2(y2_) {}
    /// @brief A rectangle of any coordinate type.
    /// @param rect the rectangle
    template <typename T>
    constexpr scalar_rect(const rectx<T>& rect) : x1(rect.x1), y1(rect.y1), x2(rect.x2), y2(rect.y2) {}
};

namespace helpers {
// the nearest whole pixel to a 24.8 coordinate (as an explicit conversion rounds), saturated
constexpr int16_t coord_nearest(int32_t raw) {
    raw = (raw + 128) >> 8;
    return int16_t(raw < -32768 ? -32768 : raw > 32767 ? 32767 : raw);
}
template <typename T>
constexpr int16_t whole_pixel(T v) {
    if constexpr (is_same_v<T, int16_t>) return v;
    else return coord_nearest(coord(v).raw);
}
}  // namespace helpers

/// @brief A point as the draws that work in whole pixels take it. It converts
/// implicitly from a point of any coordinate type, as coord_point does. A
/// fraction goes to the nearest pixel, and what doesn't fit is saturated.
struct pixel_point final {
    /// @brief The x coordinate.
    int16_t x;
    /// @brief The y coordinate.
    int16_t y;
    /// @brief The origin.
    constexpr pixel_point() : x(0), y(0) {}
    /// @brief A point from its coordinates.
    /// @param x_ the x coordinate
    /// @param y_ the y coordinate
    constexpr pixel_point(coord x_, coord y_) : x(helpers::coord_nearest(x_.raw)), y(helpers::coord_nearest(y_.raw)) {}
    /// @brief A point of any coordinate type.
    /// @param point the point
    template <typename T>
    constexpr pixel_point(const pointx<T>& point) : x(helpers::whole_pixel(point.x)), y(helpers::whole_pixel(point.y)) {}
    /// @brief A point in 24.8.
    /// @param point the point
    constexpr pixel_point(const coord_point& point) : pixel_point(point.x, point.y) {}
    /// @brief This as an spoint16.
    /// @return the point
    constexpr operator spoint16() const { return spoint16(x, y); }
};

/// @brief A rectangle as the draws that work in whole pixels take it. It
/// converts implicitly from a rectangle of any coordinate type, as coord_rect
/// does. A fraction goes to the nearest pixel, and what doesn't fit is saturated.
struct pixel_rect final {
    /// @brief The first x coordinate.
    int16_t x1;
    /// @brief The first y coordinate.
    int16_t y1;
    /// @brief The second x coordinate.
    int16_t x2;
    /// @brief The second y coordinate.
    int16_t y2;
    /// @brief The pixel at the origin.
    constexpr pixel_rect() : x1(0), y1(0), x2(0), y2(0) {}
    /// @brief A rectangle from its corners.
    /// @param x1_ the first x coordinate
    /// @param y1_ the first y coordinate
    /// @param x2_ the second x coordinate
    /// @param y2_ the second y coordinate
    constexpr pixel_rect(coord x1_, coord y1_, coord x2_, coord y2_)
        : x1(helpers::coord_nearest(x1_.raw)), y1(helpers::coord_nearest(y1_.raw)), x2(helpers::coord_nearest(x2_.raw)), y2(helpers::coord_nearest(y2_.raw)) {}
    /// @brief A rectangle of any coordinate type.
    /// @param rect the rectangle
    template <typename T>
    constexpr pixel_rect(const rectx<T>& rect)
        : x1(helpers::whole_pixel(rect.x1)), y1(helpers::whole_pixel(rect.y1)), x2(helpers::whole_pixel(rect.x2)), y2(helpers::whole_pixel(rect.y2)) {}
    /// @brief A rectangle in 24.8.
    /// @param rect the rectangle
    constexpr pixel_rect(const coord_rect& rect) : pixel_rect(rect.x1, rect.y1, rect.x2, rect.y2) {}
    /// @brief This as an srect16.
    /// @return the rectangle
    constexpr operator srect16() const { return srect16(x1, y1, x2, y2); }
    /// @brief This with its corners in order.
    /// @return the rectangle, with x1 <= x2 and y1 <= y2
    [[nodiscard]] constexpr srect16 normalize() const { return srect16(x1, y1, x2, y2).normalize(); }
};

/// @brief The part of a source that draw::copy() copies. It converts implicitly
/// from a rectangle of any coordinate type; its corners can be in any order, and
/// it can go past the source's edges on any side. Whole pixels: a fraction goes
/// to the nearest one.
struct source_area final {
    /// @brief The left.
    int32_t x1;
    /// @brief The top.
    int32_t y1;
    /// @brief The right (inclusive).
    int32_t x2;
    /// @brief The bottom (inclusive).
    int32_t y2;
    /// @brief A rectangle from its corners.
    /// @param x1_ the first x coordinate
    /// @param y1_ the first y coordinate
    /// @param x2_ the second x coordinate
    /// @param y2_ the second y coordinate
    constexpr source_area(int32_t x1_, int32_t y1_, int32_t x2_, int32_t y2_)
        : x1(x1_ < x2_ ? x1_ : x2_), y1(y1_ < y2_ ? y1_ : y2_), x2(x1_ < x2_ ? x2_ : x1_), y2(y1_ < y2_ ? y2_ : y1_) {}
    /// @brief A rectangle of any coordinate type.
    /// @param rect the rectangle
    template <typename T>
    constexpr source_area(const rectx<T>& rect) : source_area(whole(rect.x1), whole(rect.y1), whole(rect.x2), whole(rect.y2)) {}
    /// @brief A rectangle in 24.8.
    /// @param rect the rectangle
    constexpr source_area(const coord_rect& rect) : source_area(whole(rect.x1), whole(rect.y1), whole(rect.x2), whole(rect.y2)) {}

    /// @cond
    // the part of it in bounds: false if there's none
    bool crop(const rect16& bounds, rect16* out_rect) const {
        if (bounds.x1 > bounds.x2 || bounds.y1 > bounds.y2) return false;
        if (x1 > int32_t(bounds.x2) || y1 > int32_t(bounds.y2) || x2 < int32_t(bounds.x1) || y2 < int32_t(bounds.y1)) return false;
        *out_rect = rect16(x1 < int32_t(bounds.x1) ? bounds.x1 : uint16_t(x1), y1 < int32_t(bounds.y1) ? bounds.y1 : uint16_t(y1),
                           x2 > int32_t(bounds.x2) ? bounds.x2 : uint16_t(x2), y2 > int32_t(bounds.y2) ? bounds.y2 : uint16_t(y2));
        return true;
    }

   private:
    template <typename T>
    static constexpr int32_t whole(T v) {
        if constexpr (helpers::is_same_v<T, coord>) return (v.raw + 128) >> 8;
        else if constexpr (!helpers::is_integer_like_v<T>) return (coord(v).raw + 128) >> 8;
        else if constexpr (sizeof(T) < 4) return int32_t(v);
        else return v > T(65536) ? int32_t(65536) : T(-1) < T(0) && v < T(-65536) ? int32_t(-65536) : int32_t(v);
    }
    /// @endcond
};

/// @brief Corner radii as the draws take them, in 24.8. It
/// converts implicitly from one radius (an integer, a math::fixed or a float)
/// or a size of any coordinate type (horizontal and vertical).
struct corner_radii final {
    /// @brief The horizontal radius.
    coord x;
    /// @brief The vertical radius.
    coord y;
    /// @brief Square corners.
    constexpr corner_radii() : x(), y() {}
    /// @brief One radius both ways.
    /// @param radius the radius in pixels
    template <typename T, typename = decltype(coord(T()))>
    constexpr corner_radii(T radius) : x(radius), y(radius) {}
    /// @brief A horizontal and a vertical radius.
    /// @param horizontal the horizontal radius in pixels
    /// @param vertical the vertical radius in pixels
    constexpr corner_radii(coord horizontal, coord vertical) : x(horizontal), y(vertical) {}
    /// @brief A size of any coordinate type.
    /// @param radii the horizontal and vertical radii
    template <typename T>
    constexpr corner_radii(const sizex<T>& radii) : x(radii.width), y(radii.height) {}
};

/// @brief A read-only path as the anti-aliased draws take it: a view of a
/// caller's points of any coordinate type, in RAM or PROGMEM, read as 24.8.
/// It converts implicitly from any path and from an array of points. The
/// points aren't copied, and must outlive it.
class coord_path final {
    using reader_type = coord_point (*)(progmem_address, size_t);
    progmem_address m_points;
    size_t m_size;
    // reads one point. A pointer rather than a type parameter, so every path
    // type shares one copy of the draws' code (and only the types a program
    // uses link their conversions: no float code without float paths).
    reader_type m_read;
    struct point_at final {
        const coord_path* path;
        coord_point operator()(size_t index) const { return (*path)[index]; }
    };

    template <typename PointT, memory_space Space>
    static progmem_address address(const basic_path<PointT, Space>& path) {
        if constexpr (Space == memory_space::ram) {
            return progmem_address(static_cast<const void*>(path.data()));
        } else {
            return path.progmem_data();
        }
    }
    template <typename PointT, memory_space Space>
    static coord_point read(progmem_address points, size_t index) {
        using P = helpers::remove_const_t<PointT>;
        if constexpr (Space == memory_space::ram) {
            return coord_point(static_cast<const P*>(points.pointer())[index]);
        } else {
            return coord_point(helpers::progmem_load<P>(points + index_t(index) * index_t(sizeof(P))));
        }
    }

   public:
    /// @brief The element type: a point.
    using value_type = coord_point;
    /// @brief The type of sizes and indexes.
    using size_type = size_t;
    /// @brief Signed distance between iterators.
    using difference_type = index_diff_t;
    /// @brief What a point is returned as: a value.
    using reference = coord_point;
    /// @brief The iterator type. The path must outlive its iterators.
    using iterator = index_iterator<point_at>;
    /// @brief The same: it's read-only.
    using const_iterator = iterator;
    /// @brief An empty path.
    constexpr coord_path() : m_points(), m_size(0), m_read(nullptr) {}
    /// @brief A view of a path.
    /// @param path the path (its points must outlive this)
    template <typename PointT, memory_space Space>
    coord_path(const basic_path<PointT, Space>& path) : m_points(address(path)), m_size(path.size()), m_read(&read<PointT, Space>) {}
    /// @brief A view of an array of points.
    /// @param points the points (they must outlive this)
    template <typename T, size_t N>
    coord_path(const pointx<T> (&points)[N]) : m_points(static_cast<const void*>(points)), m_size(N), m_read(&read<const pointx<T>, memory_space::ram>) {}
    /// @brief How many points there are.
    /// @return the number of points
    constexpr size_t size() const { return m_size; }
    /// @brief One point.
    /// @param index which point (below size())
    /// @return the point
    coord_point operator[](size_t index) const { return m_read(m_points, index); }
    /// @brief True if there are no points.
    /// @return true if there are no points
    constexpr bool empty() const { return m_size == 0; }
    /// @brief The first point. There has to be one.
    /// @return the first point
    coord_point front() const { return (*this)[0]; }
    /// @brief The last point. There has to be one.
    /// @return the last point
    coord_point back() const { return (*this)[m_size - 1]; }
    /// @brief The first point.
    /// @return an iterator at the first point
    iterator begin() const { return iterator(point_at{this}, 0); }
    /// @brief One past the last point.
    /// @return an iterator one past the last point
    iterator end() const { return iterator(point_at{this}, m_size); }
    /// @brief The first point.
    /// @return an iterator at the first point
    iterator cbegin() const { return begin(); }
    /// @brief One past the last point.
    /// @return an iterator one past the last point
    iterator cend() const { return end(); }
    /// @brief The points' extent.
    /// @param out_bounds receives the smallest rectangle around the points
    /// @return false when there are none
    bool bounds(coord_rect* out_bounds) const {
        if (m_size == 0) return false;
        coord_point p = (*this)[0];
        coord_rect r(p.x, p.y, p.x, p.y);
        for (size_t i = 1; i < m_size; ++i) {
            p = (*this)[i];
            if (p.x.raw < r.x1.raw) r.x1 = p.x;
            if (p.x.raw > r.x2.raw) r.x2 = p.x;
            if (p.y.raw < r.y1.raw) r.y1 = p.y;
            if (p.y.raw > r.y2.raw) r.y2 = p.y;
        }
        *out_bounds = r;
        return true;
    }
};

namespace helpers {
template <typename T>
struct path_traits {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool path_traits_v = path_traits<T>::value;
template <typename PointT, memory_space Space>
struct path_traits<basic_path<PointT, Space>> {
    static constexpr bool value = true;
};
template <>
struct path_traits<coord_path> {
    static constexpr bool value = true;
};
template <typename T, size_t N>
struct path_traits<pointx<T>[N]> {
    static constexpr bool value = true;
};
// a path or an array of points (which the draws take as a polygon or a polyline)
template <typename T>
constexpr bool is_path_v = path_traits_v<T>;

// a path of any coordinate type, read as whole pixels
template <typename Path>
struct pixel_path final {
    const Path& path;
    size_t size() const { return path.size(); }
    bool empty() const { return path.size() == 0; }
    spoint16 operator[](size_t index) const { return pixel_point(path[index]); }
    srect16 bounds() const {
        if (empty()) return srect16(0, 0, 0, 0);
        const spoint16 first = (*this)[0];
        srect16 r(first.x, first.y, first.x, first.y);
        for (size_t i = 1; i < size(); ++i) {
            const spoint16 p = (*this)[i];
            if (p.x < r.x1) r.x1 = p.x;
            if (p.x > r.x2) r.x2 = p.x;
            if (p.y < r.y1) r.y1 = p.y;
            if (p.y > r.y2) r.y2 = p.y;
        }
        return r;
    }
};
// gives draw a path whose points are spoint16: the path itself when they are already
template <typename PointT, memory_space Space, typename Draw>
gfx_result with_pixel_path(const basic_path<PointT, Space>& path, const Draw& draw) {
    if constexpr (is_same_v<remove_const_t<PointT>, spoint16>) return draw(basic_path<const spoint16, Space>(path));
    else return draw(pixel_path<basic_path<PointT, Space>>{path});
}
template <typename Draw>
gfx_result with_pixel_path(const coord_path& path, const Draw& draw) {
    return draw(pixel_path<coord_path>{path});
}
template <typename T, size_t N, typename Draw>
gfx_result with_pixel_path(const pointx<T> (&points)[N], const Draw& draw) {
    return with_pixel_path(const_pathx<T>(points), draw);
}
}  // namespace helpers

// The constants for gfx's coordinate types, specialized so clang folds them
// in constant expressions too (see pointx).
template <>
inline constexpr pointx<int16_t> pointx<int16_t>::min_{helpers::pos_limits<int16_t>::min, helpers::pos_limits<int16_t>::min};
template <>
inline constexpr pointx<int16_t> pointx<int16_t>::zero{int16_t(0), int16_t(0)};
template <>
inline constexpr pointx<int16_t> pointx<int16_t>::max_{helpers::pos_limits<int16_t>::max, helpers::pos_limits<int16_t>::max};
template <>
inline constexpr sizex<int16_t> sizex<int16_t>::min_{helpers::pos_limits<int16_t>::min, helpers::pos_limits<int16_t>::min};
template <>
inline constexpr sizex<int16_t> sizex<int16_t>::zero{int16_t(0), int16_t(0)};
template <>
inline constexpr sizex<int16_t> sizex<int16_t>::max_{helpers::pos_limits<int16_t>::max, helpers::pos_limits<int16_t>::max};
template <>
inline constexpr pointx<uint16_t> pointx<uint16_t>::min_{helpers::pos_limits<uint16_t>::min, helpers::pos_limits<uint16_t>::min};
template <>
inline constexpr pointx<uint16_t> pointx<uint16_t>::zero{uint16_t(0), uint16_t(0)};
template <>
inline constexpr pointx<uint16_t> pointx<uint16_t>::max_{helpers::pos_limits<uint16_t>::max, helpers::pos_limits<uint16_t>::max};
template <>
inline constexpr sizex<uint16_t> sizex<uint16_t>::min_{helpers::pos_limits<uint16_t>::min, helpers::pos_limits<uint16_t>::min};
template <>
inline constexpr sizex<uint16_t> sizex<uint16_t>::zero{uint16_t(0), uint16_t(0)};
template <>
inline constexpr sizex<uint16_t> sizex<uint16_t>::max_{helpers::pos_limits<uint16_t>::max, helpers::pos_limits<uint16_t>::max};
template <>
inline constexpr pointx<int32_t> pointx<int32_t>::min_{helpers::pos_limits<int32_t>::min, helpers::pos_limits<int32_t>::min};
template <>
inline constexpr pointx<int32_t> pointx<int32_t>::zero{int32_t(0), int32_t(0)};
template <>
inline constexpr pointx<int32_t> pointx<int32_t>::max_{helpers::pos_limits<int32_t>::max, helpers::pos_limits<int32_t>::max};
template <>
inline constexpr sizex<int32_t> sizex<int32_t>::min_{helpers::pos_limits<int32_t>::min, helpers::pos_limits<int32_t>::min};
template <>
inline constexpr sizex<int32_t> sizex<int32_t>::zero{int32_t(0), int32_t(0)};
template <>
inline constexpr sizex<int32_t> sizex<int32_t>::max_{helpers::pos_limits<int32_t>::max, helpers::pos_limits<int32_t>::max};
template <>
inline constexpr pointx<uint32_t> pointx<uint32_t>::min_{helpers::pos_limits<uint32_t>::min, helpers::pos_limits<uint32_t>::min};
template <>
inline constexpr pointx<uint32_t> pointx<uint32_t>::zero{uint32_t(0), uint32_t(0)};
template <>
inline constexpr pointx<uint32_t> pointx<uint32_t>::max_{helpers::pos_limits<uint32_t>::max, helpers::pos_limits<uint32_t>::max};
template <>
inline constexpr sizex<uint32_t> sizex<uint32_t>::min_{helpers::pos_limits<uint32_t>::min, helpers::pos_limits<uint32_t>::min};
template <>
inline constexpr sizex<uint32_t> sizex<uint32_t>::zero{uint32_t(0), uint32_t(0)};
template <>
inline constexpr sizex<uint32_t> sizex<uint32_t>::max_{helpers::pos_limits<uint32_t>::max, helpers::pos_limits<uint32_t>::max};
#ifndef GFX_NO_FLOATING_POINT
template <>
inline constexpr pointx<float> pointx<float>::min_{helpers::pos_limits<float>::min, helpers::pos_limits<float>::min};
template <>
inline constexpr pointx<float> pointx<float>::zero{float(0), float(0)};
template <>
inline constexpr pointx<float> pointx<float>::max_{helpers::pos_limits<float>::max, helpers::pos_limits<float>::max};
template <>
inline constexpr sizex<float> sizex<float>::min_{helpers::pos_limits<float>::min, helpers::pos_limits<float>::min};
template <>
inline constexpr sizex<float> sizex<float>::zero{float(0), float(0)};
template <>
inline constexpr sizex<float> sizex<float>::max_{helpers::pos_limits<float>::max, helpers::pos_limits<float>::max};
#endif
/// @endcond

}  // namespace gfx
#endif
