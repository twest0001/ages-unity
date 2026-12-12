// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/ClothingSystemRuntimeCommon/Public/ClothPhysicalMeshData.h, ClothLODData.h,
//   ClothTetherData.h, Utils/ClothingMeshUtils.h; Engine/Source/Runtime/ClothingSystemRuntimeInterface/Public/
//   ClothVertBoneData.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Cook inputs (already validated and in internal units, filled by src/cook_api.cpp),
// the blob section tags, and the blob builder.
#ifndef AGES_CLOTH_COOK_HPP
#define AGES_CLOTH_COOK_HPP

#include "ages/ages_plugin.h"
#include "ages/cloth/mesh.hpp"
#include "ages/core/array.hpp"
#include "ages/epic/ages_cloth_config.h"

#include "asset_view.hpp"

namespace ages {
namespace cloth {

constexpr Real kKinematicDistance = 0.1f;  // cm (5.9 KinematicDistanceThreshold)

// CLTH sections (asset_view.hpp). REFB: uint32 reference bone (asset section).
constexpr uint32_t kTagCONF = AGES_FOURCC('C', 'O', 'N', 'F');
constexpr uint32_t kTagBONE = AGES_FOURCC('B', 'O', 'N', 'E');
constexpr uint32_t kTagIBND = AGES_FOURCC('I', 'B', 'N', 'D');
constexpr uint32_t kTagREFB = AGES_FOURCC('R', 'E', 'F', 'B');
constexpr uint32_t kTagPOSN = AGES_FOURCC('P', 'O', 'S', 'N');
constexpr uint32_t kTagNORM = AGES_FOURCC('N', 'O', 'R', 'M');
constexpr uint32_t kTagTRIS = AGES_FOURCC('T', 'R', 'I', 'S');
constexpr uint32_t kTagINFL = AGES_FOURCC('I', 'N', 'F', 'L');
constexpr uint32_t kTagINVM = AGES_FOURCC('I', 'N', 'V', 'M');
constexpr uint32_t kTagEDGE = AGES_FOURCC('E', 'D', 'G', 'E');
constexpr uint32_t kTagBEND = AGES_FOURCC('B', 'E', 'N', 'D');
constexpr uint32_t kTagXBND = AGES_FOURCC('X', 'B', 'N', 'D');
constexpr uint32_t kTagPTRO = AGES_FOURCC('P', 'T', 'R', 'O');
constexpr uint32_t kTagPTRI = AGES_FOURCC('P', 'T', 'R', 'I');
constexpr uint32_t kTagCOLR = AGES_FOURCC('C', 'O', 'L', 'R');  // reserved: colouring happens at instance creation
constexpr uint32_t kTagTETH = AGES_FOURCC('T', 'E', 'T', 'H');
constexpr uint32_t kTagTETB = AGES_FOURCC('T', 'E', 'T', 'B');
constexpr uint32_t kTagMAPS = AGES_FOURCC('M', 'A', 'P', 'S');
constexpr uint32_t kTagMAPT = AGES_FOURCC('M', 'A', 'P', 'T');
constexpr uint32_t kTagSELF = AGES_FOURCC('S', 'E', 'L', 'F');
constexpr uint32_t kTagLODU = AGES_FOURCC('L', 'O', 'D', 'U');
constexpr uint32_t kTagLODD = AGES_FOURCC('L', 'O', 'D', 'D');
// CRBD sections. RPOS/RNRM/RTAN/RINL: the render vertices, for those blended with
// their skinned position. BHSH: uint64 hash of the whole blob with this payload zeroed.
constexpr uint32_t kTagRINF = AGES_FOURCC('R', 'I', 'N', 'F');
constexpr uint32_t kTagRMAP = AGES_FOURCC('R', 'M', 'A', 'P');
constexpr uint32_t kTagRPOS = AGES_FOURCC('R', 'P', 'O', 'S');
constexpr uint32_t kTagRNRM = AGES_FOURCC('R', 'N', 'R', 'M');
constexpr uint32_t kTagRTAN = AGES_FOURCC('R', 'T', 'A', 'N');
constexpr uint32_t kTagRINL = AGES_FOURCC('R', 'I', 'N', 'L');
constexpr uint32_t kTagBHSH = AGES_FOURCC('B', 'H', 'S', 'H');

constexpr uint64_t kFnvSeed = 0xcbf29ce484222325ull;
uint64_t fnv1a64(const void* data, uint64_t size, uint64_t seed = kFnvSeed);

// Collects sections, then writes header, table (sorted by lod, tag) and 16-byte
// aligned payloads in one write. Defined in src/blob_validate.cpp.
class BlobBuilder {
public:
    explicit BlobBuilder(Host host);
    // Copies `count` elements of `stride` bytes. Errors are sticky (finish reports them).
    void add(uint32_t tag, int32_t lod, uint32_t flags, uint32_t stride, const void* data, uint64_t count);
    // `fixed_hash` 0: content_hash = hash of the bytes after the header; otherwise it
    // is stored as given. `integrity` appends a BHSH section.
    ages_result finish(uint32_t kind, uint32_t lod_count, uint64_t fixed_hash, bool integrity, const ages_writer* out);

private:
    struct Entry {
        Section section;
        uint64_t data_at;  // into data_
    };
    Host host_;
    Array<Entry> entries_;
    Array<uint8_t> data_;
    bool failed_ = false;
};

// One validated sim LOD in internal units. Empty arrays mean "not given".
struct CookLod {
    Array<Vec3> positions;
    Array<Vec3> normals;            // unit, or empty: computed from the triangles
    Array<int32_t> indices;         // 3 per triangle, in range
    Array<BoneInfluence> influences;
    Array<uint32_t> map_targets;    // ascending, unique
    Array<Real> maps;               // map-major, positions.size() per target
    Array<int32_t> self_vertices;   // ascending, unique

    void init(Host host);
    const Real* map(uint32_t target) const;  // null when absent
};

struct AssetCookInput {
    uint32_t flags = 0;                        // AGES_CLOTH_COOK_*
    const uint32_t* bone_name_ids = nullptr;
    uint32_t bone_count = 0;
    uint32_t reference_bone = 0;
    const RigidTransform3* inverse_binds = nullptr;
    const void* config = nullptr;              // sizeof(ages_cloth_config) bytes, host units
    int32_t mass_mode = 0;
    uint32_t geodesic = 1;
    Real uniform_mass = 0;
    Real total_mass = 0;
    Real density = 0;                          // kg/cm^2
    Real min_mass = 0;
    uint32_t lod_count = 0;
    CookLod lods[AGES_CLOTH_MAX_LODS];
};

struct BindingCookInput {
    uint32_t lod = 0;
    uint32_t flags = 0;                        // AGES_CLOTH_BIND_*
    View<const Vec3> positions;
    View<const Vec3> normals;
    View<const Vec4> tangents;                 // empty = no tangent output
    View<const BoneInfluence> influences;      // empty = every vertex fully simulated
    Real kernel_max_distance = 0;              // cm
};

ages_result cook_asset(Host host, const AssetCookInput& in, const ages_writer* out);
ages_result cook_binding(Host host, const AssetView& asset, const BindingCookInput& in, const ages_writer* out);

// Inverse masses from the 5.9 mass mode: kinematic where kinematic[i], mesh area
// from `positions`. False on allocation failure.
bool cook_inverse_masses(Host host, View<const Vec3> positions, View<const Tri> triangles, const AssetCookInput& in,
                         const uint8_t* kinematic, Real* out_inv_mass);

// 5.9 BuildLodTransitionData for one direction: `from` particles embedded in the
// `to` LOD's triangles (single influence). False on failure.
bool cook_lod_transition(HostAllocator& alloc, View<const Vec3> from_positions, View<const Vec3> from_normals,
                         View<const Vec3> to_positions, const TriangleMeshView& to_mesh,
                         Array<MeshToMeshVertData>& out);

}  // namespace cloth
}  // namespace ages

#endif
