// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/TriangleMesh.cpp (stands in for the
//   TArray::Sort and TMap ordering the ported cook code uses)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Heap sort: no allocation, no libstdc++. Not stable, so every caller's order is
// total (ties broken by an index), which keeps cooking deterministic.
#ifndef AGES_CLOTH_SORT_HPP
#define AGES_CLOTH_SORT_HPP

#include <stdint.h>

namespace ages {
namespace cloth {

template <class T, class Less>
void sort(T* data, uint32_t count, Less less)
{
    auto sift = [&](uint32_t root, uint32_t end) {
        while (root * 2 + 1 < end) {
            uint32_t child = root * 2 + 1;
            if (child + 1 < end && less(data[child], data[child + 1])) ++child;
            if (!less(data[root], data[child])) return;
            const T tmp = data[root];
            data[root] = data[child];
            data[child] = tmp;
            root = child;
        }
    };
    if (count < 2) return;
    for (uint32_t i = count / 2; i > 0; --i) sift(i - 1, count);
    for (uint32_t end = count - 1; end > 0; --end) {
        const T tmp = data[0];
        data[0] = data[end];
        data[end] = tmp;
        sift(0, end);
    }
}

}  // namespace cloth
}  // namespace ages

#endif
