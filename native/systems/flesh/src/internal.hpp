// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Runtime records and the functions each native track provides to the others.
// Owner of this file: track C. Others ask C (or the lead) for changes.
#ifndef AGES_FLESH_INTERNAL_HPP
#define AGES_FLESH_INTERNAL_HPP

#include "asset.hpp"

namespace ages {
namespace flesh {

// A registered blob plus what is derived from it once at registration.
struct AssetEntry {
    uint64_t id;
    uint32_t kind;                // AGES_FLESH_BLOB_*
    void* owned;                  // copy of the blob, or null with AGES_FLESH_REG_RETAIN
    AssetView asset;              // kind == ASSET
    BindingView binding;          // kind == BINDING
    // ASSET only, per tet (colour order):
    Array<Mat3> dm_inv_rest;      // inflation applied
    Array<float> rest_volume, mu, lambda;
    uint32_t users;               // live instances
};

struct Instance {
    uint64_t asset_id;
    uint64_t user;
    ages_flesh_params params;
    uint32_t flags;               // AGES_FLESH_INSTANCE_*
    uint32_t state_flags;         // AGES_FLESH_STATE_*
    float teleport_distance, teleport_rotation;
    Array<uint32_t> bone_map;     // asset bone -> instance bone
    uint32_t bone_count;
    // World space, metres.
    Array<ages_vec3> x, v, p;
    Array<ages_vec3> kinematic_prev; // targets at the end of the last step
    Array<Mat3> dm_inv;           // copy of dm_inv_rest, edited by muscles
    Array<float> multipliers;     // 2 per tet
    Array<float> activation;      // per muscle, last used
    ages_transform component_to_world; // last step, host units
    bool has_previous;            // false: next step starts from the skinned pose
    float scale;                  // uniform scale of dm_inv and rest_volume; 0 = recompute
    Array<float> rest_volume;     // asset rest_volume * scale^3
    Array<ages_vec3> kinematic_target;   // this step's skinned targets (scratch)
    Array<ages_vec3> attach_target_prev; // attachment targets at the end of the last step (state)
    Array<ages_vec3> attach_target;      // this step's (scratch)
    Array<ages_vec3> attach_multipliers; // per attachment (scratch)
    Array<float> link_multipliers;       // per volume link (scratch)
    Array<float> muscle_ratio;           // per muscle: fiber length ratio this step (scratch)
    ages_vec3 bounds_min, bounds_max;  // metres
    double time;
};

/* ---- provided by track A (src/sim.cpp) ------------------------------------ */
// Derive dm_inv_rest, rest_volume, mu (stiffness_scale 1), lambda. False when out of memory.
bool sim_prepare_asset(Host host, AssetEntry* entry);
// Size every Array of a new instance (bone_map = identity over the asset's bones;
// the API overwrites it) and zero the runtime fields; nothing allocates after this.
bool sim_init_instance(Host host, Instance* instance, const AssetEntry& asset);
// One item of a step frame. The caller has validated offsets and counts.
// `may_fan_out`: colour batches may use host->parallel_for (MAIN step only).
ages_result sim_step(Host host, Instance* instance, const AssetEntry& asset,
                     const ages_flesh_step_frame& frame, const ages_flesh_step_item& item, bool may_fan_out);

/* src/sim_constraints.cpp, used by sim_step. Positions in metres. `alpha` is the
 * substep's position in the frame, (s + 1) / substeps. */
void sim_solve_attachments(Instance* instance, const AssetEntry& asset, float h, float alpha);
void sim_solve_volume_links(Instance* instance, const AssetEntry& asset, float h);
void sim_solve_collisions(Instance* instance, const AssetEntry& asset, const ages_flesh_collider* colliders,
                          uint32_t count, float meters_per_unit);

/* ---- provided by track B (src/cook*.cpp, src/deform.cpp) ------------------ */
ages_result tetrahedralize(Host host, const ages_flesh_tetrahedralize_desc& desc,
                           const ages_view& out_positions, uint32_t* out_vertex_count,
                           const ages_view& out_tets, uint32_t* out_tet_count);
ages_result cook_asset(Host host, const ages_flesh_asset_cook_desc& desc, const ages_writer& out);
ages_result cook_binding(Host host, const ages_flesh_binding_cook_desc& desc, const ages_writer& out);
// Writes the binding's render_count vertices at item.vertex_offset in the frame's
// views. `space` conversion uses instance.component_to_world. Never allocates.
ages_result deform(const ages_space& space, const Instance& instance, const AssetEntry& asset,
                   const AssetEntry& binding, const ages_flesh_deform_frame& frame,
                   const ages_flesh_deform_item& item);

} // namespace flesh
} // namespace ages

#endif
