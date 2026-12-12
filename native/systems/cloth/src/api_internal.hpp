// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// api_internal.hpp - what the ABI glue shares between Track A's files and Track
// C's cook_api.cpp / deform_api.cpp. Track A implements the helpers; Track C
// implements the three table entries declared at the end.
#ifndef AGES_CLOTH_API_INTERNAL_HPP
#define AGES_CLOTH_API_INTERNAL_HPP

#include "ages/ages_cloth.h"
#include "ages/core/host.hpp"
#include "ages/epic/ages_cloth_config.h"

#include "asset_view.hpp"
#include "units.hpp"

namespace ages {
namespace cloth {

Host context_host(ages_plugin_ctx* ctx);
const Units& context_units(ages_plugin_ctx* ctx);

// The 5.9 defaults in the host's units (config_default; also a null desc config).
// Writes every field including size and version.
void fill_default_config(const Units& units, ages_cloth_config* out);

// One instance's last simulated state, for deform_range. READ-safe; the pointers
// stay valid until the next MAIN call or step of that instance. Positions and
// normals are in solver space (internal cm); solver_to_component and
// component_to_world are internal cm too. Before the first step has_state is 0 and
// the transforms are identity.
struct DeformSource {
    const AssetView* asset;
    uint64_t asset_id;
    int32_t lod;
    int32_t particle_count;
    const Vec3* sim_positions;
    const Vec3* sim_normals;
    const uint32_t* bone_map;   // asset bone -> instance bone, asset->bone_names.count entries
    uint32_t bone_count;        // instance bones: a deform item reads this many from bone_offset
    uint32_t has_state;
    RigidTransform3 solver_to_component;
    RigidTransform3 component_to_world;
};
ages_result deform_source(ages_plugin_ctx* ctx, ages_cloth_instance instance, DeformSource* out);

struct BindingRef {
    const BindingView* view;
    uint64_t asset_id;          // the cloth asset it was cooked against
};
ages_result find_binding(ages_plugin_ctx* ctx, uint64_t binding_id, BindingRef* out);

// ---- table entries implemented by Track C ----
ages_result AGES_CALL cloth_asset_cook(ages_plugin_ctx* ctx, const ages_cloth_asset_cook_desc* desc, const ages_writer* out);
ages_result AGES_CALL cloth_binding_cook(ages_plugin_ctx* ctx, const ages_cloth_binding_cook_desc* desc, const ages_writer* out);
ages_result AGES_CALL cloth_deform_range(ages_plugin_ctx* ctx, const ages_cloth_deform_frame* frame, uint32_t begin,
                                         uint32_t end, uint32_t worker_index);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_API_INTERNAL_HPP
