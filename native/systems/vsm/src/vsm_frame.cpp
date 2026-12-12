// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame: begin_frame, the two invalidation phases, light setup, commit and
// readback. The maths and the caching rules live in epic/; this file orders the
// calls, owns the output arrays and checks arguments.
//
// Everything a RANGE call touches is fixed by the MAIN call before it, and each
// index writes only its own slot, so results do not depend on how a range is
// split or which thread runs it.
#include "epic/vsm_cache_frame.h"
#include "epic/vsm_clipmap.h"
#include "epic/vsm_local.h"
#include "epic/vsm_mobility.h"
#include "src/vsm_context.h"

namespace ages {
namespace vsm {

namespace {

constexpr uint64_t kMaxPhaseItems = 1u << 26;

const Light& light_of(const ages_plugin_ctx* ctx, uint64_t id) { return ctx->lights[HandlePool::index(id)]; }
const View& view_of(const ages_plugin_ctx* ctx, uint64_t id) { return ctx->views[HandlePool::index(id)]; }

/* ---- begin_frame ---------------------------------------------------------- */

// Finds or creates the entry of every pair and picks the pair that owns it.
ages_result build_pairs(ages_plugin_ctx* ctx, const ages_vsm_frame_desc& desc)
{
    if (!ctx->pairs.resize(desc.pair_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < desc.pair_count; ++i) {
        Pair& p = ctx->pairs[i];
        memset(&p, 0, sizeof p);
        p.view = desc.pairs[i].view.id;
        p.light = desc.pairs[i].light.id;
        const Light& l = light_of(ctx, p.light);
        const ages_vsm_view_desc& view = view_of(ctx, p.view).desc;
        const bool directional = l.desc.type == AGES_VSM_LIGHT_DIRECTIONAL;
        const uint32_t maps = directional ? clipmap_level_range(ctx->config, ctx->space, view).count
                                          : local_map_count(l.desc.type);
        CacheEntry* e = ctx->entries.find_or_create(p.light, directional ? p.view : 0, l.desc.type, maps);
        if (!e) return AGES_ERR_OUT_OF_MEMORY;
        p.entry = e;
        const bool transient = (view.flags & AGES_VSM_VIEW_TRANSIENT) != 0;
        reference_entry(e, i, ctx->frame_number, transient);
        p.primary = e->primary_pair;
        if (!directional) {
            const uint32_t mip = local_view_mip(ctx->params, view, l.desc, local_light_res_bias(ctx->config, l));
            Pair& owner = ctx->pairs[p.primary];
            if (p.primary == i || mip < owner.min_mip) owner.min_mip = mip;
        }
    }
    return AGES_OK;
}

// High-water marks: the maps this frame could allocate at most.
void grow_needs(ages_plugin_ctx* ctx)
{
    uint64_t full = 0, directional = 0;
    for (uint32_t i = 0; i < ctx->entries.size(); ++i) {
        const CacheEntry* e = ctx->entries[i];
        if (e->dead) continue;
        full += e->map_count;
        if (e->type == AGES_VSM_LIGHT_DIRECTIONAL) directional += e->map_count;
    }
    const uint32_t limit = pool_layout(ctx->config).max_full_maps;
    const uint32_t f = full > limit ? limit : static_cast<uint32_t>(full);
    const uint32_t d = directional > limit ? limit : static_cast<uint32_t>(directional);
    if (f > ctx->needs.full_maps) ctx->needs.full_maps = f;
    if (d > ctx->needs.directional_maps) ctx->needs.directional_maps = d;
    if (ctx->caster_pool.slot_count() > ctx->needs.caster_slots) ctx->needs.caster_slots = ctx->caster_pool.slot_count();
}

}  // namespace

ages_result AGES_CALL begin_frame(ages_plugin_ctx* ctx, const ages_vsm_frame_desc* desc, ages_vsm_frame_info* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    if (desc->size != sizeof *desc || desc->version != AGES_VSM_FRAME_DESC_VERSION) return AGES_ERR_VERSION;
    if ((desc->pair_count && !desc->pairs) || desc->pair_count > kMaxPairs ||
        (desc->flags & ~(AGES_VSM_FRAME_CACHE_DISABLED | AGES_VSM_FRAME_DROP_ALL)))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < desc->pair_count; ++i)
        if (!ctx->view_pool.valid(desc->pairs[i].view.id) || !ctx->light_pool.valid(desc->pairs[i].light.id))
            return AGES_ERR_INVALID_HANDLE;

    // A frame that never reached end_frame leaves the GPU pages in doubt.
    if (ctx->stage != kIdle) ctx->drop_all = 1;
    ctx->stage = kIdle;
    ctx->outputs_valid = 0;
    drop_dead_entries(ctx);
    ctx->marked.clear();

    ctx->frame_number = desc->frame_number;
    for (uint32_t i = 0; i < ctx->light_pool.size(); ++i)
        light_update_mobility(&ctx->lights[ctx->light_pool.index_at(i)], desc->frame_number,
                              ctx->config.light_active_frame_count);

    const bool cache_enabled =
        (ctx->config.flags & AGES_VSM_CFG_CACHE) != 0 && !(desc->flags & AGES_VSM_FRAME_CACHE_DISABLED);
    const bool dropped = ctx->drop_all != 0 || (desc->flags & AGES_VSM_FRAME_DROP_ALL) != 0;
    ctx->drop_all = 0;
    ctx->prev_data = cache_enabled && ctx->has_prev_data && !dropped;

    ctx->params.config = &ctx->config;
    ctx->params.space = &ctx->space;
    ctx->params.frame_number = desc->frame_number;
    ctx->params.global_lod_bias = ctx->dynres.bias;
    ctx->params.cache_enabled = cache_enabled;

    for (uint32_t i = 0; i < ctx->entries.size(); ++i) {
        CacheEntry* e = ctx->entries[i];
        e->referenced = 0;
        e->rendering = 0;
        if (!ctx->prev_data) e->invalidate();
    }
    const ages_result built = build_pairs(ctx, *desc);
    if (built != AGES_OK) {
        ctx->drop_all = 1;
        return built;
    }
    schedule_distant(ctx->entries, ctx->frame_number);
    grow_needs(ctx);
    refresh_resources(ctx);
    // A pool replaced just now holds nothing, whatever the entries say.
    if (ctx->drop_all) {
        ctx->drop_all = 0;
        ctx->prev_data = 0;
        for (uint32_t i = 0; i < ctx->entries.size(); ++i) ctx->entries[i]->invalidate();
    }

    ages_vsm_frame_info& info = ctx->info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    info.version = AGES_VSM_FRAME_INFO_VERSION;
    info.frame_number = desc->frame_number;
    info.pair_count = desc->pair_count;
    if (ctx->prev_data) info.flags |= AGES_VSM_INFO_PREV_GPU_DATA;
    if (ctx->resources.generation != ctx->reported_generation) info.flags |= AGES_VSM_INFO_RESOURCES_CHANGED;
    ctx->stage = kBegun;
    *out = info;
    return AGES_OK;
}

/* ---- invalidation --------------------------------------------------------- */

ages_result AGES_CALL invalidation_begin(ages_plugin_ctx* ctx, int32_t phase, ages_vsm_invalidation_info* out)
{
    if (!ctx || !out || (phase != AGES_VSM_PHASE_PRE && phase != AGES_VSM_PHASE_POST)) return AGES_ERR_INVALID_ARG;
    const Stage need = phase == AGES_VSM_PHASE_PRE ? kBegun : kPreDone;
    const Stage open = phase == AGES_VSM_PHASE_PRE ? kPreOpen : kPostOpen;
    if (ctx->stage != need && ctx->stage != open) return AGES_ERR_STATE;

    PhaseWork& w = ctx->work;
    w.events.clear();
    w.targets.clear();
    w.max_per_event = 0;
    w.end_bound = 0;
    if (ctx->prev_data && !collect_targets(ctx->entries, &w.targets)) return AGES_ERR_OUT_OF_MEMORY;

    uint64_t total_maps = 0;
    for (uint32_t i = 0; i < w.targets.size(); ++i) total_maps += w.targets[i].map_count;
    const uint32_t static_maps = static_map_count(ctx->entries);

    uint64_t offset = 0, static_bound = 0;
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        const uint32_t slot = ctx->caster_pool.index_at(i);
        const Caster& c = ctx->casters[slot];
        const bool removed = (c.pending & kPendRemoved) != 0;
        const Cause cause = classify_caster(phase, c);
        if (phase == AGES_VSM_PHASE_POST && ctx->prev_data && !removed &&
            becomes_static(c, ctx->frame_number, ctx->config.frames_static_threshold))
            static_bound += uint64_t(batch_count(c.desc.instance_count)) * static_maps;

        // Casters with nothing to invalidate still take part in the bookkeeping.
        const bool bookkeeping =
            phase == AGES_VSM_PHASE_PRE
                ? (c.pending & (kPendRemoved | kPendRevealed)) != 0
                : !removed && ((c.pending & (kPendNew | kPendMoved)) != 0 ||
                               casts_shadow(c.desc) != (c.gpu_casts != 0));
        if (cause == kCauseNone && !bookkeeping) continue;

        InvalidationEvent e;
        memset(&e, 0, sizeof e);
        e.slot = slot;
        e.generation = HandlePool::generation(ctx->caster_pool.id_at(i));
        e.serial = c.serial;
        e.removed = removed;
        e.cause = ctx->prev_data ? cause : kCauseNone;
        // PRE sees what the GPU still holds, POST what it is about to hold.
        if (phase == AGES_VSM_PHASE_PRE) {
            memcpy(e.center, c.gpu_center, sizeof e.center);
            e.radius = c.gpu_radius;
            e.first_instance = c.gpu_first;
            e.instance_count = c.gpu_count;
        } else {
            memcpy(e.center, c.desc.bounds_center, sizeof e.center);
            e.radius = c.desc.bounds_radius;
            e.first_instance = c.desc.first_instance;
            e.instance_count = c.desc.instance_count;
        }
        e.cached_as_dynamic = c.dynamic;
        e.casts = casts_shadow(c.desc);
        e.marks_dynamic = marks_dynamic(static_cast<Cause>(e.cause), c);
        const uint64_t bound = e.cause == kCauseNone ? 0 : uint64_t(batch_count(e.instance_count)) * total_maps;
        if (offset + bound > kMaxPhaseItems) return AGES_ERR_OUT_OF_MEMORY;
        e.item_offset = static_cast<uint32_t>(offset);
        e.item_bound = static_cast<uint32_t>(bound);
        offset += bound;
        if (e.item_bound > w.max_per_event) w.max_per_event = e.item_bound;
        if (!w.events.push(e)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (offset + static_bound > kMaxPhaseItems) return AGES_ERR_OUT_OF_MEMORY;
    w.end_bound = static_cast<uint32_t>(offset + static_bound);
    if (!w.scratch.resize(static_cast<uint32_t>(offset)) || !w.counts.resize(w.events.size()))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.counts.size(); ++i) w.counts[i] = kNotRun;

    ctx->stage = open;
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = AGES_VSM_INVALIDATION_INFO_VERSION;
    out->phase = phase;
    out->event_count = w.events.size();
    out->max_items_per_event = w.max_per_event;
    out->end_item_bound = w.end_bound;
    return AGES_OK;
}

namespace {

bool item_view_ok(const ages_view& v)
{
    return v.stride == sizeof(ages_vsm_invalidation_item) && (v.count == 0 || v.data);
}

void run_event(ages_plugin_ctx* ctx, uint32_t i)
{
    PhaseWork& w = ctx->work;
    const InvalidationEvent& e = w.events[i];
    const bool radius_cull = (ctx->config.flags & AGES_VSM_CFG_INVALIDATE_RADIUS_CULL) != 0;
    w.counts[i] = e.item_bound ? write_event_items(e, w.targets.data(), w.targets.size(), radius_cull,
                                                   w.scratch.data() + e.item_offset)
                               : 0u;
}

// Copies the items of events [begin, end) to `out`, which is large enough.
uint32_t gather(const PhaseWork& w, uint32_t begin, uint32_t end, ages_vsm_invalidation_item* out)
{
    uint32_t at = 0;
    for (uint32_t i = begin; i < end; ++i) {
        const uint32_t n = w.counts[i];
        if (n) memcpy(out + at, w.scratch.data() + w.events[i].item_offset, size_t(n) * sizeof *out);
        at += n;
    }
    return at;
}

bool phase_open(const ages_plugin_ctx* ctx, int32_t phase)
{
    return (phase == AGES_VSM_PHASE_PRE && ctx->stage == kPreOpen) ||
           (phase == AGES_VSM_PHASE_POST && ctx->stage == kPostOpen);
}

// The caster an event refers to, if it still exists.
Caster* event_caster(ages_plugin_ctx* ctx, const InvalidationEvent& e)
{
    const uint64_t id = ctx->caster_pool.id_of_index(e.slot);
    return id && HandlePool::generation(id) == e.generation ? &ctx->casters[e.slot] : nullptr;
}

bool is_marked(const ages_plugin_ctx* ctx, uint32_t slot, uint32_t generation)
{
    uint32_t lo = 0, hi = ctx->marked.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (ctx->marked[mid].slot < slot) lo = mid + 1u;
        else hi = mid;
    }
    return lo < ctx->marked.size() && ctx->marked[lo].slot == slot && ctx->marked[lo].generation == generation;
}

// Keeps `marked` sorted by slot.
bool mark(ages_plugin_ctx* ctx, uint32_t slot, uint32_t generation)
{
    uint32_t lo = 0, hi = ctx->marked.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (ctx->marked[mid].slot < slot) lo = mid + 1u;
        else hi = mid;
    }
    if (lo < ctx->marked.size() && ctx->marked[lo].slot == slot) {
        ctx->marked[lo].generation = generation;
        return true;
    }
    return ctx->marked.insert(lo, MarkedCaster{slot, generation});
}

// Whether a dynamic caster turns static in this POST phase.
bool turns_static(const ages_plugin_ctx* ctx, uint32_t slot, uint64_t id)
{
    const Caster& c = ctx->casters[slot];
    return ctx->prev_data && !(c.pending & kPendRemoved) &&
           !is_marked(ctx, slot, HandlePool::generation(id)) &&
           becomes_static(c, ctx->frame_number, ctx->config.frames_static_threshold);
}

void finish_pre(ages_plugin_ctx* ctx)
{
    PhaseWork& w = ctx->work;
    for (uint32_t i = 0; i < w.events.size(); ++i) {
        const InvalidationEvent& e = w.events[i];
        Caster* c = event_caster(ctx, e);
        if (!c) continue;
        if (e.removed) {
            ctx->caster_pool.free(ctx->caster_pool.id_of_index(e.slot));
            continue;
        }
        if (c->serial == e.serial) c->pending &= ~kPendRevealed;
    }
}

void finish_post(ages_plugin_ctx* ctx)
{
    PhaseWork& w = ctx->work;
    // The instance buffer now holds what the events captured.
    for (uint32_t i = 0; i < w.events.size(); ++i) {
        const InvalidationEvent& e = w.events[i];
        Caster* c = event_caster(ctx, e);
        if (!c) continue;
        memcpy(c->gpu_center, e.center, sizeof e.center);
        c->gpu_radius = e.radius;
        c->gpu_first = e.first_instance;
        c->gpu_count = e.instance_count;
        c->gpu_casts = e.casts;
        c->gpu_known = 1;
        if (c->serial == e.serial) c->pending &= ~(kPendNew | kPendMoved);
    }
    for (uint32_t i = 0; i < ctx->marked.size(); ++i) {
        const MarkedCaster& m = ctx->marked[i];
        const uint64_t id = ctx->caster_pool.id_of_index(m.slot);
        if (!id || HandlePool::generation(id) != m.generation) continue;
        Caster& c = ctx->casters[m.slot];
        if (!(c.pending & kPendRemoved)) mark_invalidated(&c, ctx->frame_number);
    }
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        const uint32_t slot = ctx->caster_pool.index_at(i);
        age_dynamic_caster(&ctx->casters[slot], ctx->frame_number, turns_static(ctx, slot, ctx->caster_pool.id_at(i)));
    }
    ctx->marked.clear();
}

}  // namespace

ages_result AGES_CALL invalidation_range(ages_plugin_ctx* ctx, int32_t phase, uint32_t begin, uint32_t end,
                                         uint32_t worker_index, const ages_view* out_items, uint32_t* out_count)
{
    (void)worker_index;  // each event has its own scratch
    if (!ctx || !out_count || !out_items || !item_view_ok(*out_items)) return AGES_ERR_INVALID_ARG;
    if (!phase_open(ctx, phase)) return AGES_ERR_STATE;
    if (begin > end || end > ctx->work.events.size()) return AGES_ERR_INVALID_ARG;
    uint64_t total = 0;
    for (uint32_t i = begin; i < end; ++i) {
        run_event(ctx, i);
        total += ctx->work.counts[i];
    }
    *out_count = static_cast<uint32_t>(total);
    if (total > out_items->count) return AGES_ERR_BUFFER_TOO_SMALL;
    gather(ctx->work, begin, end, static_cast<ages_vsm_invalidation_item*>(out_items->data));
    return AGES_OK;
}

ages_result AGES_CALL invalidation_end(ages_plugin_ctx* ctx, int32_t phase, ages_view out_items, uint32_t* out_count)
{
    if (!ctx || !out_count || !item_view_ok(out_items)) return AGES_ERR_INVALID_ARG;
    if (!phase_open(ctx, phase)) return AGES_ERR_STATE;
    PhaseWork& w = ctx->work;
    const bool post = phase == AGES_VSM_PHASE_POST;

    uint64_t total = 0;
    for (uint32_t i = 0; i < w.events.size(); ++i) {
        if (w.counts[i] == kNotRun) run_event(ctx, i);
        total += w.counts[i];
    }
    // Everything that can fail happens before any state changes.
    for (uint32_t i = 0; i < w.events.size(); ++i)
        if (w.events[i].marks_dynamic && !mark(ctx, w.events[i].slot, w.events[i].generation))
            return AGES_ERR_OUT_OF_MEMORY;

    const uint32_t static_maps = static_map_count(ctx->entries);
    if (post) {
        for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
            const uint32_t slot = ctx->caster_pool.index_at(i);
            if (turns_static(ctx, slot, ctx->caster_pool.id_at(i)))
                total += uint64_t(batch_count(ctx->casters[slot].desc.instance_count)) * static_maps;
        }
    }
    *out_count = static_cast<uint32_t>(total);
    if (total > out_items.count) return AGES_ERR_BUFFER_TOO_SMALL;

    ages_vsm_invalidation_item* out = static_cast<ages_vsm_invalidation_item*>(out_items.data);
    uint32_t at = gather(w, 0, w.events.size(), out);
    if (post) {
        for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
            const uint32_t slot = ctx->caster_pool.index_at(i);
            if (!turns_static(ctx, slot, ctx->caster_pool.id_at(i))) continue;
            const Caster& c = ctx->casters[slot];
            at = write_static_items(ctx->entries, c.desc.first_instance, c.desc.instance_count, out, at);
        }
        finish_post(ctx);
        ctx->stage = kPostDone;
    } else {
        finish_pre(ctx);
        ctx->stage = kPreDone;
    }
    return AGES_OK;
}

/* ---- setup and commit ----------------------------------------------------- */

namespace {

void setup_pair(ages_plugin_ctx* ctx, uint32_t i)
{
    Pair& p = ctx->pairs[i];
    if (p.primary != i || p.done) return;
    p.done = 1;
    CacheEntry* e = p.entry;
    if (e->dead || !ctx->light_pool.valid(p.light) || !ctx->view_pool.valid(p.view)) return;
    const Light& l = light_of(ctx, p.light);
    const View& v = view_of(ctx, p.view);
    const uint32_t light_slot = HandlePool::index(p.light);
    const uint32_t view_slot = HandlePool::index(p.view);
    if (e->type == AGES_VSM_LIGHT_DIRECTIONAL)
        clipmap_setup(ctx->params, e, l.desc, l.mobility, v.desc, light_slot, view_slot);
    else
        local_setup(ctx->params, e, l.desc, p.min_mip, local_light_res_bias(ctx->config, l), light_slot, view_slot);
}

// Next data, projection records and raster views.
bool build_outputs(ages_plugin_ctx* ctx)
{
    EntryList& list = ctx->entries;
    uint32_t next_count = 0, record_count = 0, view_count = 0;
    count_records(list, &record_count, &next_count);
    for (uint32_t i = 0; i < list.size(); ++i)
        if (entry_renders(list[i])) view_count += list[i]->map_count * entry_mip_count(*list[i]);
    ctx->next_data.clear();
    if (!ctx->next_data.resize(next_count) || !ctx->record_ids.resize(record_count) ||
        !ctx->records.resize(record_count) || !ctx->raster_views.resize(view_count))
        return false;
    write_records(list, ctx->record_ids.data(), ctx->records.data(), ctx->next_data.data());

    // Directional views first, then local, as ids were handed out.
    uint32_t v = 0;
    for (int local = 0; local < 2; ++local) {
        for (uint32_t i = 0; i < list.size(); ++i) {
            CacheEntry* e = list[i];
            if (!entry_renders(e) || (e->type != AGES_VSM_LIGHT_DIRECTIONAL) != (local != 0)) continue;
            Pair& p = ctx->pairs[e->primary_pair];
            p.first_raster_view = v;
            p.raster_view_count = write_raster_views(ctx->params, *e, light_of(ctx, e->light).desc,
                                                     ctx->prev_data != 0, ctx->raster_views.data() + v);
            v += p.raster_view_count;
            e->rendering = 1;
        }
    }
    return true;
}

bool build_bindings(ages_plugin_ctx* ctx)
{
    if (!ctx->bindings.resize(ctx->pairs.size())) return false;
    for (uint32_t i = 0; i < ctx->pairs.size(); ++i) {
        const Pair& p = ctx->pairs[i];
        const Pair& owner = ctx->pairs[p.primary];
        const CacheEntry* e = p.entry;
        ages_vsm_light_binding& b = ctx->bindings[i];
        memset(&b, 0, sizeof b);
        b.view.id = p.view;
        b.light.id = p.light;
        b.vsm_id = e->dead ? -1 : e->vsm_id;
        b.map_count = e->map_count;
        if (owner.raster_view_count) b.flags |= AGES_VSM_BINDING_RENDER;
        if (e->uncached) b.flags |= AGES_VSM_BINDING_UNCACHED;
        if (e->type == AGES_VSM_LIGHT_DIRECTIONAL) b.flags |= AGES_VSM_BINDING_DIRECTIONAL;
        else if (e->key_distant) b.flags |= AGES_VSM_BINDING_DISTANT;
        b.first_raster_view = owner.first_raster_view;
        b.raster_view_count = owner.raster_view_count;
    }
    return true;
}

bool build_dynamic_bits(ages_plugin_ctx* ctx)
{
    ctx->dynamic_words.clear();
    if (!ctx->dynamic_words.resize(ctx->resources.dynamic_primitive_words)) return false;
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        const uint32_t slot = ctx->caster_pool.index_at(i);
        if (ctx->casters[slot].dynamic) ctx->dynamic_words[slot / 32u] |= 1u << (slot % 32u);
    }
    return true;
}

}  // namespace

ages_result AGES_CALL setup_lights_range(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end, uint32_t worker_index)
{
    (void)worker_index;  // each pair has its own entry
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->stage != kPostDone) return AGES_ERR_STATE;
    if (begin > end || end > ctx->pairs.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) setup_pair(ctx, i);
    return AGES_OK;
}

ages_result AGES_CALL commit_setup(ages_plugin_ctx* ctx, ages_vsm_frame_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    if (ctx->stage != kPostDone) return AGES_ERR_STATE;
    for (uint32_t i = 0; i < ctx->pairs.size(); ++i) setup_pair(ctx, i);

    IdAllocator ids;
    allocate_ids(ctx->entries, ctx->config, ctx->frame_number, ctx->params.cache_enabled, &ids);
    grow_needs(ctx);
    refresh_resources(ctx);
    if (!build_outputs(ctx) || !build_bindings(ctx) || !build_dynamic_bits(ctx)) {
        ctx->drop_all = 1;
        ctx->stage = kIdle;
        return AGES_ERR_OUT_OF_MEMORY;
    }

    uint32_t directional_ids = 0;
    for (uint32_t i = 0; i < ctx->pairs.size(); ++i) {
        const Pair& p = ctx->pairs[i];
        if (p.primary == i && p.entry->type == AGES_VSM_LIGHT_DIRECTIONAL && !p.entry->dead && p.entry->vsm_id >= 0)
            ++directional_ids;
    }
    const ConstantsInput constants = {ids.full, ids.single, ids.slots(), directional_ids};
    write_frame_constants(ctx->params, ctx->resources, constants, &ctx->constants);

    ages_vsm_frame_info& info = ctx->info;
    info.num_shadow_map_slots = ids.slots();
    info.num_full_shadow_maps = ids.full;
    info.num_single_page_shadow_maps = ids.single;
    info.projection_record_count = ctx->records.size();
    info.next_data_count = ctx->next_data.size();
    info.raster_view_count = ctx->raster_views.size();
    info.light_binding_count = ctx->bindings.size();
    info.dynamic_primitive_word_count = ctx->dynamic_words.size();
    if (ctx->raster_views.size()) info.flags |= AGES_VSM_INFO_ANY_TO_RENDER;
    if (ctx->resources.generation != ctx->reported_generation) info.flags |= AGES_VSM_INFO_RESOURCES_CHANGED;
    ctx->reported_generation = ctx->resources.generation;
    ctx->resources.flags = 0;
    ctx->stage = kCommitted;
    ctx->outputs_valid = 1;
    *out = info;
    return AGES_OK;
}

/* ---- outputs -------------------------------------------------------------- */

namespace {

ages_result check_out(const ages_plugin_ctx* ctx, const ages_view& v, uint32_t stride, uint32_t n, uint32_t* out_count)
{
    if (!ctx || !out_count || v.stride != stride || (v.count && !v.data)) return AGES_ERR_INVALID_ARG;
    if (!ctx->outputs_valid) return AGES_ERR_STATE;
    *out_count = n;
    return n > v.count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

template <class T>
ages_result copy_out(const ages_plugin_ctx* ctx, const ages_view& v, const Array<T>& from, uint32_t* out_count)
{
    const ages_result r = check_out(ctx, v, sizeof(T), ctx ? from.size() : 0u, out_count);
    if (r == AGES_OK && from.size()) memcpy(v.data, from.data(), size_t(from.size()) * sizeof(T));
    return r;
}

}  // namespace

ages_result AGES_CALL get_light_bindings(ages_plugin_ctx* ctx, ages_view out, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return copy_out(ctx, out, ctx->bindings, out_count);
}

ages_result AGES_CALL get_projection_records(ages_plugin_ctx* ctx, ages_view out_ids, ages_view out_records,
                                             uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t n = ctx->records.size();
    const ages_result ids = check_out(ctx, out_ids, sizeof(uint32_t), n, out_count);
    const ages_result records = check_out(ctx, out_records, sizeof(ProjectionRecord), n, out_count);
    if (ids != AGES_OK) return ids;
    if (records != AGES_OK) return records;
    if (n) {
        memcpy(out_ids.data, ctx->record_ids.data(), size_t(n) * sizeof(uint32_t));
        memcpy(out_records.data, ctx->records.data(), size_t(n) * sizeof(ProjectionRecord));
    }
    return AGES_OK;
}

ages_result AGES_CALL get_next_data(ages_plugin_ctx* ctx, ages_view out, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return copy_out(ctx, out, ctx->next_data, out_count);
}

ages_result AGES_CALL get_raster_views(ages_plugin_ctx* ctx, ages_view out, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return copy_out(ctx, out, ctx->raster_views, out_count);
}

ages_result AGES_CALL get_frame_constants(ages_plugin_ctx* ctx, ages_vsm_frame_constants* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    if (!ctx->outputs_valid) return AGES_ERR_STATE;
    *out = ctx->constants;
    return AGES_OK;
}

ages_result AGES_CALL get_dynamic_primitive_bits(ages_plugin_ctx* ctx, ages_view out_words, uint32_t* out_count)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return copy_out(ctx, out_words, ctx->dynamic_words, out_count);
}

/* ---- end, feedback, stats -------------------------------------------------- */

ages_result AGES_CALL end_frame(ages_plugin_ctx* ctx)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->stage != kCommitted) return AGES_ERR_STATE;
    for (uint32_t i = ctx->entries.size(); i-- > 0;) {
        CacheEntry* e = ctx->entries[i];
        if (e->rendering) mark_rendered(e, ctx->frame_number);
        if (e->dead || e->transient) ctx->entries.remove_at(i);
    }
    ctx->has_prev_data = ctx->params.cache_enabled && ctx->records.size() > 0;
    ctx->stage = kIdle;
    return AGES_OK;
}

ages_result AGES_CALL submit_feedback(ages_plugin_ctx* ctx, const ages_vsm_gpu_feedback* feedback)
{
    if (!ctx || !feedback) return AGES_ERR_INVALID_ARG;
    if (feedback->size != sizeof *feedback || feedback->version != AGES_VSM_GPU_FEEDBACK_VERSION)
        return AGES_ERR_VERSION;
    if (feedback->stat_count > AGES_VSM_STAT_WORDS || !is_finite(feedback->global_resolution_lod_bias))
        return AGES_ERR_INVALID_ARG;
    update_dynamic_resolution(&ctx->dynres, ctx->config, ctx->resources.max_physical_pages, ctx->frame_number,
                              *feedback);
    ctx->last_feedback_frame = feedback->frame_number;
    ctx->last_free_pages = feedback->free_physical_pages;
    ctx->last_overflow_flags = feedback->overflow_flags;
    memset(ctx->last_stats, 0, sizeof ctx->last_stats);
    memcpy(ctx->last_stats, feedback->stats, size_t(feedback->stat_count) * 4u);
    return AGES_OK;
}

ages_result AGES_CALL get_stats(ages_plugin_ctx* ctx, ages_vsm_stats* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_vsm_stats s;
    memset(&s, 0, sizeof s);
    s.size = sizeof s;
    s.version = AGES_VSM_STATS_VERSION;
    s.light_count = ctx->light_pool.size();
    s.view_count = ctx->view_pool.size();
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i) {
        const Caster& c = ctx->casters[ctx->caster_pool.index_at(i)];
        if (c.pending & kPendRemoved) continue;
        ++s.caster_count;
        if (c.dynamic) ++s.dynamic_caster_count;
    }
    for (uint32_t i = 0; i < ctx->entries.size(); ++i) {
        const CacheEntry* e = ctx->entries[i];
        if (e->dead) continue;
        ++s.cache_entry_count;
        if (!e->referenced) ++s.unreferenced_entry_count;
    }
    s.last_feedback_frame = ctx->last_feedback_frame;
    s.last_free_physical_pages = ctx->last_free_pages;
    s.global_resolution_lod_bias = ctx->dynres.bias;
    s.last_overflow_flags = ctx->last_overflow_flags;
    memcpy(s.last_stats, ctx->last_stats, sizeof s.last_stats);
    *out = s;
    return AGES_OK;
}

ages_result AGES_CALL invalidate_all(ages_plugin_ctx* ctx)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ctx->drop_all = 1;
    return AGES_OK;
}

}  // namespace vsm
}  // namespace ages
