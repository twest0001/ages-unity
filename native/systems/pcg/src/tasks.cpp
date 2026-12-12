// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One task = one node in one cell: its inputs, overrides, cache key, phases and
// commit. MAIN only.
#include "ages/ages_pcg_nodes.h"
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

constexpr int32_t kDefaultSeed = 42;
constexpr uint32_t kMaxRecursion = 32;      // nested dynamic subgraphs
constexpr uint32_t kMaxCellTasks = 1u << 16;  // all runs of one cell

const CNode& node_of(const Task* t) { return t->run->graph->nodes[t->node]; }
// The node of the registered graph that events, diagnostics and stats name.
uint32_t report_of(const Task* t) { return t->run->parent ? t->run->report_node : node_of(t).report_node; }
// A dynamic subgraph's INPUT also carries the parent's data.
bool takes_parent_data(const Task* t) { return t->run->parent && t->node == t->run->graph->input_node; }

bool cacheable(const Task* t)
{
    const CNode& n = node_of(t);
    return !(n.kind->flags & (NODE_NO_CACHE | NODE_HOST_QUERIES)) && !(n.flags & AGES_PCG_NODEF_NO_CACHE) &&
           !takes_parent_data(t);
}

int32_t effective_seed(const ages_plugin_ctx* ctx, const CNode& n, int32_t generator_seed)
{
    if (!(n.kind->flags & NODE_USES_SEED)) return kDefaultSeed;
    if (ctx->nodes.node_seed) return ctx->nodes.node_seed(n.seed, generator_seed);
    Hasher h;
    h.i32(n.seed);
    h.i32(generator_seed);
    return int32_t(uint32_t(h.value()));
}

// Whether data can arrive over an edge.
bool edge_live(const CellRun* run, const CInput& e)
{
    const Task& src = run->tasks[e.node];
    return src.status == TaskStatus::Done && !(e.pin < 64 && (src.inactive_mask >> e.pin & 1));
}
void gather(const CellRun* run, uint32_t first, uint32_t count, ages::Array<Data*>* out)
{
    for (uint32_t k = first; k < first + count; ++k) {
        const CInput& e = run->graph->edges[k];
        for (const Published& p : run->tasks[e.node].outputs)
            if (p.pin == e.pin) out->push(p.data);
    }
}

uint64_t cache_key(const Task* t)
{
    const CellRun* run = t->run;
    const CompiledGraph* graph = run->graph;
    const CNode& n = node_of(t);
    const CellInfo& cell = run->info;
    Hasher h;
    h.u64(graph->content_crc);
    h.u32(n.kind_id);
    h.u32(n.kind->version);
    h.u32(n.flags);
    h.bytes(t->settings.data(), t->settings.size());
    for (uint32_t i = 0; i < t->strings.local_count; ++i) h.bytes(t->strings.local[i], strlen(t->strings.local[i]));
    h.i32(t->ctx.seed);
    // The cell: nodes may read it directly (generator space, culling to the box).
    h.i32(cell.key.x);
    h.i32(cell.key.y);
    h.i32(cell.key.z);
    h.u32(cell.key.grid_m);
    h.bytes(&cell.generator_transform, sizeof cell.generator_transform);
    h.bytes(&cell.generator_half_extents, sizeof cell.generator_half_extents);
    h.i32(cell.generator_seed);
    h.f64(cell.seed_quantum);
    for (const InputPin& pin : t->inputs) {
        h.u32(pin.label);
        h.u32(pin.count);
        for (uint32_t i = 0; i < pin.count; ++i) {
            const Data* d = pin.items[i];
            h.u32(d->crc);
            h.bytes(d->tags.ids, d->tags.count * sizeof(uint32_t));
        }
    }
    // The two kinds that read the world rather than their inputs.
    if (n.kind_id == AGES_PCG_NODE_GET_SOURCES) {
        for (const SourceRef& s : run->sources) {
            h.u64(s.source_id);
            h.i32(s.kind);
            h.u32(s.data->crc);
        }
    }
    if (n.kind_id == AGES_PCG_NODE_GET_PARAM) {
        for (const ParamValue& p : run->params) {
            h.u32(p.name_id);
            h.i32(p.type);
            h.bytes(p.value, attr_size(p.type));
        }
    }
    return h.value();
}

// The data on each IN pin. False on out of memory.
bool gather_inputs(Task* t)
{
    const CellRun* run = t->run;
    const CompiledGraph* graph = run->graph;
    const CNode& n = node_of(t);
    t->input_items.init(run->host);
    t->inputs.init(run->host);
    for (uint32_t j = 0; j < n.in_count; ++j) {
        const CPin& pin = graph->pins[n.in_first + j];
        const uint32_t before = t->input_items.size();
        gather(run, pin.first_edge, pin.edge_count, &t->input_items);
        if (!t->inputs.push(InputPin{pin.label, t->input_items.size() - before, nullptr})) return false;
    }
    uint32_t at = 0;
    for (InputPin& pin : t->inputs) {
        pin.items = t->input_items.data() + at;
        at += pin.count;
    }
    return true;
}

// Settings, inputs, overrides, seed and context. False on out of memory.
bool task_setup(ages_plugin_ctx* ctx, World* w, Task* t)
{
    CellRun* run = t->run;
    const CompiledGraph* graph = run->graph;
    const CNode& n = node_of(t);
    const ages::Host host = run->host;

    t->settings.init(host);
    if (!t->settings.append(graph->settings.data() + n.settings_at, n.settings_size)) return false;

    const BlobView blob = blob_view(graph->blobs[n.blob].data);
    t->strings = Strings();
    t->strings.section = blob.strings;
    t->strings.section_size = blob.h->strings_size;
    t->strings.settings = blob.settings;
    t->strings.settings_size = blob.h->settings_size;
    t->strings.table = &w->strings;

    if (!gather_inputs(t)) return false;

    t->diag.list.init(host);
    t->diag.node_index = report_of(t);
    for (uint32_t j = 0; j < n.override_count; ++j) {
        const COverride& o = graph->overrides[n.override_first + j];
        ages::Array<Data*> values(host);
        gather(run, o.first_edge, o.edge_count, &values);
        if (values.empty()) continue;
        if (!ctx->nodes.apply_override ||
            !ctx->nodes.apply_override(int32_t(n.kind_id), t->settings.data(), o.field, values[0], t->strings, t->diag))
            t->diag.report(AGES_LOG_WARN, AGES_PCG_DIAG_RUNTIME, AGES_PCG_NONE, "%s: override value cannot be used",
                           n.kind->name);
    }

    t->out.init(host, n.out_count);
    t->queries.init(host);
    t->spawn.host = host;

    TaskCtx& c = t->ctx;
    c.host = &run->host;
    c.space = &w->space;
    c.strings = &t->strings;
    c.settings = t->settings.data();
    c.seed = effective_seed(ctx, n, run->info.generator_seed);
    c.inputs = t->inputs.data();
    c.input_count = t->inputs.size();
    c.out = &t->out;
    c.slice_count = 1;
    c.task_state = nullptr;
    c.scratch = nullptr;
    c.queries = &t->queries;
    c.spawn = &t->spawn;
    c.diag = &t->diag;
    c.cell = &run->info;
    return true;
}

void free_task_state(Task* t)
{
    if (!t->ctx.task_state) return;
    TaskState* s = static_cast<TaskState*>(t->ctx.task_state);
    t->ctx.task_state = nullptr;
    if (s->destroy) s->destroy(s, t->run->host);
}

// Throw away what a task published but never committed.
void drop_published(Task* t)
{
    // Retains first, so releasing a composite releases its children exactly once.
    for (Data* d : t->out.retained) data_retain(d);
    for (const Published& p : t->out.items) data_retain(p.data);
    for (const Published& p : t->out.items) data_release(p.data, t->run->host);
    t->out.retained.clear();
    t->out.items.clear();
}

ages_pcg_node_stat* stat_for(Generator* g, uint32_t node_index)
{
    uint32_t at = 0;
    while (at < g->stats.size() && g->stats[at].node_index < node_index) ++at;
    if (at == g->stats.size() || g->stats[at].node_index != node_index) {
        ages_pcg_node_stat s = {};
        s.node_index = node_index;
        if (!g->stats.insert(at, s)) return nullptr;
    }
    return &g->stats[at];
}

// The AGES_PCG_NODEF_DEBUG batch: one box per point of the first output pin.
void debug_batch(Task* t)
{
    constexpr uint32_t kChunk = 256;
    const ages::Host host = t->run->host;
    ages_pcg_point* points = host.alloc<ages_pcg_point>(kChunk);
    ages_pcg_dtransform* transforms = host.alloc<ages_pcg_dtransform>(kChunk);
    float density[kChunk];
    int32_t seeds[kChunk];
    uint32_t sub_index = 0;
    for (const Published& p : t->outputs) {
        if (!points || !transforms) break;
        const Data* d = p.data;
        if (p.pin != 0 || !d->vt->read_points) continue;
        for (uint64_t first = 0;; first += kChunk) {
            uint32_t n = 0;
            if (d->vt->read_points(d, first, points, kChunk, &n) < 0 || !n) break;
            for (uint32_t i = 0; i < n; ++i) {
                const ages_pcg_point& point = points[i];
                const dvec3 center = scale(add(point.bounds_min, point.bounds_max), 0.5);
                const dvec3 half = scale(sub(point.bounds_max, point.bounds_min), 0.5);
                transforms[i] = point.transform;
                transforms[i].pos = transform_point(point.transform, center);
                transforms[i].scale = mul(point.transform.scale, half);
                density[i] = point.density;
                seeds[i] = point.seed;
            }
            SpawnInstances in = {};
            in.entry_index = 0xFFFFFFFFu;  // never a spawner entry
            in.sub_index = sub_index;
            in.kind = AGES_PCG_BATCH_DEBUG;
            in.count = n;
            in.custom_float_count = 1;
            in.transforms = transforms;
            in.custom = density;
            in.seeds = seeds;
            in.local_bounds = dbox{{-1, -1, -1}, {1, 1, 1}};
            t->spawn.add_batch(in);
            if (n < kChunk) break;
        }
        ++sub_index;  // one debug batch per data item
    }
    host.free(points);
    host.free(transforms);
}

void log_diags(World* w, Task* t)
{
    for (const ages_pcg_diag& d : t->diag.list)
        w->host.logf(d.severity, kSystem, "node %u: %s", d.node_index, d.message);
}

// The child INPUT's pins that the subgraph node has connected carry that data
// instead (matched by label, else by position), as when a subgraph is inlined.
void add_parent_data(Task* t)
{
    CellRun* run = t->run;
    const Task* parent = run->parent;
    const CNode& p = parent->run->graph->nodes[parent->node];
    const CompiledGraph* graph = run->graph;
    for (uint32_t j = 0; j < p.in_count; ++j) {
        const CPin& pin = parent->run->graph->pins[p.in_first + j];
        if (!pin.edge_count) continue;
        uint32_t k = 0;
        while (k < graph->input_label_count && graph->labels[graph->input_label_first + k] != pin.label) ++k;
        if (k == graph->input_label_count) k = j;
        if (k >= graph->input_label_count) continue;
        uint32_t keep = 0;
        for (uint32_t i = 0; i < t->outputs.size(); ++i) {
            if (t->outputs[i].pin == k) data_release(t->outputs[i].data, run->host);
            else t->outputs[keep++] = t->outputs[i];
        }
        t->outputs.resize(keep);
        bool live = false;
        for (uint32_t e = pin.first_edge; e < pin.first_edge + pin.edge_count; ++e)
            live = live || edge_live(parent->run, parent->run->graph->edges[e]);
        for (uint32_t i = 0; i < parent->inputs[j].count; ++i) {
            Data* d = parent->inputs[j].items[i];
            if (t->outputs.push(Published{k, 0, d})) data_retain(d);
        }
        if (k < 64) t->inactive_mask = live ? t->inactive_mask & ~(1ull << k) : t->inactive_mask | 1ull << k;
    }
}

void count_elements(const Task* t, uint64_t* elements, uint64_t* points)
{
    for (const Published& p : t->outputs) {
        const uint64_t n = p.data->vt->element_count ? p.data->vt->element_count(p.data) : 0;
        *elements += n;
        if (p.data->vt->kind == AGES_PCG_DATA_POINT) *points += n;
    }
}

void apply_cached(World* w, Task* t, CacheEntry* e)
{
    for (const Published& p : e->outputs) {
        if (!t->outputs.push(p)) break;
        data_retain(p.data);
    }
    for (SpawnBlock* b : e->spawns) {
        if (!t->spawn.blocks.push(b)) break;
        spawn_retain(b);
    }
    t->inactive_mask = e->inactive_mask;
    t->status = TaskStatus::Done;
    --t->run->remaining;
    ++w->stats.tasks_cached;
    if (ages_pcg_node_stat* s = stat_for(t->run->gen, report_of(t))) ++s->cache_hits;
}

void fail_task(World* w, Task* t, int32_t code)
{
    CellRun* run = t->run;
    drop_published(t);
    free_task_state(t);
    t->status = TaskStatus::Failed;
    t->inactive_mask = ~0ull;
    --run->remaining;
    ++run->errors;
    push_event(w, run->gen, AGES_PCG_EVENT_NODE_ERROR, run->info.key, 0, report_of(t), code);
}

}  // namespace

void task_start_phase(Task* t)
{
    const NodeKind* k = node_of(t).kind;
    t->slice_next = 0;
    t->slices_done = 0;
    t->want_queries = 0;
    switch (t->phase) {
    case Phase::Prepare:
        if (k->run_slice && t->ctx.slice_count) t->phase = Phase::Slices;
        else t->phase = k->finish ? Phase::Finish : Phase::Complete;
        break;
    case Phase::Slices: t->phase = k->finish ? Phase::Finish : Phase::Complete; break;
    default: t->phase = Phase::Complete; break;
    }
}

void register_task_queries(World* w, Task* t)
{
    for (uint32_t i = t->queries_sent; i < t->queries.count(); ++i) {
        if (t->queries.answered[i]) continue;
        const uint64_t id = ++w->next_query;
        t->queries.queries[i].query_id = id;
        // Ids only grow, so appending keeps the list sorted.
        if (!w->queries.push(PendingQuery{id, t, i, 0})) break;
        ++t->unanswered;
    }
    t->queries_sent = t->queries.count();
}

void task_commit(ages_plugin_ctx* ctx, World* w, Task* t)
{
    CellRun* run = t->run;
    const CNode& n = node_of(t);
    log_diags(w, t);
    if (t->failed) {
        const int32_t code = t->diag.list.size() ? t->diag.list[0].code : AGES_PCG_DIAG_RUNTIME;
        w->host.logf(AGES_LOG_ERROR, kSystem, "node %u (%s) failed", report_of(t), n.kind->name);
        fail_task(w, t, code);
        return;
    }
    const bool content = (n.kind->flags & (NODE_CONTENT_CRC | NODE_NO_CACHE | NODE_HOST_QUERIES)) != 0;
    for (Data* d : t->out.retained) data_retain(d);
    t->out.retained.clear();
    uint32_t ordinal = 0;
    for (const Published& p : t->out.items) {
        Data* d = p.data;
        if (!d->crc) {
            if (content && d->vt->content_crc) {
                d->crc = d->vt->content_crc(d);
                if (!d->crc) d->crc = 1;
            } else {
                Hasher h;
                h.u64(t->key);
                h.u32(p.pin);
                h.u32(ordinal);
                d->crc = crc_from(h.value());
            }
        }
        ++ordinal;
        data_retain(d);
        if (!t->outputs.push(p)) data_release(d, run->host);
    }
    t->out.items.clear();
    t->inactive_mask = t->out.inactive_mask | n.static_inactive;
    if (takes_parent_data(t)) add_parent_data(t);
    if (n.flags & AGES_PCG_NODEF_DEBUG) debug_batch(t);
    free_task_state(t);
    t->status = TaskStatus::Done;
    --run->remaining;

    ++w->stats.tasks_run;
    uint64_t elements = 0, points = 0;
    count_elements(t, &elements, &points);
    w->stats.points_produced += points;
    if (ages_pcg_node_stat* s = stat_for(run->gen, report_of(t))) {
        ++s->executions;
        s->total_ns += __atomic_load_n(&t->ns, __ATOMIC_RELAXED);
        s->elements_out += elements;
    }
    if (cacheable(t)) w->cache.store(t->key, t->outputs, t->inactive_mask, t->spawn.blocks);
    (void)ctx;
}

void task_discard(World* w, Task* t)
{
    drop_published(t);
    free_task_state(t);
    for (const Published& p : t->outputs) data_release(p.data, t->run->host);
    t->outputs.clear();
    for (SpawnBlock* b : t->spawn.blocks) spawn_release(b);
    t->spawn.blocks.clear();
    // Forget its queries: late answers are ignored.
    uint32_t keep = 0;
    for (uint32_t i = 0; i < w->queries.size(); ++i)
        if (w->queries[i].task != t) w->queries[keep++] = w->queries[i];
    w->queries.resize(keep);
}

namespace {

// Tasks of other grid levels do not run in this cell: those a task here reads
// are filled from the coarser cell that ran them, the rest are unused.
bool fill_other_levels(ages_plugin_ctx* ctx, CellRun* run)
{
    const CompiledGraph* graph = run->graph;
    Generator* g = run->gen;
    const ages_pcg_cell_key& key = run->info.key;
    const uint32_t level = grid_rank(key.grid_m);
    if (!graph->multi_grid || !(g->desc.flags & AGES_PCG_GEN_PARTITIONED)) {
        if (!run->ranks.resize(graph->nodes.size())) return false;
        for (uint32_t& r : run->ranks) r = level;
        return true;
    }
    if (!node_ranks(graph, grid_rank(generator_grid(ctx, g)), &run->ranks)) return false;

    ages::Array<uint8_t> need(run->host);
    if (!need.resize(run->task_count)) return false;
    for (uint32_t i = 0; i < run->task_count; ++i) {
        if (run->ranks[i] != level) continue;
        const CNode& n = graph->nodes[i];
        for (uint32_t j = 0; j < n.in_count; ++j) {
            const CPin& pin = graph->pins[n.in_first + j];
            for (uint32_t k = pin.first_edge; k < pin.first_edge + pin.edge_count; ++k) need[graph->edges[k].node] = 1;
        }
        for (uint32_t j = 0; j < n.override_count; ++j) {
            const COverride& o = graph->overrides[n.override_first + j];
            for (uint32_t k = o.first_edge; k < o.first_edge + o.edge_count; ++k) need[graph->edges[k].node] = 1;
        }
    }

    for (uint32_t i = 0; i < run->task_count; ++i) {
        if (run->ranks[i] == level) continue;
        Task& t = run->tasks[i];
        t.external = 1;
        t.status = TaskStatus::Culled;
        t.inactive_mask = ~0ull;
        --run->remaining;
        if (!need[i] || run->ranks[i] < level) continue;
        const Cell* from = find_cell(g, ancestor_key(key, rank_grid(run->ranks[i])), nullptr);
        if (!from || !from->exports_ready) continue;
        for (const ExportNode& e : from->export_nodes) {
            if (e.node != i) continue;
            t.status = TaskStatus::Done;
            t.inactive_mask = e.inactive_mask;
        }
        for (const ExportData& e : from->exports) {
            if (e.node != i || !t.outputs.push(Published{e.pin, 0, e.data})) continue;
            data_retain(e.data);
        }
    }
    return true;
}

// The sources and parameters a run sees, and its tasks. info's cell fields are
// already set. False on out of memory.
bool run_init(World* w, CellRun* run)
{
    const ages::Host host = w->host;
    Generator* g = run->gen;
    CompiledGraph* graph = run->graph;
    CellInfo& info = run->info;
    const double margin = double(graph->margin);
    for (Source* s : w->sources) {
        if (!s->data) continue;
        if (s->kind != AGES_PCG_SOURCE_PARAMS && !box_overlaps(box_grow(s->bounds, margin), info.bounds)) continue;
        if (!run->sources.push(SourceRef{s->id, s->kind, 0, s->data})) break;
        data_retain(s->data);
    }

    // Graph parameters: the generator's value when it matches, else the default.
    const BlobView blob = blob_view(graph->blobs[0].data);
    ages::Array<uint32_t> offsets(host);
    for (uint32_t i = 0; i < blob.h->param_count; ++i) {
        const ages_pcg_param_def& def = blob.params[i];
        const uint32_t size = attr_size(def.type);
        const uint32_t at = (run->param_bytes.size() + 7u) & ~7u;
        if (!run->param_bytes.resize(at + size) || !offsets.push(at) ||
            !run->params.push(ParamValue{def.name_id, def.type, nullptr}))
            break;
        const uint8_t* value = blob.settings + def.default_offset;
        const ParamStore* chosen = nullptr;
        for (const ParamStore& p : g->params)
            if (p.name_id == def.name_id && p.type == def.type) chosen = &p;
        if (chosen) {
            memcpy(run->param_bytes.data() + at, g->param_bytes.data() + chosen->at, size);
        } else if (def.type == AGES_PCG_ATTR_STRING) {
            uint32_t offset;
            memcpy(&offset, value, 4);
            const char* text = offset == AGES_PCG_NONE ? "" : blob.strings + offset;
            const uint32_t id = w->strings.intern(text, uint32_t(strlen(text)));
            memcpy(run->param_bytes.data() + at, &id, 4);
        } else {
            memcpy(run->param_bytes.data() + at, value, size);
        }
    }
    for (uint32_t i = 0; i < run->params.size() && i < offsets.size(); ++i)
        run->params[i].value = run->param_bytes.data() + offsets[i];

    info.sources = run->sources.data();
    info.source_count = run->sources.size();
    info.params = run->params.data();
    info.param_count = run->params.size();

    const uint32_t count = graph->nodes.size();
    if (count) {
        run->tasks = static_cast<Task*>(host.alloc_bytes(uint64_t(count) * sizeof(Task), alignof(Task), AGES_MEM_STATE));
        if (!run->tasks) return false;
        for (uint32_t i = 0; i < count; ++i) ::new (run->tasks + i) Task(host, run, i);
    }
    run->task_count = count;
    run->remaining = count;
    run->root->total_tasks += count;
    return true;
}

// The subgraph node's outputs are what the child graph's OUTPUT reads, matched
// by label, else by position. Spawn batches stay with the child's tasks.
void finish_subgraph(World* w, Task* t)
{
    CellRun* sub = t->child;
    const CompiledGraph* graph = sub->graph;
    const CNode& n = node_of(t);
    t->inactive_mask = n.static_inactive;
    for (uint32_t j = 0; j < n.out_count; ++j) {
        const uint32_t label = t->run->graph->labels[n.out_label_first + j];
        uint32_t k = 0;
        while (k < graph->results.size() && graph->results[k].label != label) ++k;
        if (k == graph->results.size()) k = j;
        bool live = false;
        if (k < graph->results.size()) {
            const CPin& pin = graph->results[k];
            for (uint32_t e = pin.first_edge; e < pin.first_edge + pin.edge_count; ++e) {
                const CInput& from = graph->edges[e];
                if (!edge_live(sub, from)) continue;
                live = true;
                for (const Published& p : sub->tasks[from.node].outputs)
                    if (p.pin == from.pin && t->outputs.push(Published{j, 0, p.data})) data_retain(p.data);
            }
        }
        if (!live && j < 64) t->inactive_mask |= 1ull << j;
    }
    if (n.flags & AGES_PCG_NODEF_DEBUG) debug_batch(t);
    t->status = TaskStatus::Done;
    --t->run->remaining;
    t->run->errors += sub->errors;
    ++w->stats.tasks_run;
}

// A ready SUBGRAPH node: start the child graph as a run inside this task.
void start_subgraph(ages_plugin_ctx* ctx, World* w, Task* t)
{
    CellRun* run = t->run;
    const CNode& n = node_of(t);
    const ages::Host host = run->host;
    t->diag.list.init(host);
    t->diag.node_index = report_of(t);

    ages_pcg_subgraph_settings settings = {};
    if (n.settings_size >= sizeof settings)
        memcpy(&settings, run->graph->settings.data() + n.settings_at, sizeof settings);
    const Asset* asset = find_asset(ctx, settings.graph_asset_id);
    int32_t code = 0;
    if (!asset) {
        code = AGES_PCG_DIAG_MISSING_SUBGRAPH;
        w->host.logf(AGES_LOG_ERROR, kSystem, "node %u: subgraph asset %llu is not registered", report_of(t),
                     static_cast<unsigned long long>(settings.graph_asset_id));
    } else if (run->depth >= kMaxRecursion ||
               run->root->total_tasks + asset->graph->nodes.size() > kMaxCellTasks) {
        code = AGES_PCG_DIAG_RUNTIME;
        w->host.logf(AGES_LOG_ERROR, kSystem, "node %u: dynamic subgraph recursion does not end", report_of(t));
    }
    if (code) {
        fail_task(w, t, code);
        return;
    }

    CellRun* sub = nullptr;
    if (gather_inputs(t)) sub = w->host.create<CellRun>(w->host, run->gen, run->cell, asset->graph);
    if (sub) {
        sub->root = run->root;
        sub->parent = t;
        sub->depth = run->depth + 1;
        sub->report_node = report_of(t);
        Hasher h;
        h.u64(run->key_seed);
        h.u64(n.node_key);
        sub->key_seed = h.value();
        sub->info = run->info;
        if (!run_init(w, sub)) {
            run_free(w, sub);
            sub = nullptr;
        }
    }
    if (!sub) {
        fail_task(w, t, AGES_PCG_DIAG_RUNTIME);
        return;
    }
    t->child = sub;
    t->status = TaskStatus::Child;
    if (run_progress(ctx, w, sub)) finish_subgraph(w, t);
}

}  // namespace

CellRun* run_start(ages_plugin_ctx* ctx, World* w, Generator* g, Cell* c, CompiledGraph* graph)
{
    CellRun* run = w->host.create<CellRun>(w->host, g, c, graph);
    if (!run) return nullptr;

    CellInfo& info = run->info;
    info.key = c->key;
    info.cell_size = c->key.grid_m ? grid_units(w, c->key.grid_m) : 0.0;
    cell_geometry(w, g, c->key, &info.cell_box, &info.bounds);
    info.generator_transform = g->desc.transform;
    info.generator_half_extents = g->desc.half_extents;
    info.generator_seed = g->desc.seed;
    info.seed_quantum = w->seed_quantum;

    if (!run_init(w, run) || !fill_other_levels(ctx, run)) {
        run_free(w, run);
        return nullptr;
    }
    c->run = run;
    c->state = CellState::Running;
    return run;
}

bool run_progress(ages_plugin_ctx* ctx, World* w, CellRun* run)
{
    const CompiledGraph* graph = run->graph;
    for (uint32_t i = 0; i < run->task_count; ++i) {
        Task& t = run->tasks[i];
        // Woken by queries_submit with nothing left to run.
        if (t.status == TaskStatus::Ready && t.phase == Phase::Complete) task_commit(ctx, w, &t);
        if (t.status == TaskStatus::Child && run_progress(ctx, w, t.child)) finish_subgraph(w, &t);
        if (t.status != TaskStatus::Waiting) continue;
        const CNode& n = graph->nodes[i];
        if (!node_runs(n)) {
            t.status = TaskStatus::Culled;
            t.inactive_mask = ~0ull;
            --run->remaining;
            continue;
        }
        // Ready when every source task has settled; culled when nothing it needs
        // can arrive.
        bool settled = true;
        uint32_t connected = 0, live = 0;
        bool starved = false;
        for (uint32_t pass = 0; pass < 2; ++pass) {
            const uint32_t count = pass ? n.override_count : n.in_count;
            for (uint32_t j = 0; j < count; ++j) {
                const uint32_t first = pass ? graph->overrides[n.override_first + j].first_edge
                                            : graph->pins[n.in_first + j].first_edge;
                const uint32_t edges = pass ? graph->overrides[n.override_first + j].edge_count
                                            : graph->pins[n.in_first + j].edge_count;
                uint32_t pin_live = 0;
                for (uint32_t k = first; k < first + edges; ++k) {
                    const CInput& e = graph->edges[k];
                    const TaskStatus s = run->tasks[e.node].status;
                    settled = settled &&
                              (s == TaskStatus::Done || s == TaskStatus::Culled || s == TaskStatus::Failed);
                    ++connected;
                    if (edge_live(run, e)) ++pin_live;
                }
                live += pin_live;
                if (!pass && (graph->pins[n.in_first + j].flags & AGES_PCG_PINF_REQUIRED) && edges && !pin_live)
                    starved = true;
            }
        }
        if (!settled) continue;
        if (starved || (connected && !live)) {
            t.status = TaskStatus::Culled;
            t.inactive_mask = ~0ull;
            --run->remaining;
            ++w->stats.tasks_culled;
            if (ages_pcg_node_stat* s = stat_for(run->gen, report_of(&t))) ++s->culled;
            continue;
        }
        if (!n.kind) {
            start_subgraph(ctx, w, &t);
            continue;
        }
        if (!task_setup(ctx, w, &t)) {
            t.failed = 1;
            fail_task(w, &t, AGES_PCG_DIAG_RUNTIME);
            continue;
        }
        t.key = cache_key(&t);
        const bool bypass = run->cell && run->cell->bypass_cache;
        if (cacheable(&t) && !bypass) {
            if (CacheEntry* e = w->cache.find(t.key)) {
                apply_cached(w, &t, e);
                continue;
            }
        }
        const NodeKind* k = n.kind;
        t.phase = k->prepare ? Phase::Prepare : k->run_slice ? Phase::Slices : k->finish ? Phase::Finish : Phase::Complete;
        t.status = TaskStatus::Ready;
        if (t.phase == Phase::Complete) task_commit(ctx, w, &t);
    }
    return run->remaining == 0;
}

void run_free(World* w, CellRun* run)
{
    for (uint32_t i = 0; i < run->task_count; ++i) {
        Task& t = run->tasks[i];
        if (t.child) run_free(w, t.child);
        task_discard(w, &t);
        t.~Task();
    }
    run->host.free(run->tasks);
    for (const SourceRef& s : run->sources) data_release(s.data, run->host);
    graph_release(run->graph);
    const ages::Host host = w->host;
    host.destroy(run);
}

void cancel_run(World* w, Cell* c)
{
    CellRun* run = c->run;
    if (!run) return;
    c->run = nullptr;
    if (c->state == CellState::Running) c->state = CellState::Queued;
    run->cell = nullptr;
    run->cancelled = 1;
    if (w->wave_open && w->graveyard.push(run)) {
        // Its queries must not be answered into a dead run.
        uint32_t keep = 0;
        for (uint32_t i = 0; i < w->queries.size(); ++i)
            if (w->queries[i].task->run->root != run) w->queries[keep++] = w->queries[i];
        w->queries.resize(keep);
        return;
    }
    run_free(w, run);
}

}  // namespace pcg
}  // namespace ages
