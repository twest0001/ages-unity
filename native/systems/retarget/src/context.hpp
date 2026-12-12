// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library context and what its entry-point files share.
#ifndef AGES_RETARGET_CONTEXT_HPP
#define AGES_RETARGET_CONTEXT_HPP

#include "ages/animcore/registry.hpp"
#include "ages/animcore/scratch.hpp"
#include "ages/core/core.hpp"
#include "src/retargeter_asset.hpp"
#include "src/rig_asset.hpp"

namespace ages {
namespace retarget {

// Parsed rig attached to its registry entry; holds a reference on the skeleton.
struct RigRuntime {
    RigAsset asset;
};

struct IkInstance {
    ages_asset_id rig_id = 0;
    const RigRuntime* rig = nullptr;
    uint64_t user_data = 0;
    rig::Processor processor;
    // Solver settings replaced at runtime, as solver records; empty = the rig's.
    Array<uint64_t> overrides[AGES_RETARGET_MAX_SOLVERS];
};

// Parsed retargeter attached to its registry entry; holds references on its rigs.
struct RetargeterRuntime {
    RetargeterAsset asset;
};

struct RtInstance {
    ages_asset_id retargeter_id = 0;
    const RetargeterRuntime* retargeter = nullptr;
    uint64_t user_data = 0;
    uint32_t lod = 0;
    rt::Processor processor;
};

}  // namespace retarget
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::anim::Space space;
    ages::anim::Registry registry;
    ages::anim::Scratch scratch;
    ages::HandlePool ik_pool;
    ages::Array<ages::retarget::IkInstance*> ik;  // by slot index
    ages::HandlePool rt_pool;
    ages::Array<ages::retarget::RtInstance*> rt;  // by slot index
};

namespace ages {
namespace retarget {

constexpr const char* kSystemName = AGES_RETARGET_SYSTEM_NAME;

const RigRuntime* find_rig(const ages_plugin_ctx& ctx, ages_asset_id id);
const RetargeterRuntime* find_retargeter(const ages_plugin_ctx& ctx, ages_asset_id id);

// retarget.cpp
RigSource rig_source(const ages_plugin_ctx& ctx);
void destroy_all_rt(ages_plugin_ctx& ctx);
bool save_rt_chunk(const ages_plugin_ctx& ctx, BlobWriter& w);
ages_result load_rt_chunk(ages_plugin_ctx& ctx, BlobReader& r);
extern "C" {
ages_result AGES_CALL api_retargeter_cook(ages_plugin_ctx* ctx, const ages_retargeter_desc* desc,
                                          const ages_writer* out);
ages_result AGES_CALL api_retarget_create(ages_plugin_ctx* ctx, const ages_retarget_instance_desc* desc,
                                          ages_retarget_instance* out);
ages_result AGES_CALL api_retarget_destroy(ages_plugin_ctx* ctx, ages_retarget_instance inst);
ages_result AGES_CALL api_retarget_set_param(ages_plugin_ctx* ctx, ages_retarget_instance inst, uint32_t op_index,
                                             int32_t param, float value);
void AGES_CALL api_retarget_run_range(ages_plugin_ctx* ctx, const ages_retarget_frame* frame, uint32_t begin,
                                      uint32_t end, uint32_t worker_index);
}

// tools.cpp
extern "C" {
ages_result AGES_CALL api_rig_auto_create(ages_plugin_ctx* ctx, ages_asset_id skeleton, ages_rig_auto_result* result,
                                           const ages_writer* rig_out);
ages_result AGES_CALL api_chain_auto_map(ages_plugin_ctx* ctx, ages_asset_id source_rig, ages_asset_id target_rig,
                                         int32_t mode, ages_chain_pair* out, uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL api_pose_auto_align(ages_plugin_ctx* ctx, ages_asset_id retargeter, int32_t side,
                                          int32_t method, uint32_t flags, ages_quat* out_rotation_offsets,
                                          uint32_t bone_count, ages_vec3* out_root_offset);
ages_result AGES_CALL api_bake_clip(ages_plugin_ctx* ctx, const ages_retarget_bake_desc* desc,
                                    const ages_writer* out);
}

// assets.cpp
bool register_asset_kinds(ages_plugin_ctx& ctx);
extern "C" {
ages_result AGES_CALL api_asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob,
                                         uint64_t blob_size, uint32_t flags);
ages_result AGES_CALL api_asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id);
ages_result AGES_CALL api_asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out);
ages_result AGES_CALL api_rig_cook(ages_plugin_ctx* ctx, ages_asset_id skeleton, const ages_rig_desc* desc,
                                   const ages_writer* out);
ages_result AGES_CALL api_rig_find(ages_plugin_ctx* ctx, ages_asset_id rig, int32_t kind, uint32_t name_id,
                                   int32_t* out_index);
ages_result AGES_CALL api_rig_name(ages_plugin_ctx* ctx, ages_asset_id rig, int32_t kind, uint32_t index,
                                   char* buf, uint32_t capacity);
ages_result AGES_CALL api_rig_counts(ages_plugin_ctx* ctx, ages_asset_id rig, uint32_t* goals, uint32_t* chains,
                                     uint32_t* solvers);

// ik.cpp
ages_result AGES_CALL api_ik_create(ages_plugin_ctx* ctx, const ages_ik_instance_desc* desc, ages_ik_instance* out);
ages_result AGES_CALL api_ik_destroy(ages_plugin_ctx* ctx, ages_ik_instance inst);
ages_result AGES_CALL api_ik_set_solver(ages_plugin_ctx* ctx, ages_ik_instance inst, uint32_t solver_index,
                                        const ages_rig_solver_desc* solver);
void AGES_CALL api_ik_solve_range(ages_plugin_ctx* ctx, const ages_ik_frame* frame, uint32_t begin, uint32_t end,
                                  uint32_t worker_index);
}

// ik.cpp
void destroy_all_ik(ages_plugin_ctx& ctx);
bool save_ik_chunk(const ages_plugin_ctx& ctx, BlobWriter& w);
ages_result load_ik_chunk(ages_plugin_ctx& ctx, BlobReader& r);

}  // namespace retarget
}  // namespace ages

#endif
