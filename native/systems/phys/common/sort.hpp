// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// In-place heap sort (no libstdc++, no allocation). Our own code. Not stable: give
// less() a total order when the result must not depend on the input order.
#ifndef AGES_PHYS_COMMON_SORT_HPP
#define AGES_PHYS_COMMON_SORT_HPP

#include <stdint.h>

namespace ages {
namespace phys {
namespace core {

template <class T, class Less>
void heap_sort(T* items, uint64_t count, Less less)
{
    if (count < 2) return;
    const auto sift = [&](uint64_t root, uint64_t end) {
        const T value = items[root];
        for (;;) {
            uint64_t child = 2 * root + 1;
            if (child >= end) break;
            if (child + 1 < end && less(items[child], items[child + 1])) ++child;
            if (!less(value, items[child])) break;
            items[root] = items[child];
            root = child;
        }
        items[root] = value;
    };
    for (uint64_t i = count / 2; i-- > 0;) sift(i, count);
    for (uint64_t end = count - 1; end > 0; --end) {
        const T top = items[0];
        items[0] = items[end];
        items[end] = top;
        sift(0, end);
    }
}

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
