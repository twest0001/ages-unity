// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CPU distance and ray queries over the committed instances. Sampling the field
// is in epic/sdf_sampling.cpp.
#include <string.h>

#include "sdf_core.hpp"

namespace ages::sdf {
namespace {

constexpr uint32_t kMaxSteps = 256;

struct Local {
    ages_sdf_epic_field field;
    float extent[3];  // volume-space half extent
    float scale[3];   // volume-to-world scale per axis
};

// The point in the instance's volume space.
void to_volume(const Scene& s, const Instance& inst, const float p[3], Local& local, float volume[3])
{
    const Mesh& mesh = (*s.mesh_slots)[inst.mesh];
    const ages_sdf_asset_header& h = *mesh.header;
    const ages_transform& t = inst.desc.transform;
    const ages_vec3 rel = dmath::sub(ages_vec3{p[0], p[1], p[2]}, t.pos);
    const ages_vec3 r = dmath::quat_rotate(dmath::quat_conjugate(t.rot), rel);
    const float rotated[3] = {r.x, r.y, r.z};
    const float scale[3] = {t.scale.x, t.scale.y, t.scale.z};
    local.field = asset_field(mesh, 0);
    for (int a = 0; a < 3; ++a) {
        const float centre = (h.bounds_min[a] + h.bounds_max[a]) * 0.5f;
        volume[a] = (rotated[a] / scale[a] - centre) * h.local_to_volume_scale;
        local.extent[a] = (h.bounds_max[a] - h.bounds_min[a]) * 0.5f * h.local_to_volume_scale;
        local.scale[a] = __builtin_fabsf(scale[a]) / h.local_to_volume_scale;
    }
}

float item_distance(const Scene& s, const Instance& inst, const float p[3], float max_distance)
{
    Local local;
    float volume[3];
    to_volume(s, inst, p, local, volume);
    return ages_sdf_epic_object_distance(&local.field, volume, local.extent, local.scale, max_distance);
}

// World size of one mip-0 voxel along the instance's smallest axis.
float item_voxel(const Scene& s, const Instance& inst)
{
    Local local;
    float volume[3];
    const float p[3] = {inst.desc.transform.pos.x, inst.desc.transform.pos.y, inst.desc.transform.pos.z};
    to_volume(s, inst, p, local, volume);
    float scale = local.scale[0];
    if (local.scale[1] < scale) scale = local.scale[1];
    if (local.scale[2] < scale) scale = local.scale[2];
    return scale / (local.field.mip->volume_to_indirection_scale[0] * float(AGES_SDF_UNIQUE_BRICK_SIZE));
}

// Minimum over instances; `nearest` is null when nothing is nearer than max_distance.
float scene_distance(const Scene& s, const float p[3], float max_distance, const TreeItem** nearest)
{
    *nearest = nullptr;
    float best = max_distance;
    const InstanceTree* tree = s.tree;
    if (!tree || tree->nodes.empty()) return best;
    uint32_t stack[64];
    uint32_t top = 0;
    stack[top++] = 0;
    while (top) {
        const TreeNode& node = tree->nodes[stack[--top]];
        const float box_sq = box_distance_sq(node.box, p);
        if (box_sq > 0.0f && (best <= 0.0f || box_sq >= best * best)) continue;
        if (!node.count) {
            if (top + 2 <= 64) {
                stack[top++] = node.first;
                stack[top++] = node.first + 1;
            }
            continue;
        }
        for (uint32_t i = node.first; i < node.first + node.count; ++i) {
            const TreeItem& item = tree->items[i];
            // Destroyed since the commit: its mesh may be gone.
            if (!s.instances.valid(item.id)) continue;
            const float d = item_distance(s, item.instance, p, best);
            if (d < best) {
                best = d;
                *nearest = &item;
            }
        }
    }
    return best;
}

void gradient(const Scene& s, const Instance& inst, const float p[3], float out[3])
{
    const float eps = 0.5f * item_voxel(s, inst);
    float g[3];
    for (int a = 0; a < 3; ++a) {
        float hi[3] = {p[0], p[1], p[2]}, lo[3] = {p[0], p[1], p[2]};
        hi[a] += eps;
        lo[a] -= eps;
        g[a] = item_distance(s, inst, hi, 3.4e38f) - item_distance(s, inst, lo, 3.4e38f);
    }
    const ages_vec3 n = dmath::normalize(ages_vec3{g[0], g[1], g[2]});
    out[0] = n.x;
    out[1] = n.y;
    out[2] = n.z;
}

}  // namespace

float instance_distance(const Scene& s, uint32_t instance_index, const float world_point[3], float max_distance)
{
    if (s.instances.id_of_index(instance_index) == AGES_NULL_ID) return max_distance;
    return item_distance(s, s.instance_slots[instance_index], world_point, max_distance);
}

ages_result AGES_CALL query_distance(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_vec3* points,
                                     float max_distance, ages_sdf_distance_result* out, uint32_t first, uint32_t count)
{
    const Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (count && (!points || !out)) return AGES_ERR_INVALID_ARG;
    if (!finite(max_distance) || !(max_distance > 0.0f) || count > UINT32_MAX - first) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = first; i < first + count; ++i) {
        ages_sdf_distance_result& r = out[i];
        memset(&r, 0, sizeof(r));
        r.distance = max_distance;
        const float p[3] = {points[i].x, points[i].y, points[i].z};
        if (!finite(p[0]) || !finite(p[1]) || !finite(p[2])) continue;
        const TreeItem* nearest = nullptr;
        r.distance = scene_distance(*s, p, max_distance, &nearest);
        if (!nearest) continue;
        r.instance.id = nearest->id;
        gradient(*s, nearest->instance, p, r.gradient);
    }
    return AGES_OK;
}

ages_result AGES_CALL query_rays(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_ray* rays,
                                 ages_sdf_ray_hit* out, uint32_t first, uint32_t count)
{
    const Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (count && (!rays || !out)) return AGES_ERR_INVALID_ARG;
    if (count > UINT32_MAX - first) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = first; i < first + count; ++i) {
        const ages_sdf_ray& ray = rays[i];
        ages_sdf_ray_hit& hit = out[i];
        memset(&hit, 0, sizeof(hit));
        hit.t = ray.max_t;
        const ages_vec3 dir = dmath::normalize(ages_vec3{ray.direction[0], ray.direction[1], ray.direction[2]});
        if (!finite(ray.max_t) || !(ray.max_t > 0.0f) || !finite(ray.radius) || ray.radius < 0.0f ||
            !finite(ray.origin[0]) || !finite(ray.origin[1]) || !finite(ray.origin[2]) || !(dmath::length_sq(dir) > 0.5f))
            continue;
        float t = 0.0f;
        for (uint32_t step = 0; step < kMaxSteps && t <= ray.max_t; ++step) {
            hit.steps = step + 1;
            const float p[3] = {ray.origin[0] + dir.x * t, ray.origin[1] + dir.y * t, ray.origin[2] + dir.z * t};
            const float search = (ray.max_t - t) + ray.radius;
            const TreeItem* nearest = nullptr;
            const float d = scene_distance(*s, p, search > 0.0f ? search : ray.radius, &nearest);
            if (!nearest) break;
            const float voxel = item_voxel(*s, nearest->instance);
            const float threshold = 0.1f * voxel;
            const float free_distance = d - ray.radius;
            if (free_distance <= threshold) {
                hit.hit = 1;
                hit.t = t;
                hit.instance.id = nearest->id;
                gradient(*s, nearest->instance, p, hit.normal);
                break;
            }
            // Step floor of half a voxel, so grazing rays do not use up the steps.
            t += free_distance > 0.5f * voxel ? free_distance : 0.5f * voxel;
        }
    }
    return AGES_OK;
}

}  // namespace ages::sdf
