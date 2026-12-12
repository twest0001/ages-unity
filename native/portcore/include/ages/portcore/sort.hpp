// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Sorting and binary heaps on raw ranges. All deterministic: the same input
// gives the same output on every platform (no libc qsort). Sort is unstable
// (introsort), StableSort is a merge sort.
#ifndef AGES_PORTCORE_SORT_HPP
#define AGES_PORTCORE_SORT_HPP

#include "ages/portcore/templates.hpp"

struct TLessDefault {
    template <class A, class B>
    bool operator()(const A& a, const B& b) const { return a < b; }
};
template <class T = void>
struct TLess {
    bool operator()(const T& a, const T& b) const { return a < b; }
};
template <>
struct TLess<void> : TLessDefault {};
template <class T = void>
struct TGreater {
    bool operator()(const T& a, const T& b) const { return b < a; }
};
template <>
struct TGreater<void> {
    template <class A, class B>
    bool operator()(const A& a, const B& b) const { return b < a; }
};

namespace ages {
namespace portcore {

template <class T, class P>
void insertion_sort(T* data, int64 n, P&& less)
{
    for (int64 i = 1; i < n; ++i) {
        if (!less(data[i], data[i - 1])) continue;
        T v(MoveTemp(data[i]));
        int64 j = i;
        do {
            data[j] = MoveTemp(data[j - 1]);
            --j;
        } while (j > 0 && less(v, data[j - 1]));
        data[j] = MoveTemp(v);
    }
}

// Binary heap where data[0] is the element that `less` orders first.
template <class T, class P>
void heap_sift_down(T* data, int64 index, int64 count, P&& less)
{
    for (;;) {
        const int64 left = 2 * index + 1;
        if (left >= count) return;
        const int64 right = left + 1;
        int64 best = left;
        if (right < count && less(data[right], data[left])) best = right;
        if (!less(data[best], data[index])) return;
        Swap(data[index], data[best]);
        index = best;
    }
}
template <class T, class P>
int64 heap_sift_up(T* data, int64 root, int64 index, P&& less)
{
    while (index > root) {
        const int64 parent = (index - 1) / 2;
        if (!less(data[index], data[parent])) break;
        Swap(data[index], data[parent]);
        index = parent;
    }
    return index;
}
template <class T, class P>
void heapify(T* data, int64 count, P&& less)
{
    for (int64 i = count / 2 - 1; i >= 0; --i) heap_sift_down(data, i, count, less);
}
template <class T, class P>
void heap_sort(T* data, int64 count, P&& less)
{
    auto reverse = [&less](const T& a, const T& b) { return less(b, a); };
    heapify(data, count, reverse);
    for (int64 i = count - 1; i > 0; --i) {
        Swap(data[0], data[i]);
        heap_sift_down(data, 0, i, reverse);
    }
}

template <class T, class P>
void intro_sort(T* data, int64 n, P&& less, int32 depth)
{
    while (n > 16) {
        if (depth-- <= 0) {
            heap_sort(data, n, less);
            return;
        }
        // median of three into data[0]
        const int64 mid = n / 2, last = n - 1;
        if (less(data[mid], data[0])) Swap(data[mid], data[0]);
        if (less(data[last], data[0])) Swap(data[last], data[0]);
        if (less(data[last], data[mid])) Swap(data[last], data[mid]);
        Swap(data[0], data[mid]);
        // Hoare partition with data[0] as pivot
        int64 i = 0, j = n;
        for (;;) {
            do { ++i; } while (i < n && less(data[i], data[0]));
            do { --j; } while (j > 0 && less(data[0], data[j]));
            if (i >= j) break;
            Swap(data[i], data[j]);
        }
        Swap(data[0], data[j]);
        // recurse into the smaller side, loop on the larger
        const int64 left_n = j, right_n = n - j - 1;
        if (left_n < right_n) {
            intro_sort(data, left_n, less, depth);
            data += j + 1;
            n = right_n;
        } else {
            intro_sort(data + j + 1, right_n, less, depth);
            n = left_n;
        }
    }
    insertion_sort(data, n, less);
}

template <class T, class P>
void sort(T* data, int64 n, P&& less)
{
    if (n < 2) return;
    int32 depth = 0;
    for (int64 k = n; k > 1; k >>= 1) depth += 2;
    intro_sort(data, n, less, depth);
}

template <class T, class P>
void merge_sort(T* data, T* tmp, int64 n, P&& less)
{
    if (n <= 12) {
        insertion_sort(data, n, less);
        return;
    }
    const int64 half = n / 2;
    merge_sort(data, tmp, half, less);
    merge_sort(data + half, tmp, n - half, less);
    if (!less(data[half], data[half - 1])) return;
    for (int64 i = 0; i < half; ++i) ::new (static_cast<void*>(tmp + i)) T(MoveTemp(data[i]));
    int64 a = 0, b = half, out = 0;
    while (a < half && b < n) {
        if (less(data[b], tmp[a])) data[out++] = MoveTemp(data[b++]);
        else data[out++] = MoveTemp(tmp[a++]);
    }
    while (a < half) data[out++] = MoveTemp(tmp[a++]);
    for (int64 i = 0; i < half; ++i) tmp[i].~T();
}

template <class T, class P>
void stable_sort(T* data, int64 n, P&& less)
{
    if (n < 2) return;
    T* tmp = static_cast<T*>(mem_alloc(sizeof(T) * (size_t)(n / 2 + 1), alignof(T)));
    merge_sort(data, tmp, n, less);
    mem_free(tmp);
}

}  // namespace portcore
}  // namespace ages

#endif
