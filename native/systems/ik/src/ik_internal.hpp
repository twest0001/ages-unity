// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_ik internals: the character, its derived data and the solvers' entry points.
#ifndef AGES_IK_INTERNAL_HPP
#define AGES_IK_INTERNAL_HPP

#include <string.h>

#include "ages/ages_ik.h"
#include "ages/animcore/space.hpp"
#include "ages/core/core.hpp"

namespace ages {
namespace ik {

constexpr const char* kSystemName = AGES_IK_SYSTEM_NAME;

struct HandInfo {
    int32_t bone = -1;                 // the hand bone (the arm limb's end)
    ages_vec3 palm_local = {};         // palm surface point, hand-bone local
    ages_vec3 palm_normal_local = {};
    ages_vec3 finger_dir_local = {};
    ages_vec3 thumb_side_local = {};
    int32_t phalanx[15];               // [finger * 3 + j] bone or -1 (copied from the desc)
    ages_vec3 curl_axis[15] = {};      // bone-local rotation axis that curls the phalanx toward the palm
    float seg_len[15] = {};            // joint to the next joint, or to the fingertip pad
    float max_curl[15] = {};
    HandInfo() { for (auto& b : phalanx) b = -1; }
};

// Smoothing state that survives from frame to frame. Saved with the character.
struct SolveState {
    uint32_t valid = 0;                // 0 until the first solve snaps the smoothers
    float pelvis_offset = 0.0f;
    float foot_offset[AGES_IKX_MAX_FEET] = {};
    float curl[AGES_IKX_MAX_HANDS][15] = {};
    float thumb_swing[AGES_IKX_MAX_HANDS] = {};
    float thumb_last[AGES_IKX_MAX_HANDS][5] = {};   // last thumb search result (3 flexions, swing, its cost): the next search starts there
    uint32_t thumb_known[AGES_IKX_MAX_HANDS] = {};
};

struct Character {
    ages_ikx_character_desc desc;      // pointers are null here
    Array<int32_t> parents;
    Array<ages_transform> ref;
    ages_ikx_params params;
    float upper[AGES_IKX_MAX_LIMBS] = {};
    float lower[AGES_IKX_MAX_LIMBS] = {};
    ages_vec3 hint[AGES_IKX_MAX_LIMBS] = {};
    HandInfo hands[AGES_IKX_MAX_HANDS];
    float ankle_height[AGES_IKX_MAX_FEET] = {};
    SolveState state;
};

void params_default(const anim::Space& space, ages_ikx_params* out);
// Validates `desc` (parents and ref_pose are read from desc) and fills `out`.
ages_result build_character(const anim::Space& space, const ages_ikx_character_desc& desc, Character* out);

// One character's frame. `pose` is bone_count transforms in MODEL space.
void solve_character(const anim::Space& space, Character& c, ages_transform* pose, const ages_ikx_goal* goals,
                     uint32_t goal_count, ages_ikx_result* results, float dt);

}  // namespace ik
}  // namespace ages

#endif
