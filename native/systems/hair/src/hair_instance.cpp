// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Builds an instance's rest data from its groom: solver nodes, rest lengths and
// directions, root frames and node masses.
#include "src/hair_internal.hpp"

namespace ages {
namespace hair {

using namespace ages::dmath;

// Masses depend on parameters and the host unit; called on link and on set_params.
static void build_masses(Instance& in, float meters_per_unit)
{
    const uint32_t n = in.nodes;
    const float unit_to_cm = meters_per_unit * 100.0f;
    const float thickness_cm = in.params.thickness_mm * 0.1f;
    for (uint32_t g = 0u; g < in.guide_count; ++g) {
        const uint32_t base = g * n;
        float length_units = 0.0f;
        for (uint32_t i = 2u; i < n; ++i) length_units += in.rest_length1[base + i];
        for (uint32_t i = 0u; i < n; ++i) {
            const float u = i > 0u ? (float)(i - 1u) / (float)(n - 2u) : 0.0f;
            const float mass = ages_hair_epic_node_mass(in.params.density_g_cm3,
                                                        thickness_cm * curve_sample(in.params.thickness_scale, u),
                                                        length_units * unit_to_cm, n, i);
            in.mass[base + i] = mass;
            in.inv_mass[base + i] = (i >= 2u && mass > 0.0f) ? 1.0f / mass : 0.0f;
        }
    }
}

void rebuild_masses(Instance& in, float meters_per_unit)
{
    if (in.linked) build_masses(in, meters_per_unit);
}

ages_result link_instance(Instance& in, const Asset& groom, const Asset* binding, float meters_per_unit)
{
    const ages_hair_groom_header& h = *groom.groom.header;
    if (binding) {
        const ages_hair_binding_header& b = *binding->binding.header;
        if (b.groom_hash != groom.groom.content_hash || b.guide_count != h.guide_count ||
            b.curve_count != h.curve_count) {
            return AGES_HAIR_ERR_BINDING_MISMATCH;
        }
    }
    const uint32_t points = h.points_per_guide;
    const uint32_t n = points + 1u;
    const uint64_t total = (uint64_t)h.guide_count * n;
    if (total > 0x7FFFFFFFu) return AGES_ERR_UNSUPPORTED;
    // A loaded state is kept only if it came from this groom.
    if (in.initialised && (in.guide_count != h.guide_count || in.nodes != n || in.groom_hash != groom.groom.content_hash)) {
        in.initialised = false;
    }
    in.guide_count = h.guide_count;
    in.points = points;
    in.nodes = n;
    in.curve_count = h.curve_count;
    in.point_count = h.point_count;
    in.groom_hash = groom.groom.content_hash;
    in.unique_vertices = binding ? binding->binding.header->unique_vertex_count : 0u;

    const uint32_t count = (uint32_t)total;
    if (!in.rest.resize(count) || !in.position.resize(count) || !in.previous.resize(count) ||
        !in.velocity.resize(count) || !in.offset_prev.resize(count) || !in.offset_cur.resize(count) ||
        !in.rest_length1.resize(count) || !in.rest_direction.resize(count) || !in.mass.resize(count) ||
        !in.inv_mass.resize(count) || !in.root_prev.resize(in.guide_count) || !in.root_frame.resize(in.guide_count) ||
        !in.contacts.resize(in.guide_count)) {
        return AGES_ERR_OUT_OF_MEMORY;
    }

    for (uint32_t g = 0u; g < in.guide_count; ++g) {
        const ages_hair_curve& curve = groom.groom.guide_curves[g]; // validated: point_count == points
        const ages_hair_point* src = groom.groom.guide_points + curve.first_point;
        const uint32_t base = g * n;
        ages_vec3* rest = in.rest.data() + base;
        for (uint32_t k = 0u; k < points; ++k) rest[k + 1u] = v3(src[k].pos[0], src[k].pos[1], src[k].pos[2]);
        // Node 0: one mean edge length behind the root, against the first edge.
        float total_length = 0.0f;
        for (uint32_t i = 2u; i < n; ++i) total_length += distance(rest[i], rest[i - 1u]);
        const float edge = total_length / (float)(points - 1u);
        const ages_vec3 first = normalize(sub(rest[2], rest[1]), v3(0.0f, 0.0f, 1.0f));
        rest[0] = sub(rest[1], scale(first, edge));

        in.rest_length1[base] = 0.0f;
        for (uint32_t i = 1u; i < n; ++i) in.rest_length1[base + i] = distance(rest[i], rest[i - 1u]);

        // Rest frames, transported from the root edge exactly as the solver does.
        const ages_vec3 edge0 = normalize(sub(rest[1], rest[0]), first);
        ages_quat orientation[kMaxNodes];
        orientation[0] = quat_between(v3(0.0f, 0.0f, 1.0f), edge0); // frame-local z, not a world axis
        in.root_frame[g] = orientation[0];
        for (uint32_t i = 1u; i < n; ++i) orientation[i] = orientation[0];
        ages_hair_epic_guide guide = {rest, rest, orientation, in.inv_mass.data() + base, n, 0u};
        ages_hair_epic_material_frames_compute(&guide); // reads positions only
        for (uint32_t i = 0u; i < n; ++i) {
            in.rest_direction[base + i] =
                i >= 2u ? quat_rotate(quat_conjugate(orientation[i - 2u]), sub(rest[i], rest[i - 1u]))
                        : v3(0.0f, 0.0f, 0.0f);
        }
    }
    build_masses(in, meters_per_unit);
    in.linked = true;
    return AGES_OK;
}

} // namespace hair
} // namespace ages
