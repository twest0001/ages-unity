// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// MoveTemp, Forward, Swap, type traits and FMemory.
#ifndef AGES_PORTCORE_TEMPLATES_HPP
#define AGES_PORTCORE_TEMPLATES_HPP

#include "ages/portcore/platform.hpp"

template <class T>
constexpr std::remove_reference_t<T>&& MoveTemp(T&& v) noexcept
{
    return static_cast<std::remove_reference_t<T>&&>(v);
}
template <class T>
constexpr std::remove_reference_t<T>&& MoveTempIfPossible(T&& v) noexcept
{
    return static_cast<std::remove_reference_t<T>&&>(v);
}
template <class T>
constexpr std::remove_reference_t<T> CopyTemp(T&& v)
{
    return v;
}
template <class T>
constexpr T&& Forward(std::remove_reference_t<T>& v) noexcept
{
    return static_cast<T&&>(v);
}
template <class T>
constexpr T&& Forward(std::remove_reference_t<T>&& v) noexcept
{
    return static_cast<T&&>(v);
}
template <class T>
inline void Swap(T& a, T& b)
{
    T t(MoveTemp(a));
    a = MoveTemp(b);
    b = MoveTemp(t);
}
template <class T, class A = T>
inline T Exchange(T& obj, A&& value)
{
    T old(MoveTemp(obj));
    obj = Forward<A>(value);
    return old;
}

template <bool B, class T = void>
using TEnableIf = std::enable_if<B, T>;
template <class A, class B>
struct TIsSame { static constexpr bool Value = std::is_same_v<A, B>; static constexpr bool value = Value; };
template <class T>
struct TIsFloatingPoint { static constexpr bool Value = std::is_floating_point_v<T>; static constexpr bool value = Value; };
template <class T>
struct TIsIntegral { static constexpr bool Value = std::is_integral_v<T>; static constexpr bool value = Value; };
template <class T>
struct TIsArithmetic { static constexpr bool Value = std::is_arithmetic_v<T>; static constexpr bool value = Value; };
template <class T>
struct TIsPointer { static constexpr bool Value = std::is_pointer_v<T>; static constexpr bool value = Value; };
template <class T>
struct TIsEnum { static constexpr bool Value = std::is_enum_v<T>; static constexpr bool value = Value; };
template <class T>
using TDecay = std::decay<T>;
template <class T>
using TRemoveReference = std::remove_reference<T>;
template <class T>
using TRemoveCV = std::remove_cv<T>;
template <class T>
using TRemoveConst = std::remove_const<T>;

template <class T>
struct TGuardValue {
    TGuardValue(T& ref, const T& value) : Ref(ref), Old(ref) { ref = value; }
    ~TGuardValue() { Ref = Old; }
    T& Ref;
    T Old;
};

/* ---- memory ---------------------------------------------------------------- */
namespace ages {
namespace portcore {
// Never returns null for size > 0 callers that cannot handle it: on failure it logs and traps.
void* mem_alloc(size_t size, size_t align);
void* mem_alloc_nofail_zero(size_t size, size_t align);
// Returns null on failure.
void* mem_try_alloc(size_t size, size_t align);
void mem_free(void* ptr);
}  // namespace portcore
}  // namespace ages

struct FMemory {
    static constexpr uint32 kDefaultAlignment = 16;
    static void* Malloc(SIZE_T size, uint32 align = kDefaultAlignment)
    {
        return ages::portcore::mem_alloc(size, align < kDefaultAlignment ? kDefaultAlignment : align);
    }
    static void Free(void* ptr) { ages::portcore::mem_free(ptr); }
    static void Memcpy(void* dst, const void* src, SIZE_T n) { if (n) memcpy(dst, src, n); }
    static void Memmove(void* dst, const void* src, SIZE_T n) { if (n) memmove(dst, src, n); }
    static void Memzero(void* dst, SIZE_T n) { if (n) memset(dst, 0, n); }
    template <class T>
    static void Memzero(T& v) { memset(static_cast<void*>(&v), 0, sizeof(T)); }
    static void Memset(void* dst, uint8 value, SIZE_T n) { if (n) memset(dst, value, n); }
    static int32 Memcmp(const void* a, const void* b, SIZE_T n) { return n ? memcmp(a, b, n) : 0; }
};

// An unevaluated value of type T, for decltype expressions.
template <class T>
T&& DeclVal();

// True when the two ranges compare equal element by element.
template <class T, class SizeType>
inline bool CompareItems(const T* A, const T* B, SizeType Count)
{
    for (SizeType i = 0; i < Count; ++i) {
        if (!(A[i] == B[i])) return false;
    }
    return true;
}

#endif
