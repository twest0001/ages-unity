// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Blob writing and the validation of untrusted blobs (asset.hpp).
#include "asset.hpp"

#include <string.h>

namespace ages {
namespace flesh {
namespace {

uint64_t fnv64(const uint8_t* p, uint64_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (uint64_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

uint64_t align8(uint64_t n) { return (n + 7u) & ~uint64_t(7u); }

template <class Header>
ages_result write_sections(Host host, Header& header, uint32_t count, const void* const* data, const uint64_t* sizes,
                           const ages_writer& out)
{
    uint64_t total = sizeof(Header);
    for (uint32_t s = 0; s < count; ++s) {
        header.offset[s] = sizes[s] ? total : 0;
        header.size[s] = sizes[s];
        total += align8(sizes[s]);
    }
    if (total > 0x7FFFFFFFu) return AGES_ERR_INVALID_ARG;
    Array<uint8_t> bytes(host, AGES_MEM_GENERAL);
    if (!bytes.resize(uint32_t(total))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t s = 0; s < count; ++s)
        if (sizes[s]) memcpy(bytes.data() + header.offset[s], data[s], size_t(sizes[s]));
    header.total_size = total;
    header.content_hash = fnv64(bytes.data() + sizeof(Header), total - sizeof(Header));
    memcpy(bytes.data(), &header, sizeof(Header));
    return out.write(out.user, bytes.data(), total);
}

// Header checks shared by both blob kinds; fills `section`.
template <class Header>
ages_result open_blob(const void* blob, uint64_t size, uint32_t magic, uint32_t count, const Header** out,
                      const void** section)
{
    if (!blob || size < sizeof(Header) || (reinterpret_cast<uintptr_t>(blob) & 7u)) return AGES_ERR_CORRUPT_DATA;
    const Header* h = static_cast<const Header*>(blob);
    if (h->magic != magic) return AGES_ERR_CORRUPT_DATA;
    if (h->version != kBlobVersion) return AGES_ERR_VERSION;
    if (h->total_size != size) return AGES_ERR_CORRUPT_DATA;
    const uint8_t* bytes = static_cast<const uint8_t*>(blob);
    if (fnv64(bytes + sizeof(Header), size - sizeof(Header)) != h->content_hash) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t s = 0; s < count; ++s) {
        section[s] = nullptr;
        if (!h->size[s]) continue;
        if (h->offset[s] < sizeof(Header) || (h->offset[s] & 7u) || h->offset[s] > size || h->size[s] > size - h->offset[s])
            return AGES_ERR_CORRUPT_DATA;
        section[s] = bytes + h->offset[s];
    }
    *out = h;
    return AGES_OK;
}

bool finite_floats(const void* data, uint64_t bytes)
{
    const float* f = static_cast<const float*>(data);
    for (uint64_t i = 0; i < bytes / 4u; ++i)
        if (!(f[i] - f[i] == 0.0f)) return false;
    return true;
}

bool below(const uint32_t* v, uint64_t count, uint32_t limit)
{
    for (uint64_t i = 0; i < count; ++i)
        if (v[i] >= limit) return false;
    return true;
}

} // namespace

ages_result write_blob(Host host, AssetHeader header, const void* const* data, const uint64_t* sizes,
                       const ages_writer& out)
{
    return write_sections(host, header, kAssetSections, data, sizes, out);
}

ages_result write_blob(Host host, BindingHeader header, const void* const* data, const uint64_t* sizes,
                       const ages_writer& out)
{
    return write_sections(host, header, kBindingSections, data, sizes, out);
}

ages_result parse_asset(const void* blob, uint64_t size, AssetView* out)
{
    const ages_result opened =
        open_blob(blob, size, AGES_FLESH_BLOB_ASSET, kAssetSections, &out->header, out->section);
    if (opened != AGES_OK) return opened;
    const AssetHeader& h = *out->header;
    const uint32_t n = h.vertex_count, nt = h.tet_count;
    if (!n || n > AGES_FLESH_MAX_VERTICES || !nt || nt > AGES_FLESH_MAX_TETS || h.bone_count > AGES_FLESH_MAX_BONES ||
        h.muscle_count > AGES_FLESH_MAX_MUSCLES || !h.color_count || h.color_count > nt ||
        h.attachment_count > n * 4u || h.volume_link_count > n * 4u || h.muscle_vert_count > n * 8u)
        return AGES_ERR_CORRUPT_DATA;
    if (!(h.poisson_ratio >= 0.0f && h.poisson_ratio < 0.5f) || !(h.density > 0.0f)) return AGES_ERR_CORRUPT_DATA;

    const bool muscles = h.muscle_count != 0;
    const uint64_t expected[kAssetSections] = {
        uint64_t(n) * sizeof(ages_vec3), uint64_t(n) * 4u,
        h.bone_count ? uint64_t(n) * sizeof(ages_flesh_influence) : 0u, uint64_t(nt) * 16u,
        uint64_t(h.color_count + 1u) * 4u, uint64_t(nt) * 4u, uint64_t(nt) * 4u,
        muscles ? uint64_t(nt) * 4u : 0u, muscles ? uint64_t(nt) * sizeof(Mat3) : 0u,
        uint64_t(h.bone_count) * 4u, uint64_t(h.bone_count) * sizeof(ages_transform),
        uint64_t(h.attachment_count) * sizeof(ages_flesh_attachment),
        uint64_t(h.volume_link_count) * sizeof(ages_flesh_volume_link),
        uint64_t(h.muscle_count) * sizeof(MuscleRecord), uint64_t(h.muscle_vert_count) * 4u};
    for (uint32_t s = 0; s < kAssetSections; ++s)
        if (h.size[s] != expected[s]) return AGES_ERR_CORRUPT_DATA;

    const AssetSection floats[] = {kRest, kInvMass, kYoung, kAlphaJ, kFibers};
    for (AssetSection s : floats)
        if (!finite_floats(out->section[s], h.size[s])) return AGES_ERR_CORRUPT_DATA;
    const float* inv_mass = static_cast<const float*>(out->section[kInvMass]);
    for (uint32_t i = 0; i < n; ++i)
        if (inv_mass[i] < 0.0f) return AGES_ERR_CORRUPT_DATA;
    const float* young = static_cast<const float*>(out->section[kYoung]);
    for (uint32_t t = 0; t < nt; ++t)
        if (!(young[t] > 0.0f)) return AGES_ERR_CORRUPT_DATA;

    const uint32_t* tets = static_cast<const uint32_t*>(out->section[kTets]);
    if (!below(tets, uint64_t(nt) * 4u, n)) return AGES_ERR_CORRUPT_DATA;
    const uint32_t* start = static_cast<const uint32_t*>(out->section[kColorStart]);
    if (start[0] != 0 || start[h.color_count] != nt) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t c = 0; c < h.color_count; ++c) {
        if (start[c + 1] < start[c] || start[c + 1] > nt) return AGES_ERR_CORRUPT_DATA;
        // Parallel batches write their vertices: two tets of a colour must not share one.
        uint32_t used[AGES_FLESH_MAX_VERTICES / 32u];
        memset(used, 0, size_t((n + 31u) / 32u) * 4u);
        for (uint32_t t = start[c]; t < start[c + 1]; ++t)
            for (uint32_t k = 0; k < 4; ++k) {
                const uint32_t v = tets[t * 4u + k];
                if (inv_mass[v] == 0.0f) continue;
                if (used[v >> 5] & (1u << (v & 31u))) return AGES_ERR_CORRUPT_DATA;
                used[v >> 5] |= 1u << (v & 31u);
            }
    }

    if (h.bone_count) {
        const auto* influences = static_cast<const ages_flesh_influence*>(out->section[kInfluences]);
        for (uint32_t i = 0; i < n; ++i)
            for (uint32_t k = 0; k < 4; ++k) {
                const float w = influences[i].weights[k];
                if (!(w >= 0.0f && w <= 1.001f) || influences[i].bones[k] >= h.bone_count) return AGES_ERR_CORRUPT_DATA;
            }
        const auto* bind = static_cast<const ages_transform*>(out->section[kBindPose]);
        for (uint32_t b = 0; b < h.bone_count; ++b)
            if (!finite_floats(&bind[b].rot, 16) || !finite_floats(&bind[b].pos, 12) || !finite_floats(&bind[b].scale, 12))
                return AGES_ERR_CORRUPT_DATA;
    }
    if (muscles) {
        const uint32_t* tet_muscle = static_cast<const uint32_t*>(out->section[kTetMuscle]);
        for (uint32_t t = 0; t < nt; ++t)
            if (tet_muscle[t] != AGES_FLESH_INDEX_NONE && tet_muscle[t] >= h.muscle_count) return AGES_ERR_CORRUPT_DATA;
        const auto* records = static_cast<const MuscleRecord*>(out->section[kMuscles]);
        for (uint32_t m = 0; m < h.muscle_count; ++m) {
            const MuscleRecord& r = records[m];
            if (uint64_t(r.first_vert) + r.origin_count + r.insertion_count > h.muscle_vert_count ||
                !finite_floats(&r.fiber_length_ratio_at_max, 5u * 4u))
                return AGES_ERR_CORRUPT_DATA;
        }
    }
    if (!below(static_cast<const uint32_t*>(out->section[kMuscleVerts]), h.muscle_vert_count, n))
        return AGES_ERR_CORRUPT_DATA;
    const auto* attachments = static_cast<const ages_flesh_attachment*>(out->section[kAttachments]);
    for (uint32_t i = 0; i < h.attachment_count; ++i)
        if (attachments[i].vertex >= n || attachments[i].bone >= h.bone_count ||
            !finite_floats(&attachments[i].stiffness, 8))
            return AGES_ERR_CORRUPT_DATA;
    const auto* links = static_cast<const ages_flesh_volume_link*>(out->section[kVolumeLinks]);
    for (uint32_t i = 0; i < h.volume_link_count; ++i)
        for (uint32_t k = 0; k < 4; ++k)
            if (links[i].vertices[k] >= n || !finite_floats(&links[i].stiffness, 4)) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

ages_result parse_binding(const void* blob, uint64_t size, BindingView* out)
{
    const ages_result opened =
        open_blob(blob, size, AGES_FLESH_BLOB_BINDING, kBindingSections, &out->header, out->section);
    if (opened != AGES_OK) return opened;
    const BindingHeader& h = *out->header;
    const uint32_t n = h.render_count;
    if (!n || n > AGES_FLESH_MAX_RENDER_VERTICES || !h.vertex_count || h.vertex_count > AGES_FLESH_MAX_VERTICES)
        return AGES_ERR_CORRUPT_DATA;
    const uint64_t expected[kBindingSections] = {uint64_t(n) * 16u, uint64_t(n) * 16u, uint64_t(n) * 12u,
                                                 uint64_t(n) * 12u, h.size[kTangents] ? uint64_t(n) * 16u : 0u};
    for (uint32_t s = 0; s < kBindingSections; ++s)
        if (h.size[s] != expected[s]) return AGES_ERR_CORRUPT_DATA;
    if (!below(static_cast<const uint32_t*>(out->section[kParents]), uint64_t(n) * 4u, h.vertex_count))
        return AGES_ERR_CORRUPT_DATA;
    const BindingSection floats[] = {kWeights, kOffsets, kNormals, kTangents};
    for (BindingSection s : floats)
        if (!finite_floats(out->section[s], h.size[s])) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

} // namespace flesh
} // namespace ages
