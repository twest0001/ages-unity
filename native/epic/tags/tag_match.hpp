// AGES: derived from Unreal Engine 5.9.0 source, release branch commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GameplayTags/Classes/GameplayTagContainer.h
//           Engine/Source/Runtime/GameplayTags/Private/GameplayTagContainer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Hierarchical tag-set matching. A set holds a tag when it contains that tag or
// any descendant of it. The hierarchy is supplied by the caller as
// `bool is_a(uint32_t tag, uint32_t ancestor_or_self)`, so the tag dictionary
// can be swapped without touching these rules.

#pragma once

#include <stdint.h>

namespace ages {
namespace tags {

// A tag set made of up to two id spans (e.g. a slot's own tags plus its
// object's instance tags), looked at as one container.
struct TagSet {
    const uint32_t* a;
    uint32_t a_count;
    const uint32_t* b;
    uint32_t b_count;
};

template <class IsA>
inline bool has_tag(const TagSet& set, uint32_t wanted, const IsA& is_a)
{
    if (wanted == 0)
        return false; // an invalid tag is never contained
    for (uint32_t i = 0; i < set.a_count; ++i)
        if (set.a[i] != 0 && is_a(set.a[i], wanted))
            return true;
    for (uint32_t i = 0; i < set.b_count; ++i)
        if (set.b[i] != 0 && is_a(set.b[i], wanted))
            return true;
    return false;
}

// False for an empty list: nothing to find.
template <class IsA>
inline bool has_any(const TagSet& set, const uint32_t* wanted, uint32_t count, const IsA& is_a)
{
    for (uint32_t i = 0; i < count; ++i)
        if (has_tag(set, wanted[i], is_a))
            return true;
    return false;
}

// True for an empty list: there were no failed checks.
template <class IsA>
inline bool has_all(const TagSet& set, const uint32_t* wanted, uint32_t count, const IsA& is_a)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!has_tag(set, wanted[i], is_a))
            return false;
    return true;
}

// The three-clause query "all of / any of / none of". An empty clause passes.
template <class IsA>
inline bool matches_query(const TagSet& set,
                          const uint32_t* all, uint32_t all_count,
                          const uint32_t* any, uint32_t any_count,
                          const uint32_t* none, uint32_t none_count,
                          const IsA& is_a)
{
    return has_all(set, all, all_count, is_a)
        && (any_count == 0 || has_any(set, any, any_count, is_a))
        && !has_any(set, none, none_count, is_a);
}

} // namespace tags
} // namespace ages
