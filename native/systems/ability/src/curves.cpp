// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Curve tables: cubic Hermite with unweighted tangents (ages_ability.h).
#include <string.h>

#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {
bool span_ok(const ages_ab_span& s, uint64_t elem, uint64_t size, uint32_t align)
{
    return s.offset % align == 0 && s.offset <= size && s.count <= (size - s.offset) / elem;
}
bool finite_value(float v) { return v - v == 0.0f; }
}  // namespace

float curve_eval_keys(const ages_ab_curve_key* k, uint32_t n, float x)
{
    if (!n) return 0.0f;
    if (!(x > k[0].time)) return k[0].value;
    if (x >= k[n - 1].time) return k[n - 1].value;
    uint32_t lo = 0, hi = n - 1;  // k[lo].time <= x < k[hi].time
    while (hi - lo > 1) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (k[mid].time <= x) lo = mid;
        else hi = mid;
    }
    const ages_ab_curve_key& a = k[lo];
    const ages_ab_curve_key& b = k[hi];
    const float out = a.out_tangent, in = b.in_tangent;
    if (!finite_value(out) || !finite_value(in)) return a.value;  // stepped segment
    const float dt = b.time - a.time;
    const float t = (x - a.time) / dt;
    const float t2 = t * t, t3 = t2 * t;
    const float m0 = out * dt, m1 = in * dt;
    return (2.0f * t3 - 3.0f * t2 + 1.0f) * a.value + (t3 - 2.0f * t2 + t) * m0 + (t3 - t2) * m1
        + (-2.0f * t3 + 3.0f * t2) * b.value;
}

float curve_eval(const Context& ctx, uint32_t row_id, float x)
{
    uint32_t lo = 0, hi = ctx.curves.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const CurveRow& r = ctx.curves[mid];
        if (r.row_id == row_id) return curve_eval_keys(r.keys, r.count, x);
        if (r.row_id < row_id) lo = mid + 1;
        else hi = mid;
    }
    return x;
}

float scalable_value(const Context& ctx, const ages_ab_scalable& s, float level)
{
    return s.curve_row ? s.value * curve_eval(ctx, s.curve_row, level) : s.value;
}

ages_result curves_validate(const void* blob, uint64_t size)
{
    if (size < sizeof(ages_ab_curve_table)) return AGES_ERR_CORRUPT_DATA;
    const ages_ab_curve_table& t = *static_cast<const ages_ab_curve_table*>(blob);
    if (!span_ok(t.rows, sizeof(ages_ab_curve_row), size, 4) || !span_ok(t.keys, sizeof(ages_ab_curve_key), size, 4))
        return AGES_ERR_CORRUPT_DATA;
    const uint8_t* base = static_cast<const uint8_t*>(blob);
    const ages_ab_curve_row* rows = reinterpret_cast<const ages_ab_curve_row*>(base + t.rows.offset);
    const ages_ab_curve_key* keys = reinterpret_cast<const ages_ab_curve_key*>(base + t.keys.offset);
    uint32_t previous = 0;
    for (uint32_t i = 0; i < t.rows.count; ++i) {
        const ages_ab_curve_row& r = rows[i];
        if (r.row_id <= previous || !r.key_count || uint64_t(r.key_begin) + r.key_count > t.keys.count)
            return AGES_ERR_CORRUPT_DATA;
        previous = r.row_id;
        for (uint32_t k = 0; k < r.key_count; ++k) {
            const ages_ab_curve_key& key = keys[r.key_begin + k];
            if (!finite_value(key.time) || !finite_value(key.value)) return AGES_ERR_CORRUPT_DATA;
            if (k && !(key.time > keys[r.key_begin + k - 1].time)) return AGES_ERR_CORRUPT_DATA;
        }
    }
    return AGES_OK;
}

}  // namespace ab
}  // namespace ages
