module;
#include <version>
import std;

namespace Star::simd {
// Raw lanes are for bitwise selection and fixed-layout XY pairs only. Never
// assume that a standard SIMD value or mask shares their representation.
using RawFloat4 = float __attribute__((vector_size(16)));
using Int4 = std::int32_t __attribute__((vector_size(16)));
#if defined(__SSE2__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
inline constexpr bool NATIVE_128 = true;
#else
inline constexpr bool NATIVE_128 = false;
#endif

#if defined(__cpp_lib_simd) && __cpp_lib_simd >= 202506L
inline constexpr bool STANDARD = true;
using Float4 = std::simd::vec<float, 4>;
inline Float4 load(std::span<float const, 4> values) {
    return Float4([&](auto lane) { return values[lane]; });
}
inline bool any(auto mask) {
    return std::simd::any_of(mask);
}
#else
inline constexpr bool STANDARD = false;
using Float4 = RawFloat4;
inline Float4 load(std::span<float const, 4> values) {
    Float4 lanes;
    std::memcpy(&lanes, values.data(), sizeof(lanes));
    return lanes;
}
inline bool any(auto mask) {
    return __builtin_reduce_or(mask);
}
#endif
}  // namespace Star::simd

export module star.simd;
export namespace Star::simd {
using ::Star::simd::Float4;
using ::Star::simd::Int4;
using ::Star::simd::NATIVE_128;
using ::Star::simd::RawFloat4;
using ::Star::simd::STANDARD;
using ::Star::simd::any;
using ::Star::simd::load;
}  // namespace Star::simd
