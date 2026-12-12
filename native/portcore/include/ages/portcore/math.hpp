// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// FMath (the subset the ported code uses) and TNumericLimits.
// Determinism: float sin/cos/atan2 go through ages::dmath; sqrt is IEEE; double
// transcendentals use libm (docs/systems/geom/parallel-sites.md).
#ifndef AGES_PORTCORE_MATH_HPP
#define AGES_PORTCORE_MATH_HPP

#include <math.h>

#include "ages/core/dmath.hpp"
#include "ages/portcore/templates.hpp"

template <class T>
struct TNumericLimits;
#define AGES_NUMERIC_LIMITS(T, MinV, MaxV, LowestV)       \
    template <>                                           \
    struct TNumericLimits<T> {                            \
        static constexpr T Min() { return MinV; }         \
        static constexpr T Max() { return MaxV; }         \
        static constexpr T Lowest() { return LowestV; }   \
    };
AGES_NUMERIC_LIMITS(uint8, 0, UINT8_MAX, 0)
AGES_NUMERIC_LIMITS(uint16, 0, UINT16_MAX, 0)
AGES_NUMERIC_LIMITS(uint32, 0u, UINT32_MAX, 0u)
AGES_NUMERIC_LIMITS(unsigned long, 0ul, ULONG_MAX, 0ul)
AGES_NUMERIC_LIMITS(unsigned long long, 0ull, ULLONG_MAX, 0ull)
AGES_NUMERIC_LIMITS(int8, INT8_MIN, INT8_MAX, INT8_MIN)
AGES_NUMERIC_LIMITS(int16, INT16_MIN, INT16_MAX, INT16_MIN)
AGES_NUMERIC_LIMITS(int32, INT32_MIN, INT32_MAX, INT32_MIN)
AGES_NUMERIC_LIMITS(long, LONG_MIN, LONG_MAX, LONG_MIN)
AGES_NUMERIC_LIMITS(long long, LLONG_MIN, LLONG_MAX, LLONG_MIN)
AGES_NUMERIC_LIMITS(float, FLT_MIN, FLT_MAX, -FLT_MAX)
AGES_NUMERIC_LIMITS(double, DBL_MIN, DBL_MAX, -DBL_MAX)
#undef AGES_NUMERIC_LIMITS

struct FMath {
    template <class T>
    static constexpr T Max(const T A, const T B) { return (A < B) ? B : A; }
    template <class T>
    static constexpr T Min(const T A, const T B) { return (A < B) ? A : B; }
    // Mixed argument types resolve to their common type.
    template <class T, class U, std::enable_if_t<!std::is_same_v<T, U>, int> = 0>
    static constexpr std::common_type_t<T, U> Max(const T A, const U B)
    {
        typedef std::common_type_t<T, U> R;
        return Max<R>((R)A, (R)B);
    }
    template <class T, class U, std::enable_if_t<!std::is_same_v<T, U>, int> = 0>
    static constexpr std::common_type_t<T, U> Min(const T A, const U B)
    {
        typedef std::common_type_t<T, U> R;
        return Min<R>((R)A, (R)B);
    }
    template <class T>
    static constexpr T Max3(const T A, const T B, const T C) { return Max(Max(A, B), C); }
    template <class T>
    static constexpr T Min3(const T A, const T B, const T C) { return Min(Min(A, B), C); }
    template <class T>
    static int32 Max3Index(const T A, const T B, const T C)
    {
        return (A > B) ? ((A > C) ? 0 : 2) : ((B > C) ? 1 : 2);
    }
    template <class T>
    static int32 Min3Index(const T A, const T B, const T C)
    {
        return (A < B) ? ((A < C) ? 0 : 2) : ((B < C) ? 1 : 2);
    }
    template <class T>
    static constexpr T Abs(const T A)
    {
        if constexpr (std::is_same_v<T, float>) return __builtin_fabsf(A);
        else if constexpr (std::is_same_v<T, double>) return __builtin_fabs(A);
        else return (A < (T)0) ? (T)-A : A;
    }
    template <class T>
    static constexpr T Sign(const T A) { return (A > (T)0) ? (T)1 : ((A < (T)0) ? (T)-1 : (T)0); }
    template <class T>
    static constexpr T Clamp(const T X, const T Lo, const T Hi) { return (X < Lo) ? Lo : (X < Hi) ? X : Hi; }
    // Mixed argument types resolve to their common type.
    template <class T, class U, class V,
              std::enable_if_t<!(std::is_same_v<T, U> && std::is_same_v<U, V>), int> = 0>
    static constexpr std::common_type_t<T, U, V> Clamp(const T X, const U Lo, const V Hi)
    {
        typedef std::common_type_t<T, U, V> R;
        return Clamp<R>((R)X, (R)Lo, (R)Hi);
    }
    // Parameter t where origin + t * direction meets the plane dot(n, p) = w.
    template <class Vec, class Plane>
    static auto RayPlaneIntersectionParam(const Vec& O, const Vec& D, const Plane& P)
    {
        return (P.W - (P.X * O.X + P.Y * O.Y + P.Z * O.Z)) / (P.X * D.X + P.Y * D.Y + P.Z * D.Z);
    }
    template <class T, class U>
    static constexpr auto Lerp(const T& A, const T& B, const U& Alpha) -> T { return (T)(A + Alpha * (B - A)); }
    template <class T>
    static constexpr T Square(const T A) { return A * A; }
    template <class T>
    static constexpr T Cube(const T A) { return A * A * A; }

    static bool IsNearlyZero(float V, float Tol = UE_SMALL_NUMBER) { return Abs(V) <= Tol; }
    static bool IsNearlyZero(double V, double Tol = UE_DOUBLE_SMALL_NUMBER) { return Abs(V) <= Tol; }
    static bool IsNearlyEqual(float A, float B, float Tol = UE_SMALL_NUMBER) { return Abs(A - B) <= Tol; }
    static bool IsNearlyEqual(double A, double B, double Tol = UE_DOUBLE_SMALL_NUMBER) { return Abs(A - B) <= Tol; }
    static bool IsFinite(float A) { return __builtin_isfinite(A); }
    static bool IsFinite(double A) { return __builtin_isfinite(A); }
    static bool IsNaN(float A) { return __builtin_isnan(A); }
    static bool IsNaN(double A) { return __builtin_isnan(A); }
    static bool IsNegativeFloat(float A) { return __builtin_signbit(A) != 0; }
    static bool IsNegativeDouble(double A) { return __builtin_signbit(A) != 0; }

    static float Sqrt(float V) { return __builtin_sqrtf(V); }
    static double Sqrt(double V) { return __builtin_sqrt(V); }
    static float Sqrt(int32 V) { return __builtin_sqrtf((float)V); }
    static float InvSqrt(float V) { return 1.0f / __builtin_sqrtf(V); }
    static double InvSqrt(double V) { return 1.0 / __builtin_sqrt(V); }

    static float Sin(float V) { return ages::dmath::sin(V); }
    static double Sin(double V) { return ::sin(V); }
    static float Cos(float V) { return ages::dmath::cos(V); }
    static double Cos(double V) { return ::cos(V); }
    static void SinCos(float* S, float* C, float V) { ages::dmath::sincos(V, S, C); }
    static void SinCos(double* S, double* C, double V) { *S = ::sin(V); *C = ::cos(V); }
    static float Tan(float V) { return ::tanf(V); }
    static double Tan(double V) { return ::tan(V); }
    static float Asin(float V) { return ::asinf(V < -1.f ? -1.f : (V < 1.f ? V : 1.f)); }
    static double Asin(double V) { return ::asin(V < -1.0 ? -1.0 : (V < 1.0 ? V : 1.0)); }
    static float Acos(float V) { return ::acosf(V < -1.f ? -1.f : (V < 1.f ? V : 1.f)); }
    static double Acos(double V) { return ::acos(V < -1.0 ? -1.0 : (V < 1.0 ? V : 1.0)); }
    static float Atan(float V) { return ::atanf(V); }
    static double Atan(double V) { return ::atan(V); }
    static float Atan2(float Y, float X) { return ages::dmath::atan2(Y, X); }
    static double Atan2(double Y, double X) { return ::atan2(Y, X); }

    static float Exp(float V) { return ::expf(V); }
    static double Exp(double V) { return ::exp(V); }
    static float Loge(float V) { return ::logf(V); }
    static double Loge(double V) { return ::log(V); }
    static float Log2(float V) { return ::log2f(V); }
    static double Log2(double V) { return ::log2(V); }
    static float Pow(float A, float B) { return ::powf(A, B); }
    static double Pow(double A, double B) { return ::pow(A, B); }
    static float Fmod(float X, float Y)
    {
        return Abs(Y) <= UE_SMALL_NUMBER ? 0.0f : ::fmodf(X, Y);
    }
    static double Fmod(double X, double Y)
    {
        return Abs(Y) <= UE_DOUBLE_SMALL_NUMBER ? 0.0 : ::fmod(X, Y);
    }

    static float FloorToFloat(float V) { return __builtin_floorf(V); }
    static double FloorToDouble(double V) { return __builtin_floor(V); }
    static float Floor(float V) { return __builtin_floorf(V); }
    static double Floor(double V) { return __builtin_floor(V); }
    static float Ceil(float V) { return __builtin_ceilf(V); }
    static double Ceil(double V) { return __builtin_ceil(V); }
    static float CeilToFloat(float V) { return __builtin_ceilf(V); }
    static double CeilToDouble(double V) { return __builtin_ceil(V); }
    static int32 TruncToInt32(float V) { return (int32)V; }
    static int32 TruncToInt32(double V) { return (int32)V; }
    static int32 TruncToInt(float V) { return (int32)V; }
    static int32 TruncToInt(double V) { return (int32)V; }
    static int32 FloorToInt32(float V) { return (int32)__builtin_floorf(V); }
    static int32 FloorToInt32(double V) { return (int32)__builtin_floor(V); }
    static int32 FloorToInt(float V) { return FloorToInt32(V); }
    static int32 FloorToInt(double V) { return FloorToInt32(V); }
    static int32 CeilToInt32(float V) { return (int32)__builtin_ceilf(V); }
    static int32 CeilToInt32(double V) { return (int32)__builtin_ceil(V); }
    static int32 CeilToInt(float V) { return CeilToInt32(V); }
    static int32 CeilToInt(double V) { return CeilToInt32(V); }
    static int32 RoundToInt32(float V) { return FloorToInt32(V + 0.5f); }
    static int32 RoundToInt32(double V) { return FloorToInt32(V + 0.5); }
    static int32 RoundToInt(float V) { return RoundToInt32(V); }
    static int32 RoundToInt(double V) { return RoundToInt32(V); }
    static float RoundToFloat(float V) { return __builtin_floorf(V + 0.5f); }
    static double RoundToDouble(double V) { return __builtin_floor(V + 0.5); }

    template <class T>
    static constexpr T DivideAndRoundUp(T Dividend, T Divisor) { return (Dividend + Divisor - 1) / Divisor; }
    template <class T>
    static constexpr T DivideAndRoundDown(T Dividend, T Divisor) { return Dividend / Divisor; }
    template <class T>
    static auto RadiansToDegrees(const T& R) -> T { return R * (T)(180.0 / UE_DOUBLE_PI); }
    template <class T>
    static auto DegreesToRadians(const T& D) -> T { return D * (T)(UE_DOUBLE_PI / 180.0); }
    static uint32 RoundUpToPowerOfTwo(uint32 V)
    {
        if (V <= 1) return 1;
        return 1u << (32 - __builtin_clz(V - 1));
    }
    static uint32 FloorLog2(uint32 V) { return V ? 31u - (uint32)__builtin_clz(V) : 0u; }
    static int32 CountBits(uint64 V) { return __builtin_popcountll(V); }
    static uint32 CountTrailingZeros(uint32 V) { return V ? (uint32)__builtin_ctz(V) : 32u; }
};

typedef FMath FGenericPlatformMath;
typedef FMath FPlatformMath;

#endif
