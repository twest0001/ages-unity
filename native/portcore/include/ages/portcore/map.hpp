// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// TPair, TSet, TMap, TMultiMap. Storage is a sparse array like Unreal's:
// iteration runs in element index order, removals leave holes, and a later add
// fills the most recently freed hole. Hash values never decide iteration order.
#ifndef AGES_PORTCORE_MAP_HPP
#define AGES_PORTCORE_MAP_HPP

#include "ages/portcore/array.hpp"
#include "ages/portcore/hash.hpp"

template <class K, class V>
struct TPair {
    K Key;
    V Value;
    TPair() : Key(), Value() {}
    TPair(const K& k, const V& v) : Key(k), Value(v) {}
    TPair(K&& k, V&& v) : Key(MoveTemp(k)), Value(MoveTemp(v)) {}
    TPair(const K& k, V&& v) : Key(k), Value(MoveTemp(v)) {}
    TPair(K&& k, const V& v) : Key(MoveTemp(k)), Value(v) {}
    template <class K2, class V2>
    TPair(const TPair<K2, V2>& o) : Key(o.Key), Value(o.Value) {}
    bool operator==(const TPair& o) const { return Key == o.Key && Value == o.Value; }
    bool operator!=(const TPair& o) const { return !(*this == o); }
    bool operator<(const TPair& o) const { return Key < o.Key || (!(o.Key < Key) && Value < o.Value); }
    template <int I>
    auto& Get()
    {
        if constexpr (I == 0) return Key;
        else return Value;
    }
    template <int I>
    const auto& Get() const
    {
        if constexpr (I == 0) return Key;
        else return Value;
    }
};
template <class K, class V>
inline uint32 GetTypeHash(const TPair<K, V>& p)
{
    return HashCombine(GetTypeHash(p.Key), GetTypeHash(p.Value));
}
template <class A, class B>
using TTuple = TPair<A, B>;
template <class A, class B>
inline TPair<std::decay_t<A>, std::decay_t<B>> MakeTuple(A&& a, B&& b)
{
    return TPair<std::decay_t<A>, std::decay_t<B>>(Forward<A>(a), Forward<B>(b));
}

struct FSetElementId {
    int32 Index = INDEX_NONE;
    static FSetElementId FromInteger(int32 i) { return FSetElementId{i}; }
    int32 AsInteger() const { return Index; }
    bool IsValidId() const { return Index != INDEX_NONE; }
    bool operator==(const FSetElementId& o) const { return Index == o.Index; }
    bool operator!=(const FSetElementId& o) const { return Index != o.Index; }
};

namespace ages {
namespace portcore {

// The sparse hash table shared by TSet, TMap and TMultiMap.
template <class Element, class KeyFn>
class SparseTable {
public:
    struct Slot {
        alignas(Element) unsigned char Bytes[sizeof(Element)];
        int32 Next;  // next in hash chain while used, next free slot while free
        int32 Used;
        Element* ptr() { return reinterpret_cast<Element*>(Bytes); }
        const Element* ptr() const { return reinterpret_cast<const Element*>(Bytes); }
    };

    SparseTable() = default;
    SparseTable(const SparseTable& o) { CopyFrom(o); }
    SparseTable(SparseTable&& o) noexcept
        : Slots(MoveTemp(o.Slots)), Buckets(MoveTemp(o.Buckets)), FirstFree(o.FirstFree), Used(o.Used)
    {
        o.FirstFree = INDEX_NONE;
        o.Used = 0;
    }
    SparseTable& operator=(const SparseTable& o)
    {
        if (this != &o) {
            Clear(true);
            CopyFrom(o);
        }
        return *this;
    }
    SparseTable& operator=(SparseTable&& o) noexcept
    {
        if (this != &o) {
            Clear(true);
            Slots = MoveTemp(o.Slots);
            Buckets = MoveTemp(o.Buckets);
            FirstFree = o.FirstFree;
            Used = o.Used;
            o.FirstFree = INDEX_NONE;
            o.Used = 0;
        }
        return *this;
    }
    ~SparseTable() { Clear(false); }

    int32 Num() const { return Used; }
    int32 MaxIndex() const { return Slots.Num(); }
    bool IsUsed(int32 i) const { return i >= 0 && i < Slots.Num() && Slots[i].Used; }
    Element& At(int32 i) { check(IsUsed(i)); return *Slots[i].ptr(); }
    const Element& At(int32 i) const { check(IsUsed(i)); return *Slots[i].ptr(); }

    int32 NextUsed(int32 i) const
    {
        while (i < Slots.Num() && !Slots[i].Used) ++i;
        return i;
    }

    template <class Key>
    int32 FindIndex(const Key& key) const
    {
        if (!Used) return INDEX_NONE;
        for (int32 i = Buckets[Bucket(GetTypeHash(key))]; i != INDEX_NONE; i = Slots[i].Next)
            if (KeyFn::Get(*Slots[i].ptr()) == key) return i;
        return INDEX_NONE;
    }
    // Next element of the same chain with the same key (for TMultiMap).
    template <class Key>
    int32 FindNext(const Key& key, int32 from) const
    {
        for (int32 i = Slots[from].Next; i != INDEX_NONE; i = Slots[i].Next)
            if (KeyFn::Get(*Slots[i].ptr()) == key) return i;
        return INDEX_NONE;
    }

    // Adds without looking for an existing key. `e` must not live in this table.
    int32 Insert(Element&& e)
    {
        int32 i;
        if (FirstFree != INDEX_NONE) {
            i = FirstFree;
            FirstFree = Slots[i].Next;
        } else {
            i = Slots.AddUninitialized(1);
        }
        Slot& s = Slots[i];
        ::new (static_cast<void*>(s.Bytes)) Element(MoveTemp(e));
        s.Used = 1;
        ++Used;
        if (!ConditionalRehash()) Link(i);
        return i;
    }

    void RemoveIndex(int32 i)
    {
        check(IsUsed(i));
        Unlink(i);
        Slot& s = Slots[i];
        s.ptr()->~Element();
        s.Used = 0;
        s.Next = FirstFree;
        FirstFree = i;
        --Used;
        if (Used == 0) Clear(false);
    }

    void Reserve(int32 n)
    {
        Slots.Reserve(n);
        const int32 want = BucketCount(n);
        if (want > Buckets.Num()) Rehash(want);
    }

    void Clear(bool free_memory)
    {
        for (Slot& s : Slots)
            if (s.Used) s.ptr()->~Element();
        if (free_memory) {
            Slots.Empty();
            Buckets.Empty();
        } else {
            Slots.Reset();
            for (int32& b : Buckets) b = INDEX_NONE;
        }
        FirstFree = INDEX_NONE;
        Used = 0;
    }

    SIZE_T AllocatedSize() const { return Slots.GetAllocatedSize() + Buckets.GetAllocatedSize(); }

    // Rebuild with elements in `pred` order, without holes.
    template <class Less>
    void SortElements(const Less& less)
    {
        TArray<int32> order;
        order.Reserve(Used);
        for (int32 i = NextUsed(0); i < Slots.Num(); i = NextUsed(i + 1)) order.Add(i);
        order.StableSort([&](int32 a, int32 b) { return less(*Slots[a].ptr(), *Slots[b].ptr()); });
        TArray<Slot> sorted;
        sorted.AddUninitialized(order.Num());
        for (int32 k = 0; k < order.Num(); ++k)
            memcpy(static_cast<void*>(&sorted[k]), static_cast<const void*>(&Slots[order[k]]), sizeof(Slot));
        Slots = MoveTemp(sorted);
        FirstFree = INDEX_NONE;
        Rehash(BucketCount(Used));
    }

private:
    static int32 BucketCount(int32 n)
    {
        if (n < 4) return 1;
        uint32 v = (uint32)(n / 2 + 8);
        return (int32)(1u << (32 - __builtin_clz(v - 1)));
    }
    int32 Bucket(uint32 hash) const { return (int32)(hash & (uint32)(Buckets.Num() - 1)); }
    void Link(int32 i)
    {
        const int32 b = Bucket(GetTypeHash(KeyFn::Get(*Slots[i].ptr())));
        Slots[i].Next = Buckets[b];
        Buckets[b] = i;
    }
    void Unlink(int32 i)
    {
        const int32 b = Bucket(GetTypeHash(KeyFn::Get(*Slots[i].ptr())));
        int32* p = &Buckets[b];
        while (*p != INDEX_NONE && *p != i) p = &Slots[*p].Next;
        check(*p == i);
        if (*p == i) *p = Slots[i].Next;
    }
    bool ConditionalRehash()
    {
        const int32 want = BucketCount(Used);
        if (want <= Buckets.Num()) return false;
        Rehash(want);
        return true;
    }
    void Rehash(int32 buckets)
    {
        Buckets.Init(INDEX_NONE, buckets);
        for (int32 i = 0; i < Slots.Num(); ++i)
            if (Slots[i].Used) Link(i);
    }
    void CopyFrom(const SparseTable& o)
    {
        Slots.AddUninitialized(o.Slots.Num());
        for (int32 i = 0; i < o.Slots.Num(); ++i) {
            Slots[i].Next = o.Slots[i].Next;
            Slots[i].Used = o.Slots[i].Used;
            if (o.Slots[i].Used) ::new (static_cast<void*>(Slots[i].Bytes)) Element(*o.Slots[i].ptr());
        }
        Buckets = o.Buckets;
        FirstFree = o.FirstFree;
        Used = o.Used;
    }

    TArray<Slot> Slots;
    TArray<int32> Buckets;
    int32 FirstFree = INDEX_NONE;
    int32 Used = 0;
};

template <class T>
struct SelfKey {
    static const T& Get(const T& e) { return e; }
};
template <class K, class V>
struct PairKey {
    static const K& Get(const TPair<K, V>& e) { return e.Key; }
};

// Range-for and UE-style iterator over a SparseTable.
template <class Table, class Elem>
class SparseIter {
public:
    SparseIter(Table* t, int32 i) : T(t), I(i) {}
    Elem& operator*() const { return T->At(I); }
    Elem* operator->() const { return &T->At(I); }
    SparseIter& operator++()
    {
        I = T->NextUsed(I + 1);
        return *this;
    }
    bool operator!=(const SparseIter& o) const { return I < T->MaxIndex() && I != o.I; }
    explicit operator bool() const { return I < T->MaxIndex(); }
    FSetElementId GetId() const { return FSetElementId{I}; }
    void RemoveCurrent() { T->RemoveIndex(I); }

protected:
    Table* T;
    int32 I;
};

}  // namespace portcore
}  // namespace ages

struct DefaultKeyFuncs_Unused;

template <class ElementType, class KeyFuncs = DefaultKeyFuncs_Unused, class Allocator = FDefaultAllocator>
class TSet {
    typedef ages::portcore::SparseTable<ElementType, ages::portcore::SelfKey<ElementType>> Table;

public:
    typedef ages::portcore::SparseIter<Table, ElementType> TIterator;
    typedef ages::portcore::SparseIter<const Table, const ElementType> TConstIterator;
    typedef TIterator TRangedForIterator;
    typedef TConstIterator TRangedForConstIterator;

    TSet() = default;
    TSet(std::initializer_list<ElementType> list) { for (const ElementType& e : list) Add(e); }
    template <class A>
    explicit TSet(const TArray<ElementType, A>& items) { Append(items); }

    int32 Num() const { return T.Num(); }
    bool IsEmpty() const { return T.Num() == 0; }
    int32 GetMaxIndex() const { return T.MaxIndex(); }

    FSetElementId Add(const ElementType& e, bool* already = nullptr)
    {
        ElementType copy(e);
        return AddMoved(MoveTemp(copy), already);
    }
    FSetElementId Add(ElementType&& e, bool* already = nullptr)
    {
        ElementType copy(MoveTemp(e));
        return AddMoved(MoveTemp(copy), already);
    }
    template <class... Args>
    FSetElementId Emplace(Args&&... args)
    {
        ElementType e(Forward<Args>(args)...);
        return AddMoved(MoveTemp(e), nullptr);
    }
    ElementType& Add_GetRef(const ElementType& e) { return T.At(Add(e).Index); }
    ElementType& FindOrAdd(const ElementType& e, bool* already = nullptr)
    {
        const int32 i = T.FindIndex(e);
        if (already) *already = i != INDEX_NONE;
        if (i != INDEX_NONE) return T.At(i);
        ElementType copy(e);
        return T.At(T.Insert(MoveTemp(copy)));
    }
    bool Contains(const ElementType& e) const { return T.FindIndex(e) != INDEX_NONE; }
    ElementType* Find(const ElementType& e)
    {
        const int32 i = T.FindIndex(e);
        return i == INDEX_NONE ? nullptr : &T.At(i);
    }
    const ElementType* Find(const ElementType& e) const
    {
        const int32 i = T.FindIndex(e);
        return i == INDEX_NONE ? nullptr : &T.At(i);
    }
    FSetElementId FindId(const ElementType& e) const { return FSetElementId{T.FindIndex(e)}; }
    bool IsValidId(FSetElementId id) const { return T.IsUsed(id.Index); }
    ElementType& operator[](FSetElementId id) { return T.At(id.Index); }
    const ElementType& operator[](FSetElementId id) const { return T.At(id.Index); }
    int32 Remove(const ElementType& e)
    {
        const int32 i = T.FindIndex(e);
        if (i == INDEX_NONE) return 0;
        T.RemoveIndex(i);
        return 1;
    }
    void Remove(FSetElementId id) { T.RemoveIndex(id.Index); }
    void Reserve(int32 n) { T.Reserve(n); }
    void Reset() { T.Clear(false); }
    void Empty(int32 slack = 0)
    {
        T.Clear(true);
        if (slack) T.Reserve(slack);
    }
    void Compact() {}
    void Shrink() {}
    SIZE_T GetAllocatedSize() const { return T.AllocatedSize(); }

    template <class A>
    void Append(const TArray<ElementType, A>& items)
    {
        Reserve(Num() + items.Num());
        for (const ElementType& e : items) Add(e);
    }
    void Append(const TSet& other)
    {
        Reserve(Num() + other.Num());
        for (const ElementType& e : other) Add(e);
    }
    void Append(TArrayView<const ElementType> items)
    {
        for (const ElementType& e : items) Add(e);
    }
    void Append(std::initializer_list<ElementType> list)
    {
        for (const ElementType& e : list) Add(e);
    }

    TArray<ElementType> Array() const
    {
        TArray<ElementType> out;
        out.Reserve(Num());
        for (const ElementType& e : *this) out.Add(e);
        return out;
    }
    TSet Union(const TSet& other) const
    {
        TSet out = *this;
        out.Append(other);
        return out;
    }
    TSet Intersect(const TSet& other) const
    {
        const bool other_smaller = other.Num() < Num();
        const TSet& a = other_smaller ? other : *this;
        const TSet& b = other_smaller ? *this : other;
        TSet out;
        for (const ElementType& e : a)
            if (b.Contains(e)) out.Add(e);
        return out;
    }
    TSet Difference(const TSet& other) const
    {
        TSet out;
        for (const ElementType& e : *this)
            if (!other.Contains(e)) out.Add(e);
        return out;
    }
    bool Includes(const TSet& other) const
    {
        for (const ElementType& e : other)
            if (!Contains(e)) return false;
        return true;
    }
    template <class Pred>
    void Sort(const Pred& pred) { T.SortElements(pred); }

    TIterator CreateIterator() { return TIterator(&T, T.NextUsed(0)); }
    TConstIterator CreateConstIterator() const { return TConstIterator(&T, T.NextUsed(0)); }
    TIterator begin() { return TIterator(&T, T.NextUsed(0)); }
    TIterator end() { return TIterator(&T, T.MaxIndex()); }
    TConstIterator begin() const { return TConstIterator(&T, T.NextUsed(0)); }
    TConstIterator end() const { return TConstIterator(&T, T.MaxIndex()); }

private:
    FSetElementId AddMoved(ElementType&& e, bool* already)
    {
        const int32 i = T.FindIndex(e);
        if (already) *already = i != INDEX_NONE;
        if (i != INDEX_NONE) {
            T.At(i) = MoveTemp(e);  // replaces, keeping the position
            return FSetElementId{i};
        }
        return FSetElementId{T.Insert(MoveTemp(e))};
    }
    Table T;
};

template <class K, class V, class SetAllocator = FDefaultAllocator, class KeyFuncs = DefaultKeyFuncs_Unused>
class TMap {
public:
    typedef K KeyType;
    typedef V ValueType;
    typedef TPair<K, V> ElementType;

protected:
    typedef ages::portcore::SparseTable<ElementType, ages::portcore::PairKey<K, V>> Table;
    template <class TableT, class Elem, class KT, class VT>
    class MapIter : public ages::portcore::SparseIter<TableT, Elem> {
    public:
        using ages::portcore::SparseIter<TableT, Elem>::SparseIter;
        KT& Key() const { return (**this).Key; }
        VT& Value() const { return (**this).Value; }
    };

public:
    typedef MapIter<Table, ElementType, const K, V> TIterator;
    typedef MapIter<const Table, const ElementType, const K, const V> TConstIterator;

    TMap() = default;
    TMap(std::initializer_list<ElementType> list) { for (const ElementType& p : list) Add(p.Key, p.Value); }

    int32 Num() const { return T.Num(); }
    bool IsEmpty() const { return T.Num() == 0; }

    V& Add(const K& key, const V& value) { return Set(K(key), V(value)); }
    V& Add(const K& key, V&& value) { return Set(K(key), MoveTemp(value)); }
    V& Add(K&& key, const V& value) { return Set(MoveTemp(key), V(value)); }
    V& Add(K&& key, V&& value) { return Set(MoveTemp(key), MoveTemp(value)); }
    V& Add(const K& key) { return Set(K(key), V()); }
    V& Add(const ElementType& p) { return Set(K(p.Key), V(p.Value)); }
    template <class KA, class VA>
    V& Emplace(KA&& key, VA&& value) { return Set(K(Forward<KA>(key)), V(Forward<VA>(value))); }
    V& Emplace(const K& key) { return Set(K(key), V()); }
    V& Add_GetRef(const K& key, const V& value) { return Add(key, value); }

    V* Find(const K& key)
    {
        const int32 i = T.FindIndex(key);
        return i == INDEX_NONE ? nullptr : &T.At(i).Value;
    }
    const V* Find(const K& key) const
    {
        const int32 i = T.FindIndex(key);
        return i == INDEX_NONE ? nullptr : &T.At(i).Value;
    }
    V& FindOrAdd(const K& key)
    {
        const int32 i = T.FindIndex(key);
        if (i != INDEX_NONE) return T.At(i).Value;
        return T.At(T.Insert(ElementType(K(key), V()))).Value;
    }
    V& FindOrAdd(const K& key, const V& value)
    {
        const int32 i = T.FindIndex(key);
        if (i != INDEX_NONE) return T.At(i).Value;
        return T.At(T.Insert(ElementType(K(key), V(value)))).Value;
    }
    V FindRef(const K& key) const
    {
        const V* v = Find(key);
        return v ? *v : V();
    }
    V& FindChecked(const K& key)
    {
        V* v = Find(key);
        check(v);
        return *v;
    }
    const V& FindChecked(const K& key) const
    {
        const V* v = Find(key);
        check(v);
        return *v;
    }
    V& operator[](const K& key) { return FindChecked(key); }
    const V& operator[](const K& key) const { return FindChecked(key); }
    const K* FindKey(const V& value) const
    {
        for (const ElementType& p : *this)
            if (p.Value == value) return &p.Key;
        return nullptr;
    }
    bool Contains(const K& key) const { return T.FindIndex(key) != INDEX_NONE; }
    int32 Remove(const K& key)
    {
        int32 n = 0;
        for (int32 i = T.FindIndex(key); i != INDEX_NONE; i = T.FindIndex(key)) {
            T.RemoveIndex(i);
            ++n;
        }
        return n;
    }
    bool RemoveAndCopyValue(const K& key, V& out)
    {
        const int32 i = T.FindIndex(key);
        if (i == INDEX_NONE) return false;
        out = MoveTemp(T.At(i).Value);
        T.RemoveIndex(i);
        return true;
    }
    V FindAndRemoveChecked(const K& key)
    {
        const int32 i = T.FindIndex(key);
        check(i != INDEX_NONE);
        V out = MoveTemp(T.At(i).Value);
        T.RemoveIndex(i);
        return out;
    }
    void Reserve(int32 n) { T.Reserve(n); }
    void Reset() { T.Clear(false); }
    void Empty(int32 slack = 0)
    {
        T.Clear(true);
        if (slack) T.Reserve(slack);
    }
    void Compact() {}
    void Shrink() {}
    SIZE_T GetAllocatedSize() const { return T.AllocatedSize(); }

    template <class A>
    int32 GetKeys(TArray<K, A>& out) const
    {
        out.Reset();
        TSet<K> seen;
        for (const ElementType& p : *this) {
            bool already = false;
            seen.Add(p.Key, &already);
            if (!already) out.Add(p.Key);
        }
        return out.Num();
    }
    int32 GetKeys(TSet<K>& out) const
    {
        out.Reset();
        for (const ElementType& p : *this) out.Add(p.Key);
        return out.Num();
    }
    template <class A>
    void GenerateKeyArray(TArray<K, A>& out) const
    {
        out.Reset(Num());
        for (const ElementType& p : *this) out.Add(p.Key);
    }
    template <class A>
    void GenerateValueArray(TArray<V, A>& out) const
    {
        out.Reset(Num());
        for (const ElementType& p : *this) out.Add(p.Value);
    }
    void Append(const TMap& other)
    {
        for (const ElementType& p : other) Add(p.Key, p.Value);
    }
    template <class Pred>
    void KeySort(const Pred& pred)
    {
        T.SortElements([&](const ElementType& a, const ElementType& b) { return pred(a.Key, b.Key); });
    }
    template <class Pred>
    void ValueSort(const Pred& pred)
    {
        T.SortElements([&](const ElementType& a, const ElementType& b) { return pred(a.Value, b.Value); });
    }

    TIterator CreateIterator() { return TIterator(&T, T.NextUsed(0)); }
    TConstIterator CreateConstIterator() const { return TConstIterator(&T, T.NextUsed(0)); }
    TIterator begin() { return TIterator(&T, T.NextUsed(0)); }
    TIterator end() { return TIterator(&T, T.MaxIndex()); }
    TConstIterator begin() const { return TConstIterator(&T, T.NextUsed(0)); }
    TConstIterator end() const { return TConstIterator(&T, T.MaxIndex()); }

protected:
    V& Set(K&& key, V&& value)
    {
        const int32 i = T.FindIndex(key);
        if (i != INDEX_NONE) {
            ElementType& e = T.At(i);
            e.Value = MoveTemp(value);
            return e.Value;
        }
        return T.At(T.Insert(ElementType(MoveTemp(key), MoveTemp(value)))).Value;
    }
    Table T;
};

template <class K, class V, class SetAllocator = FDefaultAllocator, class KeyFuncs = DefaultKeyFuncs_Unused>
class TMultiMap : public TMap<K, V, SetAllocator, KeyFuncs> {
    typedef TMap<K, V, SetAllocator, KeyFuncs> Base;
    typedef typename Base::ElementType ElementType;
    typedef typename Base::Table Table;
    using Base::T;

public:
    class TKeyIterator {
    public:
        TKeyIterator(Table* t, const K& key) : Tb(t), Key_(key), I(t->FindIndex(key)) { Advance(); }
        explicit operator bool() const { return I != INDEX_NONE; }
        TKeyIterator& operator++()
        {
            I = Next;
            Advance();
            return *this;
        }
        const K& Key() const { return Tb->At(I).Key; }
        V& Value() const { return Tb->At(I).Value; }
        void RemoveCurrent() { Tb->RemoveIndex(I); }

    private:
        void Advance() { Next = I == INDEX_NONE ? INDEX_NONE : Tb->FindNext(Key_, I); }
        Table* Tb;
        K Key_;
        int32 I;
        int32 Next;
    };
    class TConstKeyIterator {
    public:
        TConstKeyIterator(const Table* t, const K& key) : Tb(t), Key_(key), I(t->FindIndex(key)) {}
        explicit operator bool() const { return I != INDEX_NONE; }
        TConstKeyIterator& operator++()
        {
            I = Tb->FindNext(Key_, I);
            return *this;
        }
        const K& Key() const { return Tb->At(I).Key; }
        const V& Value() const { return Tb->At(I).Value; }

    private:
        const Table* Tb;
        K Key_;
        int32 I;
    };
    TKeyIterator CreateKeyIterator(const K& key) { return TKeyIterator(&T, key); }
    TConstKeyIterator CreateConstKeyIterator(const K& key) const { return TConstKeyIterator(&T, key); }

    V& Add(const K& key, const V& value) { return T.At(T.Insert(ElementType(K(key), V(value)))).Value; }
    V& Add(const K& key, V&& value) { return T.At(T.Insert(ElementType(K(key), MoveTemp(value)))).Value; }
    V& Add(const K& key) { return Add(key, V()); }
    template <class KA, class VA>
    V& Emplace(KA&& key, VA&& value) { return Add(K(Forward<KA>(key)), V(Forward<VA>(value))); }
    V& AddUnique(const K& key, const V& value)
    {
        if (V* v = FindPair(key, value)) return *v;
        return Add(key, value);
    }
    V* FindPair(const K& key, const V& value)
    {
        for (TKeyIterator it(&T, key); it; ++it)
            if (it.Value() == value) return &it.Value();
        return nullptr;
    }
    bool Contains(const K& key) const { return T.FindIndex(key) != INDEX_NONE; }
    bool Contains(const K& key, const V& value) const
    {
        for (TConstKeyIterator it(&T, key); it; ++it)
            if (it.Value() == value) return true;
        return false;
    }
    int32 Num() const { return T.Num(); }
    int32 Num(const K& key) const
    {
        int32 n = 0;
        for (TConstKeyIterator it(&T, key); it; ++it) ++n;
        return n;
    }
    // Chain order (most recently added first); MaintainOrder reverses it.
    template <class A>
    void MultiFind(const K& key, TArray<V, A>& out, bool maintain_order = false) const
    {
        const int32 first = out.Num();
        for (TConstKeyIterator it(&T, key); it; ++it) out.Add(it.Value());
        if (maintain_order) {
            for (int32 a = first, b = out.Num() - 1; a < b; ++a, --b) out.Swap(a, b);
        }
    }
    int32 RemoveSingle(const K& key, const V& value)
    {
        for (TKeyIterator it(&T, key); it; ++it) {
            if (it.Value() == value) {
                it.RemoveCurrent();
                return 1;
            }
        }
        return 0;
    }
    int32 Remove(const K& key) { return Base::Remove(key); }
    int32 Remove(const K& key, const V& value)
    {
        int32 n = 0;
        while (RemoveSingle(key, value)) ++n;
        return n;
    }
};

#endif
