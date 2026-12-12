// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// TArray, TArrayView, TStaticArray, TIndirectArray, TBitArray with the element
// order semantics of Unreal's containers. Like them, elements are relocated
// bitwise when storage grows or elements shift.
#ifndef AGES_PORTCORE_ARRAY_HPP
#define AGES_PORTCORE_ARRAY_HPP

#include <initializer_list>

#include "ages/portcore/sort.hpp"

enum class EAllowShrinking { No, Yes, Default = Yes };

struct FDefaultAllocator {
    static constexpr int32 NumInline = 0;
    static constexpr bool bFixed = false;
};
template <int32 N, class Secondary = FDefaultAllocator>
struct TInlineAllocator {
    static constexpr int32 NumInline = N;
    static constexpr bool bFixed = false;
};
template <int32 N>
struct TFixedAllocator {
    static constexpr int32 NumInline = N;
    static constexpr bool bFixed = true;
};
typedef FDefaultAllocator FHeapAllocator;
typedef FDefaultAllocator TMemStackAllocator_Unused;
template <int32 Alignment = 16>
using TMemStackAllocator = FDefaultAllocator;
template <int32 Alignment>
using TAlignedHeapAllocator = FDefaultAllocator;

namespace ages {
namespace portcore {

template <class T, int32 N>
struct InlineStore {
    alignas(T) unsigned char Bytes[sizeof(T) * N];
    T* ptr() { return reinterpret_cast<T*>(Bytes); }
    const T* ptr() const { return reinterpret_cast<const T*>(Bytes); }
};
template <class T>
struct InlineStore<T, 0> {
    T* ptr() { return nullptr; }
    const T* ptr() const { return nullptr; }
};

template <class T>
inline void relocate(T* dst, T* src, int64 n)
{
    if (n > 0 && dst && src) memmove(static_cast<void*>(dst), static_cast<const void*>(src), sizeof(T) * (size_t)n);
}
template <class T>
inline void destroy_range(T* p, int64 n)
{
    if constexpr (!std::is_trivially_destructible_v<T>) {
        for (int64 i = 0; i < n; ++i) p[i].~T();
    } else {
        (void)p;
        (void)n;
    }
}
template <class T>
inline void construct_copy(T* dst, const T* src, int64 n)
{
    if constexpr (std::is_trivially_copyable_v<T>) {
        if (n > 0 && dst && src) memcpy(static_cast<void*>(dst), static_cast<const void*>(src), sizeof(T) * (size_t)n);
    } else {
        for (int64 i = 0; i < n; ++i) ::new (static_cast<void*>(dst + i)) T(src[i]);
    }
}
template <class T>
inline void construct_default(T* p, int64 n)
{
    // Value-initialisation: UE zeroes plain types when default constructing items.
    for (int64 i = 0; i < n; ++i) ::new (static_cast<void*>(p + i)) T();
}

// Predicate adaptor: arrays of pointers sort by the pointees, as UE's TArray does.
template <class T, class P>
struct DerefLess {
    P& Pred;
    bool operator()(const T& a, const T& b) const
    {
        if constexpr (std::is_pointer_v<T> && !std::is_invocable_v<P&, const T&, const T&>) return Pred(*a, *b);
        else if constexpr (std::is_pointer_v<T> && std::is_invocable_v<P&, std::remove_pointer_t<T>&, std::remove_pointer_t<T>&>) return Pred(*a, *b);
        else return Pred(a, b);
    }
};
template <class T>
struct DefaultLess {
    bool operator()(const T& a, const T& b) const
    {
        if constexpr (std::is_pointer_v<T>) return *a < *b;
        else return a < b;
    }
};

}  // namespace portcore
}  // namespace ages

template <class ElementType, class SizeT = int32>
class TArrayView;

template <class InElementType, class InAllocator = FDefaultAllocator>
class TArray {
    template <class, class>
    friend class TArray;

public:
    typedef InElementType ElementType;
    typedef InAllocator Allocator;
    typedef int32 SizeType;
    static constexpr int32 NumInline = InAllocator::NumInline;

    TArray() : Heap(nullptr), ArrayNum(0), ArrayMax(NumInline) {}
    TArray(std::initializer_list<ElementType> list) : TArray() { Append(list.begin(), (int32)list.size()); }
    TArray(const ElementType* ptr, SizeType count) : TArray() { Append(ptr, count); }
    SIZE_T NumBytes() const { return (SIZE_T)ArrayNum * sizeof(ElementType); }

    TArray(const TArray& other) : TArray() { Append(other.GetData(), other.Num()); }
    template <class OtherElement, class OtherAllocator>
    explicit TArray(const TArray<OtherElement, OtherAllocator>& other) : TArray()
    {
        Reserve(other.Num());
        for (int32 i = 0; i < other.Num(); ++i) Emplace(other[i]);
    }
    template <class OtherElement, class OtherSize>
    explicit TArray(const TArrayView<OtherElement, OtherSize>& view) : TArray()
    {
        Reserve((int32)view.Num());
        for (int32 i = 0; i < (int32)view.Num(); ++i) Emplace(view[i]);
    }
    TArray(TArray&& other) noexcept : TArray() { MoveFrom(other); }
    ~TArray()
    {
        ages::portcore::destroy_range(GetData(), ArrayNum);
        if (Heap) FMemory::Free(Heap);
    }

    TArray& operator=(const TArray& other)
    {
        if (this != &other) {
            Reset(other.Num());
            Append(other.GetData(), other.Num());
        }
        return *this;
    }
    template <class OtherAllocator>
    TArray& operator=(const TArray<ElementType, OtherAllocator>& other)
    {
        Reset(other.Num());
        Append(other.GetData(), other.Num());
        return *this;
    }
    template <class OtherSize>
    TArray& operator=(const TArrayView<const ElementType, OtherSize>& view)
    {
        Reset((int32)view.Num());
        Append(view.GetData(), (int32)view.Num());
        return *this;
    }
    TArray& operator=(std::initializer_list<ElementType> list)
    {
        Reset((int32)list.size());
        Append(list.begin(), (int32)list.size());
        return *this;
    }
    TArray& operator=(TArray&& other) noexcept
    {
        if (this != &other) {
            Empty();
            MoveFrom(other);
        }
        return *this;
    }

    /* ---- access ---------------------------------------------------------- */
    ElementType* GetData() { return Heap ? Heap : Inline.ptr(); }
    const ElementType* GetData() const { return Heap ? Heap : Inline.ptr(); }
    SizeType Num() const { return ArrayNum; }
    SizeType Max() const { return ArrayMax; }
    SizeType GetSlack() const { return ArrayMax - ArrayNum; }
    bool IsEmpty() const { return ArrayNum == 0; }
    static constexpr uint32 GetTypeSize() { return sizeof(ElementType); }
    SIZE_T GetAllocatedSize() const { return Heap ? (SIZE_T)ArrayMax * sizeof(ElementType) : 0; }
    bool IsValidIndex(SizeType i) const { return i >= 0 && i < ArrayNum; }
    void RangeCheck(SizeType i) const { checkfSlow(IsValidIndex(i), "array index %d of %d", i, ArrayNum); (void)i; }
    ElementType& operator[](SizeType i) { RangeCheck(i); return GetData()[i]; }
    const ElementType& operator[](SizeType i) const { RangeCheck(i); return GetData()[i]; }
    ElementType& Last(SizeType from_end = 0) { RangeCheck(ArrayNum - from_end - 1); return GetData()[ArrayNum - from_end - 1]; }
    const ElementType& Last(SizeType from_end = 0) const { RangeCheck(ArrayNum - from_end - 1); return GetData()[ArrayNum - from_end - 1]; }
    ElementType& Top() { return Last(); }
    const ElementType& Top() const { return Last(); }

    ElementType* begin() { return GetData(); }
    ElementType* end() { return GetData() + ArrayNum; }
    const ElementType* begin() const { return GetData(); }
    const ElementType* end() const { return GetData() + ArrayNum; }

    template <class ArrayT, class ElemT>
    struct TIter {
        ArrayT* A;
        int32 I;
        explicit operator bool() const { return I >= 0 && I < A->Num(); }
        TIter& operator++() { ++I; return *this; }
        ElemT& operator*() const { return (*A)[I]; }
        ElemT* operator->() const { return &(*A)[I]; }
        int32 GetIndex() const { return I; }
        void RemoveCurrent() { A->RemoveAt(I); --I; }
        void RemoveCurrentSwap() { A->RemoveAtSwap(I); --I; }
    };
    typedef TIter<TArray, ElementType> TIterator;
    typedef TIter<const TArray, const ElementType> TConstIterator;
    TIterator CreateIterator() { return TIterator{this, 0}; }
    TConstIterator CreateConstIterator() const { return TConstIterator{this, 0}; }

    /* ---- size ------------------------------------------------------------ */
    void Reserve(SizeType n)
    {
        if (n > ArrayMax) Reallocate(n);
    }
    void Empty(SizeType slack = 0)
    {
        ages::portcore::destroy_range(GetData(), ArrayNum);
        ArrayNum = 0;
        Reallocate(slack > NumInline ? slack : NumInline);
    }
    void Reset(SizeType new_size = 0)
    {
        if (new_size <= ArrayMax) {
            ages::portcore::destroy_range(GetData(), ArrayNum);
            ArrayNum = 0;
        } else {
            Empty(new_size);
        }
    }
    void Shrink()
    {
        const SizeType want = ArrayNum > NumInline ? ArrayNum : NumInline;
        if (want != ArrayMax) Reallocate(want);
    }
    void SetNum(SizeType n, EAllowShrinking = EAllowShrinking::Yes)
    {
        if (n > ArrayNum) {
            const SizeType first = ArrayNum;
            AddUninitialized(n - first);
            ages::portcore::construct_default(GetData() + first, n - first);
        } else if (n < ArrayNum && n >= 0) {
            ages::portcore::destroy_range(GetData() + n, ArrayNum - n);
            ArrayNum = n;
        }
    }
    void SetNumZeroed(SizeType n, EAllowShrinking shrink = EAllowShrinking::Yes)
    {
        if (n > ArrayNum) AddZeroed(n - ArrayNum);
        else SetNum(n, shrink);
    }
    void SetNumUninitialized(SizeType n, EAllowShrinking shrink = EAllowShrinking::Yes)
    {
        if (n > ArrayNum) AddUninitialized(n - ArrayNum);
        else SetNum(n, shrink);
    }
    void SetNumUnsafeInternal(SizeType n) { ArrayNum = n; }
    void Init(const ElementType& value, SizeType n)
    {
        const ElementType copy(value);
        Reset(n);
        AddUninitialized(n);
        for (SizeType i = 0; i < n; ++i) ::new (static_cast<void*>(GetData() + i)) ElementType(copy);
    }

    /* ---- adding ---------------------------------------------------------- */
    SizeType AddUninitialized(SizeType count = 1)
    {
        checkSlow(count >= 0);
        const SizeType old = ArrayNum;
        const int64 want = (int64)old + count;
        if (want > ArrayMax) Grow(want);
        ArrayNum = (SizeType)want;
        return old;
    }
    SizeType AddZeroed(SizeType count = 1)
    {
        const SizeType i = AddUninitialized(count);
        FMemory::Memzero(static_cast<void*>(GetData() + i), sizeof(ElementType) * (size_t)count);
        return i;
    }
    SizeType AddDefaulted(SizeType count = 1)
    {
        const SizeType i = AddUninitialized(count);
        ages::portcore::construct_default(GetData() + i, count);
        return i;
    }
    ElementType& AddDefaulted_GetRef() { return GetData()[AddDefaulted()]; }
    ElementType& AddZeroed_GetRef() { return GetData()[AddZeroed()]; }
    ElementType& AddUninitialized_GetRef() { return GetData()[AddUninitialized()]; }

    SizeType Add(const ElementType& item)
    {
        if (IsInside(&item)) {
            ElementType copy(item);
            return Emplace(MoveTemp(copy));
        }
        return Emplace(item);
    }
    SizeType Add(ElementType&& item)
    {
        if (IsInside(&item)) {
            ElementType copy(MoveTemp(item));
            return Emplace(MoveTemp(copy));
        }
        return Emplace(MoveTemp(item));
    }
    ElementType& Add_GetRef(const ElementType& item) { const SizeType i = Add(item); return GetData()[i]; }
    ElementType& Add_GetRef(ElementType&& item) { const SizeType i = Add(MoveTemp(item)); return GetData()[i]; }
    template <class... Args>
    SizeType Emplace(Args&&... args)
    {
        const SizeType i = AddUninitialized(1);
        ::new (static_cast<void*>(GetData() + i)) ElementType(Forward<Args>(args)...);
        return i;
    }
    template <class... Args>
    ElementType& Emplace_GetRef(Args&&... args)
    {
        const SizeType i = Emplace(Forward<Args>(args)...);
        return GetData()[i];
    }
    SizeType Push(const ElementType& item) { return Add(item); }
    SizeType Push(ElementType&& item) { return Add(MoveTemp(item)); }
    SizeType AddUnique(const ElementType& item)
    {
        SizeType i;
        if (Find(item, i)) return i;
        return Add(item);
    }
    SizeType AddUnique(ElementType&& item)
    {
        SizeType i;
        if (Find(item, i)) return i;
        return Add(MoveTemp(item));
    }
    void Append(const ElementType* ptr, SizeType count)
    {
        if (count <= 0) return;
        checkSlow(!IsInside(ptr));
        const SizeType i = AddUninitialized(count);
        ages::portcore::construct_copy(GetData() + i, ptr, count);
    }
    template <class OtherElement, class OtherAllocator>
    void Append(const TArray<OtherElement, OtherAllocator>& other)
    {
        checkSlow((const void*)&other != (const void*)this);
        Reserve(ArrayNum + other.Num());
        for (SizeType i = 0; i < other.Num(); ++i) Emplace(other[i]);
    }
    template <class OtherElement, class OtherSize>
    void Append(const TArrayView<OtherElement, OtherSize>& view)
    {
        Reserve(ArrayNum + (SizeType)view.Num());
        for (SizeType i = 0; i < (SizeType)view.Num(); ++i) Emplace(view[i]);
    }
    void Append(std::initializer_list<ElementType> list) { Append(list.begin(), (SizeType)list.size()); }
    void Append(TArray&& other)
    {
        checkSlow(&other != this);
        const SizeType n = other.ArrayNum;
        const SizeType i = AddUninitialized(n);
        ages::portcore::relocate(GetData() + i, other.GetData(), n);
        other.ArrayNum = 0;
        other.Empty();
    }
    template <class Other>
    TArray& operator+=(const Other& other) { Append(other); return *this; }
    TArray& operator+=(std::initializer_list<ElementType> list) { Append(list); return *this; }

    SizeType Insert(const ElementType& item, SizeType index)
    {
        ElementType copy(item);
        MakeGap(index, 1);
        ::new (static_cast<void*>(GetData() + index)) ElementType(MoveTemp(copy));
        return index;
    }
    SizeType Insert(ElementType&& item, SizeType index)
    {
        ElementType copy(MoveTemp(item));
        MakeGap(index, 1);
        ::new (static_cast<void*>(GetData() + index)) ElementType(MoveTemp(copy));
        return index;
    }
    SizeType Insert(const ElementType* ptr, SizeType count, SizeType index)
    {
        MakeGap(index, count);
        ages::portcore::construct_copy(GetData() + index, ptr, count);
        return index;
    }
    template <class OtherAllocator>
    SizeType Insert(const TArray<ElementType, OtherAllocator>& other, SizeType index)
    {
        return Insert(other.GetData(), other.Num(), index);
    }
    SizeType Insert(std::initializer_list<ElementType> list, SizeType index)
    {
        return Insert(list.begin(), (SizeType)list.size(), index);
    }
    template <class... Args>
    SizeType EmplaceAt(SizeType index, Args&&... args)
    {
        MakeGap(index, 1);
        ::new (static_cast<void*>(GetData() + index)) ElementType(Forward<Args>(args)...);
        return index;
    }
    void InsertDefaulted(SizeType index, SizeType count = 1)
    {
        MakeGap(index, count);
        ages::portcore::construct_default(GetData() + index, count);
    }
    void InsertZeroed(SizeType index, SizeType count = 1)
    {
        MakeGap(index, count);
        FMemory::Memzero(static_cast<void*>(GetData() + index), sizeof(ElementType) * (size_t)count);
    }

    /* ---- removing -------------------------------------------------------- */
    void RemoveAt(SizeType index, SizeType count = 1, EAllowShrinking = EAllowShrinking::Yes)
    {
        if (count <= 0) return;
        check(index >= 0 && index + count <= ArrayNum);
        ElementType* d = GetData();
        ages::portcore::destroy_range(d + index, count);
        ages::portcore::relocate(d + index, d + index + count, ArrayNum - index - count);
        ArrayNum -= count;
    }
    void RemoveAt(SizeType index, EAllowShrinking shrink) { RemoveAt(index, 1, shrink); }
    void RemoveAtSwap(SizeType index, SizeType count = 1, EAllowShrinking = EAllowShrinking::Yes)
    {
        if (count <= 0) return;
        check(index >= 0 && index + count <= ArrayNum);
        ElementType* d = GetData();
        ages::portcore::destroy_range(d + index, count);
        const SizeType after = ArrayNum - index - count;
        const SizeType move = after < count ? after : count;
        ages::portcore::relocate(d + index, d + ArrayNum - move, move);
        ArrayNum -= count;
    }
    void RemoveAtSwap(SizeType index, EAllowShrinking shrink) { RemoveAtSwap(index, 1, shrink); }
    ElementType Pop(EAllowShrinking = EAllowShrinking::Yes)
    {
        check(ArrayNum > 0);
        ElementType* d = GetData();
        ElementType v(MoveTemp(d[ArrayNum - 1]));
        ages::portcore::destroy_range(d + ArrayNum - 1, 1);
        --ArrayNum;
        return v;
    }
    // Removes every match, keeping order. Returns the number removed.
    template <class Pred>
    SizeType RemoveAll(const Pred& pred)
    {
        ElementType* d = GetData();
        SizeType out = 0;
        for (SizeType i = 0; i < ArrayNum; ++i) {
            if (pred(d[i])) {
                ages::portcore::destroy_range(d + i, 1);
            } else {
                if (out != i) ages::portcore::relocate(d + out, d + i, 1);
                ++out;
            }
        }
        const SizeType removed = ArrayNum - out;
        ArrayNum = out;
        return removed;
    }
    SizeType Remove(const ElementType& item)
    {
        const ElementType copy(item);
        return RemoveAll([&copy](const ElementType& e) { return e == copy; });
    }
    template <class Pred>
    void RemoveAllSwap(const Pred& pred, EAllowShrinking = EAllowShrinking::Yes)
    {
        for (SizeType i = 0; i < ArrayNum;) {
            if (pred(GetData()[i])) RemoveAtSwap(i);
            else ++i;
        }
    }
    SizeType RemoveSwap(const ElementType& item, EAllowShrinking = EAllowShrinking::Yes)
    {
        const ElementType copy(item);
        const SizeType before = ArrayNum;
        RemoveAllSwap([&copy](const ElementType& e) { return e == copy; });
        return before - ArrayNum;
    }
    SizeType RemoveSingle(const ElementType& item)
    {
        const SizeType i = Find(item);
        if (i == INDEX_NONE) return 0;
        RemoveAt(i);
        return 1;
    }
    SizeType RemoveSingleSwap(const ElementType& item, EAllowShrinking = EAllowShrinking::Yes)
    {
        const SizeType i = Find(item);
        if (i == INDEX_NONE) return 0;
        RemoveAtSwap(i);
        return 1;
    }

    /* ---- search ---------------------------------------------------------- */
    template <class Key>
    SizeType IndexOfByKey(const Key& key) const
    {
        const ElementType* d = GetData();
        for (SizeType i = 0; i < ArrayNum; ++i)
            if (d[i] == key) return i;
        return INDEX_NONE;
    }
    SizeType Find(const ElementType& item) const { return IndexOfByKey(item); }
    SizeType IndexOf(const ElementType& item) const { return IndexOfByKey(item); }
    bool Find(const ElementType& item, SizeType& index) const
    {
        index = IndexOfByKey(item);
        return index != INDEX_NONE;
    }
    SizeType FindLast(const ElementType& item) const
    {
        for (SizeType i = ArrayNum - 1; i >= 0; --i)
            if (GetData()[i] == item) return i;
        return INDEX_NONE;
    }
    bool Contains(const ElementType& item) const { return IndexOfByKey(item) != INDEX_NONE; }
    template <class Pred>
    bool ContainsByPredicate(const Pred& pred) const { return IndexOfByPredicate(pred) != INDEX_NONE; }
    template <class Pred>
    SizeType IndexOfByPredicate(const Pred& pred) const
    {
        for (SizeType i = 0; i < ArrayNum; ++i)
            if (pred(GetData()[i])) return i;
        return INDEX_NONE;
    }
    template <class Pred>
    ElementType* FindByPredicate(const Pred& pred)
    {
        const SizeType i = IndexOfByPredicate(pred);
        return i == INDEX_NONE ? nullptr : GetData() + i;
    }
    template <class Pred>
    const ElementType* FindByPredicate(const Pred& pred) const
    {
        const SizeType i = IndexOfByPredicate(pred);
        return i == INDEX_NONE ? nullptr : GetData() + i;
    }
    template <class Key>
    ElementType* FindByKey(const Key& key)
    {
        const SizeType i = IndexOfByKey(key);
        return i == INDEX_NONE ? nullptr : GetData() + i;
    }
    template <class Pred>
    TArray<ElementType> FilterByPredicate(const Pred& pred) const
    {
        TArray<ElementType> out;
        for (const ElementType& e : *this)
            if (pred(e)) out.Add(e);
        return out;
    }

    bool operator==(const TArray& other) const
    {
        if (ArrayNum != other.ArrayNum) return false;
        for (SizeType i = 0; i < ArrayNum; ++i)
            if (!(GetData()[i] == other.GetData()[i])) return false;
        return true;
    }
    bool operator!=(const TArray& other) const { return !(*this == other); }

    /* ---- order ----------------------------------------------------------- */
    void Swap(SizeType a, SizeType b)
    {
        if (a != b) SwapMemory(a, b);
    }
    void SwapMemory(SizeType a, SizeType b)
    {
        alignas(ElementType) unsigned char tmp[sizeof(ElementType)];
        ElementType* d = GetData();
        memcpy(tmp, static_cast<const void*>(d + a), sizeof(ElementType));
        memcpy(static_cast<void*>(d + a), static_cast<const void*>(d + b), sizeof(ElementType));
        memcpy(static_cast<void*>(d + b), tmp, sizeof(ElementType));
    }
    void Sort() { ages::portcore::sort(GetData(), ArrayNum, ages::portcore::DefaultLess<ElementType>()); }
    template <class Pred>
    void Sort(const Pred& pred)
    {
        Pred p(pred);
        ages::portcore::sort(GetData(), ArrayNum, ages::portcore::DerefLess<ElementType, Pred>{p});
    }
    void StableSort() { ages::portcore::stable_sort(GetData(), ArrayNum, ages::portcore::DefaultLess<ElementType>()); }
    template <class Pred>
    void StableSort(const Pred& pred)
    {
        Pred p(pred);
        ages::portcore::stable_sort(GetData(), ArrayNum, ages::portcore::DerefLess<ElementType, Pred>{p});
    }

    /* ---- heap ------------------------------------------------------------ */
    template <class Pred>
    void Heapify(const Pred& pred)
    {
        Pred p(pred);
        ages::portcore::heapify(GetData(), ArrayNum, ages::portcore::DerefLess<ElementType, Pred>{p});
    }
    void Heapify() { Heapify(TLessDefault()); }
    template <class Pred>
    SizeType HeapPush(const ElementType& item, const Pred& pred)
    {
        Add(item);
        Pred p(pred);
        return (SizeType)ages::portcore::heap_sift_up(GetData(), 0, ArrayNum - 1, ages::portcore::DerefLess<ElementType, Pred>{p});
    }
    template <class Pred>
    SizeType HeapPush(ElementType&& item, const Pred& pred)
    {
        Add(MoveTemp(item));
        Pred p(pred);
        return (SizeType)ages::portcore::heap_sift_up(GetData(), 0, ArrayNum - 1, ages::portcore::DerefLess<ElementType, Pred>{p});
    }
    SizeType HeapPush(const ElementType& item) { return HeapPush(item, TLessDefault()); }
    SizeType HeapPush(ElementType&& item) { return HeapPush(MoveTemp(item), TLessDefault()); }
    template <class Pred>
    void HeapPop(ElementType& out, const Pred& pred, EAllowShrinking = EAllowShrinking::Yes)
    {
        out = MoveTemp(GetData()[0]);
        HeapPopDiscard(pred);
    }
    void HeapPop(ElementType& out, EAllowShrinking shrink = EAllowShrinking::Yes) { HeapPop(out, TLessDefault(), shrink); }
    template <class Pred>
    void HeapPopDiscard(const Pred& pred, EAllowShrinking = EAllowShrinking::Yes)
    {
        RemoveAtSwap(0);
        Pred p(pred);
        ages::portcore::heap_sift_down(GetData(), 0, ArrayNum, ages::portcore::DerefLess<ElementType, Pred>{p});
    }
    void HeapPopDiscard(EAllowShrinking shrink = EAllowShrinking::Yes) { HeapPopDiscard(TLessDefault(), shrink); }
    template <class Pred>
    void HeapRemoveAt(SizeType index, const Pred& pred, EAllowShrinking = EAllowShrinking::Yes)
    {
        RemoveAtSwap(index);
        if (index >= ArrayNum) return;
        Pred p(pred);
        ages::portcore::DerefLess<ElementType, Pred> less{p};
        ages::portcore::heap_sift_down(GetData(), index, ArrayNum, less);
        ages::portcore::heap_sift_up(GetData(), 0, index, less);
    }
    template <class Pred>
    void HeapSort(const Pred& pred)
    {
        Pred p(pred);
        ages::portcore::heap_sort(GetData(), ArrayNum, ages::portcore::DerefLess<ElementType, Pred>{p});
    }
    const ElementType& HeapTop() const { return GetData()[0]; }
    ElementType& HeapTop() { return GetData()[0]; }

private:
    bool IsInside(const void* p) const
    {
        const unsigned char* b = reinterpret_cast<const unsigned char*>(GetData());
        const unsigned char* c = static_cast<const unsigned char*>(p);
        return b && c >= b && c < b + (size_t)ArrayMax * sizeof(ElementType);
    }
    void MakeGap(SizeType index, SizeType count)
    {
        check(index >= 0 && index <= ArrayNum && count >= 0);
        const SizeType old = AddUninitialized(count);
        ElementType* d = GetData();
        ages::portcore::relocate(d + index + count, d + index, old - index);
    }
    void Grow(int64 needed)
    {
        check(needed <= INT32_MAX);
        // First allocation 4, then Num + 3 Num / 8 + 16.
        int64 grown = 4;
        if (ArrayMax > 0 || needed > grown) grown = needed + 3 * needed / 8 + 16;
        if (grown > INT32_MAX) grown = INT32_MAX;
        Reallocate((SizeType)grown);
    }
    void Reallocate(SizeType new_max)
    {
        if constexpr (InAllocator::bFixed) {
            check(new_max <= NumInline);
            return;
        } else {
            if (new_max <= NumInline) {
                if (Heap) {
                    ages::portcore::relocate(Inline.ptr(), Heap, ArrayNum);
                    FMemory::Free(Heap);
                    Heap = nullptr;
                }
                ArrayMax = NumInline;
                return;
            }
            if (new_max == ArrayMax && Heap) return;
            ElementType* p = static_cast<ElementType*>(
                ages::portcore::mem_alloc(sizeof(ElementType) * (size_t)new_max, alignof(ElementType)));
            ages::portcore::relocate(p, GetData(), ArrayNum);
            if (Heap) FMemory::Free(Heap);
            Heap = p;
            ArrayMax = new_max;
        }
    }
    void MoveFrom(TArray& other)
    {
        if (other.Heap) {
            Heap = other.Heap;
            ArrayNum = other.ArrayNum;
            ArrayMax = other.ArrayMax;
        } else {
            ArrayNum = other.ArrayNum;
            ArrayMax = NumInline;
            ages::portcore::relocate(Inline.ptr(), other.Inline.ptr(), ArrayNum);
        }
        other.Heap = nullptr;
        other.ArrayNum = 0;
        other.ArrayMax = NumInline;
    }

    ElementType* Heap;  // null while the inline storage is in use
    SizeType ArrayNum;
    SizeType ArrayMax;
    ages::portcore::InlineStore<ElementType, NumInline> Inline;
};

template <class T>
using TArray64 = TArray<T, FDefaultAllocator>;

/* ---- TArrayView -------------------------------------------------------------- */
template <class InElementType, class SizeT>
class TArrayView {
public:
    typedef InElementType ElementType;
    typedef std::remove_const_t<InElementType> MutableType;
    typedef SizeT SizeType;

    TArrayView() : Data(nullptr), Count(0) {}
    TArrayView(ElementType* data, SizeType count) : Data(data), Count(count) {}
    template <size_t N>
    TArrayView(ElementType (&arr)[N]) : Data(arr), Count((SizeType)N) {}
    template <class A>
    TArrayView(TArray<MutableType, A>& arr) : Data(arr.GetData()), Count(arr.Num()) {}
    template <class A, class E = ElementType, std::enable_if_t<std::is_const_v<E>, int> = 0>
    TArrayView(const TArray<MutableType, A>& arr) : Data(arr.GetData()), Count(arr.Num()) {}
    template <class A, class E = ElementType, std::enable_if_t<std::is_const_v<E>, int> = 0>
    TArrayView(const TArray<const MutableType, A>& arr) : Data(arr.GetData()), Count(arr.Num()) {}
    template <class E = ElementType, std::enable_if_t<std::is_const_v<E>, int> = 0>
    TArrayView(const TArrayView<MutableType, SizeT>& v) : Data(v.GetData()), Count(v.Num()) {}
    template <class E = ElementType, std::enable_if_t<std::is_const_v<E>, int> = 0>
    TArrayView(std::initializer_list<MutableType> list) : Data(list.begin()), Count((SizeType)list.size()) {}

    ElementType* GetData() const { return Data; }
    SizeType Num() const { return Count; }
    bool IsEmpty() const { return Count == 0; }
    bool IsValidIndex(SizeType i) const { return i >= 0 && i < Count; }
    ElementType& operator[](SizeType i) const { checkSlow(IsValidIndex(i)); return Data[i]; }
    ElementType& Last(SizeType from_end = 0) const { return Data[Count - from_end - 1]; }
    ElementType* begin() const { return Data; }
    ElementType* end() const { return Data + Count; }
    void Sort() { ages::portcore::sort(Data, Count, ages::portcore::DefaultLess<MutableType>()); }
    template <class Pred>
    void Sort(const Pred& pred)
    {
        Pred p(pred);
        ages::portcore::sort(Data, Count, ages::portcore::DerefLess<MutableType, Pred>{p});
    }
    void StableSort() { ages::portcore::stable_sort(Data, Count, ages::portcore::DefaultLess<MutableType>()); }
    template <class Pred>
    void StableSort(const Pred& pred)
    {
        Pred p(pred);
        ages::portcore::stable_sort(Data, Count, ages::portcore::DerefLess<MutableType, Pred>{p});
    }
    SizeType Find(const MutableType& item) const
    {
        for (SizeType i = 0; i < Count; ++i)
            if (Data[i] == item) return i;
        return INDEX_NONE;
    }
    bool Contains(const MutableType& item) const { return Find(item) != INDEX_NONE; }
    TArrayView Slice(SizeType index, SizeType num) const { return TArrayView(Data + index, num); }
    TArrayView Left(SizeType num) const { return TArrayView(Data, num < Count ? num : Count); }
    TArrayView Right(SizeType num) const
    {
        const SizeType n = num < Count ? num : Count;
        return TArrayView(Data + Count - n, n);
    }
    TArrayView Mid(SizeType index) const { return TArrayView(Data + index, Count - index); }
    TArrayView RightChop(SizeType num) const
    {
        const SizeType n = num < Count ? num : Count;
        return TArrayView(Data + n, Count - n);
    }
    TArrayView Mid(SizeType index, SizeType num) const
    {
        const SizeType n = num < Count - index ? num : Count - index;
        return TArrayView(Data + index, n);
    }

private:
    ElementType* Data;
    SizeType Count;
};
template <class T>
using TConstArrayView = TArrayView<const T>;
template <class T, class A>
TArrayView<T> MakeArrayView(TArray<T, A>& a) { return TArrayView<T>(a.GetData(), a.Num()); }
template <class T, class A>
TArrayView<const T> MakeArrayView(const TArray<T, A>& a) { return TArrayView<const T>(a.GetData(), a.Num()); }
template <class T>
TArrayView<T> MakeArrayView(T* p, int32 n) { return TArrayView<T>(p, n); }

/* ---- TStaticArray ------------------------------------------------------------ */
template <class T, uint32 N>
class TStaticArray {
public:
    TStaticArray() : Elements() {}
    // Element list, as in TStaticArray<int, 3> a{x, y, z}.
    template <class... Rest, std::enable_if_t<sizeof...(Rest) + 1 == N, int> = 0>
    TStaticArray(const T& first, const Rest&... rest) : Elements{first, static_cast<T>(rest)...} {}
    template <class U>
    TStaticArray(EForceInit, const U& value) : Elements()
    {
        for (uint32 i = 0; i < N; ++i) Elements[i] = value;
    }
    T& operator[](int32 i) { checkSlow(i >= 0 && (uint32)i < N); return Elements[i]; }
    const T& operator[](int32 i) const { checkSlow(i >= 0 && (uint32)i < N); return Elements[i]; }
    static constexpr int32 Num() { return (int32)N; }
    T* GetData() { return Elements; }
    const T* GetData() const { return Elements; }
    T* begin() { return Elements; }
    T* end() { return Elements + N; }
    const T* begin() const { return Elements; }
    const T* end() const { return Elements + N; }

private:
    T Elements[N];
};

/* ---- TIndirectArray ---------------------------------------------------------- */
// An array of owned pointers.
template <class T, class A = FDefaultAllocator>
class TIndirectArray {
public:
    TIndirectArray() = default;
    TIndirectArray(const TIndirectArray& other) { Append(other); }
    TIndirectArray(TIndirectArray&& other) noexcept : Ptrs(MoveTemp(other.Ptrs)) {}
    ~TIndirectArray() { Empty(); }
    TIndirectArray& operator=(const TIndirectArray& other)
    {
        if (this != &other) {
            Empty(other.Num());
            Append(other);
        }
        return *this;
    }
    TIndirectArray& operator=(TIndirectArray&& other) noexcept
    {
        if (this != &other) {
            Empty();
            Ptrs = MoveTemp(other.Ptrs);
        }
        return *this;
    }
    void Append(const TIndirectArray& other)
    {
        for (int32 i = 0; i < other.Num(); ++i) Add(new T(other[i]));
    }
    int32 Num() const { return Ptrs.Num(); }
    bool IsEmpty() const { return Ptrs.IsEmpty(); }
    bool IsValidIndex(int32 i) const { return Ptrs.IsValidIndex(i); }
    int32 Add(T* item) { return Ptrs.Add(item); }
    void Insert(T* item, int32 index) { Ptrs.Insert(item, index); }
    void Swap(int32 a, int32 b) { Ptrs.Swap(a, b); }
    T** GetData() { return Ptrs.GetData(); }
    const T* const* GetData() const { return Ptrs.GetData(); }
    T& operator[](int32 i) { return *Ptrs[i]; }
    const T& operator[](int32 i) const { return *Ptrs[i]; }
    T& Last(int32 from_end = 0) { return *Ptrs.Last(from_end); }
    const T& Last(int32 from_end = 0) const { return *Ptrs.Last(from_end); }
    void Reserve(int32 n) { Ptrs.Reserve(n); }
    void RemoveAt(int32 index, int32 count = 1)
    {
        for (int32 i = index; i < index + count; ++i) delete Ptrs[i];
        Ptrs.RemoveAt(index, count);
    }
    void RemoveAtSwap(int32 index)
    {
        delete Ptrs[index];
        Ptrs.RemoveAtSwap(index);
    }
    void Empty(int32 slack = 0)
    {
        for (T* p : Ptrs) delete p;
        Ptrs.Empty(slack);
    }
    void Reset(int32 slack = 0)
    {
        for (T* p : Ptrs) delete p;
        Ptrs.Reset(slack);
    }
    void SetNum(int32 n)
    {
        while (Num() > n) RemoveAt(Num() - 1);
        while (Num() < n) Add(new T());
    }
    SIZE_T GetAllocatedSize() const { return Ptrs.GetAllocatedSize() + (SIZE_T)Num() * sizeof(T); }

    struct Iter {
        T* const* P;
        T& operator*() const { return **P; }
        Iter& operator++() { ++P; return *this; }
        bool operator!=(const Iter& o) const { return P != o.P; }
    };
    struct ConstIter {
        T* const* P;
        const T& operator*() const { return **P; }
        ConstIter& operator++() { ++P; return *this; }
        bool operator!=(const ConstIter& o) const { return P != o.P; }
    };
    Iter begin() { return Iter{Ptrs.GetData()}; }
    Iter end() { return Iter{Ptrs.GetData() + Num()}; }
    ConstIter begin() const { return ConstIter{Ptrs.GetData()}; }
    ConstIter end() const { return ConstIter{Ptrs.GetData() + Num()}; }

private:
    TArray<T*> Ptrs;
};

/* ---- TBitArray --------------------------------------------------------------- */
typedef FDefaultAllocator FDefaultBitArrayAllocator;
struct FBitReference {
    uint32& Word;
    uint32 Mask;
    operator bool() const { return (Word & Mask) != 0; }
    FBitReference& operator=(bool v)
    {
        if (v) Word |= Mask;
        else Word &= ~Mask;
        return *this;
    }
    FBitReference& operator=(const FBitReference& o) { return *this = (bool)o; }
};
template <class A = FDefaultBitArrayAllocator>
class TBitArray {
public:
    TBitArray() = default;
    TBitArray(bool value, int32 n) { Init(value, n); }
    void Init(bool value, int32 n)
    {
        NumBits = n;
        Words.Init(value ? 0xffffffffu : 0u, (n + 31) / 32);
    }
    int32 Num() const { return NumBits; }
    bool IsEmpty() const { return NumBits == 0; }
    int32 Add(bool value)
    {
        if (NumBits % 32 == 0) Words.Add(0u);
        (*this)[NumBits] = value;
        return NumBits++;
    }
    int32 Add(bool value, int32 count)
    {
        const int32 first = NumBits;
        for (int32 i = 0; i < count; ++i) Add(value);
        return first;
    }
    FBitReference operator[](int32 i) { return FBitReference{Words[i / 32], 1u << (i % 32)}; }
    bool operator[](int32 i) const { return (Words[i / 32] & (1u << (i % 32))) != 0; }
    void SetRange(int32 index, int32 count, bool value)
    {
        for (int32 i = index; i < index + count; ++i) (*this)[i] = value;
    }
    void SetNum(int32 n, bool value) { while (NumBits < n) Add(value); NumBits = n; Words.SetNum((n + 31) / 32); }
    void Reset() { NumBits = 0; Words.Reset(); }
    void Empty(int32 expected = 0) { NumBits = 0; Words.Empty((expected + 31) / 32); }
    void Reserve(int32 n) { Words.Reserve((n + 31) / 32); }
    int32 CountSetBits(int32 from = 0, int32 to = INDEX_NONE) const
    {
        const int32 end = to == INDEX_NONE ? NumBits : to;
        int32 count = 0;
        for (int32 i = from; i < end; ++i) count += (*this)[i] ? 1 : 0;
        return count;
    }
    int32 Find(bool value) const
    {
        for (int32 i = 0; i < NumBits; ++i)
            if ((*this)[i] == value) return i;
        return INDEX_NONE;
    }
    SIZE_T GetAllocatedSize() const { return Words.GetAllocatedSize(); }

private:
    TArray<uint32> Words;
    int32 NumBits = 0;
};

/* TConstSetBitIterator: set bits in ascending order. */
template <class A = FDefaultBitArrayAllocator>
class TConstSetBitIterator {
public:
    explicit TConstSetBitIterator(const TBitArray<A>& bits, int32 start = 0) : Bits(bits), I(start) { Skip(); }
    explicit operator bool() const { return I < Bits.Num(); }
    TConstSetBitIterator& operator++() { ++I; Skip(); return *this; }
    int32 GetIndex() const { return I; }

private:
    void Skip() { while (I < Bits.Num() && !Bits[I]) ++I; }
    const TBitArray<A>& Bits;
    int32 I;
};

#endif
