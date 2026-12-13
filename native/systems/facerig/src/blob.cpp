// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The cooked rig blob (DESIGN section 5): ages_asset_header, a fixed Meta block,
// a section table, then 16-byte aligned little-endian sections. There is one
// validator (load_rig); the writer runs it on its own output before handing the
// blob out. The blob is untrusted input.
#include <math.h>
#include <stddef.h>

#include "internal.hpp"

namespace ages {
namespace facerig {
namespace {

constexpr uint32_t kMaxRows = 1u << 20;
constexpr uint32_t kMaxGroups = 4096u;
constexpr uint64_t kMaxGroupValues = 1u << 24;
constexpr uint32_t kMaxNameLength = 255u;
constexpr uint32_t kMaxJoints = 65536u / AGES_FACERIG_JOINT_ATTRS;  // output indices are 16 bit
constexpr uint32_t kMaxPoseFloats = 1u << 22;  // targets and coefficients

enum Section {
    kStrings, kNameOffsets, kNameIds, kParents, kNeutrals, kGuiRows, kCorrectives, kCorrectiveInputs,
    kGroups, kGroupData, kBlendBindings, kBlendLods, kMapRows, kMapLods, kLodJointCounts, kLodJoints,
    kSolvers, kPoses, kSolverLods, kPoseIndices, kSolverPoses, kPoseOutputs, kPoseWeights, kPoseFloats, kRawDefaults,
    kSectionCount
};

const uint32_t kTags[kSectionCount] = {
    AGES_FOURCC('S', 'T', 'R', 'S'), AGES_FOURCC('N', 'I', 'D', 'X'), AGES_FOURCC('N', 'A', 'I', 'D'),
    AGES_FOURCC('J', 'P', 'A', 'R'), AGES_FOURCC('J', 'N', 'E', 'U'), AGES_FOURCC('G', 'U', 'I', 'R'),
    AGES_FOURCC('C', 'O', 'R', 'R'), AGES_FOURCC('C', 'I', 'N', 'P'), AGES_FOURCC('J', 'G', 'R', 'P'),
    AGES_FOURCC('J', 'D', 'A', 'T'), AGES_FOURCC('B', 'S', 'H', 'P'), AGES_FOURCC('B', 'L', 'O', 'D'),
    AGES_FOURCC('A', 'M', 'A', 'P'), AGES_FOURCC('A', 'L', 'O', 'D'), AGES_FOURCC('L', 'J', 'C', 'N'),
    AGES_FOURCC('L', 'J', 'I', 'D'), AGES_FOURCC('P', 'S', 'O', 'L'), AGES_FOURCC('P', 'P', 'O', 'S'),
    AGES_FOURCC('P', 'L', 'O', 'D'), AGES_FOURCC('P', 'I', 'D', 'X'), AGES_FOURCC('P', 'S', 'P', 'S'),
    AGES_FOURCC('P', 'O', 'U', 'T'), AGES_FOURCC('P', 'W', 'G', 'T'), AGES_FOURCC('P', 'F', 'L', 'T'),
    AGES_FOURCC('R', 'D', 'E', 'F')};

struct Meta {
    uint32_t flags, lod_count, joint_count, gui_count, raw_count, corrective_count, network_count, pose_count;
    uint32_t blend_shape_count, anim_map_count, mesh_count, network_mask_count;
    uint32_t gui_row_count, map_row_count, joint_group_count, blend_binding_count;
    uint32_t corrective_input_count, string_bytes, lod_joint_count, source_file_version;
    int32_t axis_x, axis_y, axis_z, translation_unit_cm, angle_unit_radians, sequence, sign_x, sign_y, sign_z;
    uint32_t _pad0;
    uint32_t pose_solver_count, driver_pose_count, pose_index_count, solver_pose_count;
    uint32_t pose_output_count, pose_float_count, default_count, _pad1;
    char name[AGES_FACERIG_NAME_CAPACITY];
};

struct SectionRecord {
    uint32_t tag;
    uint32_t _pad0;
    uint64_t offset;  // from the start of the blob
    uint64_t size;
};

struct GroupRecord {
    uint32_t row_count, col_count;
    uint32_t lod_offset, input_offset, output_offset, value_offset;  // bytes into kGroupData
    uint32_t _pad0, _pad1;
};

constexpr uint64_t kHeaderBytes =
    sizeof(ages_asset_header) + sizeof(Meta) + sizeof(SectionRecord) * kSectionCount;

uint64_t fnv1a64(const uint8_t* p, uint64_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (uint64_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

void sift(uint32_t* a, uint32_t root, uint32_t n)
{
    while (root * 2 + 1 < n) {
        uint32_t child = root * 2 + 1;
        if (child + 1 < n && a[child] < a[child + 1]) ++child;
        if (a[root] >= a[child]) return;
        const uint32_t t = a[root];
        a[root] = a[child];
        a[child] = t;
        root = child;
    }
}

void heap_sort(uint32_t* a, uint32_t n)
{
    for (uint32_t i = n / 2; i-- > 0;) sift(a, i, n);
    for (uint32_t end = n; end > 1;) {
        --end;
        const uint32_t t = a[0];
        a[0] = a[end];
        a[end] = t;
        sift(a, 0, end);
    }
}

bool finite_all(const float* v, uint64_t n)
{
    for (uint64_t i = 0; i < n; ++i)
        if (!finite(v[i])) return false;
    return true;
}

// ---- writer ------------------------------------------------------------------

struct Bytes {
    explicit Bytes(const Host& host) : data(host, AGES_MEM_TEMP) {}
    Array<uint8_t> data;
    bool ok = true;

    uint32_t add(const void* p, uint64_t n)
    {
        const uint32_t at = data.size();
        if (!ok || n > AGES_FACERIG_MAX_BLOB_BYTES - at || !data.resize(at + uint32_t(n))) {
            ok = false;
            return 0;
        }
        if (n) memcpy(data.data() + at, p, size_t(n));
        return at;
    }
    void align(uint32_t a)
    {
        const uint32_t rest = data.size() % a;
        if (ok && rest && !data.resize(data.size() + a - rest)) ok = false;
    }
};

bool counts_ok(const ages_facerig_rig_desc& d)
{
    return d.lod_count >= 1 && d.lod_count <= AGES_FACERIG_MAX_LODS && d.raw_count >= 1 &&
           d.raw_count <= AGES_FACERIG_MAX_ITEMS && d.corrective_count <= AGES_FACERIG_MAX_ITEMS - d.raw_count &&
           d.gui_count <= AGES_FACERIG_MAX_ITEMS && d.joint_count <= kMaxJoints &&
           d.blend_shape_count <= AGES_FACERIG_MAX_ITEMS && d.anim_map_count <= AGES_FACERIG_MAX_ITEMS &&
           d.gui_row_count <= kMaxRows && d.map_row_count <= kMaxRows && d.corrective_term_count <= kMaxRows &&
           d.joint_group_count <= kMaxGroups && d.blend_binding_count <= AGES_FACERIG_MAX_ITEMS &&
           d.pose_control_count <= AGES_FACERIG_MAX_ITEMS - d.raw_count - d.corrective_count &&
           d.pose_solver_count <= AGES_FACERIG_MAX_POSE_SOLVERS && d.driver_pose_count <= AGES_FACERIG_MAX_DRIVER_POSES;
}

// Every array the writer reads is present.
bool pointers_ok(const ages_facerig_rig_desc& d)
{
    return (!d.joint_count || (d.joint_parents && d.joint_neutral && d.joint_names)) &&
           (!d.gui_count || d.gui_names) && d.raw_names && (!d.blend_shape_count || d.blend_shape_names) &&
           (!d.anim_map_count || d.anim_map_names) && (!d.gui_row_count || d.gui_rows) &&
           (!d.corrective_term_count || d.corrective_terms) && (!d.joint_group_count || d.joint_groups) &&
           (!d.blend_binding_count || (d.blend_bindings && d.lod_blend_binding_counts)) &&
           (!d.map_row_count || (d.map_rows && d.lod_map_row_counts)) &&
           (!d.pose_solver_count || (d.pose_solvers && d.lod_pose_solver_counts)) &&
           (!d.driver_pose_count || d.poses);
}

bool add_names(Bytes& strings, Array<uint32_t>& offsets, Array<uint32_t>& ids, const char* const* names,
               uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        const char* s = names[i];
        if (!s) return false;
        uint32_t len = 0;
        while (len <= kMaxNameLength && s[len]) ++len;
        if (len == 0 || len > kMaxNameLength) return false;
        const uint32_t at = strings.add(s, len + 1u);
        if (!offsets.push(at) || !ids.push(ages_name_id(s))) return false;
    }
    return strings.ok;
}

// The pose driver sections, compiled from the description.
struct PoseTables {
    explicit PoseTables(const Host& host)
        : solvers(host, AGES_MEM_TEMP), poses(host, AGES_MEM_TEMP), indices(host, AGES_MEM_TEMP),
          solver_poses(host, AGES_MEM_TEMP), outputs(host, AGES_MEM_TEMP), weights(host, AGES_MEM_TEMP),
          floats(host, AGES_MEM_TEMP), work(host, AGES_MEM_TEMP), permute(host, AGES_MEM_TEMP) {}
    Array<ages_facerig_epic_solver> solvers;
    Array<ages_facerig_epic_pose> poses;
    Array<uint16_t> indices, solver_poses, outputs;
    Array<float> weights, floats, work;
    Array<uint32_t> permute;
};

ages_result build_poses(const ages_facerig_rig_desc& d, PoseTables& t)
{
    for (uint32_t p = 0; p < d.driver_pose_count; ++p) {
        const ages_facerig_pose& in = d.poses[p];
        if (in.input_count > AGES_FACERIG_MAX_SOLVER_POSES || in.output_count > AGES_FACERIG_MAX_ITEMS ||
            (in.input_count && !in.inputs) || (in.output_count && (!in.outputs || !in.weights)) ||
            t.outputs.size() + in.output_count > kMaxRows)
            return AGES_ERR_INVALID_ARG;
        const ages_facerig_epic_pose r = {in.scale, t.indices.size(), in.input_count, t.outputs.size(),
                                          in.output_count};
        if (!t.poses.push(r) || !t.indices.append(in.inputs, in.input_count) ||
            !t.outputs.append(in.outputs, in.output_count) || !t.weights.append(in.weights, in.output_count))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t s = 0; s < d.pose_solver_count; ++s) {
        const ages_facerig_pose_solver& in = d.pose_solvers[s];
        const uint32_t n = in.pose_count, width = in.input_count;
        if (!n || n > AGES_FACERIG_MAX_SOLVER_POSES || !width || width > AGES_FACERIG_MAX_SOLVER_POSES ||
            !in.inputs || !in.poses || !in.targets)
            return AGES_ERR_INVALID_ARG;
        const bool interpolative = in.solver_type == AGES_FACERIG_POSE_INTERPOLATIVE;
        const uint32_t added = n * width + (interpolative ? n * n : 0u);
        if (t.floats.size() > kMaxPoseFloats - added) return AGES_ERR_INVALID_ARG;
        ages_facerig_epic_solver r = {};
        r.input_count = width;
        r.pose_count = n;
        r.input_offset = t.indices.size();
        r.pose_offset = t.solver_poses.size();
        r.target_offset = t.floats.size();
        r.coefficient_offset = interpolative ? r.target_offset + n * width : 0u;
        r.solver_type = in.solver_type;
        r.distance_method = in.distance_method;
        r.weight_function = in.weight_function;
        r.normalize_method = in.normalize_method;
        r.twist_axis = in.twist_axis;
        if (r.twist_axis > 2u) return AGES_ERR_INVALID_ARG;  // conversion indexes by it
        r.radius = in.radius;
        r.weight_threshold = in.weight_threshold;
        if (!t.indices.append(in.inputs, width) || !t.solver_poses.append(in.poses, n) ||
            !t.floats.resize(r.target_offset + added) || !t.work.resize(n * n + 2u * n) || !t.permute.resize(n))
            return AGES_ERR_OUT_OF_MEMORY;
        memcpy(t.floats.data() + r.target_offset, in.targets, size_t(n) * width * sizeof(float));
        ages_facerig_epic_rbf_prepare(&r, in.automatic_radius != 0, t.floats.data() + r.target_offset,
                                      interpolative ? t.floats.data() + r.coefficient_offset : nullptr,
                                      t.work.data(), t.permute.data());
        if (!t.solvers.push(r)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result build_blob(const Host& host, const ages_facerig_rig_desc& d, const ages_facerig_epic_source* src,
                       Bytes& out)
{
    if (!counts_ok(d) || !pointers_ok(d)) return AGES_ERR_INVALID_ARG;

    Meta m;
    memset(&m, 0, sizeof(m));
    m.lod_count = d.lod_count;
    m.joint_count = d.joint_count;
    m.gui_count = d.gui_count;
    m.raw_count = d.raw_count;
    m.corrective_count = d.corrective_count;
    m.blend_shape_count = d.blend_shape_count;
    m.anim_map_count = d.anim_map_count;
    m.gui_row_count = d.gui_row_count;
    m.map_row_count = d.map_row_count;
    m.joint_group_count = d.joint_group_count;
    m.blend_binding_count = d.blend_binding_count;
    if (src) {
        m.flags = src->rig_flags & ~AGES_FACERIG_RIG_HOST_SPACE;
        m.mesh_count = src->mesh_count;
        m.network_mask_count = src->network_mask_count;
        m.source_file_version = src->file_version;
        m.axis_x = src->axis_x;
        m.axis_y = src->axis_y;
        m.axis_z = src->axis_z;
        m.translation_unit_cm = src->translation_unit_cm;
        m.angle_unit_radians = src->angle_unit_radians;
        m.sequence = src->sequence;
        m.sign_x = src->sign[0];
        m.sign_y = src->sign[1];
        m.sign_z = src->sign[2];
        if (src->name)
            for (uint32_t i = 0; i + 1 < AGES_FACERIG_NAME_CAPACITY && src->name[i]; ++i) m.name[i] = src->name[i];
        if (m.mesh_count > AGES_FACERIG_MAX_ITEMS || (m.mesh_count && !src->mesh_names) ||
            (d.joint_count && (!src->lod_joint_counts || !src->lod_joint_indices)))
            return AGES_ERR_CORRUPT_DATA;
    } else {
        m.flags = AGES_FACERIG_RIG_HOST_SPACE;
        m.axis_x = AGES_FACERIG_DIR_RIGHT;
        m.axis_y = AGES_FACERIG_DIR_UP;
        m.axis_z = AGES_FACERIG_DIR_FRONT;
        m.angle_unit_radians = 1;
        m.sign_x = m.sign_y = m.sign_z = 1;
    }

    m.pose_count = d.pose_control_count;
    PoseTables pose(host);
    const ages_result posed = build_poses(d, pose);
    if (posed != AGES_OK) return posed;
    m.pose_solver_count = pose.solvers.size();
    m.driver_pose_count = pose.poses.size();
    m.pose_index_count = pose.indices.size();
    m.solver_pose_count = pose.solver_poses.size();
    m.pose_output_count = pose.outputs.size();
    m.pose_float_count = pose.floats.size();
    m.default_count = d.raw_defaults ? d.raw_count : 0u;
    if (m.pose_solver_count) m.flags |= AGES_FACERIG_RIG_HAS_POSE_DRIVERS;

    // Names, in kind order.
    Bytes strings(host);
    Array<uint32_t> offsets(host, AGES_MEM_TEMP), ids(host, AGES_MEM_TEMP);
    if (!add_names(strings, offsets, ids, d.gui_names, d.gui_count) ||
        !add_names(strings, offsets, ids, d.raw_names, d.raw_count) ||
        !add_names(strings, offsets, ids, d.joint_names, d.joint_count) ||
        !add_names(strings, offsets, ids, d.blend_shape_names, d.blend_shape_count) ||
        !add_names(strings, offsets, ids, d.anim_map_names, d.anim_map_count) ||
        !add_names(strings, offsets, ids, src ? src->mesh_names : nullptr, m.mesh_count))
        return AGES_ERR_INVALID_ARG;
    m.string_bytes = strings.data.size();

    // Correctives: terms grouped by corrective, in term order.
    Array<ages_facerig_epic_corrective> correctives(host, AGES_MEM_TEMP);
    Array<uint16_t> corrective_inputs(host, AGES_MEM_TEMP);
    Array<uint32_t> filled(host, AGES_MEM_TEMP);
    if (!correctives.resize(d.corrective_count) || !corrective_inputs.resize(d.corrective_term_count) ||
        !filled.resize(d.corrective_count))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t t = 0; t < d.corrective_term_count; ++t) {
        if (d.corrective_terms[t].corrective >= d.corrective_count) return AGES_ERR_INVALID_ARG;
        ++correctives[d.corrective_terms[t].corrective].term_count;
    }
    uint32_t offset = 0;
    for (uint32_t c = 0; c < d.corrective_count; ++c) {
        correctives[c].term_offset = offset;
        correctives[c].weight = 1.0f;
        offset += correctives[c].term_count;
    }
    for (uint32_t t = 0; t < d.corrective_term_count; ++t) {
        const ages_facerig_corrective_term& term = d.corrective_terms[t];
        ages_facerig_epic_corrective& c = correctives[term.corrective];
        corrective_inputs[c.term_offset + filled[term.corrective]++] = term.input;
        c.weight *= term.weight;
    }
    m.corrective_input_count = d.corrective_term_count;

    // Joint groups.
    Bytes group_data(host);
    Array<GroupRecord> groups(host, AGES_MEM_TEMP);
    Array<float> blocks(host, AGES_MEM_TEMP);
    for (uint32_t g = 0; g < d.joint_group_count; ++g) {
        const ages_facerig_joint_group& in = d.joint_groups[g];
        if (in.row_count > AGES_FACERIG_MAX_ITEMS || in.col_count > AGES_FACERIG_MAX_ITEMS ||
            uint64_t(in.row_count) * in.col_count > kMaxGroupValues || !in.lod_row_counts ||
            (in.col_count && !in.input_indices) || (in.row_count && !in.output_indices) ||
            (in.row_count && in.col_count && !in.values))
            return AGES_ERR_INVALID_ARG;
        const uint64_t count = ages_facerig_epic_block_value_count(in.row_count, in.col_count);
        if (!blocks.resize(uint32_t(count))) return AGES_ERR_OUT_OF_MEMORY;
        ages_facerig_epic_block_values(in.values, in.row_count, in.col_count, blocks.data());
        GroupRecord r = {};
        r.row_count = in.row_count;
        r.col_count = in.col_count;
        group_data.align(4);
        r.lod_offset = group_data.add(in.lod_row_counts, uint64_t(d.lod_count) * 2u);
        r.input_offset = group_data.add(in.input_indices, uint64_t(in.col_count) * 2u);
        r.output_offset = group_data.add(in.output_indices, uint64_t(in.row_count) * 2u);
        group_data.align(16);
        r.value_offset = group_data.add(blocks.data(), count * 4u);
        if (!group_data.ok || !groups.push(r)) return AGES_ERR_OUT_OF_MEMORY;
    }

    // Joints active per LOD: the file's lists, or those the matrix rows drive.
    Array<uint32_t> lod_counts(host, AGES_MEM_TEMP);
    Array<uint16_t> lod_joints(host, AGES_MEM_TEMP);
    if (!lod_counts.resize(d.lod_count)) return AGES_ERR_OUT_OF_MEMORY;
    if (src) {
        uint32_t at = 0;
        for (uint32_t l = 0; l < d.lod_count && d.joint_count; ++l) {
            const uint32_t n = src->lod_joint_counts[l];
            if (n > d.joint_count || !lod_joints.append(src->lod_joint_indices + at, n)) return AGES_ERR_CORRUPT_DATA;
            lod_counts[l] = n;
            at += n;
        }
    } else {
        Array<uint8_t> used(host, AGES_MEM_TEMP);
        if (!used.resize(d.joint_count)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t l = 0; l < d.lod_count; ++l) {
            if (d.joint_count) memset(used.data(), 0, d.joint_count);
            for (uint32_t g = 0; g < d.joint_group_count; ++g) {
                const ages_facerig_joint_group& in = d.joint_groups[g];
                for (uint32_t r = 0; r < in.lod_row_counts[l] && r < in.row_count; ++r) {
                    const uint32_t joint = in.output_indices[r] / AGES_FACERIG_JOINT_ATTRS;
                    if (joint < d.joint_count) used[joint] = 1;
                }
            }
            for (uint32_t j = 0; j < d.joint_count; ++j) {
                if (!used[j]) continue;
                if (!lod_joints.push(uint16_t(j))) return AGES_ERR_OUT_OF_MEMORY;
                ++lod_counts[l];
            }
        }
    }
    m.lod_joint_count = lod_joints.size();

    const uint32_t zeros[AGES_FACERIG_MAX_LODS] = {};
    const uint32_t* blend_lods = d.blend_binding_count ? d.lod_blend_binding_counts : zeros;
    const uint32_t* map_lods = d.map_row_count ? d.lod_map_row_counts : zeros;
    const uint32_t* solver_lods = d.pose_solver_count ? d.lod_pose_solver_counts : zeros;

    const struct { const void* data; uint64_t size; } sections[kSectionCount] = {
        {strings.data.data(), strings.data.size()},
        {offsets.data(), uint64_t(offsets.size()) * 4u},
        {ids.data(), uint64_t(ids.size()) * 4u},
        {d.joint_parents, uint64_t(d.joint_count) * 4u},
        {d.joint_neutral, uint64_t(d.joint_count) * sizeof(ages_transform)},
        {d.gui_rows, uint64_t(d.gui_row_count) * sizeof(ages_facerig_map_row)},
        {correctives.data(), uint64_t(correctives.size()) * sizeof(ages_facerig_epic_corrective)},
        {corrective_inputs.data(), uint64_t(corrective_inputs.size()) * 2u},
        {groups.data(), uint64_t(groups.size()) * sizeof(GroupRecord)},
        {group_data.data.data(), group_data.data.size()},
        {d.blend_bindings, uint64_t(d.blend_binding_count) * sizeof(ages_facerig_blend_binding)},
        {blend_lods, uint64_t(d.lod_count) * 4u},
        {d.map_rows, uint64_t(d.map_row_count) * sizeof(ages_facerig_map_row)},
        {map_lods, uint64_t(d.lod_count) * 4u},
        {lod_counts.data(), uint64_t(d.lod_count) * 4u},
        {lod_joints.data(), uint64_t(lod_joints.size()) * 2u},
        {pose.solvers.data(), uint64_t(pose.solvers.size()) * sizeof(ages_facerig_epic_solver)},
        {pose.poses.data(), uint64_t(pose.poses.size()) * sizeof(ages_facerig_epic_pose)},
        {solver_lods, uint64_t(d.lod_count) * 4u},
        {pose.indices.data(), uint64_t(pose.indices.size()) * 2u},
        {pose.solver_poses.data(), uint64_t(pose.solver_poses.size()) * 2u},
        {pose.outputs.data(), uint64_t(pose.outputs.size()) * 2u},
        {pose.weights.data(), uint64_t(pose.weights.size()) * 4u},
        {pose.floats.data(), uint64_t(pose.floats.size()) * 4u},
        {d.raw_defaults, uint64_t(m.default_count) * 4u},
    };

    SectionRecord records[kSectionCount];
    memset(records, 0, sizeof(records));
    if (!out.data.resize(uint32_t(kHeaderBytes))) return AGES_ERR_OUT_OF_MEMORY;
    for (int s = 0; s < kSectionCount; ++s) {
        out.align(16);
        records[s].tag = kTags[s];
        records[s].offset = out.data.size();
        records[s].size = sections[s].size;
        out.add(sections[s].data, sections[s].size);
    }
    if (!out.ok) return AGES_ERR_OUT_OF_MEMORY;

    ages_asset_header header = {};
    header.magic = AGES_ASSET_FACERIG;
    header.version = AGES_FACERIG_BLOB_VERSION;
    header.total_size = out.data.size();
    memcpy(out.data.data() + sizeof(header), &m, sizeof(m));
    memcpy(out.data.data() + sizeof(header) + sizeof(m), records, sizeof(records));
    header.content_hash = fnv1a64(out.data.data() + sizeof(header), header.total_size - sizeof(header));
    memcpy(out.data.data(), &header, sizeof(header));
    return AGES_OK;
}

// ---- validator ---------------------------------------------------------------

template <class T>
const T* section_as(const uint8_t* blob, const SectionRecord* records, int s)
{
    return reinterpret_cast<const T*>(blob + records[s].offset);
}

bool meta_counts_ok(const Meta& m)
{
    return m.lod_count >= 1 && m.lod_count <= AGES_FACERIG_MAX_LODS && m.raw_count >= 1 &&
           m.raw_count <= AGES_FACERIG_MAX_ITEMS && m.corrective_count <= AGES_FACERIG_MAX_ITEMS &&
           m.network_count <= AGES_FACERIG_MAX_ITEMS && m.pose_count <= AGES_FACERIG_MAX_ITEMS &&
           uint64_t(m.raw_count) + m.corrective_count + m.network_count + m.pose_count <= AGES_FACERIG_MAX_ITEMS &&
           m.gui_count <= AGES_FACERIG_MAX_ITEMS && m.joint_count <= kMaxJoints &&
           m.blend_shape_count <= AGES_FACERIG_MAX_ITEMS && m.anim_map_count <= AGES_FACERIG_MAX_ITEMS &&
           m.mesh_count <= AGES_FACERIG_MAX_ITEMS && m.network_mask_count <= AGES_FACERIG_MAX_ITEMS &&
           m.gui_row_count <= kMaxRows && m.map_row_count <= kMaxRows && m.corrective_input_count <= kMaxRows &&
           m.joint_group_count <= kMaxGroups && m.blend_binding_count <= AGES_FACERIG_MAX_ITEMS &&
           m.lod_joint_count <= AGES_FACERIG_MAX_LODS * kMaxJoints &&
           m.string_bytes <= AGES_FACERIG_MAX_BLOB_BYTES &&
           m.pose_solver_count <= AGES_FACERIG_MAX_POSE_SOLVERS &&
           m.driver_pose_count <= AGES_FACERIG_MAX_DRIVER_POSES && m.pose_index_count <= 2u * kMaxRows &&
           m.solver_pose_count <= kMaxRows && m.pose_output_count <= kMaxRows &&
           m.pose_float_count <= kMaxPoseFloats && (!m.default_count || m.default_count == m.raw_count);
}

bool span_ok(uint32_t offset, uint32_t count, uint32_t total) { return count <= total && offset <= total - count; }

// A value an evaluator may read before the correctives run: not a corrective.
bool early_input(const ages_facerig_epic_rig& v, uint32_t index)
{
    return index < v.input_count && (index < v.raw_count || index >= v.raw_count + v.corrective_count);
}

bool poses_ok(const ages_facerig_epic_rig& v, const Meta& m, const ages_facerig_epic_pose_data& p)
{
    const uint32_t pose_first = v.raw_count + v.corrective_count + v.network_count;
    if (!finite_all(p.weights, m.pose_output_count) || !finite_all(p.floats, m.pose_float_count)) return false;
    uint32_t next_output = 0;
    for (uint32_t i = 0; i < m.driver_pose_count; ++i) {
        const ages_facerig_epic_pose& pose = p.poses[i];
        // Outputs are back to back and multipliers few, so this loop stays linear.
        if (!finite(pose.scale) || pose.input_count > AGES_FACERIG_MAX_SOLVER_POSES ||
            !span_ok(pose.input_offset, pose.input_count, m.pose_index_count) || pose.output_offset != next_output ||
            !span_ok(pose.output_offset, pose.output_count, m.pose_output_count))
            return false;
        next_output += pose.output_count;
        for (uint32_t k = 0; k < pose.input_count; ++k)
            if (!early_input(v, p.indices[pose.input_offset + k])) return false;
        for (uint32_t o = 0; o < pose.output_count; ++o) {
            const uint32_t at = p.outputs[pose.output_offset + o];
            if (at < pose_first || at >= v.input_count) return false;
        }
    }
    uint64_t work = 0;  // pose outputs and multipliers one evaluation visits
    for (uint32_t i = 0; i < m.pose_solver_count; ++i) {
        const ages_facerig_epic_solver& s = p.solvers[i];
        const uint32_t n = s.pose_count, width = s.input_count;
        if (!n || n > AGES_FACERIG_MAX_SOLVER_POSES || !width || width > AGES_FACERIG_MAX_SOLVER_POSES ||
            s.solver_type > AGES_FACERIG_POSE_INTERPOLATIVE || s.distance_method > AGES_FACERIG_DISTANCE_TWIST ||
            s.weight_function > AGES_FACERIG_KERNEL_QUINTIC || s.normalize_method > AGES_FACERIG_NORMALIZE_ALWAYS ||
            s.twist_axis > 2u || (s.distance_method != AGES_FACERIG_DISTANCE_EUCLIDEAN && width % 4u) ||
            !finite(s.radius) || !(s.radius > 0.0f) || !finite(s.weight_threshold) ||
            !span_ok(s.input_offset, width, m.pose_index_count) || !span_ok(s.pose_offset, n, m.solver_pose_count) ||
            !span_ok(s.target_offset, n * width, m.pose_float_count) ||
            (s.solver_type == AGES_FACERIG_POSE_INTERPOLATIVE &&
             !span_ok(s.coefficient_offset, n * n, m.pose_float_count)))
            return false;
        for (uint32_t k = 0; k < width; ++k)
            if (!early_input(v, p.indices[s.input_offset + k])) return false;
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t at = p.solver_poses[s.pose_offset + k];
            if (at >= m.driver_pose_count) return false;
            work += uint64_t(p.poses[at].input_count) + p.poses[at].output_count;
            if (work > kMaxRows) return false;
        }
    }
    for (uint32_t l = 0; l < m.lod_count; ++l)
        if (p.lod_solver_counts[l] > m.pose_solver_count) return false;
    return true;
}

bool map_rows_ok(const ages_facerig_map_row* rows, uint32_t count, uint32_t inputs, uint32_t outputs)
{
    for (uint32_t i = 0; i < count; ++i) {
        const ages_facerig_map_row& r = rows[i];
        if (r.input >= inputs || r.output >= outputs || !finite(r.from) || !finite(r.to) || !finite(r.slope) ||
            !finite(r.cut))
            return false;
    }
    return true;
}

}  // namespace

ages_result load_rig(const Host& host, Rig* rig)
{
    const uint8_t* blob = rig->blob;
    const uint64_t size = rig->blob_size;
    if (!blob || size < kHeaderBytes || size > AGES_FACERIG_MAX_BLOB_BYTES) return AGES_ERR_CORRUPT_DATA;
    if (reinterpret_cast<uintptr_t>(blob) % 8u) return AGES_ERR_INVALID_ARG;

    ages_asset_header header;
    memcpy(&header, blob, sizeof(header));
    if (header.magic != AGES_ASSET_FACERIG) return AGES_ERR_CORRUPT_DATA;
    if (header.version != AGES_FACERIG_BLOB_VERSION) return AGES_ERR_VERSION;
    if (header.total_size != size || header.content_hash != fnv1a64(blob + sizeof(header), size - sizeof(header)))
        return AGES_ERR_CORRUPT_DATA;

    Meta m;
    memcpy(&m, blob + sizeof(header), sizeof(m));
    SectionRecord rec[kSectionCount];
    memcpy(rec, blob + sizeof(header) + sizeof(m), sizeof(rec));
    if (!meta_counts_ok(m)) return AGES_ERR_CORRUPT_DATA;

    const uint32_t name_count =
        m.gui_count + m.raw_count + m.joint_count + m.blend_shape_count + m.anim_map_count + m.mesh_count;
    const uint64_t expected[kSectionCount] = {
        m.string_bytes,
        uint64_t(name_count) * 4u,
        uint64_t(name_count) * 4u,
        uint64_t(m.joint_count) * 4u,
        uint64_t(m.joint_count) * sizeof(ages_transform),
        uint64_t(m.gui_row_count) * sizeof(ages_facerig_map_row),
        uint64_t(m.corrective_count) * sizeof(ages_facerig_epic_corrective),
        uint64_t(m.corrective_input_count) * 2u,
        uint64_t(m.joint_group_count) * sizeof(GroupRecord),
        rec[kGroupData].size,
        uint64_t(m.blend_binding_count) * sizeof(ages_facerig_blend_binding),
        uint64_t(m.lod_count) * 4u,
        uint64_t(m.map_row_count) * sizeof(ages_facerig_map_row),
        uint64_t(m.lod_count) * 4u,
        uint64_t(m.lod_count) * 4u,
        uint64_t(m.lod_joint_count) * 2u,
        uint64_t(m.pose_solver_count) * sizeof(ages_facerig_epic_solver),
        uint64_t(m.driver_pose_count) * sizeof(ages_facerig_epic_pose),
        uint64_t(m.lod_count) * 4u,
        uint64_t(m.pose_index_count) * 2u,
        uint64_t(m.solver_pose_count) * 2u,
        uint64_t(m.pose_output_count) * 2u,
        uint64_t(m.pose_output_count) * 4u,
        uint64_t(m.pose_float_count) * 4u,
        uint64_t(m.default_count) * 4u,
    };
    for (int s = 0; s < kSectionCount; ++s) {
        if (rec[s].tag != kTags[s] || rec[s].offset % 16u || rec[s].offset < kHeaderBytes || rec[s].size > size ||
            rec[s].offset > size - rec[s].size || rec[s].size != expected[s])
            return AGES_ERR_CORRUPT_DATA;
    }

    ages_facerig_epic_rig& v = rig->view;
    memset(&v, 0, sizeof(v));
    v.lod_count = m.lod_count;
    v.joint_count = m.joint_count;
    v.gui_count = m.gui_count;
    v.raw_count = m.raw_count;
    v.corrective_count = m.corrective_count;
    v.network_count = m.network_count;
    v.pose_count = m.pose_count;
    v.input_count = m.raw_count + m.corrective_count + m.network_count + m.pose_count;
    v.blend_shape_count = m.blend_shape_count;
    v.anim_map_count = m.anim_map_count;
    v.gui_row_count = m.gui_row_count;
    v.map_row_count = m.map_row_count;
    v.joint_group_count = m.joint_group_count;
    v.blend_binding_count = m.blend_binding_count;
    v.network_mask_count = m.network_mask_count;
    v.gui_rows = section_as<ages_facerig_map_row>(blob, rec, kGuiRows);
    v.correctives = section_as<ages_facerig_epic_corrective>(blob, rec, kCorrectives);
    v.corrective_inputs = section_as<uint16_t>(blob, rec, kCorrectiveInputs);
    v.blend_bindings = section_as<ages_facerig_blend_binding>(blob, rec, kBlendBindings);
    v.lod_blend_binding_counts = section_as<uint32_t>(blob, rec, kBlendLods);
    v.map_rows = section_as<ages_facerig_map_row>(blob, rec, kMapRows);
    v.lod_map_row_counts = section_as<uint32_t>(blob, rec, kMapLods);

    rig->strings = section_as<char>(blob, rec, kStrings);
    rig->name_offsets = section_as<uint32_t>(blob, rec, kNameOffsets);
    rig->name_ids = section_as<uint32_t>(blob, rec, kNameIds);
    rig->parents = section_as<int32_t>(blob, rec, kParents);
    rig->lod_joint_counts = section_as<uint32_t>(blob, rec, kLodJointCounts);
    rig->lod_joint_indices = section_as<uint16_t>(blob, rec, kLodJoints);

    // Names: NUL-terminated, ids match, unique within a kind.
    const uint32_t kind_counts[AGES_FACERIG_KIND_COUNT] = {m.gui_count,         m.raw_count,      m.joint_count,
                                                           m.blend_shape_count, m.anim_map_count, m.mesh_count};
    if (m.string_bytes && rig->strings[m.string_bytes - 1] != 0) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < name_count; ++i) {
        const uint32_t at = rig->name_offsets[i];
        if (at >= m.string_bytes || rig->name_ids[i] != ages_name_id(rig->strings + at)) return AGES_ERR_CORRUPT_DATA;
    }
    Array<uint32_t> sorted(host, AGES_MEM_TEMP);
    uint32_t first = 0;
    for (int k = 0; k < AGES_FACERIG_KIND_COUNT; ++k) {
        rig->name_first[k] = first;
        sorted.clear();
        if (!sorted.append(rig->name_ids + first, kind_counts[k])) return AGES_ERR_OUT_OF_MEMORY;
        heap_sort(sorted.data(), sorted.size());
        for (uint32_t i = 1; i < sorted.size(); ++i)
            if (sorted[i] == sorted[i - 1]) return AGES_ERR_CORRUPT_DATA;
        first += kind_counts[k];
    }
    rig->name_first[AGES_FACERIG_KIND_COUNT] = first;

    const ages_transform* neutral = section_as<ages_transform>(blob, rec, kNeutrals);
    for (uint32_t j = 0; j < m.joint_count; ++j) {
        const ages_transform& t = neutral[j];
        if (rig->parents[j] < -1 || rig->parents[j] >= int32_t(j) || !finite_all(&t.rot.x, 4) ||
            !finite_all(&t.pos.x, 3) || !finite_all(&t.scale.x, 3))
            return AGES_ERR_CORRUPT_DATA;
    }

    if (!map_rows_ok(v.gui_rows, m.gui_row_count, m.gui_count, m.raw_count) ||
        !map_rows_ok(v.map_rows, m.map_row_count, v.input_count, m.anim_map_count))
        return AGES_ERR_CORRUPT_DATA;

    const uint32_t cor_first = m.raw_count, cor_end = m.raw_count + m.corrective_count;
    for (uint32_t c = 0; c < m.corrective_count; ++c) {
        const ages_facerig_epic_corrective& cor = v.correctives[c];
        if (cor.term_offset > m.corrective_input_count || cor.term_count > m.corrective_input_count - cor.term_offset ||
            !finite(cor.weight))
            return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < m.corrective_input_count; ++i) {
        const uint32_t in = v.corrective_inputs[i];
        if (in >= v.input_count || (in >= cor_first && in < cor_end)) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < m.blend_binding_count; ++i)
        if (v.blend_bindings[i].input >= v.input_count || v.blend_bindings[i].channel >= m.blend_shape_count)
            return AGES_ERR_CORRUPT_DATA;
    for (uint32_t l = 0; l < m.lod_count; ++l)
        if (v.lod_blend_binding_counts[l] > m.blend_binding_count || v.lod_map_row_counts[l] > m.map_row_count)
            return AGES_ERR_CORRUPT_DATA;

    uint32_t joint_total = 0;
    for (uint32_t l = 0; l < m.lod_count; ++l) {
        const uint32_t n = rig->lod_joint_counts[l];
        if (n > m.joint_count || n > m.lod_joint_count - joint_total) return AGES_ERR_CORRUPT_DATA;
        rig->lod_joint_first[l] = joint_total;
        joint_total += n;
    }
    if (joint_total != m.lod_joint_count) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < m.lod_joint_count; ++i)
        if (rig->lod_joint_indices[i] >= m.joint_count) return AGES_ERR_CORRUPT_DATA;

    ages_facerig_epic_pose_data& pose = rig->pose_data;
    pose.solver_count = m.pose_solver_count;
    pose.pose_count = m.driver_pose_count;
    pose.solvers = section_as<ages_facerig_epic_solver>(blob, rec, kSolvers);
    pose.poses = section_as<ages_facerig_epic_pose>(blob, rec, kPoses);
    pose.lod_solver_counts = section_as<uint32_t>(blob, rec, kSolverLods);
    pose.indices = section_as<uint16_t>(blob, rec, kPoseIndices);
    pose.solver_poses = section_as<uint16_t>(blob, rec, kSolverPoses);
    pose.outputs = section_as<uint16_t>(blob, rec, kPoseOutputs);
    pose.weights = section_as<float>(blob, rec, kPoseWeights);
    pose.floats = section_as<float>(blob, rec, kPoseFloats);
    if (!poses_ok(v, m, pose)) return AGES_ERR_CORRUPT_DATA;
    v.pose_drivers = m.pose_solver_count ? &pose : nullptr;

    rig->raw_defaults = m.default_count ? section_as<float>(blob, rec, kRawDefaults) : nullptr;
    if (rig->raw_defaults) {
        if (!finite_all(rig->raw_defaults, m.raw_count)) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t i = 0; i < m.gui_row_count; ++i)
            if (rig->raw_defaults[v.gui_rows[i].output] != 0.0f) return AGES_ERR_CORRUPT_DATA;
    }

    // Joint groups; each output driven by at most one row.
    const GroupRecord* groups = section_as<GroupRecord>(blob, rec, kGroups);
    const uint8_t* data = blob + rec[kGroupData].offset;
    const uint64_t data_size = rec[kGroupData].size;
    const uint32_t output_count = m.joint_count * AGES_FACERIG_JOINT_ATTRS;

    const uint64_t group_bytes = uint64_t(m.joint_group_count) * sizeof(ages_facerig_epic_joint_group);
    const uint64_t neutral_at = (group_bytes + 15u) & ~uint64_t(15);
    const uint64_t storage_bytes = neutral_at + uint64_t(m.joint_count) * sizeof(ages_transform);
    uint8_t* storage = static_cast<uint8_t*>(host.alloc_bytes(storage_bytes ? storage_bytes : 1, 16, AGES_MEM_ASSET));
    if (!storage) return AGES_ERR_OUT_OF_MEMORY;
    rig->storage = storage;
    ages_facerig_epic_joint_group* out_groups = reinterpret_cast<ages_facerig_epic_joint_group*>(storage);

    Array<uint8_t> driven(host, AGES_MEM_TEMP);
    if (!driven.resize(output_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t g = 0; g < m.joint_group_count; ++g) {
        const GroupRecord& r = groups[g];
        if (r.row_count > AGES_FACERIG_MAX_ITEMS || r.col_count > AGES_FACERIG_MAX_ITEMS ||
            uint64_t(r.row_count) * r.col_count > kMaxGroupValues)
            return AGES_ERR_CORRUPT_DATA;
        const uint64_t values = ages_facerig_epic_block_value_count(r.row_count, r.col_count);
        auto inside = [data_size](uint64_t at, uint64_t bytes, uint64_t align) {
            return at % align == 0 && bytes <= data_size && at <= data_size - bytes;
        };
        if (!inside(r.lod_offset, uint64_t(m.lod_count) * 2u, 2) || !inside(r.input_offset, uint64_t(r.col_count) * 2u, 2) ||
            !inside(r.output_offset, uint64_t(r.row_count) * 2u, 2) || !inside(r.value_offset, values * 4u, 4))
            return AGES_ERR_CORRUPT_DATA;
        ages_facerig_epic_joint_group& out = out_groups[g];
        out.row_count = r.row_count;
        out.col_count = r.col_count;
        out.padded_row_count = (r.row_count + 3u) & ~3u;
        out._pad0 = 0;
        out.lod_row_counts = reinterpret_cast<const uint16_t*>(data + r.lod_offset);
        out.input_indices = reinterpret_cast<const uint16_t*>(data + r.input_offset);
        out.output_indices = reinterpret_cast<const uint16_t*>(data + r.output_offset);
        out.values = reinterpret_cast<const float*>(data + r.value_offset);
        uint32_t previous = r.row_count;
        for (uint32_t l = 0; l < m.lod_count; ++l) {
            if (out.lod_row_counts[l] > previous) return AGES_ERR_CORRUPT_DATA;
            previous = out.lod_row_counts[l];
        }
        for (uint32_t c = 0; c < r.col_count; ++c)
            if (out.input_indices[c] >= v.input_count) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t row = 0; row < r.row_count; ++row) {
            const uint32_t at = out.output_indices[row];
            if (at >= output_count || driven[at]) return AGES_ERR_CORRUPT_DATA;
            driven[at] = 1;
        }
        if (!finite_all(out.values, values)) return AGES_ERR_CORRUPT_DATA;
    }
    v.joint_groups = out_groups;

    const bool authored = (m.flags & AGES_FACERIG_RIG_HOST_SPACE) != 0;
    const int32_t sign[3] = {m.sign_x, m.sign_y, m.sign_z};
    const ages_result res = ages_facerig_epic_basis_init(authored ? nullptr : &host.space(), m.axis_x, m.axis_y,
                                                         m.axis_z, m.translation_unit_cm, m.angle_unit_radians,
                                                         m.sequence, sign, &rig->basis);
    if (res != AGES_OK) return res;
    ages_transform* host_neutral = reinterpret_cast<ages_transform*>(storage + neutral_at);
    for (uint32_t j = 0; j < m.joint_count; ++j)
        ages_facerig_epic_neutral(&rig->basis, &neutral[j], &host_neutral[j]);
    rig->neutral = host_neutral;

    ages_facerig_rig_info& info = rig->info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    info.version = AGES_FACERIG_RIG_INFO_VERSION;
    info.blob_version = header.version;
    info.flags = m.flags;
    info.lod_count = m.lod_count;
    info.joint_count = m.joint_count;
    info.gui_count = m.gui_count;
    info.raw_count = m.raw_count;
    info.corrective_count = m.corrective_count;
    info.network_count = m.network_count;
    info.pose_count = m.pose_count;
    info.blend_shape_count = m.blend_shape_count;
    info.anim_map_count = m.anim_map_count;
    info.mesh_count = m.mesh_count;
    info.network_mask_count = m.network_mask_count;
    info.content_hash = header.content_hash;
    info.total_size = size;
    info.source_file_version = m.source_file_version;
    info.translation_unit_cm = uint32_t(m.translation_unit_cm != 0);
    info.axis_x = m.axis_x;
    info.axis_y = m.axis_y;
    info.axis_z = m.axis_z;
    memcpy(info.name, m.name, sizeof(info.name));
    info.name[sizeof(info.name) - 1] = 0;
    return AGES_OK;
}

void free_rig(const Host& host, Rig* rig)
{
    if (!rig) return;
    host.free(rig->storage);
    host.free(rig->owned_blob);
    host.free(rig);
}

namespace {

// Validates an aligned copy exactly as asset_register will, then writes it.
// `rejected` is what a blob the validator rejects returns.
ages_result check_and_write(const Host& host, const uint8_t* bytes, uint64_t size, ages_result rejected,
                            const ages_writer* out)
{
    Rig* rig = host.alloc<Rig>(1, AGES_MEM_TEMP);
    if (!rig) return AGES_ERR_OUT_OF_MEMORY;
    memset(static_cast<void*>(rig), 0, sizeof(Rig));
    rig->owned_blob = host.alloc_bytes(size, 16, AGES_MEM_TEMP);
    if (!rig->owned_blob) {
        free_rig(host, rig);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memcpy(rig->owned_blob, bytes, size_t(size));
    rig->blob = static_cast<const uint8_t*>(rig->owned_blob);
    rig->blob_size = size;
    ages_result checked = load_rig(host, rig);
    if (checked == AGES_ERR_CORRUPT_DATA) checked = rejected;
    if (checked == AGES_OK) checked = out->write(out->user, rig->blob, rig->blob_size);
    free_rig(host, rig);
    return checked;
}

// Float fields of a section that blending averages: `count` floats at `offset`
// in every record of `stride` bytes.
struct FloatField {
    uint32_t offset, count;
};

bool same_bytes(const uint8_t* a, const uint8_t* b, uint64_t n) { return n == 0 || memcmp(a, b, size_t(n)) == 0; }

}  // namespace

ages_result write_blob(const Host& host, const ages_facerig_rig_desc& desc,
                       const ages_facerig_epic_source* source, const ages_writer* out)
{
    Bytes built(host);
    const ages_result res = build_blob(host, desc, source, built);
    if (res != AGES_OK) return res;
    // A description the validator rejects is the caller's error; a file's is corrupt data.
    return check_and_write(host, built.data.data(), built.data.size(),
                           source ? AGES_ERR_CORRUPT_DATA : AGES_ERR_INVALID_ARG, out);
}

ages_result blend_blobs(const Host& host, const Rig* const* rigs, const float* weights, uint32_t count,
                        const ages_writer* out)
{
    double total = 0.0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!finite(weights[i]) || weights[i] < 0.0f) return AGES_ERR_INVALID_ARG;
        total += weights[i];
    }
    if (!(total > 0.0)) return AGES_ERR_INVALID_ARG;

    // One topology: equal sizes, counts and section tables; every byte that is
    // not a blended float equal too.
    const Rig& base = *rigs[0];
    const uint64_t size = base.blob_size;
    const uint64_t meta_at = sizeof(ages_asset_header), table_at = meta_at + sizeof(Meta);
    for (uint32_t i = 1; i < count; ++i) {
        const Rig& r = *rigs[i];
        if (r.blob_size != size || !same_bytes(base.blob + meta_at, r.blob + meta_at, offsetof(Meta, name)) ||
            !same_bytes(base.blob + table_at, r.blob + table_at, sizeof(SectionRecord) * kSectionCount))
            return AGES_ERR_INVALID_ARG;
    }
    SectionRecord rec[kSectionCount];
    memcpy(rec, base.blob + table_at, sizeof(rec));

    // Which bytes are averaged floats: a mask over the blob.
    Array<uint8_t> blended(host, AGES_MEM_TEMP);
    if (!blended.resize(uint32_t(size))) return AGES_ERR_OUT_OF_MEMORY;
    auto mark = [&](int section, uint32_t stride, const FloatField* fields, uint32_t field_count) {
        const uint64_t n = stride ? rec[section].size / stride : 0u;
        for (uint64_t r = 0; r < n; ++r)
            for (uint32_t f = 0; f < field_count; ++f)
                memset(blended.data() + rec[section].offset + r * stride + fields[f].offset, 1, fields[f].count * 4u);
    };
    const FloatField row_floats[] = {{4, 4}};  // map rows: from, to, slope, cut
    const FloatField corrective_weight[] = {{8, 1}};
    const FloatField solver_floats[] = {{offsetof(ages_facerig_epic_solver, radius), 2}};
    const FloatField all_floats[] = {{0, 1}};
    const FloatField transform_floats[] = {{0, 12}};
    mark(kNeutrals, sizeof(ages_transform), transform_floats, 1);
    mark(kGuiRows, sizeof(ages_facerig_map_row), row_floats, 1);
    mark(kMapRows, sizeof(ages_facerig_map_row), row_floats, 1);
    mark(kCorrectives, sizeof(ages_facerig_epic_corrective), corrective_weight, 1);
    mark(kSolvers, sizeof(ages_facerig_epic_solver), solver_floats, 1);
    mark(kPoseWeights, 4, all_floats, 1);
    mark(kPoseFloats, 4, all_floats, 1);
    mark(kRawDefaults, 4, all_floats, 1);
    const GroupRecord* groups = reinterpret_cast<const GroupRecord*>(base.blob + rec[kGroups].offset);
    const uint64_t group_count = rec[kGroups].size / sizeof(GroupRecord);
    for (uint64_t g = 0; g < group_count; ++g) {
        const uint64_t values = ages_facerig_epic_block_value_count(groups[g].row_count, groups[g].col_count);
        memset(blended.data() + rec[kGroupData].offset + groups[g].value_offset, 1, size_t(values * 4u));
    }
    const uint64_t body_at = table_at + sizeof(SectionRecord) * kSectionCount;
    for (uint32_t i = 1; i < count; ++i)
        for (uint64_t k = body_at; k < size; ++k)
            if (!blended[uint32_t(k)] && base.blob[k] != rigs[i]->blob[k]) return AGES_ERR_INVALID_ARG;

    Array<uint8_t> result(host, AGES_MEM_TEMP);
    if (!result.append(base.blob, uint32_t(size))) return AGES_ERR_OUT_OF_MEMORY;
    // Floats: the weighted average, in double.
    for (uint64_t k = body_at; k + 4u <= size;) {
        if (!blended[uint32_t(k)]) {
            ++k;
            continue;
        }
        double sum = 0.0;
        for (uint32_t i = 0; i < count; ++i) {
            float f;
            memcpy(&f, rigs[i]->blob + k, 4);
            sum += double(weights[i]) * f;
        }
        const float value = float(sum / total);
        memcpy(result.data() + k, &value, 4);
        k += 4;
    }
    // Neutral rotations: a sign-aligned, normalised average instead.
    ages_transform* neutral = reinterpret_cast<ages_transform*>(result.data() + rec[kNeutrals].offset);
    const uint64_t joints = rec[kNeutrals].size / sizeof(ages_transform);
    for (uint64_t j = 0; j < joints; ++j) {
        double q[4] = {0, 0, 0, 0};
        ages_quat first = {};
        for (uint32_t i = 0; i < count; ++i) {
            ages_transform t;
            memcpy(&t, rigs[i]->blob + rec[kNeutrals].offset + j * sizeof(ages_transform), sizeof(t));
            if (i == 0) first = t.rot;
            const double sign = first.x * t.rot.x + first.y * t.rot.y + first.z * t.rot.z + first.w * t.rot.w < 0.0f ? -1.0 : 1.0;
            q[0] += sign * weights[i] * t.rot.x;
            q[1] += sign * weights[i] * t.rot.y;
            q[2] += sign * weights[i] * t.rot.z;
            q[3] += sign * weights[i] * t.rot.w;
        }
        const double len = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        if (len > 0.0) neutral[j].rot = ages_quat{float(q[0] / len), float(q[1] / len), float(q[2] / len), float(q[3] / len)};
        else neutral[j].rot = first;
    }

    ages_asset_header header;
    memcpy(&header, result.data(), sizeof(header));
    header.content_hash = fnv1a64(result.data() + sizeof(header), size - sizeof(header));
    memcpy(result.data(), &header, sizeof(header));
    return check_and_write(host, result.data(), size, AGES_ERR_INVALID_ARG, out);
}

}  // namespace facerig
}  // namespace ages
