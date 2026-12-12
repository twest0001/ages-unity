// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGSurfaceSampler.cpp, Public/Elements/PCGSurfaceSampler.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Jittered grid on the (right, forward) plane, anchored at the world origin: a
// grid cell's point depends only on the node seed and the cell's indices, so any
// partitioning of the world gives the same points where it overlaps.
#include "epic/nodes/common.hpp"
#include "epic/nodes/merge.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

constexpr PinSpec kPins[] = {
    pin_in("Surface", AGES_PCG_DATA_SURFACE | AGES_PCG_DATA_COMPOSITE, AGES_PCG_PINF_REQUIRED),
    pin_in("Bounding Shape", AGES_PCG_DATA_SPATIAL),
    pin_out("Out", AGES_PCG_DATA_POINT),
};
enum : uint32_t { IN_SURFACE = 0, IN_SHAPE = 1 };

const ages_pcg_surface_sampler_settings kDefaults = {{0.5, 0.5, 0.5}, 0.1f, 1.0f, 0, 1, 1.0f, 0, 0, 0};

// The sampling lattice shared by every surface of one task.
struct Lattice {
    Vec3 extents;  // canonical point half extents
    double cell_x, cell_y, off_x, off_y, inner_x, inner_y;
    float ratio;
};

bool make_lattice(TaskCtx& ctx, Lattice* out)
{
    const auto& s = settings<ages_pcg_surface_sampler_settings>(ctx);
    const Vec3 e = frame_of(ctx).scale_to_c(s.point_extents);
    const double per_meter = units_per_meter(*ctx.space);
    const double ppm = s.points_per_square_meter;
    if (!(e.x > 0) || !(e.y > 0) || !(ppm > 0) || !dfinite(e.x + e.y + e.z + ppm)) {
        warn(ctx, "point extents and density must be positive");
        return false;
    }
    Lattice l = {};
    l.extents = e;
    l.ratio = 1.0f;
    const double looseness = dclamp(s.looseness, 0.0, 1.0);
    if (!s.use_legacy_grid) {
        const double area_per_point = per_meter * per_meter / ppm;
        const double min_cell = 2.0 * dmin(e.x, e.y), max_cell = 2.0 * dmax(e.x, e.y);
        const double base = dsqrt(area_per_point / (max_cell / min_cell));
        double cx = base * 2.0 * (e.x / min_cell);
        double cy = base * 2.0 * (e.y / min_cell);
        const double ix = 2.0 * e.x, iy = 2.0 * e.y;
        if (cx - ix < 0 || cy - iy < 0) {  // the grid is at least the extents
            cx = dmax(cx, ix);
            cy = dmax(cy, iy);
        }
        l.cell_x = cx;
        l.cell_y = cy;
        l.inner_x = (cx - ix) * looseness;
        l.inner_y = (cy - iy) * looseness;
        l.off_x = (cx - ix) * 0.5 * (1.0 - looseness);
        l.off_y = (cy - iy) * 0.5 * (1.0 - looseness);
    } else {
        const double ix = 2.0 * e.x, iy = 2.0 * e.y;
        const double loose = s.looseness;
        l.inner_x = ix * loose;
        l.inner_y = iy * loose;
        l.cell_x = ix + l.inner_x;
        l.cell_y = iy + l.inner_y;
        const double area_m2 = (l.cell_x / per_meter) * (l.cell_y / per_meter);
        l.ratio = static_cast<float>(dclamp(ppm * area_m2, 0.0, 1.0));
    }
    if (!(l.cell_x > 0) || !(l.cell_y > 0) || !dfinite(l.cell_x + l.cell_y) || l.ratio < 1.e-8f) return false;
    *out = l;
    return true;
}

struct SurfaceItem {
    const Data* data;
    int64_t x0, y0, nx, ny;
    double top;  // canonical up of the projection start
    uint32_t first_slice, slices;
    uint32_t first_query, query_count;
    bool host;
};
struct HostCell {
    int32_t x, y;
};
struct State : TaskState {
    Lattice lattice;
    ages::Array<SurfaceItem> surfaces;
    ages::Array<PointData*> parts;  // one per slice
    ages::Array<HostCell> cells;    // parallel to this task's queries
};

void destroy_state(TaskState* base, ages::Host& host)
{
    State* s = static_cast<State*>(base);
    for (PointData* p : s->parts)
        if (p) data_free(p);
    host.destroy(s);
}

State* state_of(TaskCtx& ctx) { return static_cast<State*>(static_cast<TaskState*>(ctx.task_state)); }
void drop_state(TaskCtx& ctx)
{
    if (!ctx.task_state) return;
    destroy_state(static_cast<TaskState*>(ctx.task_state), *ctx.host);
    ctx.task_state = nullptr;
}

// The canonical box whose footprint is sampled for one surface.
Box sample_region(const TaskCtx& ctx, const Data* surface)
{
    const auto& s = settings<ages_pcg_surface_sampler_settings>(ctx);
    const Frame frame = frame_of(ctx);
    Box region = spatial_bounds(surface);
    if (item_count(ctx, IN_SHAPE)) {
        Box shapes = box_empty();
        for (uint32_t i = 0; i < item_count(ctx, IN_SHAPE); ++i)
            shapes = box_union(shapes, spatial_bounds(item(ctx, IN_SHAPE, i)));
        region = box_overlap(region, shapes);
    }
    if (!s.unbounded) region = box_overlap(region, frame.to_c(ctx.cell->bounds));
    return region;
}

// The random draws of grid cell (ix, iy): false if the cell has no point.
struct Draw {
    RandomStream stream;
    float chance;
    double x, y;  // canonical
};
bool draw_cell(const TaskCtx& ctx, const Lattice& l, int64_t ix, int64_t iy, Draw* d)
{
    d->stream = RandomStream(compute_seed(ctx.seed, static_cast<int32_t>(ix), static_cast<int32_t>(iy)));
    d->chance = d->stream.frand();
    if (d->chance >= l.ratio) return false;
    const float rx = d->stream.frand();
    const float ry = d->stream.frand();
    d->x = double(ix) * l.cell_x + l.off_x + rx * l.inner_x;
    d->y = double(iy) * l.cell_y + l.off_y + ry * l.inner_y;
    return true;
}

// Culls and finishes a projected (canonical) point, then appends it.
bool emit(TaskCtx& ctx, const Lattice& l, const Draw& draw, const Point& projected, const AttrRow& attrs, PointData* out)
{
    const auto& s = settings<ages_pcg_surface_sampler_settings>(ctx);
    if (!(projected.density > 0)) return true;
    Point p = default_point();
    p.transform = out->frame.to_h(projected.transform);
    p.bounds_min = -vabs(s.point_extents);
    p.bounds_max = vabs(s.point_extents);
    p.steepness = s.point_steepness;
    p.color = projected.color;
    p.density = 1.0f;
    if (!s.unbounded && !point_in_cell(*ctx.cell, *ctx.space, p.transform.pos)) return true;
    if (item_count(ctx, IN_SHAPE)) {
        const Box local = box(-l.extents, l.extents);
        bool inside = false;
        float density = 0.0f;
        for (uint32_t i = 0; i < item_count(ctx, IN_SHAPE); ++i) {
            Point sample;
            if (!spatial_sample(item(ctx, IN_SHAPE, i), projected.transform, local, &sample, nullptr)) continue;
            inside = true;
            if (sample.density > density) density = sample.density;
        }
        if (!inside && !s.keep_zero_density_points) return true;
        p.density *= density;
    }
    if (s.apply_density_to_points) p.density *= (l.ratio - draw.chance) / l.ratio;
    p.seed = static_cast<int32_t>(draw.stream.state);
    if (!out->points.push(p)) return false;
    const uint32_t row = out->points.size() - 1;
    return out->elements.set_rows(row + 1) && attrs.apply(out->elements, row, out->frame);
}

Step prepare(TaskCtx& ctx)
{
    State* st = ctx.host->create<State>();
    if (!st) return out_of_memory(ctx);
    st->destroy = &destroy_state;
    st->surfaces.init(*ctx.host, AGES_MEM_TEMP);
    st->parts.init(*ctx.host, AGES_MEM_TEMP);
    st->cells.init(*ctx.host, AGES_MEM_TEMP);
    ctx.task_state = static_cast<TaskState*>(st);
    ctx.slice_count = 1;
    const bool usable = make_lattice(ctx, &st->lattice);
    const Lattice& l = st->lattice;
    const Frame frame = frame_of(ctx);

    uint32_t slices = 0;
    bool queries = false;
    for (uint32_t i = 0; i < item_count(ctx, IN_SURFACE); ++i) {
        SurfaceItem it = {};
        it.data = item(ctx, IN_SURFACE, i);
        it.host = data_kind(it.data) == AGES_PCG_DATA_HOST_SURFACE;
        if (!it.host && !spatial_samplable(it.data)) {
            warn(ctx, "a host surface inside a composite cannot be sampled; sample it directly");
            continue;
        }
        const Box region = usable ? sample_region(ctx, it.data) : box_empty();
        if (box_valid(region)) {
            it.x0 = to_i32(dfloor(region.min.x / l.cell_x));
            it.y0 = to_i32(dfloor(region.min.y / l.cell_y));
            it.nx = int64_t(to_i32(dfloor(region.max.x / l.cell_x))) - it.x0 + 1;
            it.ny = int64_t(to_i32(dfloor(region.max.y / l.cell_y))) - it.y0 + 1;
            if (it.nx > AGES_PCG_MAX_POINTS_PER_DATA || it.ny > AGES_PCG_MAX_POINTS_PER_DATA / it.nx)
                return fail(ctx, "the surface needs too many points");
            it.top = region.max.z;
        }
        it.first_slice = slices;
        it.slices = 1;
        const int64_t cells = it.nx * it.ny;
        if (!it.host && cells > kChunk) it.slices = uint32_t((cells + kChunk - 1) / kChunk);
        slices += it.slices;

        if (it.host) {
            const HostSurfaceData* h = static_cast<const HostSurfaceData*>(it.data);
            const Vec3 dir = normalize(frame.to_h(h->ray_direction), -frame.u);
            const ages_vec3 d = {float(dir.x), float(dir.y), float(dir.z)};
            it.first_query = ctx.queries->count();
            for (int64_t c = 0; c < cells; ++c) {
                Draw draw;
                const int64_t ix = it.x0 + c % it.nx, iy = it.y0 + c / it.nx;
                if (!draw_cell(ctx, l, ix, iy, &draw)) continue;
                // Rays enter from the side of the volume they travel away from.
                const double from = h->ray_direction.z > 0 ? h->volume.min.z : h->volume.max.z;
                const Vec3 origin = frame.to_h(v3(draw.x, draw.y, from));
                if (ctx.queries->push_ray(origin, d, h->ray_length, h->layer_mask, h->query_flags) == AGES_PCG_NONE ||
                    !st->cells.push(HostCell{int32_t(ix), int32_t(iy)}))
                    return out_of_memory(ctx);
            }
            it.query_count = ctx.queries->count() - it.first_query;
            queries = queries || it.query_count != 0;
        }
        if (!st->surfaces.push(it)) return out_of_memory(ctx);
    }
    if (slices && !st->parts.resize(slices)) return out_of_memory(ctx);
    ctx.slice_count = slices ? slices : 1;
    return queries ? Step::NeedQueries : Step::Done;
}

bool run_native(TaskCtx& ctx, const Lattice& l, const SurfaceItem& it, uint32_t slice, PointData* out)
{
    const int64_t total = it.nx * it.ny;
    int64_t begin = 0, end = total;
    if (it.slices > 1) {
        begin = int64_t(slice - it.first_slice) * kChunk;
        end = total - begin < int64_t(kChunk) ? total : begin + kChunk;
    }
    AttrRow attrs;
    attrs.init(*ctx.host);
    const Box local = box(-l.extents, l.extents);
    const ProjectionFlags flags;
    for (int64_t c = begin; c < end; ++c) {
        Draw draw;
        if (!draw_cell(ctx, l, it.x0 + c % it.nx, it.y0 + c / it.nx, &draw)) continue;
        Xform query = xform_identity();
        query.pos = v3(draw.x, draw.y, it.top);
        Point projected;
        attrs.clear();
        if (!spatial_project(it.data, query, local, flags, &projected, &attrs)) continue;
        if (!emit(ctx, l, draw, projected, attrs, out)) return false;
    }
    return true;
}

bool run_host(TaskCtx& ctx, const State& st, const SurfaceItem& it, uint32_t first_cell, PointData* out)
{
    const Lattice& l = st.lattice;
    const HostSurfaceData* h = static_cast<const HostSurfaceData*>(it.data);
    AttrRow attrs;
    attrs.init(*ctx.host);
    for (uint32_t q = 0; q < it.query_count; ++q) {
        const ages_pcg_query_result* r = ctx.queries->result(it.first_query + q);
        if (!r || !r->hit) continue;
        Draw draw;
        const HostCell cell = st.cells[first_cell + q];
        if (!draw_cell(ctx, l, cell.x, cell.y, &draw)) continue;
        const Vec3 normal = normalize(out->frame.to_c(v3(r->normal.x, r->normal.y, r->normal.z)), v3(0, 0, 1));
        Point projected = default_point();
        projected.transform.pos = out->frame.to_c(r->position);
        projected.transform.rot = surface_rotation(normal);
        attrs.clear();
        if (h->hit_object_name && !attrs.set(h->hit_object_name, value_asset(r->hit_object))) return false;
        if (!emit(ctx, l, draw, projected, attrs, out)) return false;
    }
    return true;
}

Step run_slice(TaskCtx& ctx, uint32_t slice)
{
    State* st = state_of(ctx);
    if (!st) return Step::Error;
    uint32_t first_cell = 0;
    for (const SurfaceItem& it : st->surfaces) {
        if (slice >= it.first_slice && slice < it.first_slice + it.slices) {
            PointData* out = new_points(ctx, 0);
            if (!out) return out_of_memory(ctx);
            st->parts[slice] = out;
            const bool ok = it.host ? run_host(ctx, *st, it, first_cell, out)
                                    : run_native(ctx, st->lattice, it, slice, out);
            return ok ? Step::Done : out_of_memory(ctx);
        }
        first_cell += it.query_count;
    }
    return Step::Done;
}

Step finish(TaskCtx& ctx)
{
    State* st = state_of(ctx);
    if (!st) return Step::Error;
    for (const SurfaceItem& it : st->surfaces) {
        PointData* out = nullptr;
        if (it.slices == 1) {
            out = st->parts[it.first_slice];
            st->parts[it.first_slice] = nullptr;
        } else {
            PointData** parts = st->parts.begin() + it.first_slice;
            out = merge_points(ctx, parts, it.slices, true);
        }
        if (!out || !data_inherit(out, as_pcg(it.data))) {
            if (out) data_free(out);
            drop_state(ctx);
            return out_of_memory(ctx);
        }
        out->points.compact();
        if (!publish(ctx, 0, out)) {
            drop_state(ctx);
            return out_of_memory(ctx);
        }
    }
    drop_state(ctx);
    return Step::Done;
}

bool validate(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_surface_sampler_settings*>(p);
    return check_vec(diag, s.point_extents, "point_extents") &&
           check_finite(diag, &s.points_per_square_meter, 1, "points_per_square_meter") &&
           check_finite(diag, &s.looseness, 1, "looseness") &&
           check_finite(diag, &s.point_steepness, 1, "point_steepness");
}

float influence(const void* p, const ages_space&)
{
    const auto& s = *static_cast<const ages_pcg_surface_sampler_settings*>(p);
    return static_cast<float>(comp_max(vabs(s.point_extents)));
}

}  // namespace

void add_sampler_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_SURFACE_SAMPLER, "SurfaceSampler",
                           NODE_USES_SEED | NODE_CONTENT_CRC | NODE_SPLITTABLE,
                           kPins);
    k.settings_size = sizeof kDefaults;
    k.default_settings = &kDefaults;
    k.validate = &validate;
    k.influence = &influence;
    k.prepare = &prepare;
    k.run_slice = &run_slice;
    k.finish = &finish;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
