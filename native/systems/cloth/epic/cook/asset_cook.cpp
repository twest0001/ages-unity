// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/ClothPhysicalMeshData.cpp, ClothLODData.cpp,
//   ClothingAsset.cpp (BuildLodTransitionData); Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/
//   ChaosClothingSimulationSkeletalMesh.cpp, ChaosClothingSimulationCloth.cpp (what a LOD hands the solver)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Builds a CLTH blob from validated LODs in internal units. Output depends only on
// the input.

#include "ages/cloth/mesh.hpp"

#include "../mesh/normals.hpp"
#include "../mesh/triangle_mesh.hpp"
#include "cook.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr Real kDegenerateAreaSq = kSmallNumber;  // |cross|^2 in cm^4

struct CookedLod {
    Topology topology;
    Array<Vec3> normals;
    Array<Real> inv_mass;
    Array<Tether> tethers;
    int32_t tether_batches[kMaxTethersPerParticle + 1] = {};
    int32_t batch_count = 0;
};

ages_result cook_lod(Host host, const AssetCookInput& in, const CookLod& lod, CookedLod& out)
{
    HostAllocator alloc = {host.api()};
    const int32_t n = int32_t(lod.positions.size());
    out.topology.init(host);
    out.normals.init(host, AGES_MEM_TEMP);
    out.inv_mass.init(host, AGES_MEM_TEMP);
    out.tethers.init(host, AGES_MEM_TEMP);

    // Zero-area and repeated-index triangles take no part.
    for (uint32_t i = 0; i + 2 < lod.indices.size(); i += 3) {
        const Tri t = {{lod.indices[i], lod.indices[i + 1], lod.indices[i + 2]}};
        if (t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[2] == t.v[0]) continue;
        const Vec3 cross = Vec3::cross(lod.positions[uint32_t(t.v[1])] - lod.positions[uint32_t(t.v[0])],
                                       lod.positions[uint32_t(t.v[2])] - lod.positions[uint32_t(t.v[0])]);
        if (!(cross.size_squared() >= kDegenerateAreaSq)) continue;
        if (!out.topology.elements.push(t)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (out.topology.elements.empty()) return AGES_CLOTH_ERR_DEGENERATE_MESH;
    if (!build_topology(host, out.topology, n)) return AGES_ERR_OUT_OF_MEMORY;
    const TriangleMeshView mesh = out.topology.view();

    if (!out.normals.resize(uint32_t(n))) return AGES_ERR_OUT_OF_MEMORY;
    compute_vertex_normals(mesh, lod.positions.data(), n, out.normals.data());
    if (lod.normals.size() == uint32_t(n)) {
        for (int32_t i = 0; i < n; ++i) {
            const Vec3 given = lod.normals[uint32_t(i)].get_safe_normal();
            if (given.size_squared() > 0) out.normals[uint32_t(i)] = given;
        }
    }

    // As in 5.9, particles under 0.1 cm of max distance are kinematic, and without
    // a max-distance map every particle is.
    const Real* max_distance = lod.map(AGES_CLOTH_MAP_MAX_DISTANCE);
    Array<uint8_t> kinematic(host, AGES_MEM_TEMP);
    if (!kinematic.resize(uint32_t(n)) || !out.inv_mass.resize(uint32_t(n))) return AGES_ERR_OUT_OF_MEMORY;
    for (int32_t i = 0; i < n; ++i) kinematic[uint32_t(i)] = !max_distance || max_distance[i] < kKinematicDistance;
    const View<const Vec3> positions = {lod.positions.data(), n};
    if (!cook_inverse_masses(host, positions, mesh.elements, in, kinematic.data(), out.inv_mass.data()))
        return AGES_ERR_OUT_OF_MEMORY;

    if (max_distance) {
        const Real* ends = lod.map(AGES_CLOTH_MAP_TETHER_ENDS_MASK);
        if (!out.tethers.resize(uint32_t(n) * uint32_t(kMaxTethersPerParticle))) return AGES_ERR_OUT_OF_MEMORY;
        const int32_t count = generate_tethers(
            alloc, positions, mesh, View<const Real>{max_distance, n}, View<const Real>{ends, ends ? n : 0}, in.geodesic,
            out.tethers.data(), int32_t(out.tethers.size()), out.tether_batches);
        if (count < 0) return AGES_ERR_OUT_OF_MEMORY;
        if (!out.tethers.resize(uint32_t(count))) return AGES_ERR_OUT_OF_MEMORY;
        while (out.batch_count < kMaxTethersPerParticle && out.tether_batches[out.batch_count] < count) ++out.batch_count;
    }
    return AGES_OK;
}

template <class T>
void add_section(BlobBuilder& blob, uint32_t tag, int32_t lod, uint32_t flags, const T* data, uint64_t count)
{
    blob.add(tag, lod, flags, uint32_t(sizeof(T)), data, count);
}

}  // namespace

ages_result cook_asset(Host host, const AssetCookInput& in, const ages_writer* out)
{
    HostAllocator alloc = {host.api()};
    CookedLod cooked[AGES_CLOTH_MAX_LODS];
    for (uint32_t l = 0; l < in.lod_count; ++l) {
        const ages_result r = cook_lod(host, in, in.lods[l], cooked[l]);
        if (r != AGES_OK) return r;
    }

    BlobBuilder blob(host);
    const uint32_t required = kSectionRequired;
    blob.add(kTagCONF, -1, required, uint32_t(sizeof(ages_cloth_config)), in.config, 1);
    add_section(blob, kTagBONE, -1, required, in.bone_name_ids, in.bone_count);
    add_section(blob, kTagIBND, -1, required, in.inverse_binds, in.bone_count);
    add_section(blob, kTagREFB, -1, required, &in.reference_bone, 1);

    // The transition embeddings index particles with 16 bits (5.9 FMeshToMeshVertData).
    const bool transitions = !(in.flags & AGES_CLOTH_COOK_NO_LOD_TRANSITIONS);
    for (uint32_t l = 0; l < in.lod_count; ++l) {
        const CookLod& lod = in.lods[l];
        const CookedLod& c = cooked[l];
        const TriangleMeshView mesh = c.topology.view();
        const uint32_t n = lod.positions.size();
        const int32_t li = int32_t(l);
        add_section(blob, kTagPOSN, li, required, lod.positions.data(), n);
        add_section(blob, kTagNORM, li, required, c.normals.data(), n);
        add_section(blob, kTagTRIS, li, required, mesh.elements.data, uint64_t(mesh.elements.count));
        add_section(blob, kTagINFL, li, required, lod.influences.data(), n);
        add_section(blob, kTagINVM, li, required, c.inv_mass.data(), n);
        add_section(blob, kTagEDGE, li, 0, mesh.edges.data, uint64_t(mesh.edges.count));
        add_section(blob, kTagBEND, li, 0, mesh.bending_elements.data, uint64_t(mesh.bending_elements.count));
        add_section(blob, kTagXBND, li, 0, mesh.crossing_edges.data, uint64_t(mesh.crossing_edges.count));
        add_section(blob, kTagPTRO, li, 0, mesh.point_to_triangle_offsets.data,
                    uint64_t(mesh.point_to_triangle_offsets.count));
        add_section(blob, kTagPTRI, li, 0, mesh.point_to_triangle.data, uint64_t(mesh.point_to_triangle.count));
        add_section(blob, kTagTETH, li, 0, c.tethers.data(), c.tethers.size());
        add_section(blob, kTagTETB, li, 0, c.tether_batches, c.batch_count ? uint64_t(c.batch_count) + 1 : 0);
        add_section(blob, kTagMAPS, li, 0, lod.maps.data(), lod.maps.size());
        add_section(blob, kTagMAPT, li, 0, lod.map_targets.data(), lod.map_targets.size());
        add_section(blob, kTagSELF, li, 0, lod.self_vertices.data(), lod.self_vertices.size());

        if (!transitions || n > 0x10000) continue;
        const View<const Vec3> from_positions = {lod.positions.data(), int32_t(n)};
        const View<const Vec3> from_normals = {c.normals.data(), int32_t(n)};
        for (int direction = 0; direction < 2; ++direction) {  // LODU: to l - 1, LODD: to l + 1
            const int32_t other = li + (direction ? 1 : -1);
            if (other < 0 || other >= int32_t(in.lod_count) || in.lods[other].positions.size() > 0x10000) continue;
            Array<MeshToMeshVertData> map(host, AGES_MEM_TEMP);
            const View<const Vec3> to_positions = {in.lods[other].positions.data(),
                                                   int32_t(in.lods[other].positions.size())};
            if (!cook_lod_transition(alloc, from_positions, from_normals, to_positions, cooked[other].topology.view(), map))
                return AGES_ERR_OUT_OF_MEMORY;
            add_section(blob, direction ? kTagLODD : kTagLODU, li, 0, map.data(), map.size());
        }
    }
    return blob.finish(AGES_CLOTH_BLOB_ASSET, in.lod_count, 0, false, out);
}

}  // namespace cloth
}  // namespace ages
