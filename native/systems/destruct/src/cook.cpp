// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// From a builder to nodes (mass properties, hulls), the connection graph, the
// render mesh and the cooked blob (destruct_asset_format.h).
#include <string.h>

#include "ages/core/blob.hpp"
#include "builder_internal.hpp"
#include "context.hpp"
#include "destruct_asset_format.h"

namespace ages::destruct {

using namespace build;

namespace {

bool finite(float v) { return __builtin_isfinite(v); }
bool non_negative(float v) { return finite(v) && v >= 0.0f; }

struct Range {
    uint32_t first, count;
};

// Everything derived from a builder, in breadth-first node order.
struct Cooked {
    explicit Cooked(Host h) : order(h), nodes(h), points(h), part_counts(h) {}
    Array<uint32_t> order;               // BFS index -> builder node
    Array<ages_destruct_node> nodes;
    Array<ages_vec3> points;             // hull points, relative to each node's rest
    Array<uint32_t> part_counts;         // the parts section (destruct_asset_format.h)
};

// Keeps at most `max` well-spread points of `in` (farthest-point sampling, which
// takes the extreme ones first).
bool reduce(Host host, const Array<D3>& in, uint32_t max, double weld, Array<D3>* out)
{
    out->clear();
    if (in.empty()) return true;
    D3 centre{0, 0, 0};
    for (const D3& p : in) centre = add(centre, p);
    centre = mul(centre, 1.0 / double(in.size()));
    Array<double> nearest(host);
    if (!nearest.resize(in.size())) return false;
    uint32_t next = 0;
    for (uint32_t i = 1; i < in.size(); ++i)
        if (length(sub(in[i], centre)) > length(sub(in[next], centre))) next = i;
    for (double& n : nearest) n = 1e300;
    while (out->size() < max) {
        const D3 chosen = in[next];
        if (!out->push(chosen)) return false;
        double far = -1.0;
        for (uint32_t i = 0; i < in.size(); ++i) {
            const double d = length(sub(in[i], chosen));
            if (d < nearest[i]) nearest[i] = d;
            if (nearest[i] > far) {
                far = nearest[i];
                next = i;
            }
        }
        if (!(far > weld)) break;
    }
    return true;
}

// `density` is in kg per host unit cubed.
ages_result cook_nodes(const Builder& b, double density, uint32_t max_points, double shrink, Cooked* out)
{
    if (!breadth_first(b, &out->order)) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t count = out->order.size();
    if (count > AGES_DESTRUCT_MAX_NODES) return AGES_DESTRUCT_ERR_TOO_MANY;
    Array<uint32_t> index(b.host);       // builder node -> BFS index
    Array<Moments> sums(b.host);
    Array<D3> hull(b.host), gather(b.host), reduced(b.host);
    Array<Range> hull_of(b.host);
    // Convex parts of concave leaves: part_of[node] is a range of part_size, whose
    // points follow one another in part_points.
    Array<D3> part_points(b.host), split(b.host);
    Array<uint32_t> part_size(b.host), split_counts(b.host);
    Array<Range> part_of(b.host);
    Piece leaf(b.host);
    if (!index.resize(b.nodes.size()) || !out->nodes.resize(count) || !sums.resize(count) || !hull_of.resize(count) ||
        !part_of.resize(count))
        return AGES_ERR_OUT_OF_MEMORY;
    for (Range& r : part_of) r = Range{0, 0};
    for (uint32_t i = 0; i < count; ++i) index[out->order[i]] = i;

    uint32_t next_child = 1;
    for (uint32_t i = 0; i < count; ++i) {
        const Node& source = b.nodes[out->order[i]];
        ages_destruct_node& n = out->nodes[i];
        n.parent = source.parent == kNone ? AGES_DESTRUCT_INDEX_NONE : index[source.parent];
        n.level = source.level;
        n.flags = source.flags & (AGES_DESTRUCT_NODE_ANCHORED | AGES_DESTRUCT_NODE_NO_BREAK);
        uint32_t children = 0;
        for (uint32_t c = source.first_child; c != kNone; c = b.nodes[c].next_sibling) ++children;
        n.child_count = children;
        n.first_child = children ? next_child : 0;
        next_child += children;
        if (!children) n.flags |= AGES_DESTRUCT_NODE_LEAF;
        if (source.concave) n.flags |= AGES_DESTRUCT_NODE_CONCAVE;
    }

    // Children have larger BFS indices than their parents: go backwards.
    for (uint32_t i = count; i-- > 0;) {
        const Node& source = b.nodes[out->order[i]];
        ages_destruct_node& n = out->nodes[i];
        D3 lo{0, 0, 0}, hi{0, 0, 0};
        bool any = false;
        const auto include = [&](const D3& a, const D3& c) {
            if (!any) {
                lo = a;
                hi = c;
                any = true;
                return;
            }
            lo = {a.x < lo.x ? a.x : lo.x, a.y < lo.y ? a.y : lo.y, a.z < lo.z ? a.z : lo.z}; // AGES-AXIS-OK: bounds
            hi = {c.x > hi.x ? c.x : hi.x, c.y > hi.y ? c.y : hi.y, c.z > hi.z ? c.z : hi.z}; // AGES-AXIS-OK: bounds
        };
        gather.clear();
        Moments m{0.0, {0, 0, 0}, {0, 0, 0}};
        if (!n.child_count) {
            m = moments(b, b.verts.data(), b.polys.data() + source.poly_first, source.poly_count);
            for (uint32_t k = 0; k < source.poly_count; ++k) {
                const Poly& poly = b.polys[source.poly_first + k];
                for (uint32_t v = 0; v < poly.count; ++v) {
                    const D3 p = b.verts[poly.first + v].p;
                    include(p, p);
                    if (!gather.push(p)) return AGES_ERR_OUT_OF_MEMORY;
                }
            }
        } else {
            for (uint32_t c = n.first_child; c < n.first_child + n.child_count; ++c) {
                m.volume += sums[c].volume;
                m.first = add(m.first, sums[c].first);
                m.second = add(m.second, sums[c].second);
                include(d3(out->nodes[c].bounds_min), d3(out->nodes[c].bounds_max));
                for (uint32_t p = 0; p < hull_of[c].count; ++p)
                    if (!gather.push(hull[hull_of[c].first + p])) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        sums[i] = m;
        const double volume = m.volume > 0.0 ? m.volume : 0.0;
        const D3 rel = volume > 0.0 ? mul(m.first, 1.0 / volume) : D3{0, 0, 0}; // centroid from b.origin
        // Second moments about the centroid.
        const D3 s{m.second.x - volume * rel.x * rel.x, m.second.y - volume * rel.y * rel.y, m.second.z - volume * rel.z * rel.z}; // AGES-AXIS-OK: moments
        const D3 centroid = add(b.origin, rel);
        n.rest.pos = f3(centroid);
        n.rest.rot = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
        n.rest.scale = ages_vec3{1.0f, 1.0f, 1.0f};
        n.volume = float(volume);
        n.mass = float(volume * density);
        const auto positive = [](double v) { return v > 0.0 ? v : 0.0; };
        n.inertia = f3({density * positive(s.y + s.z), density * positive(s.x + s.z), density * positive(s.x + s.y)}); // AGES-AXIS-OK: inertia
        n.bounds_min = f3(lo);
        n.bounds_max = f3(hi);
        n.diameter = float(length(sub(hi, lo)));

        const double weld = 10.0 * b.tolerance;
        if (!reduce(b.host, gather, max_points, weld, &reduced)) return AGES_ERR_OUT_OF_MEMORY;
        hull_of[i] = Range{hull.size(), reduced.size()};
        if (!hull.append(reduced.data(), reduced.size())) return AGES_ERR_OUT_OF_MEMORY;

        if (!n.child_count && source.concave) {
            leaf.verts.clear();
            leaf.polys.clear();
            for (uint32_t k = 0; k < source.poly_count; ++k) {
                Poly poly = b.polys[source.poly_first + k];
                const uint32_t first = leaf.verts.size();
                if (!leaf.verts.append(b.verts.data() + poly.first, poly.count)) return AGES_ERR_OUT_OF_MEMORY;
                poly.first = first;
                if (!leaf.polys.push(poly)) return AGES_ERR_OUT_OF_MEMORY;
            }
            const ages_result r = convex_parts(b, leaf, AGES_DESTRUCT_MAX_HULL_PARTS, &split, &split_counts);
            if (r != AGES_OK) return r;
            const uint32_t parts = split_counts.size();
            if (parts >= 2) {
                uint32_t cap = AGES_DESTRUCT_MAX_HULL_POINTS / parts;
                if (cap > max_points) cap = max_points;
                const Range range{part_size.size(), parts};
                const uint32_t points_before = part_points.size();
                bool ok = true;
                uint32_t at = 0;
                for (uint32_t k = 0; k < parts && ok; ++k) {
                    gather.clear();
                    if (!gather.append(split.data() + at, split_counts[k])) return AGES_ERR_OUT_OF_MEMORY;
                    at += split_counts[k];
                    if (!reduce(b.host, gather, cap, weld, &reduced)) return AGES_ERR_OUT_OF_MEMORY;
                    ok = reduced.size() >= 4;
                    if (ok && (!part_points.append(reduced.data(), reduced.size()) || !part_size.push(reduced.size())))
                        return AGES_ERR_OUT_OF_MEMORY;
                }
                if (ok) {
                    part_of[i] = range;
                } else {                         // a flat part: keep the one hull
                    part_points.resize(points_before);
                    part_size.resize(range.first);
                }
            }
        }
    }

    for (uint32_t i = 0; i < count; ++i) {
        ages_destruct_node& n = out->nodes[i];
        const D3 rest = d3(n.rest.pos);
        n.hull_first_point = out->points.size();
        n.hull_part_count = 0;
        if (part_of[i].count >= 2) {
            uint32_t first = 0;
            for (uint32_t k = 0; k < part_of[i].first; ++k) first += part_size[k];
            uint32_t total = 0;
            for (uint32_t k = 0; k < part_of[i].count; ++k) {
                const uint32_t size = part_size[part_of[i].first + k];
                if (!out->part_counts.push(size)) return AGES_ERR_OUT_OF_MEMORY;
                total += size;
            }
            for (uint32_t p = 0; p < total; ++p)
                if (!out->points.push(f3(mul(sub(part_points[first + p], rest), 1.0 - shrink)))) return AGES_ERR_OUT_OF_MEMORY;
            n.hull_point_count = total;
            n.hull_part_count = part_of[i].count;
            continue;
        }
        n.hull_point_count = hull_of[i].count;
        for (uint32_t p = 0; p < hull_of[i].count; ++p)
            if (!out->points.push(f3(mul(sub(hull[hull_of[i].first + p], rest), 1.0 - shrink)))) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

// ---- connection graph ----------------------------------------------------- //

D3 newell(const Vtx* v, uint32_t count)
{
    D3 n{0, 0, 0};
    for (uint32_t i = 0; i < count; ++i) n = add(n, cross(v[i].p, v[(i + 1) % count].p));
    return mul(n, 0.5);                  // length = area
}

// Area shared by two coplanar convex polygons: a clipped by b's edges.
bool shared_area(const Builder& b, const Poly& pa, const Poly& pb, double margin, Array<D3>& cur, Array<D3>& next, double* area)
{
    *area = 0.0;
    const D3 na = mul(newell(&b.verts[pa.first], pa.count), b.orientation);
    const D3 nb = mul(newell(&b.verts[pb.first], pb.count), b.orientation);
    const D3 ua = normalize(na), ub = normalize(nb);
    if (dot(ua, ub) > -0.999) return true;
    if (__builtin_fabs(dot(ua, sub(b.verts[pb.first].p, b.verts[pa.first].p))) > margin) return true;
    cur.clear();
    for (uint32_t i = 0; i < pa.count; ++i)
        if (!cur.push(b.verts[pa.first + i].p)) return false;
    for (uint32_t e = 0; e < pb.count && cur.size() >= 3; ++e) {
        const D3 p0 = b.verts[pb.first + e].p, p1 = b.verts[pb.first + (e + 1) % pb.count].p;
        // ub points out of the solid; the winding about it depends on the source's.
        const D3 inward = normalize(mul(cross(ub, sub(p1, p0)), b.orientation));
        next.clear();
        for (uint32_t i = 0; i < cur.size(); ++i) {
            const D3 a = cur[i], c = cur[(i + 1) % cur.size()];
            const double da = dot(inward, sub(a, p0)), dc = dot(inward, sub(c, p0));
            if (da >= -b.tolerance && !next.push(a)) return false;
            if ((da > b.tolerance && dc < -b.tolerance) || (da < -b.tolerance && dc > b.tolerance))
                if (!next.push(add(a, mul(sub(c, a), da / (da - dc))))) return false;
        }
        cur.swap(next);
    }
    if (cur.size() < 3) return true;
    D3 sum{0, 0, 0};
    for (uint32_t i = 0; i < cur.size(); ++i) sum = add(sum, cross(cur[i], cur[(i + 1) % cur.size()]));
    *area = 0.5 * length(sum);
    return true;
}

// Sibling edges: every pair of leaves sharing face area links the two children of
// their lowest common ancestor. 5.9's default connects all Voronoi neighbours of
// the centres, which touching pieces stand for, so both connection types agree.
ages_result cook_edges(const Builder& b, const Cooked& c, double margin, Array<ages_destruct_edge>* out)
{
    Array<uint32_t> leaves(b.host);
    for (uint32_t i = 0; i < c.nodes.size(); ++i)
        if (!c.nodes[i].child_count && !leaves.push(i)) return AGES_ERR_OUT_OF_MEMORY;
    Array<D3> cur(b.host), next(b.host);
    Array<ages_destruct_edge> found(b.host);
    const double reach = margin + 10.0 * b.tolerance;
    for (uint32_t x = 0; x < leaves.size(); ++x) {
        for (uint32_t y = x + 1; y < leaves.size(); ++y) {
            const ages_destruct_node& a = c.nodes[leaves[x]];
            const ages_destruct_node& d = c.nodes[leaves[y]];
            const D3 alo = d3(a.bounds_min), ahi = d3(a.bounds_max), blo = d3(d.bounds_min), bhi = d3(d.bounds_max);
            const double slack = reach + 1e-5 * double(a.diameter);
            if (alo.x > bhi.x + slack || blo.x > ahi.x + slack || alo.y > bhi.y + slack || blo.y > ahi.y + slack || // AGES-AXIS-OK: bounds
                alo.z > bhi.z + slack || blo.z > ahi.z + slack) // AGES-AXIS-OK: bounds
                continue;
            const Node& na = b.nodes[c.order[leaves[x]]];
            const Node& nb = b.nodes[c.order[leaves[y]]];
            double total = 0.0;
            for (uint32_t i = 0; i < na.poly_count; ++i) {
                for (uint32_t j = 0; j < nb.poly_count; ++j) {
                    double area = 0.0;
                    if (!shared_area(b, b.polys[na.poly_first + i], b.polys[nb.poly_first + j], slack, cur, next, &area))
                        return AGES_ERR_OUT_OF_MEMORY;
                    total += area;
                }
            }
            if (!(total > 1e-9 * double(a.diameter) * double(a.diameter))) continue;
            // Climb to the pair of siblings.
            uint32_t p = leaves[x], q = leaves[y];
            while (c.nodes[p].level > c.nodes[q].level) p = c.nodes[p].parent;
            while (c.nodes[q].level > c.nodes[p].level) q = c.nodes[q].parent;
            while (c.nodes[p].parent != c.nodes[q].parent) {
                p = c.nodes[p].parent;
                q = c.nodes[q].parent;
            }
            if (p == q) continue;
            if (!found.push(ages_destruct_edge{p < q ? p : q, p < q ? q : p, float(total), 0})) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    sort(found.data(), found.size(), [](const ages_destruct_edge& a, const ages_destruct_edge& d) {
        if (a.node_a != d.node_a) return a.node_a < d.node_a;
        if (a.node_b != d.node_b) return a.node_b < d.node_b;
        return a.area < d.area;          // total order, so the sums are reproducible
    });
    for (const ages_destruct_edge& e : found) {
        if (!out->empty() && out->back().node_a == e.node_a && out->back().node_b == e.node_b) out->back().area += e.area;
        else if (!out->push(e)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

bool cook_desc_ok(const ages_destruct_cook_desc* d)
{
    if (!d || d->size != sizeof(*d) || d->version != AGES_DESTRUCT_COOK_DESC_VERSION) return false;
    if (d->damage_model != AGES_DESTRUCT_DAMAGE_THRESHOLD && d->damage_model != AGES_DESTRUCT_DAMAGE_STRENGTH) return false;
    if (d->threshold_count < 1 || d->threshold_count > AGES_DESTRUCT_THRESHOLD_LEVELS) return false;
    if (!non_negative(d->crack_ratio) || !(d->crack_ratio < 1.0f)) return false;
    for (float t : d->thresholds)
        if (!non_negative(t)) return false;
    for (int k = 0; k < 2; ++k)
        if (!non_negative(d->sleep_time[k]) || !non_negative(d->break_time[k]) || !non_negative(d->removal_duration[k]))
            return false;
    return non_negative(d->break_factor) && non_negative(d->shock_factor) && non_negative(d->tensile_strength) &&
           non_negative(d->density) && non_negative(d->slow_speed) && non_negative(d->connection_margin) &&
           non_negative(d->hull_shrink) && d->hull_shrink <= 0.5f;
}

template <class T>
bool short_view(const ages_view& v, uint32_t needed)
{
    return v.count && (v.count < needed || !v.data || v.stride < sizeof(T));
}
template <class T>
void put(const ages_view& v, uint32_t i, const T& value)
{
    if (v.count) memcpy(static_cast<uint8_t*>(v.data) + size_t(i) * v.stride, &value, sizeof(T));
}

uint64_t align8(uint64_t v) { return (v + 7) & ~uint64_t(7); }

} // namespace

ages_result AGES_CALL builder_nodes(ages_plugin_ctx* ctx, ages_destruct_builder handle, ages_destruct_node* out,
                                    uint32_t capacity, uint32_t* out_count)
{
    const Builder* b = ctx ? builder_of(ctx, handle) : nullptr;
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    Cooked c(b->host);
    const double mpu = ctx->host->space->meters_per_unit;
    const ages_result r = cook_nodes(*b, 2500.0 * mpu * mpu * mpu, 64, 0.0, &c);
    if (r != AGES_OK) return r;
    *out_count = c.nodes.size();
    const uint32_t n = c.nodes.size() < capacity ? c.nodes.size() : capacity;
    if (n) memcpy(out, c.nodes.data(), size_t(n) * sizeof(ages_destruct_node));
    return capacity < c.nodes.size() ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL builder_render_mesh(ages_plugin_ctx* ctx, ages_destruct_builder handle, ages_destruct_render_mesh* mesh)
{
    const Builder* b = ctx ? builder_of(ctx, handle) : nullptr;
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!mesh || mesh->size != sizeof(*mesh) || mesh->version != AGES_DESTRUCT_RENDER_MESH_VERSION) return AGES_ERR_INVALID_ARG;
    Array<uint32_t> order(b->host), materials(b->host);
    if (!breadth_first(*b, &order)) return AGES_ERR_OUT_OF_MEMORY;

    uint32_t vertices = 0, indices = 0;
    for (uint32_t id : order) {
        const Node& n = b->nodes[id];
        if (n.first_child != kNone) continue;
        for (uint32_t k = 0; k < n.poly_count; ++k) {
            const Poly& poly = b->polys[n.poly_first + k];
            vertices += poly.count;
            indices += (poly.count - 2) * 3;
            uint32_t at = 0;
            while (at < materials.size() && materials[at] < poly.material) ++at;
            if ((at == materials.size() || materials[at] != poly.material) && !materials.insert(at, poly.material))
                return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    mesh->vertex_count = vertices;
    mesh->index_count = indices;
    mesh->submesh_count = materials.size();
    if (short_view<ages_vec3>(mesh->positions, vertices) || short_view<ages_vec3>(mesh->normals, vertices) ||
        short_view<float[2]>(mesh->uvs, vertices) || short_view<uint32_t>(mesh->vertex_nodes, vertices) ||
        short_view<uint32_t>(mesh->indices, indices) || short_view<ages_destruct_submesh>(mesh->submeshes, materials.size()))
        return AGES_ERR_BUFFER_TOO_SMALL;

    uint32_t vertex = 0, index = 0;
    for (uint32_t s = 0; s < materials.size(); ++s) {
        const uint32_t first_index = index;
        for (uint32_t i = 0; i < order.size(); ++i) {
            const Node& n = b->nodes[order[i]];
            if (n.first_child != kNone) continue;
            for (uint32_t k = 0; k < n.poly_count; ++k) {
                const Poly& poly = b->polys[n.poly_first + k];
                if (poly.material != materials[s]) continue;
                for (uint32_t v = 0; v < poly.count; ++v) {
                    const Vtx& source = b->verts[poly.first + v];
                    const float uv[2] = {float(source.u), float(source.v)};
                    put(mesh->positions, vertex + v, f3(source.p));
                    put(mesh->normals, vertex + v, f3(source.n));
                    put(mesh->uvs, vertex + v, uv);
                    put(mesh->vertex_nodes, vertex + v, i);
                }
                for (uint32_t t = 1; t + 1 < poly.count; ++t) {
                    put(mesh->indices, index++, vertex);
                    put(mesh->indices, index++, vertex + t);
                    put(mesh->indices, index++, vertex + t + 1);
                }
                vertex += poly.count;
            }
        }
        const ages_destruct_submesh submesh{first_index, index - first_index, int32_t(materials[s]), 0};
        put(mesh->submeshes, s, submesh);
    }
    return AGES_OK;
}

ages_result AGES_CALL builder_cook(ages_plugin_ctx* ctx, ages_destruct_builder handle, const ages_destruct_cook_desc* desc,
                                   const ages_writer* out)
{
    const Builder* b = ctx ? builder_of(ctx, handle) : nullptr;
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!cook_desc_ok(desc) || !out || !out->write) return AGES_ERR_INVALID_ARG;

    const ages_destruct_cook_desc settings = *desc;
    const double mpu = ctx->host->space->meters_per_unit;
    const double density = (settings.density > 0.0f ? double(settings.density) : 2500.0) * mpu * mpu * mpu;
    uint32_t max_points = settings.max_hull_points ? settings.max_hull_points : 64;
    if (max_points < 4) max_points = 4;
    if (max_points > AGES_DESTRUCT_MAX_HULL_POINTS) max_points = AGES_DESTRUCT_MAX_HULL_POINTS;

    Cooked c(b->host);
    ages_result r = cook_nodes(*b, density, max_points, settings.hull_shrink, &c);
    if (r != AGES_OK) return r;
    Array<ages_destruct_edge> edges(b->host);
    r = cook_edges(*b, c, settings.connection_margin, &edges);
    if (r != AGES_OK) return r;

    ages_destruct_asset_header h{};
    h.magic = AGES_DESTRUCT_ASSET_MAGIC;
    h.version = AGES_DESTRUCT_ASSET_VERSION;
    h.node_count = c.nodes.size();
    h.edge_count = edges.size();
    h.hull_point_count = c.points.size();
    h.meters_per_unit = float(mpu);
    h.settings_offset = align8(sizeof(h));
    h.nodes_offset = align8(h.settings_offset + sizeof(settings));
    h.edges_offset = align8(h.nodes_offset + uint64_t(h.node_count) * sizeof(ages_destruct_node));
    h.hull_offset = align8(h.edges_offset + uint64_t(h.edge_count) * sizeof(ages_destruct_edge));
    h.total_size = align8(h.hull_offset + uint64_t(h.hull_point_count) * sizeof(ages_vec3));
    const uint64_t parts_offset = h.total_size;
    if (!c.part_counts.empty()) {
        h.flags = AGES_DESTRUCT_ASSET_HAS_PARTS;
        h.total_size = align8(parts_offset + uint64_t(c.part_counts.size()) * sizeof(uint32_t));
    }
    if (h.total_size > (1ull << 30)) return AGES_DESTRUCT_ERR_TOO_MANY;

    Array<uint64_t> blob(b->host);
    if (!blob.resize(uint32_t(h.total_size / 8))) return AGES_ERR_OUT_OF_MEMORY; // zero-filled
    uint8_t* bytes = reinterpret_cast<uint8_t*>(blob.data());
    memcpy(bytes + h.settings_offset, &settings, sizeof(settings));
    memcpy(bytes + h.nodes_offset, c.nodes.data(), size_t(h.node_count) * sizeof(ages_destruct_node));
    if (h.edge_count) memcpy(bytes + h.edges_offset, edges.data(), size_t(h.edge_count) * sizeof(ages_destruct_edge));
    if (h.hull_point_count) memcpy(bytes + h.hull_offset, c.points.data(), size_t(h.hull_point_count) * sizeof(ages_vec3));
    if (!c.part_counts.empty())
        memcpy(bytes + parts_offset, c.part_counts.data(), size_t(c.part_counts.size()) * sizeof(uint32_t));
    const uint8_t* body = bytes + sizeof(h);
    const uint64_t body_size = h.total_size - sizeof(h);
    h.crc32 = crc32(body, body_size);
    h.content_hash = 14695981039346656037ull;
    for (uint64_t i = 0; i < body_size; ++i) h.content_hash = (h.content_hash ^ body[i]) * 1099511628211ull;
    memcpy(bytes, &h, sizeof(h));
    return out->write(out->user, bytes, h.total_size);
}

} // namespace ages::destruct
