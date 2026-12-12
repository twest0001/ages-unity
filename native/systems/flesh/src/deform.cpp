// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Embedded deformation: each render vertex follows its tet. Never allocates.
#include "internal.hpp"

#include "fmath.hpp"

namespace ages {
namespace flesh {
namespace {

ages_vec3 normalized(ages_vec3 v)
{
    const float len = fsqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (!(len > 1e-20f)) return {0.0f, 0.0f, 0.0f};
    return {v.x / len, v.y / len, v.z / len};
}

// v rotated by the inverse of the unit quaternion q.
ages_vec3 unrotate(const ages_quat& q, ages_vec3 v)
{
    const float x = -q.x, y = -q.y, z = -q.z, w = q.w;
    const ages_vec3 t{2.0f * (y * v.z - z * v.y), 2.0f * (z * v.x - x * v.z), 2.0f * (x * v.y - y * v.x)};
    return {v.x + w * t.x + (y * t.z - z * t.y), v.y + w * t.y + (z * t.x - x * t.z), v.z + w * t.z + (x * t.y - y * t.x)};
}

void store(const ages_view& view, uint64_t at, const void* value, uint32_t size)
{
    memcpy(static_cast<unsigned char*>(view.data) + at * view.stride, value, size);
}

bool holds(const ages_view& view, uint64_t offset, uint64_t count, uint32_t element)
{
    return view.data && view.stride >= element && offset <= view.count && count <= view.count - offset;
}

} // namespace

ages_result deform(const ages_space& space, const Instance& instance, const AssetEntry& asset,
                   const AssetEntry& binding, const ages_flesh_deform_frame& frame,
                   const ages_flesh_deform_item& item)
{
    const BindingHeader& header = *binding.binding.header;
    if (header.asset_hash != asset.asset.header->content_hash || header.vertex_count != instance.x.size())
        return AGES_FLESH_ERR_ASSET_MISMATCH;
    const uint32_t n = header.render_count;
    const bool want_normals = frame.normals.data != nullptr;
    const bool want_tangents = frame.tangents.data != nullptr && binding.binding.section[kTangents];
    if (!holds(frame.positions, item.vertex_offset, n, 12) ||
        (want_normals && !holds(frame.normals, item.vertex_offset, n, 12)) ||
        (want_tangents && !holds(frame.tangents, item.vertex_offset, n, 16)) ||
        (item.space != AGES_FLESH_SPACE_COMPONENT && item.space != AGES_FLESH_SPACE_WORLD))
        return AGES_ERR_INVALID_ARG;

    const auto* parents = static_cast<const uint32_t(*)[4]>(binding.binding.section[kParents]);
    const auto* weights = static_cast<const float(*)[4]>(binding.binding.section[kWeights]);
    const auto* offsets = static_cast<const ages_vec3*>(binding.binding.section[kOffsets]);
    const auto* normals = static_cast<const ages_vec3*>(binding.binding.section[kNormals]);
    const auto* tangents = static_cast<const ages_flesh_vec4*>(binding.binding.section[kTangents]);
    const ages_vec3* rest = static_cast<const ages_vec3*>(asset.asset.section[kRest]);

    const bool component = item.space == AGES_FLESH_SPACE_COMPONENT;
    const ages_transform& to_world = instance.component_to_world;
    const float to_host = 1.0f / space.meters_per_unit;
    const float scale = to_world.scale.x != 0.0f ? 1.0f / to_world.scale.x : 0.0f;

    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t* t = parents[i];
        ages_vec3 p{0.0f, 0.0f, 0.0f};
        for (uint32_t k = 0; k < 4; ++k) {
            p.x += weights[i][k] * instance.x[t[k]].x;
            p.y += weights[i][k] * instance.x[t[k]].y;
            p.z += weights[i][k] * instance.x[t[k]].z;
        }
        // F takes rest vectors (component metres) to the current world vectors.
        Mat3 inverse;
        const Mat3 f = mat3_inverse(tet_edges(rest, t), &inverse) ? mat3_mul(tet_edges(instance.x.data(), t), inverse)
                                                                  : mat3_identity();
        const ages_vec3 offset = mat3_mul_vec(f, offsets[i]);
        p = {(p.x + offset.x) * to_host, (p.y + offset.y) * to_host, (p.z + offset.z) * to_host};
        if (component) {
            const ages_vec3 local = unrotate(to_world.rot, {p.x - to_world.pos.x, p.y - to_world.pos.y, p.z - to_world.pos.z});
            p = {local.x * scale, local.y * scale, local.z * scale};
        }
        store(frame.positions, uint64_t(item.vertex_offset) + i, &p, 12);

        if (want_normals) {
            ages_vec3 normal = normalized(mat3_mul_vec(mat3_cofactor(f), normals[i]));
            if (component) normal = unrotate(to_world.rot, normal);
            store(frame.normals, uint64_t(item.vertex_offset) + i, &normal, 12);
        }
        if (want_tangents) {
            const ages_vec3 surface_normal = normalized(mat3_mul_vec(mat3_cofactor(f), normals[i]));
            ages_vec3 tangent = mat3_mul_vec(f, {tangents[i].x, tangents[i].y, tangents[i].z});
            const float along =
                tangent.x * surface_normal.x + tangent.y * surface_normal.y + tangent.z * surface_normal.z;
            tangent = normalized({tangent.x - along * surface_normal.x, tangent.y - along * surface_normal.y,
                                  tangent.z - along * surface_normal.z});
            if (component) tangent = unrotate(to_world.rot, tangent);
            const ages_flesh_vec4 out{tangent.x, tangent.y, tangent.z, tangents[i].w};
            store(frame.tangents, uint64_t(item.vertex_offset) + i, &out, 16);
        }
    }
    return AGES_OK;
}

} // namespace flesh
} // namespace ages
