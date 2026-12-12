// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Attribute schemas: validation, id lookup, bound-dependency order, clamps.
#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {
bool span_ok(const ages_ab_span& s, uint64_t elem, uint64_t size, uint32_t align)
{
    return s.offset % align == 0 && s.offset <= size && s.count <= (size - s.offset) / elem;
}
constexpr uint32_t kMaxAttributes = 256;
constexpr uint32_t kMaxRules = 64;
}  // namespace

ages_result schema_validate(const void* blob, uint64_t size)
{
    if (size < sizeof(ages_ab_schema)) return AGES_ERR_CORRUPT_DATA;
    const ages_ab_schema& s = *static_cast<const ages_ab_schema*>(blob);
    if (!span_ok(s.attributes, sizeof(ages_ab_attr_def), size, 4) || !span_ok(s.meta_rules, sizeof(ages_ab_meta_rule), size, 8)
        || s.attributes.count > kMaxAttributes || s.meta_rules.count > kMaxRules)
        return AGES_ERR_CORRUPT_DATA;
    const uint8_t* base = static_cast<const uint8_t*>(blob);
    const ages_ab_attr_def* a = reinterpret_cast<const ages_ab_attr_def*>(base + s.attributes.offset);
    const ages_ab_meta_rule* r = reinterpret_cast<const ages_ab_meta_rule*>(base + s.meta_rules.offset);
    const auto has = [&](uint32_t id) {
        for (uint32_t i = 0; i < s.attributes.count; ++i)
            if (a[i].id == id) return true;
        return false;
    };
    for (uint32_t i = 0; i < s.attributes.count; ++i) {
        if (!a[i].id) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < i; ++k)
            if (a[k].id == a[i].id) return AGES_ERR_CORRUPT_DATA;
        if (a[i].min_kind < AGES_AB_BOUND_NONE || a[i].min_kind > AGES_AB_BOUND_ATTRIBUTE
            || a[i].max_kind < AGES_AB_BOUND_NONE || a[i].max_kind > AGES_AB_BOUND_ATTRIBUTE)
            return AGES_ERR_CORRUPT_DATA;
        if ((a[i].min_kind == AGES_AB_BOUND_ATTRIBUTE && !has(a[i].min_attribute))
            || (a[i].max_kind == AGES_AB_BOUND_ATTRIBUTE && !has(a[i].max_attribute)))
            return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < s.meta_rules.count; ++i)
        if (!has(r[i].meta_attribute) || (!r[i].calc && !has(r[i].target_attribute))) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

int32_t schema_column(const SchemaLink& s, uint32_t attribute)
{
    uint32_t lo = 0, hi = s.by_id.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (s.by_id[mid].id == attribute) return int32_t(s.by_id[mid].column);
        if (s.by_id[mid].id < attribute) lo = mid + 1;
        else hi = mid;
    }
    return -1;
}

bool schema_link(Host, const uint8_t* blob, SchemaLink& out)
{
    const ages_ab_schema& s = *reinterpret_cast<const ages_ab_schema*>(blob);
    out.attributes = reinterpret_cast<const ages_ab_attr_def*>(blob + s.attributes.offset);
    out.rules = reinterpret_cast<const ages_ab_meta_rule*>(blob + s.meta_rules.offset);
    out.count = s.attributes.count;
    out.rule_count = s.meta_rules.count;
    for (uint32_t i = 0; i < out.count; ++i) {
        uint32_t at = 0;
        while (at < out.by_id.size() && out.by_id[at].id < out.attributes[i].id) ++at;
        if (!out.by_id.insert(at, SchemaColumn{out.attributes[i].id, i})) return false;
    }
    // Topological order: a column follows the columns its bounds read.
    uint8_t state[256] = {};  // 0 unseen, 1 open, 2 done
    uint32_t stack[512];
    for (uint32_t root = 0; root < out.count; ++root) {
        uint32_t depth = 0;
        stack[depth++] = root;
        while (depth) {
            const uint32_t c = stack[depth - 1];
            if (state[c] == 2) {
                --depth;
                continue;
            }
            const ages_ab_attr_def& d = out.attributes[c];
            const int32_t deps[2] = {
                d.min_kind == AGES_AB_BOUND_ATTRIBUTE ? schema_column(out, d.min_attribute) : -1,
                d.max_kind == AGES_AB_BOUND_ATTRIBUTE ? schema_column(out, d.max_attribute) : -1};
            if (state[c] == 0) {
                state[c] = 1;
                for (int32_t dep : deps) {
                    if (dep < 0) continue;
                    out.bounded = true;
                    if (state[dep] == 1) return false;  // cycle
                    if (state[dep] == 0 && depth < 512) stack[depth++] = uint32_t(dep);
                }
            } else {
                state[c] = 2;
                if (!out.order.push(c)) return false;
                --depth;
            }
        }
    }
    return true;
}

float schema_clamp(const SchemaLink& s, uint32_t column, float value, const float* current)
{
    const ages_ab_attr_def& d = s.attributes[column];
    if (value != value) value = 0.0f;
    if (d.min_kind != AGES_AB_BOUND_NONE) {
        const float lo = d.min_kind == AGES_AB_BOUND_CONST
            ? d.min_value
            : current[uint32_t(schema_column(s, d.min_attribute))];
        if (value < lo) value = lo;
    }
    if (d.max_kind != AGES_AB_BOUND_NONE) {
        const float hi = d.max_kind == AGES_AB_BOUND_CONST
            ? d.max_value
            : current[uint32_t(schema_column(s, d.max_attribute))];
        if (value > hi) value = hi;
    }
    return value;
}

}  // namespace ab
}  // namespace ages
