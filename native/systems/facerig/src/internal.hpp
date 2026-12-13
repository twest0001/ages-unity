// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal types of the "facerig" plugin. Nothing here crosses the ABI.
#ifndef AGES_FACERIG_INTERNAL_HPP
#define AGES_FACERIG_INTERNAL_HPP

#include <string.h>

#include "ages/core/core.hpp"
#include "ages/epic/ages_facerig_epic.h"

namespace ages {
namespace facerig {

constexpr uint32_t kSourceRaw = 0;
constexpr uint32_t kSourceGui = 1;

inline bool finite(float v) { return v - v == 0.0f; }

// A registered rig. `view` and the pointers below point into `blob` or `storage`.
struct Rig {
    ages_asset_id id;
    const uint8_t* blob;
    uint64_t blob_size;
    void* owned_blob;  // null when the host's bytes are retained
    void* storage;     // joint group structs, host-space neutrals
    ages_facerig_epic_rig view;
    ages_facerig_epic_basis basis;
    const ages_transform* neutral;  // host space, [joint_count]
    const int32_t* parents;
    const char* strings;
    const uint32_t* name_offsets;  // all kinds, in kind order
    const uint32_t* name_ids;
    uint32_t name_first[AGES_FACERIG_KIND_COUNT + 1];
    const uint32_t* lod_joint_counts;
    const uint16_t* lod_joint_indices;
    uint32_t lod_joint_first[AGES_FACERIG_MAX_LODS];
    ages_facerig_epic_pose_data pose_data;  // view.pose_drivers when the rig has solvers
    const float* raw_defaults;              // [raw_count], or null for zeros
    ages_facerig_rig_info info;
};

struct Instance {
    ages_asset_id rig;
    uint64_t user_data;
    uint32_t lod;
    uint32_t source;  // kSourceRaw or kSourceGui: which values were written last
    uint32_t gui_count, raw_count, mask_count;
    uint32_t _pad0;
    float* mem;  // one allocation holding everything below
    float* gui;
    float* raw;
    float* mask;
    float* inputs;  // null while the rig is not registered
    float* attrs;
    float* scratch;
};

// Raw controls that start away from zero (quaternion w) are never GUI outputs
// (checked at register), so writing them after a GUI mapping is exact.
inline void apply_raw_defaults(const Rig& rig, float* raw)
{
    for (uint32_t i = 0; rig.raw_defaults && i < rig.view.raw_count; ++i)
        if (rig.raw_defaults[i] != 0.0f) raw[i] = rig.raw_defaults[i];
}

}  // namespace facerig
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : host(h), instances(h), rigs(h) { pool.init(h, AGES_FACERIG_MAX_INSTANCES); }

    ages::facerig::Rig* find_rig(ages_asset_id id)
    {
        for (uint32_t i = 0; i < rigs.size(); ++i)
            if (rigs[i]->id == id) return rigs[i];
        return nullptr;
    }
    ages::facerig::Instance* instance(ages_facerig_instance h)
    {
        return pool.valid(h.id) ? &instances[ages::HandlePool::index(h.id)] : nullptr;
    }

    ages::Host host;
    ages::HandlePool pool;
    ages::Array<ages::facerig::Instance> instances;  // indexed by slot
    ages::Array<ages::facerig::Rig*> rigs;
};

namespace ages {
namespace facerig {

// blob.cpp. `source` null = authored rig (host space and units).
ages_result write_blob(const Host& host, const ages_facerig_rig_desc& desc,
                       const ages_facerig_epic_source* source, const ages_writer* out);
// Validates rig->blob (8-byte aligned) completely and fills the rest of `rig`.
ages_result load_rig(const Host& host, Rig* rig);
void free_rig(const Host& host, Rig* rig);
// Weighted average of registered rigs of one topology (ages_facerig.h, rig_blend).
ages_result blend_blobs(const Host& host, const Rig* const* rigs, const float* weights, uint32_t count,
                        const ages_writer* out);

// plugin.cpp. Gives `inst` memory for `rig`, or only control values of the
// given counts when `rig` is null. Values are kept when the counts match.
bool bind_instance(const Host& host, Instance* inst, const Rig* rig);
void clear_instances(ages_plugin_ctx* ctx);

// frame.cpp, state.cpp
void AGES_CALL evaluate_range(ages_plugin_ctx* ctx, const ages_facerig_frame* frame, uint32_t begin,
                              uint32_t end, uint32_t worker_index);
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace facerig
}  // namespace ages

#endif
