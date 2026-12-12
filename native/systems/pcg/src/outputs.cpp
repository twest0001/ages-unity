// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What generation publishes (DESIGN.md section 9): spawn batches with stable
// ids, per-cell diffs and the event queue.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

uint32_t batch_lower_bound(const World* w, uint64_t id)
{
    uint32_t lo = 0, hi = w->batches.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (w->batches[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool same_cell(const ages_pcg_cell_key& a, const ages_pcg_cell_key& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.grid_m == b.grid_m;
}

struct NewBatch {
    uint64_t id;
    uint32_t node_index;
    SpawnBlock* block;
};

// One id per (generator, cell, spawner, entry); the ordinal separates repeats.
uint64_t batch_id(const World* w, const CellRun* run, uint64_t node_key, const SpawnBlock* b,
                  const ages::Array<NewBatch>& taken)
{
    const ages_pcg_cell_key& cell = run->info.key;
    for (uint32_t ordinal = 0;; ++ordinal) {
        Hasher h;
        h.u64(run->gen->handle);
        h.i32(cell.x);
        h.i32(cell.y);
        h.i32(cell.z);
        h.u32(cell.grid_m);
        h.u64(node_key);
        h.u32(b->entry_index);
        h.u32(b->sub_index);
        h.u32(b->flags);
        h.u32(ordinal);
        const uint64_t id = h.value() ? h.value() : 1;
        bool used = false;
        for (const NewBatch& n : taken) used = used || n.id == id;
        const uint32_t at = batch_lower_bound(w, id);
        if (at < w->batches.size() && w->batches[at]->id == id) {
            const BatchRec* old = w->batches[at];
            used = used || old->generator != run->gen->handle || !same_cell(old->cell, cell);
        }
        if (!used) return id;
    }
}

bool node_inspected(const Generator* g, const CNode& n)
{
    if (n.flags & AGES_PCG_NODEF_INSPECT) return true;
    for (uint32_t index : g->inspect_nodes)
        if (index == n.report_node) return true;
    return false;
}

// Keep the outputs of inspected nodes with the cell.
void capture_inspection(World* w, CellRun* run)
{
    Cell* c = run->cell;
    inspect_drop(w, c, AGES_PCG_NONE);
    if (!(w->desc.flags & AGES_PCG_WORLD_KEEP_INSPECTION)) return;
    for (uint32_t i = 0; i < run->task_count; ++i) {
        const Task& t = run->tasks[i];
        const CNode& n = run->graph->nodes[i];
        if (t.status != TaskStatus::Done || t.external || !n.kind || !node_inspected(run->gen, n)) continue;
        // Output pin labels come from the registered blob or the kind's table.
        for (const Published& p : t.outputs) {
            uint32_t label = 0, out_index = 0;
            for (uint32_t k = 0; k < n.kind->pin_count; ++k) {
                if (n.kind->pins[k].direction != AGES_PCG_PIN_OUT) continue;
                if (out_index++ == p.pin) label = n.kind->pins[k].label;
            }
            if (c->inspect.push(InspectItem{n.report_node, label, p.data})) data_retain(p.data);
        }
    }
}

// The batches of a run's tasks, and of the dynamic subgraphs they ran.
void collect_batches(const World* w, const CellRun* root, const CellRun* run, ages::Array<NewBatch>* fresh)
{
    for (uint32_t i = 0; i < run->task_count; ++i) {
        const Task& t = run->tasks[i];
        if (t.child) collect_batches(w, root, t.child, fresh);
        if (t.status != TaskStatus::Done) continue;
        const CNode& n = run->graph->nodes[i];
        uint64_t node_key = n.node_key;
        if (run->parent) {  // each instance of a subgraph has its own ids
            Hasher h;
            h.u64(run->key_seed);
            h.u64(n.node_key);
            node_key = h.value();
        }
        for (SpawnBlock* block : t.spawn.blocks) {
            if (!block->count()) continue;
            fresh->push(NewBatch{batch_id(w, root, node_key, block, *fresh),
                                 run->parent ? run->report_node : n.report_node, block});
        }
    }
}

}  // namespace

void push_event(World* w, const Generator* g, int32_t kind, const ages_pcg_cell_key& cell, uint64_t id,
                uint32_t node_index, int32_t code)
{
    ages_pcg_event e = {};
    e.kind = kind;
    e.code = code;
    e.generator.id = g->handle;
    e.cell = cell;
    e.batch_id = id;
    e.user = g->desc.user;
    e.node_index = node_index;
    w->events_sorted = 0;
    if (!w->events.push(e)) w->host.logf(AGES_LOG_ERROR, kSystem, "out of memory: an event was dropped");
}

BatchRec* find_batch(World* w, uint64_t id, uint32_t* at)
{
    const uint32_t i = batch_lower_bound(w, id);
    if (at) *at = i;
    return i < w->batches.size() && w->batches[i]->id == id ? w->batches[i] : nullptr;
}

void drop_batch(World* w, BatchRec* b)
{
    uint32_t at = 0;
    if (find_batch(w, b->id, &at) == b) w->batches.remove_at(at);
    spawn_release(b->block);
    w->host.destroy(b);
}

void commit_cell(World* w, CellRun* run)
{
    Cell* c = run->cell;
    Generator* g = run->gen;

    ages::Array<NewBatch> fresh(w->host);
    collect_batches(w, run, run, &fresh);

    ages::Array<BatchRec*> kept(w->host);
    ages::Array<BatchRec*> old(w->host);
    old.append(c->batches.data(), c->batches.size());
    // Removals first.
    for (BatchRec*& b : old) {
        bool still = false;
        for (const NewBatch& n : fresh) still = still || n.id == b->id;
        if (still) continue;
        push_event(w, g, AGES_PCG_EVENT_BATCH_REMOVED, c->key, b->id, b->node_index, 0);
        drop_batch(w, b);
        b = nullptr;
    }
    for (const NewBatch& n : fresh) {
        BatchRec* rec = nullptr;
        for (BatchRec* b : old)
            if (b && b->id == n.id) rec = b;
        const uint64_t hash = n.block->content_hash();
        if (rec) {
            rec->node_index = n.node_index;
            if (rec->content_hash != hash) {
                spawn_retain(n.block);
                spawn_release(rec->block);
                rec->block = n.block;
                rec->content_hash = hash;
                push_event(w, g, AGES_PCG_EVENT_BATCH_CHANGED, c->key, rec->id, rec->node_index, 0);
            }
        } else {
            rec = w->host.create<BatchRec>();
            uint32_t at = 0;
            find_batch(w, n.id, &at);
            if (!rec || !w->batches.insert(at, rec)) {
                w->host.destroy(rec);
                continue;
            }
            *rec = BatchRec{n.id, g->handle, c->key, n.node_index, 0, hash, n.block};
            spawn_retain(n.block);
            push_event(w, g, AGES_PCG_EVENT_BATCH_ADDED, c->key, rec->id, rec->node_index, 0);
        }
        kept.push(rec);
    }
    c->batches.clear();
    c->batches.append(kept.data(), kept.size());

    capture_inspection(w, run);
    push_event(w, g, AGES_PCG_EVENT_CELL_GENERATED, c->key, 0, 0, 0);
    c->state = CellState::Generated;
    c->dirty = 0;
    c->stale = 0;
    c->bypass_cache = 0;
    c->has_output = 1;
    g->error_count += run->errors;
    ++w->stats.cells_completed;
}

void update_idle(ages_plugin_ctx* ctx, World* w)
{
    (void)ctx;
    for (Generator* g : w->generators) {
        if (!g->had_work) continue;
        bool busy = false;
        for (const Cell* c : g->cells) busy = busy || c->state == CellState::Queued || c->state == CellState::Running;
        if (busy) continue;
        g->had_work = 0;
        const uint64_t now = w->host.api()->time_ns(w->host.api()->user);
        g->last_generation_ns = now > g->started_ns ? now - g->started_ns : 0;
        push_event(w, g, AGES_PCG_EVENT_GENERATOR_IDLE, ages_pcg_cell_key{0, 0, 0, 0}, 0, 0, 0);
    }
}

// Events are handed out grouped by generator and cell, in the order they
// happened within a cell, so the stream does not depend on how waves were cut.
namespace {

// Drain order: by generator, its idle event last, then by cell; otherwise as pushed.
bool sort_events(World* w)
{
    const uint32_t n = w->events.size();
    ages::Array<uint32_t> order(w->host);
    ages::Array<ages_pcg_event> sorted(w->host);
    if (!order.resize(n) || !sorted.resize(n)) return false;
    for (uint32_t i = 0; i < n; ++i) order[i] = i;
    const ages_pcg_event* events = w->events.data();
    sort_items(order.data(), n, [events](uint32_t a, uint32_t b) {
        const ages_pcg_event& x = events[a];
        const ages_pcg_event& y = events[b];
        if (x.generator.id != y.generator.id) return x.generator.id < y.generator.id;
        const bool xi = x.kind == AGES_PCG_EVENT_GENERATOR_IDLE, yi = y.kind == AGES_PCG_EVENT_GENERATOR_IDLE;
        if (xi != yi) return yi;
        if (!same_cell(x.cell, y.cell)) return key_less(x.cell, y.cell);
        return a < b;
    });
    for (uint32_t i = 0; i < n; ++i) sorted[i] = events[order[i]];
    w->events.swap(sorted);
    w->events_sorted = 1;
    return true;
}

}  // namespace

ages_result events_drain(ages_plugin_ctx* ctx, ages_pcg_world h, ages_pcg_event* out, uint32_t capacity, uint32_t* count)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *count = 0;
    const uint32_t n = w->events.size();
    if (!n) return AGES_OK;
    if (!w->events_sorted && !sort_events(w)) return AGES_ERR_OUT_OF_MEMORY;

    const uint32_t take = n < capacity ? n : capacity;
    if (take) {
        memcpy(out, w->events.data(), take * sizeof(ages_pcg_event));
        memmove(w->events.data(), w->events.data() + take, (n - take) * sizeof(ages_pcg_event));
        w->events.resize(n - take);
    }
    *count = take;
    return AGES_OK;
}

ages_result batch_info(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t id, ages_pcg_batch_info* out)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    const BatchRec* b = find_batch(w, id, nullptr);
    if (!b) return AGES_ERR_NOT_FOUND;
    ages_pcg_batch_info info = {};
    info.size = sizeof info;
    info.version = AGES_PCG_BATCH_INFO_VERSION;
    info.batch_id = b->id;
    info.generator.id = b->generator;
    info.cell = b->cell;
    info.asset_id = b->block->asset_id;
    info.content_hash = b->content_hash;
    info.kind = b->block->kind;
    info.instance_count = b->block->count();
    info.custom_float_count = b->block->custom_float_count;
    info.flags = b->block->flags;
    info.node_index = b->node_index;
    info.entry_index = b->block->entry_index;
    info.bounds = b->block->bounds;
    *out = info;
    return AGES_OK;
}

ages_result batch_read(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t id, uint32_t first, const ages_pcg_dvec3* origin,
                       ages_view transforms, ages_view custom, ages_view seeds, uint32_t* count)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!count) return AGES_ERR_INVALID_ARG;
    *count = 0;
    const BatchRec* b = find_batch(w, id, nullptr);
    if (!b) return AGES_ERR_NOT_FOUND;
    const SpawnBlock* s = b->block;
    const uint32_t total = s->count(), floats = s->custom_float_count;
    if (first > total || (origin && !finite3(*origin))) return AGES_ERR_INVALID_ARG;
    if ((transforms.data && transforms.stride < sizeof(ages_transform)) || (seeds.data && seeds.stride < 4) ||
        (custom.data && floats && custom.stride < floats * 4u))
        return AGES_ERR_INVALID_ARG;

    uint64_t n = total - first;
    if (!transforms.data && !custom.data && !seeds.data) n = 0;
    if (transforms.data && transforms.count < n) n = transforms.count;
    if (custom.data && floats && custom.count < n) n = custom.count;
    if (seeds.data && seeds.count < n) n = seeds.count;

    const dvec3 at = origin ? *origin : v3(0, 0, 0);
    for (uint64_t i = 0; i < n; ++i) {
        if (transforms.data) {
            const ages_pcg_dtransform& t = s->transforms[uint32_t(first + i)];
            const dvec3 pos = sub(t.pos, at);
            ages_transform f = {};
            f.rot = ages_quat{float(t.rot.x), float(t.rot.y), float(t.rot.z), float(t.rot.w)};
            f.pos = ages_vec3{float(pos.x), float(pos.y), float(pos.z)};
            f.scale = ages_vec3{float(t.scale.x), float(t.scale.y), float(t.scale.z)};
            memcpy(static_cast<uint8_t*>(transforms.data) + i * transforms.stride, &f, sizeof f);
        }
        if (custom.data && floats)
            memcpy(static_cast<uint8_t*>(custom.data) + i * custom.stride, s->custom.data() + (first + i) * floats,
                   floats * 4u);
        if (seeds.data) {
            const int32_t seed = uint32_t(first + i) < s->seeds.size() ? s->seeds[uint32_t(first + i)] : 0;
            memcpy(static_cast<uint8_t*>(seeds.data) + i * seeds.stride, &seed, 4);
        }
    }
    *count = uint32_t(n);
    return AGES_OK;
}

}  // namespace pcg
}  // namespace ages
