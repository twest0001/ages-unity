// AGES: derived from Unreal Engine 5.9.0 source, release branch commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GameplayTags/Private/GameplayTagContainer.cpp
//           Engine/Source/Runtime/GameplayTags/Classes/GameplayTagContainer.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Evaluator for compiled tag query blobs ('AGTQ', ages_tags_defs.h): a token
// stream of nested any/all/none expressions over a tag set. The blob is
// untrusted; every length, index and nesting level is checked.

#pragma once

#include <stdint.h>

#include "include/ages/epic/ages_tags_defs.h"
#include "tag_match.hpp"

namespace ages {
namespace tags {

constexpr uint32_t kMaxQueryDepth = 32; // nesting bound for untrusted streams

namespace detail {

template <class IsA>
struct QueryEvaluator {
    const uint8_t* tokens;
    uint32_t token_count;
    uint32_t at;
    const uint8_t* tag_ids; // little-endian uint32[tag_count], any alignment
    uint32_t tag_count;
    const TagSet& set;
    const TagSet& exact_set; // explicit tags, for the exact expression types
    const IsA& is_a;
    bool read_error;

    uint8_t get_token()
    {
        if (at < token_count)
            return tokens[at++];
        read_error = true;
        return 0;
    }

    uint32_t tag_at(uint32_t index)
    {
        if (index >= tag_count) {
            read_error = true;
            return 0;
        }
        uint32_t id;
        __builtin_memcpy(&id, tag_ids + index * 4u, 4);
        return id;
    }

    bool has_exact(uint32_t wanted) const
    {
        if (wanted == 0)
            return false;
        for (uint32_t i = 0; i < exact_set.a_count; ++i)
            if (exact_set.a[i] == wanted)
                return true;
        for (uint32_t i = 0; i < exact_set.b_count; ++i)
            if (exact_set.b[i] == wanted)
                return true;
        return false;
    }

    // The whole operand list is read even after the answer is known.
    bool eval_tags(int32_t type, bool skip)
    {
        const bool all = type == AGES_TAGQ_ALL_TAGS_MATCH || type == AGES_TAGQ_ALL_TAGS_EXACT_MATCH;
        const bool none = type == AGES_TAGQ_NO_TAGS_MATCH;
        const bool exact = type == AGES_TAGQ_ANY_TAGS_EXACT_MATCH || type == AGES_TAGQ_ALL_TAGS_EXACT_MATCH;
        bool done = skip;
        bool result = all || none;
        const uint32_t n = get_token();
        for (uint32_t i = 0; i < n && !read_error; ++i) {
            const uint32_t index = get_token();
            if (done || read_error)
                continue;
            const uint32_t tag = tag_at(index);
            const bool has = exact ? has_exact(tag) : has_tag(set, tag, is_a);
            if (all && !has) {
                done = true;
                result = false;
            } else if (!all && has) {
                done = true;
                result = !none;
            }
        }
        return result;
    }

    bool eval_exprs(int32_t type, bool skip, uint32_t depth)
    {
        const bool all = type == AGES_TAGQ_ALL_EXPR_MATCH;
        const bool none = type == AGES_TAGQ_NO_EXPR_MATCH;
        bool done = skip;
        bool result = all || none;
        const uint32_t n = get_token();
        for (uint32_t i = 0; i < n && !read_error; ++i) {
            const bool sub = eval_expr(done, depth + 1);
            if (done)
                continue;
            if (all && !sub) {
                done = true;
                result = false;
            } else if (!all && sub) {
                done = true;
                result = !none;
            }
        }
        return result;
    }

    bool eval_expr(bool skip, uint32_t depth)
    {
        if (depth >= kMaxQueryDepth) {
            read_error = true;
            return false;
        }
        const int32_t type = get_token();
        if (read_error)
            return false;
        switch (type) {
        case AGES_TAGQ_ANY_TAGS_MATCH:
        case AGES_TAGQ_ALL_TAGS_MATCH:
        case AGES_TAGQ_NO_TAGS_MATCH:
        case AGES_TAGQ_ANY_TAGS_EXACT_MATCH:
        case AGES_TAGQ_ALL_TAGS_EXACT_MATCH:
            return eval_tags(type, skip);
        case AGES_TAGQ_ANY_EXPR_MATCH:
        case AGES_TAGQ_ALL_EXPR_MATCH:
        case AGES_TAGQ_NO_EXPR_MATCH:
            return eval_exprs(type, skip, depth);
        default:
            read_error = true;
            return false;
        }
    }
};

} // namespace detail

// Evaluate a query blob against `set`. *out_match is false for an empty query.
// AGES_ERR_VERSION for an unknown layout or stream version,
// AGES_ERR_CORRUPT_DATA for anything malformed.
template <class IsA>
inline ages_result evaluate_query(const void* blob, uint64_t size, const TagSet& set, const TagSet& exact_set,
                                  const IsA& is_a, bool* out_match)
{
    *out_match = false;
    ages_tagq_blob_header h;
    if (!blob || size < sizeof(h))
        return AGES_ERR_CORRUPT_DATA;
    __builtin_memcpy(&h, blob, sizeof(h));
    if (h.magic != AGES_TAGQ_MAGIC)
        return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_TAGQ_VERSION)
        return AGES_ERR_VERSION;
    const uint64_t padded = (uint64_t(h.token_count) + 3u) & ~uint64_t(3);
    if (h.tag_count > AGES_TAGQ_MAX_TAGS || h.total_size != size
        || sizeof(h) + padded + uint64_t(h.tag_count) * 4u != size)
        return AGES_ERR_CORRUPT_DATA;

    const uint8_t* tokens = static_cast<const uint8_t*>(blob) + sizeof(h);
    detail::QueryEvaluator<IsA> ev = { tokens, h.token_count, 0, tokens + padded, h.tag_count, set, exact_set, is_a, false };

    const uint32_t stream_version = ev.get_token();
    if (ev.read_error)
        return AGES_ERR_CORRUPT_DATA;
    if (stream_version != AGES_TAGQ_STREAM_VERSION)
        return AGES_ERR_VERSION;
    const uint8_t has_root = ev.get_token();
    bool match = false;
    if (!ev.read_error && has_root)
        match = ev.eval_expr(false, 0);
    if (ev.read_error || ev.at != ev.token_count)
        return AGES_ERR_CORRUPT_DATA;
    *out_match = match;
    return AGES_OK;
}

// One set for both: ancestors come from is_a.
template <class IsA>
inline ages_result evaluate_query(const void* blob, uint64_t size, const TagSet& set, const IsA& is_a, bool* out_match)
{
    return evaluate_query(blob, size, set, set, is_a, out_match);
}

} // namespace tags
} // namespace ages
