// As much of the Metal Shading Language as styleKernels.metal and stylitKernels.metal use, in C++ for the CPU and for
// CUDA. Without instructions of one processor, so that it is the same everywhere. For styleKernelsAsCpp.h alone.
#pragma once

// NVRTC has no headers of the C++ library, and declares CUDA's functions by itself.
#ifndef __CUDACC_RTC__
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#endif

#ifdef _MSC_VER
// A suffix without an underscore is the standard library's. Metal writes numbers as 0.5h.
#pragma warning(disable : 4455)
#elif defined(__clang__)
#pragma clang diagnostic ignored "-Wuser-defined-literals"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#endif

#ifdef __CUDACC_RTC__
#undef INFINITY
#define INFINITY __int_as_float(0x7f800000)
#elif !defined(INFINITY)
#define INFINITY (std::numeric_limits<float>::infinity())
#endif
#define M_PI_F 3.14159265358979323846f

namespace usdcc_npr {
namespace kernels {

using uint = unsigned int;
#ifdef __CUDACC_RTC__
using atomic_uint = uint;
enum memory_order
{
    memory_order_relaxed
};
inline void atomic_fetch_add_explicit(atomic_uint* value, uint more, memory_order) { atomicAdd(value, more); }
#else
using atomic_uint = std::atomic<uint32_t>;
using std::memory_order_relaxed;
static_assert(sizeof(atomic_uint) == 4);

inline void atomic_fetch_add_explicit(atomic_uint* value, uint more, std::memory_order order)
{
    value->fetch_add(more, order);
}
#endif

template <class To, class From>
inline To as_type(From from)
{
    static_assert(sizeof(To) == sizeof(From));
    To to;
    memcpy(&to, &from, sizeof(to));
    return to;
}

// The float next to a number with 11 binary digits, as many as 16 bits have. By Dekker's way to split a number, which
// is faster than to go to 16 bits and back, and the same on each processor. Numbers below 2^-14 stay more exact than
// with 16 bits, and there is no largest one.
inline float roundToHalf(float value)
{
    const float scaled = value * 8193.0f;
    const float excess = scaled - value;
    const float rounded = scaled - excess;
    return ::fabsf(value) < 1e30f ? rounded : value;
}

struct half
{
    float value;
    half() = default;
    explicit half(float v) : value(roundToHalf(v)) {}
    operator float() const { return value; }
    // Of a number that is rounded already.
    static half of(float v)
    {
        half made;
        made.value = v;
        return made;
    }
};
inline half operator""h(long double value) { return half(float(value)); }
inline half operator*(half a, half b) { return half(a.value * b.value); }

// Some of the parts of a vector, in another order: the I-th ones of its memory.
template <class Vector, int Size, int... I>
struct Parts
{
    float of[Size];
    operator Vector() const { return Vector(Vector::part(of[I])...); }
};

struct float2;
struct float3;
struct float4;
struct half3;
struct half4;
struct uint2;

struct int2
{
    int x, y;
    int2() = default;
    int2(int a, int b) : x(a), y(b) {}
    explicit int2(uint2 v);
    explicit int2(float2 v);
};
struct uint2
{
    uint x, y;
    uint2() = default;
    uint2(uint a, uint b) : x(a), y(b) {}
};
struct uint4
{
    uint x, y, z, w;
};
struct float2
{
    union
    {
        struct
        {
            float x, y;
        };
        Parts<float3, 2, 0, 1, 0> xyx;
    };
    float2() = default;
    static float part(float v) { return v; }
    float2(float a, float b) : x(a), y(b) {}
    explicit float2(float a) : x(a), y(a) {}
    explicit float2(int2 v) : x(float(v.x)), y(float(v.y)) {}
    explicit float2(uint2 v) : x(float(v.x)), y(float(v.y)) {}
};
struct float3
{
    union
    {
        struct
        {
            float x, y, z;
        };
        struct
        {
            float r, g, b;
        };
        Parts<float3, 3, 0, 1, 2> xyz;
        Parts<float3, 3, 0, 1, 2> rgb;
        Parts<float3, 3, 1, 2, 0> yzx;
        Parts<float2, 3, 0, 1> xy;
        Parts<float2, 3, 1, 2> yz;
    };
    float3() = default;
    static float part(float v) { return v; }
    float3(float a, float b_, float c) : x(a), y(b_), z(c) {}
    explicit float3(float a) : x(a), y(a), z(a) {}
    float3(float2 v, float c) : x(v.x), y(v.y), z(c) {}
    float3(float a, float2 v) : x(a), y(v.x), z(v.y) {}
    explicit float3(half3 v);
};
struct float4
{
    union
    {
        struct
        {
            float x, y, z, w;
        };
        struct
        {
            float r, g, b, a;
        };
        Parts<float3, 4, 0, 1, 2> xyz;
        Parts<float3, 4, 0, 1, 2> rgb;
        Parts<float2, 4, 0, 1> xy;
    };
    float4() = default;
    float4(float p, float q, float s, float t) : x(p), y(q), z(s), w(t) {}
    explicit float4(float p) : x(p), y(p), z(p), w(p) {}
    float4(float3 v, float t) : x(v.x), y(v.y), z(v.z), w(t) {}
    explicit float4(half4 v);
};
// Their parts are floats that are rounded already: not every compiler wants a class with a constructor in a union.
struct half3
{
    float x, y, z;
    half3() = default;
    half3(half a, half b, half c) : x(a), y(b), z(c) {}
    explicit half3(half a) : x(a), y(a), z(a) {}
    explicit half3(float3 v) : half3(half(v.x), half(v.y), half(v.z)) {}
    static half part(float v) { return half::of(v); }
};
struct half4
{
    union
    {
        struct
        {
            float x, y, z, w;
        };
        struct
        {
            float r, g, b, a;
        };
        Parts<half3, 4, 0, 1, 2> xyz;
        Parts<half3, 4, 0, 1, 2> rgb;
    };
    half4() = default;
    half4(half p, half q, half s, half t) : x(p), y(q), z(s), w(t) {}
    explicit half4(half p) : x(p), y(p), z(p), w(p) {}
    half4(half3 v, half t) : x(v.x), y(v.y), z(v.z), w(t) {}
    explicit half4(float4 v) : half4(half(v.x), half(v.y), half(v.z), half(v.w)) {}
};
// As the program that says what the kernels do gives them out.
static_assert(sizeof(half4) == 16 && sizeof(float4) == 16 && sizeof(uint2) == 8 && sizeof(uint4) == 16);

inline int2::int2(uint2 v) : x(int(v.x)), y(int(v.y)) {}
inline int2::int2(float2 v) : x(int(v.x)), y(int(v.y)) {}
inline float3::float3(half3 v) : x(v.x), y(v.y), z(v.z) {}
inline float4::float4(half4 v) : x(v.x), y(v.y), z(v.z), w(v.w) {}

inline int2 operator+(int2 a, int2 b) { return {a.x + b.x, a.y + b.y}; }
inline int2 operator-(int2 a, int2 b) { return {a.x - b.x, a.y - b.y}; }

#define USDCC_NPR_OPERATOR(o)                                                                                          \
    inline float2 operator o(float2 a, float2 b) { return {a.x o b.x, a.y o b.y}; }                                    \
    inline float2 operator o(float2 a, float b) { return {a.x o b, a.y o b}; }                                         \
    inline float2 operator o(float a, float2 b) { return {a o b.x, a o b.y}; }                                         \
    inline float3 operator o(float3 a, float3 b) { return {a.x o b.x, a.y o b.y, a.z o b.z}; }                         \
    inline float3 operator o(float3 a, float b) { return {a.x o b, a.y o b, a.z o b}; }                                \
    inline float3 operator o(float a, float3 b) { return {a o b.x, a o b.y, a o b.z}; }                                \
    inline float4 operator o(float4 a, float4 b) { return {a.x o b.x, a.y o b.y, a.z o b.z, a.w o b.w}; }              \
    inline float4 operator o(float4 a, float b) { return {a.x o b, a.y o b, a.z o b, a.w o b}; }                       \
    inline float2& operator o##=(float2& a, float2 b) { return a = a o b; }                                            \
    inline float3& operator o##=(float3& a, float3 b) { return a = a o b; }                                            \
    inline float3& operator o##=(float3& a, float b) { return a = a o b; }                                             \
    inline float4& operator o##=(float4& a, float4 b) { return a = a o b; }
USDCC_NPR_OPERATOR(+)
USDCC_NPR_OPERATOR(-)
USDCC_NPR_OPERATOR(*)
USDCC_NPR_OPERATOR(/)
#undef USDCC_NPR_OPERATOR
inline float3 operator-(float3 a) { return {-a.x, -a.y, -a.z}; }

inline half4 operator-(half4 a, half4 b)
{
    return {half(a.x - b.x), half(a.y - b.y), half(a.z - b.z), half(a.w - b.w)};
}
inline half4& operator+=(half4& a, half4 b)
{
    return a = {half(a.x + b.x), half(a.y + b.y), half(a.z + b.z), half(a.w + b.w)};
}
inline half3 operator-(half3 a, half3 b) { return {half(a.x - b.x), half(a.y - b.y), half(a.z - b.z)}; }
inline half3& operator+=(half3& a, half3 b) { return a = {half(a.x + b.x), half(a.y + b.y), half(a.z + b.z)}; }
inline half3 operator*(half3 a, half3 b) { return {half(a.x * b.x), half(a.y * b.y), half(a.z * b.z)}; }
inline half3 operator*(half3 a, half b) { return {half(a.x * b.value), half(a.y * b.value), half(a.z * b.value)}; }

inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline int min(int a, int b) { return a < b ? a : b; }
inline int max(int a, int b) { return a > b ? a : b; }
inline uint min(uint a, uint b) { return a < b ? a : b; }
inline uint max(uint a, uint b) { return a > b ? a : b; }
inline float clamp(float v, float a, float b) { return min(max(v, a), b); }
inline int clamp(int v, int a, int b) { return min(max(v, a), b); }

inline float abs(float v) { return ::fabsf(v); }
inline float sqrt(float v) { return ::sqrtf(v); }
inline float floor(float v) { return ::floorf(v); }
inline float ceil(float v) { return ::ceilf(v); }
inline float round(float v) { return ::roundf(v); }
inline float sin(float v) { return ::sinf(v); }
inline float cos(float v) { return ::cosf(v); }
inline float atan2(float y, float x) { return ::atan2f(y, x); }
inline float exp(float v) { return ::expf(v); }
inline float pow(float a, float b) { return ::powf(a, b); }
inline float sign(float v) { return v > 0.0f ? 1.0f : v < 0.0f ? -1.0f : 0.0f; }
inline float fract(float v) { return min(v - ::floorf(v), 0.99999994f); }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
// Also for a larger edge first, which the kernels use to turn it around.
inline float smoothstep(float a, float b, float v)
{
    const float t = clamp((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float2 floor(float2 v) { return {floor(v.x), floor(v.y)}; }
inline float2 round(float2 v) { return {round(v.x), round(v.y)}; }
inline float2 fract(float2 v) { return {fract(v.x), fract(v.y)}; }
inline float2 mix(float2 a, float2 b, float t) { return a + (b - a) * t; }
inline float dot(float2 a, float2 b) { return a.x * b.x + a.y * b.y; }
inline float length(float2 v) { return ::sqrtf(dot(v, v)); }
inline float2 normalize(float2 v) { return v / length(v); }

inline float3 min(float3 a, float3 b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
inline float3 max(float3 a, float3 b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
inline float3 max(float3 a, float b) { return {max(a.x, b), max(a.y, b), max(a.z, b)}; }
inline float3 clamp(float3 v, float a, float b) { return {clamp(v.x, a, b), clamp(v.y, a, b), clamp(v.z, a, b)}; }
inline float3 abs(float3 v) { return {abs(v.x), abs(v.y), abs(v.z)}; }
inline float3 floor(float3 v) { return {floor(v.x), floor(v.y), floor(v.z)}; }
inline float3 fract(float3 v) { return {fract(v.x), fract(v.y), fract(v.z)}; }
inline float3 mix(float3 a, float3 b, float t) { return a + (b - a) * t; }
inline float3 mix(float3 a, float3 b, float3 t) { return a + (b - a) * t; }
inline float dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(float3 v) { return ::sqrtf(dot(v, v)); }
inline float3 normalize(float3 v) { return v / length(v); }

inline float4 mix(float4 a, float4 b, float t) { return a + (b - a) * t; }
inline float dot(float4 a, float4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

namespace fast {
inline float exp(float v) { return ::expf(v); }
inline float powr(float a, float b) { return ::powf(a, b); }
inline float3 powr(float3 a, float3 b) { return {::powf(a.x, b.x), ::powf(a.y, b.y), ::powf(a.z, b.z)}; }
}  // namespace fast

}  // namespace kernels
}  // namespace usdcc_npr
