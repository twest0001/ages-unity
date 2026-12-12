// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Builder sessions: the source mesh, fracture, clustering and edits.
#include <string.h>

#include "ages/core/rng.hpp"
#include "ages/epic/ages_destruct_epic.h"
#include "builder_internal.hpp"
#include "context.hpp"

namespace ages::destruct {

using namespace build;

namespace {

constexpr uint32_t kMaxCells = 4096;

bool finite(double v) { return __builtin_isfinite(v); }
bool finite3(const D3& v) { return finite(v.x) && finite(v.y) && finite(v.z); } // AGES-AXIS-OK: validation

template <class T>
T read(const ages_cview& view, uint64_t i)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(view.data) + i * view.stride, sizeof(T));
    return v;
}
bool view_ok(const ages_cview& v, uint32_t element) { return !v.count || (v.data && v.stride >= element); }

struct Bounds {
    D3 lo, hi;
};

Bounds bounds_of(const Piece& p)
{
    Bounds b{p.verts[0].p, p.verts[0].p};
    for (const Vtx& v : p.verts) {
        b.lo = {v.p.x < b.lo.x ? v.p.x : b.lo.x, v.p.y < b.lo.y ? v.p.y : b.lo.y, v.p.z < b.lo.z ? v.p.z : b.lo.z}; // AGES-AXIS-OK: bounds
        b.hi = {v.p.x > b.hi.x ? v.p.x : b.hi.x, v.p.y > b.hi.y ? v.p.y : b.hi.y, v.p.z > b.hi.z ? v.p.z : b.hi.z}; // AGES-AXIS-OK: bounds
    }
    return b;
}

bool clip_in_place(const Builder& b, Piece* piece, D3 n, double d, const CutStyle& style, Piece* scratch)
{
    if (piece->verts.empty()) return true;
    return clip(b, *piece, n, d, style, scratch) && copy_piece(*scratch, piece);
}

// A growing list of pieces, stored in one pair of arrays.
struct PieceList {
    explicit PieceList(Host h) : all(h), ranges(h) {}
    Piece all;
    struct Range {
        uint32_t first, count;       // polys
    };
    Array<Range> ranges;

    bool push(const Piece& p)
    {
        const uint32_t vertex_base = all.verts.size(), poly_base = all.polys.size();
        if (!all.verts.append(p.verts.data(), p.verts.size())) return false;
        for (Poly poly : p.polys) {
            poly.first += vertex_base;
            if (!all.polys.push(poly)) return false;
        }
        return ranges.push(Range{poly_base, p.polys.size()});
    }
    bool get(uint32_t i, Piece* out) const
    {
        out->verts.clear();
        out->polys.clear();
        for (uint32_t k = 0; k < ranges[i].count; ++k) {
            Poly poly = all.polys[ranges[i].first + k];
            const uint32_t first = out->verts.size();
            if (!out->verts.append(all.verts.data() + poly.first, poly.count)) return false;
            poly.first = first;
            if (!out->polys.push(poly)) return false;
        }
        return true;
    }
};

bool node_piece(const Builder& b, uint32_t node, Piece* out)
{
    out->verts.clear();
    out->polys.clear();
    const Node& n = b.nodes[node];
    for (uint32_t k = 0; k < n.poly_count; ++k) {
        Poly poly = b.polys[n.poly_first + k];
        const uint32_t first = out->verts.size();
        if (!out->verts.append(b.verts.data() + poly.first, poly.count)) return false;
        poly.first = first;
        if (!out->polys.push(poly)) return false;
    }
    return true;
}

uint32_t append_node(Builder& b, uint32_t parent)
{
    const uint32_t id = b.nodes.size();
    const uint32_t level = parent == kNone ? 0 : b.nodes[parent].level + 1;
    if (!b.nodes.push(Node{parent, kNone, kNone, kNone, level, 0, 0, 0, 0})) return kNone;
    if (parent != kNone) {
        if (b.nodes[parent].first_child == kNone) b.nodes[parent].first_child = id;
        else b.nodes[b.nodes[parent].last_child].next_sibling = id;
        b.nodes[parent].last_child = id;
    }
    return id;
}

bool set_geometry(Builder& b, uint32_t node, const Piece& p)
{
    const uint32_t vertex_base = b.verts.size(), poly_base = b.polys.size();
    if (!b.verts.append(p.verts.data(), p.verts.size())) return false;
    for (Poly poly : p.polys) {
        poly.first += vertex_base;
        if (!b.polys.push(poly)) return false;
    }
    b.nodes[node].poly_first = poly_base;
    b.nodes[node].poly_count = p.polys.size();
    b.nodes[node].concave = convex(b, p) ? 0u : 1u;
    return true;
}

// Splits every piece of `in` into its solids (a cut through a concave piece can
// leave several), appending them to `out`.
ages_result split_islands(const Builder& b, const PieceList& in, PieceList* out)
{
    Piece piece(b.host), part(b.host);
    Array<uint32_t> group(b.host);
    for (uint32_t i = 0; i < in.ranges.size(); ++i) {
        if (!in.get(i, &piece)) return AGES_ERR_OUT_OF_MEMORY;
        uint32_t count = 0;
        const ages_result r = islands(b, piece, &group, &count);
        if (r != AGES_OK) return r;
        if (count == 1) {
            bool all = true;
            for (uint32_t g : group) all = all && g == 0;
            if (all) {
                if (!out->push(piece)) return AGES_ERR_OUT_OF_MEMORY;
                continue;
            }
        }
        for (uint32_t s = 0; s < count; ++s) {
            part.verts.clear();
            part.polys.clear();
            for (uint32_t k = 0; k < piece.polys.size(); ++k) {
                if (group[k] != s) continue;
                Poly poly = piece.polys[k];
                const uint32_t first = part.verts.size();
                if (!part.verts.append(piece.verts.data() + poly.first, poly.count)) return AGES_ERR_OUT_OF_MEMORY;
                poly.first = first;
                if (!part.polys.push(poly)) return AGES_ERR_OUT_OF_MEMORY;
            }
            if (!part.polys.empty() && !out->push(part)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return AGES_OK;
}

// The deepest-reaching face plane of a concave piece: the face whose plane has
// the most of the piece outside it, weighted by the face's area. False if none
// reaches past `tolerance` (the piece is convex).
bool split_plane(const Builder& b, const Piece& p, double tolerance, D3* out_n, double* out_d)
{
    double best = 0.0;
    for (const Poly& poly : p.polys) {
        D3 face{0, 0, 0};
        for (uint32_t i = 0; i < poly.count; ++i)
            face = add(face, cross(p.verts[poly.first + i].p, p.verts[poly.first + (i + 1) % poly.count].p));
        const double area = 0.5 * length(face);
        if (!(area > 0.0)) continue;
        const D3 n = mul(normalize(face), b.orientation);
        const double d = dot(n, p.verts[poly.first].p);
        double reach = 0.0;
        for (const Vtx& v : p.verts) {
            const double o = dot(n, v.p) - d;
            if (o > reach) reach = o;
        }
        if (!(reach > tolerance)) continue;
        const double score = reach * __builtin_sqrt(area);
        if (score > best) {
            best = score;
            *out_n = n;
            *out_d = d;
        }
    }
    return best > 0.0;
}

double piece_volume(const Builder& b, const Piece& p)
{
    const Moments m = moments(b, p.verts.data(), p.polys.data(), p.polys.size());
    return m.volume > 0.0 ? m.volume : 0.0;
}

ages_result split_convex(const Builder& b, const Piece& source, uint32_t max_parts, Array<D3>* points, Array<uint32_t>* counts)
{
    points->clear();
    counts->clear();
    if (source.verts.empty() || max_parts < 2) return AGES_OK;
    D3 lo = source.verts[0].p, hi = lo;
    for (const Vtx& v : source.verts) {
        lo = {v.p.x < lo.x ? v.p.x : lo.x, v.p.y < lo.y ? v.p.y : lo.y, v.p.z < lo.z ? v.p.z : lo.z}; // AGES-AXIS-OK: bounds
        hi = {v.p.x > hi.x ? v.p.x : hi.x, v.p.y > hi.y ? v.p.y : hi.y, v.p.z > hi.z ? v.p.z : hi.z}; // AGES-AXIS-OK: bounds
    }
    const double size = length(sub(hi, lo));
    const double tolerance = 1e-3 * size;        // a concavity smaller than this is not worth a part
    const double total = piece_volume(b, source);
    const CutStyle style{0u, 1.0};

    PieceList done(b.host), work(b.host), halves(b.host), solids(b.host);
    if (!work.push(source)) return AGES_ERR_OUT_OF_MEMORY;
    Piece piece(b.host), side(b.host);
    // Breadth-first: split every concave part once per round, while the count allows.
    for (int round = 0; round < 8 && !work.ranges.empty(); ++round) {
        PieceList next(b.host);
        for (uint32_t i = 0; i < work.ranges.size(); ++i) {
            if (!work.get(i, &piece)) return AGES_ERR_OUT_OF_MEMORY;
            const uint32_t have = done.ranges.size() + next.ranges.size() + (work.ranges.size() - i);
            D3 n{0, 0, 0};
            double d = 0.0;
            if (have >= max_parts || !split_plane(b, piece, tolerance, &n, &d)) {
                if (!done.push(piece)) return AGES_ERR_OUT_OF_MEMORY;
                continue;
            }
            halves.ranges.clear();
            halves.all.verts.clear();
            halves.all.polys.clear();
            if (!clip(b, piece, n, d, style, &side)) return AGES_ERR_OUT_OF_MEMORY;
            if (!side.polys.empty() && !halves.push(side)) return AGES_ERR_OUT_OF_MEMORY;
            if (!clip(b, piece, mul(n, -1.0), -d, style, &side)) return AGES_ERR_OUT_OF_MEMORY;
            if (!side.polys.empty() && !halves.push(side)) return AGES_ERR_OUT_OF_MEMORY;
            solids.ranges.clear();
            solids.all.verts.clear();
            solids.all.polys.clear();
            const ages_result r = split_islands(b, halves, &solids);
            if (r != AGES_OK) return r;
            uint32_t kept = 0;
            for (uint32_t s = 0; s < solids.ranges.size(); ++s) {
                if (!solids.get(s, &side)) return AGES_ERR_OUT_OF_MEMORY;
                if (!(piece_volume(b, side) > 1e-6 * total)) continue;   // slivers add nothing
                ++kept;
            }
            if (kept < 2 || have - 1 + kept > max_parts) {
                if (!done.push(piece)) return AGES_ERR_OUT_OF_MEMORY;  // the cut did not help or does not fit
                continue;
            }
            for (uint32_t s = 0; s < solids.ranges.size(); ++s) {
                if (!solids.get(s, &side)) return AGES_ERR_OUT_OF_MEMORY;
                if (!(piece_volume(b, side) > 1e-6 * total)) continue;
                if (!next.push(side)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        work.ranges.swap(next.ranges);
        work.all.verts.swap(next.all.verts);
        work.all.polys.swap(next.all.polys);
    }
    for (uint32_t i = 0; i < work.ranges.size(); ++i) {
        if (!work.get(i, &piece) || !done.push(piece)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (done.ranges.size() < 2) return AGES_OK;
    for (uint32_t i = 0; i < done.ranges.size(); ++i) {
        if (!done.get(i, &piece)) return AGES_ERR_OUT_OF_MEMORY;
        for (const Vtx& v : piece.verts)
            if (!points->push(v.p)) return AGES_ERR_OUT_OF_MEMORY;
        if (!counts->push(piece.verts.size())) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

D3 random_in(Rng& rng, const Bounds& box)
{
    const double a = rng.next_float(), c = rng.next_float(), d = rng.next_float();
    return {box.lo.x + (box.hi.x - box.lo.x) * a, box.lo.y + (box.hi.y - box.lo.y) * c, box.lo.z + (box.hi.z - box.lo.z) * d}; // AGES-AXIS-OK: bounds
}

D3 random_in_ball(Rng& rng)
{
    const Bounds box{{-1, -1, -1}, {1, 1, 1}};
    for (int tries = 0; tries < 64; ++tries) {
        const D3 p = random_in(rng, box);
        if (dot(p, p) <= 1.0) return p;
    }
    return {0.0, 0.0, 0.0};
}

bool make_sites(const ages_destruct_fracture_desc& d, const Bounds& box, Rng& rng, Array<D3>* sites)
{
    sites->clear();
    if (d.method == AGES_DESTRUCT_FRACTURE_CLUSTERED) {
        for (uint32_t c = 0; c < d.cluster_count && sites->size() < 1024; ++c) {
            const D3 centre = random_in(rng, box);
            for (uint32_t i = 0; i < d.site_count && sites->size() < 1024; ++i)
                if (!sites->push(add(centre, mul(random_in_ball(rng), d.cluster_radius)))) return false;
        }
        return true;
    }
    if (d.method == AGES_DESTRUCT_FRACTURE_RADIAL) {
        const uint32_t n = d.radial_steps * d.angular_steps; // bounded by desc_ok
        ages_vec3 at[1024];
        float angle_offsets[1024];
        epic::radial_sites(d.center, d.axis, d.radius, d.radial_steps, d.angular_steps, d.jitter, rng, at, angle_offsets);
        for (uint32_t i = 0; i < n; ++i)
            if (!sites->push(d3(at[i]))) return false;
        return true;
    }
    if (d.sites.count) {
        for (uint64_t i = 0; i < d.sites.count && i < 1024; ++i)
            if (!sites->push(d3(read<ages_vec3>(d.sites, i)))) return false;
        return true;
    }
    for (uint32_t i = 0; i < d.site_count; ++i)
        if (!sites->push(random_in(rng, box))) return false;
    return true;
}

// Voronoi: the source clipped by the bisector with every other site, nearest
// first. Both sides of a bisector build it from the same ordered pair.
bool voronoi(const Builder& b, const Piece& source, const Array<D3>& sites, const CutStyle& style, PieceList* out)
{
    Piece piece(b.host), scratch(b.host);
    struct Near {
        double distance;
        uint32_t index;
    };
    Array<Near> order(b.host);
    for (uint32_t i = 0; i < sites.size(); ++i) {
        order.clear();
        for (uint32_t j = 0; j < sites.size(); ++j)
            if (j != i && !order.push(Near{length(sub(sites[j], sites[i])), j})) return false;
        sort(order.data(), order.size(), [](const Near& x, const Near& y) {
            return x.distance < y.distance || (x.distance == y.distance && x.index < y.index);
        });
        if (!copy_piece(source, &piece)) return false;
        for (const Near& near : order) {
            if (piece.verts.empty()) break;
            if (near.distance <= b.tolerance) { // coincident sites: only the first keeps the cell
                if (near.index < i) {
                    piece.verts.clear();
                    piece.polys.clear();
                }
                continue;
            }
            double reach = 0.0;
            for (const Vtx& v : piece.verts) {
                const double r = length(sub(v.p, sites[i]));
                if (r > reach) reach = r;
            }
            if (near.distance * 0.5 > reach) break;
            const D3 lo = sites[i < near.index ? i : near.index], hi = sites[i < near.index ? near.index : i];
            D3 n = normalize(sub(hi, lo));
            double d = dot(n, mul(add(lo, hi), 0.5));
            if (i > near.index) {
                n = mul(n, -1.0);
                d = -d;
            }
            if (!clip_in_place(b, &piece, n, d, style, &scratch)) return false;
        }
        if (!piece.verts.empty() && !out->push(piece)) return false;
    }
    return true;
}

// The part of `source` inside a box given by three unit axes and ranges on them.
bool box_cell(const Builder& b, const Piece& source, const D3 axes[3], const double lo[3], const double hi[3],
              const CutStyle& style, Piece* piece, Piece* scratch, PieceList* out)
{
    if (!copy_piece(source, piece)) return false;
    for (int k = 0; k < 3; ++k) {
        if (!clip_in_place(b, piece, axes[k], hi[k], style, scratch)) return false;
        if (!clip_in_place(b, piece, mul(axes[k], -1.0), -lo[k], style, scratch)) return false;
    }
    return piece->verts.empty() || out->push(*piece);
}

// Bricks or a jittered grid, in the frame `axes`. Too many cells: ERR_TOO_MANY.
ages_result grid(const Builder& b, const Piece& source, const ages_destruct_fracture_desc& d, Rng& rng, const CutStyle& style,
                 PieceList* out)
{
    const bool brick = d.method == AGES_DESTRUCT_FRACTURE_BRICK;
    D3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; // AGES-AXIS-OK: bounds axes
    if (brick) {
        const ages_quat q = d.brick_rotation;
        const double x = q.x, y = q.y, z = q.z, w = q.w; // AGES-AXIS-OK: quaternion
        const double l = x * x + y * y + z * z + w * w;
        if (!finite(l) || l <= 0.0) return AGES_ERR_INVALID_ARG;
        const double s = 2.0 / l;
        axes[0] = {1 - s * (y * y + z * z), s * (x * y + w * z), s * (x * z - w * y)}; // AGES-AXIS-OK: rotation columns
        axes[1] = {s * (x * y - w * z), 1 - s * (x * x + z * z), s * (y * z + w * x)}; // AGES-AXIS-OK: rotation columns
        axes[2] = {s * (x * z + w * y), s * (y * z - w * x), 1 - s * (x * x + y * y)}; // AGES-AXIS-OK: rotation columns
    }
    double lo[3], hi[3];
    for (int k = 0; k < 3; ++k) {
        lo[k] = hi[k] = dot(source.verts[0].p, axes[k]);
        for (const Vtx& v : source.verts) {
            const double t = dot(v.p, axes[k]);
            if (t < lo[k]) lo[k] = t;
            if (t > hi[k]) hi[k] = t;
        }
    }
    double size[3];
    uint32_t count[3];
    const double brick_size[3] = {d.brick_size.x, d.brick_size.y, d.brick_size.z}; // AGES-AXIS-OK: brick frame
    uint64_t total = 1;
    for (int k = 0; k < 3; ++k) {
        const double extent = hi[k] - lo[k];
        if (brick) {
            if (!(brick_size[k] > b.tolerance)) return AGES_ERR_INVALID_ARG;
            const double c = __builtin_ceil(extent / brick_size[k] - 1e-6);
            if (!(c < double(kMaxCells))) return AGES_DESTRUCT_ERR_TOO_MANY;
            count[k] = c < 1.0 ? 1u : uint32_t(c);
            size[k] = brick_size[k];
        } else {
            if (d.slices[k] >= kMaxCells) return AGES_DESTRUCT_ERR_TOO_MANY;
            count[k] = d.slices[k] + 1;
            size[k] = extent / double(count[k]);
        }
        total *= count[k] + (brick && k == 0 ? 1u : 0u);
        if (total > kMaxCells) return AGES_DESTRUCT_ERR_TOO_MANY;
    }
    // Slice positions, jittered by up to 0.4 of a slice so they stay ordered.
    Array<double> cuts[3];
    for (int k = 0; k < 3; ++k) {
        cuts[k].init(b.host);
        const uint32_t n = count[k] + (brick && k == 0 ? 1u : 0u);
        // Stretcher bond shifts every second course by half a brick.
        for (uint32_t i = 0; i <= n; ++i) {
            double t = lo[k] + size[k] * double(i);
            if (!brick) {
                if (i == n) t = hi[k];
                else if (i) t += (double(rng.next_float()) - 0.5) * 0.8 * double(d.jitter) * size[k];
            }
            if (!cuts[k].push(t)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    Piece piece(b.host), scratch(b.host);
    for (uint32_t k = 0; k < count[2]; ++k) {
        for (uint32_t j = 0; j < count[1]; ++j) {
            const bool shifted = brick && d.brick_bond == AGES_DESTRUCT_BOND_STRETCHER && (j & 1u);
            const uint32_t columns = count[0] + (shifted ? 1u : 0u);
            for (uint32_t i = 0; i < columns; ++i) {
                const double shift = shifted ? -0.5 * size[0] : 0.0;
                const double cell_lo[3] = {cuts[0][i] + shift, cuts[1][j], cuts[2][k]};
                const double cell_hi[3] = {cuts[0][i + 1] + shift, cuts[1][j + 1], cuts[2][k + 1]};
                if (!box_cell(b, source, axes, cell_lo, cell_hi, style, &piece, &scratch, out)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
    }
    return AGES_OK;
}

// Successive splits by the given planes, or by random ones.
ages_result planes(const Builder& b, const Piece& source, const ages_destruct_fracture_desc& d, Rng& rng, const CutStyle& style,
                   PieceList* out)
{
    PieceList current(b.host), next(b.host);
    if (!current.push(source)) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t count = d.planes.count ? d.planes.count : d.site_count;
    const Bounds box = bounds_of(source);
    Piece piece(b.host), side(b.host);
    for (uint64_t p = 0; p < count && p < 1024; ++p) {
        D3 point, n;
        if (d.planes.count) {
            const ages_destruct_plane plane = read<ages_destruct_plane>(d.planes, p);
            point = d3(plane.point);
            n = normalize(d3(plane.normal));
        } else {
            point = random_in(rng, box);
            n = normalize(random_in_ball(rng));
        }
        if (!finite3(point) || !finite3(n) || dot(n, n) <= 0.0) return AGES_ERR_INVALID_ARG;
        next.all.verts.clear();
        next.all.polys.clear();
        next.ranges.clear();
        for (uint32_t i = 0; i < current.ranges.size(); ++i) {
            if (!current.get(i, &piece)) return AGES_ERR_OUT_OF_MEMORY;
            for (int s = 0; s < 2; ++s) {
                const double sign = s ? -1.0 : 1.0;
                if (!clip(b, piece, mul(n, sign), sign * dot(n, point), style, &side)) return AGES_ERR_OUT_OF_MEMORY;
                if (!side.verts.empty() && !next.push(side)) return AGES_ERR_OUT_OF_MEMORY;
            }
            if (next.ranges.size() > kMaxCells) return AGES_DESTRUCT_ERR_TOO_MANY;
        }
        current.all.verts.swap(next.all.verts);
        current.all.polys.swap(next.all.polys);
        current.ranges.swap(next.ranges);
    }
    for (uint32_t i = 0; i < current.ranges.size(); ++i)
        if (!current.get(i, &piece) || !out->push(piece)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

bool desc_ok(const ages_destruct_fracture_desc* d)
{
    if (!d || d->size != sizeof(*d) || d->version != AGES_DESTRUCT_FRACTURE_DESC_VERSION || d->flags) return false;
    if (!view_ok(d->targets, sizeof(uint32_t)) || !view_ok(d->sites, sizeof(ages_vec3)) ||
        !view_ok(d->planes, sizeof(ages_destruct_plane)))
        return false;
    if (!(d->jitter >= 0.0f && d->jitter <= 1.0f) || !(d->interior_uv_scale >= 0.0f) || !(d->min_piece_volume >= 0.0f) ||
        !(d->cluster_radius >= 0.0f))
        return false;
    switch (d->method) {
    case AGES_DESTRUCT_FRACTURE_VORONOI: return d->sites.count >= 2 || (d->site_count >= 2 && d->site_count <= 1024);
    case AGES_DESTRUCT_FRACTURE_CLUSTERED: return d->cluster_count >= 1 && d->site_count >= 1 && d->site_count <= 1024;
    case AGES_DESTRUCT_FRACTURE_PLANES: return d->planes.count || (d->site_count >= 1 && d->site_count <= 1024);
    case AGES_DESTRUCT_FRACTURE_BRICK:
    case AGES_DESTRUCT_FRACTURE_SLICES: return true;
    case AGES_DESTRUCT_FRACTURE_RADIAL: {
        const uint64_t n = uint64_t(d->radial_steps) * d->angular_steps;
        const D3 axis = d3(d->axis);
        return n >= 2 && n <= 1024 && d->radius > 0.0f && finite(d->radius) && finite3(axis) && finite3(d3(d->center)) &&
               dot(axis, axis) > 0.0;
    }
    default: return false;
    }
}

// BFS indices -> builder node ids, rejecting out-of-range ones.
ages_result targets_of(const Builder& b, const ages_cview& view, bool leaves_by_default, Array<uint32_t>* out)
{
    Array<uint32_t> order(b.host);
    if (!breadth_first(b, &order)) return AGES_ERR_OUT_OF_MEMORY;
    if (!view.count) {
        for (uint32_t id : order) {
            const bool wanted = leaves_by_default ? b.nodes[id].first_child == kNone : id == 0;
            if (wanted && !out->push(id)) return AGES_ERR_OUT_OF_MEMORY;
        }
        return AGES_OK;
    }
    for (uint64_t i = 0; i < view.count; ++i) {
        const uint32_t index = read<uint32_t>(view, i);
        if (index >= order.size()) return AGES_ERR_INVALID_ARG;
        bool seen = false;
        for (uint32_t id : *out)
            if (id == order[index]) seen = true;
        if (!seen && !out->push(order[index])) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

// Validates the source mesh (closed) and makes the root piece. A mesh made of
// several solids (a post with a box on it, a trunk and a crown) becomes a
// compound: the root is a cluster and each solid one part under it, so a recipe
// step can target each part.
ages_result import_mesh(Builder& b, const ages_destruct_mesh_desc& m)
{
    const uint64_t nv = m.positions.count, ni = m.indices.count;
    if (nv < 4 || nv > 200000 || ni < 12 || ni % 3 || ni > 600000) return AGES_ERR_INVALID_ARG;
    if (!view_ok(m.positions, sizeof(ages_vec3)) || !view_ok(m.indices, sizeof(uint32_t)) ||
        !view_ok(m.normals, sizeof(ages_vec3)) || !view_ok(m.uvs, 2 * sizeof(float)) || !view_ok(m.materials, sizeof(uint16_t)))
        return AGES_ERR_INVALID_ARG;
    if ((m.normals.count && m.normals.count != nv) || (m.uvs.count && m.uvs.count != nv) ||
        (m.materials.count && m.materials.count != ni / 3))
        return AGES_ERR_INVALID_ARG;

    Array<D3> p(b.host);
    if (!p.resize(uint32_t(nv))) return AGES_ERR_OUT_OF_MEMORY;
    D3 lo{0, 0, 0}, hi{0, 0, 0};
    for (uint32_t i = 0; i < nv; ++i) {
        p[i] = d3(read<ages_vec3>(m.positions, i));
        if (!finite3(p[i])) return AGES_ERR_INVALID_ARG;
        if (!i) lo = hi = p[i];
        lo = {p[i].x < lo.x ? p[i].x : lo.x, p[i].y < lo.y ? p[i].y : lo.y, p[i].z < lo.z ? p[i].z : lo.z}; // AGES-AXIS-OK: bounds
        hi = {p[i].x > hi.x ? p[i].x : hi.x, p[i].y > hi.y ? p[i].y : hi.y, p[i].z > hi.z ? p[i].z : hi.z}; // AGES-AXIS-OK: bounds
    }
    const double diagonal = length(sub(hi, lo));
    if (!(diagonal > 0.0)) return AGES_ERR_INVALID_ARG;
    b.origin = mul(add(lo, hi), 0.5);
    b.tolerance = 1e-6 * diagonal;

    // Weld by position (sorted along one axis), so seams don't open the surface.
    Array<uint32_t> order(b.host), welded(b.host);
    if (!order.resize(uint32_t(nv)) || !welded.resize(uint32_t(nv))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < nv; ++i) order[i] = i;
    sort(order.data(), order.size(), [&](uint32_t a, uint32_t c) { return p[a].x < p[c].x || (p[a].x == p[c].x && a < c); }); // AGES-AXIS-OK: sweep
    const double weld = 10.0 * b.tolerance;
    for (uint32_t i = 0; i < nv; ++i) {
        const uint32_t v = order[i];
        welded[v] = v;
        for (uint32_t k = i; k-- > 0;) {
            const uint32_t o = order[k];
            if (p[v].x - p[o].x > weld) break; // AGES-AXIS-OK: sweep
            if (length(sub(p[v], p[o])) <= weld) {
                welded[v] = welded[o];
                break;
            }
        }
    }

    const uint32_t triangles = uint32_t(ni / 3);
    Array<uint64_t> edges(b.host);
    double volume = 0.0;
    Array<uint32_t> idx(b.host);
    if (!idx.resize(uint32_t(ni))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ni; ++i) {
        idx[i] = read<uint32_t>(m.indices, i);
        if (idx[i] >= nv) return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t t = 0; t < triangles; ++t) {
        const uint32_t a = welded[idx[3 * t]], c = welded[idx[3 * t + 1]], e = welded[idx[3 * t + 2]];
        if (a == c || c == e || e == a) continue;
        const uint32_t corner[3] = {a, c, e};
        for (int k = 0; k < 3; ++k)
            if (!edges.push((uint64_t(corner[k]) << 32) | corner[(k + 1) % 3])) return AGES_ERR_OUT_OF_MEMORY;
        volume += dot(sub(p[a], b.origin), cross(sub(p[c], b.origin), sub(p[e], b.origin))) / 6.0;
    }
    sort(edges.data(), edges.size(), [](uint64_t a, uint64_t c) { return a < c; });
    for (uint32_t i = 0; i < edges.size(); ++i) {
        if (i && edges[i] == edges[i - 1]) return AGES_DESTRUCT_ERR_NOT_CLOSED;
        // The opposite direction must be present.
        const uint64_t want = (edges[i] << 32) | (edges[i] >> 32);
        uint32_t first = 0, last = edges.size();
        while (first < last) {
            const uint32_t mid = first + (last - first) / 2;
            if (edges[mid] < want) first = mid + 1;
            else last = mid;
        }
        if (first == edges.size() || edges[first] != want) return AGES_DESTRUCT_ERR_NOT_CLOSED;
    }
    if (edges.empty() || !(__builtin_fabs(volume) > 1e-9 * diagonal * diagonal * diagonal)) return AGES_ERR_INVALID_ARG;
    b.orientation = volume > 0.0 ? 1.0 : -1.0;

    Piece root(b.host);
    for (uint32_t t = 0; t < triangles; ++t) {
        const uint32_t* tri = &idx[3 * t];
        const D3 a = p[tri[0]];
        D3 face = cross(sub(p[tri[1]], a), sub(p[tri[2]], a));
        if (!(length(face) > 1e-12 * diagonal * diagonal)) continue;
        face = mul(normalize(face), b.orientation);
        const uint32_t first = root.verts.size();
        for (int k = 0; k < 3; ++k) {
            Vtx v{p[welded[tri[k]]], face, 0.0, 0.0}; // welded: no cracks wider than the clip tolerance
            if (m.normals.count) v.n = d3(read<ages_vec3>(m.normals, tri[k]));
            if (m.uvs.count) {
                float uv[2];
                memcpy(uv, static_cast<const uint8_t*>(m.uvs.data) + size_t(tri[k]) * m.uvs.stride, sizeof(uv));
                v.u = uv[0];
                v.v = uv[1];
            }
            if (!finite3(v.n) || !finite(v.u) || !finite(v.v)) return AGES_ERR_INVALID_ARG;
            if (!root.verts.push(v)) return AGES_ERR_OUT_OF_MEMORY;
        }
        const uint32_t material = m.materials.count ? read<uint16_t>(m.materials, t) : 0u;
        if (!root.polys.push(Poly{first, 3, material})) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (append_node(b, kNone) == kNone) return AGES_ERR_OUT_OF_MEMORY;
    PieceList whole(b.host), parts(b.host);
    if (!whole.push(root)) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result r = split_islands(b, whole, &parts);
    if (r != AGES_OK) return r;
    if (parts.ranges.empty()) return AGES_ERR_INVALID_ARG;
    if (parts.ranges.size() == 1) return set_geometry(b, 0, root) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    if (parts.ranges.size() > kMaxCells) return AGES_DESTRUCT_ERR_TOO_MANY;
    b.nodes[0].concave = 1;
    Piece part(b.host);
    for (uint32_t i = 0; i < parts.ranges.size(); ++i) {
        const uint32_t child = append_node(b, 0);
        if (child == kNone || !parts.get(i, &part) || !set_geometry(b, child, part)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

// Centre of a node's leaf geometry.
D3 centre_of(const Builder& b, uint32_t node)
{
    Array<uint32_t> stack(b.host);
    D3 first{0, 0, 0};
    double volume = 0.0;
    if (!stack.push(node)) return b.origin;
    while (!stack.empty()) {
        const uint32_t id = stack.back();
        stack.pop();
        const Node& n = b.nodes[id];
        if (n.first_child == kNone) {
            const Moments m = moments(b, b.verts.data(), b.polys.data() + n.poly_first, n.poly_count);
            volume += m.volume;
            first = add(first, m.first);
            continue;
        }
        for (uint32_t c = n.first_child; c != kNone; c = b.nodes[c].next_sibling)
            if (!stack.push(c)) return b.origin;
    }
    return volume > 0.0 ? add(b.origin, mul(first, 1.0 / volume)) : b.origin;
}

void unlink(Builder& b, uint32_t node)
{
    const uint32_t parent = b.nodes[node].parent;
    uint32_t previous = kNone;
    for (uint32_t c = b.nodes[parent].first_child; c != kNone; c = b.nodes[c].next_sibling) {
        if (c == node) break;
        previous = c;
    }
    const uint32_t next = b.nodes[node].next_sibling;
    if (previous == kNone) b.nodes[parent].first_child = next;
    else b.nodes[previous].next_sibling = next;
    if (b.nodes[parent].last_child == node) b.nodes[parent].last_child = previous;
    b.nodes[node].next_sibling = kNone;
}

// Adds `delta` to the levels of a subtree; false at the level limit or OOM.
bool shift_levels(Builder& b, uint32_t node, int32_t delta)
{
    Array<uint32_t> stack(b.host);
    if (!stack.push(node)) return false;
    while (!stack.empty()) {
        const uint32_t id = stack.back();
        stack.pop();
        b.nodes[id].level = uint32_t(int32_t(b.nodes[id].level) + delta);
        if (b.nodes[id].level >= AGES_DESTRUCT_MAX_LEVELS) return false;
        for (uint32_t c = b.nodes[id].first_child; c != kNone; c = b.nodes[c].next_sibling)
            if (!stack.push(c)) return false;
    }
    return true;
}

} // namespace

namespace build {

ages_result convex_parts(const Builder& b, const Piece& p, uint32_t max_parts, Array<D3>* points, Array<uint32_t>* counts)
{
    return split_convex(b, p, max_parts, points, counts);
}

Builder* builder_of(const ages_plugin_ctx* ctx, ages_destruct_builder handle)
{
    const Builders* all = static_cast<const Builders*>(ctx->builders);
    return all->ids.valid(handle.id) ? all->slots[HandlePool::index(handle.id)] : nullptr;
}

bool breadth_first(const Builder& b, Array<uint32_t>* order)
{
    order->clear();
    if (!order->push(0)) return false;
    for (uint32_t i = 0; i < order->size(); ++i)
        for (uint32_t c = b.nodes[(*order)[i]].first_child; c != kNone; c = b.nodes[c].next_sibling)
            if (!order->push(c)) return false;
    return true;
}

Moments moments(const Builder& b, const Vtx* verts, const Poly* polys, uint32_t poly_count)
{
    Moments m{0.0, {0, 0, 0}, {0, 0, 0}};
    for (uint32_t k = 0; k < poly_count; ++k) {
        const Poly& poly = polys[k];
        const D3 p = sub(verts[poly.first].p, b.origin);
        for (uint32_t i = 1; i + 1 < poly.count; ++i) {
            const D3 q = sub(verts[poly.first + i].p, b.origin), r = sub(verts[poly.first + i + 1].p, b.origin);
            const double det = b.orientation * dot(p, cross(q, r));
            m.volume += det / 6.0;
            m.first = add(m.first, mul(add(add(p, q), r), det / 24.0));
            const auto square = [](double a, double c, double d) { return a * a + c * c + d * d + a * c + a * d + c * d; };
            m.second = add(m.second, mul(D3{square(p.x, q.x, r.x), square(p.y, q.y, r.y), square(p.z, q.z, r.z)}, det / 60.0)); // AGES-AXIS-OK: moments
        }
    }
    return m;
}

} // namespace build

ages_result builder_context_init(ages_plugin_ctx* ctx)
{
    const Host host(ctx->host);
    ctx->builders = host.create<Builders>(host);
    return ctx->builders ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void builder_context_shutdown(ages_plugin_ctx* ctx)
{
    const Host host(ctx->host);
    Builders* all = static_cast<Builders*>(ctx->builders);
    if (!all) return;
    for (Builder* b : all->slots) host.destroy(b);
    host.destroy(all);
    ctx->builders = nullptr;
}

ages_result AGES_CALL builder_create(ages_plugin_ctx* ctx, const ages_destruct_mesh_desc* mesh, ages_destruct_builder* out)
{
    if (!ctx || !out || !mesh || mesh->size != sizeof(*mesh) || mesh->version != AGES_DESTRUCT_MESH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    Builders* all = static_cast<Builders*>(ctx->builders);
    const uint64_t id = all->ids.alloc();
    if (id == AGES_NULL_ID) return AGES_DESTRUCT_ERR_TOO_MANY;
    const Host host(ctx->host);
    Builder* b = host.create<Builder>(host);
    const ages_result r = b ? import_mesh(*b, *mesh) : AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) {
        host.destroy(b);
        all->ids.free(id);
        return r;
    }
    all->slots[HandlePool::index(id)] = b;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL builder_destroy(ages_plugin_ctx* ctx, ages_destruct_builder handle)
{
    if (!ctx) return AGES_ERR_INVALID_HANDLE;
    Builder* b = builder_of(ctx, handle);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    Builders* all = static_cast<Builders*>(ctx->builders);
    all->slots[HandlePool::index(handle.id)] = nullptr;
    all->ids.free(handle.id);
    Host(ctx->host).destroy(b);
    return AGES_OK;
}

ages_result AGES_CALL builder_fracture(ages_plugin_ctx* ctx, ages_destruct_builder handle,
                                       const ages_destruct_fracture_desc* desc, ages_destruct_fracture_report* out_report)
{
    Builder* b = ctx ? builder_of(ctx, handle) : nullptr;
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!desc_ok(desc)) return AGES_ERR_INVALID_ARG;

    Array<uint32_t> targets(b->host);
    ages_result r = targets_of(*b, desc->targets, true, &targets);
    if (r != AGES_OK) return r;

    ages_destruct_fracture_report report{};
    report.size = sizeof(report);
    report.version = AGES_DESTRUCT_FRACTURE_REPORT_VERSION;
    const CutStyle style{desc->interior_material < 0 ? 0u : uint32_t(desc->interior_material),
                         desc->interior_uv_scale > 0.0f ? double(desc->interior_uv_scale) : 1.0};
    Rng rng(desc->seed);
    Piece source(b->host), piece(b->host);
    Array<D3> sites(b->host);
    for (uint32_t target : targets) {
        if (b->nodes[target].first_child != kNone || !b->nodes[target].poly_count) return AGES_ERR_INVALID_ARG;
        if (b->nodes[target].level + 1 >= AGES_DESTRUCT_MAX_LEVELS) return AGES_DESTRUCT_ERR_TOO_MANY;
        if (!node_piece(*b, target, &source)) return AGES_ERR_OUT_OF_MEMORY;
        PieceList pieces(b->host);
        switch (desc->method) {
        case AGES_DESTRUCT_FRACTURE_VORONOI:
        case AGES_DESTRUCT_FRACTURE_CLUSTERED:
        case AGES_DESTRUCT_FRACTURE_RADIAL:
            if (!make_sites(*desc, bounds_of(source), rng, &sites) || !voronoi(*b, source, sites, style, &pieces))
                r = AGES_ERR_OUT_OF_MEMORY;
            break;
        case AGES_DESTRUCT_FRACTURE_PLANES: r = planes(*b, source, *desc, rng, style, &pieces); break;
        default: r = grid(*b, source, *desc, rng, style, &pieces); break;
        }
        if (r != AGES_OK) return r;
        {
            PieceList solids(b->host);
            r = split_islands(*b, pieces, &solids);
            if (r != AGES_OK) return r;
            pieces.all.verts.swap(solids.all.verts);
            pieces.all.polys.swap(solids.all.polys);
            pieces.ranges.swap(solids.ranges);
        }

        // Drop slivers.
        const double whole = moments(*b, source.verts.data(), source.polys.data(), source.polys.size()).volume;
        const double least = desc->min_piece_volume > 0.0f ? double(desc->min_piece_volume) : 1e-6 * whole;
        Array<uint32_t> kept(b->host);
        for (uint32_t i = 0; i < pieces.ranges.size(); ++i) {
            if (!pieces.get(i, &piece)) return AGES_ERR_OUT_OF_MEMORY;
            if (moments(*b, piece.verts.data(), piece.polys.data(), piece.polys.size()).volume < least) {
                ++report.pieces_merged;
                report.warnings |= AGES_DESTRUCT_WARN_PIECES_MERGED;
            } else if (!kept.push(i)) {
                return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        if (kept.size() < 2) {
            report.warnings |= AGES_DESTRUCT_WARN_CUT_SKIPPED;
            continue;
        }
        if (uint64_t(b->nodes.size()) + kept.size() > AGES_DESTRUCT_MAX_NODES) return AGES_DESTRUCT_ERR_TOO_MANY;
        for (uint32_t i : kept) {
            const uint32_t child = append_node(*b, target);
            if (child == kNone || !pieces.get(i, &piece) || !set_geometry(*b, child, piece)) return AGES_ERR_OUT_OF_MEMORY;
            ++report.pieces_created;
        }
    }
    if (b->open_caps) report.warnings |= AGES_DESTRUCT_WARN_CUT_SKIPPED;
    b->open_caps = 0;
    if (out_report) *out_report = report;
    return report.pieces_created ? AGES_OK : AGES_DESTRUCT_ERR_CUT_FAILED;
}

ages_result AGES_CALL builder_sites(ages_plugin_ctx* ctx, ages_destruct_builder handle, const ages_destruct_fracture_desc* desc,
                                    ages_vec3* out, uint32_t capacity, uint32_t* out_count)
{
    const Builder* b = ctx ? builder_of(ctx, handle) : nullptr;
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!desc_ok(desc) || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    Array<uint32_t> targets(b->host);
    const ages_result r = targets_of(*b, desc->targets, true, &targets);
    if (r != AGES_OK) return r;
    Array<D3> sites(b->host);
    Piece source(b->host);
    const bool has_sites = desc->method == AGES_DESTRUCT_FRACTURE_VORONOI || desc->method == AGES_DESTRUCT_FRACTURE_CLUSTERED ||
                           desc->method == AGES_DESTRUCT_FRACTURE_RADIAL;
    if (has_sites && !targets.empty() && b->nodes[targets[0]].poly_count) {
        Rng rng(desc->seed);
        if (!node_piece(*b, targets[0], &source) || !make_sites(*desc, bounds_of(source), rng, &sites))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    *out_count = sites.size();
    for (uint32_t i = 0; i < sites.size() && i < capacity; ++i) out[i] = f3(sites[i]);
    return capacity < sites.size() ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

// k-means over the centres of a target's children.
ages_result AGES_CALL builder_cluster(ages_plugin_ctx* ctx, ages_destruct_builder handle, const ages_destruct_cluster_desc* desc)
{
    Builder* b = ctx ? builder_of(ctx, handle) : nullptr;
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!desc || desc->size != sizeof(*desc) || desc->version != AGES_DESTRUCT_CLUSTER_DESC_VERSION || desc->flags ||
        desc->cluster_count < 2 || !view_ok(desc->targets, sizeof(uint32_t)))
        return AGES_ERR_INVALID_ARG;
    Array<uint32_t> targets(b->host);
    const ages_result r = targets_of(*b, desc->targets, false, &targets);
    if (r != AGES_OK) return r;
    Rng rng(desc->seed);
    Array<uint32_t> children(b->host), group(b->host);
    Array<D3> at(b->host), centres(b->host);
    for (uint32_t target : targets) {
        children.clear();
        for (uint32_t c = b->nodes[target].first_child; c != kNone; c = b->nodes[c].next_sibling)
            if (!children.push(c)) return AGES_ERR_OUT_OF_MEMORY;
        const uint32_t n = children.size(), k = desc->cluster_count;
        if (k >= n) continue;
        at.clear();
        centres.clear();
        group.clear();
        if (!group.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t c : children)
            if (!at.push(centre_of(*b, c))) return AGES_ERR_OUT_OF_MEMORY;
        // Seed with a random child, then the one farthest from all centres so far.
        if (!centres.push(at[rng.next_below(n)])) return AGES_ERR_OUT_OF_MEMORY;
        while (centres.size() < k) {
            uint32_t best = 0;
            double best_d = -1.0;
            for (uint32_t i = 0; i < n; ++i) {
                double nearest = -1.0;
                for (const D3& c : centres) {
                    const double d = length(sub(at[i], c));
                    if (nearest < 0.0 || d < nearest) nearest = d;
                }
                if (nearest > best_d) {
                    best = i;
                    best_d = nearest;
                }
            }
            if (!centres.push(at[best])) return AGES_ERR_OUT_OF_MEMORY;
        }
        for (int iteration = 0; iteration < 8; ++iteration) {
            for (uint32_t i = 0; i < n; ++i) {
                uint32_t best = 0;
                for (uint32_t c = 1; c < k; ++c)
                    if (length(sub(at[i], centres[c])) < length(sub(at[i], centres[best]))) best = c;
                group[i] = best;
            }
            for (uint32_t c = 0; c < k; ++c) {
                D3 sum{0, 0, 0};
                uint32_t members = 0;
                for (uint32_t i = 0; i < n; ++i)
                    if (group[i] == c) {
                        sum = add(sum, at[i]);
                        ++members;
                    }
                if (members) centres[c] = mul(sum, 1.0 / double(members));
            }
        }
        if (uint64_t(b->nodes.size()) + k > AGES_DESTRUCT_MAX_NODES) return AGES_DESTRUCT_ERR_TOO_MANY;
        for (uint32_t c = 0; c < k; ++c) {
            uint32_t members = 0;
            for (uint32_t i = 0; i < n; ++i) members += group[i] == c;
            if (members < 2) continue; // a group of one is not wrapped
            const uint32_t cluster = append_node(*b, target);
            if (cluster == kNone) return AGES_ERR_OUT_OF_MEMORY;
            b->nodes[cluster].concave = b->nodes[target].concave;
            for (uint32_t i = 0; i < n; ++i) {
                if (group[i] != c) continue;
                const uint32_t child = children[i];
                unlink(*b, child);
                b->nodes[child].parent = cluster;
                if (b->nodes[cluster].first_child == kNone) b->nodes[cluster].first_child = child;
                else b->nodes[b->nodes[cluster].last_child].next_sibling = child;
                b->nodes[cluster].last_child = child;
                if (!shift_levels(*b, child, 1)) return AGES_DESTRUCT_ERR_TOO_MANY;
            }
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL builder_edit(ages_plugin_ctx* ctx, ages_destruct_builder handle, const ages_destruct_edit_desc* desc)
{
    Builder* b = ctx ? builder_of(ctx, handle) : nullptr;
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!desc || desc->size != sizeof(*desc) || desc->version != AGES_DESTRUCT_EDIT_DESC_VERSION ||
        !view_ok(desc->nodes, sizeof(uint32_t)) || !desc->nodes.count)
        return AGES_ERR_INVALID_ARG;
    if (desc->kind == AGES_DESTRUCT_EDIT_MERGE) return AGES_ERR_UNSUPPORTED; // a union of pieces is not convex
    Array<uint32_t> targets(b->host);
    const ages_result r = targets_of(*b, desc->nodes, false, &targets);
    if (r != AGES_OK) return r;
    for (uint32_t id : targets) {
        if (desc->kind == AGES_DESTRUCT_EDIT_SET_FLAGS) {
            b->nodes[id].flags = desc->flags & (AGES_DESTRUCT_NODE_ANCHORED | AGES_DESTRUCT_NODE_NO_BREAK);
        } else if (desc->kind == AGES_DESTRUCT_EDIT_DELETE) {
            uint32_t node = id;
            if (!node) return AGES_ERR_INVALID_ARG;
            // A cluster left empty has no geometry of its own: delete it too.
            while (node) {
                const uint32_t parent = b->nodes[node].parent;
                unlink(*b, node);
                if (b->nodes[parent].first_child != kNone || b->nodes[parent].poly_count) break;
                node = parent;
            }
        } else if (desc->kind == AGES_DESTRUCT_EDIT_COLLAPSE) {
            if (!id || b->nodes[id].first_child == kNone) return AGES_ERR_INVALID_ARG;
            const uint32_t parent = b->nodes[id].parent;
            uint32_t child = b->nodes[id].first_child;
            while (child != kNone) {
                const uint32_t next = b->nodes[child].next_sibling;
                b->nodes[child].parent = parent;
                b->nodes[child].next_sibling = kNone;
                b->nodes[b->nodes[parent].last_child].next_sibling = child;
                b->nodes[parent].last_child = child;
                if (!shift_levels(*b, child, -1)) return AGES_ERR_OUT_OF_MEMORY;
                child = next;
            }
            b->nodes[id].first_child = b->nodes[id].last_child = kNone;
            unlink(*b, id);
        } else {
            return AGES_ERR_INVALID_ARG;
        }
    }
    return AGES_OK;
}

} // namespace ages::destruct
