// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Runtime generation (DESIGN.md section 7.5): cells within the generation radius
// of any generation source are queued, cells beyond every source's cleanup
// radius are cleaned. The priority policy comes from NodeRegistry::priority.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

struct Reach {
    double distance;  // host units, to the cell
    double dot;       // view direction against the direction to the cell
};

// Distance from a source to a cell, measured on the grid's axes (heights are
// ignored for 2D grids). Unpartitioned generators measure to their box.
Reach reach(const World* w, const Generator* g, const dbox& area, const ages_pcg_gen_source& s)
{
    const bool three = (g->desc.flags & AGES_PCG_GEN_GRID_3D) != 0;
    const ages_vec3 axes[3] = {w->space.right, w->space.forward, w->space.up};
    double squared = 0, to_len = 0, view_len = 0, along = 0;
    for (int i = 0; i < (three ? 3 : 2); ++i) {
        const dvec3 a = widen(axes[i]);
        const double p = dot(area.min, a), q = dot(area.max, a);
        const double lo = p < q ? p : q, hi = p < q ? q : p;
        const double at = dot(s.position, a);
        const double gap = at < lo ? lo - at : at > hi ? at - hi : 0.0;
        squared += gap * gap;
        const double to = 0.5 * (lo + hi) - at;
        const double view = dot(widen(s.direction), a);
        to_len += to * to;
        view_len += view * view;
        along += to * view;
    }
    Reach r;
    r.distance = sqrt(squared);
    r.dot = r.distance > 0 && to_len > 0 && view_len > 0 ? along / sqrt(to_len * view_len) : 1.0;
    return r;
}

float priority_of(const ages_plugin_ctx* ctx, const ages_pcg_gen_source& s, const Reach& r, double cell_size)
{
    const double cells = r.distance / cell_size;
    const int has_direction = (s.flags & AGES_PCG_GENSRC_HAS_DIRECTION) ? 1 : 0;
    if (ctx->nodes.priority) return ctx->nodes.priority(cells, has_direction, r.dot);
    return float(1.0 / (1.0 + cells));
}

struct Level {
    double size;        // cell size in host units, for priority
    double generation;  // radii, host units
    double cleanup;
};

// The radii of one grid size: the graph's, else 2 x the grid size and 1.1 x that.
Level level_of(const World* w, const Generator* g, const CompiledGraph* graph, uint32_t grid)
{
    double size = grid_units(w, grid);
    if (!grid) {
        const dbox box = generator_box(g);
        const dvec3 d = sub(box.max, box.min);
        const dvec3 r = widen(w->space.right), f = widen(w->space.forward);
        const double a = fabs(dot(d, r)), b = fabs(dot(d, f));
        size = a > b ? a : b;
    }
    if (!(size > 0)) size = 1;

    double generation = 2.0 * size, cleanup = 0;
    for (const ages_pcg_grid_radius& radius : graph->radii) {
        if (radius.grid_m != grid) continue;
        generation = radius.generation_radius;
        cleanup = radius.cleanup_radius;
    }
    if (!(cleanup > 0)) cleanup = 1.1 * generation;
    generation *= g->desc.generation_radius_scale > 0 ? double(g->desc.generation_radius_scale) : 1.0;
    cleanup *= g->desc.cleanup_radius_scale > 0 ? double(g->desc.cleanup_radius_scale) : 1.0;
    if (cleanup < generation) cleanup = generation;
    return Level{size, generation, cleanup};
}

}  // namespace

ages_result gen_sources_set(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_gen_source* sources, uint32_t count)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (count > 65536u || (count && !sources)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_pcg_gen_source& s = sources[i];
        if (!finite3(s.position) || !finite3(widen(s.direction)) || !__builtin_isfinite(s.radius_scale))
            return AGES_ERR_INVALID_ARG;
    }
    if (!w->gen_sources.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    if (count) memcpy(w->gen_sources.data(), sources, count * sizeof *sources);
    return AGES_OK;
}

void schedule_runtime(ages_plugin_ctx* ctx, World* w)
{
    for (Generator* g : w->generators) {
        if (!(g->desc.flags & AGES_PCG_GEN_RUNTIME)) continue;
        const CompiledGraph* graph = generator_graph(ctx, g);
        if (!graph) continue;
        LevelPlan plan;
        if (!level_plan(ctx, g, &plan)) continue;
        const dbox gen_box = generator_box(g);
        Level levels[kMaxLevels];
        for (uint32_t i = 0; i < plan.count; ++i) levels[i] = level_of(w, g, graph, plan.grid[i]);

        // Cell area on the grid axes, clipped to the generator for unpartitioned.
        const auto area_of = [&](const ages_pcg_cell_key& key) {
            dbox cell_box, bounds;
            cell_geometry(w, g, key, &cell_box, &bounds);
            return key.grid_m ? cell_box : bounds;
        };

        // Clean what is out of every source's reach, except the coarse cells that
        // kept cells read, directly or through one another.
        ages::Array<uint8_t> keep(w->host);
        if (!keep.resize(g->cells.size())) continue;
        for (uint32_t i = 0; i < g->cells.size(); ++i) {
            const ages_pcg_cell_key& key = g->cells[i]->key;
            const uint32_t li = level_index(plan, key.grid_m);
            if (li >= plan.count) continue;
            const dbox area = area_of(key);
            for (const ages_pcg_gen_source& s : w->gen_sources) {
                const double scale_ = s.radius_scale > 0 ? double(s.radius_scale) : 1.0;
                if (reach(w, g, area, s).distance > levels[li].cleanup * scale_) continue;
                keep[i] = 1;
                break;
            }
        }
        // Cells sort finest first, so a cell is marked before its ancestors are read
        // from it (the unbounded cell sorts first and reads nothing).
        for (uint32_t i = 0; i < g->cells.size(); ++i) {
            if (!keep[i]) continue;
            const ages_pcg_cell_key& key = g->cells[i]->key;
            const uint32_t li = level_index(plan, key.grid_m);
            for (uint32_t j = 0; j < plan.count; ++j) {
                uint32_t at = 0;
                if ((plan.reads[li] >> j & 1) && find_cell(g, ancestor_key(key, plan.grid[j]), &at)) keep[at] = 1;
            }
        }
        for (uint32_t i = g->cells.size(); i-- > 0;)
            if (!keep[i]) clean_cell(w, g, i);

        // Queue what came into reach, level by level.
        ages::Array<ages_pcg_cell_key> keys(w->host);
        for (uint32_t li = 0; li < plan.count; ++li) {
            const uint32_t grid = plan.grid[li];
            const double size = levels[li].size, generation = levels[li].generation;
            for (const ages_pcg_gen_source& s : w->gen_sources) {
                const double radius = generation * (s.radius_scale > 0 ? double(s.radius_scale) : 1.0);
                dbox around = {sub(s.position, v3(radius, radius, radius)), add(s.position, v3(radius, radius, radius))};
                if (!(g->desc.flags & AGES_PCG_GEN_GRID_3D)) {
                    if (fabsf(w->space.up.x) > 0.5f) around.min.x = -kFarAway, around.max.x = kFarAway;
                    else if (fabsf(w->space.up.y) > 0.5f) around.min.y = -kFarAway, around.max.y = kFarAway;
                    else around.min.z = -kFarAway, around.max.z = kFarAway;
                }
                // A closed query: a cell that only touches the circle is in reach.
                around = box_grow(around, grid ? size * 1e-6 : 0.0);
                if (!grid) around = gen_box;
                if (!cells_in_box(w, g, grid, around, &keys)) {
                    w->host.logf(AGES_LOG_ERROR, kSystem, "generator %llu: generation radius covers too many cells",
                                 static_cast<unsigned long long>(g->handle));
                    continue;
                }
                for (const ages_pcg_cell_key& key : keys) {
                    if (reach(w, g, area_of(key), s).distance > radius) continue;
                    Cell* c = find_cell(g, key, nullptr);
                    if (!c) c = add_cell(w, g, key);
                    if (c && c->state == CellState::Pending) queue_cell(w, g, c);
                }
            }
        }

        for (Cell* c : g->cells) {
            if (c->state != CellState::Queued) continue;
            const uint32_t li = level_index(plan, c->key.grid_m);
            if (li >= plan.count) continue;
            const double size = levels[li].size;
            const dbox area = area_of(c->key);
            float best = 0.0f;
            for (const ages_pcg_gen_source& s : w->gen_sources) {
                const float p = priority_of(ctx, s, reach(w, g, area, s), size);
                if (p > best) best = p;
            }
            c->priority = best;
        }
    }
}

}  // namespace pcg
}  // namespace ages
