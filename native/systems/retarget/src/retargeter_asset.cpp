// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/retargeter_asset.hpp"

#include <math.h>
#include <stddef.h>
#include <string.h>

namespace ages {
namespace retarget {

namespace {

struct RtHeader {
    uint64_t rig_hash[2];
    uint32_t bone_count[2];
    uint32_t pose_count[2];
    uint32_t pose_current[2];
    uint32_t poses_off[2];
    uint32_t chain_count;  // target rig chains
    uint32_t chain_map_off;
    uint32_t op_count;
    uint32_t ops_off;
};

struct PoseRecord {
    uint32_t name_id;
    uint32_t offsets_off;
    ages_vec3 root_offset;
    uint32_t _pad0;
};

struct OpRecord {
    int32_t kind;
    uint32_t enabled;
    int32_t parent;
    uint32_t lod_threshold;
    uint32_t name_id;
    uint32_t settings_size;
    uint32_t settings_off;
    uint32_t item_count;
    uint32_t items_off;
    uint32_t item_chains_off;
    uint32_t extra_count;
    uint32_t extra_off;
    uint64_t ik_rig_hash;  // RUN_IK: 0 = the target rig
};

union Settings {
    ages_rt_scale_source_settings scale_source;
    ages_rt_pelvis_motion_settings pelvis;
    ages_rt_fk_chains_settings fk;
    ages_rt_ik_chains_settings ik;
    ages_rt_run_ik_settings run_ik;
    ages_rt_root_motion_settings root_motion;
    ages_rt_pin_bone_settings pin;
    ages_rt_speed_planting_settings speed;
    ages_rt_stride_warping_settings stride;
    ages_rt_floor_constraint_settings floor;
    ages_rt_blend_to_source_settings blend;
    ages_rt_offset_goals_settings offset;
    ages_rt_scale_goals_settings scale_goals;
    ages_rt_stretch_chain_settings stretch;
    ages_rt_align_pole_settings pole;
    ages_rt_additive_pose_settings additive;
    ages_rt_copy_base_pose_settings copy_base;
    ages_rt_curve_remap_settings curves;
    ages_rt_filter_bone_settings filter;
    ages_rt_retarget_pose_settings retarget_pose;
    uint32_t header[2];
};

// Where each kind keeps its item array: byte offsets in the settings struct of
// the pointer and the count (0 = no items), the item size, and whether an item
// starts with a target chain name.
struct KindInfo {
    uint32_t settings_size;
    uint32_t items_at;
    uint32_t count_at;
    uint32_t item_size;
    bool named;
};

#define AGES_RT_ITEMS(S, member, count, Item, named) \
    {sizeof(S), offsetof(S, member), offsetof(S, count), sizeof(Item), named}
#define AGES_RT_PLAIN(S) {sizeof(S), 0, 0, 0, false}

KindInfo kind_info(int32_t kind)
{
    switch (kind) {
    case AGES_RETARGET_OP_SCALE_SOURCE: return AGES_RT_PLAIN(ages_rt_scale_source_settings);
    case AGES_RETARGET_OP_PELVIS_MOTION: return AGES_RT_PLAIN(ages_rt_pelvis_motion_settings);
    case AGES_RETARGET_OP_FK_CHAINS:
        return AGES_RT_ITEMS(ages_rt_fk_chains_settings, chains, chain_count, ages_rt_fk_chain, true);
    case AGES_RETARGET_OP_IK_CHAINS:
        return AGES_RT_ITEMS(ages_rt_ik_chains_settings, chains, chain_count, ages_rt_ik_chain, true);
    case AGES_RETARGET_OP_RUN_IK:
        return AGES_RT_ITEMS(ages_rt_run_ik_settings, chains, chain_count, ages_rt_run_ik_chain, true);
    case AGES_RETARGET_OP_ROOT_MOTION: return AGES_RT_PLAIN(ages_rt_root_motion_settings);
    case AGES_RETARGET_OP_PIN_BONE:
        return AGES_RT_ITEMS(ages_rt_pin_bone_settings, pairs, pair_count, ages_rt_bone_pair, false);
    case AGES_RETARGET_OP_SPEED_PLANTING:
        return AGES_RT_ITEMS(ages_rt_speed_planting_settings, chains, chain_count, ages_rt_speed_plant_chain, true);
    case AGES_RETARGET_OP_STRIDE_WARPING:
        return AGES_RT_ITEMS(ages_rt_stride_warping_settings, chains, chain_count, ages_rt_stride_chain, true);
    case AGES_RETARGET_OP_FLOOR_CONSTRAINT:
        return AGES_RT_ITEMS(ages_rt_floor_constraint_settings, chains, chain_count, ages_rt_floor_chain, true);
    case AGES_RETARGET_OP_BLEND_TO_SOURCE:
        return AGES_RT_ITEMS(ages_rt_blend_to_source_settings, chains, chain_count, ages_rt_blend_chain, true);
    case AGES_RETARGET_OP_OFFSET_GOALS:
        return AGES_RT_ITEMS(ages_rt_offset_goals_settings, chains, chain_count, ages_rt_offset_chain, true);
    case AGES_RETARGET_OP_SCALE_GOALS:
        return AGES_RT_ITEMS(ages_rt_scale_goals_settings, chains, chain_count, ages_rt_scale_chain, true);
    case AGES_RETARGET_OP_STRETCH_CHAIN:
        return AGES_RT_ITEMS(ages_rt_stretch_chain_settings, chains, chain_count, ages_rt_stretch_chain, true);
    case AGES_RETARGET_OP_ALIGN_POLE:
        return AGES_RT_ITEMS(ages_rt_align_pole_settings, chains, chain_count, ages_rt_pole_chain, true);
    case AGES_RETARGET_OP_ADDITIVE_POSE: return AGES_RT_PLAIN(ages_rt_additive_pose_settings);
    case AGES_RETARGET_OP_COPY_BASE_POSE: return AGES_RT_PLAIN(ages_rt_copy_base_pose_settings);
    case AGES_RETARGET_OP_CURVE_REMAP:
        return AGES_RT_ITEMS(ages_rt_curve_remap_settings, pairs, pair_count, ages_rt_curve_pair, false);
    case AGES_RETARGET_OP_FILTER_BONE: return AGES_RT_PLAIN(ages_rt_filter_bone_settings);
    case AGES_RETARGET_OP_RETARGET_POSE: return AGES_RT_PLAIN(ages_rt_retarget_pose_settings);
    default: return {0, 0, 0, 0, false};
    }
}

// Ops that edit the IK goals of a Run IK op and so must be its children.
bool is_goal_op(int32_t kind)
{
    switch (kind) {
    case AGES_RETARGET_OP_IK_CHAINS:
    case AGES_RETARGET_OP_SPEED_PLANTING:
    case AGES_RETARGET_OP_STRIDE_WARPING:
    case AGES_RETARGET_OP_FLOOR_CONSTRAINT:
    case AGES_RETARGET_OP_BLEND_TO_SOURCE:
    case AGES_RETARGET_OP_OFFSET_GOALS:
    case AGES_RETARGET_OP_SCALE_GOALS: return true;
    default: return false;
    }
}

struct Limits {
    uint32_t source_bones;
    uint32_t target_bones;
    uint32_t target_chains;
    uint32_t pose_count[2];
};

bool finite_floats(const float* v, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        if (!isfinite(v[i])) return false;
    return true;
}
bool finite3(const ages_vec3& v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
bool finite4(const ages_quat& q) { return isfinite(q.x) && isfinite(q.y) && isfinite(q.z) && isfinite(q.w); }
bool finite_transform(const ages_transform& t) { return finite3(t.pos) && finite4(t.rot) && finite3(t.scale); }
bool bone_in(int32_t bone, uint32_t count) { return bone >= 0 && uint32_t(bone) < count; }
bool bone_or_none(int32_t bone, uint32_t count) { return bone == AGES_ANIM_NO_BONE || bone_in(bone, count); }

#define F(x) isfinite(x)

// The numbers and indices of one op. `items` is item_count items of the kind.
bool check_op(int32_t kind, const Settings& s, const void* items, uint32_t item_count, const int32_t* extra,
              uint32_t extra_count, const Limits& l)
{
    const auto all_bones = [&](uint32_t bones) {
        for (uint32_t i = 0; i < extra_count; ++i)
            if (!bone_in(extra[i], bones)) return false;
        return true;
    };
    switch (kind) {
    case AGES_RETARGET_OP_SCALE_SOURCE: {
        const auto& m = s.scale_source;
        return F(m.scale) && m.scale > 0.0f && (m.pivot == AGES_RT_PIVOT_ORIGIN || m.pivot == AGES_RT_PIVOT_BONE) &&
               (m.pivot != AGES_RT_PIVOT_BONE || bone_in(m.pivot_bone, l.source_bones)) && extra_count == 0;
    }
    case AGES_RETARGET_OP_PELVIS_MOTION: {
        const auto& m = s.pelvis;
        return bone_or_none(m.source_pelvis, l.source_bones) && bone_or_none(m.target_pelvis, l.target_bones) &&
               finite_floats(m.blend_to_absolute, 3) && F(m.floor_constraint_weight) && F(m.source_crotch_offset) &&
               F(m.target_crotch_offset) && F(m.ground_falloff_height_percent) && F(m.rotation_alpha) &&
               finite4(m.rotation_offset_local) && finite4(m.rotation_offset_global) && F(m.translation_alpha) &&
               finite3(m.translation_offset_local) && finite3(m.translation_offset_global) &&
               F(m.blend_to_source_translation) && finite_floats(m.blend_to_source_weights, 3) &&
               F(m.scale_horizontal) && F(m.scale_vertical) && F(m.affect_ik_horizontal) && F(m.affect_ik_vertical) &&
               extra_count == 0;
    }
    case AGES_RETARGET_OP_FK_CHAINS: {
        const auto* c = static_cast<const ages_rt_fk_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (c[i].rotation_mode < AGES_RT_FK_ROT_NONE || c[i].rotation_mode > AGES_RT_FK_ROT_COPY_LOCAL ||
                c[i].translation_mode < AGES_RT_FK_POS_NONE ||
                c[i].translation_mode > AGES_RT_FK_POS_ORIENT_AND_SCALE || !F(c[i].rotation_alpha) ||
                !F(c[i].translation_alpha))
                return false;
        return extra_count == 0;
    }
    case AGES_RETARGET_OP_IK_CHAINS: {
        const auto* c = static_cast<const ages_rt_ik_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].blend_to_source) || !F(c[i].blend_to_source_translation) ||
                !F(c[i].blend_to_source_rotation) || !finite_floats(c[i].blend_to_source_weights, 3) ||
                !finite3(c[i].static_offset) || !finite3(c[i].static_local_offset) ||
                !finite4(c[i].static_rotation_offset) || !F(c[i].scale_vertical) || !F(c[i].extension))
                return false;
        return extra_count == 0;
    }
    case AGES_RETARGET_OP_RUN_IK: {
        const auto* c = static_cast<const ages_rt_run_ik_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].chain_position_alpha) || !F(c[i].chain_rotation_alpha) || !F(c[i].final_position_alpha) ||
                !F(c[i].final_rotation_alpha))
                return false;
        return extra_count == 0;
    }
    case AGES_RETARGET_OP_ROOT_MOTION: {
        const auto& m = s.root_motion;
        return bone_in(m.source_root, l.source_bones) && bone_in(m.target_root, l.target_bones) &&
               bone_or_none(m.target_pelvis, l.target_bones) && m.root_motion_source >= 0 &&
               m.root_motion_source <= AGES_RT_ROOT_FROM_TARGET_PELVIS && m.height_source >= 0 &&
               m.height_source <= AGES_RT_ROOT_HEIGHT_SNAP_GROUND && finite_transform(m.global_offset) &&
               extra_count == 0;
    }
    case AGES_RETARGET_OP_PIN_BONE: {
        const auto& m = s.pin;
        if (m.copy_from_skeleton != AGES_RT_SOURCE && m.copy_from_skeleton != AGES_RT_TARGET) return false;
        if (m.translation_mode < 0 || m.translation_mode > AGES_RT_PIN_POS_COPY_GLOBAL_KEEP_OFFSET ||
            m.rotation_mode < 0 || m.rotation_mode > AGES_RT_PIN_ROT_KEEP_OFFSET ||
            !finite_transform(m.global_offset) || !finite_transform(m.local_offset))
            return false;
        const uint32_t from = m.copy_from_skeleton == AGES_RT_SOURCE ? l.source_bones : l.target_bones;
        const auto* p = static_cast<const ages_rt_bone_pair*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!bone_in(p[i].copy_from, from) || !bone_in(p[i].copy_to, l.target_bones)) return false;
        return extra_count == 0;
    }
    case AGES_RETARGET_OP_SPEED_PLANTING: {
        const auto& m = s.speed;
        const auto* c = static_cast<const ages_rt_speed_plant_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].alpha)) return false;
        return F(m.alpha) && F(m.speed_threshold) && m.blend_method >= 0 &&
               m.blend_method <= AGES_RT_PLANT_MOVE_TOWARDS && F(m.max_blend_speed) && F(m.time_to_max_speed) &&
               F(m.arrival_speed_gain) && F(m.spring_strength) && F(m.stiffness) && extra_count == 0;
    }
    case AGES_RETARGET_OP_STRIDE_WARPING: {
        const auto& m = s.stride;
        const auto* c = static_cast<const ages_rt_stride_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].alpha)) return false;
        if (extra_count != 1 || extra[0] < -1 || extra[0] >= int32_t(l.target_chains)) return false;
        if (m.direction_source == AGES_RT_WARP_DIR_CHAIN && extra[0] < 0) return false;
        return F(m.alpha) && m.direction_source >= 0 && m.direction_source <= AGES_RT_WARP_DIR_ROOT_BONE &&
               F(m.warp_forwards) && F(m.sideways_offset) && F(m.warp_splay);
    }
    case AGES_RETARGET_OP_FLOOR_CONSTRAINT: {
        const auto& m = s.floor;
        const auto* c = static_cast<const ages_rt_floor_chain*>(items);
        uint64_t toes = 0;
        for (uint32_t i = 0; i < item_count; ++i) {
            if (!F(c[i].alpha) || !F(c[i].maintain_height_offset) || !F(c[i].foot_medial_offset) ||
                !F(c[i].foot_lateral_offset) || !F(c[i].foot_heel_offset) || !F(c[i].foot_toe_offset) ||
                !F(c[i].foot_vertical_offset) || !F(c[i].toes_alpha) || !F(c[i].toes_responsiveness) ||
                !F(c[i].toes_cutoff_frequency) || !F(c[i].toes_velocity_cutoff_frequency) ||
                c[i].toe_count > kMaxFloorToes)
                return false;
            toes += c[i].toe_count;
        }
        if (uint64_t(extra_count) != toes * (sizeof(ages_rt_floor_toe) / 4)) return false;
        const auto* t = reinterpret_cast<const ages_rt_floor_toe*>(extra);
        for (uint64_t i = 0; i < toes; ++i)
            if (!bone_in(t[i].bone, l.target_bones) || !F(t[i].length) || !F(t[i].yaw_offset) ||
                !F(t[i].vertical_offset))
                return false;
        return F(m.alpha) && F(m.height_falloff_offset) && F(m.height_falloff_distance);
    }
    case AGES_RETARGET_OP_BLEND_TO_SOURCE: {
        const auto* c = static_cast<const ages_rt_blend_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].blend_to_source) || !F(c[i].translation_alpha) || !F(c[i].rotation_alpha) ||
                !finite_floats(c[i].translation_axis_alpha, 3) || !F(c[i].apply_pelvis_offset))
                return false;
        return F(s.blend.alpha) && extra_count == 0;
    }
    case AGES_RETARGET_OP_OFFSET_GOALS: {
        const auto* c = static_cast<const ages_rt_offset_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].alpha) || !finite3(c[i].global_translation) || !finite3(c[i].local_translation) ||
                !finite4(c[i].global_rotation) || !finite4(c[i].local_rotation))
                return false;
        return F(s.offset.alpha) && F(s.offset.translation_alpha) && F(s.offset.rotation_alpha) && extra_count == 0;
    }
    case AGES_RETARGET_OP_SCALE_GOALS: {
        const auto* c = static_cast<const ages_rt_scale_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].scale_vertical) || !F(c[i].scale_horizontal) || !F(c[i].scale_along_chain)) return false;
        return F(s.scale_goals.alpha) && extra_count == 0;
    }
    case AGES_RETARGET_OP_STRETCH_CHAIN: {
        const auto* c = static_cast<const ages_rt_stretch_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].match_source_length) || !F(c[i].scale_chain_length)) return false;
        return extra_count == 0;
    }
    case AGES_RETARGET_OP_ALIGN_POLE: {
        const auto* c = static_cast<const ages_rt_pole_chain*>(items);
        for (uint32_t i = 0; i < item_count; ++i)
            if (!F(c[i].align_alpha) || !F(c[i].static_angular_offset)) return false;
        return F(s.pole.alpha) && extra_count == 0;
    }
    case AGES_RETARGET_OP_ADDITIVE_POSE:
        return F(s.additive.alpha) && bone_or_none(s.additive.pelvis_bone, l.target_bones) && extra_count == 1 &&
               extra[0] >= 0 && uint32_t(extra[0]) < l.pose_count[AGES_RT_TARGET];
    case AGES_RETARGET_OP_COPY_BASE_POSE:
        return bone_or_none(s.copy_base.copy_from_start, l.target_bones) && all_bones(l.target_bones);
    case AGES_RETARGET_OP_CURVE_REMAP: return extra_count == 0;
    case AGES_RETARGET_OP_FILTER_BONE: {
        const auto& m = s.filter;
        return F(m.alpha) && F(m.responsiveness) && F(m.cutoff_frequency) && F(m.velocity_cutoff_frequency) &&
               all_bones(l.target_bones);
    }
    case AGES_RETARGET_OP_RETARGET_POSE:
        if (extra_count != 2) return false;
        for (uint32_t side = 0; side < 2; ++side)
            if (extra[side] < -1 || extra[side] >= int32_t(l.pose_count[side])) return false;
        return true;
    default: return false;
    }
}
#undef F

// Explicit padding fields are cleared so equal inputs cook to equal blobs.
void clear_padding(int32_t kind, Settings& s, uint8_t* items, uint32_t count)
{
    const auto clear_items = [&](uint32_t stride, uint32_t at) {
        for (uint32_t i = 0; i < count; ++i) memset(items + uint64_t(i) * stride + at, 0, 4);
    };
    switch (kind) {
    case AGES_RETARGET_OP_FK_CHAINS:
        s.fk._pad0 = 0;
        clear_items(sizeof(ages_rt_fk_chain), offsetof(ages_rt_fk_chain, _pad0));
        break;
    case AGES_RETARGET_OP_IK_CHAINS: s.ik._pad0 = 0; break;
    case AGES_RETARGET_OP_RUN_IK: s.run_ik._pad0 = 0; break;
    case AGES_RETARGET_OP_ROOT_MOTION: s.root_motion.global_offset._pad0 = s.root_motion.global_offset._pad1 = 0; break;
    case AGES_RETARGET_OP_PIN_BONE:
        s.pin.global_offset._pad0 = s.pin.global_offset._pad1 = 0;
        s.pin.local_offset._pad0 = s.pin.local_offset._pad1 = 0;
        break;
    case AGES_RETARGET_OP_SPEED_PLANTING: s.speed._pad0 = 0; break;
    case AGES_RETARGET_OP_STRIDE_WARPING: s.stride._pad0 = s.stride._pad1 = 0; break;
    case AGES_RETARGET_OP_FLOOR_CONSTRAINT:
        clear_items(sizeof(ages_rt_floor_chain), offsetof(ages_rt_floor_chain, _pad0));
        break;
    case AGES_RETARGET_OP_BLEND_TO_SOURCE:
        clear_items(sizeof(ages_rt_blend_chain), offsetof(ages_rt_blend_chain, _pad0));
        break;
    case AGES_RETARGET_OP_OFFSET_GOALS:
        clear_items(sizeof(ages_rt_offset_chain), offsetof(ages_rt_offset_chain, _pad0));
        break;
    case AGES_RETARGET_OP_SCALE_GOALS:
        clear_items(sizeof(ages_rt_scale_chain), offsetof(ages_rt_scale_chain, _pad0));
        break;
    case AGES_RETARGET_OP_STRETCH_CHAIN:
        s.stretch._pad0 = 0;
        clear_items(sizeof(ages_rt_stretch_chain), offsetof(ages_rt_stretch_chain, _pad0));
        break;
    case AGES_RETARGET_OP_COPY_BASE_POSE: s.copy_base._pad0 = 0; break;
    case AGES_RETARGET_OP_CURVE_REMAP: s.curves._pad0 = 0; break;
    default: break;
    }
}

bool name_ok(const char* name) { return name && name[0] && strlen(name) <= kMaxNameLength; }

int32_t chain_index(const RigAsset& rig, const char* name)
{
    return name_ok(name) ? rig.find_chain(ages_name_id(name)) : -1;
}

// Everything cooking one op needs.
struct Cooker {
    Host host;
    const RigSource& rigs;
    const ages_retargeter_desc& desc;
    const RigAsset& target;
    Limits limits;
    uint32_t pose_names[2][kMaxRetargetPoses];

    int32_t pose_index(uint32_t side, const char* name) const
    {
        if (!name_ok(name)) return -1;
        const uint32_t id = ages_name_id(name);
        for (uint32_t i = 0; i < limits.pose_count[side]; ++i)
            if (pose_names[side][i] == id) return int32_t(i);
        return -1;
    }

    ages_result cook(anim::AssetBuilder& builder, const ages_retarget_op_desc& op, OpRecord& record) const
    {
        const KindInfo info = kind_info(op.kind);
        if (!info.settings_size || !op.settings) return AGES_ERR_INVALID_ARG;
        Settings s;
        memset(&s, 0, sizeof(s));
        uint32_t header[2];
        memcpy(header, op.settings, sizeof(header));
        if (header[0] < info.settings_size || header[1] != 1) return AGES_ERR_INVALID_ARG;
        memcpy(&s, op.settings, info.settings_size);
        s.header[0] = info.settings_size;

        Array<uint64_t> items(host, AGES_MEM_TEMP);
        Array<int32_t> item_chains(host, AGES_MEM_TEMP);
        Array<int32_t> extra(host, AGES_MEM_TEMP);
        uint32_t count = 0;
        if (info.items_at) {
            const void* source = nullptr;
            uint8_t* bytes = reinterpret_cast<uint8_t*>(&s);
            memcpy(&source, bytes + info.items_at, sizeof(source));
            memcpy(&count, bytes + info.count_at, sizeof(count));
            memset(bytes + info.items_at, 0, sizeof(source));
            const uint32_t limit = info.named ? AGES_RETARGET_MAX_CHAINS : AGES_ANIM_MAX_BONES;
            if (count > limit || (count && !source)) return AGES_ERR_INVALID_ARG;
            if (!items.resize(uint32_t((uint64_t(count) * info.item_size + 7) / 8))) return AGES_ERR_OUT_OF_MEMORY;
            if (count) memcpy(items.data(), source, size_t(count) * info.item_size);
        }
        uint8_t* item_bytes = reinterpret_cast<uint8_t*>(items.data());
        if (info.named) {
            for (uint32_t i = 0; i < count; ++i) {
                const char* name = nullptr;
                memcpy(&name, item_bytes + uint64_t(i) * info.item_size, sizeof(name));
                memset(item_bytes + uint64_t(i) * info.item_size, 0, sizeof(name));
                const int32_t chain = chain_index(target, name);
                if (chain < 0) return AGES_ERR_NOT_FOUND;
                for (uint32_t k = 0; k < i; ++k)
                    if (item_chains[k] == chain) return AGES_ERR_INVALID_ARG;
                if (!item_chains.push(chain)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }

        const auto push_ints = [&](const int32_t* v, uint32_t n) {
            for (uint32_t i = 0; i < n; ++i)
                if (!extra.push(v[i])) return false;
            return true;
        };
        switch (op.kind) {
        case AGES_RETARGET_OP_RUN_IK:
            if (s.run_ik.rig) {
                RigRef rig;
                if (!rigs.by_id(rigs.user, s.run_ik.rig, &rig)) return AGES_ERR_NOT_FOUND;
                // The IK rig drives the target skeleton.
                if (rig.rig->def.skeleton.content_hash != target.def.skeleton.content_hash)
                    return AGES_ERR_INVALID_ARG;
                record.ik_rig_hash = rig.rig->content_hash;
                s.run_ik.rig = 0;
            }
            break;
        case AGES_RETARGET_OP_FLOOR_CONSTRAINT: {
            auto* chains = reinterpret_cast<ages_rt_floor_chain*>(item_bytes);
            for (uint32_t i = 0; i < count; ++i) {
                if (chains[i].toe_count > kMaxFloorToes || (chains[i].toe_count && !chains[i].toes))
                    return AGES_ERR_INVALID_ARG;
                if (!push_ints(reinterpret_cast<const int32_t*>(chains[i].toes),
                               chains[i].toe_count * uint32_t(sizeof(ages_rt_floor_toe) / 4)))
                    return AGES_ERR_OUT_OF_MEMORY;
                chains[i].toes = nullptr;
            }
            break;
        }
        case AGES_RETARGET_OP_STRIDE_WARPING: {
            int32_t direction = -1;
            if (s.stride.direction_chain && s.stride.direction_chain[0]) {
                direction = chain_index(target, s.stride.direction_chain);
                if (direction < 0) return AGES_ERR_NOT_FOUND;
            }
            s.stride.direction_chain = nullptr;
            if (!extra.push(direction)) return AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        case AGES_RETARGET_OP_ADDITIVE_POSE: {
            const int32_t pose = pose_index(AGES_RT_TARGET, s.additive.pose);
            if (pose < 0) return AGES_ERR_NOT_FOUND;
            s.additive.pose = nullptr;
            if (!extra.push(pose)) return AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        case AGES_RETARGET_OP_RETARGET_POSE: {
            const char* names[2] = {s.retarget_pose.source_pose, s.retarget_pose.target_pose};
            s.retarget_pose.source_pose = nullptr;
            s.retarget_pose.target_pose = nullptr;
            for (uint32_t side = 0; side < 2; ++side) {
                int32_t pose = -1;
                if (names[side] && names[side][0]) {
                    pose = pose_index(side, names[side]);
                    if (pose < 0) return AGES_ERR_NOT_FOUND;
                }
                if (!extra.push(pose)) return AGES_ERR_OUT_OF_MEMORY;
            }
            break;
        }
        case AGES_RETARGET_OP_COPY_BASE_POSE: {
            const auto& m = s.copy_base;
            if (m.exclude_count > limits.target_bones || (m.exclude_count && !m.exclude_bones))
                return AGES_ERR_INVALID_ARG;
            if (!push_ints(m.exclude_bones, m.exclude_count)) return AGES_ERR_OUT_OF_MEMORY;
            s.copy_base.exclude_bones = nullptr;
            break;
        }
        case AGES_RETARGET_OP_FILTER_BONE: {
            const auto& m = s.filter;
            if (m.bone_count > limits.target_bones || (m.bone_count && !m.bones)) return AGES_ERR_INVALID_ARG;
            if (!push_ints(m.bones, m.bone_count)) return AGES_ERR_OUT_OF_MEMORY;
            s.filter.bones = nullptr;
            break;
        }
        default: break;
        }

        clear_padding(op.kind, s, item_bytes, count);
        if (!check_op(op.kind, s, item_bytes, count, extra.data(), extra.size(), limits)) return AGES_ERR_INVALID_ARG;

        record.settings_size = info.settings_size;
        record.settings_off = builder.append(&s, info.settings_size);
        record.item_count = count;
        record.items_off = builder.append(item_bytes, uint64_t(count) * info.item_size);
        record.item_chains_off = builder.append_array(item_chains.data(), item_chains.size());
        record.extra_count = extra.size();
        record.extra_off = builder.append_array(extra.data(), extra.size());
        return AGES_OK;
    }
};

}  // namespace

ages_result retargeter_cook_blob(Host host, const RigSource& rigs, const ages_retargeter_desc& desc,
                                 const ages_writer* out)
{
    if (desc.source_pose_count > kMaxRetargetPoses || desc.target_pose_count > kMaxRetargetPoses ||
        desc.chain_map_count > AGES_RETARGET_MAX_CHAINS || desc.op_count > AGES_RETARGET_MAX_OPS ||
        (desc.source_pose_count && !desc.source_poses) || (desc.target_pose_count && !desc.target_poses) ||
        (desc.chain_map_count && !desc.chain_map) || (desc.op_count && !desc.ops))
        return AGES_ERR_INVALID_ARG;
    RigRef rig[2];
    if (!rigs.by_id(rigs.user, desc.source_rig, &rig[0]) || !rigs.by_id(rigs.user, desc.target_rig, &rig[1]))
        return AGES_ERR_NOT_FOUND;
    const RigAsset& source = *rig[AGES_RT_SOURCE].rig;
    const RigAsset& target = *rig[AGES_RT_TARGET].rig;

    anim::AssetBuilder builder(host);
    RtHeader header = {};
    const uint32_t header_at = builder.append(nullptr, sizeof(header));
    Cooker cooker = {host, rigs, desc, target,
                     {source.def.skeleton.bone_count, target.def.skeleton.bone_count, target.def.chain_count,
                      {desc.source_pose_count, desc.target_pose_count}},
                     {}};

    const ages_retarget_pose_desc* poses[2] = {desc.source_poses, desc.target_poses};
    const uint32_t current[2] = {desc.source_pose_current, desc.target_pose_current};
    Array<ages_quat> offsets(host, AGES_MEM_TEMP);
    for (uint32_t side = 0; side < 2; ++side) {
        const uint32_t count = cooker.limits.pose_count[side];
        const uint32_t bones = rig[side].rig->def.skeleton.bone_count;
        if (current[side] != 0 && current[side] >= count) return AGES_ERR_INVALID_ARG;
        PoseRecord records[kMaxRetargetPoses] = {};
        for (uint32_t i = 0; i < count; ++i) {
            const ages_retarget_pose_desc& p = poses[side][i];
            if (!name_ok(p.name) || p.bone_count != bones || !p.bone_rotation_offsets ||
                !finite3(p.root_translation_offset))
                return AGES_ERR_INVALID_ARG;
            records[i].name_id = ages_name_id(p.name);
            for (uint32_t k = 0; k < i; ++k)
                if (records[k].name_id == records[i].name_id) return AGES_ERR_INVALID_ARG;
            cooker.pose_names[side][i] = records[i].name_id;
            records[i].root_offset = p.root_translation_offset;
            if (!offsets.resize(bones)) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t b = 0; b < bones; ++b) {
                const ages_quat q = p.bone_rotation_offsets[b];
                const float length_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
                if (!finite4(q) || !(length_sq > 0.25f && length_sq < 4.0f)) return AGES_ERR_INVALID_ARG;
                const float scale = 1.0f / sqrtf(length_sq);
                offsets[b] = {q.x * scale, q.y * scale, q.z * scale, q.w * scale};
            }
            records[i].offsets_off = builder.append_array(offsets.data(), bones);
        }
        header.rig_hash[side] = rig[side].rig->content_hash;
        header.bone_count[side] = bones;
        header.pose_count[side] = count;
        header.pose_current[side] = current[side];
        header.poses_off[side] = builder.append_array(records, count);
    }

    int32_t chain_map[AGES_RETARGET_MAX_CHAINS];
    bool listed[AGES_RETARGET_MAX_CHAINS] = {};
    for (uint32_t i = 0; i < AGES_RETARGET_MAX_CHAINS; ++i) chain_map[i] = -1;
    for (uint32_t i = 0; i < desc.chain_map_count; ++i) {
        const int32_t to = chain_index(target, desc.chain_map[i].target_chain);
        if (to < 0) return AGES_ERR_NOT_FOUND;
        if (listed[to]) return AGES_ERR_INVALID_ARG;
        listed[to] = true;
        const char* from = desc.chain_map[i].source_chain;
        if (!from || !from[0]) continue;
        chain_map[to] = chain_index(source, from);
        if (chain_map[to] < 0) return AGES_ERR_NOT_FOUND;
    }
    header.chain_count = target.def.chain_count;
    header.chain_map_off = builder.append_array(chain_map, header.chain_count);

    OpRecord records[AGES_RETARGET_MAX_OPS] = {};
    for (uint32_t i = 0; i < desc.op_count; ++i) {
        const ages_retarget_op_desc& op = desc.ops[i];
        OpRecord& record = records[i];
        if (!name_ok(op.name)) return AGES_ERR_INVALID_ARG;
        record.kind = op.kind;
        record.enabled = op.enabled ? 1u : 0u;
        record.parent = op.parent;
        record.lod_threshold = op.lod_threshold;
        record.name_id = ages_name_id(op.name);
        for (uint32_t k = 0; k < i; ++k)
            if (records[k].name_id == record.name_id) return AGES_ERR_INVALID_ARG;
        if (is_goal_op(op.kind)) {
            if (op.parent < 0 || op.parent >= int32_t(i) || records[op.parent].kind != AGES_RETARGET_OP_RUN_IK)
                return AGES_ERR_INVALID_ARG;
        } else if (op.parent != -1) {
            return AGES_ERR_INVALID_ARG;
        }
        const ages_result result = cooker.cook(builder, op, record);
        if (result < 0) return result;
    }
    header.op_count = desc.op_count;
    header.ops_off = builder.append_array(records, desc.op_count);

    if (!builder.ok()) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(builder.at(header_at), &header, sizeof(header));
    return builder.finish(AGES_ASSET_RETARGETER, AGES_RETARGET_RETARGETER_BLOB_VERSION, out);
}

ages_result retargeter_parse(const RigSource& rigs, const void* blob, uint64_t size, RetargeterAsset* out)
{
    const ages_result check =
        anim::asset_check(blob, size, AGES_ASSET_RETARGETER, AGES_RETARGET_RETARGETER_BLOB_VERSION);
    if (check < 0) return check;
    const uint64_t header_at = (sizeof(ages_asset_header) + anim::kAssetAlign - 1) & ~uint64_t(anim::kAssetAlign - 1);
    const RtHeader* h = anim::asset_array<RtHeader>(blob, size, header_at, 1);
    if (!h || h->op_count > AGES_RETARGET_MAX_OPS || h->chain_count > AGES_RETARGET_MAX_CHAINS ||
        h->pose_count[0] > kMaxRetargetPoses || h->pose_count[1] > kMaxRetargetPoses)
        return AGES_ERR_CORRUPT_DATA;

    RigRef rig[2];
    for (uint32_t side = 0; side < 2; ++side) {
        if (!rigs.by_hash(rigs.user, h->rig_hash[side], &rig[side])) return AGES_ERR_NOT_FOUND;
        if (rig[side].rig->def.skeleton.bone_count != h->bone_count[side]) return AGES_ERR_CORRUPT_DATA;
        if (h->pose_current[side] != 0 && h->pose_current[side] >= h->pose_count[side]) return AGES_ERR_CORRUPT_DATA;
    }
    const RigAsset& target = *rig[AGES_RT_TARGET].rig;
    if (h->chain_count != target.def.chain_count) return AGES_ERR_CORRUPT_DATA;
    const Limits limits = {h->bone_count[0], h->bone_count[1], h->chain_count, {h->pose_count[0], h->pose_count[1]}};

    for (uint32_t side = 0; side < 2; ++side) {
        const PoseRecord* poses = anim::asset_array<PoseRecord>(blob, size, h->poses_off[side], h->pose_count[side]);
        if (!poses) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t i = 0; i < h->pose_count[side]; ++i) {
            const ages_quat* offsets =
                anim::asset_array<ages_quat>(blob, size, poses[i].offsets_off, h->bone_count[side]);
            if (!offsets || !finite3(poses[i].root_offset)) return AGES_ERR_CORRUPT_DATA;
            for (uint32_t b = 0; b < h->bone_count[side]; ++b)
                if (!finite4(offsets[b])) return AGES_ERR_CORRUPT_DATA;
            if (out) out->poses[side][i] = {poses[i].name_id, offsets, poses[i].root_offset};
        }
    }

    const int32_t* chain_map = anim::asset_array<int32_t>(blob, size, h->chain_map_off, h->chain_count);
    const OpRecord* ops = anim::asset_array<OpRecord>(blob, size, h->ops_off, h->op_count);
    if (!chain_map || !ops) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->chain_count; ++i)
        if (chain_map[i] < -1 || chain_map[i] >= int32_t(rig[AGES_RT_SOURCE].rig->def.chain_count))
            return AGES_ERR_CORRUPT_DATA;

    for (uint32_t i = 0; i < h->op_count; ++i) {
        const OpRecord& r = ops[i];
        const KindInfo info = kind_info(r.kind);
        if (!info.settings_size || r.settings_size != info.settings_size || r.enabled > 1) return AGES_ERR_CORRUPT_DATA;
        if (is_goal_op(r.kind)) {
            if (r.parent < 0 || r.parent >= int32_t(i) || ops[r.parent].kind != AGES_RETARGET_OP_RUN_IK)
                return AGES_ERR_CORRUPT_DATA;
        } else if (r.parent != -1) {
            return AGES_ERR_CORRUPT_DATA;
        }
        const uint32_t limit = info.named ? AGES_RETARGET_MAX_CHAINS : AGES_ANIM_MAX_BONES;
        if ((!info.items_at && r.item_count) || r.item_count > limit) return AGES_ERR_CORRUPT_DATA;
        const uint8_t* settings = anim::asset_array<uint8_t>(blob, size, r.settings_off, info.settings_size);
        const uint8_t* items =
            anim::asset_array<uint8_t>(blob, size, r.items_off, uint64_t(r.item_count) * info.item_size);
        const uint32_t chain_items = info.named ? r.item_count : 0;
        const int32_t* item_chains = anim::asset_array<int32_t>(blob, size, r.item_chains_off, chain_items);
        const int32_t* extra = anim::asset_array<int32_t>(blob, size, r.extra_off, r.extra_count);
        if (!settings || !items || !item_chains || !extra || r.settings_off % 8 || r.items_off % 8)
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < chain_items; ++k)
            if (item_chains[k] < 0 || item_chains[k] >= int32_t(h->chain_count)) return AGES_ERR_CORRUPT_DATA;
        Settings s;
        memset(&s, 0, sizeof(s));
        memcpy(&s, settings, info.settings_size);
        if (info.items_at) {
            uint32_t count;
            memcpy(&count, settings + info.count_at, sizeof(count));
            if (count != r.item_count) return AGES_ERR_CORRUPT_DATA;
        }
        // Pointers in a blob are never followed.
        if (r.kind == AGES_RETARGET_OP_RUN_IK) s.run_ik.rig = 0;
        if (!check_op(r.kind, s, items, r.item_count, extra, r.extra_count, limits)) return AGES_ERR_CORRUPT_DATA;

        RigRef ik = rig[AGES_RT_TARGET];
        bool extra_ref = false;
        if (r.kind == AGES_RETARGET_OP_RUN_IK && r.ik_rig_hash) {
            if (!rigs.by_hash(rigs.user, r.ik_rig_hash, &ik)) return AGES_ERR_NOT_FOUND;
            if (ik.rig->def.skeleton.content_hash != target.def.skeleton.content_hash) return AGES_ERR_CORRUPT_DATA;
            extra_ref = true;
        }
        if (!out) continue;
        rt::OpDef& op = out->ops[i];
        op = rt::OpDef();
        op.kind = r.kind;
        op.enabled = r.enabled;
        op.parent = r.parent;
        op.lod_threshold = r.lod_threshold;
        op.settings = settings;
        op.settings_size = info.settings_size;
        op.items = items;
        op.item_chains = item_chains;
        op.item_count = r.item_count;
        op.extra = extra;
        op.extra_count = r.extra_count;
        if (r.kind == AGES_RETARGET_OP_RUN_IK) op.ik_rig = &ik.rig->def;
        out->ik_rig_id[i] = extra_ref ? ik.id : 0;
    }

    if (!out) return AGES_OK;
    for (uint32_t side = 0; side < 2; ++side) {
        out->rig_id[side] = rig[side].id;
        out->def.side[side].rig = &rig[side].rig->def;
        out->def.side[side].chain_names = rig[side].rig->chain_names;
        out->def.side[side].poses = out->poses[side];
        out->def.side[side].pose_count = h->pose_count[side];
        out->def.side[side].current_pose = h->pose_current[side];
    }
    for (uint32_t i = 0; i < h->chain_count; ++i) out->chain_map[i] = chain_map[i];
    out->def.chain_map = out->chain_map;
    out->def.ops = out->ops;
    out->def.op_count = h->op_count;
    return AGES_OK;
}

}  // namespace retarget
}  // namespace ages
