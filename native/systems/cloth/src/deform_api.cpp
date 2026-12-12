// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// deform_range (RANGE): move each item's render vertices with its instance's last
// simulated state. Vertices with a cloth weight below 1 blend with their skinned
// position. No allocation and no host calls: work goes through stack chunks, and
// each item writes only its own vertex slice.
#include <string.h>

#include "api_internal.hpp"
#include "blob_sections.hpp"
#include "epic/cook/cook.hpp"
#include "epic/cook/render_flags.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr int32_t kChunk = 64;

bool view_ok(const ages_view& v, uint64_t element, bool optional)
{
    return v.data ? v.stride >= element : optional;
}

void put(const ages_view& v, uint64_t i, const void* value, size_t size)
{
    memcpy(static_cast<uint8_t*>(v.data) + i * v.stride, value, size);
}

ages_result deform_item(ages_plugin_ctx* ctx, const ages_cloth_deform_frame& frame, const ages_cloth_deform_item& item)
{
    if ((item.space != AGES_CLOTH_SPACE_COMPONENT && item.space != AGES_CLOTH_SPACE_WORLD) || item.flags)
        return AGES_ERR_INVALID_ARG;
    DeformSource src;
    ages_result r = deform_source(ctx, item.instance, &src);
    if (r != AGES_OK) return r;
    BindingRef ref;
    r = find_binding(ctx, item.binding_id, &ref);
    if (r != AGES_OK) return r;
    if (ref.asset_id != src.asset_id || src.lod < 0 || src.lod >= ref.view->lod_count)
        return AGES_CLOTH_ERR_ASSET_MISMATCH;
    const BindingView::Lod& lod = ref.view->lods[src.lod];
    // The particle count lags the LOD from a SET_LOD command until the next step.
    if (!lod.render_vertex_count || src.particle_count != src.asset->lods[src.lod].particle_count)
        return AGES_CLOTH_ERR_ASSET_MISMATCH;

    const int32_t vertices = lod.render_vertex_count;
    const uint64_t last = uint64_t(item.vertex_offset) + uint64_t(vertices);
    const bool want_normals = frame.normals.data != nullptr;
    const bool want_tangents = frame.tangents.data != nullptr
        && !(lod.mapping[0].padding & kRenderTangentAbsent);
    if (last > frame.positions.count || (want_normals && last > frame.normals.count)
        || (want_tangents && last > frame.tangents.count))
        return AGES_ERR_BUFFER_TOO_SMALL;

    const BlobHeader* blob = ref.view->header;
    const BoneInfluence* influences = section_data<BoneInfluence>(blob, kTagRINL, src.lod);
    const Vec3* rest_positions = section_data<Vec3>(blob, kTagRPOS, src.lod);
    const Vec3* rest_normals = section_data<Vec3>(blob, kTagRNRM, src.lod);
    const Vec4* rest_tangents = section_data<Vec4>(blob, kTagRTAN, src.lod);

    const Units& units = context_units(ctx);
    const uint32_t asset_bones = uint32_t(src.asset->bone_names.count);
    SkinMatrix matrices[AGES_CLOTH_MAX_BONES];
    if (influences) {
        if (!frame.bones || uint64_t(item.bone_offset) + src.bone_count > frame.bone_total) return AGES_ERR_INVALID_ARG;
        const RigidTransform3 to_solver = src.solver_to_component.inverse();
        for (uint32_t b = 0; b < asset_bones; ++b) {
            const RigidTransform3 bone = units.transform_in(frame.bones[item.bone_offset + src.bone_map[b]]);
            matrices[b] = make_skin_matrix(src.asset->inverse_bind_poses[int32_t(b)], bone, to_solver);
        }
    }

    for (int32_t first = 0; first < vertices; first += kChunk) {
        const int32_t n = vertices - first < kChunk ? vertices - first : kChunk;
        Vec3 skinned_positions[kChunk], skinned_normals[kChunk], skinned_tangents[kChunk];
        Vec3 positions[kChunk], normals[kChunk];
        Vec4 tangents[kChunk] = {};

        // Skinning is only read where a vertex follows the animation (a skin share above 0) or before the first step;
        // a chunk that follows the simulation entirely skips the three skinning passes.
        bool needs_skin = influences && !src.has_state;
        for (int32_t i = 0; influences && !needs_skin && i < n * lod.influence_count; ++i)
            needs_skin = lod.mapping.data[size_t(first) * size_t(lod.influence_count) + size_t(i)].source_mesh_vert_indices[3] != 0;

        if (needs_skin) {
            const View<const BoneInfluence> inf = {influences + first, n};
            skin_sim_mesh(View<const Vec3>{rest_positions + first, n}, View<const Vec3>{rest_normals + first, n}, inf,
                          matrices, int32_t(asset_bones), 0, n, skinned_positions, skinned_normals);
            if (want_tangents && rest_tangents) {
                Vec3 rest[kChunk], unused[kChunk];
                for (int32_t i = 0; i < n; ++i)
                    rest[i] = Vec3(rest_tangents[first + i].x, rest_tangents[first + i].y, rest_tangents[first + i].z);
                // A tangent skins as a normal does: weighted linear part, renormalized.
                skin_sim_mesh(View<const Vec3>{rest_positions + first, n}, View<const Vec3>{rest, n}, inf, matrices,
                              int32_t(asset_bones), 0, n, unused, skinned_tangents);
            }
        }

        if (needs_skin && !src.has_state) {   // not stepped yet: the skinned render mesh
            for (int32_t i = 0; i < n; ++i) {
                positions[i] = skinned_positions[i];
                normals[i] = skinned_normals[i];
                if (want_tangents && rest_tangents) {
                    const Vec3& t = skinned_tangents[i];
                    tangents[i] = Vec4{t.x, t.y, t.z, rest_tangents[first + i].w};
                }
            }
        } else {
            WrapDeformInput in = {};
            in.mapping = View<const MeshToMeshVertData>{lod.mapping.data + size_t(first) * size_t(lod.influence_count),
                                                        n * lod.influence_count};
            in.influence_count = lod.influence_count;
            in.sim_positions = src.sim_positions;
            in.sim_normals = src.sim_normals;
            if (needs_skin) {
                in.skinned_positions = skinned_positions;
                in.skinned_normals = skinned_normals;
                in.skinned_tangents = rest_tangents ? skinned_tangents : nullptr;
            }
            wrap_deform(in, 0, n, positions, want_normals ? normals : nullptr, want_tangents ? tangents : nullptr);
        }

        const bool world = item.space == AGES_CLOTH_SPACE_WORLD;
        for (int32_t i = 0; i < n; ++i) {
            const uint64_t at = uint64_t(item.vertex_offset) + uint64_t(first + i);
            Vec3 p = src.solver_to_component.transform_position(positions[i]);
            if (world) p = src.component_to_world.transform_position(p);
            const ages_vec3 ap = units.vec_out(p);
            put(frame.positions, at, &ap, sizeof ap);
            if (want_normals) {
                Vec3 d = src.solver_to_component.transform_vector_no_scale(normals[i]);
                if (world) d = src.component_to_world.transform_vector_no_scale(d);
                const ages_vec3 an = Units::dir_out(d);
                put(frame.normals, at, &an, sizeof an);
            }
            if (want_tangents) {
                Vec3 d = src.solver_to_component.transform_vector_no_scale(
                    Vec3(tangents[i].x, tangents[i].y, tangents[i].z));
                if (world) d = src.component_to_world.transform_vector_no_scale(d);
                const ages_cloth_vec4 at4 = {d.x, d.y, d.z, tangents[i].w};
                put(frame.tangents, at, &at4, sizeof at4);
            }
        }
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL cloth_deform_range(ages_plugin_ctx* ctx, const ages_cloth_deform_frame* frame, uint32_t begin,
                                         uint32_t end, uint32_t)
{
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_CLOTH_DESC_VERSION || begin > end
        || end > frame->item_count || (begin < end && !frame->items)
        || !view_ok(frame->positions, sizeof(ages_vec3), false) || !view_ok(frame->normals, sizeof(ages_vec3), true)
        || !view_ok(frame->tangents, sizeof(ages_cloth_vec4), true))
        return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        const ages_result r = deform_item(ctx, *frame, frame->items[i]);
        if (r != AGES_OK && first == AGES_OK) first = r;
    }
    return first;
}

}  // namespace cloth
}  // namespace ages
