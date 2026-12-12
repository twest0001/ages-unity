// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The UE::Math value types the ported code uses: vectors, integer vectors,
// colours, quaternion, rotator, transform, plane, ray and boxes. Only members
// the closure needs. Quaternion and rotator follow Unreal's documented
// conventions (Hamilton product, q1*q2 applies q2 first; degrees).
#ifndef AGES_PORTCORE_VECTOR_HPP
#define AGES_PORTCORE_VECTOR_HPP

#include "ages/portcore/hash.hpp"
#include "ages/portcore/math.hpp"
#include "ages/portcore/string.hpp"

#define AGES_ARITH(U) std::enable_if_t<std::is_arithmetic_v<U>, int> = 0

namespace UE {
namespace Math {

template <class T>
struct TVector2;
template <class T>
struct TVector4;
template <class T>
struct TQuat;
template <class T>
struct TRotator;

template <class T>
struct TVector {
    typedef T FReal;
    T X, Y, Z;

    TVector() : X(0), Y(0), Z(0) {}  // zero-initialised (Unreal leaves it undefined)
    explicit constexpr TVector(T v) : X(v), Y(v), Z(v) {}
    constexpr TVector(T x, T y, T z) : X(x), Y(y), Z(z) {}
    explicit TVector(EForceInit) : X(0), Y(0), Z(0) {}
    template <class U>
    constexpr explicit TVector(const TVector<U>& v) : X((T)v.X), Y((T)v.Y), Z((T)v.Z) {}
    constexpr explicit TVector(const TVector2<T>& v, T z);
    constexpr explicit TVector(const TVector4<T>& v);

    bool IsUniform(T tol = T(1.e-4)) const
    {
        return FMath::Abs(X - Y) <= tol && FMath::Abs(X - Z) <= tol && FMath::Abs(Y - Z) <= tol;
    }

    static const TVector ZeroVector;
    static const TVector OneVector;
    static const TVector UpVector;
    static const TVector ForwardVector;
    static const TVector RightVector;
    static const TVector XAxisVector;
    static const TVector YAxisVector;
    static const TVector ZAxisVector;
    static constexpr TVector Zero() { return TVector(0, 0, 0); }
    static constexpr TVector One() { return TVector(1, 1, 1); }
    static constexpr TVector UnitX() { return TVector(1, 0, 0); }
    static constexpr TVector UnitY() { return TVector(0, 1, 0); }
    static constexpr TVector UnitZ() { return TVector(0, 0, 1); }
    static constexpr TVector XAxis() { return UnitX(); }
    static constexpr TVector YAxis() { return UnitY(); }
    static constexpr TVector ZAxis() { return UnitZ(); }

    T& operator[](int32 i) { checkSlow(i >= 0 && i < 3); return i == 0 ? X : (i == 1 ? Y : Z); }
    const T& operator[](int32 i) const { checkSlow(i >= 0 && i < 3); return i == 0 ? X : (i == 1 ? Y : Z); }
    T& Component(int32 i) { return (*this)[i]; }
    T Component(int32 i) const { return (*this)[i]; }

    TVector operator+(const TVector& v) const { return TVector(X + v.X, Y + v.Y, Z + v.Z); }
    TVector operator-(const TVector& v) const { return TVector(X - v.X, Y - v.Y, Z - v.Z); }
    TVector operator*(const TVector& v) const { return TVector(X * v.X, Y * v.Y, Z * v.Z); }
    TVector operator/(const TVector& v) const { return TVector(X / v.X, Y / v.Y, Z / v.Z); }
    template <class U, AGES_ARITH(U)>
    TVector operator+(U s) const { return TVector(X + (T)s, Y + (T)s, Z + (T)s); }
    template <class U, AGES_ARITH(U)>
    TVector operator-(U s) const { return TVector(X - (T)s, Y - (T)s, Z - (T)s); }
    template <class U, AGES_ARITH(U)>
    TVector operator*(U s) const { return TVector(X * (T)s, Y * (T)s, Z * (T)s); }
    template <class U, AGES_ARITH(U)>
    TVector operator/(U s) const
    {
        const T inv = T(1) / (T)s;
        return TVector(X * inv, Y * inv, Z * inv);
    }
    TVector operator-() const { return TVector(-X, -Y, -Z); }
    TVector& operator+=(const TVector& v) { X += v.X; Y += v.Y; Z += v.Z; return *this; }
    TVector& operator-=(const TVector& v) { X -= v.X; Y -= v.Y; Z -= v.Z; return *this; }
    TVector& operator*=(const TVector& v) { X *= v.X; Y *= v.Y; Z *= v.Z; return *this; }
    TVector& operator/=(const TVector& v) { X /= v.X; Y /= v.Y; Z /= v.Z; return *this; }
    template <class U, AGES_ARITH(U)>
    TVector& operator*=(U s) { X *= (T)s; Y *= (T)s; Z *= (T)s; return *this; }
    template <class U, AGES_ARITH(U)>
    TVector& operator/=(U s)
    {
        const T inv = T(1) / (T)s;
        X *= inv; Y *= inv; Z *= inv;
        return *this;
    }
    bool operator==(const TVector& v) const { return X == v.X && Y == v.Y && Z == v.Z; }
    bool operator!=(const TVector& v) const { return !(*this == v); }

    T Dot(const TVector& v) const { return X * v.X + Y * v.Y + Z * v.Z; }
    static T DotProduct(const TVector& a, const TVector& b) { return a.Dot(b); }
    TVector Cross(const TVector& v) const
    {
        return TVector(Y * v.Z - Z * v.Y, Z * v.X - X * v.Z, X * v.Y - Y * v.X);
    }
    static TVector CrossProduct(const TVector& a, const TVector& b) { return a.Cross(b); }
    T operator|(const TVector& v) const { return Dot(v); }
    TVector operator^(const TVector& v) const { return Cross(v); }

    T SquaredLength() const { return X * X + Y * Y + Z * Z; }
    T SizeSquared() const { return SquaredLength(); }
    T Length() const { return FMath::Sqrt(SquaredLength()); }
    T Size() const { return Length(); }
    static T DistSquared(const TVector& a, const TVector& b) { return (b - a).SquaredLength(); }
    static T Dist(const TVector& a, const TVector& b) { return FMath::Sqrt(DistSquared(a, b)); }
    static T Distance(const TVector& a, const TVector& b) { return Dist(a, b); }
    T DistanceSquared(const TVector& v) const { return DistSquared(*this, v); }

    bool Normalize(T tolerance = (T)UE_SMALL_NUMBER)
    {
        const T sq = SquaredLength();
        if (sq > tolerance) {
            const T s = FMath::InvSqrt(sq);
            X *= s; Y *= s; Z *= s;
            return true;
        }
        return false;
    }
    TVector GetSafeNormal(T tolerance = (T)UE_SMALL_NUMBER, const TVector& if_zero = TVector::Zero()) const
    {
        const T sq = SquaredLength();
        if (sq == T(1)) return *this;
        if (sq < tolerance) return if_zero;
        const T s = FMath::InvSqrt(sq);
        return TVector(X * s, Y * s, Z * s);
    }
    TVector GetUnsafeNormal() const
    {
        const T s = FMath::InvSqrt(SquaredLength());
        return TVector(X * s, Y * s, Z * s);
    }
    TVector GetUnsafeNormal3() const { return GetUnsafeNormal(); }
    TVector GetAbs() const { return TVector(FMath::Abs(X), FMath::Abs(Y), FMath::Abs(Z)); }
    TVector GetSignVector() const
    {
        return TVector(X >= 0 ? T(1) : T(-1), Y >= 0 ? T(1) : T(-1), Z >= 0 ? T(1) : T(-1));
    }
    T GetMax() const { return FMath::Max3(X, Y, Z); }
    T GetMin() const { return FMath::Min3(X, Y, Z); }
    T GetAbsMax() const { return FMath::Max3(FMath::Abs(X), FMath::Abs(Y), FMath::Abs(Z)); }
    T GetAbsMin() const { return FMath::Min3(FMath::Abs(X), FMath::Abs(Y), FMath::Abs(Z)); }
    TVector ComponentMin(const TVector& v) const { return TVector(FMath::Min(X, v.X), FMath::Min(Y, v.Y), FMath::Min(Z, v.Z)); }
    TVector ComponentMax(const TVector& v) const { return TVector(FMath::Max(X, v.X), FMath::Max(Y, v.Y), FMath::Max(Z, v.Z)); }
    static TVector Min(const TVector& a, const TVector& b) { return a.ComponentMin(b); }
    static TVector Max(const TVector& a, const TVector& b) { return a.ComponentMax(b); }
    bool IsZero() const { return X == 0 && Y == 0 && Z == 0; }
    bool IsNearlyZero(T tolerance = (T)UE_KINDA_SMALL_NUMBER) const
    {
        return FMath::Abs(X) <= tolerance && FMath::Abs(Y) <= tolerance && FMath::Abs(Z) <= tolerance;
    }
    bool IsNormalized() const { return FMath::Abs(T(1) - SquaredLength()) < T(0.01); }
    bool IsUnit(T tolerance = (T)UE_KINDA_SMALL_NUMBER) const { return FMath::Abs(T(1) - SquaredLength()) < tolerance; }
    bool Equals(const TVector& v, T tolerance = (T)UE_KINDA_SMALL_NUMBER) const
    {
        return FMath::Abs(X - v.X) <= tolerance && FMath::Abs(Y - v.Y) <= tolerance && FMath::Abs(Z - v.Z) <= tolerance;
    }
    bool ContainsNaN() const { return !FMath::IsFinite(X) || !FMath::IsFinite(Y) || !FMath::IsFinite(Z); }
    FString ToString() const { return FString::Printf("X=%f Y=%f Z=%f", (double)X, (double)Y, (double)Z); }
};

template <class U, class T, AGES_ARITH(U)>
inline TVector<T> operator*(U s, const TVector<T>& v)
{
    return TVector<T>(v.X * (T)s, v.Y * (T)s, v.Z * (T)s);
}
template <class T>
inline uint32 GetTypeHash(const TVector<T>& v)
{
    return HashCombine(HashCombine(::GetTypeHash(v.X), ::GetTypeHash(v.Y)), ::GetTypeHash(v.Z));
}
template <class T> const TVector<T> TVector<T>::ZeroVector = TVector<T>(0, 0, 0);
template <class T> const TVector<T> TVector<T>::OneVector = TVector<T>(1, 1, 1);
template <class T> const TVector<T> TVector<T>::UpVector = TVector<T>(0, 0, 1);
template <class T> const TVector<T> TVector<T>::ForwardVector = TVector<T>(1, 0, 0);
template <class T> const TVector<T> TVector<T>::RightVector = TVector<T>(0, 1, 0);
template <class T> const TVector<T> TVector<T>::XAxisVector = TVector<T>(1, 0, 0);
template <class T> const TVector<T> TVector<T>::YAxisVector = TVector<T>(0, 1, 0);
template <class T> const TVector<T> TVector<T>::ZAxisVector = TVector<T>(0, 0, 1);

template <class T>
struct TVector2 {
    typedef T FReal;
    T X, Y;

    TVector2() : X(0), Y(0) {}
    explicit constexpr TVector2(T v) : X(v), Y(v) {}
    constexpr TVector2(T x, T y) : X(x), Y(y) {}
    explicit TVector2(EForceInit) : X(0), Y(0) {}
    template <class U>
    constexpr explicit TVector2(const TVector2<U>& v) : X((T)v.X), Y((T)v.Y) {}
    explicit TVector2(const TVector<T>& v) : X(v.X), Y(v.Y) {}

    static const TVector2 ZeroVector;
    static const TVector2 UnitVector;
    static constexpr TVector2 Zero() { return TVector2(0, 0); }
    static constexpr TVector2 One() { return TVector2(1, 1); }
    static constexpr TVector2 UnitX() { return TVector2(1, 0); }
    static constexpr TVector2 UnitY() { return TVector2(0, 1); }

    T& operator[](int32 i) { checkSlow(i >= 0 && i < 2); return i == 0 ? X : Y; }
    const T& operator[](int32 i) const { checkSlow(i >= 0 && i < 2); return i == 0 ? X : Y; }

    TVector2 operator+(const TVector2& v) const { return TVector2(X + v.X, Y + v.Y); }
    TVector2 operator-(const TVector2& v) const { return TVector2(X - v.X, Y - v.Y); }
    TVector2 operator*(const TVector2& v) const { return TVector2(X * v.X, Y * v.Y); }
    TVector2 operator/(const TVector2& v) const { return TVector2(X / v.X, Y / v.Y); }
    template <class U, AGES_ARITH(U)>
    TVector2 operator+(U s) const { return TVector2(X + (T)s, Y + (T)s); }
    template <class U, AGES_ARITH(U)>
    TVector2 operator-(U s) const { return TVector2(X - (T)s, Y - (T)s); }
    template <class U, AGES_ARITH(U)>
    TVector2 operator*(U s) const { return TVector2(X * (T)s, Y * (T)s); }
    template <class U, AGES_ARITH(U)>
    TVector2 operator/(U s) const
    {
        const T inv = T(1) / (T)s;
        return TVector2(X * inv, Y * inv);
    }
    TVector2 operator-() const { return TVector2(-X, -Y); }
    TVector2& operator+=(const TVector2& v) { X += v.X; Y += v.Y; return *this; }
    TVector2& operator-=(const TVector2& v) { X -= v.X; Y -= v.Y; return *this; }
    TVector2& operator*=(const TVector2& v) { X *= v.X; Y *= v.Y; return *this; }
    template <class U, AGES_ARITH(U)>
    TVector2& operator*=(U s) { X *= (T)s; Y *= (T)s; return *this; }
    template <class U, AGES_ARITH(U)>
    TVector2& operator/=(U s)
    {
        const T inv = T(1) / (T)s;
        X *= inv; Y *= inv;
        return *this;
    }
    bool operator==(const TVector2& v) const { return X == v.X && Y == v.Y; }
    bool operator!=(const TVector2& v) const { return !(*this == v); }

    T Dot(const TVector2& v) const { return X * v.X + Y * v.Y; }
    static T DotProduct(const TVector2& a, const TVector2& b) { return a.Dot(b); }
    T operator|(const TVector2& v) const { return Dot(v); }
    T operator^(const TVector2& v) const { return X * v.Y - Y * v.X; }
    static T CrossProduct(const TVector2& a, const TVector2& b) { return a ^ b; }
    T SquaredLength() const { return X * X + Y * Y; }
    T SizeSquared() const { return SquaredLength(); }
    T Length() const { return FMath::Sqrt(SquaredLength()); }
    T Size() const { return Length(); }
    static T DistSquared(const TVector2& a, const TVector2& b) { return (b - a).SquaredLength(); }
    static T Distance(const TVector2& a, const TVector2& b) { return FMath::Sqrt(DistSquared(a, b)); }
    T DistanceSquared(const TVector2& v) const { return DistSquared(*this, v); }
    bool Normalize(T tolerance = (T)UE_SMALL_NUMBER)
    {
        const T sq = SquaredLength();
        if (sq > tolerance) {
            const T s = FMath::InvSqrt(sq);
            X *= s; Y *= s;
            return true;
        }
        X = Y = 0;
        return false;
    }
    TVector2 GetSafeNormal(T tolerance = (T)UE_SMALL_NUMBER) const
    {
        const T sq = SquaredLength();
        if (sq > tolerance) {
            const T s = FMath::InvSqrt(sq);
            return TVector2(X * s, Y * s);
        }
        return TVector2(0, 0);
    }
    TVector2 GetAbs() const { return TVector2(FMath::Abs(X), FMath::Abs(Y)); }
    T GetMax() const { return FMath::Max(X, Y); }
    T GetMin() const { return FMath::Min(X, Y); }
    T GetAbsMax() const { return FMath::Max(FMath::Abs(X), FMath::Abs(Y)); }
    static TVector2 Min(const TVector2& a, const TVector2& b) { return TVector2(FMath::Min(a.X, b.X), FMath::Min(a.Y, b.Y)); }
    static TVector2 Max(const TVector2& a, const TVector2& b) { return TVector2(FMath::Max(a.X, b.X), FMath::Max(a.Y, b.Y)); }
    bool IsZero() const { return X == 0 && Y == 0; }
    bool IsNearlyZero(T tolerance = (T)UE_KINDA_SMALL_NUMBER) const { return FMath::Abs(X) <= tolerance && FMath::Abs(Y) <= tolerance; }
    bool Equals(const TVector2& v, T tolerance = (T)UE_KINDA_SMALL_NUMBER) const
    {
        return FMath::Abs(X - v.X) <= tolerance && FMath::Abs(Y - v.Y) <= tolerance;
    }
    bool ContainsNaN() const { return !FMath::IsFinite(X) || !FMath::IsFinite(Y); }
    FString ToString() const { return FString::Printf("X=%f Y=%f", (double)X, (double)Y); }
};
template <class U, class T, AGES_ARITH(U)>
inline TVector2<T> operator*(U s, const TVector2<T>& v)
{
    return TVector2<T>(v.X * (T)s, v.Y * (T)s);
}
template <class T>
inline uint32 GetTypeHash(const TVector2<T>& v)
{
    return HashCombine(::GetTypeHash(v.X), ::GetTypeHash(v.Y));
}
template <class T> const TVector2<T> TVector2<T>::ZeroVector = TVector2<T>(0, 0);
template <class T> const TVector2<T> TVector2<T>::UnitVector = TVector2<T>(1, 1);

template <class T>
struct TVector4 {
    typedef T FReal;
    T X, Y, Z, W;

    TVector4() : X(0), Y(0), Z(0), W(1) {}
    constexpr TVector4(T x, T y, T z, T w) : X(x), Y(y), Z(z), W(w) {}
    explicit constexpr TVector4(T v) : X(v), Y(v), Z(v), W(v) {}
    TVector4(const TVector<T>& v, T w = T(1)) : X(v.X), Y(v.Y), Z(v.Z), W(w) {}
    explicit TVector4(EForceInit) : X(0), Y(0), Z(0), W(0) {}
    template <class U>
    explicit TVector4(const TVector4<U>& v) : X((T)v.X), Y((T)v.Y), Z((T)v.Z), W((T)v.W) {}
    static constexpr TVector4 Zero() { return TVector4(0, 0, 0, 0); }
    static constexpr TVector4 One() { return TVector4(1, 1, 1, 1); }

    T& operator[](int32 i) { checkSlow(i >= 0 && i < 4); return i == 0 ? X : (i == 1 ? Y : (i == 2 ? Z : W)); }
    const T& operator[](int32 i) const { checkSlow(i >= 0 && i < 4); return i == 0 ? X : (i == 1 ? Y : (i == 2 ? Z : W)); }
    TVector4 operator+(const TVector4& v) const { return TVector4(X + v.X, Y + v.Y, Z + v.Z, W + v.W); }
    TVector4 operator-(const TVector4& v) const { return TVector4(X - v.X, Y - v.Y, Z - v.Z, W - v.W); }
    TVector4 operator*(const TVector4& v) const { return TVector4(X * v.X, Y * v.Y, Z * v.Z, W * v.W); }
    TVector4 operator-() const { return TVector4(-X, -Y, -Z, -W); }
    template <class U, AGES_ARITH(U)>
    TVector4 operator*(U s) const { return TVector4(X * (T)s, Y * (T)s, Z * (T)s, W * (T)s); }
    template <class U, AGES_ARITH(U)>
    TVector4 operator/(U s) const
    {
        const T inv = T(1) / (T)s;
        return TVector4(X * inv, Y * inv, Z * inv, W * inv);
    }
    TVector4& operator+=(const TVector4& v) { X += v.X; Y += v.Y; Z += v.Z; W += v.W; return *this; }
    TVector4& operator-=(const TVector4& v) { X -= v.X; Y -= v.Y; Z -= v.Z; W -= v.W; return *this; }
    TVector4& operator*=(T s) { X *= s; Y *= s; Z *= s; W *= s; return *this; }
    TVector4& operator/=(T s) { return *this *= (T(1) / s); }
    bool operator==(const TVector4& v) const { return X == v.X && Y == v.Y && Z == v.Z && W == v.W; }
    bool operator!=(const TVector4& v) const { return !(*this == v); }
    T Dot(const TVector4& v) const { return X * v.X + Y * v.Y + Z * v.Z + W * v.W; }
    T SizeSquared() const { return Dot(*this); }
    T Size() const { return FMath::Sqrt(SizeSquared()); }
    T SquaredLength() const { return SizeSquared(); }
    T Length() const { return Size(); }
    T SizeSquared3() const { return X * X + Y * Y + Z * Z; }
    T Size3() const { return FMath::Sqrt(SizeSquared3()); }
    bool Equals(const TVector4& v, T tolerance = (T)UE_KINDA_SMALL_NUMBER) const
    {
        return FMath::Abs(X - v.X) <= tolerance && FMath::Abs(Y - v.Y) <= tolerance && FMath::Abs(Z - v.Z) <= tolerance &&
               FMath::Abs(W - v.W) <= tolerance;
    }
};
template <class U, class T, AGES_ARITH(U)>
inline TVector4<T> operator*(U s, const TVector4<T>& v)
{
    return v * s;
}
template <class T>
inline uint32 GetTypeHash(const TVector4<T>& v)
{
    return HashCombine(HashCombine(::GetTypeHash(v.X), ::GetTypeHash(v.Y)),
                       HashCombine(::GetTypeHash(v.Z), ::GetTypeHash(v.W)));
}
template <class T>
constexpr TVector<T>::TVector(const TVector2<T>& v, T z) : X(v.X), Y(v.Y), Z(z)
{
}
template <class T>
constexpr TVector<T>::TVector(const TVector4<T>& v) : X(v.X), Y(v.Y), Z(v.Z)
{
}

/* ---- rotator (degrees) -------------------------------------------------------- */
template <class T>
struct TRotator {
    T Pitch, Yaw, Roll;
    TRotator() : Pitch(0), Yaw(0), Roll(0) {}
    TRotator(T pitch, T yaw, T roll) : Pitch(pitch), Yaw(yaw), Roll(roll) {}
    explicit TRotator(EForceInit) : TRotator() {}
    explicit TRotator(const TQuat<T>& q);
    static TRotator ZeroRotator;
    static T NormalizeAxis(T angle)
    {
        angle = FMath::Fmod(angle, T(360));
        if (angle < T(0)) angle += T(360);
        if (angle > T(180)) angle -= T(360);
        return angle;
    }
    TQuat<T> Quaternion() const;
    TVector<T> RotateVector(const TVector<T>& v) const;
    TVector<T> UnrotateVector(const TVector<T>& v) const;
    bool operator==(const TRotator& o) const { return Pitch == o.Pitch && Yaw == o.Yaw && Roll == o.Roll; }
};

/* ---- quaternion ---------------------------------------------------------------- */
template <class T>
struct TQuat {
    T X, Y, Z, W;
    TQuat() : X(0), Y(0), Z(0), W(1) {}
    TQuat(T x, T y, T z, T w) : X(x), Y(y), Z(z), W(w) {}
    explicit TQuat(EForceInit) : TQuat() {}
    template <class U>
    explicit TQuat(const TQuat<U>& q) : X((T)q.X), Y((T)q.Y), Z((T)q.Z), W((T)q.W) {}
    explicit TQuat(const TRotator<T>& r) { *this = r.Quaternion(); }
    TQuat(const TVector<T>& axis, T angle_rad)
    {
        const T half = angle_rad * T(0.5);
        const T s = (T)FMath::Sin(half);
        X = s * axis.X; Y = s * axis.Y; Z = s * axis.Z;
        W = (T)FMath::Cos(half);
    }
    static TQuat Identity() { return TQuat(); }

    TQuat operator*(const TQuat& q) const
    {
        return TQuat(W * q.X + X * q.W + Y * q.Z - Z * q.Y, W * q.Y - X * q.Z + Y * q.W + Z * q.X,
                     W * q.Z + X * q.Y - Y * q.X + Z * q.W, W * q.W - X * q.X - Y * q.Y - Z * q.Z);
    }
    TQuat operator*(T s) const { return TQuat(X * s, Y * s, Z * s, W * s); }
    bool operator==(const TQuat& q) const { return X == q.X && Y == q.Y && Z == q.Z && W == q.W; }
    TQuat Inverse() const { return TQuat(-X, -Y, -Z, W); }
    TVector<T> RotateVector(const TVector<T>& v) const
    {
        const TVector<T> q(X, Y, Z);
        const TVector<T> t = q.Cross(v) * T(2);
        return v + t * W + q.Cross(t);
    }
    TVector<T> UnrotateVector(const TVector<T>& v) const { return Inverse().RotateVector(v); }
    T SizeSquared() const { return X * X + Y * Y + Z * Z + W * W; }
    void Normalize(T tolerance = (T)UE_SMALL_NUMBER)
    {
        const T sq = SizeSquared();
        if (sq >= tolerance) {
            const T s = FMath::InvSqrt(sq);
            X *= s; Y *= s; Z *= s; W *= s;
        } else {
            *this = TQuat();
        }
    }
    TQuat GetNormalized(T tolerance = (T)UE_SMALL_NUMBER) const
    {
        TQuat r = *this;
        r.Normalize(tolerance);
        return r;
    }
    bool IsNormalized() const { return FMath::Abs(T(1) - SizeSquared()) < T(0.01); }
    TVector<T> GetAxisX() const { return RotateVector(TVector<T>(1, 0, 0)); }
    TVector<T> GetAxisY() const { return RotateVector(TVector<T>(0, 1, 0)); }
    TVector<T> GetAxisZ() const { return RotateVector(TVector<T>(0, 0, 1)); }
    TVector<T> GetForwardVector() const { return GetAxisX(); }
    TVector<T> GetRightVector() const { return GetAxisY(); }
    TVector<T> GetUpVector() const { return GetAxisZ(); }
    TRotator<T> Rotator() const;
};

template <class T>
TQuat<T> TRotator<T>::Quaternion() const
{
    const T half = (T)(UE_DOUBLE_PI / 360.0);
    const T p = Pitch * half, y = Yaw * half, r = Roll * half;
    const T sp = (T)FMath::Sin(p), cp = (T)FMath::Cos(p);
    const T sy = (T)FMath::Sin(y), cy = (T)FMath::Cos(y);
    const T sr = (T)FMath::Sin(r), cr = (T)FMath::Cos(r);
    return TQuat<T>(cr * sp * sy - sr * cp * cy, -cr * sp * cy - sr * cp * sy, cr * cp * sy - sr * sp * cy,
                    cr * cp * cy + sr * sp * sy);
}
template <class T>
TRotator<T> TQuat<T>::Rotator() const
{
    const T deg = (T)(180.0 / UE_DOUBLE_PI);
    const T singularity = Z * X - W * Y;
    const T yaw_y = T(2) * (W * Z + X * Y);
    const T yaw_x = T(1) - T(2) * (Y * Y + Z * Z);
    const T threshold = T(0.4999995);
    TRotator<T> r;
    r.Yaw = (T)FMath::Atan2(yaw_y, yaw_x) * deg;
    if (singularity < -threshold) {
        r.Pitch = T(-90);
        r.Roll = TRotator<T>::NormalizeAxis(-r.Yaw - T(2) * (T)FMath::Atan2(X, W) * deg);
    } else if (singularity > threshold) {
        r.Pitch = T(90);
        r.Roll = TRotator<T>::NormalizeAxis(r.Yaw - T(2) * (T)FMath::Atan2(X, W) * deg);
    } else {
        r.Pitch = (T)FMath::Asin(T(2) * singularity) * deg;
        r.Roll = (T)FMath::Atan2(T(-2) * (W * X + Y * Z), T(1) - T(2) * (X * X + Y * Y)) * deg;
    }
    return r;
}
template <class T>
TRotator<T>::TRotator(const TQuat<T>& q)
{
    *this = q.Rotator();
}
template <class T>
TRotator<T> TRotator<T>::ZeroRotator;

template <class T>
inline TVector<T> TRotator<T>::RotateVector(const TVector<T>& v) const { return Quaternion().RotateVector(v); }
template <class T>
inline TVector<T> TRotator<T>::UnrotateVector(const TVector<T>& v) const { return Quaternion().UnrotateVector(v); }

/* ---- transform: scale, then rotate, then translate ---------------------------- */
template <class T>
struct TTransform {
    TQuat<T> Rotation;
    TVector<T> Translation;
    TVector<T> Scale3D;
    TTransform() : Scale3D(1, 1, 1) {}
    explicit TTransform(const TVector<T>& t) : Translation(t), Scale3D(1, 1, 1) {}
    TTransform(const TQuat<T>& r, const TVector<T>& t = TVector<T>(), const TVector<T>& s = TVector<T>(1, 1, 1))
        : Rotation(r), Translation(t), Scale3D(s)
    {
    }
    template <class U>
    explicit TTransform(const TTransform<U>& o) : Rotation(o.Rotation), Translation(o.Translation), Scale3D(o.Scale3D)
    {
    }
    static const TTransform& IdentityRef();
    static TTransform Identity;
    const TQuat<T>& GetRotation() const { return Rotation; }
    TVector<T> GetTranslation() const { return Translation; }
    TVector<T> GetLocation() const { return Translation; }
    TVector<T> GetScale3D() const { return Scale3D; }
    void SetRotation(const TQuat<T>& r) { Rotation = r; }
    void SetTranslation(const TVector<T>& t) { Translation = t; }
    void SetLocation(const TVector<T>& t) { Translation = t; }
    void SetScale3D(const TVector<T>& s) { Scale3D = s; }
    TVector<T> TransformPosition(const TVector<T>& v) const { return Rotation.RotateVector(Scale3D * v) + Translation; }
    TVector<T> TransformVector(const TVector<T>& v) const { return Rotation.RotateVector(Scale3D * v); }
    TVector<T> TransformVectorNoScale(const TVector<T>& v) const { return Rotation.RotateVector(v); }
    TVector<T> InverseTransformPosition(const TVector<T>& v) const
    {
        return Rotation.UnrotateVector(v - Translation) * GetSafeScaleReciprocal(Scale3D);
    }
    TVector<T> InverseTransformVector(const TVector<T>& v) const
    {
        return Rotation.UnrotateVector(v) * GetSafeScaleReciprocal(Scale3D);
    }
    TVector<T> InverseTransformVectorNoScale(const TVector<T>& v) const { return Rotation.UnrotateVector(v); }
    static TVector<T> GetSafeScaleReciprocal(const TVector<T>& s)
    {
        return TVector<T>(FMath::Abs(s.X) <= T(UE_SMALL_NUMBER) ? T(0) : T(1) / s.X,
                          FMath::Abs(s.Y) <= T(UE_SMALL_NUMBER) ? T(0) : T(1) / s.Y,
                          FMath::Abs(s.Z) <= T(UE_SMALL_NUMBER) ? T(0) : T(1) / s.Z);
    }
};
template <class T>
TTransform<T> TTransform<T>::Identity;

/* ---- plane: X*x + Y*y + Z*z = W ------------------------------------------------ */
template <class T>
struct TPlane : TVector<T> {
    T W;
    TPlane() : W(0) {}
    TPlane(T x, T y, T z, T w) : TVector<T>(x, y, z), W(w) {}
    TPlane(const TVector<T>& base, const TVector<T>& normal) : TVector<T>(normal), W(base.Dot(normal)) {}
    TPlane(const TVector<T>& normal, T w) : TVector<T>(normal), W(w) {}
    TPlane(const TVector<T>& a, const TVector<T>& b, const TVector<T>& c)
        : TVector<T>(((b - a).Cross(c - a)).GetSafeNormal()), W(0)
    {
        W = a.Dot(GetNormal());
    }
    explicit TPlane(EForceInit) : W(0) {}
    template <class U>
    explicit TPlane(const TPlane<U>& p) : TVector<T>((T)p.X, (T)p.Y, (T)p.Z), W((T)p.W) {}
    TVector<T> GetNormal() const { return TVector<T>(this->X, this->Y, this->Z); }
    TVector<T> GetOrigin() const { return GetNormal() * W; }
    T PlaneDot(const TVector<T>& p) const { return this->X * p.X + this->Y * p.Y + this->Z * p.Z - W; }
    TPlane Flip() const { return TPlane(-this->X, -this->Y, -this->Z, -W); }
};

/* ---- ray ------------------------------------------------------------------------ */
template <class T>
struct TRay {
    TVector<T> Origin;
    TVector<T> Direction;
    TRay() : Origin(0, 0, 0), Direction(0, 0, 1) {}
    TRay(const TVector<T>& origin, const TVector<T>& direction, bool bDirectionIsNormalized = false)
        : Origin(origin), Direction(direction)
    {
        if (!bDirectionIsNormalized) Direction.Normalize();
    }
    template <class U>
    explicit TRay(const TRay<U>& r) : Origin(r.Origin), Direction(r.Direction)
    {
    }
    TVector<T> PointAt(T t) const { return Origin + Direction * t; }
    T GetParameter(const TVector<T>& p) const { return (p - Origin).Dot(Direction); }
    TVector<T> ClosestPoint(const TVector<T>& p) const
    {
        const T t = GetParameter(p);
        return t < 0 ? Origin : PointAt(t);
    }
    T DistSquared(const TVector<T>& p) const { return (ClosestPoint(p) - p).SquaredLength(); }
    T Dist(const TVector<T>& p) const { return FMath::Sqrt(DistSquared(p)); }
};

/* ---- boxes (containers only: the geometry code has its own box types) --------- */
template <class T>
struct TBox {
    TVector<T> Min, Max;
    uint8 IsValid;
    TBox() : IsValid(0) {}
    explicit TBox(EForceInit) : IsValid(0) {}
    TBox(const TVector<T>& mn, const TVector<T>& mx) : Min(mn), Max(mx), IsValid(1) {}
    TVector<T> GetCenter() const { return (Min + Max) * T(0.5); }
    TVector<T> GetExtent() const { return (Max - Min) * T(0.5); }
    TVector<T> GetSize() const { return Max - Min; }
    TBox& operator+=(const TVector<T>& p)
    {
        if (IsValid) {
            Min = TVector<T>(FMath::Min(Min.X, p.X), FMath::Min(Min.Y, p.Y), FMath::Min(Min.Z, p.Z));
            Max = TVector<T>(FMath::Max(Max.X, p.X), FMath::Max(Max.Y, p.Y), FMath::Max(Max.Z, p.Z));
        } else {
            Min = Max = p;
            IsValid = 1;
        }
        return *this;
    }
};
template <class T>
struct TBox2 {
    TVector2<T> Min, Max;
    bool bIsValid;
    TBox2() : bIsValid(false) {}
    explicit TBox2(EForceInit) : bIsValid(false) {}
    TBox2(const TVector2<T>& mn, const TVector2<T>& mx) : Min(mn), Max(mx), bIsValid(true) {}
    TVector2<T> GetCenter() const { return (Min + Max) * T(0.5); }
    TVector2<T> GetSize() const { return Max - Min; }
};

}  // namespace Math
}  // namespace UE

typedef UE::Math::TVector<double> FVector;
typedef UE::Math::TVector<double> FVector3d;
typedef UE::Math::TVector<float> FVector3f;
typedef UE::Math::TVector2<double> FVector2D;
typedef UE::Math::TVector2<double> FVector2d;
typedef UE::Math::TVector2<float> FVector2f;
typedef UE::Math::TVector4<double> FVector4;
typedef UE::Math::TVector4<double> FVector4d;
typedef UE::Math::TVector4<float> FVector4f;
typedef UE::Math::TQuat<double> FQuat;
typedef UE::Math::TQuat<double> FQuat4d;
typedef UE::Math::TQuat<float> FQuat4f;
typedef UE::Math::TRotator<double> FRotator;
typedef UE::Math::TTransform<double> FTransform;
typedef UE::Math::TTransform<double> FTransform3d;
typedef UE::Math::TTransform<float> FTransform3f;
typedef UE::Math::TPlane<double> FPlane;
typedef UE::Math::TPlane<double> FPlane4d;
typedef UE::Math::TPlane<float> FPlane4f;
typedef UE::Math::TRay<double> FRay;
typedef UE::Math::TRay<double> FRay3d;
typedef UE::Math::TRay<float> FRay3f;
typedef UE::Math::TBox<double> FBox;
typedef UE::Math::TBox<float> FBox3f;
typedef UE::Math::TBox<double> FBox3d;
typedef UE::Math::TBox2<double> FBox2D;
typedef UE::Math::TBox2<double> FBox2d;
typedef UE::Math::TBox2<float> FBox2f;
using UE::Math::TBox;
/* ---- oriented box --------------------------------------------------------------- */
struct FOrientedBox {
    FVector Center = FVector(0, 0, 0);
    FVector AxisX = FVector(1, 0, 0);
    FVector AxisY = FVector(0, 1, 0);
    FVector AxisZ = FVector(0, 0, 1);
    double ExtentX = 1;
    double ExtentY = 1;
    double ExtentZ = 1;
};

using UE::Math::TBox2;
using UE::Math::TPlane;
using UE::Math::TQuat;
using UE::Math::TRay;
using UE::Math::TRotator;
using UE::Math::TTransform;
using UE::Math::TVector;
using UE::Math::TVector2;
using UE::Math::TVector4;

/* ---- integer vectors ------------------------------------------------------------ */
template <class T>
struct TIntVector2 {
    T X, Y;
    TIntVector2() : X(0), Y(0) {}
    TIntVector2(T x, T y) : X(x), Y(y) {}
    explicit TIntVector2(T v) : X(v), Y(v) {}
    T& operator[](int32 i) { return i == 0 ? X : Y; }
    const T& operator[](int32 i) const { return i == 0 ? X : Y; }
    TIntVector2 operator+(const TIntVector2& o) const { return TIntVector2(X + o.X, Y + o.Y); }
    TIntVector2 operator-(const TIntVector2& o) const { return TIntVector2(X - o.X, Y - o.Y); }
    TIntVector2 operator*(T s) const { return TIntVector2(X * s, Y * s); }
    bool operator==(const TIntVector2& o) const { return X == o.X && Y == o.Y; }
    bool operator!=(const TIntVector2& o) const { return !(*this == o); }
    friend uint32 GetTypeHash(const TIntVector2& v) { return HashCombine(::GetTypeHash(v.X), ::GetTypeHash(v.Y)); }
};
template <class T>
struct TIntVector3 {
    T X, Y, Z;
    TIntVector3() : X(0), Y(0), Z(0) {}
    TIntVector3(T x, T y, T z) : X(x), Y(y), Z(z) {}
    explicit TIntVector3(T v) : X(v), Y(v), Z(v) {}
    T& operator[](int32 i) { return i == 0 ? X : (i == 1 ? Y : Z); }
    const T& operator[](int32 i) const { return i == 0 ? X : (i == 1 ? Y : Z); }
    TIntVector3 operator+(const TIntVector3& o) const { return TIntVector3(X + o.X, Y + o.Y, Z + o.Z); }
    TIntVector3 operator-(const TIntVector3& o) const { return TIntVector3(X - o.X, Y - o.Y, Z - o.Z); }
    TIntVector3 operator*(T s) const { return TIntVector3(X * s, Y * s, Z * s); }
    TIntVector3 operator/(T s) const { return TIntVector3(X / s, Y / s, Z / s); }
    bool operator==(const TIntVector3& o) const { return X == o.X && Y == o.Y && Z == o.Z; }
    bool operator!=(const TIntVector3& o) const { return !(*this == o); }
    T GetMax() const { return FMath::Max3(X, Y, Z); }
    T GetMin() const { return FMath::Min3(X, Y, Z); }
    friend uint32 GetTypeHash(const TIntVector3& v)
    {
        return HashCombine(HashCombine(::GetTypeHash(v.X), ::GetTypeHash(v.Y)), ::GetTypeHash(v.Z));
    }
};
template <class T>
struct TIntVector4 {
    T X, Y, Z, W;
    TIntVector4() : X(0), Y(0), Z(0), W(0) {}
    TIntVector4(T x, T y, T z, T w) : X(x), Y(y), Z(z), W(w) {}
    explicit TIntVector4(T v) : X(v), Y(v), Z(v), W(v) {}
    T& operator[](int32 i) { return i == 0 ? X : (i == 1 ? Y : (i == 2 ? Z : W)); }
    const T& operator[](int32 i) const { return i == 0 ? X : (i == 1 ? Y : (i == 2 ? Z : W)); }
    bool operator==(const TIntVector4& o) const { return X == o.X && Y == o.Y && Z == o.Z && W == o.W; }
    bool operator!=(const TIntVector4& o) const { return !(*this == o); }
    friend uint32 GetTypeHash(const TIntVector4& v)
    {
        return HashCombine(HashCombine(::GetTypeHash(v.X), ::GetTypeHash(v.Y)),
                           HashCombine(::GetTypeHash(v.Z), ::GetTypeHash(v.W)));
    }
};
typedef TIntVector2<int32> FIntVector2;
typedef TIntVector3<int32> FIntVector;
typedef TIntVector3<int32> FIntVector3;
typedef TIntVector4<int32> FIntVector4;
typedef TIntVector2<int32> FIntPoint;

/* ---- colours ---------------------------------------------------------------------- */
struct FColor;
struct FLinearColor {
    float R, G, B, A;
    constexpr FLinearColor() : R(0), G(0), B(0), A(0) {}
    constexpr FLinearColor(float r, float g, float b, float a = 1.0f) : R(r), G(g), B(b), A(a) {}
    explicit FLinearColor(EForceInit) : R(0), G(0), B(0), A(0) {}
    explicit FLinearColor(const UE::Math::TVector<float>& v) : R(v.X), G(v.Y), B(v.Z), A(1) {}
    bool operator==(const FLinearColor& o) const { return R == o.R && G == o.G && B == o.B && A == o.A; }
    bool operator!=(const FLinearColor& o) const { return !(*this == o); }
    FLinearColor operator+(const FLinearColor& o) const { return FLinearColor(R + o.R, G + o.G, B + o.B, A + o.A); }
    FLinearColor operator*(float s) const { return FLinearColor(R * s, G * s, B * s, A * s); }
    float& Component(int32 i) { return (&R)[i]; }
    FColor ToFColor(bool bSRGB) const;
    static const FLinearColor White;
    static const FLinearColor Black;
};
inline const FLinearColor FLinearColor::White = FLinearColor(1.f, 1.f, 1.f, 1.f);
inline const FLinearColor FLinearColor::Black = FLinearColor(0.f, 0.f, 0.f, 1.f);
struct FColor {
    uint8 B, G, R, A;
    constexpr FColor() : B(0), G(0), R(0), A(0) {}
    constexpr FColor(uint8 r, uint8 g, uint8 b, uint8 a = 255) : B(b), G(g), R(r), A(a) {}
    explicit FColor(EForceInit) : B(0), G(0), R(0), A(0) {}
    bool operator==(const FColor& o) const { return R == o.R && G == o.G && B == o.B && A == o.A; }
    bool operator!=(const FColor& o) const { return !(*this == o); }
    FLinearColor ReinterpretAsLinear() const { return FLinearColor(R / 255.f, G / 255.f, B / 255.f, A / 255.f); }
};
inline FColor FLinearColor::ToFColor(bool bSRGB) const
{
    auto enc = [bSRGB](float c) -> uint8 {
        c = FMath::Clamp(c, 0.0f, 1.0f);
        if (bSRGB) c = c <= 0.0031308f ? c * 12.92f : FMath::Pow(c, 1.0f / 2.4f) * 1.055f - 0.055f;
        return (uint8)FMath::FloorToInt(c * 255.999f);
    };
    return FColor(enc(R), enc(G), enc(B), (uint8)FMath::FloorToInt(FMath::Clamp(A, 0.0f, 1.0f) * 255.999f));
}

#undef AGES_ARITH
#endif
