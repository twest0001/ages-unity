/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * envq_toyworld.h - a small collision + navigation world that answers the envq
 * host requests, for the scenarios and tests. Header only, C11 and C++17.
 *
 * Include "ages/epic/ages_envq_defs.h" first: the request `shape` field uses its
 * AGES_ENVQ_SHAPE_* and AGES_ENVQ_OVERLAP_* values.
 *
 * Geometry lives in a canonical metric frame (f = forward, r = right, u = up,
 * metres) and is mapped through the host's ages_space, so the same scene exists
 * in every convention. Incoming coordinates are snapped to 1/1024 m, so two
 * conventions that differ only by float rounding get the same answers.
 *
 * Collision: axis-aligned boxes (in the canonical frame), each owned by an
 * entity id or 0. Line, sphere, capsule and box sweeps against them are exact.
 * Navigation: floors of square cells (walkable, wall or ledge, with a height per
 * cell), projection, grid raycast and A* paths whose cost is their length.
 * Volumes: named sets of boxes. */
#ifndef AGES_ENVQ_TOYWORLD_H
#define AGES_ENVQ_TOYWORLD_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ages/ages_envq.h"

#define ENVQ_TOY_MAX_BOXES   384
#define ENVQ_TOY_MAX_VOLUMES 32
#define ENVQ_TOY_MAX_FLOORS  2
#define ENVQ_TOY_SIDE        96 /* most cells per floor side */
#define ENVQ_TOY_CELLS       (ENVQ_TOY_SIDE * ENVQ_TOY_SIDE)
#define ENVQ_TOY_HEAP        (ENVQ_TOY_CELLS * 8)

#define ENVQ_TOY_CELL_WALK  0
#define ENVQ_TOY_CELL_WALL  1
#define ENVQ_TOY_CELL_LEDGE 2

/* Host test ids the world implements (AGES_ENVQ_REQ_HOST_TEST filter). */
#define ENVQ_TOY_HOST_FORWARD  1u /* value = forward coordinate in metres */
#define ENVQ_TOY_HOST_CHECKER  2u /* bool: even checkerboard square */

#define ENVQ_TOY_SIGHT_CHANNEL 1u

typedef struct envq_toy_v {
    double f, r, u;
} envq_toy_v;

typedef struct envq_toy_box {
    envq_toy_v c, h;   /* centre and half extents */
    uint64_t   owner;  /* entity whose collider this is, 0 = static */
    uint32_t   channels;
    uint32_t   blocking;
} envq_toy_box;

typedef struct envq_toy_volume {
    uint32_t   set;
    uint32_t   _pad0;
    envq_toy_v c, h;
} envq_toy_volume;

typedef struct envq_toy_floor {
    double  f0, r0; /* min corner */
    double  cell;
    double  height;
    int32_t nf, nr;
    uint8_t kind[ENVQ_TOY_CELLS];
    float   lift[ENVQ_TOY_CELLS]; /* added to height */
} envq_toy_floor;

typedef struct envq_toy_world {
    ages_space      space;
    uint32_t        box_count, volume_count, floor_count;
    envq_toy_box    boxes[ENVQ_TOY_MAX_BOXES];
    envq_toy_volume volumes[ENVQ_TOY_MAX_VOLUMES];
    envq_toy_floor  floors[ENVQ_TOY_MAX_FLOORS];
    uint64_t        answered[AGES_ENVQ_REQ_KIND_COUNT];
    uint64_t        los_answered;
    /* A* scratch */
    float   g[ENVQ_TOY_CELLS];
    int32_t parent[ENVQ_TOY_CELLS];
    uint8_t state[ENVQ_TOY_CELLS];
    int32_t heap_cell[ENVQ_TOY_HEAP];
    float   heap_key[ENVQ_TOY_HEAP];
    int32_t path[ENVQ_TOY_CELLS];
    int32_t heap_count;
} envq_toy_world;

/* ---- space mapping ---------------------------------------------------------- */
static inline envq_toy_v envq_toy_vec(double f, double r, double u)
{
    envq_toy_v v;
    v.f = f;
    v.r = r;
    v.u = u;
    return v;
}

static inline double envq_toy_snap(double x)
{
    /* NaN and huge values stay as they are: no geometry matches them. */
    return (x > -1.0e9 && x < 1.0e9) ? floor(x * 1024.0 + 0.5) / 1024.0 : x;
}

static inline double envq_toy_dot3(ages_vec3 a, ages_vec3 b)
{
    return (double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z;
}

/* Canonical position (metres) of a host position. */
static inline envq_toy_v envq_toy_from_host(const ages_space* s, ages_vec3 p)
{
    const double k = s->meters_per_unit;
    return envq_toy_vec(envq_toy_snap(envq_toy_dot3(p, s->forward) * k), envq_toy_snap(envq_toy_dot3(p, s->right) * k),
                        envq_toy_snap(envq_toy_dot3(p, s->up) * k));
}

/* Host direction of a canonical direction (no unit scale). */
static inline ages_vec3 envq_toy_dir(const ages_space* s, double f, double r, double u)
{
    ages_vec3 out;
    out.x = (float)(s->forward.x * f + s->right.x * r + s->up.x * u);
    out.y = (float)(s->forward.y * f + s->right.y * r + s->up.y * u);
    out.z = (float)(s->forward.z * f + s->right.z * r + s->up.z * u);
    return out;
}

/* Host position of a canonical position (metres). */
static inline ages_vec3 envq_toy_to_host(const ages_space* s, envq_toy_v p)
{
    const double k = 1.0 / s->meters_per_unit;
    return envq_toy_dir(s, p.f * k, p.r * k, p.u * k);
}

static inline ages_vec3 envq_toy_pos(const ages_space* s, double f, double r, double u)
{
    return envq_toy_to_host(s, envq_toy_vec(f, r, u));
}

/* A length in metres, in host units. */
static inline float envq_toy_len(const ages_space* s, double metres) { return (float)(metres / s->meters_per_unit); }

/* Host rotation by `radians` about up, measured from forward towards right. */
static inline ages_quat envq_toy_yaw(const ages_space* s, double radians)
{
    /* A right-hand-rule turn about up moves forward towards cross(up, forward):
     * flip the sign when that is not `right`. */
    const double cx = (double)s->up.y * s->forward.z - (double)s->up.z * s->forward.y;
    const double cy = (double)s->up.z * s->forward.x - (double)s->up.x * s->forward.z;
    const double cz = (double)s->up.x * s->forward.y - (double)s->up.y * s->forward.x;
    const double side = cx * s->right.x + cy * s->right.y + cz * s->right.z;
    const double half = (side < 0.0 ? -radians : radians) * 0.5;
    const double sn = sin(half);
    ages_quat q;
    q.x = (float)(s->up.x * sn);
    q.y = (float)(s->up.y * sn);
    q.z = (float)(s->up.z * sn);
    q.w = (float)cos(half);
    return q;
}

static inline ages_vec3 envq_toy_rotate(ages_quat q, ages_vec3 v)
{
    const float tx = 2.0f * (q.y * v.z - q.z * v.y);
    const float ty = 2.0f * (q.z * v.x - q.x * v.z);
    const float tz = 2.0f * (q.x * v.y - q.y * v.x);
    ages_vec3 out;
    out.x = v.x + q.w * tx + (q.y * tz - q.z * ty);
    out.y = v.y + q.w * ty + (q.z * tx - q.x * tz);
    out.z = v.z + q.w * tz + (q.x * ty - q.y * tx);
    return out;
}

/* ---- building --------------------------------------------------------------- */
static inline void envq_toy_init(envq_toy_world* w, const ages_space* space)
{
    memset(w, 0, sizeof *w);
    w->space = *space;
}

static inline int envq_toy_add_box(envq_toy_world* w, envq_toy_v c, envq_toy_v h, uint64_t owner)
{
    if (w->box_count >= ENVQ_TOY_MAX_BOXES) return -1;
    envq_toy_box* b = &w->boxes[w->box_count];
    b->c = c;
    b->h = h;
    b->owner = owner;
    b->channels = 0xffffffffu;
    b->blocking = 1;
    return (int)w->box_count++;
}

/* Moves the collider of `owner` (the first box it owns), adding it if needed. */
static inline void envq_toy_set_collider(envq_toy_world* w, uint64_t owner, envq_toy_v c, envq_toy_v h)
{
    for (uint32_t i = 0; i < w->box_count; ++i)
        if (w->boxes[i].owner == owner) {
            w->boxes[i].c = c;
            w->boxes[i].h = h;
            return;
        }
    envq_toy_add_box(w, c, h, owner);
}

static inline void envq_toy_add_volume(envq_toy_world* w, uint32_t set, envq_toy_v c, envq_toy_v h)
{
    if (w->volume_count >= ENVQ_TOY_MAX_VOLUMES) return;
    envq_toy_volume* v = &w->volumes[w->volume_count++];
    v->set = set;
    v->c = c;
    v->h = h;
}

static inline void envq_toy_add_floor(envq_toy_world* w, double f0, double r0, double cell, int nf, int nr, double height)
{
    if (w->floor_count >= ENVQ_TOY_MAX_FLOORS || nf > ENVQ_TOY_SIDE || nr > ENVQ_TOY_SIDE) return;
    envq_toy_floor* fl = &w->floors[w->floor_count++];
    memset(fl, 0, sizeof *fl);
    fl->f0 = f0;
    fl->r0 = r0;
    fl->cell = cell;
    fl->nf = nf;
    fl->nr = nr;
    fl->height = height;
}

/* Marks every cell of a floor whose centre lies in the rectangle. */
static inline void envq_toy_mark(envq_toy_world* w, uint32_t floor_index, double fmin, double rmin, double fmax,
                                 double rmax, uint8_t kind, float lift)
{
    envq_toy_floor* fl = &w->floors[floor_index];
    for (int i = 0; i < fl->nf; ++i)
        for (int j = 0; j < fl->nr; ++j) {
            const double f = fl->f0 + (i + 0.5) * fl->cell;
            const double r = fl->r0 + (j + 0.5) * fl->cell;
            if (f < fmin || f > fmax || r < rmin || r > rmax) continue;
            fl->kind[i * ENVQ_TOY_SIDE + j] = kind;
            fl->lift[i * ENVQ_TOY_SIDE + j] = lift;
        }
}

/* A wall: a box on the ground that also blocks navigation (with agent radius). */
static inline void envq_toy_add_wall(envq_toy_world* w, double f, double r, double half_f, double half_r, double height)
{
    const double agent = 0.25;
    envq_toy_add_box(w, envq_toy_vec(f, r, height * 0.5), envq_toy_vec(half_f, half_r, height * 0.5), 0);
    envq_toy_mark(w, 0, f - half_f - agent, r - half_r - agent, f + half_f + agent, r + half_r + agent,
                  ENVQ_TOY_CELL_WALL, 0.0f);
}

/* The shared test arena: 40 x 40 m centred on the origin, cover walls, a pit
 * (ledge cells), a raised walkway on a second floor and a volume set 7. */
static inline void envq_toy_build_arena(envq_toy_world* w, const ages_space* space)
{
    envq_toy_init(w, space);
    envq_toy_add_floor(w, -20.0, -20.0, 0.5, 80, 80, 0.0);
    /* The ground, just under the navigation floor so ground-level traces miss it. */
    envq_toy_add_box(w, envq_toy_vec(0.0, 0.0, -0.55), envq_toy_vec(20.0, 20.0, 0.5), 0);
    static const double walls[][4] = {/* f, r, half_f, half_r */
        {6.0, 0.0, 0.25, 3.0},  {-5.0, 4.0, 2.0, 0.25},   {0.0, -7.0, 3.0, 0.25},   {10.0, 8.0, 0.25, 2.0},
        {-9.0, -6.0, 0.25, 2.5}, {3.0, 10.0, 2.5, 0.25},  {-12.0, 9.0, 0.25, 3.0},  {13.0, -9.0, 2.0, 0.25},
        {-3.0, -14.0, 0.25, 2.0}, {-14.0, -2.0, 2.0, 0.25}, {15.0, 3.0, 0.25, 2.5}, {8.0, -15.0, 0.25, 2.0},
    };
    for (uint32_t i = 0; i < sizeof walls / sizeof walls[0]; ++i)
        envq_toy_add_wall(w, walls[i][0], walls[i][1], walls[i][2], walls[i][3], 2.0);
    envq_toy_mark(w, 0, -2.0, 13.0, 4.0, 17.0, ENVQ_TOY_CELL_LEDGE, 0.0f);
    envq_toy_add_floor(w, -18.0, 14.0, 0.5, 20, 8, 3.0);
    envq_toy_add_volume(w, 7u, envq_toy_vec(5.0, 5.0, 1.0), envq_toy_vec(3.0, 3.0, 2.0));
    envq_toy_add_volume(w, 7u, envq_toy_vec(-8.0, -8.0, 1.0), envq_toy_vec(2.0, 2.0, 2.0));
}

/* ---- sweeps ------------------------------------------------------------------ */
static inline double envq_toy_get(envq_toy_v v, int axis) { return axis == 0 ? v.f : axis == 1 ? v.r : v.u; }

/* Sphere of radius `rad` (0 = a point) moving a -> b against one box: first t in
 * [0, 1] where its distance to the box is <= rad. The squared distance of a
 * point moving on a line to a box is piecewise quadratic, so this is exact. */
static inline int envq_toy_sphere_box(envq_toy_v a, envq_toy_v b, double rad, envq_toy_v c, envq_toy_v h, double* out_t)
{
    double ts[8];
    int n = 0;
    ts[n++] = 0.0;
    ts[n++] = 1.0;
    for (int i = 0; i < 3; ++i) {
        const double p = envq_toy_get(a, i) - envq_toy_get(c, i), v = envq_toy_get(b, i) - envq_toy_get(a, i);
        if (v == 0.0) continue;
        for (int side = -1; side <= 1; side += 2) {
            const double t = (side * envq_toy_get(h, i) - p) / v;
            if (t > 0.0 && t < 1.0) ts[n++] = t;
        }
    }
    for (int i = 1; i < n; ++i) { /* sort */
        const double x = ts[i];
        int j = i - 1;
        while (j >= 0 && ts[j] > x) {
            ts[j + 1] = ts[j];
            --j;
        }
        ts[j + 1] = x;
    }
    for (int k = 0; k + 1 < n; ++k) {
        const double t0 = ts[k], t1 = ts[k + 1], mid = 0.5 * (t0 + t1);
        double qa = 0.0, qb = 0.0, qc = -rad * rad;
        for (int i = 0; i < 3; ++i) {
            const double p = envq_toy_get(a, i) - envq_toy_get(c, i), v = envq_toy_get(b, i) - envq_toy_get(a, i);
            const double at = p + v * mid, he = envq_toy_get(h, i);
            if (at >= -he && at <= he) continue;
            const double off = at > 0.0 ? p - he : p + he;
            qa += v * v;
            qb += 2.0 * v * off;
            qc += off * off;
        }
        if ((qa * t0 + qb) * t0 + qc <= 1e-12) {
            *out_t = t0;
            return 1;
        }
        if (qa > 0.0) {
            const double disc = qb * qb - 4.0 * qa * qc;
            if (disc >= 0.0) {
                const double t = (-qb - sqrt(disc)) / (2.0 * qa);
                if (t >= t0 && t <= t1) {
                    *out_t = t;
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Oriented box (axes[i], half extents ext) moving a -> b against one box, by
 * separating axes: the latest entry over the axes, if before the first exit. */
static inline int envq_toy_obb_box(envq_toy_v a, envq_toy_v b, const envq_toy_v axes[3], envq_toy_v ext, envq_toy_v c,
                                   envq_toy_v h, double* out_t)
{
    double enter = 0.0, leave = 1.0;
    for (int k = 0; k < 15; ++k) {
        envq_toy_v n;
        if (k < 3) {
            n = envq_toy_vec(k == 0, k == 1, k == 2);
        } else if (k < 6) {
            n = axes[k - 3];
        } else {
            const int i = (k - 6) / 3, j = (k - 6) % 3;
            const envq_toy_v e = envq_toy_vec(i == 0, i == 1, i == 2), x = axes[j];
            n = envq_toy_vec(e.r * x.u - e.u * x.r, e.u * x.f - e.f * x.u, e.f * x.r - e.r * x.f);
        }
        if (n.f * n.f + n.r * n.r + n.u * n.u < 1e-8) continue;
        double radius = h.f * fabs(n.f) + h.r * fabs(n.r) + h.u * fabs(n.u);
        for (int j = 0; j < 3; ++j)
            radius += envq_toy_get(ext, j) * fabs(axes[j].f * n.f + axes[j].r * n.r + axes[j].u * n.u);
        const double s = (a.f - c.f) * n.f + (a.r - c.r) * n.r + (a.u - c.u) * n.u;
        const double v = (b.f - a.f) * n.f + (b.r - a.r) * n.r + (b.u - a.u) * n.u;
        if (fabs(v) < 1e-12) {
            if (fabs(s) > radius) return 0;
            continue;
        }
        double t0 = (-radius - s) / v, t1 = (radius - s) / v;
        if (t0 > t1) {
            const double x = t0;
            t0 = t1;
            t1 = x;
        }
        if (t0 > enter) enter = t0;
        if (t1 < leave) leave = t1;
        if (enter > leave) return 0;
    }
    *out_t = enter;
    return 1;
}

/* Nearest hit of a swept shape. `shape` is an AGES_ENVQ_SHAPE_*, `ext` the half
 * extents in metres. A zero-length sweep is an overlap test. */
static inline int envq_toy_sweep(const envq_toy_world* w, int shape, envq_toy_v a, envq_toy_v b, envq_toy_v ext,
                                 const envq_toy_v axes[3], uint32_t channel, int only_blocking, uint64_t ignore_a,
                                 uint64_t ignore_b, double* out_t, uint64_t* out_owner)
{
    int hit = 0;
    double best = 2.0;
    uint64_t owner = 0;
    for (uint32_t i = 0; i < w->box_count; ++i) {
        const envq_toy_box* box = &w->boxes[i];
        if (box->owner != 0 && (box->owner == ignore_a || box->owner == ignore_b)) continue;
        if (channel != 0 && (box->channels & channel) == 0) continue;
        if (only_blocking && !box->blocking) continue;
        double t = 0.0;
        int h = 0;
        if (shape == AGES_ENVQ_SHAPE_BOX) {
            h = envq_toy_obb_box(a, b, axes, ext, box->c, box->h, &t);
        } else if (shape == AGES_ENVQ_SHAPE_SPHERE) {
            h = envq_toy_sphere_box(a, b, ext.f, box->c, box->h, &t);
        } else if (shape == AGES_ENVQ_SHAPE_CAPSULE) {
            /* Upright capsule: grow the box by the straight half length. */
            envq_toy_v grown = box->h;
            grown.u += ext.u > ext.f ? ext.u - ext.f : 0.0;
            h = envq_toy_sphere_box(a, b, ext.f, box->c, grown, &t);
        } else {
            h = envq_toy_sphere_box(a, b, 0.0, box->c, box->h, &t);
        }
        if (h && t < best) {
            hit = 1;
            best = t;
            owner = box->owner;
        }
    }
    if (out_t) *out_t = best;
    if (out_owner) *out_owner = owner;
    return hit;
}

/* ---- navigation --------------------------------------------------------------- */
static inline envq_toy_v envq_toy_cell_centre(const envq_toy_floor* fl, int i, int j)
{
    return envq_toy_vec(fl->f0 + (i + 0.5) * fl->cell, fl->r0 + (j + 0.5) * fl->cell,
                        fl->height + fl->lift[i * ENVQ_TOY_SIDE + j]);
}

static inline int envq_toy_walkable(const envq_toy_floor* fl, int i, int j)
{
    return i >= 0 && j >= 0 && i < fl->nf && j < fl->nr && fl->kind[i * ENVQ_TOY_SIDE + j] == ENVQ_TOY_CELL_WALK;
}

static inline int envq_toy_index(double x, double x0, double cell)
{
    const double k = floor((x - x0) / cell);
    return k < -1.0 ? -1 : k > ENVQ_TOY_SIDE ? ENVQ_TOY_SIDE : k == k ? (int)k : -1;
}

/* Nearest walkable cell centre within the extents (half sizes, metres). */
static inline int envq_toy_project(const envq_toy_world* w, envq_toy_v p, envq_toy_v extent, envq_toy_v* out)
{
    int found = 0;
    double best = 0.0;
    for (uint32_t n = 0; n < w->floor_count; ++n) {
        const envq_toy_floor* fl = &w->floors[n];
        int i0 = envq_toy_index(p.f - extent.f, fl->f0, fl->cell), i1 = envq_toy_index(p.f + extent.f, fl->f0, fl->cell);
        int j0 = envq_toy_index(p.r - extent.r, fl->r0, fl->cell), j1 = envq_toy_index(p.r + extent.r, fl->r0, fl->cell);
        for (int i = i0 < 0 ? 0 : i0; i <= i1 && i < fl->nf; ++i)
            for (int j = j0 < 0 ? 0 : j0; j <= j1 && j < fl->nr; ++j) {
                if (!envq_toy_walkable(fl, i, j)) continue;
                const envq_toy_v c = envq_toy_cell_centre(fl, i, j);
                const double df = c.f - p.f, dr = c.r - p.r, du = c.u - p.u;
                if (fabs(df) > extent.f || fabs(dr) > extent.r || fabs(du) > extent.u) continue;
                const double d = df * df + dr * dr + du * du;
                if (!found || d < best) {
                    found = 1;
                    best = d;
                    *out = c;
                }
            }
    }
    return found;
}

static inline int envq_toy_floor_of(const envq_toy_world* w, envq_toy_v p)
{
    int best = -1;
    double best_d = 0.0;
    for (uint32_t n = 0; n < w->floor_count; ++n) {
        const envq_toy_floor* fl = &w->floors[n];
        if (p.f < fl->f0 || p.r < fl->r0 || p.f > fl->f0 + fl->nf * fl->cell || p.r > fl->r0 + fl->nr * fl->cell) continue;
        const double d = fabs(p.u - fl->height);
        if (best < 0 || d < best_d) {
            best = (int)n;
            best_d = d;
        }
    }
    return best;
}

/* Walks the grid from a towards b. Returns 1 if a cell that is not walkable (or
 * the floor's edge) stops it; *stop is where, *stop_kind what. */
static inline int envq_toy_raycast(const envq_toy_world* w, envq_toy_v a, envq_toy_v b, envq_toy_v* stop, int* stop_kind)
{
    const int n = envq_toy_floor_of(w, a);
    if (n < 0) {
        *stop = a;
        *stop_kind = ENVQ_TOY_CELL_WALL;
        return 1;
    }
    const envq_toy_floor* fl = &w->floors[n];
    int i = envq_toy_index(a.f, fl->f0, fl->cell), j = envq_toy_index(a.r, fl->r0, fl->cell);
    const double df = b.f - a.f, dr = b.r - a.r;
    const int si = df > 0 ? 1 : -1, sj = dr > 0 ? 1 : -1;
    const double never = 1e30;
    double next_f = df == 0 ? never : (fl->f0 + (i + (si > 0)) * fl->cell - a.f) / df;
    double next_r = dr == 0 ? never : (fl->r0 + (j + (sj > 0)) * fl->cell - a.r) / dr;
    const double step_f = df == 0 ? never : fl->cell / fabs(df), step_r = dr == 0 ? never : fl->cell / fabs(dr);
    double t = 0.0, u = fl->height;
    for (int guard = 0; guard < 4 * ENVQ_TOY_SIDE; ++guard) {
        if (!envq_toy_walkable(fl, i, j)) {
            *stop = envq_toy_vec(a.f + df * t, a.r + dr * t, u);
            *stop_kind = (i >= 0 && j >= 0 && i < fl->nf && j < fl->nr) ? fl->kind[i * ENVQ_TOY_SIDE + j]
                                                                         : ENVQ_TOY_CELL_WALL;
            return 1;
        }
        u = fl->height + fl->lift[i * ENVQ_TOY_SIDE + j];
        const double next = next_f < next_r ? next_f : next_r;
        if (next >= 1.0) break;
        t = next;
        if (next_f < next_r) {
            i += si;
            next_f += step_f;
        } else {
            j += sj;
            next_r += step_r;
        }
    }
    *stop = envq_toy_vec(b.f, b.r, u);
    *stop_kind = ENVQ_TOY_CELL_WALK;
    return 0;
}

/* The walkable cell holding p, or the nearest walkable neighbour. */
static inline int envq_toy_nav_cell(const envq_toy_floor* fl, envq_toy_v p)
{
    const int i = envq_toy_index(p.f, fl->f0, fl->cell), j = envq_toy_index(p.r, fl->r0, fl->cell);
    if (envq_toy_walkable(fl, i, j)) return i * ENVQ_TOY_SIDE + j;
    int best = -1;
    double best_d = 0.0;
    for (int di = -1; di <= 1; ++di)
        for (int dj = -1; dj <= 1; ++dj) {
            if (!envq_toy_walkable(fl, i + di, j + dj)) continue;
            const envq_toy_v c = envq_toy_cell_centre(fl, i + di, j + dj);
            const double d = (c.f - p.f) * (c.f - p.f) + (c.r - p.r) * (c.r - p.r);
            if (best < 0 || d < best_d) {
                best = (i + di) * ENVQ_TOY_SIDE + j + dj;
                best_d = d;
            }
        }
    return best;
}

static inline void envq_toy_heap_push(envq_toy_world* w, int32_t cell, float key)
{
    if (w->heap_count >= ENVQ_TOY_HEAP) return;
    int k = w->heap_count++;
    while (k > 0) {
        const int p = (k - 1) / 2;
        if (w->heap_key[p] < key || (w->heap_key[p] == key && w->heap_cell[p] < cell)) break;
        w->heap_key[k] = w->heap_key[p];
        w->heap_cell[k] = w->heap_cell[p];
        k = p;
    }
    w->heap_key[k] = key;
    w->heap_cell[k] = cell;
}

static inline int32_t envq_toy_heap_pop(envq_toy_world* w)
{
    const int32_t top = w->heap_cell[0];
    const int n = --w->heap_count;
    const float key = w->heap_key[n];
    const int32_t cell = w->heap_cell[n];
    int k = 0;
    for (;;) {
        int c = 2 * k + 1;
        if (c >= n) break;
        if (c + 1 < n && (w->heap_key[c + 1] < w->heap_key[c] ||
                          (w->heap_key[c + 1] == w->heap_key[c] && w->heap_cell[c + 1] < w->heap_cell[c])))
            ++c;
        if (key < w->heap_key[c] || (key == w->heap_key[c] && cell < w->heap_cell[c])) break;
        w->heap_key[k] = w->heap_key[c];
        w->heap_cell[k] = w->heap_cell[c];
        k = c;
    }
    w->heap_key[k] = key;
    w->heap_cell[k] = cell;
    return top;
}

static inline double envq_toy_dist(envq_toy_v a, envq_toy_v b)
{
    return sqrt((a.f - b.f) * (a.f - b.f) + (a.r - b.r) * (a.r - b.r) + (a.u - b.u) * (a.u - b.u));
}

/* Shortest path a -> b on one floor (8 neighbours, no corner cutting, steps of
 * at most 0.5 m). No partial paths. Returns its length in metres, or -1. A limit
 * above 0 stops the search once no path that short can exist. */
static inline double envq_toy_path(envq_toy_world* w, envq_toy_v a, envq_toy_v b, double limit)
{
    const int na = envq_toy_floor_of(w, a), nb = envq_toy_floor_of(w, b);
    if (na < 0 || na != nb) return -1.0;
    const envq_toy_floor* fl = &w->floors[na];
    if (fabs(a.u - fl->height) > 2.0 || fabs(b.u - fl->height) > 2.0) return -1.0;
    const int start = envq_toy_nav_cell(fl, a), goal = envq_toy_nav_cell(fl, b);
    if (start < 0 || goal < 0) return -1.0;
    if (start == goal) return envq_toy_dist(a, b);
    memset(w->state, 0, sizeof w->state);
    w->heap_count = 0;
    const int gi = goal / ENVQ_TOY_SIDE, gj = goal % ENVQ_TOY_SIDE;
    w->g[start] = 0.0f;
    w->parent[start] = -1;
    w->state[start] = 1;
    envq_toy_heap_push(w, start, 0.0f);
    int found = 0;
    while (w->heap_count > 0) {
        const float key = w->heap_key[0];
        /* Cell paths overshoot the true end points by less than two cells. */
        if (limit > 0.0 && key > (float)(limit + 2.0 * fl->cell)) break;
        const int32_t cur = envq_toy_heap_pop(w);
        if (w->state[cur] == 2) continue;
        w->state[cur] = 2;
        if (cur == goal) {
            found = 1;
            break;
        }
        const int ci = cur / ENVQ_TOY_SIDE, cj = cur % ENVQ_TOY_SIDE;
        for (int di = -1; di <= 1; ++di)
            for (int dj = -1; dj <= 1; ++dj) {
                const int i = ci + di, j = cj + dj;
                if ((di == 0 && dj == 0) || !envq_toy_walkable(fl, i, j)) continue;
                if (di != 0 && dj != 0 && (!envq_toy_walkable(fl, i, cj) || !envq_toy_walkable(fl, ci, j))) continue;
                const int32_t next = i * ENVQ_TOY_SIDE + j;
                if (w->state[next] == 2 || fabs((double)fl->lift[next] - fl->lift[cur]) > 0.5) continue;
                const float step = (float)((di != 0 && dj != 0 ? 1.4142135623730951 : 1.0) * fl->cell);
                const float g = w->g[cur] + step;
                if (w->state[next] == 1 && w->g[next] <= g) continue;
                w->g[next] = g;
                w->parent[next] = cur;
                w->state[next] = 1;
                const int ai = i > gi ? i - gi : gi - i, aj = j > gj ? j - gj : gj - j;
                const double octile = (ai > aj ? ai + 0.41421356237309515 * aj : aj + 0.41421356237309515 * ai) * fl->cell;
                envq_toy_heap_push(w, next, g + (float)octile);
            }
    }
    if (!found) return -1.0;
    int n = 0;
    for (int32_t c = goal; c >= 0 && n < ENVQ_TOY_CELLS; c = w->parent[c]) w->path[n++] = c;
    double length = 0.0;
    envq_toy_v at = a;
    for (int k = n - 2; k >= 1; --k) {
        const envq_toy_v c = envq_toy_cell_centre(fl, w->path[k] / ENVQ_TOY_SIDE, w->path[k] % ENVQ_TOY_SIDE);
        length += envq_toy_dist(at, c);
        at = c;
    }
    return length + envq_toy_dist(at, b);
}

static inline int envq_toy_in_volumes(const envq_toy_world* w, uint32_t set, envq_toy_v p, int* out_empty)
{
    int inside = 0, any = 0;
    for (uint32_t i = 0; i < w->volume_count; ++i) {
        const envq_toy_volume* v = &w->volumes[i];
        if (v->set != set) continue;
        any = 1;
        inside |= fabs(p.f - v->c.f) <= v->h.f && fabs(p.r - v->c.r) <= v->h.r && fabs(p.u - v->c.u) <= v->h.u;
    }
    *out_empty = !any;
    return inside;
}

/* ---- answering --------------------------------------------------------------- */
static inline void envq_toy_answer_one(envq_toy_world* w, const ages_envq_host_request* q, ages_envq_host_result* res)
{
    const ages_space* s = &w->space;
    const double k = s->meters_per_unit;
    const envq_toy_v a = envq_toy_from_host(s, q->a), b = envq_toy_from_host(s, q->b);
    /* extent is in the shape frame: x forward, y side, z up. */
    const envq_toy_v ext = envq_toy_vec(envq_toy_snap(q->extent.x * k), envq_toy_snap(q->extent.y * k),
                                        envq_toy_snap(q->extent.z * k));
    envq_toy_v axes[3];
    ages_quat rot = q->rot;
    if (!(rot.x * rot.x + rot.y * rot.y + rot.z * rot.z + rot.w * rot.w > 0.5f)) {
        rot.x = rot.y = rot.z = 0.0f;
        rot.w = 1.0f;
    }
    for (int i = 0; i < 3; ++i) {
        const ages_vec3 d = envq_toy_rotate(rot, i == 0 ? s->forward : i == 1 ? s->right : s->up);
        axes[i] = envq_toy_vec(envq_toy_snap(envq_toy_dot3(d, s->forward)), envq_toy_snap(envq_toy_dot3(d, s->right)),
                               envq_toy_snap(envq_toy_dot3(d, s->up)));
    }
    const int only_blocking = (q->flags & AGES_ENVQ_TRACE_ONLY_BLOCKING) != 0;
    memset(res, 0, sizeof *res);
    res->pos = q->b;
    if (q->kind > 0 && q->kind < AGES_ENVQ_REQ_KIND_COUNT) ++w->answered[q->kind];
    switch (q->kind) {
    case AGES_ENVQ_REQ_TRACE_TEST:
    case AGES_ENVQ_REQ_TRACE_HIT: {
        double t = 1.0;
        res->hit = (uint32_t)envq_toy_sweep(w, q->shape, a, b, ext, axes, q->channel, 0, q->ignore_a, q->ignore_b, &t, 0);
        if (res->hit)
            res->pos = envq_toy_to_host(s, envq_toy_vec(a.f + (b.f - a.f) * t, a.r + (b.r - a.r) * t, a.u + (b.u - a.u) * t));
        break;
    }
    case AGES_ENVQ_REQ_OVERLAP: {
        const int shape = q->shape == AGES_ENVQ_OVERLAP_BOX      ? AGES_ENVQ_SHAPE_BOX
                          : q->shape == AGES_ENVQ_OVERLAP_SPHERE ? AGES_ENVQ_SHAPE_SPHERE
                                                                 : AGES_ENVQ_SHAPE_CAPSULE;
        res->hit = (uint32_t)envq_toy_sweep(w, shape, a, a, ext, axes, q->channel, only_blocking, q->ignore_a,
                                            q->ignore_b, 0, 0);
        res->pos = q->a;
        break;
    }
    case AGES_ENVQ_REQ_NAV_PROJECT: {
        envq_toy_v p = a;
        res->hit = (uint32_t)envq_toy_project(w, a, ext, &p);
        res->pos = res->hit ? envq_toy_to_host(s, p) : q->a;
        break;
    }
    case AGES_ENVQ_REQ_NAV_RAYCAST:
    case AGES_ENVQ_REQ_NAV_LEDGES: {
        envq_toy_v stop;
        int kind = ENVQ_TOY_CELL_WALK;
        const int hit = envq_toy_raycast(w, a, b, &stop, &kind);
        /* Ledges: hit = keep the point (a wall or open ground), 0 = drop it. */
        if (q->kind == AGES_ENVQ_REQ_NAV_RAYCAST) res->hit = (uint32_t)hit;
        else res->hit = !hit || kind != ENVQ_TOY_CELL_LEDGE;
        if (hit) res->pos = envq_toy_to_host(s, stop);
        break;
    }
    case AGES_ENVQ_REQ_PATH: {
        const double max_m = q->max_distance > 0.0f ? q->max_distance * k : 0.0;
        const double length = envq_toy_path(w, a, b, max_m);
        res->hit = length >= 0.0 && (max_m <= 0.0 || length <= max_m);
        res->value = res->hit ? (float)(length / k) : 0.0f;
        break;
    }
    case AGES_ENVQ_REQ_VOLUME: {
        int empty = 0;
        res->hit = (uint32_t)envq_toy_in_volumes(w, q->filter, a, &empty);
        if (empty) res->flags = AGES_ENVQ_RESF_SKIP;
        res->pos = q->a;
        break;
    }
    case AGES_ENVQ_REQ_HOST_TEST: {
        res->pos = q->a;
        if (q->filter == ENVQ_TOY_HOST_FORWARD) res->value = (float)a.f;
        else if (q->filter == ENVQ_TOY_HOST_CHECKER)
            res->hit = fmod(fabs(floor(a.f * 0.5) + floor(a.r * 0.5)), 2.0) < 0.5;
        else res->flags = AGES_ENVQ_RESF_SKIP;
        break;
    }
    default: res->flags = AGES_ENVQ_RESF_SKIP; break;
    }
}

/* results[i] answers requests[i]. */
static inline void envq_toy_answer(envq_toy_world* w, const ages_envq_host_request* requests, uint32_t count,
                                   ages_envq_host_result* results)
{
    for (uint32_t i = 0; i < count; ++i) envq_toy_answer_one(w, &requests[i], &results[i]);
}

static inline void envq_toy_answer_los(envq_toy_world* w, const ages_envq_los_request* requests, uint32_t count,
                                       ages_envq_los_result* results)
{
    const ages_space* s = &w->space;
    const envq_toy_v none = envq_toy_vec(0.0, 0.0, 0.0);
    const envq_toy_v axes[3] = {envq_toy_vec(1, 0, 0), envq_toy_vec(0, 1, 0), envq_toy_vec(0, 0, 1)};
    for (uint32_t i = 0; i < count; ++i) {
        const ages_envq_los_request* q = &requests[i];
        ages_envq_los_result* res = &results[i];
        memset(res, 0, sizeof *res);
        uint64_t owner = 0;
        res->hit = (uint32_t)envq_toy_sweep(w, AGES_ENVQ_SHAPE_LINE, envq_toy_from_host(s, q->from),
                                            envq_toy_from_host(s, q->to), none, axes, q->channel, 0, q->ignore_entity,
                                            0, 0, &owner);
        res->hit_entity = owner;
        if (q->flags & AGES_ENVQ_LOS_HOST_VISIBILITY) {
            res->visible = !res->hit || owner == q->target_entity;
            res->seen_location = q->to;
            res->strength = 1.0f;
        }
        ++w->los_answered;
    }
}

/* ---- self check --------------------------------------------------------------- */
/* Returns the number of failed expectations (0 = the world is sound). `scratch`
 * is overwritten. */
static inline int envq_toy_selfcheck(envq_toy_world* scratch, const ages_space* space)
{
    envq_toy_world* w = scratch;
    int bad = 0;
    double t = 0.0;
    uint64_t owner = 0;
    const envq_toy_v axes[3] = {envq_toy_vec(1, 0, 0), envq_toy_vec(0, 1, 0), envq_toy_vec(0, 0, 1)};
    /* A 45 degree frame about up. */
    const double d = 0.70710678118654757;
    const envq_toy_v turned[3] = {envq_toy_vec(d, d, 0), envq_toy_vec(-d, d, 0), envq_toy_vec(0, 0, 1)};
    envq_toy_init(w, space);
    envq_toy_add_box(w, envq_toy_vec(5.0, 0.0, 1.0), envq_toy_vec(1.0, 1.0, 1.0), 9);
    const envq_toy_v from = envq_toy_vec(0, 0, 1), to = envq_toy_vec(10, 0, 1);
#define ENVQ_TOY_EXPECT(c) bad += !(c)
    ENVQ_TOY_EXPECT(envq_toy_sweep(w, AGES_ENVQ_SHAPE_LINE, from, to, envq_toy_vec(0, 0, 0), axes, 0, 0, 0, 0, &t, &owner));
    ENVQ_TOY_EXPECT(fabs(t - 0.4) < 1e-9 && owner == 9);
    ENVQ_TOY_EXPECT(!envq_toy_sweep(w, AGES_ENVQ_SHAPE_LINE, from, to, envq_toy_vec(0, 0, 0), axes, 0, 0, 9, 0, &t, 0));
    ENVQ_TOY_EXPECT(envq_toy_sweep(w, AGES_ENVQ_SHAPE_SPHERE, from, to, envq_toy_vec(0.5, 0, 0), axes, 0, 0, 0, 0, &t, 0));
    ENVQ_TOY_EXPECT(fabs(t - 0.35) < 1e-9);
    /* Passing the box's edge diagonally: 0.5 clear of the face, inside rounded corner reach. */
    ENVQ_TOY_EXPECT(!envq_toy_sweep(w, AGES_ENVQ_SHAPE_SPHERE, envq_toy_vec(0, 1.8, 2.8), envq_toy_vec(10, 1.8, 2.8),
                                    envq_toy_vec(1.0, 0, 0), axes, 0, 0, 0, 0, &t, 0));
    ENVQ_TOY_EXPECT(envq_toy_sweep(w, AGES_ENVQ_SHAPE_BOX, from, to, envq_toy_vec(0.5, 0.5, 0.5), axes, 0, 0, 0, 0, &t, 0));
    ENVQ_TOY_EXPECT(fabs(t - 0.35) < 1e-9);
    /* Turned 45 degrees the same box reaches its half diagonal ahead. */
    ENVQ_TOY_EXPECT(envq_toy_sweep(w, AGES_ENVQ_SHAPE_BOX, from, to, envq_toy_vec(0.5, 0.5, 0.5), turned, 0, 0, 0, 0, &t, 0));
    ENVQ_TOY_EXPECT(fabs(t - (4.0 - d) / 10.0) < 1e-9);
    ENVQ_TOY_EXPECT(envq_toy_sweep(w, AGES_ENVQ_SHAPE_CAPSULE, envq_toy_vec(0, 0, 3.0), envq_toy_vec(10, 0, 3.0),
                                   envq_toy_vec(0.25, 0, 1.5), axes, 0, 0, 0, 0, &t, 0));
    ENVQ_TOY_EXPECT(!envq_toy_sweep(w, AGES_ENVQ_SHAPE_CAPSULE, envq_toy_vec(0, 0, 3.6), envq_toy_vec(10, 0, 3.6),
                                    envq_toy_vec(0.25, 0, 1.5), axes, 0, 0, 0, 0, &t, 0));
    /* Overlaps are zero-length sweeps. */
    ENVQ_TOY_EXPECT(envq_toy_sweep(w, AGES_ENVQ_SHAPE_SPHERE, envq_toy_vec(3.8, 0, 1), envq_toy_vec(3.8, 0, 1),
                                   envq_toy_vec(0.25, 0, 0), axes, 0, 0, 0, 0, &t, 0));
    ENVQ_TOY_EXPECT(!envq_toy_sweep(w, AGES_ENVQ_SHAPE_BOX, envq_toy_vec(3.0, 0, 1), envq_toy_vec(3.0, 0, 1),
                                    envq_toy_vec(0.5, 0.5, 0.5), axes, 0, 0, 0, 0, &t, 0));

    envq_toy_build_arena(w, space);
    envq_toy_v p;
    ENVQ_TOY_EXPECT(envq_toy_project(w, envq_toy_vec(1.1, 1.1, 0.3), envq_toy_vec(0.5, 0.5, 1.0), &p));
    ENVQ_TOY_EXPECT(p.f == 1.25 && p.r == 1.25 && p.u == 0.0);
    ENVQ_TOY_EXPECT(!envq_toy_project(w, envq_toy_vec(6.0, 0.0, 0.0), envq_toy_vec(0.25, 0.25, 1.0), &p)); /* in a wall */
    envq_toy_v stop;
    int kind = 0;
    ENVQ_TOY_EXPECT(envq_toy_raycast(w, envq_toy_vec(0, 0, 0), envq_toy_vec(12, 0, 0), &stop, &kind));
    ENVQ_TOY_EXPECT(kind == ENVQ_TOY_CELL_WALL && stop.f > 5.0 && stop.f < 6.0);
    ENVQ_TOY_EXPECT(!envq_toy_raycast(w, envq_toy_vec(0, 0, 0), envq_toy_vec(4, 0, 0), &stop, &kind));
    ENVQ_TOY_EXPECT(envq_toy_raycast(w, envq_toy_vec(1, 11, 0), envq_toy_vec(1, 15, 0), &stop, &kind));
    ENVQ_TOY_EXPECT(kind == ENVQ_TOY_CELL_LEDGE);
    const double around = envq_toy_path(w, envq_toy_vec(4, 0, 0), envq_toy_vec(8, 0, 0), 0.0);
    ENVQ_TOY_EXPECT(around > 7.0 && around < 10.0); /* 4 m apart, round a 6 m wall */
    ENVQ_TOY_EXPECT(envq_toy_path(w, envq_toy_vec(0, 0, 0), envq_toy_vec(1, 15, 0), 0.0) < 0.0); /* into the pit */
    ENVQ_TOY_EXPECT(envq_toy_path(w, envq_toy_vec(4, 0, 0), envq_toy_vec(8, 0, 0), 3.0) < 0.0);
    ENVQ_TOY_EXPECT(envq_toy_path(w, envq_toy_vec(0, 0, 0), envq_toy_vec(-15, 16, 3), 0.0) < 0.0); /* other floor */
    int empty = 0;
    ENVQ_TOY_EXPECT(envq_toy_in_volumes(w, 7u, envq_toy_vec(5, 5, 0), &empty) && !empty);
    ENVQ_TOY_EXPECT(!envq_toy_in_volumes(w, 7u, envq_toy_vec(0, 0, 0), &empty) && !empty);
    ENVQ_TOY_EXPECT(!envq_toy_in_volumes(w, 8u, envq_toy_vec(5, 5, 0), &empty) && empty);
#undef ENVQ_TOY_EXPECT
    return bad;
}

#endif
