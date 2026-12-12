// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own XPBD constraints around the ported tet solver: soft attachments,
// four-vertex volume links and projection out of simple colliders.
#include "internal.hpp"

#include "ages/core/dmath.hpp"
#include "src/fmath.hpp"

namespace ages {
namespace flesh {

void sim_solve_attachments(Instance* instance, const AssetEntry& asset, float h, float alpha)
{
    const AssetHeader& header = *asset.asset.header;
    const auto* attachments = static_cast<const ages_flesh_attachment*>(asset.asset.section[kAttachments]);
    const auto* inv_mass = static_cast<const float*>(asset.asset.section[kInvMass]);
    const float alpha_prev = alpha - 1.0f / float(instance->params.substeps);
    for (uint32_t i = 0; i < header.attachment_count; ++i) {
        const ages_flesh_attachment& a = attachments[i];
        const float w = inv_mass[a.vertex];
        if (w == 0.0f || !(a.stiffness > 0.0f)) continue;
        const ages_vec3 target = dmath::lerp(instance->attach_target_prev[i], instance->attach_target[i], alpha);
        ages_vec3& p = instance->p[a.vertex];
        ages_vec3& multiplier = instance->attach_multipliers[i];
        const float compliance = 1.0f / (a.stiffness * h * h);
        const ages_vec3 c = dmath::sub(p, target);
        const ages_vec3 delta = dmath::scale(dmath::add(c, dmath::scale(multiplier, compliance)), -1.0f / (w + compliance));
        multiplier = dmath::add(multiplier, delta);
        p = dmath::add(p, dmath::scale(delta, w));
        if (a.damping > 0.0f) {
            const float k = a.damping < 1.0f ? a.damping : 1.0f;
            const ages_vec3 previous = dmath::lerp(instance->attach_target_prev[i], instance->attach_target[i], alpha_prev);
            const ages_vec3 relative = dmath::sub(dmath::sub(p, instance->x[a.vertex]), dmath::sub(target, previous));
            p = dmath::sub(p, dmath::scale(relative, k));
        }
    }
}

void sim_solve_volume_links(Instance* instance, const AssetEntry& asset, float h)
{
    const AssetHeader& header = *asset.asset.header;
    const auto* links = static_cast<const ages_flesh_volume_link*>(asset.asset.section[kVolumeLinks]);
    const auto* inv_mass = static_cast<const float*>(asset.asset.section[kInvMass]);
    const auto* rest = static_cast<const ages_vec3*>(asset.asset.section[kRest]);
    const float s3 = instance->scale * instance->scale * instance->scale;
    for (uint32_t i = 0; i < header.volume_link_count; ++i) {
        const ages_flesh_volume_link& link = links[i];
        const uint32_t* v = link.vertices;
        const float rest_volume = s3 * dmath::dot(dmath::sub(rest[v[1]], rest[v[0]]),
            dmath::cross(dmath::sub(rest[v[2]], rest[v[0]]), dmath::sub(rest[v[3]], rest[v[0]]))) / 6.0f;
        if (!(fabsolute(rest_volume) > 0.0f) || !(link.stiffness > 0.0f)) continue;
        const ages_vec3 e1 = dmath::sub(instance->p[v[1]], instance->p[v[0]]);
        const ages_vec3 e2 = dmath::sub(instance->p[v[2]], instance->p[v[0]]);
        const ages_vec3 e3 = dmath::sub(instance->p[v[3]], instance->p[v[0]]);
        ages_vec3 g[4];
        g[1] = dmath::scale(dmath::cross(e2, e3), 1.0f / 6.0f);
        g[2] = dmath::scale(dmath::cross(e3, e1), 1.0f / 6.0f);
        g[3] = dmath::scale(dmath::cross(e1, e2), 1.0f / 6.0f);
        g[0] = dmath::scale(dmath::add(dmath::add(g[1], g[2]), g[3]), -1.0f);
        const float c = dmath::dot(e1, dmath::cross(e2, e3)) / 6.0f - rest_volume;
        const float compliance = fabsolute(rest_volume) / (link.stiffness * h * h);
        float den = compliance;
        for (int k = 0; k < 4; ++k) den += inv_mass[v[k]] * dmath::dot(g[k], g[k]);
        if (!(den > 0.0f)) continue;
        const float delta = (-c - compliance * instance->link_multipliers[i]) / den;
        instance->link_multipliers[i] += delta;
        for (int k = 0; k < 4; ++k)
            instance->p[v[k]] = dmath::add(instance->p[v[k]], dmath::scale(g[k], inv_mass[v[k]] * delta));
    }
}

namespace {

ages_vec3 to_metres(ages_vec3 v, float m) { return dmath::scale(v, m); }

// Penetration depth (> 0) of p inside the collider inflated by `thickness`, and the
// outward unit normal. Lengths in metres.
float penetration(const ages_flesh_collider& c, float m, float thickness, ages_vec3 p, ages_vec3* normal)
{
    const ages_vec3 up{0.0f, 1.0f, 0.0f}; // only for a point exactly at a centre; any unit vector
    const ages_vec3 p0 = to_metres(c.p0, m);
    switch (c.type) {
    case AGES_FLESH_COLLIDER_SPHERE:
    case AGES_FLESH_COLLIDER_CAPSULE: {
        ages_vec3 centre = p0;
        if (c.type == AGES_FLESH_COLLIDER_CAPSULE) {
            const ages_vec3 axis = dmath::sub(to_metres(c.p1, m), p0);
            const float len2 = dmath::length_sq(axis);
            float t = len2 > 0.0f ? dmath::dot(dmath::sub(p, p0), axis) / len2 : 0.0f;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            centre = dmath::add(p0, dmath::scale(axis, t));
        }
        const ages_vec3 d = dmath::sub(p, centre);
        const float distance = dmath::length(d);
        *normal = distance > 0.0f ? dmath::scale(d, 1.0f / distance) : up;
        return c.radius0 * m + thickness - distance;
    }
    case AGES_FLESH_COLLIDER_BOX: {
        const ages_vec3 local = dmath::quat_rotate(dmath::quat_conjugate(c.rotation), dmath::sub(p, p0));
        const float q[3] = {local.x, local.y, local.z};
        const float half[3] = {c.half_extents.x * m + thickness, c.half_extents.y * m + thickness,
                               c.half_extents.z * m + thickness};
        float best = 0.0f;
        int axis = -1;
        for (int i = 0; i < 3; ++i) {
            const float depth = half[i] - fabsolute(q[i]);
            if (!(depth > 0.0f)) return 0.0f;
            if (axis < 0 || depth < best) { best = depth; axis = i; }
        }
        float n[3] = {0.0f, 0.0f, 0.0f};
        n[axis] = q[axis] < 0.0f ? -1.0f : 1.0f;
        *normal = dmath::quat_rotate(c.rotation, ages_vec3{n[0], n[1], n[2]});
        return best;
    }
    case AGES_FLESH_COLLIDER_PLANE:
        *normal = c.p1;
        return thickness - dmath::dot(dmath::sub(p, p0), c.p1);
    default:
        return 0.0f;
    }
}

} // namespace

void sim_solve_collisions(Instance* instance, const AssetEntry& asset, const ages_flesh_collider* colliders,
                          uint32_t count, float meters_per_unit)
{
    const auto* inv_mass = static_cast<const float*>(asset.asset.section[kInvMass]);
    const float thickness = instance->params.collision_thickness * meters_per_unit;
    const float friction = instance->params.friction;
    for (uint32_t v = 0; v < asset.asset.header->vertex_count; ++v) {
        if (inv_mass[v] == 0.0f) continue;
        for (uint32_t i = 0; i < count; ++i) {
            ages_vec3 normal{0.0f, 0.0f, 0.0f};
            const float depth = penetration(colliders[i], meters_per_unit, thickness, instance->p[v], &normal);
            if (!(depth > 0.0f)) continue;
            instance->p[v] = dmath::add(instance->p[v], dmath::scale(normal, depth));
            apply_friction(&instance->p[v], instance->x[v], normal, depth * friction);
        }
    }
}

} // namespace flesh
} // namespace ages
