// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// FRandomStream, FCrc, memory stack marks, console variables, date-time stubs
// and the algorithms in the Algo namespace.
#ifndef AGES_PORTCORE_MISC_HPP
#define AGES_PORTCORE_MISC_HPP

#include "ages/portcore/map.hpp"
#include "ages/portcore/math.hpp"

/* ---- random stream (the linear congruential generator Unreal documents) -------- */
struct FRandomStream {
    FRandomStream() : InitialSeed(0), Seed(0) {}
    FRandomStream(int32 seed) : InitialSeed(seed), Seed((uint32)seed) {}
    void Initialize(int32 seed) { InitialSeed = seed; Seed = (uint32)seed; }
    void Reset() const { Seed = (uint32)InitialSeed; }
    int32 GetInitialSeed() const { return InitialSeed; }
    int32 GetCurrentSeed() const { return (int32)Seed; }
    uint32 GetUnsignedInt() const { Mutate(); return Seed; }
    float GetFraction() const
    {
        Mutate();
        const uint32 bits = 0x3F800000u | (Seed >> 9);
        float f;
        memcpy(&f, &bits, 4);
        return f - 1.0f;
    }
    float FRand() const { return GetFraction(); }
    int32 RandHelper(int32 a) const { return a > 0 ? FMath::TruncToInt(GetFraction() * (float)a) : 0; }
    int32 RandRange(int32 lo, int32 hi) const { return lo + RandHelper((hi - lo) + 1); }
    float FRandRange(float lo, float hi) const { return lo + (hi - lo) * GetFraction(); }

private:
    void Mutate() const { Seed = (Seed * 196314165u) + 907633515u; }
    int32 InitialSeed;
    mutable uint32 Seed;
};

/* ---- CRC (used only to hash small keys) ---------------------------------------- */
struct FCrc {
    static uint32 MemCrc32(const void* data, int32 len, uint32 crc = 0)
    {
        const uint8* p = static_cast<const uint8*>(data);
        crc = ~crc;
        for (int32 i = 0; i < len; ++i) {
            crc ^= p[i];
            for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }
    static uint32 MemCrc_DEPRECATED(const void* data, int32 len, uint32 crc = 0) { return MemCrc32(data, len, crc); }
};

/* ---- memory stack: arrays that used it live on the heap --------------------- */
struct FMemStack {
    static FMemStack& Get()
    {
        static FMemStack Stack;
        return Stack;
    }
};
struct FMemMark {
    explicit FMemMark(FMemStack&) {}
};

/* ---- console variables: constants holding the default values ------------------ */
template <class T>
class TAutoConsoleVariable {
public:
    constexpr TAutoConsoleVariable(const TCHAR*, T value, const TCHAR*, uint32 = 0) : Value(value) {}
    T GetValueOnAnyThread() const { return Value; }
    T GetValueOnGameThread() const { return Value; }
    T GetValueOnRenderThread() const { return Value; }

private:
    T Value;
};
enum { ECVF_Default = 0 };

/* ---- date and time (diagnostics only) ----------------------------------------- */
struct FDateTime {
    int64 Ticks = 0;
    static FDateTime Now();
    int64 GetTicks() const { return Ticks; }
    FString ToString() const { return FString::Printf("%lld", (long long)Ticks); }
    bool operator<(const FDateTime& o) const { return Ticks < o.Ticks; }
};
struct FPlatformTime {
    static double Seconds();
    static uint64 Cycles64();
};
struct FScopedDurationTimer {
    explicit FScopedDurationTimer(double&) {}
};

/* ---- Algo ---------------------------------------------------------------------- */
namespace Algo {

template <class Range>
auto GetData_(Range& r) -> decltype(r.GetData()) { return r.GetData(); }

template <class Range>
void Sort(Range& r) { ages::portcore::sort(r.GetData(), r.Num(), TLessDefault()); }
template <class Range, class Pred>
void Sort(Range& r, Pred pred) { ages::portcore::sort(r.GetData(), r.Num(), pred); }
template <class T, int N>
void Sort(T (&a)[N]) { ages::portcore::sort(a, N, TLessDefault()); }
template <class Range>
void IntroSort(Range& r) { Sort(r); }
template <class Range, class Pred>
void IntroSort(Range& r, Pred pred) { Sort(r, pred); }
template <class Range, class Proj>
void SortBy(Range& r, Proj proj)
{
    ages::portcore::sort(r.GetData(), r.Num(), [&](const auto& a, const auto& b) { return proj(a) < proj(b); });
}
template <class Range, class Proj, class Pred>
void SortBy(Range& r, Proj proj, Pred pred)
{
    ages::portcore::sort(r.GetData(), r.Num(), [&](const auto& a, const auto& b) { return pred(proj(a), proj(b)); });
}
template <class Range>
void StableSort(Range& r) { ages::portcore::stable_sort(r.GetData(), r.Num(), TLessDefault()); }
template <class Range, class Pred>
void StableSort(Range& r, Pred pred) { ages::portcore::stable_sort(r.GetData(), r.Num(), pred); }

template <class Range>
void Reverse(Range& r)
{
    auto* d = r.GetData();
    for (int64 a = 0, b = (int64)r.Num() - 1; a < b; ++a, --b) Swap(d[a], d[b]);
}
template <class T>
void Reverse(T* d, int32 n)
{
    for (int64 a = 0, b = (int64)n - 1; a < b; ++a, --b) Swap(d[a], d[b]);
}
template <class T, int N>
void Reverse(T (&a)[N]) { Reverse(a, N); }

// Removes consecutive duplicates; returns the new count (does not shrink).
template <class Range>
auto Unique(Range& r) -> decltype(r.Num())
{
    const auto n = r.Num();
    if (n < 2) return n;
    auto* d = r.GetData();
    decltype(r.Num()) out = 1;
    for (decltype(r.Num()) i = 1; i < n; ++i) {
        if (!(d[i] == d[out - 1])) {
            if (out != i) d[out] = MoveTemp(d[i]);
            ++out;
        }
    }
    return out;
}
template <class Range, class F>
void ForEach(Range&& r, F f)
{
    for (auto&& e : r) f(e);
}
template <class Range, class Pred, class F>
void ForEachIf(Range&& r, Pred pred, F f)
{
    for (auto&& e : r)
        if (pred(e)) f(e);
}
template <class Range, class T>
T Accumulate(const Range& r, T init)
{
    for (const auto& e : r) init = MoveTemp(init) + e;
    return init;
}
template <class Range, class T, class Op>
T Accumulate(const Range& r, T init, Op op)
{
    for (const auto& e : r) init = op(MoveTemp(init), e);
    return init;
}
template <class Range, class T, class Proj>
T TransformAccumulate(const Range& r, Proj proj, T init)
{
    for (const auto& e : r) init = MoveTemp(init) + proj(e);
    return init;
}
template <class Range, class T, class Proj, class Op>
T TransformAccumulate(const Range& r, Proj proj, T init, Op op)
{
    for (const auto& e : r) init = op(MoveTemp(init), proj(e));
    return init;
}
// Unstable removal of matches (moves from the back); returns the new count.
template <class Range, class Pred>
auto RemoveIf(Range& r, Pred pred) -> decltype(r.Num())
{
    auto* d = r.GetData();
    decltype(r.Num()) n = r.Num(), i = 0;
    while (i < n) {
        if (pred(d[i])) {
            --n;
            if (i != n) d[i] = MoveTemp(d[n]);
        } else {
            ++i;
        }
    }
    return n;
}
template <class Range, class Pred>
auto StableRemoveIf(Range& r, Pred pred) -> decltype(r.Num())
{
    auto* d = r.GetData();
    decltype(r.Num()) out = 0;
    for (decltype(r.Num()) i = 0; i < r.Num(); ++i) {
        if (!pred(d[i])) {
            if (out != i) d[out] = MoveTemp(d[i]);
            ++out;
        }
    }
    return out;
}
template <class Range>
auto MaxElement(const Range& r) -> decltype(r.GetData())
{
    auto* d = r.GetData();
    auto* best = r.Num() ? d : nullptr;
    for (int64 i = 1; i < (int64)r.Num(); ++i)
        if (*best < d[i]) best = d + i;
    return best;
}
template <class Range, class T>
bool Contains(const Range& r, const T& v)
{
    for (const auto& e : r)
        if (e == v) return true;
    return false;
}

}  // namespace Algo

#endif
