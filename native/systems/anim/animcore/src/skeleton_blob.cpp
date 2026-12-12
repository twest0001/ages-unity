// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ASKL and AMSK: header struct right after ages_asset_header, then sections.
#include "ages/animcore/skeleton.hpp"

#include <string.h>

#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/pose.hpp"

namespace ages {
namespace anim {
namespace {

struct SkeletonHeader {
    uint32_t bone_count, root_count, names_size, _pad0;
    uint32_t parents, name_ids, ref_local, ref_model, lengths, depths;
    uint32_t child_start, child_count, children, name_offsets, names, _pad1;
};

struct MaskHeader {
    uint64_t skeleton_hash;
    uint32_t bone_count, weights;
};

constexpr uint32_t kMaxNameLength = 255;

bool finite3(ages_vec3 v) { return finitef(v.x) && finitef(v.y) && finitef(v.z); }
bool finite_transform(const ages_transform& t)
{
    return finitef(t.rot.x) && finitef(t.rot.y) && finitef(t.rot.z) && finitef(t.rot.w) && finite3(t.pos) &&
           finite3(t.scale);
}
bool unit_rotation(ages_quat q) { return absf(dmath::sqrt(quat_dot(q, q)) - 1.0f) < 1e-3f; }

// Children, depths and root count from validated parents. Returns the root count.
uint32_t derive_tree(const int32_t* parents, uint32_t n, int32_t* depths, uint32_t* start, uint32_t* count,
                     int32_t* children)
{
    uint32_t roots = 0;
    for (uint32_t i = 0; i < n; ++i) count[i] = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const int32_t p = parents[i];
        depths[i] = p < 0 ? 0 : depths[p] + 1;
        if (p < 0) ++roots;
        else ++count[p];
    }
    uint32_t at = 0;
    for (uint32_t i = 0; i < n; ++i) {
        start[i] = at;
        at += count[i];
        count[i] = 0;
    }
    for (uint32_t i = 0; i < n; ++i) children[i] = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const int32_t p = parents[i];
        if (p >= 0) children[start[p] + count[p]++] = int32_t(i);
    }
    return roots;
}

}  // namespace

int32_t SkeletonView::find(uint32_t name_id) const
{
    for (uint32_t i = 0; i < bone_count; ++i)
        if (name_ids[i] == name_id) return int32_t(i);
    return AGES_ANIM_NO_BONE;
}

bool SkeletonView::is_descendant(int32_t bone, int32_t ancestor) const
{
    if (bone < 0 || uint32_t(bone) >= bone_count || ancestor < 0) return false;
    while (bone > ancestor) bone = parents[bone];
    return bone == ancestor;
}

ages_result skeleton_open(const void* blob, uint64_t size, SkeletonView* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = SkeletonView();
    const ages_result checked = asset_check(blob, size, AGES_ASSET_SKELETON, kSkeletonBlobVersion);
    if (checked < 0) return checked;
    const SkeletonHeader* h = asset_array<SkeletonHeader>(blob, size, sizeof(ages_asset_header), 1);
    if (!h || h->bone_count == 0 || h->bone_count > AGES_ANIM_MAX_BONES || h->names_size == 0)
        return AGES_ERR_CORRUPT_DATA;
    const uint32_t n = h->bone_count;
    SkeletonView v;
    v.bone_count = n;
    v.root_count = h->root_count;
    v.content_hash = static_cast<const ages_asset_header*>(blob)->content_hash;
    v.parents = asset_array<int32_t>(blob, size, h->parents, n);
    v.name_ids = asset_array<uint32_t>(blob, size, h->name_ids, n);
    v.ref_local = asset_array<ages_transform>(blob, size, h->ref_local, n);
    v.ref_model = asset_array<ages_transform>(blob, size, h->ref_model, n);
    v.lengths = asset_array<float>(blob, size, h->lengths, n);
    v.depths = asset_array<int32_t>(blob, size, h->depths, n);
    v.child_start = asset_array<uint32_t>(blob, size, h->child_start, n);
    v.child_count = asset_array<uint32_t>(blob, size, h->child_count, n);
    v.children = asset_array<int32_t>(blob, size, h->children, n);
    v.name_offsets = asset_array<uint32_t>(blob, size, h->name_offsets, n);
    v.names = asset_array<char>(blob, size, h->names, h->names_size);
    if (!v.parents || !v.name_ids || !v.ref_local || !v.ref_model || !v.lengths || !v.depths || !v.child_start ||
        !v.child_count || !v.children || !v.name_offsets || !v.names || v.names[h->names_size - 1] != '\0')
        return AGES_ERR_CORRUPT_DATA;

    for (uint32_t i = 0; i < n; ++i) {
        if (v.parents[i] < -1 || v.parents[i] >= int32_t(i)) return AGES_ERR_CORRUPT_DATA;
        if (v.name_offsets[i] >= h->names_size) return AGES_ERR_CORRUPT_DATA;
        const char* name = v.names + v.name_offsets[i];
        if (!*name || ages_name_id(name) != v.name_ids[i]) return AGES_ERR_CORRUPT_DATA;
        if (!finite_transform(v.ref_local[i]) || !finite_transform(v.ref_model[i]) || !finitef(v.lengths[i]) ||
            !unit_rotation(v.ref_local[i].rot) || !unit_rotation(v.ref_model[i].rot))
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t j = 0; j < i; ++j)
            if (v.name_ids[j] == v.name_ids[i]) return AGES_ERR_CORRUPT_DATA;
    }

    int32_t depths[AGES_ANIM_MAX_BONES];
    uint32_t start[AGES_ANIM_MAX_BONES], count[AGES_ANIM_MAX_BONES];
    int32_t children[AGES_ANIM_MAX_BONES];
    if (derive_tree(v.parents, n, depths, start, count, children) != v.root_count ||
        memcmp(depths, v.depths, n * sizeof *depths) != 0 || memcmp(start, v.child_start, n * sizeof *start) != 0 ||
        memcmp(count, v.child_count, n * sizeof *count) != 0 ||
        memcmp(children, v.children, n * sizeof *children) != 0)
        return AGES_ERR_CORRUPT_DATA;
    *out = v;
    return AGES_OK;
}

ages_result skeleton_encode(Host host, const ages_skeleton_desc& desc, const ages_writer* out)
{
    if (desc.size < sizeof(ages_skeleton_desc) || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (desc.version != AGES_SKELETON_DESC_VERSION) return AGES_ERR_VERSION;
    const uint32_t n = desc.bone_count;
    if (n == 0 || n > AGES_ANIM_MAX_BONES || desc.flags != 0 || !desc.parents || !desc.names || !desc.ref_local)
        return AGES_ERR_INVALID_ARG;

    Array<char> names(host, AGES_MEM_TEMP);
    uint32_t name_ids[AGES_ANIM_MAX_BONES];
    uint32_t name_offsets[AGES_ANIM_MAX_BONES];
    for (uint32_t i = 0; i < n; ++i) {
        if (desc.parents[i] < -1 || desc.parents[i] >= int32_t(i)) return AGES_ERR_INVALID_ARG;
        const char* name = desc.names[i];
        if (!name || !*name) return AGES_ERR_INVALID_ARG;
        const size_t length = strnlen(name, kMaxNameLength + 1);
        if (length > kMaxNameLength) return AGES_ERR_INVALID_ARG;
        name_ids[i] = ages_name_id(name);
        for (uint32_t j = 0; j < i; ++j)
            if (name_ids[j] == name_ids[i]) return AGES_ERR_INVALID_ARG;  // duplicate or id collision
        name_offsets[i] = names.size();
        if (!names.append(name, uint32_t(length) + 1)) return AGES_ERR_OUT_OF_MEMORY;
        if (!finite_transform(desc.ref_local[i]) || !unit_rotation(desc.ref_local[i].rot)) return AGES_ERR_INVALID_ARG;
    }

    Array<ages_transform> local(host, AGES_MEM_TEMP);
    Array<ages_transform> model(host, AGES_MEM_TEMP);
    if (!local.resize(n) || !model.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i) {
        local[i] = Transform::from(desc.ref_local[i]).to_ages();  // zeroed padding
        local[i].rot = quat_normalize(local[i].rot);
    }
    local_to_model(desc.parents, n, local.data(), model.data());

    float lengths[AGES_ANIM_MAX_BONES];
    int32_t depths[AGES_ANIM_MAX_BONES];
    uint32_t start[AGES_ANIM_MAX_BONES], count[AGES_ANIM_MAX_BONES];
    int32_t children[AGES_ANIM_MAX_BONES];
    for (uint32_t i = 0; i < n; ++i) {
        const int32_t p = desc.parents[i];
        lengths[i] = p < 0 ? 0.0f : dmath::distance(model[i].pos, model[uint32_t(p)].pos);
        if (!finite_transform(model[i]) || !finitef(lengths[i])) return AGES_ERR_INVALID_ARG;
    }

    AssetBuilder b(host);
    const uint32_t header_at = b.append(nullptr, sizeof(SkeletonHeader));
    SkeletonHeader h = {};
    h.bone_count = n;
    h.root_count = derive_tree(desc.parents, n, depths, start, count, children);
    h.names_size = names.size();
    h.parents = b.append_array(desc.parents, n);
    h.name_ids = b.append_array(name_ids, n);
    h.ref_local = b.append_array(local.data(), n);
    h.ref_model = b.append_array(model.data(), n);
    h.lengths = b.append_array(lengths, n);
    h.depths = b.append_array(depths, n);
    h.child_start = b.append_array(start, n);
    h.child_count = b.append_array(count, n);
    h.children = b.append_array(children, n);
    h.name_offsets = b.append_array(name_offsets, n);
    h.names = b.append_array(names.data(), names.size());
    if (b.ok()) memcpy(b.at(header_at), &h, sizeof h);
    return b.finish(AGES_ASSET_SKELETON, kSkeletonBlobVersion, out);
}

ages_result mask_open(const void* blob, uint64_t size, MaskView* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = MaskView();
    const ages_result checked = asset_check(blob, size, AGES_ASSET_MASK, kMaskBlobVersion);
    if (checked < 0) return checked;
    const MaskHeader* h = asset_array<MaskHeader>(blob, size, sizeof(ages_asset_header), 1);
    if (!h || h->bone_count == 0 || h->bone_count > AGES_ANIM_MAX_BONES) return AGES_ERR_CORRUPT_DATA;
    const float* weights = asset_array<float>(blob, size, h->weights, h->bone_count);
    if (!weights) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->bone_count; ++i)
        if (!(weights[i] >= 0.0f && weights[i] <= 1.0f)) return AGES_ERR_CORRUPT_DATA;
    out->content_hash = static_cast<const ages_asset_header*>(blob)->content_hash;
    out->skeleton_hash = h->skeleton_hash;
    out->bone_count = h->bone_count;
    out->weights = weights;
    return AGES_OK;
}

ages_result mask_encode(Host host, const SkeletonView& skeleton, const float* weights, uint32_t bone_count,
                        const ages_writer* out)
{
    if (!weights || !out || !out->write || bone_count != skeleton.bone_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < bone_count; ++i)
        if (!(weights[i] >= 0.0f && weights[i] <= 1.0f)) return AGES_ERR_INVALID_ARG;
    AssetBuilder b(host);
    const uint32_t header_at = b.append(nullptr, sizeof(MaskHeader));
    MaskHeader h = {};
    h.skeleton_hash = skeleton.content_hash;
    h.bone_count = bone_count;
    h.weights = b.append_array(weights, bone_count);
    if (b.ok()) memcpy(b.at(header_at), &h, sizeof h);
    return b.finish(AGES_ASSET_MASK, kMaskBlobVersion, out);
}

}  // namespace anim
}  // namespace ages
