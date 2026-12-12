// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GameplayTags/Private/GameplayTagContainer.cpp (container matching);
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffectTypes.cpp
//           and Public/GameplayEffectTypes.h (FGameplayTagCountContainer)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "systems/tags/include/ages/tags_iface.hpp"

namespace ages {
namespace tags {

namespace {

uint32_t lower_bound(const uint32_t* ids, uint32_t count, uint32_t id)
{
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (ids[mid] < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

}  // namespace

bool contains(Span s, uint32_t id)
{
    const uint32_t at = lower_bound(s.ids, s.count, id);
    return id != AGES_TAG_NONE && at < s.count && s.ids[at] == id;
}

bool has_any(Span expanded_a, Span b)
{
    for (uint32_t i = 0; i < b.count; ++i)
        if (contains(expanded_a, b.ids[i])) return true;
    return false;
}
bool has_all(Span expanded_a, Span b)
{
    for (uint32_t i = 0; i < b.count; ++i)
        if (!contains(expanded_a, b.ids[i])) return false;
    return true;
}
bool has_any_exact(Span explicit_a, Span b) { return has_any(explicit_a, b); }
bool has_all_exact(Span explicit_a, Span b) { return has_all(explicit_a, b); }

void CountContainer::init(Host host)
{
    explicit_ids_.init(host);
    explicit_counts_.init(host);
    implicit_ids_.init(host);
    implicit_counts_.init(host);
}

void CountContainer::clear()
{
    explicit_ids_.clear();
    explicit_counts_.clear();
    implicit_ids_.clear();
    implicit_counts_.clear();
}

bool CountContainer::update(const Dictionary& dict, uint32_t tag, int32_t delta, Vec<CountChange>& changes)
{
    if (tag == AGES_TAG_NONE || delta == 0) return true;
    uint32_t at = lower_bound(explicit_ids_.data(), explicit_ids_.size(), tag);
    if (at < explicit_ids_.size() && explicit_ids_[at] == tag) {
        // Saturate: a loaded or script-driven count can sit at the int32 limit.
        const int64_t sum = int64_t(explicit_counts_[at]) + delta;
        explicit_counts_[at] = sum > INT32_MAX ? INT32_MAX : sum < 0 ? 0 : int32_t(sum);
        if (explicit_counts_[at] <= 0) {
            explicit_ids_.remove_at(at);
            explicit_counts_.remove_at(at);
        }
    } else if (delta > 0) {
        if (!explicit_ids_.insert(at, tag)) return false;
        if (!explicit_counts_.insert(at, delta)) {
            explicit_ids_.remove_at(at);
            return false;
        }
    } else {
        return true;  // removing a tag that is not explicitly present does nothing
    }

    // The tag and every parent take the whole delta, clamped at zero.
    uint32_t depth_guard = 0;
    for (uint32_t cur = tag; cur != AGES_TAG_NONE && depth_guard < 64; cur = dict.parent(cur), ++depth_guard) {
        at = lower_bound(implicit_ids_.data(), implicit_ids_.size(), cur);
        const bool present = at < implicit_ids_.size() && implicit_ids_[at] == cur;
        const int32_t old_count = present ? implicit_counts_[at] : 0;
        const int64_t sum = int64_t(old_count) + delta;
        const int32_t new_count = sum <= 0 ? 0 : sum > INT32_MAX ? INT32_MAX : int32_t(sum);
        if (new_count == old_count) continue;
        if (!present) {
            if (!implicit_ids_.insert(at, cur)) return false;
            if (!implicit_counts_.insert(at, new_count)) {
                implicit_ids_.remove_at(at);
                return false;
            }
        } else if (new_count == 0) {
            implicit_ids_.remove_at(at);
            implicit_counts_.remove_at(at);
        } else {
            implicit_counts_[at] = new_count;
        }
        if (!changes.push(CountChange{cur, old_count, new_count})) return false;
    }
    return true;
}

int32_t CountContainer::count(uint32_t tag) const
{
    const uint32_t at = lower_bound(implicit_ids_.data(), implicit_ids_.size(), tag);
    return at < implicit_ids_.size() && implicit_ids_[at] == tag ? implicit_counts_[at] : 0;
}

int32_t CountContainer::explicit_count(uint32_t tag) const
{
    const uint32_t at = lower_bound(explicit_ids_.data(), explicit_ids_.size(), tag);
    return at < explicit_ids_.size() && explicit_ids_[at] == tag ? explicit_counts_[at] : 0;
}

}  // namespace tags
}  // namespace ages
