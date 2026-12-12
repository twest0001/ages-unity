// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Asset registry: copy, validate, link by id (DESIGN section 3.1).
#include <string.h>

#include "iface_effects.hpp"
#include "runtime.hpp"
#include "ages/core/blob.hpp"

namespace ages {
namespace ab {

namespace {

uint32_t lower_bound(const Context& ctx, uint64_t id)
{
    uint32_t lo = 0, hi = ctx.assets.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (ctx.assets[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

constexpr uint64_t kMaxAsset = 64u << 20;
constexpr uint32_t kHeader = sizeof(ages_ab_asset_header);
// Layout version of EFFECT and ABILITY blobs this build reads.
constexpr uint32_t kDefVersion = 1;

}  // namespace

const Asset* Context::find(uint64_t id) const
{
    const uint32_t i = lower_bound(*this, id);
    return i < assets.size() && assets[i]->id == id ? assets[i] : nullptr;
}

const Asset* Context::find(uint64_t id, int32_t kind) const
{
    const Asset* a = find(id);
    return a && a->kind == kind && a->blob && linked ? a : nullptr;
}

namespace {

// The blob a link would use.
const uint8_t* effective(const Asset& a, uint64_t* size)
{
    if (a.pending) {
        if (size) *size = a.pending_size;
        return a.pending;
    }
    if (size) *size = a.size;
    return a.blob;
}

ages_result validate_kind(Host host, int32_t kind, const uint8_t* blob, uint64_t size)
{
    const ages_ab_asset_header& h = *reinterpret_cast<const ages_ab_asset_header*>(blob);
    switch (kind) {
    case AGES_AB_ASSET_TAGS: {
        tags::Dictionary d;
        return d.load(blob + kHeader, size - kHeader);
    }
    case AGES_AB_ASSET_CUE_ROUTES: return tags::cue_routes_validate(blob + kHeader, size - kHeader);
    case AGES_AB_ASSET_SCHEMA:
        return h.version == AGES_AB_SCHEMA_VERSION ? schema_validate(blob, size) : AGES_ERR_VERSION;
    case AGES_AB_ASSET_CURVES:
        return h.version == AGES_AB_CURVES_VERSION ? curves_validate(blob, size) : AGES_ERR_VERSION;
    case AGES_AB_ASSET_CALC:
        return h.version == AGES_AB_CALC_VERSION ? calc_validate(host, blob, size) : AGES_ERR_VERSION;
    case AGES_AB_ASSET_EFFECT:
        if (h.version != kDefVersion) return AGES_ERR_VERSION;
        return def_validate(host, kind, blob, size);
    case AGES_AB_ASSET_ABILITY:
        if (h.version != kDefVersion) return AGES_ERR_VERSION;
        return def_validate(host, kind, blob, size);
    default: return AGES_ERR_INVALID_ARG;
    }
}

void free_linked(Context& ctx, int32_t kind, void* linked)
{
    if (!linked) return;
    if (kind == AGES_AB_ASSET_SCHEMA) ctx.host.destroy(static_cast<SchemaLink*>(linked));
    else def_link_free(ctx.host, kind, linked);
}

void free_asset(Context& ctx, Asset* a)
{
    free_linked(ctx, a->kind, a->linked);
    ctx.host.free(a->blob);
    ctx.host.free(a->pending);
    ctx.host.destroy(a);
}

bool in_use(const Context& ctx, const Asset* asset)
{
    for (const World* w : ctx.worlds) {
        if (!w) continue;
        for (const Actor* a : w->actors) {
            if (!a) continue;
            if (a->schema == asset) return true;
            for (const ActiveEffect* e : a->effects)
                if (e->def == asset) return true;
            for (const Grant& g : a->grants)
                if (g.def == asset) return true;
        }
    }
    return false;
}

/* ---- link environment ----------------------------------------------------- */
const uint8_t* env_lookup(const LinkEnv& env, uint64_t id, int32_t kind)
{
    const Asset* a = env.ctx->find(id);
    return a && a->kind == kind ? effective(*a, nullptr) : nullptr;
}

bool env_has_curve_row(const LinkEnv& env, uint32_t row)
{
    for (const CurveRow& r : *static_cast<const Array<CurveRow>*>(env.user))
        if (r.row_id == row) return true;
    return false;
}

bool env_has_attribute(const LinkEnv& env, uint32_t attribute)
{
    for (const Asset* a : env.ctx->assets) {
        if (a->kind != AGES_AB_ASSET_SCHEMA) continue;
        const uint8_t* blob = effective(*a, nullptr);
        const ages_ab_schema& s = *reinterpret_cast<const ages_ab_schema*>(blob);
        const ages_ab_attr_def* defs = reinterpret_cast<const ages_ab_attr_def*>(blob + s.attributes.offset);
        for (uint32_t i = 0; i < s.attributes.count; ++i)
            if (defs[i].id == attribute) return true;
    }
    return false;
}

}  // namespace

ages_result assets_register(Context& ctx, const void* blob, uint64_t size)
{
    if (!blob || size < kHeader || size > kMaxAsset) return AGES_ERR_INVALID_ARG;
    ages_ab_asset_header h;
    memcpy(&h, blob, sizeof h);
    if (h.magic != AGES_AB_ASSET_MAGIC || !h.id || h.total_size != size) return AGES_ERR_CORRUPT_DATA;
    uint8_t* copy = static_cast<uint8_t*>(ctx.host.alloc_bytes(size, 8, AGES_MEM_ASSET));
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, blob, size);
    const ages_result r = validate_kind(ctx.host, h.kind, copy, size);
    if (r != AGES_OK) {
        ctx.host.free(copy);
        return r;
    }
    const uint32_t at = lower_bound(ctx, h.id);
    Asset* a = at < ctx.assets.size() && ctx.assets[at]->id == h.id ? ctx.assets[at] : nullptr;
    if (a && a->kind != h.kind) {
        ctx.host.free(copy);
        return AGES_ERR_INVALID_ARG;  // an id keeps its kind
    }
    if (!a) {
        a = ctx.host.create<Asset>();
        if (!a || !ctx.assets.insert(at, a)) {
            if (a) ctx.host.destroy(a);
            ctx.host.free(copy);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        a->id = h.id;
        a->kind = h.kind;
    }
    ctx.host.free(a->pending);
    a->pending = copy;
    a->pending_size = size;
    ctx.linked = false;
    return AGES_OK;
}

ages_result assets_unregister(Context& ctx, uint64_t id)
{
    const uint32_t at = lower_bound(ctx, id);
    if (at >= ctx.assets.size() || ctx.assets[at]->id != id) return AGES_ERR_NOT_FOUND;
    Asset* a = ctx.assets[at];
    if (in_use(ctx, a)) return AGES_ERR_STATE;
    ctx.assets.remove_at(at);
    if (ctx.tags_asset == a) {
        ctx.dict.unload();
        ctx.tags_asset = nullptr;
    }
    if (ctx.cue_routes == a) ctx.cue_routes = nullptr;
    if (a->kind == AGES_AB_ASSET_CURVES && a->blob) {
        uint32_t kept = 0;
        for (const CurveRow& r : ctx.curves) {
            const uint8_t* keys = reinterpret_cast<const uint8_t*>(r.keys);
            if (keys < a->blob || keys >= a->blob + a->size) ctx.curves[kept++] = r;
        }
        ctx.curves.resize(kept);
    }
    free_asset(ctx, a);
    ctx.linked = false;  // other assets may refer to it
    return AGES_OK;
}

ages_result assets_bind_native(Context& ctx, uint64_t calc, ages_ab_calc_native_fn fn, void* user)
{
    if (!calc) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx.natives.size(); ++i) {
        if (ctx.natives[i].id != calc) continue;
        if (!fn) {
            ctx.natives.remove_at(i);
        } else {
            ctx.natives[i].fn = fn;
            ctx.natives[i].user = user;
        }
        return AGES_OK;
    }
    if (!fn) return AGES_OK;
    return ctx.natives.push(NativeCalc{calc, fn, user}) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result assets_link_all(Context& ctx, uint32_t flags)
{
    (void)flags;  // live effects of changed assets are always re-evaluated
    for (const World* w : ctx.worlds)
        if (w && (w->in_frame || w->in_range)) return AGES_ERR_STATE;

    const uint32_t n = ctx.assets.size();
    Array<CurveRow> rows(ctx.host, AGES_MEM_ASSET);
    Array<void*> linked(ctx.host, AGES_MEM_TEMP);
    if (!linked.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    ages_result result = AGES_OK;
    const Asset* tags_asset = nullptr;
    const Asset* cue_asset = nullptr;
    tags::Dictionary dict;

    // Tables first: curves, the dictionary and cue routes.
    for (uint32_t i = 0; i < n; ++i) {
        const Asset& a = *ctx.assets[i];
        uint64_t size = 0;
        const uint8_t* blob = effective(a, &size);
        if (a.kind == AGES_AB_ASSET_TAGS) {
            if (tags_asset) {
                logf(ctx, AGES_LOG_ERROR, "link: more than one tag dictionary");
                result = AGES_ERR_CORRUPT_DATA;
            } else if (dict.load(blob + kHeader, size - kHeader) == AGES_OK) {
                tags_asset = &a;
            }
        } else if (a.kind == AGES_AB_ASSET_CUE_ROUTES) {
            cue_asset = &a;
        } else if (a.kind == AGES_AB_ASSET_CURVES) {
            const ages_ab_curve_table& t = *reinterpret_cast<const ages_ab_curve_table*>(blob);
            const ages_ab_curve_row* r = reinterpret_cast<const ages_ab_curve_row*>(blob + t.rows.offset);
            const ages_ab_curve_key* keys = reinterpret_cast<const ages_ab_curve_key*>(blob + t.keys.offset);
            for (uint32_t k = 0; k < t.rows.count; ++k) {
                uint32_t at = 0, hi = rows.size();
                while (at < hi) {
                    const uint32_t mid = at + (hi - at) / 2;
                    if (rows[mid].row_id < r[k].row_id) at = mid + 1;
                    else hi = mid;
                }
                if (at < rows.size() && rows[at].row_id == r[k].row_id) {
                    logf(ctx, AGES_LOG_ERROR, "link: curve row #%08x defined twice", r[k].row_id);
                    result = AGES_ERR_CORRUPT_DATA;
                } else if (!rows.insert(at, CurveRow{r[k].row_id, r[k].key_count, keys + r[k].key_begin})) {
                    return AGES_ERR_OUT_OF_MEMORY;
                }
            }
        }
    }

    LinkEnv env{&ctx, &dict, env_lookup, env_has_curve_row, env_has_attribute, &rows};
    for (uint32_t i = 0; i < n; ++i) {
        const Asset& a = *ctx.assets[i];
        uint64_t size = 0;
        const uint8_t* blob = effective(a, &size);
        if (a.kind == AGES_AB_ASSET_SCHEMA) {
            SchemaLink* s = ctx.host.create<SchemaLink>(ctx.host);
            if (!s || !schema_link(ctx.host, blob, *s)) {
                logf(ctx, AGES_LOG_ERROR, "link: asset %llu: attribute bounds form a cycle",
                     static_cast<unsigned long long>(a.id));
                if (s) ctx.host.destroy(s);
                result = AGES_ERR_CORRUPT_DATA;
                continue;
            }
            linked[i] = s;
            const ages_ab_schema& schema = *reinterpret_cast<const ages_ab_schema*>(blob);
            for (uint32_t k = 0; k < schema.attributes.count; ++k)
                if (s->attributes[k].default_value.curve_row
                    && !env_has_curve_row(env, s->attributes[k].default_value.curve_row)) {
                    logf(ctx, AGES_LOG_ERROR, "link: asset %llu: missing curve row", static_cast<unsigned long long>(a.id));
                    result = AGES_ERR_CORRUPT_DATA;
                }
            for (uint32_t k = 0; k < s->rule_count; ++k) {
                const uint64_t calc = s->rules[k].calc;
                if (!calc) continue;
                const uint8_t* p = env_lookup(env, calc, AGES_AB_ASSET_CALC);
                const ages_ab_calc_program* program = reinterpret_cast<const ages_ab_calc_program*>(p);
                bool good = program && program->purpose == AGES_AB_CALC_META_RULE;
                if (good && calc_needs_main(p)) s->native_rules = true;
                if (good && (program->flags & AGES_AB_CALC_NATIVE)) {
                    good = false;
                    for (const NativeCalc& c : ctx.natives) good |= c.id == calc;
                }
                if (!good) {
                    logf(ctx, AGES_LOG_ERROR, "link: asset %llu: bad meta rule calc", static_cast<unsigned long long>(a.id));
                    result = AGES_ERR_CORRUPT_DATA;
                }
            }
        } else if (a.kind == AGES_AB_ASSET_EFFECT || a.kind == AGES_AB_ASSET_ABILITY) {
            if (!def_link(env, a, blob, &linked[i])) result = AGES_ERR_CORRUPT_DATA;
        }
    }

    if (result != AGES_OK) {
        for (uint32_t i = 0; i < n; ++i) free_linked(ctx, ctx.assets[i]->kind, linked[i]);
        return result;
    }

    for (World* w : ctx.worlds)
        if (w) effects_relink_prepare(*w);

    // Commit. Schema changes need the old layout to remap actor values by id.
    for (uint32_t i = 0; i < n; ++i) {
        Asset& a = *ctx.assets[i];
        if (a.kind == AGES_AB_ASSET_SCHEMA && a.pending && a.blob) {
            // Rebuild the attribute arrays of live actors of this schema.
            const SchemaLink& before = *static_cast<const SchemaLink*>(a.linked);
            const SchemaLink& after = *static_cast<const SchemaLink*>(linked[i]);
            for (World* w : ctx.worlds) {
                if (!w) continue;
                for (Actor* actor : w->actors) {
                    if (!actor || actor->schema != &a) continue;
                    Array<float> values(ctx.host, AGES_MEM_TEMP);
                    if (!values.resize(after.count)) return AGES_ERR_OUT_OF_MEMORY;
                    for (uint32_t k = 0; k < after.count; ++k) {
                        const int32_t old = schema_column(before, after.attributes[k].id);
                        values[k] = old >= 0 ? actor->base[uint32_t(old)]
                                             : after.attributes[k].default_value.value;
                    }
                    actor->mods.clear();
                    if (!actor->base.resize(after.count) || !actor->current.resize(after.count)
                        || !actor->dirty.resize(after.count))
                        return AGES_ERR_OUT_OF_MEMORY;
                    for (uint32_t k = 0; k < after.count; ++k) {
                        actor->base[k] = actor->current[k] = values[k];
                        actor->dirty[k] = 0;
                    }
                    actor->dirty_count = 0;
                }
            }
        }
        if (a.pending) {
            ctx.host.free(a.blob);
            a.blob = a.pending;
            a.size = a.pending_size;
            a.pending = nullptr;
            a.pending_size = 0;
            a.crc = crc32(a.blob, a.size);
        }
        free_linked(ctx, a.kind, a.linked);
        a.linked = linked[i];
    }
    ctx.curves.swap(rows);
    ctx.tags_asset = tags_asset;
    ctx.cue_routes = cue_asset;
    if (tags_asset) ctx.dict.load(tags_asset->blob + kHeader, tags_asset->size - kHeader);
    else ctx.dict.unload();
    ctx.linked = true;
    for (World* w : ctx.worlds)
        if (w) effects_relink(*w);
    return AGES_OK;
}

void assets_destroy(Context& ctx)
{
    ctx.dict.unload();
    ctx.tags_asset = nullptr;
    ctx.cue_routes = nullptr;
    for (Asset* a : ctx.assets) free_asset(ctx, a);
    ctx.assets.clear();
    ctx.curves.clear();
    ctx.natives.clear();
}

}  // namespace ab
}  // namespace ages
