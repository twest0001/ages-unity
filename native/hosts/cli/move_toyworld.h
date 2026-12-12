/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * move_toyworld.h - a small collision world for the move system's CLI scenario,
 * tests and measurements: triangles and oriented boxes (which may be moving
 * bodies), and answers to ages_move_query. Header-only, C11 and C++17.
 *
 * Distances are exact (closest features of two convex polytopes; separating
 * axes for the depth of an overlap) and sweeps use conservative advancement.
 * Slow and simple on purpose: a few hundred obstacles at most.
 */
#ifndef AGES_MOVE_TOYWORLD_H
#define AGES_MOVE_TOYWORLD_H

#include <math.h>
#include <string.h>

#include "ages/ages_move.h"

#define TOY_MAX_TRIS 256
#define TOY_MAX_BOXES 96

typedef struct toy_v3 {
    double x, y, z;
} toy_v3;

typedef struct toy_tri {
    toy_v3 v[3];
    uint32_t flags; /* AGES_MOVE_HIT_NO_STEP_UP / SLOPE_OVERRIDE */
    float walkable_slope_cos;
} toy_tri;

/* A box with half extents along its own right, up and forward. */
typedef struct toy_box {
    toy_v3 center;
    toy_v3 half; /* right, up, forward */
    ages_quat rotation;
    uint32_t flags;
    float walkable_slope_cos;
    uint64_t body; /* nonzero: a registered dynamic body */
} toy_box;

typedef struct toy_world {
    toy_v3 right, up, forward; /* the host's axes */
    double unit;               /* meters per unit */
    toy_tri tris[TOY_MAX_TRIS];
    toy_box boxes[TOY_MAX_BOXES];
    uint32_t tri_count, box_count;
} toy_world;

/* ---- vectors ------------------------------------------------------------- */
static inline toy_v3 toy_v(double x, double y, double z)
{
    toy_v3 r;
    r.x = x;
    r.y = y;
    r.z = z;
    return r;
}
static inline toy_v3 toy_from(ages_vec3 a) { return toy_v(a.x, a.y, a.z); }
static inline ages_vec3 toy_to(toy_v3 a)
{
    ages_vec3 r;
    r.x = (float)a.x;
    r.y = (float)a.y;
    r.z = (float)a.z;
    return r;
}
static inline toy_v3 toy_add(toy_v3 a, toy_v3 b) { return toy_v(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline toy_v3 toy_sub(toy_v3 a, toy_v3 b) { return toy_v(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline toy_v3 toy_mul(toy_v3 a, double s) { return toy_v(a.x * s, a.y * s, a.z * s); }
static inline double toy_dot(toy_v3 a, toy_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline toy_v3 toy_cross(toy_v3 a, toy_v3 b)
{
    return toy_v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline double toy_len(toy_v3 a) { return sqrt(toy_dot(a, a)); }
static inline toy_v3 toy_norm(toy_v3 a)
{
    const double l = toy_len(a);
    return l > 1e-12 ? toy_mul(a, 1.0 / l) : toy_v(0, 0, 0);
}
static inline toy_v3 toy_rotate(ages_quat q, toy_v3 v)
{
    const toy_v3 u = toy_v(q.x, q.y, q.z);
    const toy_v3 t = toy_mul(toy_cross(u, v), 2.0);
    return toy_add(toy_add(v, toy_mul(t, q.w)), toy_cross(u, t));
}

/* ---- world building ------------------------------------------------------- */
static inline void toy_init(toy_world* w, const ages_space* space)
{
    memset(w, 0, sizeof(*w));
    w->right = toy_from(space->right);
    w->up = toy_from(space->up);
    w->forward = toy_from(space->forward);
    w->unit = space->meters_per_unit;
}
/* A point given in meters along the host's right, up and forward. */
static inline toy_v3 toy_point(const toy_world* w, double right, double up, double forward)
{
    const toy_v3 p = toy_add(toy_add(toy_mul(w->right, right), toy_mul(w->up, up)), toy_mul(w->forward, forward));
    return toy_mul(p, 1.0 / w->unit);
}
static inline void toy_add_tri(toy_world* w, toy_v3 a, toy_v3 b, toy_v3 c)
{
    if (w->tri_count >= TOY_MAX_TRIS) return;
    toy_tri* t = &w->tris[w->tri_count++];
    memset(t, 0, sizeof(*t));
    t->v[0] = a;
    t->v[1] = b;
    t->v[2] = c;
}
/* Center and half extents in meters along right, up, forward. Returns the index. */
static inline uint32_t toy_add_box(toy_world* w, double cr, double cu, double cf, double hr, double hu, double hf,
                                   uint64_t body)
{
    if (w->box_count >= TOY_MAX_BOXES) return 0;
    toy_box* b = &w->boxes[w->box_count];
    memset(b, 0, sizeof(*b));
    b->center = toy_point(w, cr, cu, cf);
    b->half = toy_v(hr / w->unit, hu / w->unit, hf / w->unit);
    b->rotation.w = 1.0f;
    b->body = body;
    return w->box_count++;
}
/* A ramp from height 0 at `f0` rising at `degrees` over `run` meters, `width` wide. */
static inline void toy_add_ramp(toy_world* w, double right, double f0, double run, double degrees, double width)
{
    const double rise = run * tan(degrees * 3.14159265358979323846 / 180.0);
    const toy_v3 a = toy_point(w, right - width * 0.5, 0, f0), b = toy_point(w, right + width * 0.5, 0, f0);
    const toy_v3 c = toy_point(w, right + width * 0.5, rise, f0 + run), d = toy_point(w, right - width * 0.5, rise, f0 + run);
    toy_add_tri(w, a, b, c);
    toy_add_tri(w, a, c, d);
}
/* `count` steps of `rise` height and `tread` depth, starting at `f0`. */
static inline void toy_add_stairs(toy_world* w, double right, double f0, double rise, double tread, uint32_t count,
                                  double width)
{
    for (uint32_t i = 0; i < count; ++i) {
        const double h = rise * (double)(i + 1);
        toy_add_box(w, right, h * 0.5, f0 + tread * (double)i + tread * 0.5, width * 0.5, h * 0.5, tread * 0.5, 0);
    }
}

/* ---- shapes --------------------------------------------------------------- */
typedef struct toy_shape {
    toy_v3 v[8];
    int nv;
    int edges[12][2];
    int ne;
    int tris[12][3];
    int nt;
    toy_v3 normals[3]; /* face directions */
    int nn;
    toy_v3 dirs[3]; /* edge directions */
    int nd;
} toy_shape;

static inline void toy_shape_box(toy_shape* s, toy_v3 c, toy_v3 ax, toy_v3 ay, toy_v3 az)
{
    static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                     {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    static const int tris[12][3] = {{0, 1, 3}, {0, 3, 2}, {4, 6, 7}, {4, 7, 5}, {0, 4, 5}, {0, 5, 1},
                                    {2, 3, 7}, {2, 7, 6}, {0, 2, 6}, {0, 6, 4}, {1, 5, 7}, {1, 7, 3}};
    for (int i = 0; i < 8; ++i) {
        toy_v3 p = c;
        p = toy_add(p, toy_mul(ax, (i & 1) ? 1.0 : -1.0));
        p = toy_add(p, toy_mul(ay, (i & 2) ? 1.0 : -1.0));
        p = toy_add(p, toy_mul(az, (i & 4) ? 1.0 : -1.0));
        s->v[i] = p;
    }
    s->nv = 8;
    memcpy(s->edges, edges, sizeof(edges));
    s->ne = 12;
    memcpy(s->tris, tris, sizeof(tris));
    s->nt = 12;
    s->normals[0] = s->dirs[0] = toy_norm(ax);
    s->normals[1] = s->dirs[1] = toy_norm(ay);
    s->normals[2] = s->dirs[2] = toy_norm(az);
    s->nn = s->nd = 3;
}
static inline void toy_shape_tri(toy_shape* s, const toy_tri* t)
{
    s->nv = 3;
    s->ne = 3;
    s->nt = 1;
    s->nn = 1;
    s->nd = 3;
    for (int i = 0; i < 3; ++i) {
        s->v[i] = t->v[i];
        s->edges[i][0] = i;
        s->edges[i][1] = (i + 1) % 3;
        s->tris[0][i] = i;
        s->dirs[i] = toy_norm(toy_sub(t->v[(i + 1) % 3], t->v[i]));
    }
    s->normals[0] = toy_norm(toy_cross(toy_sub(t->v[1], t->v[0]), toy_sub(t->v[2], t->v[0])));
}
static inline void toy_shape_segment(toy_shape* s, toy_v3 a, toy_v3 b)
{
    s->v[0] = a;
    s->v[1] = b;
    s->nv = 2;
    s->edges[0][0] = 0;
    s->edges[0][1] = 1;
    s->ne = 1;
    s->nt = 0;
    s->nn = 0;
    s->dirs[0] = toy_norm(toy_sub(b, a));
    s->nd = 1;
}

/* ---- closest features ------------------------------------------------------- */
static inline toy_v3 toy_on_triangle(toy_v3 p, toy_v3 a, toy_v3 b, toy_v3 c)
{
    const toy_v3 ab = toy_sub(b, a), ac = toy_sub(c, a), ap = toy_sub(p, a);
    const double d1 = toy_dot(ab, ap), d2 = toy_dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const toy_v3 bp = toy_sub(p, b);
    const double d3 = toy_dot(ab, bp), d4 = toy_dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return toy_add(a, toy_mul(ab, d1 / (d1 - d3)));
    const toy_v3 cp = toy_sub(p, c);
    const double d5 = toy_dot(ab, cp), d6 = toy_dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return toy_add(a, toy_mul(ac, d2 / (d2 - d6)));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
        return toy_add(b, toy_mul(toy_sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const double denom = 1.0 / (va + vb + vc);
    return toy_add(a, toy_add(toy_mul(ab, vb * denom), toy_mul(ac, vc * denom)));
}
static inline void toy_segments(toy_v3 p1, toy_v3 q1, toy_v3 p2, toy_v3 q2, toy_v3* c1, toy_v3* c2)
{
    const toy_v3 d1 = toy_sub(q1, p1), d2 = toy_sub(q2, p2), r = toy_sub(p1, p2);
    const double a = toy_dot(d1, d1), e = toy_dot(d2, d2), f = toy_dot(d2, r);
    double s = 0, t = 0;
    if (a <= 1e-18) {
        t = e > 1e-18 ? f / e : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
    } else {
        const double c = toy_dot(d1, r);
        if (e <= 1e-18) {
            s = -c / a;
            s = s < 0 ? 0 : s > 1 ? 1 : s;
        } else {
            const double b = toy_dot(d1, d2), denom = a * e - b * b;
            if (denom > 1e-18) {
                s = (b * f - c * e) / denom;
                s = s < 0 ? 0 : s > 1 ? 1 : s;
            }
            t = (b * s + f) / e;
            if (t < 0) {
                t = 0;
                s = -c / a;
                s = s < 0 ? 0 : s > 1 ? 1 : s;
            } else if (t > 1) {
                t = 1;
                s = (b - c) / a;
                s = s < 0 ? 0 : s > 1 ? 1 : s;
            }
        }
    }
    *c1 = toy_add(p1, toy_mul(d1, s));
    *c2 = toy_add(p2, toy_mul(d2, t));
}

typedef struct toy_contact {
    double distance; /* negative: overlapping by that much */
    toy_v3 on_a, on_b;
    toy_v3 normal; /* from b towards a */
} toy_contact;

/* True when a and b (a moved by `offset`) do not overlap on some axis; else
 * the smallest push that separates them. */
static inline int toy_separated(const toy_shape* a, toy_v3 offset, const toy_shape* b, double* depth, toy_v3* push)
{
    toy_v3 axes[16];
    int n = 0;
    for (int i = 0; i < a->nn; ++i) axes[n++] = a->normals[i];
    for (int i = 0; i < b->nn; ++i) axes[n++] = b->normals[i];
    for (int i = 0; i < a->nd; ++i)
        for (int k = 0; k < b->nd; ++k) {
            const toy_v3 c = toy_cross(a->dirs[i], b->dirs[k]);
            if (toy_len(c) > 1e-6) axes[n++] = toy_norm(c);
        }
    *depth = 1e300;
    for (int i = 0; i < n; ++i) {
        const toy_v3 axis = axes[i];
        double amin = 1e300, amax = -1e300, bmin = 1e300, bmax = -1e300;
        for (int k = 0; k < a->nv; ++k) {
            const double p = toy_dot(toy_add(a->v[k], offset), axis);
            if (p < amin) amin = p;
            if (p > amax) amax = p;
        }
        for (int k = 0; k < b->nv; ++k) {
            const double p = toy_dot(b->v[k], axis);
            if (p < bmin) bmin = p;
            if (p > bmax) bmax = p;
        }
        if (amax < bmin || bmax < amin) return 1;
        const double up = bmax - amin, down = amax - bmin; /* push a along +axis / -axis */
        const double d = up < down ? up : down;
        if (d < *depth) {
            *depth = d;
            *push = up < down ? axis : toy_mul(axis, -1.0);
        }
    }
    return 0;
}

static inline void toy_closer(toy_contact* c, toy_v3 on_a, toy_v3 on_b)
{
    const double d = toy_len(toy_sub(on_a, on_b));
    if (d < c->distance) {
        c->distance = d;
        c->on_a = on_a;
        c->on_b = on_b;
    }
}

/* Contact between a (moved by offset) and b. */
static inline toy_contact toy_between(const toy_shape* a, toy_v3 offset, const toy_shape* b)
{
    toy_contact c;
    double depth = 0;
    toy_v3 push = toy_v(0, 0, 0);
    memset(&c, 0, sizeof(c));
    const int apart = toy_separated(a, offset, b, &depth, &push);
    c.distance = 1e300;
    for (int i = 0; i < a->nv; ++i) {
        const toy_v3 p = toy_add(a->v[i], offset);
        for (int t = 0; t < b->nt; ++t)
            toy_closer(&c, p, toy_on_triangle(p, b->v[b->tris[t][0]], b->v[b->tris[t][1]], b->v[b->tris[t][2]]));
    }
    for (int i = 0; i < b->nv; ++i)
        for (int t = 0; t < a->nt; ++t)
            toy_closer(&c,
                       toy_on_triangle(b->v[i], toy_add(a->v[a->tris[t][0]], offset), toy_add(a->v[a->tris[t][1]], offset),
                                       toy_add(a->v[a->tris[t][2]], offset)),
                       b->v[i]);
    for (int i = 0; i < a->ne; ++i)
        for (int k = 0; k < b->ne; ++k) {
            toy_v3 x, y;
            toy_segments(toy_add(a->v[a->edges[i][0]], offset), toy_add(a->v[a->edges[i][1]], offset),
                         b->v[b->edges[k][0]], b->v[b->edges[k][1]], &x, &y);
            toy_closer(&c, x, y);
        }
    if (apart) {
        c.normal = toy_norm(toy_sub(c.on_a, c.on_b));
    } else {
        c.distance = -depth;
        c.normal = push;
    }
    return c;
}

/* ---- queries ---------------------------------------------------------------- */
typedef struct toy_probe {
    toy_shape shape; /* at the start */
    double radius;
    toy_v3 delta;
} toy_probe;

typedef struct toy_found {
    ages_move_query_result* out;
} toy_found;

static inline void toy_insert(ages_move_query_result* r, const ages_move_hit* h)
{
    const int penetrating = (h->flags & AGES_MOVE_HIT_START_PENETRATING) != 0;
    uint32_t at = 0;
    while (at < r->hit_count && (r->hits[at].flags & AGES_MOVE_HIT_START_PENETRATING)) ++at;
    if (!penetrating && at < r->hit_count) {
        if (h->time < r->hits[at].time) r->hits[at] = *h;
        return;
    }
    if (r->hit_count == AGES_MOVE_MAX_HITS) {
        r->flags |= AGES_MOVE_RESULT_TRUNCATED;
        if (!penetrating || at >= AGES_MOVE_MAX_HITS) return;
        --r->hit_count;
    }
    for (uint32_t i = r->hit_count; i > at; --i) r->hits[i] = r->hits[i - 1];
    r->hits[at] = *h;
    ++r->hit_count;
}

static inline void toy_bounds(const toy_shape* s, toy_v3* lo, toy_v3* hi)
{
    *lo = *hi = s->v[0];
    for (int i = 1; i < s->nv; ++i) {
        if (s->v[i].x < lo->x) lo->x = s->v[i].x;
        if (s->v[i].y < lo->y) lo->y = s->v[i].y;
        if (s->v[i].z < lo->z) lo->z = s->v[i].z;
        if (s->v[i].x > hi->x) hi->x = s->v[i].x;
        if (s->v[i].y > hi->y) hi->y = s->v[i].y;
        if (s->v[i].z > hi->z) hi->z = s->v[i].z;
    }
}

/* Whether the swept probe's bounds can reach the obstacle's. */
static inline int toy_near(const toy_probe* p, const toy_shape* b)
{
    toy_v3 alo, ahi, blo, bhi;
    toy_bounds(&p->shape, &alo, &ahi);
    toy_bounds(b, &blo, &bhi);
    const double pad = p->radius + 0.01;
    const double d[3] = {p->delta.x, p->delta.y, p->delta.z};
    const double al[3] = {alo.x, alo.y, alo.z}, ah[3] = {ahi.x, ahi.y, ahi.z};
    const double bl[3] = {blo.x, blo.y, blo.z}, bh[3] = {bhi.x, bhi.y, bhi.z};
    for (int i = 0; i < 3; ++i) {
        const double lo = al[i] + (d[i] < 0 ? d[i] : 0) - pad, hi = ah[i] + (d[i] > 0 ? d[i] : 0) + pad;
        if (lo > bh[i] || hi < bl[i]) return 0;
    }
    return 1;
}

/* The normal of the face at the impact point. On an edge or corner it is the
 * face most against the sweep, as engines report it: a sweep down onto the edge
 * of a step hits its top, however close to the riser the shape is. */
static inline toy_v3 toy_surface_normal(const toy_shape* b, toy_v3 contact_normal, toy_v3 point, toy_v3 sweep,
                                        double tolerance, int is_tri)
{
    if (is_tri) {
        const toy_v3 n = b->normals[0];
        return toy_dot(n, contact_normal) < 0 ? toy_mul(n, -1.0) : n;
    }
    const double length = toy_len(sweep);
    toy_v3 best = contact_normal;
    double score = -1e30;
    for (int i = 0; i < 3; ++i)
        for (int s = 0; s < 2; ++s) {
            const toy_v3 n = s ? toy_mul(b->normals[i], -1.0) : b->normals[i];
            double face = -1e30;
            for (int v = 0; v < b->nv; ++v) {
                const double reach = toy_dot(n, b->v[v]);
                if (reach > face) face = reach;
            }
            const double d = toy_dot(n, contact_normal);
            if (d < -1e-6 || toy_dot(n, point) < face - tolerance) continue;
            /* Opposition to the sweep first, the contact normal to break ties. */
            const double against = length > 1e-12 ? -toy_dot(n, sweep) / length : 0.0;
            const double value = against + 1e-3 * d;
            if (value > score) {
                score = value;
                best = n;
            }
        }
    return best;
}

static inline void toy_test(const toy_world* w, const ages_move_query* q, const toy_probe* p, const toy_shape* b,
                            int is_tri, uint32_t flags, float slope, uint64_t body, ages_move_query_result* out)
{
    if (!toy_near(p, b)) return;
    const double tolerance = 0.0001 / w->unit;
    toy_contact c = toy_between(&p->shape, toy_v(0, 0, 0), b);
    double gap = c.distance - p->radius;
    if (q->kind == AGES_MOVE_QUERY_OVERLAP) {
        if (gap < -tolerance) out->flags |= AGES_MOVE_RESULT_OVERLAP_BLOCKED;
        return;
    }
    const double length = toy_len(p->delta);
    double t = 0.0;
    const int penetrating = gap < -tolerance;
    if (!penetrating) {
        if (length <= 1e-12) return;
        int hit = 0;
        toy_v3 normal = c.normal;
        for (int i = 0; i < 64; ++i) {
            /* An exact touch has no direction of its own: keep the last one. */
            if (toy_len(c.normal) < 0.5) c.normal = normal;
            normal = c.normal;
            /* The distance between convex shapes along a straight line is convex
             * in t: once it stops closing it never closes again. */
            if (toy_dot(c.normal, p->delta) >= -1e-9 * length) return;
            if (gap <= tolerance) {
                hit = 1;
                break;
            }
            t += gap / length;
            if (t > 1.0) return;
            c = toy_between(&p->shape, toy_mul(p->delta, t), b);
            gap = c.distance - p->radius;
        }
        if (!hit) return;
    }
    ages_move_hit h;
    memset(&h, 0, sizeof(h));
    h.flags = AGES_MOVE_HIT_BLOCKING | flags;
    h.time = (float)t;
    h.distance = (float)(t * length);
    h.location = toy_to(toy_add(toy_from(q->start), toy_mul(p->delta, t)));
    h.normal = toy_to(c.normal);
    h.impact_point = toy_to(c.on_b);
    h.impact_normal = toy_to(toy_surface_normal(b, c.normal, c.on_b, penetrating ? toy_v(0, 0, 0) : p->delta,
                                                tolerance, is_tri));
    if (penetrating) {
        h.flags |= AGES_MOVE_HIT_START_PENETRATING;
        h.penetration_depth = (float)(-gap);
    }
    if (flags & AGES_MOVE_HIT_SLOPE_OVERRIDE) h.walkable_slope_cos = slope;
    if (body) {
        h.flags |= AGES_MOVE_HIT_DYNAMIC_BODY;
        h.body = body;
    }
    toy_insert(out, &h);
}

static inline void toy_run_probe(const toy_world* w, const ages_move_query* q, const toy_probe* p,
                                 ages_move_query_result* out)
{
    toy_shape b;
    for (uint32_t i = 0; i < w->tri_count; ++i) {
        toy_shape_tri(&b, &w->tris[i]);
        toy_test(w, q, p, &b, 1, w->tris[i].flags, w->tris[i].walkable_slope_cos, 0, out);
    }
    for (uint32_t i = 0; i < w->box_count; ++i) {
        const toy_box* x = &w->boxes[i];
        toy_shape_box(&b, x->center, toy_mul(toy_rotate(x->rotation, w->right), x->half.x),
                      toy_mul(toy_rotate(x->rotation, w->up), x->half.y),
                      toy_mul(toy_rotate(x->rotation, w->forward), x->half.z));
        toy_test(w, q, p, &b, 0, x->flags, x->walkable_slope_cos, x->body, out);
    }
}

/* Answers one query. */
static inline void toy_query(const toy_world* w, const ages_move_query* q, ages_move_query_result* out)
{
    memset(out, 0, sizeof(*out));
    toy_probe p;
    const toy_v3 start = toy_from(q->start);
    p.delta = toy_sub(toy_from(q->end), start);
    p.radius = 0;
    switch (q->kind) {
    case AGES_MOVE_QUERY_SWEEP_CAPSULE:
    case AGES_MOVE_QUERY_OVERLAP: {
        const toy_v3 axis = toy_rotate(q->rotation, w->up);
        const double half = q->half_height > q->radius ? q->half_height - q->radius : 0.0;
        toy_shape_segment(&p.shape, toy_sub(start, toy_mul(axis, half)), toy_add(start, toy_mul(axis, half)));
        p.radius = q->radius;
        if (q->kind == AGES_MOVE_QUERY_OVERLAP) p.delta = toy_v(0, 0, 0);
        break;
    }
    case AGES_MOVE_QUERY_SWEEP_BOX:
        toy_shape_box(&p.shape, start, toy_mul(toy_rotate(q->rotation, w->right), q->box_half.x),
                      toy_mul(toy_rotate(q->rotation, w->up), q->box_half.y),
                      toy_mul(toy_rotate(q->rotation, w->forward), q->box_half.z));
        break;
    case AGES_MOVE_QUERY_LINE: toy_shape_segment(&p.shape, start, start); p.shape.nv = 1; p.shape.ne = 0; p.shape.nd = 0; break;
    case AGES_MOVE_QUERY_NAV_PROJECT: {
        /* The navigation mesh is the walkable ground itself: look straight down. */
        ages_move_query down = *q;
        down.kind = AGES_MOVE_QUERY_LINE;
        down.start = toy_to(toy_add(start, toy_mul(w->up, q->box_half.y)));
        down.end = toy_to(toy_sub(start, toy_mul(w->up, q->box_half.y)));
        ages_move_query_result r;
        toy_query(w, &down, &r);
        if (r.hit_count) {
            out->flags = AGES_MOVE_RESULT_NAV_FOUND;
            out->hit_count = 1;
            out->hits[0] = r.hits[0];
            out->hits[0].location = r.hits[0].impact_point;
        }
        return;
    }
    default: return;
    }
    toy_run_probe(w, q, &p, out);
    if (q->kind == AGES_MOVE_QUERY_LINE && out->hit_count > 1) {
        /* A line returns only its closest hit. */
        uint32_t best = 0;
        for (uint32_t i = 1; i < out->hit_count; ++i)
            if (out->hits[i].time < out->hits[best].time) best = i;
        out->hits[0] = out->hits[best];
        out->hit_count = 1;
    }
}

/* An ages_move_query_fn for world_set_query_provider (user = const toy_world*). */
static inline ages_result AGES_CALL toy_provider(void* user, const ages_move_query* queries, uint32_t count,
                                                 ages_move_query_result* out)
{
    for (uint32_t i = 0; i < count; ++i) toy_query((const toy_world*)user, &queries[i], &out[i]);
    return AGES_OK;
}

/* The movement playground. Lanes (meters to the right): flat -15, ramps of 30,
 * 44, 50 degrees at -12, -9, -6, stairs of 20, 35, 45 cm at -3, 0, 3, a ledge
 * with its top at 1 m at 6, a corner at 9, a platform (body `elevator`) at 12.
 * Obstacles start 4 m forward. Returns the platform's box index. */
static inline uint32_t toy_playground(toy_world* w, const ages_space* space, uint64_t elevator)
{
    toy_init(w, space);
    toy_add_box(w, 0, -0.5, 8, 30, 0.5, 20, 0);
    toy_add_ramp(w, -12, 4, 3, 30, 2);
    toy_add_ramp(w, -9, 4, 3, 44, 2);
    toy_add_ramp(w, -6, 4, 3, 50, 2);
    toy_add_stairs(w, -3, 4, 0.20, 0.6, 4, 2);
    toy_add_stairs(w, 0, 4, 0.35, 0.6, 4, 2);
    toy_add_stairs(w, 3, 4, 0.45, 0.6, 4, 2);
    toy_add_box(w, 6, 0.5, 5, 1, 0.5, 2, 0); /* the ledge */
    /* Two walls closing into a corner. */
    const uint32_t left = toy_add_box(w, 8.4, 1, 7, 0.1, 1, 1.5, 0);
    const uint32_t right = toy_add_box(w, 9.6, 1, 7, 0.1, 1, 1.5, 0);
    const float s = 0.2588190f, c = 0.9659258f; /* half of 30 degrees */
    const float handed = (float)(toy_dot(w->right, toy_cross(w->up, w->forward)) < 0 ? -1 : 1);
    for (int i = 0; i < 2; ++i) {
        ages_quat* q = &w->boxes[i ? right : left].rotation;
        const float sign = (i ? 1.0f : -1.0f) * handed;
        q->x = (float)w->up.x * s * sign;
        q->y = (float)w->up.y * s * sign;
        q->z = (float)w->up.z * s * sign;
        q->w = c;
    }
    return toy_add_box(w, 12, -0.2, 6, 1, 0.2, 1, elevator);
}

#endif /* AGES_MOVE_TOYWORLD_H */
