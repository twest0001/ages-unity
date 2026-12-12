// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffect.cpp (FGameplayEffectQuery::Matches, FGameplayEffectQuery::IsEmpty)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "effects_internal.hpp"

namespace ages {
namespace ab {

void TagList::add(const uint32_t* t, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t at = 0;
        while (at < n && ids[at] < t[i]) ++at;
        if ((at < n && ids[at] == t[i]) || n == kMax || !t[i]) continue;
        for (uint32_t k = n; k > at; --k) ids[k] = ids[k - 1];
        ids[at] = t[i];
        ++n;
    }
}

void TagList::expand(const tags::Dictionary& dict)
{
    if (dict.loaded()) {
        ne = dict.expand(explicit_span(), expanded, kMaxExpanded);
        if (ne > kMaxExpanded) ne = kMaxExpanded;
    } else {
        for (uint32_t i = 0; i < n; ++i) expanded[i] = ids[i];
        ne = n;
    }
}

void asset_tags_of(const ActiveEffect& e, TagList& out)
{
    const tags::Span def = tag_span(*e.def, effect_def(*e.def).asset_tags);
    out.add(def.ids, def.count);
    uint32_t dynamic[AGES_TAG_SET_MAX];
    out.add(dynamic, sorted_ids(e.spec.dynamic_asset_tags, dynamic));
}

void granted_tags_of(const ActiveEffect& e, TagList& out)
{
    const tags::Span def = tag_span(*e.def, effect_def(*e.def).granted_tags);
    out.add(def.ids, def.count);
    uint32_t dynamic[AGES_TAG_SET_MAX];
    out.add(dynamic, sorted_ids(e.spec.dynamic_granted_tags, dynamic));
}

namespace {

bool matches_tags(const void* query, TagList& list, const tags::Dictionary& dict)
{
    list.expand(dict);
    return tags::query_eval(query, list.explicit_span(), list.expanded_span());
}

const void* wanted(const Asset& a, const ages_ab_span& s)
{
    const void* q = query_at(a, s);
    return q && !tags::query_is_empty(q) ? q : nullptr;
}

}  // namespace

bool effect_query_matches(World& w, const Asset& owner, const ages_ab_effect_query& q, const ActiveEffect& e)
{
    const tags::Dictionary& dict = w.ctx->dict;
    const void* owning = wanted(owner, q.owning_tag_query);
    const void* effect = wanted(owner, q.effect_tag_query);
    const void* aggregate = wanted(owner, q.source_aggregate_tag_query);
    const void* source = wanted(owner, q.source_tag_query);
    // An empty query matches nothing.
    if (!owning && !effect && !aggregate && !source && !q.modifying_attribute && !q.effect_def) return false;
    if (q.effect_def && e.def->id != q.effect_def) return false;
    if (owning) {  // asset and granted tags together
        TagList list;
        asset_tags_of(e, list);
        granted_tags_of(e, list);
        if (!matches_tags(owning, list, dict)) return false;
    }
    if (effect) {
        TagList list;
        asset_tags_of(e, list);
        if (!matches_tags(effect, list, dict)) return false;
    }
    if (aggregate && !tags::query_eval(aggregate, e.source_explicit(), e.source_expanded())) return false;
    if (source) {  // the spec's own tags
        TagList list;
        asset_tags_of(e, list);
        if (!matches_tags(source, list, dict)) return false;
    }
    if (q.modifying_attribute) {
        const ages_ab_effect_def& d = effect_def(*e.def);
        const ages_ab_modifier* mods = span_at<ages_ab_modifier>(*e.def, d.modifiers);
        bool found = false;
        for (uint32_t i = 0; i < d.modifiers.count; ++i) found |= mods[i].attribute == q.modifying_attribute;
        if (!found) return false;
    }
    return true;
}

bool effects_matches(const World& w, const ActiveEffect& e, const ages_ab_effect_filter& f)
{
    if (f.def && e.def->id != f.def) return false;
    if (f.source.id && e.spec.source.id != f.source.id) return false;
    if (f.modifying_attribute) {
        const ages_ab_effect_def& d = effect_def(*e.def);
        const ages_ab_modifier* mods = span_at<ages_ab_modifier>(*e.def, d.modifiers);
        bool found = false;
        for (uint32_t i = 0; i < d.modifiers.count; ++i) found |= mods[i].attribute == f.modifying_attribute;
        if (!found) return false;
    }
    uint32_t ids[AGES_TAG_SET_MAX];
    if (f.any_effect_tags.count) {
        TagList list;
        asset_tags_of(e, list);
        list.expand(w.ctx->dict);
        if (!tags::has_any(list.expanded_span(), tags::Span{ids, sorted_ids(f.any_effect_tags, ids)})) return false;
    }
    if (f.any_owning_tags.count) {
        TagList list;
        granted_tags_of(e, list);
        list.expand(w.ctx->dict);
        if (!tags::has_any(list.expanded_span(), tags::Span{ids, sorted_ids(f.any_owning_tags, ids)})) return false;
    }
    return true;
}

}  // namespace ab
}  // namespace ages
