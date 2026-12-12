// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Pins the portcore behaviour that ported code depends on.
#include "Containers/StaticArray.h"
#include <cmath>

#include "ages/portcore/portcore.hpp"
#include "test_host.hpp"

static void test_array()
{
    TArray<int32> a = {0, 1, 2, 3, 4, 5, 6};
    a.RemoveAt(1);
    CHECK((a == TArray<int32>({0, 2, 3, 4, 5, 6})));
    a.RemoveAtSwap(1);  // the last element moves into the hole
    CHECK((a == TArray<int32>({0, 6, 3, 4, 5})));
    a.RemoveAtSwap(0, 2);
    CHECK((a == TArray<int32>({4, 5, 3})));
    a.Insert(9, 1);
    CHECK((a == TArray<int32>({4, 9, 5, 3})));
    CHECK(a.Pop() == 3);
    CHECK(a.Remove(9) == 1 && a.Num() == 2);
    a.Add(a[0]);  // an element of itself survives reallocation
    for (int i = 0; i < 100; ++i) a.Add(a[0]);
    CHECK(a.Last() == 4);

    TArray<TArray<int32>> nested;
    for (int i = 0; i < 50; ++i) nested.Add(TArray<int32>({i, i + 1}));
    nested.RemoveAt(0, 10);
    CHECK(nested.Num() == 40 && nested[0][0] == 10 && nested.Last()[1] == 50);

    TArray<int32, TInlineAllocator<4>> small;
    for (int i = 0; i < 3; ++i) small.Add(i);
    CHECK(small.GetAllocatedSize() == 0);
    for (int i = 3; i < 40; ++i) small.Add(i);
    CHECK(small.GetAllocatedSize() > 0 && small[39] == 39);
    TArray<int32, TInlineAllocator<4>> moved = MoveTemp(small);
    CHECK(moved.Num() == 40 && small.Num() == 0);

    const TArrayView<int32> view(moved.GetData(), moved.Num());
    CHECK(view.RightChop(38).Num() == 2 && view.RightChop(38)[0] == 38 && view.RightChop(99).Num() == 0);
    const TStaticArray<int32, 3> triple{4, 5, 6};
    CHECK(triple[0] == 4 && triple[2] == 6);
    checkSlow([&] { return moved.Num() == 40; }());
}

struct Item {
    int32 Key;
    int32 Order;
};

static void test_sort()
{
    FRandomStream rng(1234);
    TArray<Item> items;
    for (int32 i = 0; i < 5000; ++i) items.Add(Item{rng.RandHelper(50), i});
    TArray<Item> a = items, b = items;
    a.Sort([](const Item& x, const Item& y) { return x.Key < y.Key; });
    b.Sort([](const Item& x, const Item& y) { return x.Key < y.Key; });
    for (int32 i = 0; i < a.Num(); ++i) CHECK(a[i].Order == b[i].Order);
    for (int32 i = 1; i < a.Num(); ++i) CHECK(a[i - 1].Key <= a[i].Key);
    items.StableSort([](const Item& x, const Item& y) { return x.Key < y.Key; });
    for (int32 i = 1; i < items.Num(); ++i)
        CHECK(items[i - 1].Key < items[i].Key || (items[i - 1].Key == items[i].Key && items[i - 1].Order < items[i].Order));

    TArray<int32> heap;
    for (int32 i = 0; i < 500; ++i) heap.HeapPush(rng.RandHelper(1000));
    int32 prev = -1;
    while (!heap.IsEmpty()) {
        int32 v;
        heap.HeapPop(v);
        CHECK(v >= prev);
        prev = v;
    }
}

static void test_set_map()
{
    TSet<int32> s;
    for (int32 i = 0; i < 100; ++i) s.Add(i * 7);
    s.Remove(7);
    s.Remove(21);
    TArray<int32> order = s.Array();
    CHECK(order[0] == 0 && order[1] == 14 && order[2] == 28);
    // the most recently freed slot is filled first
    s.Add(1000);
    s.Add(1001);
    order = s.Array();
    CHECK(order[1] == 1001 && order[2] == 14 && order[3] == 1000);
    CHECK(s.Contains(1000) && !s.Contains(21) && s.Num() == 100);
    for (auto it = s.CreateIterator(); it; ++it)
        if (*it % 2 == 0) it.RemoveCurrent();
    for (int32 v : s) CHECK(v % 2 != 0);

    TMap<int32, FString> m;
    for (int32 i = 0; i < 1000; ++i) m.Add(i, FString::FromInt(i));
    CHECK(*m.Find(500) == FString("500"));
    m.Add(500, FString("x"));
    CHECK(m.Num() == 1000 && m.FindRef(500) == FString("x"));
    CHECK(m.Remove(500) == 1 && !m.Contains(500));
    TMap<int32, FString> copy = m;
    CHECK(copy.Num() == 999 && copy.FindChecked(999) == FString("999"));
    int32 last = -1;
    for (const TPair<int32, FString>& p : copy) {
        CHECK(p.Key > last);
        last = p.Key;
    }

    TMultiMap<int32, int32> mm;
    for (int32 i = 0; i < 5; ++i) mm.Add(1, i);
    mm.Add(2, 10);
    TArray<int32> found;
    mm.MultiFind(1, found);
    CHECK((found == TArray<int32>({4, 3, 2, 1, 0})));
    found.Reset();
    mm.MultiFind(1, found, true);
    CHECK((found == TArray<int32>({0, 1, 2, 3, 4})));
    CHECK(mm.RemoveSingle(1, 2) == 1 && mm.Num(1) == 4 && mm.Remove(1) == 4 && mm.Num() == 1);
}

// An owner that only knows its member's name still runs the destructor.
struct Hidden;
static TPimplPtr<Hidden> make_hidden(int* destroyed);

static void test_pimpl()
{
    int destroyed = 0;
    {
        TPimplPtr<Hidden> a = make_hidden(&destroyed);
        TPimplPtr<Hidden> b = MoveTemp(a);
        CHECK(!a && b.IsValid());
        b = make_hidden(&destroyed);
        CHECK(destroyed == 1);
    }
    CHECK(destroyed == 2);
}

struct Hidden {
    int* Destroyed;
    explicit Hidden(int* d) : Destroyed(d) {}
    ~Hidden() { ++*Destroyed; }
};
static TPimplPtr<Hidden> make_hidden(int* destroyed) { return MakePimpl<Hidden>(destroyed); }

static void test_functions()
{
    int32 x = 2;
    auto add = [&x](int32 v) { return v + x; };
    TFunctionRef<int32(int32)> r = add;
    CHECK(r(1) == 3);
    TFunction<int32(int32)> f;
    CHECK(!f);
    f = add;
    TFunction<int32(int32)> g = f;
    f = nullptr;
    CHECK(!f && g && g(5) == 7);
    TOptional<int32> o;
    CHECK(!o && o.Get(4) == 4);
    o = 8;
    CHECK(o && *o == 8);
    TUniquePtr<int32> p = MakeUnique<int32>(5);
    TUniquePtr<int32> q = MoveTemp(p);
    CHECK(!p && *q == 5);
    TSharedPtr<int32> a = MakeShared<int32>(3), b = a;
    a.Reset();
    CHECK(*b == 3);
}

static void test_math()
{
    const FVector3d x(1, 0, 0), y(0, 1, 0);
    CHECK(x.Cross(y) == FVector3d(0, 0, 1));
    CHECK((x | y) == 0);
    CHECK(FMath::Max3Index(1, 3, 2) == 1 && FMath::Clamp(5, 0, 3) == 3);
    CHECK(FMath::RoundToInt32(-1.5) == -1 && FMath::FloorToInt32(-0.5f) == -1);
    // UE's random stream: the generator is part of the remesher's behaviour.
    FRandomStream rng(31337);
    CHECK(rng.GetUnsignedInt() == 31337u * 196314165u + 907633515u);
    const float frac = rng.GetFraction();
    CHECK(frac >= 0.0f && frac < 1.0f);
    // rotator <-> quaternion round trip
    const FRotator rot(20, 30, 40);
    const FRotator back = rot.Quaternion().Rotator();
    CHECK(std::fabs(back.Pitch - 20) < 1e-6 && std::fabs(back.Yaw - 30) < 1e-6 && std::fabs(back.Roll - 40) < 1e-6);
    const FQuat q(FVector3d(0, 0, 1), UE_DOUBLE_PI / 2);
    CHECK(q.RotateVector(x).Equals(y, 1e-12));
    FTransform3d t(q, FVector3d(1, 2, 3), FVector3d(2, 2, 2));
    CHECK(t.InverseTransformPosition(t.TransformPosition(FVector3d(5, 6, 7))).Equals(FVector3d(5, 6, 7), 1e-12));
}

static void test_names()
{
    const FName a("PolyGroups"), b("polygroups"), c("Other");
    CHECK(a == b && a != c && a.ToString() == FString("PolyGroups") && FName().IsNone());
}

static void test_parallel(TestHost& host)
{
    // The chunk formula is part of the determinism contract.
    CHECK(ages::portcore::chunk_size(100, 1024) == 1024);
    CHECK(ages::portcore::chunk_size(1000000, 1024) == 15625);
    CHECK(ages::portcore::chunk_size(65, 1) == 2);

    TArray<int32> out;
    out.Init(0, 100000);
    ParallelFor(out.Num(), [&](int32 i) { out[i] = i * 3; });
    CHECK(host.parallel_calls == 0);  // serial until a call opts in
    ages::portcore::parallel_enable();
    TArray<int32> par;
    par.Init(0, 100000);
    ParallelFor(par.Num(), [&](int32 i) { par[i] = i * 3; });
    CHECK(host.parallel_calls == 1 && par == out);
    ParallelFor(par.Num(), [&](int32 i) { par[i] = i * 3; }, EParallelForFlags::ForceSingleThread);
    CHECK(host.parallel_calls == 1);
    ages::portcore::parallel_disable();
}

int main()
{
    TestHost host(4);
    ages::portcore::set_host(&host.api);
    test_array();
    test_sort();
    test_set_map();
    test_functions();
    test_pimpl();
    test_math();
    test_names();
    test_parallel(host);
    CHECK(host.errors_logged == 0);
    ages::portcore::set_host(nullptr);
    CHECK(host.live == 0);
    std::puts("portcore: ok");
    return 0;
}
