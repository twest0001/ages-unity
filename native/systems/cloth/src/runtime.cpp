// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Runtime pins and tearing (runtime.hpp). The solver hooks run inside a step (RANGE:
// no allocation, no callbacks); the MAIN helpers size everything the hooks touch.
#include "runtime.hpp"

#include "epic/solver/instance.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr uint32_t kNone = AGES_CLOTH_INDEX_NONE;

bool has(const Tri& t, int32_t v) { return t.v[0] == v || t.v[1] == v || t.v[2] == v; }

// Calls fn(triangle) for each triangle of vertex v until fn returns true.
template <class Fn>
void for_tris_of(const LodView& lod, int32_t v, const Fn& fn)
{
    const TriangleMeshView& m = lod.mesh;
    if (m.point_to_triangle_offsets.count == lod.particle_count + 1 && v >= 0 && v < lod.particle_count) {
        for (int32_t k = m.point_to_triangle_offsets[v]; k < m.point_to_triangle_offsets[v + 1]; ++k)
            if (fn(m.point_to_triangle[k])) return;
        return;
    }
    for (int32_t t = 0; t < m.elements.count; ++t)
        if (has(m.elements[t], v) && fn(t)) return;
}

// Up to two triangles holding both a and b.
void tris_of_edge(const LodView& lod, int32_t a, int32_t b, uint32_t out[2])
{
    out[0] = out[1] = kNone;
    for_tris_of(lod, a, [&](int32_t t) {
        if (!has(lod.mesh.elements[t], b)) return false;
        if (out[0] == kNone) { out[0] = uint32_t(t); return false; }
        out[1] = uint32_t(t);
        return true;
    });
}

uint32_t tri_of(const LodView& lod, int32_t a, int32_t b, int32_t c)
{
    uint32_t found = kNone;
    for_tris_of(lod, a, [&](int32_t t) {
        const Tri& tri = lod.mesh.elements[t];
        if (has(tri, b) && has(tri, c)) { found = uint32_t(t); return true; }
        return false;
    });
    return found;
}

// The two triangles a bending spring (c, d) crosses: one holds c, the other d, and
// they share their other two vertices.
void tris_of_crossing(const LodView& lod, int32_t c, int32_t d, uint32_t out[2])
{
    out[0] = out[1] = kNone;
    for_tris_of(lod, c, [&](int32_t t1) {
        const Tri& a = lod.mesh.elements[t1];
        int32_t u = -1, w = -1;
        for (int k = 0; k < 3; ++k)
            if (a.v[k] != c) (u < 0 ? u : w) = a.v[k];
        const uint32_t t2 = tri_of(lod, d, u, w);
        if (t2 == kNone) return false;
        out[0] = uint32_t(t1);
        out[1] = t2;
        return true;
    });
}

bool pinned(const Runtime& rt, uint32_t particle)
{
    for (uint32_t i = 0; i < rt.pins.size(); ++i)
        if (rt.pins[i].state == AGES_CLOTH_PIN_STATE_HOLDING && rt.pins[i].desc.particle == particle) return true;
    return false;
}

bool torn(const Runtime& rt, uint32_t t) { return t != kNone && rt.torn_tris[t] != 0; }

// Recomputes every constraint mask from the torn triangles.
void apply_masks(Runtime& rt, Instance& inst)
{
    ClothConstraints& c = inst.constraints;
    c.torn_triangles = rt.torn_any && rt.torn_tris.size() == uint32_t(inst.lod->mesh.elements.count) ? rt.torn_tris.data()
                                                                                                      : nullptr;
    for (int32_t i = 0; i < c.edge.count(); ++i) {
        const uint32_t t0 = rt.edge_tris[uint32_t(i) * 2], t1 = rt.edge_tris[uint32_t(i) * 2 + 1];
        // An edge goes when every triangle it borders is torn.
        c.edge.off[uint32_t(i)] = t0 != kNone && torn(rt, t0) && (t1 == kNone || torn(rt, t1)) ? 1 : 0;
    }
    for (int32_t i = 0; i < c.bending.count(); ++i)
        c.bending.off[uint32_t(i)] = torn(rt, rt.bend_tris[uint32_t(i) * 2]) || torn(rt, rt.bend_tris[uint32_t(i) * 2 + 1]);
    for (int32_t i = 0; i < c.elements.count(); ++i)
        c.elements.off[uint32_t(i)] = torn(rt, rt.elem_tris[uint32_t(i) * 2]) || torn(rt, rt.elem_tris[uint32_t(i) * 2 + 1]);
    for (int32_t i = 0; i < c.area.count(); ++i) c.area.off[uint32_t(i)] = torn(rt, rt.area_tri[uint32_t(i)]);
}

// Records the tear of edge (a, b) whose triangles are tris[2]. No allocation while the
// list stays within the capacity prepare reserved (one entry per triangle at most).
bool record_tear(Runtime& rt, uint32_t a, uint32_t b, uint32_t tris[2], Real stretch)
{
    ages_cloth_tear t = {};
    t.a = a;
    t.b = b;
    bool any = false;
    for (int k = 0; k < 2; ++k) {
        t.triangles[k] = kNone;
        if (tris[k] == kNone || rt.torn_tris[tris[k]]) continue;
        rt.torn_tris[tris[k]] = 1;
        t.triangles[k] = tris[k];
        any = true;
    }
    if (!any) return false;
    t.stretch = float(stretch);
    if (rt.tears.size() < rt.tears.capacity()) rt.tears.push(t);
    rt.torn_any = 1;
    return true;
}

void refresh_pin(RuntimePin& pin, const Instance& inst)
{
    const uint32_t n = uint32_t(inst.particle_count());
    if (!(pin.desc.flags & AGES_CLOTH_PIN_ENABLED)) pin.state = 0;
    else if (pin.desc.particle >= n || pin.broken) pin.state = AGES_CLOTH_PIN_STATE_RELEASED;
    else if (inst.inv_m[pin.desc.particle] == 0) pin.state = AGES_CLOTH_PIN_STATE_KINEMATIC;
    else pin.state = AGES_CLOTH_PIN_STATE_HOLDING;
}

void count_holding(Runtime& rt)
{
    rt.holding = 0;
    for (uint32_t i = 0; i < rt.pins.size(); ++i)
        if (rt.pins[i].state == AGES_CLOTH_PIN_STATE_HOLDING) ++rt.holding;
}

}  // namespace

// ---- solver hooks --------------------------------------------------------------------

void runtime_begin_step(Runtime* rt, const Instance& inst, const Vec3& origin, Real inv_scale, bool reset)
{
    if (!rt) return;
    rt->step_tears = 0;
    for (uint32_t i = 0; i < rt->pins.size(); ++i) {
        RuntimePin& pin = rt->pins[i];
        if (pin.state & AGES_CLOTH_PIN_STATE_BROKE) pin.state = AGES_CLOTH_PIN_STATE_RELEASED;
        pin.force_sum = Vec3(0);
        pin.peak = 0;
        pin.correction = Vec3(0);
        pin.light = Vec3(0);
        if (reset) pin.previous = pin.target;
        pin.solver_from = (pin.previous - origin) * inv_scale;
        pin.solver_to = (pin.target - origin) * inv_scale;
    }
    (void)inst;
}

void runtime_begin_iterations(Runtime* rt, ParticlesRange& p, Real alpha)
{
    if (!rt || !rt->holding) return;
    for (uint32_t i = 0; i < rt->pins.size(); ++i) {
        RuntimePin& pin = rt->pins[i];
        pin.heavy = pin.state == AGES_CLOTH_PIN_STATE_HOLDING && pin.strength >= 1 && pin.max_distance <= 0 ? 1u : 0u;
        if (!pin.heavy) continue;
        const uint32_t k = pin.desc.particle;
        pin.saved_inv_m = p.inv_m[k];
        p.inv_m[k] = pin.saved_inv_m / kHeavyPin;
        p.p_inv_m[k].inv_m = p.inv_m[k];
        // Its own fall and inertia since the last substep are undone at its own mass.
        const Vec3 target = pin.solver_from + (pin.solver_to - pin.solver_from) * alpha;
        pin.light += target - p.p_inv_m[k].p;
        p.p_inv_m[k].p = target;
    }
}

void runtime_end_iterations(Runtime* rt, ParticlesRange& p)
{
    if (!rt || !rt->holding) return;
    for (uint32_t i = 0; i < rt->pins.size(); ++i) {
        RuntimePin& pin = rt->pins[i];
        if (!pin.heavy) continue;
        p.inv_m[pin.desc.particle] = pin.saved_inv_m;
        p.p_inv_m[pin.desc.particle].inv_m = pin.saved_inv_m;
    }
}

void runtime_iteration(Runtime* rt, ParticlesRange& p, Real alpha)
{
    if (!rt || !rt->holding) return;
    for (uint32_t i = 0; i < rt->pins.size(); ++i) {
        RuntimePin& pin = rt->pins[i];
        if (pin.state != AGES_CLOTH_PIN_STATE_HOLDING) continue;
        const Vec3 target = pin.solver_from + (pin.solver_to - pin.solver_from) * alpha;
        Vec3& x = p.p_inv_m[pin.desc.particle].p;
        const Vec3 d = target - x;
        const Real dist = d.size();
        if (!(dist > pin.max_distance)) continue;
        const Vec3 corr = d * ((dist - pin.max_distance) / dist * pin.strength);
        x += corr;
        pin.correction += corr;
    }
}

void runtime_end_substep(Runtime* rt, Instance& inst, Real dt, Real scale)
{
    if (!rt) return;
    if (rt->holding && dt > 0) {
        const Real k = scale / (dt * dt);
        for (uint32_t i = 0; i < rt->pins.size(); ++i) {
            RuntimePin& pin = rt->pins[i];
            if (pin.state != AGES_CLOTH_PIN_STATE_HOLDING) continue;
            const Vec3 f = (pin.correction * (pin.heavy ? kHeavyPin : Real(1)) + pin.light) * (inst.m[pin.desc.particle] * k);
            pin.correction = Vec3(0);
            pin.light = Vec3(0);
            pin.force_sum += f;
            const Real magnitude = f.size();
            if (magnitude > pin.peak) pin.peak = magnitude;
        }
    }
    if (!(rt->stretch_limit > 0) || !rt->prepared || rt->step_tears >= rt->max_per_step) return;
    SpringSet& e = inst.constraints.edge;
    if (e.off.size() != uint32_t(e.count())) return;
    const Real limit2 = rt->stretch_limit * rt->stretch_limit;
    bool any = false;
    for (int32_t c = 0; c < e.count() && rt->step_tears < rt->max_per_step; ++c) {
        if (e.off[uint32_t(c)]) continue;
        const uint32_t a = uint32_t(e.pairs[uint32_t(c) * 2]), b = uint32_t(e.pairs[uint32_t(c) * 2 + 1]);
        const Real rest = e.dists[uint32_t(c)];
        const Real len2 = (inst.x[a] - inst.x[b]).size_squared();
        if (!(len2 > limit2 * rest * rest)) continue;
        if (pinned(*rt, a) || pinned(*rt, b)) continue;   // a pin's edges are its grommet: the pin breaks instead
        uint32_t tris[2] = {rt->edge_tris[uint32_t(c) * 2], rt->edge_tris[uint32_t(c) * 2 + 1]};
        if (!record_tear(*rt, a, b, tris, rest > 0 ? (inst.x[a] - inst.x[b]).size() / rest : 0)) continue;
        ++rt->step_tears;
        any = true;
    }
    if (any) apply_masks(*rt, inst);
}

void runtime_end_step(Runtime* rt, int32_t substeps, bool reset)
{
    if (!rt) return;
    bool changed = false;
    for (uint32_t i = 0; i < rt->pins.size(); ++i) {
        RuntimePin& pin = rt->pins[i];
        pin.previous = pin.target;
        if (pin.state != AGES_CLOTH_PIN_STATE_HOLDING) {
            pin.force = Vec3(0);
            continue;
        }
        pin.force = substeps > 0 ? pin.force_sum * (Real(1) / Real(substeps)) : Vec3(0);
        if (!reset && substeps > 0 && pin.break_force > 0 && pin.force.size_squared() > pin.break_force * pin.break_force) {
            pin.broken = 1;
            pin.state = AGES_CLOTH_PIN_STATE_BROKE;
            changed = true;
        }
    }
    if (changed) count_holding(*rt);
}

bool runtime_tethers_off(const Runtime* rt) { return rt && rt->torn_any; }

// ---- MAIN helpers ----------------------------------------------------------------------

bool runtime_prepare_tearing(Runtime& rt, Instance& inst, bool same_lod)
{
    const LodView& lod = *inst.lod;
    const uint32_t tris = uint32_t(lod.mesh.elements.count);
    if (!same_lod || rt.torn_tris.size() != tris) {
        rt.torn_tris.clear();
        rt.tears.clear();
        rt.torn_any = 0;
        if (!rt.torn_tris.resize(tris)) return false;
    }
    if (!rt.tears.reserve(tris > 0 ? tris : 1)) return false;
    ClothConstraints& c = inst.constraints;
    const uint32_t ne = uint32_t(c.edge.count()), nb = uint32_t(c.bending.count()), nl = uint32_t(c.elements.count()),
                   na = uint32_t(c.area.count());
    if (!rt.edge_tris.resize(ne * 2) || !rt.bend_tris.resize(nb * 2) || !rt.elem_tris.resize(nl * 2)
        || !rt.area_tri.resize(na) || !c.edge.off.resize(ne) || !c.bending.off.resize(nb) || !c.elements.off.resize(nl)
        || !c.area.off.resize(na))
        return false;
    for (uint32_t i = 0; i < ne; ++i) tris_of_edge(lod, c.edge.pairs[i * 2], c.edge.pairs[i * 2 + 1], &rt.edge_tris[i * 2]);
    for (uint32_t i = 0; i < nb; ++i)
        tris_of_crossing(lod, c.bending.pairs[i * 2], c.bending.pairs[i * 2 + 1], &rt.bend_tris[i * 2]);
    for (uint32_t i = 0; i < nl; ++i) {
        const int32_t* q = c.elements.quads.data() + i * 4;
        rt.elem_tris[i * 2] = tri_of(lod, q[0], q[1], q[2]);
        rt.elem_tris[i * 2 + 1] = tri_of(lod, q[0], q[1], q[3]);
    }
    for (uint32_t i = 0; i < na; ++i) {
        const int32_t* t = c.area.tris.data() + i * 3;
        rt.area_tri[i] = tri_of(lod, t[0], t[1], t[2]);
    }
    rt.prepared = 1;
    apply_masks(rt, inst);
    return true;
}

bool runtime_tear_edge(Runtime& rt, Instance& inst, uint32_t a, uint32_t b, Real stretch)
{
    const LodView& lod = *inst.lod;
    if (a == b || a >= uint32_t(lod.particle_count) || b >= uint32_t(lod.particle_count)) return false;
    uint32_t tris[2];
    tris_of_edge(lod, int32_t(a), int32_t(b), tris);
    if (tris[0] == kNone) return false;
    if (record_tear(rt, a, b, tris, stretch)) apply_masks(rt, inst);
    return true;
}

void runtime_repair(Runtime& rt, Instance& inst)
{
    for (uint32_t i = 0; i < rt.torn_tris.size(); ++i) rt.torn_tris[i] = 0;
    rt.tears.clear();
    rt.torn_any = 0;
    if (rt.prepared) apply_masks(rt, inst);
}

bool runtime_rebind(Runtime& rt, Instance& inst, bool same_lod)
{
    inst.runtime = &rt;
    rt.prepared = 0;
    for (uint32_t i = 0; i < rt.pins.size(); ++i) refresh_pin(rt.pins[i], inst);
    count_holding(rt);
    if (rt.stretch_limit > 0 || rt.torn_tris.size()) return runtime_prepare_tearing(rt, inst, same_lod);
    return true;
}

void runtime_refresh_pins(Runtime& rt, const Instance& inst)
{
    for (uint32_t i = 0; i < rt.pins.size(); ++i) refresh_pin(rt.pins[i], inst);
    count_holding(rt);
}

}  // namespace cloth
}  // namespace ages
