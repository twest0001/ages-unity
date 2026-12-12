// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Generators and their world-anchored cells: requests, updates, dirty marking.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

constexpr uint32_t kMaxCellsPerBox = 1u << 18;

bool grid_ok(uint32_t grid_m)
{
    return grid_m == 0 || (grid_m >= 4 && grid_m <= 4194304 && !(grid_m & (grid_m - 1)));
}

ages_result check_desc(const ages_pcg_generator_desc* d)
{
    if (!d || d->size < sizeof *d) return AGES_ERR_INVALID_ARG;
    if (d->version != AGES_PCG_GENERATOR_DESC_VERSION) return AGES_ERR_VERSION;
    if (!finite_transform(d->transform) || !finite3(d->half_extents) || d->half_extents.x < 0 || d->half_extents.y < 0 ||
        d->half_extents.z < 0 || !grid_ok(d->default_grid_m))
        return AGES_ERR_INVALID_ARG;
    if (!(d->generation_radius_scale >= 0) || !(d->cleanup_radius_scale >= 0) ||
        !__builtin_isfinite(d->generation_radius_scale) || !__builtin_isfinite(d->cleanup_radius_scale))
        return AGES_ERR_INVALID_ARG;
    if (d->param_count > 4096 || (d->param_count && !d->params)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < d->param_count; ++i) {
        const ages_pcg_attr_column& c = d->params[i];
        if (!attr_size(c.type) || c.data.count != 1 || !c.data.data) return AGES_ERR_INVALID_ARG;
        if (c.type == AGES_PCG_ATTR_STRING && !*static_cast<const char* const*>(c.data.data)) return AGES_ERR_INVALID_ARG;
    }
    return AGES_OK;
}

bool copy_params(const ages_pcg_generator_desc& d, World* w, ages::Array<ParamStore>* params, ages::Array<uint8_t>* bytes)
{
    for (uint32_t i = 0; i < d.param_count; ++i) {
        const ages_pcg_attr_column& c = d.params[i];
        const uint32_t size = attr_size(c.type);
        const uint32_t at = (bytes->size() + 7u) & ~7u;
        if (!bytes->resize(at + size) || !params->push(ParamStore{c.name_id, c.type, at, size})) return false;
        if (c.type == AGES_PCG_ATTR_STRING) {
            const char* text = *static_cast<const char* const*>(c.data.data);
            const uint32_t id = w->strings.intern(text, uint32_t(strlen(text)));
            memcpy(bytes->data() + at, &id, 4);
        } else {
            memcpy(bytes->data() + at, c.data.data, size);
        }
    }
    return true;
}

template <class T>
bool same_array(const ages::Array<T>& a, const ages::Array<T>& b)
{
    return a.size() == b.size() && (a.empty() || memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

// The coordinate range of a box along an axis-aligned unit axis.
void axis_range(const dbox& box, ages_vec3 axis, double* lo, double* hi)
{
    const dvec3 a = widen(axis);
    const double p = dot(box.min, a), q = dot(box.max, a);
    *lo = p < q ? p : q;
    *hi = p < q ? q : p;
}

void restrict_axis(dbox* box, ages_vec3 axis, double lo, double hi)
{
    const double c[3] = {double(axis.x), double(axis.y), double(axis.z)};
    double* mins = &box->min.x;
    double* maxs = &box->max.x;
    for (int i = 0; i < 3; ++i) {
        if (fabs(c[i]) < 0.5) continue;
        mins[i] = c[i] > 0 ? lo : -hi;
        maxs[i] = c[i] > 0 ? hi : -lo;
    }
}

// What a run and its subgraph runs are waiting on.
void run_waits(const CellRun* run, bool* blocked, bool* runnable)
{
    for (uint32_t t = 0; t < run->task_count; ++t) {
        const Task& task = run->tasks[t];
        if (task.status == TaskStatus::Child) run_waits(task.child, blocked, runnable);
        *blocked = *blocked || task.status == TaskStatus::WaitingHost;
        *runnable = *runnable || task.status == TaskStatus::Ready;
    }
}

}  // namespace

Generator* find_generator(ages_plugin_ctx* ctx, uint64_t handle)
{
    if (!ctx || !ctx->gen_pool.valid(handle)) return nullptr;
    return ctx->generators[HandlePool::index(handle)];
}

CompiledGraph* generator_graph(ages_plugin_ctx* ctx, const Generator* g)
{
    if (g->desc.flags & AGES_PCG_GEN_DISABLED) return nullptr;
    const Asset* a = find_asset(ctx, g->desc.graph_asset_id);
    return a ? a->graph : nullptr;
}

uint32_t generator_grid(ages_plugin_ctx* ctx, const Generator* g)
{
    if (!(g->desc.flags & AGES_PCG_GEN_PARTITIONED)) return AGES_PCG_GRID_UNBOUNDED;
    if (g->desc.default_grid_m) return g->desc.default_grid_m;
    const Asset* a = find_asset(ctx, g->desc.graph_asset_id);
    const uint32_t grid = a ? a->graph->default_grid_m : 0;
    return grid_ok(grid) ? grid : AGES_PCG_GRID_UNBOUNDED;
}

double grid_units(const World* w, uint32_t grid_m)
{
    const double mpu = w->space.meters_per_unit > 0 ? double(w->space.meters_per_unit) : 1.0;
    return double(grid_m) / mpu;
}

dbox generator_box(const Generator* g)
{
    const dvec3 h = g->desc.half_extents;
    return transform_box(g->desc.transform, dbox{v3(-h.x, -h.y, -h.z), h});
}

void cell_geometry(const World* w, const Generator* g, const ages_pcg_cell_key& key, dbox* cell_box, dbox* bounds)
{
    dbox box = {{-kFarAway, -kFarAway, -kFarAway}, {kFarAway, kFarAway, kFarAway}};
    if (key.grid_m) {
        const double size = grid_units(w, key.grid_m);
        restrict_axis(&box, w->space.right, key.x * size, (key.x + 1.0) * size);
        restrict_axis(&box, w->space.forward, key.y * size, (key.y + 1.0) * size);
        if (g->desc.flags & AGES_PCG_GEN_GRID_3D) restrict_axis(&box, w->space.up, key.z * size, (key.z + 1.0) * size);
    }
    *cell_box = box;
    *bounds = box_intersect(box, generator_box(g));
}

bool key_less(const ages_pcg_cell_key& a, const ages_pcg_cell_key& b)
{
    if (a.grid_m != b.grid_m) return a.grid_m < b.grid_m;
    if (a.z != b.z) return a.z < b.z;
    if (a.y != b.y) return a.y < b.y;
    return a.x < b.x;
}

Cell* find_cell(Generator* g, const ages_pcg_cell_key& key, uint32_t* at)
{
    uint32_t lo = 0, hi = g->cells.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (key_less(g->cells[mid]->key, key)) lo = mid + 1;
        else hi = mid;
    }
    if (at) *at = lo;
    return lo < g->cells.size() && !key_less(key, g->cells[lo]->key) ? g->cells[lo] : nullptr;
}

Cell* add_cell(World* w, Generator* g, const ages_pcg_cell_key& key)
{
    uint32_t at;
    if (Cell* c = find_cell(g, key, &at)) return c;
    Cell* c = w->host.create<Cell>(w->host);
    if (!c) return nullptr;
    c->key = key;
    c->state = CellState::Pending;
    if (!g->cells.insert(at, c)) {
        w->host.destroy(c);
        return nullptr;
    }
    return c;
}

void queue_cell(World* w, Generator* g, Cell* c)
{
    cancel_run(w, c);
    c->state = CellState::Queued;
    c->priority = 0.0f;
    if (!g->had_work) {
        g->started_ns = w->host.api()->time_ns(w->host.api()->user);
        g->error_count = 0;
    }
    g->had_work = 1;
}

void clean_cell(World* w, Generator* g, uint32_t index)
{
    Cell* c = g->cells[index];
    cancel_run(w, c);
    for (BatchRec* b : c->batches) {
        push_event(w, g, AGES_PCG_EVENT_BATCH_REMOVED, c->key, b->id, b->node_index, 0);
        drop_batch(w, b);
    }
    if (c->has_output) {
        push_event(w, g, AGES_PCG_EVENT_CELL_CLEANED, c->key, 0, 0, 0);
        ++w->stats.cells_cleaned;
    }
    inspect_drop(w, c, AGES_PCG_NONE);
    drop_exports(w, c);
    g->cells.remove_at(index);
    w->host.destroy(c);
}

bool cells_in_box(const World* w, const Generator* g, uint32_t grid_m, const dbox& box,
                  ages::Array<ages_pcg_cell_key>* out)
{
    out->clear();
    const dbox region = box_intersect(box, generator_box(g));
    if (box_is_empty(region)) return true;
    if (!grid_m) return out->push(ages_pcg_cell_key{0, 0, 0, AGES_PCG_GRID_UNBOUNDED});
    const double size = grid_units(w, grid_m);
    const bool three = (g->desc.flags & AGES_PCG_GEN_GRID_3D) != 0;
    const ages_vec3 axes[3] = {w->space.right, w->space.forward, w->space.up};
    int32_t first[3] = {0, 0, 0}, last[3] = {0, 0, 0};
    uint64_t count = 1;
    for (int i = 0; i < (three ? 3 : 2); ++i) {
        double lo, hi;
        axis_range(region, axes[i], &lo, &hi);
        double a = floor(lo / size);
        double b = ceil(hi / size) - 1.0;  // a box ending on a cell face does not reach the next cell
        if (b < a) b = a;
        if (a < -2e9 || b > 2e9 || b - a >= double(kMaxCellsPerBox)) return false;
        first[i] = int32_t(a);
        last[i] = int32_t(b);
        count *= uint64_t(last[i] - first[i]) + 1;
        if (count > kMaxCellsPerBox) return false;
    }
    if (!out->reserve(uint32_t(count))) return false;
    for (int32_t z = first[2]; z <= last[2]; ++z)
        for (int32_t y = first[1]; y <= last[1]; ++y)
            for (int32_t x = first[0]; x <= last[0]; ++x) out->push(ages_pcg_cell_key{x, y, z, grid_m});
    return true;
}

void sync_cells(ages_plugin_ctx* ctx, Generator* g, CellState missing)
{
    World* w = g->world;
    const Asset* asset = find_asset(ctx, g->desc.graph_asset_id);
    if (!asset) return;
    const bool runtime = (g->desc.flags & AGES_PCG_GEN_RUNTIME) != 0;
    ages::Array<ages_pcg_cell_key> keys(w->host);
    LevelPlan plan;
    if (!level_plan(ctx, g, &plan)) return;
    if (!level_cells(ctx, g, plan, generator_box(g), &keys)) {
        w->host.logf(AGES_LOG_ERROR, kSystem, "generator %llu: too many cells for its grid",
                     static_cast<unsigned long long>(g->handle));
        return;
    }
    // Keys come out in cell order, so membership is a binary search.
    const auto covered = [&](const ages_pcg_cell_key& key) {
        uint32_t lo = 0, hi = keys.size();
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (key_less(keys[mid], key)) lo = mid + 1;
            else hi = mid;
        }
        return lo < keys.size() && !key_less(key, keys[lo]);
    };
    for (uint32_t i = g->cells.size(); i-- > 0;) {
        if (!covered(g->cells[i]->key)) clean_cell(w, g, i);
    }
    if (runtime || !g->full_request) return;
    for (const ages_pcg_cell_key& key : keys) {
        if (find_cell(g, key, nullptr)) continue;
        Cell* c = add_cell(w, g, key);
        if (c && missing == CellState::Queued) queue_cell(w, g, c);
    }
}

ages_result generator_request(ages_plugin_ctx* ctx, ages_pcg_generator gen, int32_t request, const ages_pcg_dbox* bounds)
{
    Generator* g = find_generator(ctx, gen.id);
    if (!g) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (request < AGES_PCG_REQUEST_GENERATE || request > AGES_PCG_REQUEST_REGENERATE) return AGES_ERR_INVALID_ARG;
    if (bounds && !box_finite(*bounds)) return AGES_ERR_INVALID_ARG;
    World* w = g->world;
    const dbox region = bounds ? *bounds : generator_box(g);

    if (request == AGES_PCG_REQUEST_CLEANUP) {
        if (!bounds) g->full_request = 0;
        for (uint32_t i = g->cells.size(); i-- > 0;) {
            dbox cell_box, cell_bounds;
            cell_geometry(w, g, g->cells[i]->key, &cell_box, &cell_bounds);
            if (!bounds || box_overlaps(cell_bounds, region)) clean_cell(w, g, i);
        }
        return AGES_OK;
    }

    const bool generate = request == AGES_PCG_REQUEST_GENERATE;
    const bool regenerate = request == AGES_PCG_REQUEST_REGENERATE;
    if (!bounds && (generate || regenerate)) g->full_request = 1;
    // Missing cells: for generate requests, and for refresh of a complete generator.
    if (find_asset(ctx, g->desc.graph_asset_id) && (generate || regenerate || g->full_request)) {
        ages::Array<ages_pcg_cell_key> keys(w->host);
        LevelPlan plan;
        if (!level_plan(ctx, g, &plan)) return AGES_ERR_OUT_OF_MEMORY;
        if (!level_cells(ctx, g, plan, region, &keys)) {
            w->host.logf(AGES_LOG_ERROR, kSystem, "generator %llu: too many cells requested",
                         static_cast<unsigned long long>(g->handle));
            return AGES_ERR_INVALID_ARG;
        }
        for (const ages_pcg_cell_key& key : keys) {
            if (find_cell(g, key, nullptr)) continue;
            Cell* c = add_cell(w, g, key);
            if (!c) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    for (Cell* c : g->cells) {
        if (bounds) {
            dbox cell_box, cell_bounds;
            cell_geometry(w, g, c->key, &cell_box, &cell_bounds);
            if (!box_overlaps(cell_bounds, region)) continue;
        }
        bool start = false;
        if (c->state == CellState::Pending) start = true;
        else if (regenerate) start = true;
        else if (request == AGES_PCG_REQUEST_REFRESH) start = c->state == CellState::Generated && (c->dirty || c->stale);
        if (regenerate) c->bypass_cache = 1;
        if (start) queue_cell(w, g, c);
    }
    return AGES_OK;
}

ages_result generator_create(ages_plugin_ctx* ctx, ages_pcg_world world, const ages_pcg_generator_desc* desc,
                             ages_pcg_generator* out)
{
    World* w = find_world(ctx, world);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result checked = check_desc(desc);
    if (checked < 0) return checked;
    if (w->generators.size() >= AGES_PCG_MAX_GENERATORS) return AGES_ERR_STATE;

    Generator* g = w->host.create<Generator>(w->host);
    if (!g || !w->generators.reserve(w->generators.size() + 1)) {
        w->host.destroy(g);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    g->world = w;
    g->desc = *desc;
    g->desc.size = sizeof g->desc;
    g->desc.params = nullptr;
    const uint64_t handle = copy_params(*desc, w, &g->params, &g->param_bytes) ? ctx->gen_pool.alloc() : 0;
    const uint32_t index = handle ? HandlePool::index(handle) : 0;
    if (!handle || (ctx->generators.size() <= index && !ctx->generators.resize(index + 1))) {
        if (handle) ctx->gen_pool.free(handle);
        w->host.destroy(g);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    g->handle = handle;
    ctx->generators[index] = g;
    uint32_t at = 0;
    while (at < w->generators.size() && HandlePool::index(w->generators[at]->handle) < index) ++at;
    w->generators.insert(at, g);
    out->id = handle;
    if ((g->desc.flags & AGES_PCG_GEN_ON_CREATE) && !(g->desc.flags & AGES_PCG_GEN_RUNTIME)) {
        g->full_request = 1;
        sync_cells(ctx, g, CellState::Queued);
    }
    return AGES_OK;
}

ages_result generator_update(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_generator_desc* desc)
{
    Generator* g = find_generator(ctx, gen.id);
    if (!g) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    const ages_result checked = check_desc(desc);
    if (checked < 0) return checked;
    World* w = g->world;
    ages::Array<ParamStore> params(w->host);
    ages::Array<uint8_t> bytes(w->host);
    if (!copy_params(*desc, w, &params, &bytes)) return AGES_ERR_OUT_OF_MEMORY;

    const ages_pcg_generator_desc& old = g->desc;
    const uint32_t layout_flags = AGES_PCG_GEN_PARTITIONED | AGES_PCG_GEN_GRID_3D;
    const bool content = old.graph_asset_id != desc->graph_asset_id ||
                         memcmp(&old.transform, &desc->transform, sizeof old.transform) != 0 ||
                         memcmp(&old.half_extents, &desc->half_extents, sizeof old.half_extents) != 0 ||
                         old.seed != desc->seed || (old.flags & layout_flags) != (desc->flags & layout_flags) ||
                         old.default_grid_m != desc->default_grid_m || !same_array(params, g->params) ||
                         !same_array(bytes, g->param_bytes);
    const bool graph = old.graph_asset_id != desc->graph_asset_id;
    const bool disabled = (desc->flags & AGES_PCG_GEN_DISABLED) != 0;

    // Running work belongs to the old description.
    if (content || disabled) {
        for (Cell* c : g->cells)
            if (c->state == CellState::Running) queue_cell(w, g, c);
    }
    g->desc = *desc;
    g->desc.size = sizeof g->desc;
    g->desc.params = nullptr;
    g->params.swap(params);
    g->param_bytes.swap(bytes);
    if (graph) {
        g->stats.clear();
        g->inspect_nodes.clear();
        for (Cell* c : g->cells) inspect_drop(w, c, AGES_PCG_NONE);
    }
    if (content) {
        sync_cells(ctx, g, CellState::Pending);
        for (Cell* c : g->cells)
            if (c->state == CellState::Generated) c->dirty = 1;
    }
    return AGES_OK;
}

void generator_free(ages_plugin_ctx* ctx, Generator* g)
{
    World* w = g->world;
    while (g->cells.size()) {
        Cell* c = g->cells.back();
        cancel_run(w, c);
        for (BatchRec* b : c->batches) drop_batch(w, b);
        inspect_drop(w, c, AGES_PCG_NONE);
        drop_exports(w, c);
        g->cells.pop();
        w->host.destroy(c);
    }
    for (uint32_t i = 0; i < w->generators.size(); ++i) {
        if (w->generators[i] != g) continue;
        w->generators.remove_at(i);
        break;
    }
    ctx->generators[HandlePool::index(g->handle)] = nullptr;
    ctx->gen_pool.free(g->handle);
    w->host.destroy(g);
}

ages_result generator_destroy(ages_plugin_ctx* ctx, ages_pcg_generator gen)
{
    Generator* g = find_generator(ctx, gen.id);
    if (!g) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    while (g->cells.size()) clean_cell(g->world, g, g->cells.size() - 1);
    generator_free(ctx, g);
    return AGES_OK;
}

ages_result generator_info(ages_plugin_ctx* ctx, ages_pcg_generator gen, ages_pcg_generator_info* out)
{
    const Generator* g = find_generator(ctx, gen.id);
    if (!g) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    ages_pcg_generator_info info = {};
    info.size = sizeof info;
    info.version = AGES_PCG_GENERATOR_INFO_VERSION;
    info.error_count = g->error_count;
    info.last_generation_ns = g->last_generation_ns;
    uint32_t running = 0, waiting = 0;
    for (const Cell* c : g->cells) {
        if (c->state == CellState::Queued || c->state == CellState::Running) ++info.cells_queued;
        if (c->state == CellState::Generated) ++info.cells_generated;
        if (c->state == CellState::Pending || (c->state == CellState::Generated && (c->dirty || c->stale)))
            ++info.cells_dirty;
        if (c->run) {
            ++running;
            bool blocked = false, runnable = false;
            run_waits(c->run, &blocked, &runnable);
            if (blocked && !runnable) ++waiting;
        }
        for (const BatchRec* b : c->batches) {
            ++info.batch_count;
            info.instance_count += b->block->count();
        }
    }
    if (running) info.state = waiting == running ? AGES_PCG_GEN_STATE_WAITING : AGES_PCG_GEN_STATE_RUNNING;
    else info.state = info.cells_queued ? AGES_PCG_GEN_STATE_QUEUED : AGES_PCG_GEN_STATE_IDLE;
    *out = info;
    return AGES_OK;
}

bool graph_closure(ages_plugin_ctx* ctx, const CompiledGraph* graph, ages::Array<const CompiledGraph*>* out,
                   uint64_t find, bool* found)
{
    out->clear();
    if (found) *found = false;
    if (!out->push(graph)) return false;
    ages::Array<uint64_t> seen(ctx->host);
    for (uint32_t at = 0; at < out->size(); ++at) {
        for (uint64_t id : (*out)[at]->subgraphs) {
            if (found && id == find) *found = true;
            bool have = false;
            for (uint64_t s : seen) have = have || s == id;
            if (have) continue;
            if (!seen.push(id)) return false;
            const Asset* a = find_asset(ctx, id);
            if (a && a->graph != graph && !out->push(a->graph)) return false;
        }
    }
    return true;
}

namespace {

// Whether a generator of `graph_id` runs `asset_id`, as its graph or through
// dynamic subgraphs.
bool uses_asset(ages_plugin_ctx* ctx, uint64_t graph_id, uint64_t asset_id)
{
    if (graph_id == asset_id) return true;
    const Asset* a = find_asset(ctx, graph_id);
    if (!a || a->graph->subgraphs.empty()) return false;
    ages::Array<const CompiledGraph*> graphs(ctx->host);
    bool found = false;
    return !graph_closure(ctx, a->graph, &graphs, asset_id, &found) || found;  // out of memory: assume so
}

}  // namespace

void graph_changed(ages_plugin_ctx* ctx, uint64_t asset_id, bool removed)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World* w = ctx->worlds[ctx->world_pool.index_at(i)];
        for (Generator* g : w->generators) {
            if (!uses_asset(ctx, g->desc.graph_asset_id, asset_id)) continue;
            for (Cell* c : g->cells) {
                if (c->state == CellState::Running) queue_cell(w, g, c);
                else if (c->state == CellState::Generated) c->dirty = 1;
            }
            g->stats.clear();
            if (removed) continue;
            const uint32_t f = g->desc.flags;
            // ON_CREATE, or a "generate everything" made before the graph existed.
            const bool on_create = !(f & AGES_PCG_GEN_RUNTIME) &&
                                   ((f & AGES_PCG_GEN_ON_CREATE) || (g->full_request && g->cells.empty()));
            sync_cells(ctx, g, on_create ? CellState::Queued : CellState::Pending);
            if (!on_create) continue;
            for (Cell* c : g->cells)
                if (c->state == CellState::Pending) queue_cell(w, g, c);
        }
    }
}

void dirty_cells(ages_plugin_ctx* ctx, World* w, int32_t source_kind, const TagList& tags, const dbox& box)
{
    if (box_is_empty(box)) return;
    const uint32_t mask = source_data_mask(source_kind);
    for (Generator* g : w->generators) {
        const Asset* asset = find_asset(ctx, g->desc.graph_asset_id);
        if (!asset) continue;
        // Dynamic subgraphs read sources too.
        ages::Array<const CompiledGraph*> graphs(w->host);
        bool reads = !graph_closure(ctx, asset->graph, &graphs, 0, nullptr);
        float margin = 0.0f;
        for (const CompiledGraph* graph : graphs) {
            if (graph->margin > margin) margin = graph->margin;
            for (const SourceFilter& f : graph->filters) {
                if (!(f.kind_mask & mask)) continue;
                uint32_t found = 0;
                for (uint32_t i = 0; i < f.tag_count; ++i) found += tags.has(f.tags[i]) ? 1u : 0u;
                if (f.tag_mode == 0 /* all */) reads = reads || found == f.tag_count;
                else if (f.tag_mode == 1 /* any */) reads = reads || found > 0 || !f.tag_count;
                else reads = true;
            }
        }
        if (!reads) continue;
        const dbox grown = box_grow(box, double(margin));
        for (Cell* c : g->cells) {
            dbox cell_box, bounds;
            cell_geometry(w, g, c->key, &cell_box, &bounds);
            if (!box_overlaps(grown, bounds)) continue;
            if (c->state == CellState::Running) queue_cell(w, g, c);
            else if (c->state == CellState::Generated) c->dirty = 1;
        }
    }
}

}  // namespace pcg
}  // namespace ages
