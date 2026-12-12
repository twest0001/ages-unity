// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Rig (ARIG) blobs: cooking, validation and the runtime view of a registered rig.
#ifndef AGES_RETARGET_RIG_ASSET_HPP
#define AGES_RETARGET_RIG_ASSET_HPP

#include "ages/animcore/asset_blob.hpp"
#include "ages/epic/ages_retarget_defs.h"
#include "ages/animcore/registry.hpp"
#include "epic/rig/rig.hpp"

namespace ages {
namespace retarget {

constexpr uint32_t kMaxNameLength = 255;

/* ---- one solver's settings as pointer-free bytes ----------------------------- *
 * SolverRecord, then the settings struct (array pointers zeroed) and its arrays,
 * each padded to 8 bytes. Used by rig blobs, ik_set_solver overrides and state. */
struct SolverRecord {
    int32_t kind;
    uint32_t enabled;
    uint32_t settings_size;
    uint32_t a_count;  // fbik goals or body mover influences
    uint32_t b_count;  // fbik bones
    uint32_t total_size;
};

struct SolverLimits {
    uint32_t bone_count;
    uint32_t goal_count;
};

// Validates desc and writes its record to `out` (empty on entry), 8-byte aligned.
bool solver_encode(const ages_rig_solver_desc& desc, const SolverLimits& limits, Array<uint64_t>& out);
// Parses an untrusted record at 8-byte alignment; array pointers point into it.
bool solver_decode(const uint8_t* data, uint64_t size, const SolverLimits& limits, rig::SolverDef* out,
                   rig::Solver::Settings* settings);

struct RigAsset {
    rig::RigDef def;
    rig::SolverDef solvers[AGES_RETARGET_MAX_SOLVERS];
    rig::Solver::Settings settings[AGES_RETARGET_MAX_SOLVERS];
    const char* goal_names[AGES_RETARGET_MAX_GOALS];
    const char* chain_names[AGES_RETARGET_MAX_CHAINS];
    rig::Goal goals[AGES_RETARGET_MAX_GOALS];
    rig::Chain chains[AGES_RETARGET_MAX_CHAINS];
    ages_asset_id skeleton_id;
    uint64_t content_hash;

    int32_t find_goal(uint32_t name_id) const;
    int32_t find_chain(uint32_t name_id) const;
};

ages_result rig_cook_blob(Host host, const anim::SkeletonView& skeleton, const ages_rig_desc& desc,
                          const ages_writer* out);
// Full validation of a blob against the registry; fills `out` if not null.
ages_result rig_parse(const anim::Registry& registry, const void* blob, uint64_t size, RigAsset* out);

}  // namespace retarget
}  // namespace ages

#endif
