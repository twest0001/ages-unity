// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/WorldConditions/Source/WorldConditions/Private/WorldConditionContext.cpp
//           (FWorldConditionContext::IsTrue); Private/WorldConditionQuery.cpp
//           (FWorldConditionQueryDefinition::Initialize, GetDescription, GetValidationIssues);
//           Public/WorldConditionTypes.h (MergeResults, Invert)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <stdio.h>
#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "src/iface_cond.hpp"

namespace ages {
namespace gplay {
namespace cond {
namespace {

constexpr uint32_t kMaxBlobBytes = 1u << 24;
constexpr uint32_t kExpandedTags = 512;

struct View {
    ages_gplay_cond_header header;
    const ages_gplay_cond_slot_def* slots;
    const ages_gplay_cond_def* conditions;
    const uint8_t* blobs;
};

// `blob` has passed parse(), or at least its section sizes have.
View view(const uint8_t* blob)
{
    View v;
    memcpy(&v.header, blob, sizeof(v.header));
    const uint8_t* p = blob + sizeof(v.header);
    v.slots = reinterpret_cast<const ages_gplay_cond_slot_def*>(p);
    p += size_t(v.header.slot_count) * sizeof(ages_gplay_cond_slot_def);
    v.conditions = reinterpret_cast<const ages_gplay_cond_def*>(p);
    p += size_t(v.header.condition_count) * sizeof(ages_gplay_cond_def);
    v.blobs = p;
    return v;
}

void issue(Text* text, const char* format, uint32_t a = 0, uint32_t b = 0)
{
    if (!text) return;
    char line[192];
    snprintf(line, sizeof(line), format, a, b);
    text->put(line);
    text->put('\n');
}

// The depth the expression has after condition i: the next condition's, clamped,
// and 0 after the last (the original's Initialize).
uint32_t next_depth(const View& v, uint32_t i)
{
    if (i + 1u >= v.header.condition_count) return 0;
    const uint32_t d = v.conditions[i + 1u].expression_depth;
    return d < AGES_GPLAY_COND_MAX_EXPRESSION_DEPTH - 1u ? d : AGES_GPLAY_COND_MAX_EXPRESSION_DEPTH - 1u;
}

uint8_t merge_results(uint32_t op, uint8_t left, uint8_t right)
{
    if (op == AGES_GPLAY_COND_OP_COPY) return right;
    const uint8_t l = left & 1u, r = right & 1u;
    return op == AGES_GPLAY_COND_OP_AND ? uint8_t(l & r) : uint8_t(l | r);
}

uint8_t invert_result(uint8_t result, bool invert)
{
    if (result == AGES_GPLAY_COND_INVALID) return result;
    return (result == AGES_GPLAY_COND_IS_TRUE) != invert ? uint8_t(AGES_GPLAY_COND_IS_TRUE)
                                                         : uint8_t(AGES_GPLAY_COND_IS_FALSE);
}

// Tag ids sorted, unique, without "no tag". Returns the count.
uint32_t sorted_unique(const uint32_t* ids, uint32_t count, uint32_t* out)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t id = ids[i];
        if (id == AGES_TAG_NONE) continue;
        uint32_t at = 0;
        while (at < n && out[at] < id) ++at;
        if (at < n && out[at] == id) continue;
        memmove(out + at + 1, out + at, size_t(n - at) * 4u);
        out[at] = id;
        ++n;
    }
    return n;
}

bool compare(uint32_t type, const uint32_t* a, const uint32_t* b, uint32_t op)
{
    bool less = false, equal = false, greater = false;
    if (type == AGES_GPLAY_VALUE_F32) {
        float x, y;
        memcpy(&x, a, 4);
        memcpy(&y, b, 4);
        less = x < y;
        equal = x == y;
        greater = x > y;
    } else if (type == AGES_GPLAY_VALUE_I32) {
        int32_t x, y;
        memcpy(&x, a, 4);
        memcpy(&y, b, 4);
        less = x < y;
        equal = x == y;
        greater = x > y;
    } else if (type == AGES_GPLAY_VALUE_BOOL) {
        equal = (a[0] != 0) == (b[0] != 0);
    } else if (type == AGES_GPLAY_VALUE_VEC3) {
        float x[3], y[3];
        memcpy(x, a, 12);
        memcpy(y, b, 12);
        equal = x[0] == y[0] && x[1] == y[1] && x[2] == y[2];
    } else {  // ENTITY
        equal = a[0] == b[0] && a[1] == b[1];
    }
    switch (op) {
    case AGES_GPLAY_COMPARE_LT: return less;
    case AGES_GPLAY_COMPARE_LE: return less || equal;
    case AGES_GPLAY_COMPARE_EQ: return equal;
    case AGES_GPLAY_COMPARE_NE: return !equal;
    case AGES_GPLAY_COMPARE_GE: return greater || equal;
    case AGES_GPLAY_COMPARE_GT: return greater;
    default: return false;
    }
}

// The condition's own result, before inversion. Missing data is false.
bool test(const View& v, const ages_gplay_cond_def& c, const tags::Dictionary& dictionary, const SlotValue* slots)
{
    const SlotValue& a = slots[c.slot_a];
    if (a.type == AGES_GPLAY_VALUE_NONE) return false;
    switch (c.kind) {
    case AGES_GPLAY_COND_TAG_QUERY:
    case AGES_GPLAY_COND_TAG_MATCH: {
        uint32_t explicit_ids[AGES_GPLAY_MAX_VALUE_TAGS];
        uint32_t expanded_ids[kExpandedTags];
        const tags::Span explicit_tags = {explicit_ids, sorted_unique(a.data, a.count, explicit_ids)};
        const uint32_t needed = dictionary.expand(explicit_tags, expanded_ids, kExpandedTags);
        const tags::Span expanded = {expanded_ids, needed < kExpandedTags ? needed : kExpandedTags};
        if (c.kind == AGES_GPLAY_COND_TAG_QUERY)
            return tags::query_eval(v.blobs + c.query_offset, explicit_tags, expanded);
        const tags::Span wanted = {c.words, c.tag_count};
        const bool all = (c.flags & AGES_GPLAY_MATCH_ALL) != 0;
        if (c.flags & AGES_GPLAY_MATCH_EXACT)
            return all ? tags::has_all_exact(explicit_tags, wanted) : tags::has_any_exact(explicit_tags, wanted);
        return all ? tags::has_all(expanded, wanted) : tags::has_any(expanded, wanted);
    }
    case AGES_GPLAY_COND_COMPARE: return compare(a.type, a.data, c.words, c.compare_op);
    case AGES_GPLAY_COND_COMPARE_SLOTS: {
        const SlotValue& b = slots[c.slot_b];
        return b.type == a.type && compare(a.type, a.data, b.data, c.compare_op);
    }
    case AGES_GPLAY_COND_HOST: return a.data[0] != 0;
    default: return false;
    }
}

void put_slot_name(const View& v, uint32_t slot, Text& text)
{
    const ages_gplay_cond_slot_def& s = v.slots[slot];
    if (s.name_size) {
        text.put(reinterpret_cast<const char*>(v.blobs + s.name_offset), s.name_size);
        return;
    }
    char name[24];
    snprintf(name, sizeof(name), "slot %u", slot);
    text.put(name);
}

void put_tag_name(uint32_t id, const tags::Dictionary& dictionary, Text& text)
{
    ages_tag_info info = {};
    if (dictionary.info(id, &info) && info.name) {
        text.put(info.name);
        return;
    }
    char hex[16];
    snprintf(hex, sizeof(hex), "#%08x", id);
    text.put(hex);
}

void put_constant(uint32_t type, const uint32_t* words, Text& text)
{
    char s[96];
    if (type == AGES_GPLAY_VALUE_F32) {
        float x;
        memcpy(&x, words, 4);
        snprintf(s, sizeof(s), "%g", double(x));
    } else if (type == AGES_GPLAY_VALUE_I32) {
        int32_t x;
        memcpy(&x, words, 4);
        snprintf(s, sizeof(s), "%d", int(x));
    } else if (type == AGES_GPLAY_VALUE_BOOL) {
        snprintf(s, sizeof(s), "%s", words[0] ? "true" : "false");
    } else if (type == AGES_GPLAY_VALUE_VEC3) {
        float x[3];
        memcpy(x, words, 12);
        snprintf(s, sizeof(s), "(%g, %g, %g)", double(x[0]), double(x[1]), double(x[2]));
    } else {
        snprintf(s, sizeof(s), "entity 0x%08x%08x", words[1], words[0]);
    }
    text.put(s);
}

void put_condition(const View& v, const ages_gplay_cond_def& c, const tags::Dictionary& dictionary, Text& text)
{
    static const char* const kOps[] = {"?", "<", "<=", "==", "!=", ">=", ">"};
    put_slot_name(v, c.slot_a, text);
    switch (c.kind) {
    case AGES_GPLAY_COND_TAG_QUERY: {
        char query[512];
        const uint32_t length = tags::query_describe(v.blobs + c.query_offset, dictionary, query, sizeof(query));
        text.put(" matches ");
        text.put(query, length < sizeof(query) - 1u ? length : uint32_t(sizeof(query) - 1u));
        break;
    }
    case AGES_GPLAY_COND_TAG_MATCH:
        text.put((c.flags & AGES_GPLAY_MATCH_ALL) ? " has all of " : " has any of ");
        for (uint32_t i = 0; i < c.tag_count; ++i) {
            if (i) text.put(", ");
            put_tag_name(c.words[i], dictionary, text);
        }
        if (c.flags & AGES_GPLAY_MATCH_EXACT) text.put(" exactly");
        break;
    case AGES_GPLAY_COND_COMPARE:
        text.put(' ');
        text.put(kOps[c.compare_op]);
        text.put(' ');
        put_constant(v.slots[c.slot_a].value_type, c.words, text);
        break;
    case AGES_GPLAY_COND_COMPARE_SLOTS:
        text.put(' ');
        text.put(kOps[c.compare_op]);
        text.put(' ');
        put_slot_name(v, c.slot_b, text);
        break;
    default: break;  // HOST: the slot's name says it
    }
}

}  // namespace

ages_result parse(const uint8_t* blob, uint64_t size, Query* out, Text* issues)
{
    memset(out, 0, sizeof(*out));
    ages_gplay_cond_header h;
    if (size >= sizeof(h)) memcpy(&h, blob, sizeof(h));
    if (size < sizeof(h) || h.magic != AGES_GPLAY_COND_MAGIC) {
        issue(issues, "The blob is not a condition query.");
        return AGES_ERR_CORRUPT_DATA;
    }
    if (h.version != AGES_GPLAY_ASSET_VERSION) {
        issue(issues, "The query has version %u, which is not supported.", h.version);
        return AGES_ERR_VERSION;
    }
    if (h.slot_count > AGES_GPLAY_MAX_CONTEXT_SLOTS) {
        issue(issues, "The query has %u context slots; at most %u are supported.", h.slot_count,
              AGES_GPLAY_MAX_CONTEXT_SLOTS);
        return AGES_ERR_CORRUPT_DATA;
    }
    if (h.condition_count > AGES_GPLAY_MAX_CONDITIONS) {
        issue(issues, "The query has %u conditions; at most %u are supported.", h.condition_count,
              AGES_GPLAY_MAX_CONDITIONS);
        return AGES_ERR_CORRUPT_DATA;
    }
    const uint64_t total = sizeof(h) + uint64_t(h.slot_count) * sizeof(ages_gplay_cond_slot_def)
        + uint64_t(h.condition_count) * sizeof(ages_gplay_cond_def)
        + ((uint64_t(h.blob_size) + 3u) & ~uint64_t(3));
    if (h.blob_size > kMaxBlobBytes || h.total_size != total || size != total) {
        issue(issues, "The query's sizes do not add up.");
        return AGES_ERR_CORRUPT_DATA;
    }

    const View v = view(blob);
    bool good = true;
    out->slot_count = h.slot_count;
    out->condition_count = h.condition_count;
    for (uint32_t i = 0; i < h.slot_count; ++i) {
        const ages_gplay_cond_slot_def& s = v.slots[i];
        if (s.value_type < AGES_GPLAY_VALUE_BOOL || s.value_type > AGES_GPLAY_VALUE_TAGS
            || s.data_type > AGES_GPLAY_COND_SLOT_PERSISTENT
            || uint64_t(s.name_offset) + s.name_size > h.blob_size) {
            issue(issues, "Context slot %u is malformed.", i);
            good = false;
            continue;
        }
        out->slot_type[i] = uint8_t(s.value_type);
        out->slot_persistent[i] = s.data_type == AGES_GPLAY_COND_SLOT_PERSISTENT ? 1 : 0;
        out->slot_index[i] = uint8_t(out->slot_persistent[i] ? out->persistent_count++ : out->dynamic_count++);
    }
    if (!good) return AGES_ERR_CORRUPT_DATA;

    for (uint32_t i = 0; i < h.condition_count; ++i) {
        const ages_gplay_cond_def& c = v.conditions[i];
        // A warning only: the depth is clamped, as the original's editor does.
        if (c.expression_depth >= AGES_GPLAY_COND_MAX_EXPRESSION_DEPTH)
            issue(issues, "Condition %u has expression depth %u; it is used at depth 3, the deepest supported.", i,
                  c.expression_depth);
        if (c.op > AGES_GPLAY_COND_OP_COPY || (i && c.op == AGES_GPLAY_COND_OP_COPY) || c.invert > 1) {
            issue(issues, "Condition %u has an unknown operator or inversion.", i);
            good = false;
        }
        if (c.kind < AGES_GPLAY_COND_TAG_QUERY || c.kind > AGES_GPLAY_COND_HOST) {
            issue(issues, "Condition %u has an unknown kind.", i);
            good = false;
            continue;
        }
        if (c.slot_a >= h.slot_count || (c.kind == AGES_GPLAY_COND_COMPARE_SLOTS && c.slot_b >= h.slot_count)) {
            issue(issues, "Condition %u names a context slot the query does not define.", i);
            good = false;
            continue;
        }
        const uint32_t type = v.slots[c.slot_a].value_type;
        bool fits = true;
        switch (c.kind) {
        case AGES_GPLAY_COND_TAG_QUERY:
            fits = type == AGES_GPLAY_VALUE_TAGS;
            if (uint64_t(c.query_offset) + c.query_size > h.blob_size
                || tags::query_validate(v.blobs + c.query_offset, c.query_size) != AGES_OK) {
                issue(issues, "Condition %u has a malformed tag query.", i);
                good = false;
            }
            break;
        case AGES_GPLAY_COND_TAG_MATCH:
            fits = type == AGES_GPLAY_VALUE_TAGS && c.tag_count <= AGES_GPLAY_MAX_INLINE_TAGS
                && (c.flags & ~(AGES_GPLAY_MATCH_ALL | AGES_GPLAY_MATCH_EXACT)) == 0;
            break;
        case AGES_GPLAY_COND_COMPARE:
        case AGES_GPLAY_COND_COMPARE_SLOTS: {
            const bool ordered = type == AGES_GPLAY_VALUE_I32 || type == AGES_GPLAY_VALUE_F32;
            const bool equality = c.compare_op == AGES_GPLAY_COMPARE_EQ || c.compare_op == AGES_GPLAY_COMPARE_NE;
            fits = type != AGES_GPLAY_VALUE_TAGS && c.compare_op >= AGES_GPLAY_COMPARE_LT
                && c.compare_op <= AGES_GPLAY_COMPARE_GT && (ordered || equality)
                && (c.kind == AGES_GPLAY_COND_COMPARE || v.slots[c.slot_b].value_type == type);
            break;
        }
        default: fits = type == AGES_GPLAY_VALUE_BOOL; break;
        }
        if (!fits) {
            issue(issues, "Condition %u does not fit the type of its context slot.", i);
            good = false;
        }
        out->condition_slots[i] = (1u << c.slot_a)
            | (c.kind == AGES_GPLAY_COND_COMPARE_SLOTS ? 1u << c.slot_b : 0u);
        out->read_mask |= out->condition_slots[i];
    }
    return good ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

bool evaluate(const uint8_t* blob, const Query& query, const tags::Dictionary& dictionary, const SlotValue* slots,
              uint8_t* item_cache, uint8_t* query_cache)
{
    if (*query_cache != AGES_GPLAY_COND_INVALID) return *query_cache == AGES_GPLAY_COND_IS_TRUE;
    if (query.condition_count == 0) return true;  // an empty query is true

    const View v = view(blob);
    uint32_t persistent_mask = 0;
    for (uint32_t i = 0; i < query.slot_count; ++i)
        if (query.slot_persistent[i]) persistent_mask |= 1u << i;

    uint8_t results[AGES_GPLAY_COND_MAX_EXPRESSION_DEPTH + 1u];
    uint32_t operators[AGES_GPLAY_COND_MAX_EXPRESSION_DEPTH + 1u];
    for (uint32_t i = 0; i <= AGES_GPLAY_COND_MAX_EXPRESSION_DEPTH; ++i) {
        results[i] = uint8_t(AGES_GPLAY_COND_INVALID);
        operators[i] = AGES_GPLAY_COND_OP_COPY;
    }
    uint32_t depth = 0;
    bool all_cacheable = true;

    for (uint32_t i = 0; i < query.condition_count; ++i) {
        const ages_gplay_cond_def& c = v.conditions[i];
        const uint32_t next = next_depth(v, i);

        operators[depth] = i == 0 ? AGES_GPLAY_COND_OP_COPY : c.op;
        if (next > depth) depth = next;

        uint8_t current = item_cache[i];
        if (current == AGES_GPLAY_COND_INVALID) {
            current = test(v, c, dictionary, slots) ? uint8_t(AGES_GPLAY_COND_IS_TRUE)
                                                    : uint8_t(AGES_GPLAY_COND_IS_FALSE);
            current = invert_result(current, c.invert != 0);
            // A result may be kept only if every slot it read is persistent:
            // writes to those invalidate it.
            const bool cacheable = (query.condition_slots[i] & ~persistent_mask) == 0;
            item_cache[i] = cacheable ? current : uint8_t(AGES_GPLAY_COND_INVALID);
            all_cacheable = all_cacheable && cacheable;
        }

        ++depth;
        results[depth] = current;
        while (depth > next) {
            --depth;
            results[depth] = merge_results(operators[depth], results[depth], results[depth + 1u]);
            operators[depth] = AGES_GPLAY_COND_OP_COPY;
        }
    }

    *query_cache = all_cacheable ? results[0] : uint8_t(AGES_GPLAY_COND_INVALID);
    return results[0] == AGES_GPLAY_COND_IS_TRUE;
}

void describe(const uint8_t* blob, const Query& query, const tags::Dictionary& dictionary, Text& text)
{
    if (query.condition_count == 0) {
        text.put("Empty");
        return;
    }
    const View v = view(blob);
    for (uint32_t i = 0; i < query.condition_count; ++i) {
        const ages_gplay_cond_def& c = v.conditions[i];
        const uint32_t current = i ? next_depth(v, i - 1u) : 0u;
        const uint32_t next = next_depth(v, i);

        text.put(i == 0 ? "IF" : c.op == AGES_GPLAY_COND_OP_OR ? "OR" : "AND");
        text.put(' ');
        for (uint32_t p = current; p < next; ++p) text.put('(');
        if (c.invert) text.put("NOT ");
        text.put('[');
        put_condition(v, c, dictionary, text);
        text.put(']');
        for (uint32_t p = next; p < current; ++p) text.put(')');
        if (i + 1u < query.condition_count) text.put(' ');
    }
}

}  // namespace cond
}  // namespace gplay
}  // namespace ages
