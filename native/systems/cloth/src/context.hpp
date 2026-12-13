// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// context.hpp - the library context behind the C ABI: the asset registry and the
// instance records. Private to Track A's src/ files.
#ifndef AGES_CLOTH_CONTEXT_HPP
#define AGES_CLOTH_CONTEXT_HPP

#include "ages/ages_cloth.h"
#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/epic/ages_cloth_config.h"

#include "api_internal.hpp"
#include "colliders_api.hpp"
#include "runtime.hpp"

#include "epic/solver/instance.hpp"

namespace ages {
namespace cloth {

struct AssetEntry {
    uint64_t id;
    uint32_t kind;       // AGES_CLOTH_BLOB_*
    uint32_t users;      // instances (asset) or bindings referencing this asset
    uint8_t* data;
    uint64_t size;
    uint32_t owned;      // data was copied into host memory
    uint32_t _pad0;
    uint64_t asset_id;   // BINDING: the asset it was cooked against
    AssetView asset;
    BindingView binding;
};

// Everything the host gave an instance (host units) plus its simulation.
struct InstanceRecord {
    uint64_t asset_id = 0;
    uint64_t user = 0;
    ages_cloth_config config = {};
    ages_cloth_config sim_config = {};      // `config` with the lengths the solver reads in internal units
    Array<uint32_t> bone_map;
    Array<ages_cloth_collider> colliders;   // planes/points point into the arrays below
    Array<ages_cloth_vec4> planes;
    Array<ages_vec3> points;
    uint32_t bone_count = 0;
    uint32_t lod = 0;
    uint32_t flags = 0;                     // AGES_CLOTH_INSTANCE_*
    uint32_t enabled = 1;
    float teleport_distance = 0;
    float teleport_rotation = 0;
    InstanceCollision* collision = nullptr;
    Array<RigidTransform3> bone_scratch;    // this step's bones in internal units; sized on MAIN
    uint32_t disabled_steps = 0;            // steps skipped while disabled, counted up to 2
    uint32_t lod_changed = 0;               // report AGES_CLOTH_STATE_LOD_CHANGED on the next step
    uint64_t frame_stamp = 0;               // duplicate check of `step`
    Instance sim;
    Runtime runtime;                        // runtime pins and tearing (API minor 1); sim.runtime points here

    explicit InstanceRecord(Host host)
        : bone_map(host), colliders(host), planes(host), points(host), bone_scratch(host), sim(host)
    {
        runtime.init(host);
    }
};

}  // namespace cloth
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::cloth::Units units;
    ages::HandlePool pool;
    ages::Array<ages::cloth::InstanceRecord*> instances;  // by pool slot index
    ages::Array<ages::cloth::AssetEntry*> assets;         // unordered
    uint64_t asset_bytes = 0;                             // copied blobs
    uint64_t frame_counter = 0;

    explicit ages_plugin_ctx(ages::Host h)
        : host(h), units(ages::cloth::Units::from_space(h.space())), pool(h, AGES_CLOTH_MAX_INSTANCES),
          instances(h), assets(h)
    {
    }

    ages::cloth::AssetEntry* find_asset(uint64_t id) const
    {
        for (uint32_t i = 0; i < assets.size(); ++i)
            if (assets[i]->id == id) return assets[i];
        return nullptr;
    }
    ages::cloth::InstanceRecord* find_instance(uint64_t handle) const
    {
        return pool.valid(handle) ? instances[ages::HandlePool::index(handle)] : nullptr;
    }
};

namespace ages {
namespace cloth {

// context.cpp
ages_result context_init(const ages_host_api* host, ages_plugin_ctx** out);
void context_clear(ages_plugin_ctx& ctx);       // instances and assets
void context_shutdown(ages_plugin_ctx* ctx);

// validate.cpp
bool finite3(const ages_vec3& v);
ages_result validate_config(const void* config, ages_cloth_config* out);

// api_instances.cpp
// Particles, constraints and scratch of `rec` for rec.lod. MAIN only.
ages_result setup_sim(const Units& units, InstanceRecord& rec, const AssetEntry& asset);
void update_sim_config(const Units& units, InstanceRecord& rec);   // after rec.config changes
ages_result create_collision(ages_plugin_ctx& ctx, InstanceRecord& rec, const AssetEntry& asset);

// api_runtime.cpp
void pin_from_desc(const Units& u, RuntimePin& pin, const ages_cloth_pin& d);
ages_result check_pin_desc(const ages_cloth_pin& p, uint32_t particles);

// api_assets.cpp / api_instances.cpp / api_step.cpp / api_read.cpp / state.cpp
extern const ages_cloth_api kClothApi;
ages_result AGES_CALL api_config_default(ages_plugin_ctx* ctx, void* out_config);
ages_result AGES_CALL api_asset_register(ages_plugin_ctx*, uint64_t, const void*, uint64_t, uint32_t);
ages_result AGES_CALL api_asset_unregister(ages_plugin_ctx*, uint64_t);
ages_result AGES_CALL api_asset_info(ages_plugin_ctx*, uint64_t, ages_cloth_asset_info*);
ages_result AGES_CALL api_instance_create(ages_plugin_ctx*, const ages_cloth_instance_desc*, ages_cloth_instance*);
ages_result AGES_CALL api_instance_destroy(ages_plugin_ctx*, ages_cloth_instance);
ages_result AGES_CALL api_instance_set_config(ages_plugin_ctx*, ages_cloth_instance, const void*);
ages_result AGES_CALL api_instance_set_colliders(ages_plugin_ctx*, ages_cloth_instance, const ages_cloth_collider*, uint32_t);
ages_result AGES_CALL api_instances_command(ages_plugin_ctx*, const ages_cloth_command*, uint32_t);
ages_result AGES_CALL api_step_range(ages_plugin_ctx*, const ages_cloth_step_frame*, uint32_t, uint32_t, uint32_t);
ages_result AGES_CALL api_step(ages_plugin_ctx*, const ages_cloth_step_frame*);
ages_result AGES_CALL api_instance_info(ages_plugin_ctx*, ages_cloth_instance, ages_cloth_instance_info*);
ages_result AGES_CALL api_instance_read_particles(ages_plugin_ctx*, ages_cloth_instance, int32_t, const ages_view*,
                                                  const ages_view*, uint32_t*);
ages_result AGES_CALL api_debug_lines(ages_plugin_ctx*, ages_cloth_instance, uint32_t, ages_cloth_debug_line*, uint32_t,
                                      uint32_t*);
ages_result AGES_CALL api_stats(ages_plugin_ctx*, ages_cloth_stats*);
ages_result AGES_CALL api_instance_set_pins(ages_plugin_ctx*, ages_cloth_instance, const ages_cloth_pin*, uint32_t);
ages_result AGES_CALL api_instance_read_pins(ages_plugin_ctx*, ages_cloth_instance, ages_cloth_pin_state*, uint32_t, uint32_t*);
ages_result AGES_CALL api_instance_set_tearing(ages_plugin_ctx*, ages_cloth_instance, const ages_cloth_tearing*);
ages_result AGES_CALL api_instance_read_tears(ages_plugin_ctx*, ages_cloth_instance, uint32_t, ages_cloth_tear*, uint32_t,
                                              uint32_t*);
ages_result AGES_CALL api_instance_tear_edges(ages_plugin_ctx*, ages_cloth_instance, const uint32_t*, uint32_t);
ages_result AGES_CALL api_instance_write_particles(ages_plugin_ctx*, ages_cloth_instance, int32_t, const ages_cview*,
                                                   const ages_cview*);
ages_result AGES_CALL api_state_save(ages_plugin_ctx*, const ages_writer*);
ages_result AGES_CALL api_state_load(ages_plugin_ctx*, const void*, uint64_t);

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_CONTEXT_HPP
