// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// asset_view.hpp - layout of the cooked blobs (CLTH asset, CRBD render binding) and
// the read-only views over them (docs/systems/cloth/DESIGN.md section 4.2). Our own
// code; lead-owned contract. Track C writes blobs (asset_cook, binding_cook) and
// owns validate_*; Track A reads only through these views.
//
// Blob rules (both kinds):
//  - little-endian, every section 16-byte aligned, offsets from the blob start;
//  - header, then a section table sorted by (lod, tag), then section payloads;
//  - payload element types are the POD types named per tag below, nothing else;
//  - validate_* checks every offset, size, count, index range and float
//    finiteness before a blob is used (blobs are untrusted after a hot swap or
//    when read from disk); views never re-check.
//  - a reader skips unknown tags without AGES_CLOTH_SECTION_REQUIRED, and rejects
//    the blob on an unknown required tag (like the state-blob chunk rule).
#ifndef AGES_CLOTH_ASSET_VIEW_HPP
#define AGES_CLOTH_ASSET_VIEW_HPP

#include "ages/ages_cloth.h"
#include "ages/cloth/mesh.hpp"

namespace ages {
namespace cloth {

constexpr uint32_t kBlobVersion = 1;
constexpr uint32_t kSectionRequired = 0x80000000u;   // in Section::flags

struct BlobHeader {             // 32 bytes
    uint32_t kind;              // AGES_CLOTH_BLOB_ASSET / AGES_CLOTH_BLOB_BINDING
    uint32_t version;           // kBlobVersion
    uint64_t size;              // whole blob, bytes
    uint32_t section_count;
    uint32_t lod_count;
    uint64_t content_hash;      // FNV-1a 64 over the bytes after the header (binding checks it against the asset)
};
static_assert(sizeof(BlobHeader) == 32, "BlobHeader");

struct Section {                // 32 bytes
    uint32_t tag;               // AGES_FOURCC
    uint32_t flags;             // kSectionRequired
    int32_t lod;                // -1 = whole asset
    uint32_t stride;            // element size, bytes (checked against the tag's type)
    uint64_t offset;
    uint64_t count;             // elements
};
static_assert(sizeof(Section) == 32, "Section");

// CLTH sections (per LOD unless marked "asset"):
//   CONF asset  ages_cloth_config (cooked copy; instances may override)       required
//   REFB asset  uint32_t reference bone                                        required
//   BONE asset  uint32_t bone name ids (ages_name_id), asset bone order        required
//   IBND asset  RigidTransform3 inverse bind pose per bone (internal cm)       required
//   POSN        Vec3 sim reference positions (internal cm, component space)   required
//   NORM        Vec3 sim reference normals                                     required
//   TRIS        Tri                                                            required
//   INFL        BoneInfluence                                                  required
//   INVM        Real inverse mass (0 = kinematic), from the config mass mode   required
//   EDGE        int32_t pairs (TriangleMeshView::edges)
//   BEND        int32_t quads (bending_elements); XBND crossing edge pairs
//   PTRO/PTRI   int32_t point-to-triangle CSR                                  required (validate_asset)
//   COLR        int32_t colour offsets per constraint kind (not written: Track A colours at instance creation)
//   TETH        Tether, sorted by batch; TETB int32_t batch offsets
//   MAPS        Real weight maps: count = particle_count * map_count, map-major;
//   MAPT        uint32_t weight-map targets, in MAPS order (AGES_CLOTH_MAP_*)
//   SELF        int32_t self-collision vertex subset (empty = all)
//   LODT        MeshToMeshVertData LOD transitions, one entry per particle of this LOD:
//               LODU reads LOD lod-1, LODD reads LOD lod+1
// CRBD sections (per LOD):
//   RMAP        MeshToMeshVertData (influence_count per render vertex)         required
//   RINF        uint32_t {render_vertex_count, influence_count}                required
//   RPOS RNRM   Vec3 render vertices; RTAN Vec4; RINL BoneInfluence (present
//               when the binding was cooked with influences)
//   BHSH        uint64_t FNV-1a 64 of the whole blob with this payload zeroed
//   RMAP padding: bit 0 = tangent w is -1, bit 1 = cooked without tangents

struct LodView {
    View<const Vec3> positions;
    View<const Vec3> normals;
    View<const BoneInfluence> influences;
    View<const Real> inv_mass;
    TriangleMeshView mesh;
    View<const int32_t> color_offsets;
    View<const Tether> tethers;
    View<const int32_t> tether_batch_offsets;
    View<const Real> maps;
    View<const uint32_t> map_targets;
    View<const int32_t> self_collision_vertices;
    View<const MeshToMeshVertData> lod_up;
    View<const MeshToMeshVertData> lod_down;
    int32_t particle_count;
    int32_t kinematic_count;

    // Weight map for a target, or an empty view (the constraint then uses its scalar).
    View<const Real> map(uint32_t target) const;
};

struct AssetView {
    const BlobHeader* header;
    const void* config;                 // ages_cloth_config
    View<const uint32_t> bone_names;
    View<const RigidTransform3> inverse_bind_poses;
    uint32_t reference_bone;
    int32_t lod_count;
    LodView lods[AGES_CLOTH_MAX_LODS];
};

struct BindingView {
    const BlobHeader* header;
    uint64_t asset_hash;                // must equal the instance asset's content_hash
    struct Lod {
        View<const MeshToMeshVertData> mapping;
        int32_t render_vertex_count;
        int32_t influence_count;
    } lods[AGES_CLOTH_MAX_LODS];
    int32_t lod_count;
    int32_t _pad0;
};

// Track C. Return AGES_OK, AGES_ERR_INVALID_ARGUMENT (malformed) or
// AGES_CLOTH_ERR_ASSET_MISMATCH (binding cooked for another asset).
ages_result validate_asset(const void* blob, uint64_t size, AssetView* out);
ages_result validate_binding(const void* blob, uint64_t size, const AssetView& asset, BindingView* out);

// Host allocator wrapper used by cook code (mesh.hpp declares it).
struct HostAllocator {
    const ages_host_api* host;
    void* alloc(uint64_t size, uint64_t align) const;
    void free(void* p) const;
};

}  // namespace cloth
}  // namespace ages

#endif  // AGES_CLOTH_ASSET_VIEW_HPP
