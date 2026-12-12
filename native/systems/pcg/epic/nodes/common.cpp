// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/PCGPointOperationElementBase.h, PCGTimeSlicedElementBase.h,
//   Public/PCGContext.h, Private/PCGElement.cpp, Private/PCGSettings.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include <string.h>

#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {

Step fail(TaskCtx& ctx, const char* message)
{
    ctx.diag->report(AGES_LOG_ERROR, AGES_PCG_DIAG_RUNTIME, AGES_PCG_NONE, "%s", message);
    return Step::Error;
}

void warn(TaskCtx& ctx, const char* message)
{
    ctx.diag->report(AGES_LOG_WARN, AGES_PCG_DIAG_RUNTIME, AGES_PCG_NONE, "%s", message);
}

bool publish(TaskCtx& ctx, uint32_t out_pin, Data* d)
{
    if (!d) return false;
    bool ready = true;
    if (data_kind(d) == AGES_PCG_DATA_COMPOSITE) {
        // The new item holds a reference to every child.
        CompositeData* c = static_cast<CompositeData*>(d);
        for (uint32_t i = 0; ready && i < c->children.size(); ++i) ready = ctx.out->retain(c->children[i]);
    }
    if (ready && ctx.out->publish(out_pin, d)) return true;
    data_free(d);
    return false;
}

PointData* new_points(TaskCtx& ctx, uint32_t n)
{
    PointData* d = point_data_new(*ctx.host, frame_of(ctx));
    if (!d) return nullptr;
    init_seed_quantum(ctx, d);
    if (!d->points.resize(n) || !d->elements.set_rows(n)) {
        data_free(d);
        return nullptr;
    }
    return d;
}

bool point_in_cell(const CellInfo& cell, const ages_space& space, const Vec3& p)
{
    if (!cell.contains(space, p)) return false;
    const Vec3 l = vabs(xpoint_inverse(cell.generator_transform, p));
    const Vec3& h = cell.generator_half_extents;
    // A little slack so points on a generator face survive rounding.
    return l.x <= h.x * (1.0 + 1e-9) && l.y <= h.y * (1.0 + 1e-9) && l.z <= h.z * (1.0 + 1e-9);
}

bool to_points(TaskCtx& ctx, const Data* d, PointsRef* out, bool* failed)
{
    *out = PointsRef{};
    if (!d) return false;
    if (is_points(d)) {
        out->data = as_points(d);
        return true;
    }
    if (!(data_kind(d) & AGES_PCG_DATA_SPATIAL)) {
        warn(ctx, "input is not spatial data and was skipped");
        return false;
    }
    if (!spatial_samplable(d)) {
        warn(ctx, "a host surface cannot be turned into points; use a sampler or ray cast");
        return false;
    }
    out->owned = spatial_to_points(d);
    out->data = out->owned;
    if (!out->owned) {
        *failed = true;
        return false;
    }
    return true;
}

void release(PointsRef& ref)
{
    if (ref.owned) data_free(ref.owned);
    ref = PointsRef{};
}

bool read_selector(const Strings& strings, uint32_t offset, const Selector& fallback, Selector* out)
{
    *out = fallback;
    if (offset == AGES_PCG_NONE) return true;
    const char* text = strings.at(offset);
    if (!text) return false;
    if (!*text) return true;
    const char* name = nullptr;
    uint32_t length = 0;
    if (!selector_parse(text, out, &name, &length)) return false;
    // Remember the attribute's text, so inspection and the host can show it.
    if (out->base == SEL_ATTRIBUTE && name && strings.table) strings.intern(name, length);
    return true;
}

bool bad_setting(DiagSink& diag, const char* field)
{
    diag.report(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SETTINGS, AGES_PCG_NONE, "invalid value of '%s'", field);
    return false;
}

bool check_enum(DiagSink& diag, uint32_t value, uint32_t max, const char* field)
{
    return value <= max || bad_setting(diag, field);
}

bool check_finite(DiagSink& diag, const double* values, uint32_t n, const char* field)
{
    for (uint32_t i = 0; i < n; ++i)
        if (!dfinite(values[i])) return bad_setting(diag, field);
    return true;
}

bool check_finite(DiagSink& diag, const float* values, uint32_t n, const char* field)
{
    for (uint32_t i = 0; i < n; ++i)
        if (!__builtin_isfinite(values[i])) return bad_setting(diag, field);
    return true;
}

bool check_vec(DiagSink& diag, const ages_pcg_dvec3& v, const char* field)
{
    return (dfinite(v.x) && dfinite(v.y) && dfinite(v.z)) || bad_setting(diag, field);
}

bool check_selector(const Strings& strings, uint32_t offset, DiagSink& diag, const char* field)
{
    Selector s;
    if (read_selector(strings, offset, selector_none(), &s)) return true;
    diag.report(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SELECTOR, AGES_PCG_NONE, "'%s' is not a valid attribute selector",
                field);
    return false;
}

const void* check_array(const Strings& strings, uint64_t offset, uint64_t count, uint64_t stride, uint32_t align,
                        DiagSink& diag, const char* field)
{
    const void* p = count <= (1u << 20) ? strings.data(offset, count * stride, align) : nullptr;
    if (!p) bad_setting(diag, field);
    return p;
}

bool no_settings(const void*, const Strings&, DiagSink&) { return true; }
float no_influence(const void*, const ages_space&) { return 0.0f; }

namespace {

void destroy_map_state(TaskState* base, ages::Host& host)
{
    MapState* s = static_cast<MapState*>(base);
    for (MapItem& it : s->items) {
        if (it.out) data_free(it.out);
        if (it.owned_in) data_free(it.owned_in);
        if (it.keep) host.free(it.keep);
    }
    host.destroy(s);
}

void drop_map_state(TaskCtx& ctx)
{
    if (!ctx.task_state) return;
    destroy_map_state(static_cast<TaskState*>(ctx.task_state), *ctx.host);
    ctx.task_state = nullptr;
}

}  // namespace

Step map_prepare(TaskCtx& ctx, const MapOps& ops)
{
    MapState* s = ctx.host->create<MapState>();
    if (!s) return out_of_memory(ctx);
    s->destroy = &destroy_map_state;
    s->items.init(*ctx.host, AGES_MEM_TEMP);
    ctx.task_state = static_cast<TaskState*>(s);

    uint32_t slices = 0;
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        PointsRef ref;
        bool failed = false;
        if (!to_points(ctx, item(ctx, 0, i), &ref, &failed)) {
            if (failed) return out_of_memory(ctx);
            continue;
        }
        MapItem it = {ref.owned, ref.data, nullptr, nullptr, slices, 1, 0};
        if (!s->items.push(it)) {
            release(ref);
            return out_of_memory(ctx);
        }
        MapItem& m = s->items[s->items.size() - 1];
        const uint32_t n = m.in->points.size();
        m.out = point_data_clone(m.in);
        if (!m.out || !ops.prepare(ctx, m.in, m.out)) return out_of_memory(ctx);
        if (ops.filter && n) {
            m.keep = static_cast<uint8_t*>(ctx.host->alloc_bytes(n, 8, AGES_MEM_TEMP));
            if (!m.keep) return out_of_memory(ctx);
            memset(m.keep, 1, n);
        }
        if (ops.parallel(ctx, m.in) && n > kChunk) m.slices = (n + kChunk - 1) / kChunk;
        slices += m.slices;
    }
    ctx.slice_count = slices ? slices : 1;
    return Step::Done;
}

Step map_slice(TaskCtx& ctx, uint32_t slice, const MapOps& ops)
{
    MapState* s = static_cast<MapState*>(static_cast<TaskState*>(ctx.task_state));
    if (!s) return Step::Error;
    for (MapItem& m : s->items) {
        if (slice < m.first_slice || slice >= m.first_slice + m.slices) continue;
        const uint32_t n = m.in->points.size();
        uint32_t begin = 0, end = n;
        if (m.slices > 1) {
            begin = (slice - m.first_slice) * kChunk;
            end = n - begin < kChunk ? n : begin + kChunk;
        }
        if (begin < end && !ops.range(ctx, m.in, m.out, m.keep, begin, end)) {
            __atomic_store_n(&m.failed, 1u, __ATOMIC_RELAXED);
            return out_of_memory(ctx);
        }
    }
    return Step::Done;
}

Step map_finish(TaskCtx& ctx, const MapOps& ops)
{
    MapState* s = static_cast<MapState*>(static_cast<TaskState*>(ctx.task_state));
    if (!s) return Step::Error;
    for (MapItem& m : s->items) {
        if (m.failed) {
            drop_map_state(ctx);
            return Step::Error;
        }
        PointData* out = m.out;
        const uint32_t n = out->points.size();
        if (ops.filter && m.keep) {
            uint32_t kept = 0;
            for (uint32_t i = 0; i < n; ++i) kept += m.keep[i] ? 1u : 0u;
            if (kept != n) {
                uint32_t* indices = ctx.scratch->alloc<uint32_t>(kept ? kept : 1);
                if (!indices) {
                    drop_map_state(ctx);
                    return out_of_memory(ctx);
                }
                uint32_t at = 0;
                for (uint32_t i = 0; i < n; ++i)
                    if (m.keep[i]) indices[at++] = i;
                PointData* filtered = point_data_gather(out, indices, kept);
                if (!filtered) {
                    drop_map_state(ctx);
                    return out_of_memory(ctx);
                }
                data_free(out);
                out = filtered;
            }
        }
        m.out = nullptr;
        if (!publish(ctx, 0, out)) {
            drop_map_state(ctx);
            return out_of_memory(ctx);
        }
    }
    drop_map_state(ctx);
    return Step::Done;
}

int compare_no_case(const char* a, const char* b)
{
    while (*a && lower(*a) == lower(*b)) {
        ++a;
        ++b;
    }
    const int x = static_cast<uint8_t>(lower(*a)), y = static_cast<uint8_t>(lower(*b));
    return x < y ? -1 : (x > y ? 1 : 0);
}

bool contains_no_case(const char* text, const char* part)
{
    for (;; ++text) {
        const char *t = text, *p = part;
        while (*p && lower(*t) == lower(*p)) {
            ++t;
            ++p;
        }
        if (!*p) return true;
        if (!*text) return false;
    }
}

bool matches_wildcard(const char* text, const char* pattern)
{
    const char *star = nullptr, *resume = nullptr;
    while (*text) {
        if (*pattern == '*') {
            star = pattern++;
            resume = text;
        } else if (*pattern == '?' || (*pattern && lower(*pattern) == lower(*text))) {
            ++pattern;
            ++text;
        } else if (star) {
            pattern = star + 1;
            text = ++resume;
        } else {
            return false;
        }
    }
    while (*pattern == '*') ++pattern;
    return !*pattern;
}

bool read_constant(const Strings& strings, const ages_pcg_constant& c, Value* out)
{
    if (c.type == 0) {
        *out = value_f64(0);
        return true;
    }
    if (!attr_type_valid(c.type)) return false;
    const bool text = c.type == AGES_PCG_ATTR_STRING || c.type == AGES_PCG_ATTR_NAME;
    const void* at = strings.data(c.offset, text ? sizeof(uint32_t) : attr_type_size(c.type), 1);
    if (!at) return false;
    if (!text) {
        *out = value_load(c.type, at);
        return true;
    }
    uint32_t offset;
    memcpy(&offset, at, sizeof offset);
    const char* s = strings.at(offset);
    *out = value_default(c.type);
    // No table while validating.
    if (strings.table) out->u = strings.intern(s ? s : "");
    return true;
}

bool check_constant(const Strings& strings, const ages_pcg_constant& c, DiagSink& diag, const char* field)
{
    Value v;
    return read_constant(strings, c, &v) || bad_setting(diag, field);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
