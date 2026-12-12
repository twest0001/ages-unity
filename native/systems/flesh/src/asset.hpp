// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooked blob layouts (little-endian, no pointers) and the parsed views. Written by
// cooking (track B), read by the solver (A), deform (B) and the API (C).
// Sections start on 8-byte offsets from the blob start, in the order of the enum.
#ifndef AGES_FLESH_ASSET_HPP
#define AGES_FLESH_ASSET_HPP

#include "ages/ages_flesh.h"
#include "ages/core/array.hpp"
#include "ages/core/host.hpp"
#include "ages/flesh/solver.hpp"

namespace ages {
namespace flesh {

constexpr uint32_t kBlobVersion = 1u;

enum AssetSection {
    kRest,         // ages_vec3[vertex_count], metres, component space
    kInvMass,      // float[vertex_count], 1/kg; 0 = kinematic
    kInfluences,   // ages_flesh_influence[vertex_count], or empty when bone_count == 0
    kTets,         // uint32_t[4][tet_count], colour order, positive volume
    kColorStart,   // uint32_t[color_count + 1]
    kYoung,        // float[tet_count], Pa
    kAlphaJ,       // float[tet_count]
    kTetMuscle,    // uint32_t[tet_count], or empty
    kFibers,       // Mat3[tet_count] (identity outside muscles), or empty
    kBoneNames,    // uint32_t[bone_count]
    kBindPose,     // ages_transform[bone_count], component space, positions in metres
    kAttachments,  // ages_flesh_attachment[attachment_count]
    kVolumeLinks,  // ages_flesh_volume_link[volume_link_count]
    kMuscles,      // MuscleRecord[muscle_count]
    kMuscleVerts,  // uint32_t[muscle_vert_count]: origin then insertion vertices per muscle
    kAssetSections
};

struct MuscleRecord {
    uint32_t name_id;
    float fiber_length_ratio_at_max;
    float length_ratio_threshold;
    float contraction_volume_scale;
    float inflation_volume_scale;
    float rest_length;       // origin centroid to insertion centroid, metres
    uint32_t first_vert;     // into kMuscleVerts
    uint32_t origin_count;
    uint32_t insertion_count;
    uint32_t _pad0;
};

struct AssetHeader {
    uint32_t magic;          // AGES_FLESH_BLOB_ASSET
    uint32_t version;        // kBlobVersion
    uint64_t total_size;
    uint64_t content_hash;   // FNV-1a-64 of bytes [sizeof(AssetHeader), total_size)
    uint32_t vertex_count, tet_count, kinematic_count, muscle_count;
    uint32_t bone_count, color_count, attachment_count, volume_link_count;
    uint32_t muscle_vert_count, flags;
    float poisson_ratio, density;
    uint64_t offset[kAssetSections];
    uint64_t size[kAssetSections];
};

struct AssetView {
    const AssetHeader* header;
    const void* section[kAssetSections]; // null when empty
};

enum BindingSection {
    kParents,   // uint32_t[4][render_count]: tet vertices
    kWeights,   // float[4][render_count]: barycentric, sum 1
    kOffsets,   // ages_vec3[render_count]: rest offset from the barycentric point, metres
    kNormals,   // ages_vec3[render_count]
    kTangents,  // ages_flesh_vec4[render_count], or empty
    kBindingSections
};

struct BindingHeader {
    uint32_t magic;          // AGES_FLESH_BLOB_BINDING
    uint32_t version;
    uint64_t total_size;
    uint64_t content_hash;
    uint64_t asset_hash;     // content_hash of the asset it was cooked against
    uint32_t render_count;
    uint32_t vertex_count;   // of that asset: every parent is below it
    uint64_t offset[kBindingSections];
    uint64_t size[kBindingSections];
};

struct BindingView {
    const BindingHeader* header;
    const void* section[kBindingSections];
};

// Writes header + sections (8-byte aligned, empty sections skipped), fills offset,
// size, total_size and content_hash, and streams the blob. `Header` is AssetHeader
// or BindingHeader with every other field already set.
ages_result write_blob(Host host, AssetHeader header, const void* const* data, const uint64_t* sizes,
                       const ages_writer& out);
ages_result write_blob(Host host, BindingHeader header, const void* const* data, const uint64_t* sizes,
                       const ages_writer& out);

// Full validation of an untrusted blob: sizes, offsets, hash, every index in range,
// finite floats, colour batches disjoint. AGES_ERR_CORRUPT_DATA or AGES_ERR_VERSION.
// `blob` must be 8-byte aligned and outlive the view.
ages_result parse_asset(const void* blob, uint64_t size, AssetView* out);
ages_result parse_binding(const void* blob, uint64_t size, BindingView* out);

} // namespace flesh
} // namespace ages

#endif
