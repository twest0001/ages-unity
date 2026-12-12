// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tiled navmesh on Recast/Detour (native/third_party/recastnavigation): build_*, queries, tile reads.
// Assets, cooking and the NVTL chunk are still stubs (nav_navmesh_stubs.cpp).
#include <float.h>
#include <math.h>
#include <string.h>

#include "DetourCommon.h"
#include "DetourCrowd.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "DetourNavMeshQuery.h"
#include "Recast.h"
#include "nav_navmesh.hpp"
#include "nav_plugin.hpp"

namespace ages {
namespace nav {

Nav::~Nav()
{
    dtFreeCrowd(crowd);
    for (uint32_t i = 0; i < kMaxQueryWorkers; ++i) dtFreeNavMeshQuery(query[i]);
    dtFreeNavMesh(mesh);
}

void navmesh_destroy(Nav* nav)
{
    if (!nav) return;
    const Host host = nav->host;
    host.destroy(nav);
}

namespace {

constexpr uint16_t kWalkFlag = 1;

// Settings in host units (the navmesh works in host units, rotated by SpaceMap).
struct Metric {
    float cs, ch, radius, height, climb, tile;  // tile edge in units
    float slope_deg;
};
Metric metric_of(const ages_nav_settings& s, const SpaceMap& sp)
{
    const float u = sp.units_per_meter;
    Metric m;
    m.cs = s.cell_size_m * u;
    m.ch = s.cell_height_m * u;
    m.radius = s.agent_radius_m * u;
    m.height = s.agent_height_m * u;
    m.climb = s.agent_max_climb_m * u;
    m.tile = float(s.tile_cells) * m.cs;
    m.slope_deg = s.agent_max_slope * 57.29577951f;
    return m;
}

struct AgesFilter : dtQueryFilter {
    const ages_nav_filter* f;
    explicit AgesFilter(const ages_nav_filter* filter) : f(filter) {}
    bool passFilter(const dtPolyRef, const dtMeshTile*, const dtPoly* poly) const override
    {
        return (f->include_areas >> (poly->getArea() & 63)) & 1u;
    }
    float getCost(const float* pa, const float* pb, const dtPolyRef, const dtMeshTile*, const dtPoly*, const dtPolyRef,
                  const dtMeshTile*, const dtPoly* cur, const dtPolyRef, const dtMeshTile*, const dtPoly*) const override
    {
        return dtVdist(pa, pb) * f->cost[cur->getArea() & 63];
    }
};

}  // namespace

namespace {

Nav* create_nav(Host host, const World& w, const SpaceMap& sp)
{
    Nav* nav = host.create<Nav>(host);
    if (!nav) return nullptr;
    nav->mesh = dtAllocNavMesh();
    const Metric m = metric_of(w.desc.settings, sp);
    float org[3];
    sp.to_internal(w.desc.origin, org);
    dtNavMeshParams p = {};
    p.orig[0] = org[0];
    p.orig[1] = org[1];
    p.orig[2] = org[2];
    p.tileWidth = p.tileHeight = m.tile;
    p.maxTiles = int(w.desc.max_tiles);
    p.maxPolys = int(w.desc.max_polys_per_tile);
    if (!nav->mesh || dtStatusFailed(nav->mesh->init(&p))) {
        navmesh_destroy(nav);
        return nullptr;
    }
    for (uint32_t i = 0; i < kMaxQueryWorkers; ++i) {
        nav->query[i] = dtAllocNavMeshQuery();
        if (!nav->query[i] || dtStatusFailed(nav->query[i]->init(nav->mesh, 2048))) {
            navmesh_destroy(nav);
            return nullptr;
        }
    }
    return nav;
}

// ---- builds --------------------------------------------------------------------
struct Volume {
    float poly[12];  // 4 corners, internal
    float ymin, ymax;
    uint8_t area;
};
struct Job {
    unsigned char* data = nullptr;
    int size = 0;
    int status = 0;  // 0 not run, 1 built, 2 empty, 3 failed
};
struct Build {
    Host host;
    ages_nav_world world;
    ages_nav_settings settings;
    Metric metric;
    float origin[3];
    Array<float> verts;      // internal, 3 per vertex
    Array<int> tris;         // 3 per triangle, winding fixed for Recast
    Array<uint8_t> areas;    // per triangle
    Array<Volume> volumes;
    Array<ages_nav_tile_coord> tiles;
    Array<Job> jobs;
    explicit Build(Host h) : host(h), world{AGES_NULL_ID}
    {
        verts.init(h, AGES_MEM_TEMP);
        tris.init(h, AGES_MEM_TEMP);
        areas.init(h, AGES_MEM_TEMP);
        volumes.init(h, AGES_MEM_TEMP);
        tiles.init(h, AGES_MEM_TEMP);
        jobs.init(h, AGES_MEM_TEMP);
    }
    ~Build()
    {
        for (uint32_t i = 0; i < jobs.size(); ++i) dtFree(jobs[i].data);
    }
};

bool tile_job(const Build& b, const ages_nav_tile_coord& c, Job* job)
{
    rcContext ctx(false);
    const Metric& m = b.metric;
    const ages_nav_settings& s = b.settings;
    rcConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.cs = m.cs;
    cfg.ch = m.ch;
    cfg.walkableSlopeAngle = m.slope_deg;
    cfg.walkableHeight = int(ceilf(m.height / m.ch));
    cfg.walkableClimb = int(floorf(m.climb / m.ch));
    cfg.walkableRadius = int(ceilf(m.radius / m.cs));
    cfg.maxEdgeLen = int(s.max_edge_len_m * (m.cs / s.cell_size_m) / m.cs);
    cfg.maxSimplificationError = s.max_edge_error;
    const float cell_m2 = s.cell_size_m * s.cell_size_m;
    cfg.minRegionArea = int(roundf(s.min_region_area_m2 / cell_m2));
    cfg.mergeRegionArea = int(roundf(s.merge_region_area_m2 / cell_m2));
    cfg.maxVertsPerPoly = s.verts_per_poly;
    const float u = m.cs / s.cell_size_m;
    cfg.detailSampleDist = s.detail_sample_dist_m < 0.9f * s.cell_size_m ? 0.0f : s.detail_sample_dist_m * u;
    cfg.detailSampleMaxError = s.detail_sample_error_m * u;
    cfg.tileSize = s.tile_cells;
    cfg.borderSize = cfg.walkableRadius + 3;
    cfg.width = cfg.tileSize + cfg.borderSize * 2;
    cfg.height = cfg.width;

    // Vertical range: the geometry's.
    float ymin = FLT_MAX, ymax = -FLT_MAX;
    for (uint32_t i = 0; i < b.verts.size() / 3; ++i) {
        const float y = b.verts[i * 3 + 1];
        if (y < ymin) ymin = y;
        if (y > ymax) ymax = y;
    }
    if (ymin > ymax) {
        job->status = 2;
        return true;
    }
    cfg.bmin[0] = b.origin[0] + float(c.x) * m.tile;
    cfg.bmin[1] = ymin - m.ch;
    cfg.bmin[2] = b.origin[2] + float(c.y) * m.tile;
    cfg.bmax[0] = cfg.bmin[0] + m.tile;
    cfg.bmax[1] = ymax + m.ch;
    cfg.bmax[2] = cfg.bmin[2] + m.tile;
    const float bpad = float(cfg.borderSize) * m.cs;
    cfg.bmin[0] -= bpad;
    cfg.bmin[2] -= bpad;
    cfg.bmax[0] += bpad;
    cfg.bmax[2] += bpad;

    rcHeightfield* hf = rcAllocHeightfield();
    rcCompactHeightfield* chf = nullptr;
    rcContourSet* cset = nullptr;
    rcPolyMesh* pmesh = nullptr;
    rcPolyMeshDetail* dmesh = nullptr;
    bool ok = hf && rcCreateHeightfield(&ctx, *hf, cfg.width, cfg.height, cfg.bmin, cfg.bmax, cfg.cs, cfg.ch);
    if (ok) {
        const uint32_t tri_count = b.tris.size() / 3;
        Array<uint8_t> tri_areas(b.host, AGES_MEM_TEMP);
        for (uint32_t t = 0; ok && t < tri_count; ++t) {
            const int* tr = &b.tris[t * 3];
            const float* v0 = &b.verts[tr[0] * 3];
            const float* v1 = &b.verts[tr[1] * 3];
            const float* v2 = &b.verts[tr[2] * 3];
            // Skip triangles outside the padded tile.
            const float lo0 = fminf(v0[0], fminf(v1[0], v2[0])), hi0 = fmaxf(v0[0], fmaxf(v1[0], v2[0]));
            const float lo2 = fminf(v0[2], fminf(v1[2], v2[2])), hi2 = fmaxf(v0[2], fmaxf(v1[2], v2[2]));
            if (hi0 < cfg.bmin[0] || lo0 > cfg.bmax[0] || hi2 < cfg.bmin[2] || lo2 > cfg.bmax[2]) continue;
            uint8_t area = 0;
            rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, b.verts.data(), int(b.verts.size() / 3), tr, 1, &area);
            if (area == 0) continue;  // too steep
            area = b.areas[t];
            if (area == 0) continue;
            ok = rcRasterizeTriangle(&ctx, v0, v1, v2, area, *hf, cfg.walkableClimb);
        }
    }
    if (ok) {
        rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *hf);
        rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *hf);
        rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *hf);
        chf = rcAllocCompactHeightfield();
        ok = chf && rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *hf, *chf);
    }
    rcFreeHeightField(hf);
    // Blocking volumes (area NONE) are marked before the erosion so that they keep agents one radius away;
    // other areas are marked after it, so that they cover the walkable surface exactly.
    for (uint32_t i = 0; ok && i < b.volumes.size(); ++i) {
        const Volume& v = b.volumes[i];
        if (v.area == 0) rcMarkConvexPolyArea(&ctx, v.poly, 4, v.ymin, v.ymax, 0, *chf);
    }
    if (ok) ok = rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf);
    if (ok) {
        for (uint32_t i = 0; i < b.volumes.size(); ++i) {
            const Volume& v = b.volumes[i];
            if (v.area != 0) rcMarkConvexPolyArea(&ctx, v.poly, 4, v.ymin, v.ymax, v.area, *chf);
        }
        ok = rcBuildDistanceField(&ctx, *chf) &&
             rcBuildRegions(&ctx, *chf, cfg.borderSize, cfg.minRegionArea, cfg.mergeRegionArea);
    }
    if (ok) {
        cset = rcAllocContourSet();
        ok = cset && rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *cset);
    }
    if (ok && cset->nconts == 0) {
        job->status = 2;
    } else if (ok) {
        pmesh = rcAllocPolyMesh();
        ok = pmesh && rcBuildPolyMesh(&ctx, *cset, cfg.maxVertsPerPoly, *pmesh);
    }
    if (ok && !job->status) {
        dmesh = rcAllocPolyMeshDetail();
        ok = dmesh && rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, cfg.detailSampleDist, cfg.detailSampleMaxError, *dmesh);
    }
    if (ok && !job->status) {
        if (pmesh->npolys == 0) {
            job->status = 2;
        } else {
            for (int i = 0; i < pmesh->npolys; ++i) pmesh->flags[i] = pmesh->areas[i] ? kWalkFlag : 0;
            dtNavMeshCreateParams p;
            memset(&p, 0, sizeof(p));
            p.verts = pmesh->verts;
            p.vertCount = pmesh->nverts;
            p.polys = pmesh->polys;
            p.polyAreas = pmesh->areas;
            p.polyFlags = pmesh->flags;
            p.polyCount = pmesh->npolys;
            p.nvp = pmesh->nvp;
            p.detailMeshes = dmesh->meshes;
            p.detailVerts = dmesh->verts;
            p.detailVertsCount = dmesh->nverts;
            p.detailTris = dmesh->tris;
            p.detailTriCount = dmesh->ntris;
            p.walkableHeight = m.height;
            p.walkableRadius = m.radius;
            p.walkableClimb = m.climb;
            p.tileX = c.x;
            p.tileY = c.y;
            p.tileLayer = 0;
            rcVcopy(p.bmin, pmesh->bmin);
            rcVcopy(p.bmax, pmesh->bmax);
            p.cs = cfg.cs;
            p.ch = cfg.ch;
            p.buildBvTree = true;
            ok = dtCreateNavMeshData(&p, &job->data, &job->size);
            if (ok) job->status = 1;
        }
    }
    rcFreeCompactHeightfield(chf);
    rcFreeContourSet(cset);
    rcFreePolyMesh(pmesh);
    rcFreePolyMeshDetail(dmesh);
    return ok;
}

Build* find_build(ages_plugin_ctx* ctx, ages_nav_build h)
{
    return ctx->builds.valid(h.id) ? static_cast<Build*>(ctx->build_data[HandlePool::index(h.id)]) : nullptr;
}

void release_build(ages_plugin_ctx* ctx, ages_nav_build h)
{
    Build* b = find_build(ctx, h);
    ctx->build_data[HandlePool::index(h.id)] = nullptr;
    ctx->builds.free(h.id);
    ctx->host.destroy(b);
}

ages_vec3 rotate_by(ages_quat q, ages_vec3 v)
{
    const ages_vec3 qv = {q.x, q.y, q.z};
    const ages_vec3 t = dmath::scale(dmath::cross(qv, v), 2.0f);
    return dmath::add(dmath::add(v, dmath::scale(t, q.w)), dmath::cross(qv, t));
}

}  // namespace

ages_result AGES_CALL build_begin(ages_plugin_ctx* ctx, const ages_nav_build_desc* desc, ages_nav_build* out,
                                  uint32_t* out_jobs)
{
    if (!ctx || !desc || !out || !out_jobs || !desc->geometry) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    World* w = ctx->world(desc->world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const ages_nav_geometry& g = *desc->geometry;
    if (g.version != AGES_NAV_STRUCT_VERSION) return AGES_ERR_VERSION;
    if (!view_ok<ages_vec3>(g.vertices.data, g.vertices.count, g.vertices.stride) ||
        !view_ok<uint32_t>(g.indices.data, g.indices.count, g.indices.stride) || g.indices.count % 3 ||
        !view_ok<uint32_t>(g.areas.data, g.areas.count, g.areas.stride) ||
        !view_ok<ages_nav_area_volume>(g.volumes.data, g.volumes.count, g.volumes.stride) ||
        !view_ok<ages_nav_tile_coord>(desc->tiles.data, desc->tiles.count, desc->tiles.stride))
        return AGES_ERR_INVALID_ARG;
    const uint32_t tri_count = uint32_t(g.indices.count / 3);
    if (g.areas.count && g.areas.count != tri_count) return AGES_ERR_INVALID_ARG;
    if (!w->nav) {
        w->nav = create_nav(ctx->host, *w, ctx->space);
        if (!w->nav) return AGES_NAV_ERR_TILE_LIMIT;  // or out of memory; 32-bit poly refs: max_tiles * max_polys_per_tile <= 2^22
    }
    if (ctx->builds.size() >= 64) return AGES_ERR_STATE;
    Build* b = ctx->host.create<Build>(ctx->host);
    if (!b) return AGES_ERR_OUT_OF_MEMORY;
    b->world = desc->world;
    b->settings = w->desc.settings;
    b->metric = metric_of(b->settings, ctx->space);
    ctx->space.to_internal(w->desc.origin, b->origin);
    const SpaceMap& sp = ctx->space;
    bool ok = b->verts.resize(uint32_t(g.vertices.count) * 3) && b->tris.resize(tri_count * 3) &&
              b->areas.resize(tri_count) && b->tiles.resize(uint32_t(desc->tiles.count)) &&
              b->jobs.resize(uint32_t(desc->tiles.count));
    if (ok) {
        for (uint64_t i = 0; i < g.vertices.count; ++i) {
            const ages_vec3 v = view_get<ages_vec3>(g.vertices, i);
            if (!finite(v)) {
                ok = false;
                break;
            }
            sp.to_internal(v, &b->verts[uint32_t(i) * 3]);
        }
    }
    const bool swap = sp.reflects != ((g.flags & AGES_NAV_GEOM_FLIP_WINDING) != 0);
    for (uint32_t t = 0; ok && t < tri_count; ++t) {
        uint32_t idx[3];
        for (uint32_t k = 0; k < 3; ++k) {
            idx[k] = view_get<uint32_t>(g.indices, uint64_t(t) * 3 + k);
            if (idx[k] >= g.vertices.count) ok = false;
        }
        if (!ok) break;
        b->tris[t * 3 + 0] = int(idx[0]);
        b->tris[t * 3 + 1] = int(swap ? idx[2] : idx[1]);
        b->tris[t * 3 + 2] = int(swap ? idx[1] : idx[2]);
        const uint32_t area = g.areas.count ? view_get<uint32_t>(g.areas, t) : AGES_NAV_AREA_DEFAULT;
        if (area >= AGES_NAV_MAX_AREAS) ok = false;
        b->areas[t] = uint8_t(area);
    }
    for (uint64_t i = 0; ok && i < g.volumes.count; ++i) {
        const ages_nav_area_volume v = view_get<ages_nav_area_volume>(g.volumes, i);
        if (v.area >= AGES_NAV_MAX_AREAS || !finite(v.center) || !finite(v.half_extents)) {
            ok = false;
            break;
        }
        // Rotation about up only: take the rotated right and forward axes on the ground plane.
        const ages_vec3 ax = rotate_by(v.rot, sp.right), az = rotate_by(v.rot, sp.forward);
        float x[2] = {dmath::dot(ax, sp.right), dmath::dot(ax, sp.forward)};
        float z[2] = {dmath::dot(az, sp.right), dmath::dot(az, sp.forward)};
        float lx = sqrtf(x[0] * x[0] + x[1] * x[1]), lz = sqrtf(z[0] * z[0] + z[1] * z[1]);
        if (lx < 1e-6f || lz < 1e-6f) continue;
        for (int k = 0; k < 2; ++k) {
            x[k] /= lx;
            z[k] /= lz;
        }
        float c[3];
        sp.to_internal(v.center, c);
        Volume vol;
        const float hx = v.half_extents.x, hz = v.half_extents.z;
        const float sx[4] = {-1, 1, 1, -1}, sz[4] = {-1, -1, 1, 1};
        // Corner order is reversed when the mapping reflects, so the polygon keeps its winding.
        for (int k = 0; k < 4; ++k) {
            vol.poly[k * 3 + 0] = c[0] + sx[k] * hx * x[0] + sz[k] * hz * z[0];
            vol.poly[k * 3 + 1] = c[1];
            vol.poly[k * 3 + 2] = c[2] + sx[k] * hx * x[1] + sz[k] * hz * z[1];
        }
        vol.ymin = c[1] - v.half_extents.y;
        vol.ymax = c[1] + v.half_extents.y;
        vol.area = uint8_t(v.area);
        ok = b->volumes.push(vol);
    }
    for (uint64_t i = 0; ok && i < desc->tiles.count; ++i) b->tiles[uint32_t(i)] = view_get<ages_nav_tile_coord>(desc->tiles, i);
    const uint64_t id = ok ? ctx->builds.alloc() : AGES_NULL_ID;
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->build_data.size() && !ctx->build_data.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->builds.free(id);
        ctx->host.destroy(b);
        return ok ? AGES_ERR_OUT_OF_MEMORY : AGES_ERR_INVALID_ARG;
    }
    ctx->build_data[index] = b;
    out->id = id;
    *out_jobs = b->tiles.size();
    return AGES_OK;
}

ages_result AGES_CALL build_range(ages_plugin_ctx* ctx, ages_nav_build build, uint32_t begin, uint32_t end, uint32_t)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Build* b = find_build(ctx, build);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (begin > end || end > b->jobs.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        Job& job = b->jobs[i];
        dtFree(job.data);
        job = Job();
        if (!tile_job(*b, b->tiles[i], &job)) {
            dtFree(job.data);
            job = Job();
            job.status = 3;
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL build_end(ages_plugin_ctx* ctx, ages_nav_build build, ages_nav_build_result* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    Build* b = find_build(ctx, build);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    World* w = ctx->world(b->world);
    ages_nav_build_result r = {};
    r.size = sizeof(r);
    r.version = AGES_NAV_STRUCT_VERSION;
    if (w && w->nav) {
        dtNavMesh* mesh = w->nav->mesh;
        for (uint32_t i = 0; i < b->jobs.size(); ++i) {
            Job& job = b->jobs[i];
            const ages_nav_tile_coord c = b->tiles[i];
            if (job.status == 1) {
                const dtTileRef old = mesh->getTileRefAt(c.x, c.y, 0);
                unsigned char* data = job.data;
                const int size = job.size;
                if (old) mesh->removeTile(old, nullptr, nullptr);
                job.data = nullptr;  // the mesh owns it from here, or it is freed below
                dtTileRef ref = 0;
                if (dtStatusFailed(mesh->addTile(data, size, DT_TILE_FREE_DATA, 0, &ref))) {
                    dtFree(data);
                    ++r.tiles_failed;
                } else {
                    ++r.tiles_built;
                }
            } else if (job.status == 2) {
                const dtTileRef old = mesh->getTileRefAt(c.x, c.y, 0);
                if (old) mesh->removeTile(old, nullptr, nullptr);
                ++r.tiles_empty;
            } else {
                ++r.tiles_failed;
            }
        }
        // Every moving agent replans; the path they had may cross a changed tile.
        for (uint32_t i = 0; i < w->agents.size(); ++i) {
            Agent& a = w->agent_data[w->agents.index_at(i)];
            if (a.bits & kHasMove) {
                a.bits |= kPathPending;
                ++r.paths_invalidated;
            }
        }
    }
    *out = r;
    release_build(ctx, build);
    return AGES_OK;
}

ages_result AGES_CALL build_cancel(ages_plugin_ctx* ctx, ages_nav_build build)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!find_build(ctx, build)) return AGES_ERR_INVALID_HANDLE;
    release_build(ctx, build);
    return AGES_OK;
}

// ---- queries ---------------------------------------------------------------------
namespace {

dtNavMeshQuery* query_of(const World& w, uint32_t worker)
{
    if (!w.nav) return nullptr;
    return w.nav->query[worker % kMaxQueryWorkers];
}

void extents_of(const World& w, const SpaceMap& sp, float out[3])
{
    const float u = sp.units_per_meter;
    out[0] = out[2] = fmaxf(w.desc.settings.agent_radius_m * 4.0f, 1.0f) * u;
    out[1] = fmaxf(w.desc.settings.agent_height_m * 1.5f, 2.0f) * u;
}

}  // namespace

// Status: 0 failed, 1 complete, 2 partial.
static uint32_t path_core(const World& w, const SpaceMap& sp, uint32_t worker, const ages_vec3& start,
                          const ages_vec3& goal, uint32_t filter_slot, uint32_t allow_partial,
                          ages_nav_path_point* out, uint32_t capacity, int* status)
{
    *status = 0;
    dtNavMeshQuery* q = query_of(w, worker);
    if (!q || capacity < 2 || filter_slot >= AGES_NAV_MAX_FILTERS) return 0;
    AgesFilter filter(&w.filters[filter_slot]);
    float s[3], g[3], ext[3], sp_pt[3], gp_pt[3];
    sp.to_internal(start, s);
    sp.to_internal(goal, g);
    extents_of(w, sp, ext);
    dtPolyRef sref = 0, gref = 0;
    q->findNearestPoly(s, ext, &filter, &sref, sp_pt);
    q->findNearestPoly(g, ext, &filter, &gref, gp_pt);
    if (!sref || !gref) return 0;
    dtPolyRef corridor[256];
    int ncorr = 0;
    q->findPath(sref, gref, sp_pt, gp_pt, &filter, corridor, &ncorr, 256);
    if (ncorr <= 0) return 0;
    const bool partial = corridor[ncorr - 1] != gref;
    if (partial && !allow_partial) return 0;
    float end_pt[3] = {gp_pt[0], gp_pt[1], gp_pt[2]};
    if (partial) q->closestPointOnPoly(corridor[ncorr - 1], gp_pt, end_pt, nullptr);
    float pts[AGES_NAV_MAX_PATH_POINTS * 3];
    unsigned char flags[AGES_NAV_MAX_PATH_POINTS];
    dtPolyRef refs[AGES_NAV_MAX_PATH_POINTS];
    int n = 0;
    const int cap = int(capacity < AGES_NAV_MAX_PATH_POINTS ? capacity : AGES_NAV_MAX_PATH_POINTS);
    q->findStraightPath(sp_pt, end_pt, corridor, ncorr, pts, flags, refs, &n, cap, 0);
    if (n < 2) return 0;
    for (int i = 0; i < n; ++i) {
        out[i].position = sp.to_host(&pts[i * 3]);
        out[i].flags = 0;
        out[i].link.id = AGES_NULL_ID;
    }
    *status = partial ? 2 : 1;
    return uint32_t(n);
}

uint32_t plan_path(const World& w, const SpaceMap& sp, uint32_t worker, const ages_vec3& start, const ages_vec3& goal,
                   uint32_t filter_slot, uint32_t allow_partial, ages_nav_path_point* out, uint32_t capacity)
{
    int status;
    return path_core(w, sp, worker, start, goal, filter_slot, allow_partial, out, capacity, &status);
}

uint32_t wall_edges(const World& w, const SpaceMap& sp, uint32_t worker, const ages_vec3& position,
                    uint32_t filter_slot, float radius, ages_nav_epic_edge* out, uint32_t capacity)
{
    dtNavMeshQuery* q = query_of(w, worker);
    if (!q || !capacity || filter_slot >= AGES_NAV_MAX_FILTERS) return 0;
    AgesFilter filter(&w.filters[filter_slot]);
    float p[3], ext[3], nearest[3];
    sp.to_internal(position, p);
    extents_of(w, sp, ext);
    dtPolyRef ref = 0;
    q->findNearestPoly(p, ext, &filter, &ref, nearest);
    if (!ref) return 0;
    dtPolyRef near_refs[32], parents[32];
    int nn = 0;
    q->findLocalNeighbourhood(ref, nearest, radius, &filter, near_refs, parents, &nn, 32);
    struct Cand {
        float d2;
        float a[3], b[3], inward[3];
    } cand[AGES_NAV_MAX_WALL_EDGES * 4];
    uint32_t count = 0;
    for (int i = 0; i < nn; ++i) {
        float seg[6 * 6];
        int ns = 0;
        q->getPolyWallSegments(near_refs[i], &filter, seg, nullptr, &ns, 6);
        for (int s = 0; s < ns; ++s) {
            const float* a = &seg[s * 6];
            const float* b = a + 3;
            float t;
            const float d2 = dtDistancePtSegSqr2D(nearest, a, b, t);
            if (d2 > radius * radius) continue;
            const float dx = b[0] - a[0], dz = b[2] - a[2];
            const float len = sqrtf(dx * dx + dz * dz);
            if (len < 1e-6f) continue;
            float nx = -dz / len, nz = dx / len;
            const float cx = a[0] + dx * t, cz = a[2] + dz * t;
            if (nx * (nearest[0] - cx) + nz * (nearest[2] - cz) < 0.0f) {
                nx = -nx;
                nz = -nz;
            }
            // Insert sorted by distance, keeping the nearest `capacity`.
            uint32_t at = count;
            while (at > 0 && cand[at - 1].d2 > d2) --at;
            if (at >= capacity) continue;
            const uint32_t last = count < capacity && count < AGES_NAV_MAX_WALL_EDGES * 4 ? count : count - 1;
            if (count < capacity && count < AGES_NAV_MAX_WALL_EDGES * 4) ++count;
            for (uint32_t k = last; k > at; --k) cand[k] = cand[k - 1];
            cand[at].d2 = d2;
            memcpy(cand[at].a, a, sizeof(float) * 3);
            memcpy(cand[at].b, b, sizeof(float) * 3);
            cand[at].inward[0] = nx;
            cand[at].inward[1] = 0.0f;
            cand[at].inward[2] = nz;
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        out[i].start = sp.to_host(cand[i].a);
        out[i].end = sp.to_host(cand[i].b);
        out[i].inward = sp.to_host(cand[i].inward);
    }
    return count;
}

ages_result AGES_CALL query_paths(ages_plugin_ctx* ctx, ages_nav_world world, const ages_nav_path_batch* batch,
                                  uint32_t begin, uint32_t end, uint32_t worker)
{
    if (!ctx || !batch) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const uint64_t n = batch->queries.count;
    if (begin > end || end > n || batch->results.count < n || !n ||
        !view_ok<ages_nav_path_query>(batch->queries.data, n, batch->queries.stride) ||
        !view_ok<ages_nav_path_result>(batch->results.data, n, batch->results.stride) ||
        !view_ok<ages_nav_path_point>(batch->points.data, batch->points.count, batch->points.stride))
        return AGES_ERR_INVALID_ARG;
    const uint32_t k = uint32_t(batch->points.count / n);
    if (k < 2) return AGES_ERR_INVALID_ARG;
    if (!w->nav) return AGES_NAV_ERR_NO_NAVMESH;
    for (uint32_t i = begin; i < end; ++i) {
        const ages_nav_path_query q = view_get<ages_nav_path_query>(batch->queries, i);
        ages_nav_path_point pts[AGES_NAV_MAX_PATH_POINTS];
        int status = 0;
        const uint32_t cap = k < AGES_NAV_MAX_PATH_POINTS ? k : AGES_NAV_MAX_PATH_POINTS;
        const uint32_t cnt = path_core(*w, ctx->space, worker, q.start, q.end, q.filter_slot,
                                       q.flags & AGES_NAV_PATH_ALLOW_PARTIAL, pts, cap, &status);
        ages_nav_path_result r = {};
        r.status = status == 0 ? AGES_NAV_QUERY_FAILED : status == 1 ? AGES_NAV_QUERY_OK : AGES_NAV_QUERY_PARTIAL;
        r.point_count = cnt;
        r.first_point = i * k;
        for (uint32_t j = 0; j < cnt; ++j) {
            view_put(batch->points, uint64_t(i) * k + j, pts[j]);
            if (j) r.length += dmath::length(dmath::sub(pts[j].position, pts[j - 1].position));
        }
        view_put(batch->results, i, r);
    }
    return AGES_OK;
}

ages_result AGES_CALL query_points(ages_plugin_ctx* ctx, ages_nav_world world, const ages_nav_batch* batch,
                                   uint32_t begin, uint32_t end, uint32_t worker)
{
    if (!ctx || !batch) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const uint64_t n = batch->queries.count;
    if (begin > end || end > n || batch->results.count < n ||
        !view_ok<ages_nav_point_query>(batch->queries.data, n, batch->queries.stride) ||
        !view_ok<ages_nav_point_result>(batch->results.data, n, batch->results.stride))
        return AGES_ERR_INVALID_ARG;
    if (!w->nav) return AGES_NAV_ERR_NO_NAVMESH;
    dtNavMeshQuery* nq = query_of(*w, worker);
    for (uint32_t i = begin; i < end; ++i) {
        const ages_nav_point_query q = view_get<ages_nav_point_query>(batch->queries, i);
        ages_nav_point_result r = {};
        r.status = AGES_NAV_QUERY_FAILED;
        if (q.filter_slot < AGES_NAV_MAX_FILTERS && finite(q.position) && finite(q.extents)) {
            AgesFilter filter(&w->filters[q.filter_slot]);
            float c[3], e[3], out[3];
            ctx->space.to_internal(q.position, c);
            ctx->space.to_internal(q.extents, e);
            e[0] = fabsf(e[0]);
            e[1] = fabsf(e[1]);
            e[2] = fabsf(e[2]);
            dtPolyRef ref = 0;
            nq->findNearestPoly(c, e, &filter, &ref, out);
            // Detour matches polygons whose bounds touch the box; the point itself must be inside it.
            if (ref && fabsf(out[0] - c[0]) <= e[0] && fabsf(out[1] - c[1]) <= e[1] && fabsf(out[2] - c[2]) <= e[2]) {
                r.status = AGES_NAV_QUERY_OK;
                r.position = ctx->space.to_host(out);
                r.poly = ref;
            }
        }
        view_put(batch->results, i, r);
    }
    return AGES_OK;
}

ages_result AGES_CALL query_rays(ages_plugin_ctx* ctx, ages_nav_world world, const ages_nav_batch* batch,
                                 uint32_t begin, uint32_t end, uint32_t worker)
{
    if (!ctx || !batch) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const uint64_t n = batch->queries.count;
    if (begin > end || end > n || batch->results.count < n ||
        !view_ok<ages_nav_ray_query>(batch->queries.data, n, batch->queries.stride) ||
        !view_ok<ages_nav_ray_result>(batch->results.data, n, batch->results.stride))
        return AGES_ERR_INVALID_ARG;
    if (!w->nav) return AGES_NAV_ERR_NO_NAVMESH;
    dtNavMeshQuery* nq = query_of(*w, worker);
    for (uint32_t i = begin; i < end; ++i) {
        const ages_nav_ray_query q = view_get<ages_nav_ray_query>(batch->queries, i);
        ages_nav_ray_result r = {};
        r.status = AGES_NAV_QUERY_FAILED;
        r.position = q.start;
        if (q.filter_slot < AGES_NAV_MAX_FILTERS && finite(q.start) && finite(q.end)) {
            AgesFilter filter(&w->filters[q.filter_slot]);
            float s[3], e[3], ext[3], sp_pt[3], normal[3] = {0, 0, 0}, t = 0;
            ctx->space.to_internal(q.start, s);
            ctx->space.to_internal(q.end, e);
            extents_of(*w, ctx->space, ext);
            dtPolyRef ref = 0, visited[64];
            int nv = 0;
            nq->findNearestPoly(s, ext, &filter, &ref, sp_pt);
            if (ref && !dtStatusFailed(nq->raycast(ref, sp_pt, e, &filter, &t, normal, visited, &nv, 64))) {
                r.status = AGES_NAV_QUERY_OK;
                if (t >= 1.0f || t == FLT_MAX) {
                    r.t = 1.0f;
                    r.position = q.end;
                } else {
                    r.t = t;
                    float hit[3] = {sp_pt[0] + (e[0] - sp_pt[0]) * t, sp_pt[1] + (e[1] - sp_pt[1]) * t,
                                    sp_pt[2] + (e[2] - sp_pt[2]) * t};
                    r.position = ctx->space.to_host(hit);
                    r.normal = ctx->space.to_host(normal);
                }
            }
        }
        view_put(batch->results, i, r);
    }
    return AGES_OK;
}

// ---- tile reads ---------------------------------------------------------------------
ages_result AGES_CALL tiles_in_bounds(ages_plugin_ctx* ctx, ages_nav_world world, const ages_vec3* mn,
                                      const ages_vec3* mx, ages_view out, uint32_t* out_count)
{
    if (!ctx || !mn || !mx || !out_count || !view_ok<ages_nav_tile_coord>(out.data, out.count, out.stride))
        return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const SpaceMap& sp = ctx->space;
    const Metric m = metric_of(w->desc.settings, sp);
    float org[3], a[3], b[3];
    sp.to_internal(w->desc.origin, org);
    sp.to_internal(*mn, a);
    sp.to_internal(*mx, b);
    const int x0 = int(floorf((fminf(a[0], b[0]) - org[0]) / m.tile)), x1 = int(floorf((fmaxf(a[0], b[0]) - org[0]) / m.tile));
    const int y0 = int(floorf((fminf(a[2], b[2]) - org[2]) / m.tile)), y1 = int(floorf((fmaxf(a[2], b[2]) - org[2]) / m.tile));
    uint64_t total = 0;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            if (total < out.count) {
                const ages_nav_tile_coord c = {x, y, 0, 0};
                view_put(out, total, c);
            }
            ++total;
        }
    *out_count = uint32_t(total);
    return total > out.count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL tiles_read(ages_plugin_ctx* ctx, ages_nav_world world, uint32_t first, ages_view out,
                                 uint32_t* out_count)
{
    if (!ctx || !out_count || !view_ok<ages_nav_tile_info>(out.data, out.count, out.stride)) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    *out_count = 0;
    if (!w->nav) return AGES_OK;
    const dtNavMesh* mesh = w->nav->mesh;
    uint32_t seen = 0, written = 0;
    for (int i = 0; i < mesh->getMaxTiles(); ++i) {
        const dtMeshTile* t = mesh->getTile(i);
        if (!t || !t->header) continue;
        if (seen++ < first) continue;
        if (written < out.count) {
            ages_nav_tile_info info = {};
            info.coord = {t->header->x, t->header->y, t->header->layer, 0};
            info.poly_count = uint32_t(t->header->polyCount);
            info.vert_count = uint32_t(t->header->vertCount);
            info.flags = AGES_NAV_TILE_DYNAMIC;
            info.data_bytes = uint64_t(t->dataSize);
            info.bounds_min = ctx->space.to_host(t->header->bmin);
            info.bounds_max = ctx->space.to_host(t->header->bmax);
            view_put(out, written, info);
        }
        ++written;
    }
    *out_count = written;
    return AGES_OK;
}

ages_result AGES_CALL tile_read_mesh(ages_plugin_ctx* ctx, ages_nav_world world, const ages_nav_tile_coord* coord,
                                     ages_view out_v, ages_view out_t, uint32_t* out_vc, uint32_t* out_tc)
{
    if (!ctx || !coord || !out_vc || !out_tc || !view_ok<ages_vec3>(out_v.data, out_v.count, out_v.stride) ||
        !view_ok<ages_nav_triangle>(out_t.data, out_t.count, out_t.stride))
        return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    *out_vc = *out_tc = 0;
    if (!w->nav) return AGES_ERR_NOT_FOUND;
    const dtMeshTile* t = w->nav->mesh->getTileAt(coord->x, coord->y, coord->layer);
    if (!t || !t->header) return AGES_ERR_NOT_FOUND;
    uint32_t tris = 0;
    for (int i = 0; i < t->header->polyCount; ++i) tris += t->polys[i].vertCount >= 3 ? t->polys[i].vertCount - 2 : 0;
    *out_vc = uint32_t(t->header->vertCount);
    *out_tc = tris;
    if (out_v.count < *out_vc || out_t.count < tris) return AGES_ERR_BUFFER_TOO_SMALL;
    for (int i = 0; i < t->header->vertCount; ++i) view_put(out_v, uint64_t(i), ctx->space.to_host(&t->verts[i * 3]));
    uint64_t at = 0;
    for (int i = 0; i < t->header->polyCount; ++i) {
        const dtPoly& p = t->polys[i];
        for (int k = 2; k < p.vertCount; ++k) {
            const ages_nav_triangle tri = {p.verts[0], p.verts[k - 1], p.verts[k], p.getArea()};
            view_put(out_t, at++, tri);
        }
    }
    return AGES_OK;
}

}  // namespace nav
}  // namespace ages
