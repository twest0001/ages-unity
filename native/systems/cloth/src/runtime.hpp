// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// runtime.hpp - per-instance runtime pins (with force readback) and tearing (API
// minor 1, ages_cloth.h). Our own code: the solver (epic/solver/evolution.cpp) calls
// the runtime_* hooks below at fixed points of a step; everything else is MAIN-side
// setup in src/api_runtime.cpp.
//
// Units: pin targets are kept in internal world units (cm, host axes); per step they
// are converted to solver space (world = origin + scale * solver). Forces are kept in
// internal world units (kg cm / s^2).
#ifndef AGES_CLOTH_RUNTIME_HPP
#define AGES_CLOTH_RUNTIME_HPP

#include "ages/ages_cloth.h"
#include "ages/cloth/solver.hpp"
#include "ages/core/array.hpp"

namespace ages {
namespace cloth {

struct Instance;

struct RuntimePin {
    ages_cloth_pin desc;        // as the host gave it (host units)
    Vec3 target;                // internal world
    Vec3 previous;              // internal world: the glide start of the next step
    Vec3 solver_from, solver_to; // this step, solver space
    Vec3 correction;            // this substep's corrections, solver units (at the heavy mass for a rigid pin)
    Vec3 light;                 // rigid pin: the snap onto the target before the iterations (at the particle's own mass)
    Vec3 force_sum;             // sum of substep forces this step, internal world
    Vec3 force;                 // last step's mean force, internal world
    Real peak;                  // last step's largest substep force magnitude
    Real strength, max_distance, break_force;   // internal units
    uint32_t state;             // AGES_CLOTH_PIN_STATE_*
    uint32_t broken;            // released by break_force until re-armed or the particle changes
    Real saved_inv_m;           // inside a substep's iterations: the particle's own inverse mass
    uint32_t heavy;             // rigid pin: its particle is kHeavyPin times heavier during the iterations
    uint32_t _pad0;
};

// During the solver iterations a rigid pin's particle (strength 1, max distance 0) weighs
// this many times its mass, so the cloth's constraints move its neighbours instead of
// fighting the pin. PBD constraints conserve momentum under any masses, so the pin's
// force is still (heavy mass) * (its correction) / dt^2.
constexpr Real kHeavyPin = 100;

struct Runtime {
    Array<RuntimePin> pins;
    uint32_t holding = 0;       // pins that act this step (state HOLDING)

    // Tearing. torn_tris is sized to the LOD's triangle count once tearing is set up
    // or an edge is torn; the dependency arrays then name the triangles each
    // constraint lives in (AGES_CLOTH_INDEX_NONE when not found).
    Real stretch_limit = 0;     // 0 = off
    uint32_t max_per_step = AGES_CLOTH_MAX_TEARS_PER_STEP;
    uint32_t step_tears = 0;    // tears in the current step
    uint32_t torn_any = 0;      // tethers stop once set
    uint32_t prepared = 0;      // dependency arrays match the constraints
    Array<uint8_t> torn_tris;
    Array<ages_cloth_tear> tears;   // capacity reserved to the edge count: pushes never allocate in a step
    Array<uint32_t> edge_tris, bend_tris, elem_tris;   // 2 per constraint
    Array<uint32_t> area_tri;                          // 1 per constraint

    void init(Host host)
    {
        pins.init(host); torn_tris.init(host); tears.init(host);
        edge_tris.init(host); bend_tris.init(host); elem_tris.init(host); area_tri.init(host);
    }
    bool tearing_used() const { return stretch_limit > 0 || torn_any; }
    uint64_t bytes() const
    {
        return uint64_t(pins.capacity()) * sizeof(RuntimePin) + torn_tris.capacity()
            + uint64_t(tears.capacity()) * sizeof(ages_cloth_tear)
            + 4ull * (edge_tris.capacity() + bend_tris.capacity() + elem_tris.capacity() + area_tri.capacity());
    }
};

// ---- solver hooks (no allocation; null runtime = nothing to do) -------------------

// After the pre-simulation transform: pin targets into solver space for this step.
// A reset step starts every pin at its target (no glide).
void runtime_begin_step(Runtime* rt, const Instance& inst, const Vec3& origin, Real inv_scale, bool reset);
// Around the solver iterations of a substep: rigid pins' particles made heavy, then restored.
void runtime_begin_iterations(Runtime* rt, ParticlesRange& p, Real alpha);
void runtime_end_iterations(Runtime* rt, ParticlesRange& p);
// After every solver iteration (and on a step with no time, alpha = 1).
void runtime_iteration(Runtime* rt, ParticlesRange& p, Real alpha);
// After every substep: pin forces, then the tear check.
void runtime_end_substep(Runtime* rt, Instance& inst, Real dt, Real scale);
// After the step: mean forces, breaks. `reset` steps never break pins.
void runtime_end_step(Runtime* rt, int32_t substeps, bool reset);
bool runtime_tethers_off(const Runtime* rt);

// ---- MAIN helpers (src/api_runtime.cpp) ----------------------------------------------

// Sizes the tearing arrays for the instance's current constraints and re-applies the
// torn triangles to the constraint masks. Keeps the tears when `same_lod`.
bool runtime_prepare_tearing(Runtime& rt, Instance& inst, bool same_lod);
// Tears edge (a, b) of the active LOD. False when (a, b) is not an edge.
bool runtime_tear_edge(Runtime& rt, Instance& inst, uint32_t a, uint32_t b, Real stretch);
void runtime_repair(Runtime& rt, Instance& inst);
// After instance_init (create, LOD switch, state load): pins and tears for the new LOD.
bool runtime_rebind(Runtime& rt, Instance& inst, bool same_lod);
// Pin states from their descs (after instance_set_pins).
void runtime_refresh_pins(Runtime& rt, const Instance& inst);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_RUNTIME_HPP
