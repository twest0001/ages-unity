// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hierarchical grids (DESIGN.md section 5.2 step 6): the level each node runs
// at, which coarser cells a cell reads, and what those cells keep for it.
// MAIN only.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

// All edges into a node: its pins, then its override pins.
template <class F>
void each_source(const CompiledGraph* graph, const CNode& n, F f)
{
    for (uint32_t pass = 0; pass < 2; ++pass) {
        const uint32_t count = pass ? n.override_count : n.in_count;
        for (uint32_t j = 0; j < count; ++j) {
            const uint32_t first =
                pass ? graph->overrides[n.override_first + j].first_edge : graph->pins[n.in_first + j].first_edge;
            const uint32_t edges =
                pass ? graph->overrides[n.override_first + j].edge_count : graph->pins[n.in_first + j].edge_count;
            for (uint32_t k = first; k < first + edges; ++k) f(graph->edges[k].node);
        }
    }
}

int32_t floor_div(int32_t a, int32_t b) { return a >= 0 ? a / b : (a + 1) / b - 1; }

// Whether a coarse cell's output can be read as it is.
bool current(const Cell* c) { return c->state == CellState::Generated && !c->dirty && !c->stale && c->exports_ready; }

}  // namespace

bool node_ranks(const CompiledGraph* graph, uint32_t default_rank, ages::Array<uint32_t>* out)
{
    if (!out->resize(graph->nodes.size())) return false;
    // Topological order, so every source already has its level. A node never runs
    // coarser than anything it reads.
    for (uint32_t i = 0; i < graph->nodes.size(); ++i) {
        const CNode& n = graph->nodes[i];
        uint32_t rank = n.grid ? n.grid : default_rank;
        each_source(graph, n, [&](uint32_t from) {
            if ((*out)[from] < rank) rank = (*out)[from];
        });
        (*out)[i] = rank;
    }
    return true;
}

uint32_t level_index(const LevelPlan& plan, uint32_t grid_m)
{
    for (uint32_t i = 0; i < plan.count; ++i)
        if (plan.grid[i] == grid_m) return i;
    return plan.count;
}

bool level_plan(ages_plugin_ctx* ctx, const Generator* g, LevelPlan* out)
{
    *out = LevelPlan{};
    const uint32_t base = generator_grid(ctx, g);
    out->count = 1;
    out->grid[0] = base;
    const Asset* asset = find_asset(ctx, g->desc.graph_asset_id);
    if (!(g->desc.flags & AGES_PCG_GEN_PARTITIONED) || !asset || !asset->graph->multi_grid) return true;

    const CompiledGraph* graph = asset->graph;
    ages::Array<uint32_t> ranks(g->world->host);
    if (!node_ranks(graph, grid_rank(base), &ranks)) return false;
    uint32_t count = 0;
    for (uint32_t i = 0; i < graph->nodes.size(); ++i) {
        if (!node_runs(graph->nodes[i])) continue;
        // Kept sorted as cell keys sort: by grid size, unbounded (0) first.
        const uint32_t grid = rank_grid(ranks[i]);
        uint32_t at = 0;
        while (at < count && out->grid[at] < grid) ++at;
        if ((at < count && out->grid[at] == grid) || count == kMaxLevels) continue;
        for (uint32_t k = count++; k > at; --k) out->grid[k] = out->grid[k - 1];
        out->grid[at] = grid;
    }
    if (!count) return true;
    out->count = count;
    for (uint32_t i = 0; i < graph->nodes.size(); ++i) {
        if (!node_runs(graph->nodes[i])) continue;
        const uint32_t mine = level_index(*out, rank_grid(ranks[i]));
        each_source(graph, graph->nodes[i], [&](uint32_t from) {
            const uint32_t theirs = level_index(*out, rank_grid(ranks[from]));
            if (theirs != mine && theirs < out->count && mine < out->count) out->reads[mine] |= 1u << theirs;
        });
    }
    return true;
}

bool level_cells(ages_plugin_ctx* ctx, const Generator* g, const LevelPlan& plan, const dbox& box,
                 ages::Array<ages_pcg_cell_key>* out)
{
    (void)ctx;
    const World* w = g->world;
    out->clear();
    ages::Array<ages_pcg_cell_key> one(g->world->host);
    for (uint32_t i = 0; i < plan.count; ++i) {
        if (!cells_in_box(w, g, plan.grid[i], box, &one)) return false;
        if (!out->append(one.data(), one.size())) return false;
    }
    return true;
}

ages_pcg_cell_key ancestor_key(const ages_pcg_cell_key& key, uint32_t grid_m)
{
    if (!grid_m || !key.grid_m) return ages_pcg_cell_key{0, 0, 0, AGES_PCG_GRID_UNBOUNDED};
    const int32_t factor = int32_t(grid_m / key.grid_m);
    return ages_pcg_cell_key{floor_div(key.x, factor), floor_div(key.y, factor), floor_div(key.z, factor), grid_m};
}

void queue_ancestors(ages_plugin_ctx* ctx, World* w)
{
    for (Generator* g : w->generators) {
        if (!generator_graph(ctx, g)) continue;
        LevelPlan plan;
        if (!level_plan(ctx, g, &plan) || plan.count < 2) continue;
        // Fine to coarse, so an ancestor queued here asks for its own in turn
        // (the unbounded level, first in the list, reads nothing).
        for (uint32_t i = 0; i < plan.count; ++i) {
            if (!plan.reads[i]) continue;
            ages::Array<Cell*> waiting(w->host);
            for (Cell* c : g->cells)
                if (c->state == CellState::Queued && c->key.grid_m == plan.grid[i]) waiting.push(c);
            for (Cell* c : waiting) {
                for (uint32_t j = 0; j < plan.count; ++j) {
                    if (!(plan.reads[i] >> j & 1)) continue;
                    const ages_pcg_cell_key key = ancestor_key(c->key, plan.grid[j]);
                    Cell* p = find_cell(g, key, nullptr);
                    if (!p) p = add_cell(w, g, key);
                    if (!p) continue;
                    if (p->state == CellState::Pending || (p->state == CellState::Generated && !current(p)))
                        queue_cell(w, g, p);
                    if (p->priority < c->priority) p->priority = c->priority;
                }
            }
        }
    }
}

bool ancestors_ready(Generator* g, const LevelPlan& plan, const Cell* c)
{
    const uint32_t i = level_index(plan, c->key.grid_m);
    if (i >= plan.count) return true;
    for (uint32_t j = 0; j < plan.count; ++j) {
        if (!(plan.reads[i] >> j & 1)) continue;
        const Cell* p = find_cell(g, ancestor_key(c->key, plan.grid[j]), nullptr);
        if (!p || !current(p)) return false;
    }
    return true;
}

void drop_exports(World* w, Cell* c)
{
    for (const ExportData& e : c->exports) data_release(e.data, w->host);
    c->exports.clear();
    c->export_nodes.clear();
    c->exports_ready = 0;
}

void publish_exports(ages_plugin_ctx* ctx, World* w, CellRun* run)
{
    Cell* c = run->cell;
    Generator* g = run->gen;
    const CompiledGraph* graph = run->graph;
    drop_exports(w, c);
    LevelPlan plan;
    if (!level_plan(ctx, g, &plan)) return;
    const uint32_t mine = level_index(plan, c->key.grid_m);
    if (plan.count < 2 || mine >= plan.count) {
        c->exports_ready = 1;
        return;
    }

    // The nodes of this level that finer nodes read.
    const uint32_t level = grid_rank(c->key.grid_m);
    ages::Array<uint8_t> read(w->host);
    if (!read.resize(graph->nodes.size())) return;
    for (uint32_t i = 0; i < graph->nodes.size(); ++i) {
        if (run->ranks[i] >= level) continue;
        each_source(graph, graph->nodes[i], [&](uint32_t from) {
            if (run->ranks[from] == level) read[from] = 1;
        });
    }

    Hasher h;
    bool complete = true;
    for (uint32_t i = 0; i < run->task_count; ++i) {
        if (!read[i]) continue;
        const Task& t = run->tasks[i];
        const uint64_t mask = t.status == TaskStatus::Done ? t.inactive_mask : ~0ull;
        complete = complete && c->export_nodes.push(ExportNode{i, 0, mask});
        h.u32(i);
        h.u64(mask);
        for (const Published& p : t.outputs) {
            if (!c->exports.push(ExportData{i, p.pin, p.data})) {
                complete = false;
                break;
            }
            data_retain(p.data);
            h.u32(p.pin);
            h.u32(p.data->crc);
            h.bytes(p.data->tags.ids, p.data->tags.count * sizeof(uint32_t));
        }
    }
    const uint64_t hash = h.value() ? h.value() : 1;
    const bool changed = c->export_hash != hash;
    c->export_hash = hash;
    c->exports_ready = complete ? 1 : 0;
    if (!changed) return;

    // The finer cells inside this one were built from something else.
    for (Cell* child : g->cells) {
        const uint32_t k = level_index(plan, child->key.grid_m);
        if (k >= plan.count || !(plan.reads[k] >> mine & 1)) continue;
        const ages_pcg_cell_key a = ancestor_key(child->key, c->key.grid_m);
        if (key_less(a, c->key) || key_less(c->key, a)) continue;
        if (child->state == CellState::Generated || child->state == CellState::Running) queue_cell(w, g, child);
    }
}

}  // namespace pcg
}  // namespace ages
