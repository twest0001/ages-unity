// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/rig_asset.hpp"

#include <string.h>

#include "src/util.hpp"

namespace ages {
namespace retarget {

namespace {

struct RigHeader {
    uint64_t skeleton_hash;
    uint32_t bone_count, goal_count, chain_count, solver_count, excluded_count;
    int32_t retarget_root;
    uint32_t goals_off, chains_off, solvers_off, excluded_off, names_off, names_size;
};
struct GoalRecord {
    uint32_t name_id;
    int32_t bone;
    uint32_t name_offset;
    uint32_t _pad0;
};
struct ChainRecord {
    uint32_t name_id;
    int32_t start, end, goal;
    uint32_t name_offset;
    uint32_t _pad0;
};

uint64_t pad8(uint64_t n) { return (n + 7u) & ~uint64_t(7); }

bool finite_all(const float* v, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!anim::finitef(v[i])) return false;
    return true;
}
#define FINITE(x) anim::finitef(x)

bool bone_ok(int32_t bone, const SolverLimits& l) { return bone >= 0 && uint32_t(bone) < l.bone_count; }
bool axis_ok(int32_t axis) { return axis >= AGES_BONE_AXIS_NONE && axis <= AGES_BONE_AXIS_NEG_Z; }

uint32_t settings_size(int32_t kind)
{
    switch (kind) {
    case AGES_IK_SOLVER_FULL_BODY: return sizeof(ages_fbik_settings);
    case AGES_IK_SOLVER_LIMB: return sizeof(ages_limb_solver_settings);
    case AGES_IK_SOLVER_POLE: return sizeof(ages_pole_solver_settings);
    case AGES_IK_SOLVER_BODY_MOVER: return sizeof(ages_body_mover_settings);
    case AGES_IK_SOLVER_SET_TRANSFORM: return sizeof(ages_set_transform_settings);
    case AGES_IK_SOLVER_STRETCH_LIMB: return sizeof(ages_stretch_limb_settings);
    default: return 0;
    }
}

// Ranges and indices of one solver's settings; arrays are given separately.
bool check_settings(int32_t kind, const rig::Solver::Settings& s, const void* a, uint32_t a_count, const void* b,
                    uint32_t b_count, const SolverLimits& l)
{
    switch (kind) {
    case AGES_IK_SOLVER_FULL_BODY: {
        const ages_fbik_settings& f = s.fbik;
        if (!bone_ok(f.root_bone, l) || f.iterations > 1000 || f.sub_iterations > 1000 || f.root_behavior < 0 ||
            f.root_behavior > AGES_FBIK_ROOT_FREE || a_count > AGES_RETARGET_MAX_GOALS || b_count > l.bone_count)
            return false;
        if (!FINITE(f.mass_multiplier) || !FINITE(f.prepull_rotation_alpha) || !FINITE(f.prepull_position_alpha) ||
            !FINITE(f.pull_chain_alpha) || !FINITE(f.max_angle) || !FINITE(f.over_relaxation) ||
            !finite_all(f.prepull_rotation_axis_alpha, 3) || !finite_all(f.prepull_position_axis_alpha, 3))
            return false;
        const auto* goals = static_cast<const ages_fbik_goal_settings*>(a);
        for (uint32_t i = 0; i < a_count; ++i) {
            const ages_fbik_goal_settings& g = goals[i];
            if (g.goal >= l.goal_count || !FINITE(g.strength_alpha) || !FINITE(g.pull_chain_alpha) ||
                !FINITE(g.pin_rotation))
                return false;
        }
        const auto* bones = static_cast<const ages_fbik_bone_settings*>(b);
        for (uint32_t i = 0; i < b_count; ++i) {
            const ages_fbik_bone_settings& bs = bones[i];
            if (!bone_ok(bs.bone, l) || !FINITE(bs.rotation_stiffness) || !FINITE(bs.position_stiffness) ||
                !finite_all(bs.limit_min, 3) || !finite_all(bs.limit_max, 3) || !finite_all(bs.preferred_angles, 3))
                return false;
            for (int k = 0; k < 3; ++k)
                if (bs.limit_type[k] < AGES_FBIK_LIMIT_FREE || bs.limit_type[k] > AGES_FBIK_LIMIT_LOCKED) return false;
        }
        return true;
    }
    case AGES_IK_SOLVER_LIMB: {
        const ages_limb_solver_settings& m = s.limb;
        return bone_ok(m.start_bone, l) && bone_ok(m.end_bone, l) && m.goal < l.goal_count &&
               FINITE(m.reach_precision) && axis_ok(m.hinge_axis) && m.max_iterations <= 1000 &&
               FINITE(m.min_rotation_angle) && FINITE(m.pull_distribution) && FINITE(m.reach_step_alpha) &&
               axis_ok(m.twist_forward_axis);
    }
    case AGES_IK_SOLVER_POLE:
        return bone_ok(s.pole.start_bone, l) && bone_ok(s.pole.end_bone, l) && s.pole.aim_at_goal < l.goal_count &&
               FINITE(s.pole.alpha);
    case AGES_IK_SOLVER_BODY_MOVER: {
        const ages_body_mover_settings& m = s.body_mover;
        if (!bone_ok(m.start_bone, l) || a_count > AGES_RETARGET_MAX_GOALS || !FINITE(m.position_alpha) ||
            !finite_all(m.position_alpha_positive, 3) || !finite_all(m.position_alpha_negative, 3) ||
            !FINITE(m.rotation_alpha) || !finite_all(m.rotation_axis_alpha, 3))
            return false;
        const auto* goals = static_cast<const ages_goal_influence*>(a);
        for (uint32_t i = 0; i < a_count; ++i)
            if (goals[i].goal >= l.goal_count || !FINITE(goals[i].influence)) return false;
        return true;
    }
    case AGES_IK_SOLVER_SET_TRANSFORM: {
        const ages_set_transform_settings& m = s.set_transform;
        return m.goal < l.goal_count && bone_ok(m.bone, l) && FINITE(m.position_alpha) && FINITE(m.rotation_alpha) &&
               FINITE(m.alpha);
    }
    case AGES_IK_SOLVER_STRETCH_LIMB: {
        const ages_stretch_limb_settings& m = s.stretch;
        return bone_ok(m.start_bone, l) && bone_ok(m.end_bone, l) && m.goal < l.goal_count &&
               FINITE(m.max_stretch_distance) && FINITE(m.stretch_start_percent) && m.rotation_mode >= 0 &&
               m.rotation_mode <= AGES_STRETCH_ROTATE_ORIENT_TO_GOAL && FINITE(m.rotate_end_bone_with_goal) &&
               m.iterations <= 1000 && m.squash_mode >= 0 && m.squash_mode <= AGES_STRETCH_SQUASH_BULGE &&
               FINITE(m.squash_strength) && finite_vec(m.squash_direction);
    }
    default: return false;
    }
}
#undef FINITE

uint32_t element_size_a(int32_t kind)
{
    if (kind == AGES_IK_SOLVER_FULL_BODY) return sizeof(ages_fbik_goal_settings);
    if (kind == AGES_IK_SOLVER_BODY_MOVER) return sizeof(ages_goal_influence);
    return 0;
}

}  // namespace

bool solver_encode(const ages_rig_solver_desc& desc, const SolverLimits& limits, Array<uint64_t>& out)
{
    const uint32_t size = settings_size(desc.kind);
    if (!size || !desc.settings) return false;
    rig::Solver::Settings s;
    memset(&s, 0, sizeof(s));
    uint32_t header[2];
    memcpy(header, desc.settings, sizeof(header));
    if (header[0] < size || header[1] != 1) return false;  // size, version
    memcpy(&s, desc.settings, size);
    s.limb.size = size;

    const void* a = nullptr;
    const void* b = nullptr;
    uint32_t a_count = 0, b_count = 0;
    if (desc.kind == AGES_IK_SOLVER_FULL_BODY) {
        a = s.fbik.goals;
        a_count = s.fbik.goal_count;
        b = s.fbik.bones;
        b_count = s.fbik.bone_count;
        s.fbik.goals = nullptr;
        s.fbik.bones = nullptr;
        s.fbik._pad0 = 0;
    } else if (desc.kind == AGES_IK_SOLVER_BODY_MOVER) {
        a = s.body_mover.goals;
        a_count = s.body_mover.goal_count;
        s.body_mover.goals = nullptr;
        s.body_mover._pad0 = 0;
    } else if (desc.kind == AGES_IK_SOLVER_LIMB) {
        s.limb._pad0 = 0;
    }
    if ((a_count && !a) || (b_count && !b) || a_count > AGES_RETARGET_MAX_GOALS || b_count > AGES_ANIM_MAX_BONES)
        return false;
    if (!check_settings(desc.kind, s, a, a_count, b, b_count, limits)) return false;

    const uint64_t a_bytes = uint64_t(a_count) * element_size_a(desc.kind);
    const uint64_t b_bytes = uint64_t(b_count) * sizeof(ages_fbik_bone_settings);
    const uint64_t total = sizeof(SolverRecord) + pad8(size) + pad8(a_bytes) + pad8(b_bytes);
    if (!out.resize(uint32_t(total / 8))) return false;
    const SolverRecord record = {desc.kind, desc.enabled ? 1u : 0u, size, a_count, b_count, uint32_t(total)};
    uint8_t* p = reinterpret_cast<uint8_t*>(out.data());
    memcpy(p, &record, sizeof(record));
    p += sizeof(record);
    memcpy(p, &s, size);
    p += pad8(size);
    if (a_bytes) memcpy(p, a, a_bytes);
    p += pad8(a_bytes);
    if (b_bytes) memcpy(p, b, b_bytes);
    if (desc.kind == AGES_IK_SOLVER_FULL_BODY) {  // clear the goal structs' padding
        auto* goals = reinterpret_cast<ages_fbik_goal_settings*>(p - pad8(a_bytes));
        for (uint32_t i = 0; i < a_count; ++i) goals[i]._pad0 = 0;
    }
    return true;
}

bool solver_decode(const uint8_t* data, uint64_t size, const SolverLimits& limits, rig::SolverDef* out,
                   rig::Solver::Settings* settings)
{
    SolverRecord record;
    if (size < sizeof(record)) return false;
    memcpy(&record, data, sizeof(record));
    const uint32_t expected = settings_size(record.kind);
    if (!expected || record.settings_size != expected || record.enabled > 1) return false;
    if (record.a_count > AGES_RETARGET_MAX_GOALS || record.b_count > AGES_ANIM_MAX_BONES) return false;
    if (record.b_count && record.kind != AGES_IK_SOLVER_FULL_BODY) return false;
    if (record.a_count && !element_size_a(record.kind)) return false;
    const uint64_t a_bytes = uint64_t(record.a_count) * element_size_a(record.kind);
    const uint64_t b_bytes = uint64_t(record.b_count) * sizeof(ages_fbik_bone_settings);
    const uint64_t total = sizeof(SolverRecord) + pad8(expected) + pad8(a_bytes) + pad8(b_bytes);
    if (record.total_size != total || total > size) return false;
    const uint8_t* p = data + sizeof(record);
    memset(settings, 0, sizeof(*settings));
    memcpy(settings, p, expected);
    const void* a = p + pad8(expected);
    const void* b = p + pad8(expected) + pad8(a_bytes);
    if (record.kind == AGES_IK_SOLVER_FULL_BODY) {
        if (settings->fbik.goal_count != record.a_count || settings->fbik.bone_count != record.b_count) return false;
        settings->fbik.goals = static_cast<const ages_fbik_goal_settings*>(a);
        settings->fbik.bones = static_cast<const ages_fbik_bone_settings*>(b);
    } else if (record.kind == AGES_IK_SOLVER_BODY_MOVER) {
        if (settings->body_mover.goal_count != record.a_count) return false;
        settings->body_mover.goals = static_cast<const ages_goal_influence*>(a);
    }
    if (!check_settings(record.kind, *settings, a, record.a_count, b, record.b_count, limits)) return false;
    out->kind = record.kind;
    out->enabled = record.enabled;
    out->settings = settings;
    return true;
}

int32_t RigAsset::find_goal(uint32_t name_id) const
{
    for (uint32_t i = 0; i < def.goal_count; ++i)
        if (def.goals[i].name_id == name_id) return int32_t(i);
    return -1;
}

int32_t RigAsset::find_chain(uint32_t name_id) const
{
    for (uint32_t i = 0; i < def.chain_count; ++i)
        if (def.chains[i].name_id == name_id) return int32_t(i);
    return -1;
}

ages_result rig_cook_blob(Host host, const anim::SkeletonView& skeleton, const ages_rig_desc& desc,
                          const ages_writer* out)
{
    if (desc.goal_count > AGES_RETARGET_MAX_GOALS || desc.chain_count > AGES_RETARGET_MAX_CHAINS ||
        desc.solver_count > AGES_RETARGET_MAX_SOLVERS || desc.excluded_count > skeleton.bone_count ||
        (desc.goal_count && !desc.goals) || (desc.chain_count && !desc.chains) ||
        (desc.solver_count && !desc.solvers) || (desc.excluded_count && !desc.excluded_bones))
        return AGES_ERR_INVALID_ARG;
    const auto in_range = [&](int32_t bone) { return bone >= 0 && uint32_t(bone) < skeleton.bone_count; };
    if (desc.retarget_root != AGES_ANIM_NO_BONE && !in_range(desc.retarget_root)) return AGES_ERR_INVALID_ARG;

    Array<char> names(host, AGES_MEM_TEMP);
    const auto add_name = [&](const char* name, uint32_t* offset) {
        if (!name || !name[0] || strlen(name) > kMaxNameLength) return false;
        *offset = names.size();
        for (const char* c = name;; ++c) {
            if (!names.push(*c)) return false;
            if (!*c) return true;
        }
    };

    GoalRecord goals[AGES_RETARGET_MAX_GOALS] = {};
    for (uint32_t i = 0; i < desc.goal_count; ++i) {
        if (!add_name(desc.goals[i].name, &goals[i].name_offset) || !in_range(desc.goals[i].bone))
            return AGES_ERR_INVALID_ARG;
        goals[i].name_id = ages_name_id(desc.goals[i].name);
        goals[i].bone = desc.goals[i].bone;
        for (uint32_t k = 0; k < i; ++k)
            if (goals[k].name_id == goals[i].name_id) return AGES_ERR_INVALID_ARG;
    }
    ChainRecord chains[AGES_RETARGET_MAX_CHAINS] = {};
    for (uint32_t i = 0; i < desc.chain_count; ++i) {
        const ages_rig_chain_desc& c = desc.chains[i];
        if (!add_name(c.name, &chains[i].name_offset) || !in_range(c.start_bone) || !in_range(c.end_bone) ||
            !skeleton.is_descendant(c.end_bone, c.start_bone))
            return AGES_ERR_INVALID_ARG;
        chains[i].name_id = ages_name_id(c.name);
        chains[i].start = c.start_bone;
        chains[i].end = c.end_bone;
        chains[i].goal = -1;
        if (c.goal && c.goal[0]) {
            const uint32_t id = ages_name_id(c.goal);
            for (uint32_t k = 0; k < desc.goal_count; ++k)
                if (goals[k].name_id == id) chains[i].goal = int32_t(k);
            if (chains[i].goal < 0) return AGES_ERR_NOT_FOUND;
        }
        for (uint32_t k = 0; k < i; ++k)
            if (chains[k].name_id == chains[i].name_id) return AGES_ERR_INVALID_ARG;
    }

    anim::AssetBuilder builder(host);
    RigHeader header = {};
    const uint32_t header_at = builder.append(nullptr, sizeof(header));
    header.skeleton_hash = skeleton.content_hash;
    header.bone_count = skeleton.bone_count;
    header.goal_count = desc.goal_count;
    header.chain_count = desc.chain_count;
    header.solver_count = desc.solver_count;
    header.excluded_count = desc.excluded_count;
    header.retarget_root = desc.retarget_root;
    header.goals_off = builder.append_array(goals, desc.goal_count);
    header.chains_off = builder.append_array(chains, desc.chain_count);

    uint32_t solver_offsets[AGES_RETARGET_MAX_SOLVERS] = {};
    const SolverLimits limits = {skeleton.bone_count, desc.goal_count};
    Array<uint64_t> record(host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < desc.solver_count; ++i) {
        record.clear();
        if (!solver_encode(desc.solvers[i], limits, record)) return AGES_ERR_INVALID_ARG;
        solver_offsets[i] = builder.append(record.data(), uint64_t(record.size()) * 8);
    }
    header.solvers_off = builder.append_array(solver_offsets, desc.solver_count);
    for (uint32_t i = 0; i < desc.excluded_count; ++i)
        if (!in_range(desc.excluded_bones[i])) return AGES_ERR_INVALID_ARG;
    header.excluded_off = builder.append_array(desc.excluded_bones, desc.excluded_count);
    header.names_size = names.size();
    header.names_off = builder.append(names.data(), names.size());
    if (!builder.ok()) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(builder.at(header_at), &header, sizeof(header));
    return builder.finish(AGES_ASSET_RIG, AGES_RETARGET_RIG_BLOB_VERSION, out);
}

ages_result rig_parse(const anim::Registry& registry, const void* blob, uint64_t size, RigAsset* out)
{
    const ages_result check = anim::asset_check(blob, size, AGES_ASSET_RIG, AGES_RETARGET_RIG_BLOB_VERSION);
    if (check < 0) return check;
    const uint64_t header_at = (sizeof(ages_asset_header) + anim::kAssetAlign - 1) & ~uint64_t(anim::kAssetAlign - 1);
    const RigHeader* h = anim::asset_array<RigHeader>(blob, size, header_at, 1);
    if (!h || h->goal_count > AGES_RETARGET_MAX_GOALS || h->chain_count > AGES_RETARGET_MAX_CHAINS ||
        h->solver_count > AGES_RETARGET_MAX_SOLVERS || h->bone_count > AGES_ANIM_MAX_BONES ||
        h->excluded_count > h->bone_count || h->names_size > (1u << 20))
        return AGES_ERR_CORRUPT_DATA;
    const GoalRecord* goals = anim::asset_array<GoalRecord>(blob, size, h->goals_off, h->goal_count);
    const ChainRecord* chains = anim::asset_array<ChainRecord>(blob, size, h->chains_off, h->chain_count);
    const uint32_t* solvers = anim::asset_array<uint32_t>(blob, size, h->solvers_off, h->solver_count);
    const int32_t* excluded = anim::asset_array<int32_t>(blob, size, h->excluded_off, h->excluded_count);
    const char* names = anim::asset_array<char>(blob, size, h->names_off, h->names_size);
    if (!goals || !chains || !solvers || !excluded || !names) return AGES_ERR_CORRUPT_DATA;
    if (h->names_size && names[h->names_size - 1] != '\0') return AGES_ERR_CORRUPT_DATA;

    const anim::Asset* asset = registry.find_by_hash(AGES_ASSET_SKELETON, h->skeleton_hash);
    anim::SkeletonView skeleton;
    if (!asset || !registry.skeleton(asset->id, &skeleton)) return AGES_ERR_NOT_FOUND;
    if (skeleton.bone_count != h->bone_count) return AGES_ERR_CORRUPT_DATA;

    const auto in_range = [&](int32_t bone) { return bone >= 0 && uint32_t(bone) < skeleton.bone_count; };
    if (h->retarget_root != AGES_ANIM_NO_BONE && !in_range(h->retarget_root)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->goal_count; ++i)
        if (!in_range(goals[i].bone) || goals[i].name_offset >= h->names_size) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->chain_count; ++i) {
        const ChainRecord& c = chains[i];
        if (!in_range(c.start) || !in_range(c.end) || !skeleton.is_descendant(c.end, c.start) || c.goal < -1 ||
            c.goal >= int32_t(h->goal_count) || c.name_offset >= h->names_size)
            return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h->excluded_count; ++i)
        if (!in_range(excluded[i])) return AGES_ERR_CORRUPT_DATA;

    const SolverLimits limits = {h->bone_count, h->goal_count};
    for (uint32_t i = 0; i < h->solver_count; ++i) {
        rig::SolverDef def;
        rig::Solver::Settings settings;
        const uint32_t at = solvers[i];
        if (at >= size || at % 8 != 0 ||
            !solver_decode(static_cast<const uint8_t*>(blob) + at, size - at, limits,
                           out ? &out->solvers[i] : &def, out ? &out->settings[i] : &settings))
            return AGES_ERR_CORRUPT_DATA;
    }
    if (!out) return AGES_OK;

    out->skeleton_id = asset->id;
    out->content_hash = static_cast<const ages_asset_header*>(blob)->content_hash;
    out->def.skeleton = skeleton;
    out->def.goal_count = h->goal_count;
    out->def.chain_count = h->chain_count;
    out->def.solvers = out->solvers;
    out->def.solver_count = h->solver_count;
    out->def.retarget_root = h->retarget_root;
    out->def.excluded = excluded;
    out->def.excluded_count = h->excluded_count;
    for (uint32_t i = 0; i < h->goal_count; ++i) out->goal_names[i] = names + goals[i].name_offset;
    for (uint32_t i = 0; i < h->chain_count; ++i) out->chain_names[i] = names + chains[i].name_offset;
    for (uint32_t i = 0; i < h->goal_count; ++i) out->goals[i] = {goals[i].name_id, goals[i].bone};
    for (uint32_t i = 0; i < h->chain_count; ++i)
        out->chains[i] = {chains[i].name_id, chains[i].start, chains[i].end, chains[i].goal};
    out->def.goals = out->goals;
    out->def.chains = out->chains;
    return AGES_OK;
}

}  // namespace retarget
}  // namespace ages
