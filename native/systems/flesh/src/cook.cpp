// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Asset cooking: validate, convert to metres, orient, lump masses, colour, build
// fibers, write the FLSH blob. Deterministic: same input, same bytes.
#include "internal.hpp"
#include "view.hpp"

#include "ages/flesh/fiber.hpp"
#include "fmath.hpp"

namespace ages {
namespace flesh {
namespace {

struct Tet {
    uint32_t v[4];
};

float signed_volume(const ages_vec3* x, const uint32_t v[4]) { return mat3_det(tet_edges(x, v)) / 6.0f; }

ages_result refuse(Host host, const char* why)
{
    host.logf(AGES_LOG_ERROR, "flesh", "asset_cook: %s", why);
    return AGES_ERR_INVALID_ARG;
}

ages_vec3 centroid(const ages_vec3* x, const uint32_t* verts, uint32_t count)
{
    ages_vec3 c{0.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i < count; ++i) {
        c.x += x[verts[i]].x;
        c.y += x[verts[i]].y;
        c.z += x[verts[i]].z;
    }
    const float k = count ? 1.0f / float(count) : 0.0f;
    return {c.x * k, c.y * k, c.z * k};
}

} // namespace

ages_result cook_asset(Host host, const ages_flesh_asset_cook_desc& desc, const ages_writer& out)
{
    if (desc.size < sizeof(desc) || desc.version != AGES_FLESH_DESC_VERSION || !out.write) return AGES_ERR_INVALID_ARG;
    const uint64_t nv = desc.positions.count, nt = desc.tets.count, bones = desc.bone_name_ids.count;
    if (nv < 4 || nv > AGES_FLESH_MAX_VERTICES || nt < 1 || nt > AGES_FLESH_MAX_TETS)
        return refuse(host, "vertex or tet count out of range");
    if (bones > AGES_FLESH_MAX_BONES || desc.bind_pose.count != bones) return refuse(host, "bone arrays disagree");
    if (desc.muscle_count > AGES_FLESH_MAX_MUSCLES || (desc.muscle_count && !desc.muscles))
        return refuse(host, "bad muscle list");
    if (!view_ok(desc.positions, 12) || !view_ok(desc.tets, 16) || !view_ok(desc.kinematic, 4) ||
        !view_ok(desc.influences, sizeof(ages_flesh_influence)) || !view_ok(desc.stiffness_map, 4) ||
        !view_ok(desc.bone_name_ids, 4) || !view_ok(desc.bind_pose, sizeof(ages_transform)) ||
        !view_ok(desc.tet_muscles, 4) || !view_ok(desc.attachments, sizeof(ages_flesh_attachment)) ||
        !view_ok(desc.volume_links, sizeof(ages_flesh_volume_link)))
        return refuse(host, "a view is too small");
    if ((desc.kinematic.count && desc.kinematic.count != nv) || (desc.stiffness_map.count && desc.stiffness_map.count != nt) ||
        (desc.tet_muscles.count && desc.tet_muscles.count != nt) || (bones && desc.influences.count != nv) ||
        desc.attachments.count > nv * 4u || desc.volume_links.count > nv * 4u)
        return refuse(host, "an array length does not match the mesh");
    const ages_flesh_material& material = desc.material;
    if (!(material.youngs_modulus_pa > 0.0f && material.youngs_modulus_pa < 1e12f) ||
        !(material.poisson_ratio - material.poisson_ratio == 0.0f) ||
        !(material.density_kg_m3 > 0.0f && material.density_kg_m3 < 1e6f))
        return refuse(host, "material out of range");

    const float to_m = host.space().meters_per_unit;
    Array<ages_vec3> rest(host);
    Array<float> inv_mass(host), mass(host);
    if (!rest.resize(uint32_t(nv)) || !inv_mass.resize(uint32_t(nv)) || !mass.resize(uint32_t(nv)))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < nv; ++i) {
        const ages_vec3 p = read_at<ages_vec3>(desc.positions, i);
        if (!finite3(p)) return refuse(host, "non-finite position");
        rest[i] = {p.x * to_m, p.y * to_m, p.z * to_m};
    }

    // Keep the tets with volume, positive orientation.
    Array<Tet> tets(host);
    Array<uint32_t> source(host); // input index of each kept tet
    double total_volume = 0.0;
    for (uint32_t t = 0; t < nt; ++t) {
        const Tet tet = read_at<Tet>(desc.tets, t);
        for (uint32_t k = 0; k < 4; ++k)
            if (tet.v[k] >= nv) return refuse(host, "a tet index is out of range");
        total_volume += fabsolute(signed_volume(rest.data(), tet.v));
    }
    const float smallest = float(total_volume / double(nt)) * 1e-6f;
    for (uint32_t t = 0; t < nt; ++t) {
        Tet tet = read_at<Tet>(desc.tets, t);
        const float volume = signed_volume(rest.data(), tet.v);
        if (!(fabsolute(volume) > smallest)) continue;
        if (volume < 0.0f) {
            const uint32_t swap = tet.v[2];
            tet.v[2] = tet.v[3];
            tet.v[3] = swap;
        }
        for (uint32_t k = 0; k < 4; ++k) mass[tet.v[k]] += material.density_kg_m3 * fabsolute(volume) * 0.25f;
        if (!tets.push(tet) || !source.push(t)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (tets.empty()) return AGES_FLESH_ERR_DEGENERATE_MESH;
    const uint32_t kept = tets.size();

    uint32_t kinematic_count = 0;
    for (uint32_t i = 0; i < nv; ++i) {
        const bool driven = desc.kinematic.count && read_at<float>(desc.kinematic, i) >= 1.0f;
        // A vertex in no tet has no mass: it follows its bones.
        inv_mass[i] = driven || !(mass[i] > 0.0f) ? 0.0f : 1.0f / mass[i];
        if (inv_mass[i] == 0.0f) ++kinematic_count;
    }

    // Colour order for every per-tet section.
    Array<uint32_t> order(host), color_start(host);
    if (!color_tets(host, reinterpret_cast<const uint32_t(*)[4]>(tets.data()), kept, inv_mass.data(), uint32_t(nv),
                    &order, &color_start))
        return AGES_ERR_OUT_OF_MEMORY;
    Array<Tet> sorted(host);
    Array<float> young(host), alpha_j(host);
    Array<uint32_t> tet_muscle(host);
    if (!sorted.resize(kept) || !young.resize(kept) || !alpha_j.resize(kept) ||
        (desc.muscle_count && !tet_muscle.resize(kept)))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t t = 0; t < kept; ++t) {
        sorted[t] = tets[order[t]];
        const uint32_t from = source[order[t]];
        const float scale = desc.stiffness_map.count ? read_at<float>(desc.stiffness_map, from) : 1.0f;
        if (!(scale > 0.0f && scale < 1e6f)) return refuse(host, "stiffness map value out of range");
        young[t] = material.youngs_modulus_pa * scale;
        alpha_j[t] = 1.0f;
        if (desc.muscle_count) {
            const uint32_t m = desc.tet_muscles.count ? read_at<uint32_t>(desc.tet_muscles, from) : AGES_FLESH_INDEX_NONE;
            if (m != AGES_FLESH_INDEX_NONE && m >= desc.muscle_count) return refuse(host, "tet muscle index out of range");
            tet_muscle[t] = m;
        }
    }

    // Muscles: records, their vertices, and the fiber basis of their tets.
    Array<MuscleRecord> records(host);
    Array<uint32_t> muscle_verts(host), muscle_tets(host);
    Array<Mat3> fibers(host), solved(host);
    if (desc.muscle_count) {
        if (!fibers.resize(kept)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t t = 0; t < kept; ++t) fibers[t] = mat3_identity();
    }
    for (uint32_t m = 0; m < desc.muscle_count; ++m) {
        const ages_flesh_muscle_desc& muscle = desc.muscles[m];
        const ages_cview* ends[2] = {&muscle.origin_vertices, &muscle.insertion_vertices};
        MuscleRecord record{};
        record.name_id = muscle.name_id;
        record.fiber_length_ratio_at_max = muscle.fiber_length_ratio_at_max;
        record.length_ratio_threshold = muscle.length_ratio_threshold;
        record.contraction_volume_scale = muscle.contraction_volume_scale;
        record.inflation_volume_scale = muscle.inflation_volume_scale;
        if (!(record.fiber_length_ratio_at_max > 0.0f && record.fiber_length_ratio_at_max <= 1.0f) ||
            !(record.length_ratio_threshold >= 0.0f && record.length_ratio_threshold < 1.0f) ||
            !(record.contraction_volume_scale >= 0.0f && record.contraction_volume_scale <= 100.0f) ||
            !(record.inflation_volume_scale >= 0.0f && record.inflation_volume_scale <= 100.0f))
            return refuse(host, "muscle parameter out of range");
        record.first_vert = muscle_verts.size();
        for (uint32_t e = 0; e < 2; ++e) {
            if (!view_ok(*ends[e], 4) || !ends[e]->count || ends[e]->count > nv)
                return refuse(host, "a muscle needs origin and insertion vertices");
            for (uint64_t i = 0; i < ends[e]->count; ++i) {
                const uint32_t v = read_at<uint32_t>(*ends[e], i);
                if (v >= nv) return refuse(host, "muscle vertex out of range");
                if (!muscle_verts.push(v)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        record.origin_count = uint32_t(ends[0]->count);
        record.insertion_count = uint32_t(ends[1]->count);
        const uint32_t* origins = muscle_verts.data() + record.first_vert;
        const uint32_t* insertions = origins + record.origin_count;
        const ages_vec3 a = centroid(rest.data(), origins, record.origin_count);
        const ages_vec3 b = centroid(rest.data(), insertions, record.insertion_count);
        const float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
        record.rest_length = fsqrt(dx * dx + dy * dy + dz * dz);
        if (!records.push(record)) return AGES_ERR_OUT_OF_MEMORY;

        muscle_tets.clear();
        for (uint32_t t = 0; t < kept; ++t)
            if (tet_muscle[t] == m && !muscle_tets.push(t)) return AGES_ERR_OUT_OF_MEMORY;
        if (muscle_tets.empty()) continue;
        if (!solved.resize(muscle_tets.size())) return AGES_ERR_OUT_OF_MEMORY;
        const ages_result field = fiber_field(
            host, rest.data(), uint32_t(nv), reinterpret_cast<const uint32_t(*)[4]>(sorted.data()), muscle_tets.data(),
            muscle_tets.size(), origins, record.origin_count, insertions, record.insertion_count, solved.data());
        if (field != AGES_OK) return field;
        for (uint32_t i = 0; i < muscle_tets.size(); ++i) fibers[muscle_tets[i]] = solved[i];
    }

    // The blob validator's bound (parse_asset).
    if (muscle_verts.size() > nv * 8u) return refuse(host, "too many muscle vertices");

    // Skin weights, normalised and sorted by weight.
    Array<ages_flesh_influence> influences(host);
    Array<uint32_t> names(host);
    Array<ages_transform> bind(host);
    if (bones) {
        if (!influences.resize(uint32_t(nv)) || !names.resize(uint32_t(bones)) || !bind.resize(uint32_t(bones)))
            return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < nv; ++i) {
            ages_flesh_influence f = read_at<ages_flesh_influence>(desc.influences, i);
            float sum = 0.0f;
            for (uint32_t k = 0; k < 4; ++k) {
                if (!(f.weights[k] >= 0.0f && f.weights[k] < 1e6f)) return refuse(host, "bad skin weight");
                if (f.weights[k] == 0.0f) f.bones[k] = 0;
                if (f.bones[k] >= bones) return refuse(host, "influence bone out of range");
                sum += f.weights[k];
            }
            if (!(sum > 0.0f)) {
                f.bones[0] = 0;
                f.weights[0] = sum = 1.0f;
            }
            for (uint32_t k = 0; k < 4; ++k) f.weights[k] /= sum;
            for (uint32_t k = 1; k < 4; ++k)
                for (uint32_t j = k; j > 0 && f.weights[j] > f.weights[j - 1]; --j) {
                    const float w = f.weights[j];
                    const uint16_t b = f.bones[j];
                    f.weights[j] = f.weights[j - 1];
                    f.bones[j] = f.bones[j - 1];
                    f.weights[j - 1] = w;
                    f.bones[j - 1] = b;
                }
            influences[i] = f;
        }
        for (uint32_t b = 0; b < bones; ++b) {
            names[b] = read_at<uint32_t>(desc.bone_name_ids, b);
            ages_transform t = read_at<ages_transform>(desc.bind_pose, b);
            if (!finite3(t.pos) || !finite3(t.scale)) return refuse(host, "non-finite bind pose");
            t.pos = {t.pos.x * to_m, t.pos.y * to_m, t.pos.z * to_m};
            t._pad0 = t._pad1 = 0.0f;
            bind[b] = t;
        }
    }

    Array<ages_flesh_attachment> attachments(host);
    Array<ages_flesh_volume_link> links(host);
    for (uint64_t i = 0; i < desc.attachments.count; ++i) {
        const auto a = read_at<ages_flesh_attachment>(desc.attachments, i);
        if (a.vertex >= nv || a.bone >= bones || !(a.stiffness >= 0.0f && a.stiffness < 1e12f) ||
            !(a.damping >= 0.0f && a.damping < 1e12f))
            return refuse(host, "bad attachment");
        if (!attachments.push(a)) return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint64_t i = 0; i < desc.volume_links.count; ++i) {
        const auto l = read_at<ages_flesh_volume_link>(desc.volume_links, i);
        for (uint32_t k = 0; k < 4; ++k)
            if (l.vertices[k] >= nv) return refuse(host, "bad volume link");
        if (!(l.stiffness >= 0.0f && l.stiffness < 1e15f)) return refuse(host, "bad volume link");
        if (!links.push(l)) return AGES_ERR_OUT_OF_MEMORY;
    }

    AssetHeader header{};
    header.magic = AGES_FLESH_BLOB_ASSET;
    header.version = kBlobVersion;
    header.vertex_count = uint32_t(nv);
    header.tet_count = kept;
    header.kinematic_count = kinematic_count;
    header.muscle_count = desc.muscle_count;
    header.bone_count = uint32_t(bones);
    header.color_count = color_start.size() - 1u;
    header.attachment_count = attachments.size();
    header.volume_link_count = links.size();
    header.muscle_vert_count = muscle_verts.size();
    header.poisson_ratio = material.poisson_ratio < 0.0f     ? 0.0f
                           : material.poisson_ratio > 0.499f ? 0.499f
                                                             : material.poisson_ratio;
    header.density = material.density_kg_m3;

    const void* data[kAssetSections] = {rest.data(), inv_mass.data(), influences.data(), sorted.data(),
                                        color_start.data(), young.data(), alpha_j.data(), tet_muscle.data(),
                                        fibers.data(), names.data(), bind.data(), attachments.data(), links.data(),
                                        records.data(), muscle_verts.data()};
    const uint64_t sizes[kAssetSections] = {
        nv * sizeof(ages_vec3), nv * 4u, uint64_t(influences.size()) * sizeof(ages_flesh_influence),
        uint64_t(kept) * 16u, uint64_t(color_start.size()) * 4u, uint64_t(kept) * 4u, uint64_t(kept) * 4u,
        uint64_t(tet_muscle.size()) * 4u, uint64_t(fibers.size()) * sizeof(Mat3), bones * 4u,
        bones * sizeof(ages_transform), uint64_t(attachments.size()) * sizeof(ages_flesh_attachment),
        uint64_t(links.size()) * sizeof(ages_flesh_volume_link), uint64_t(records.size()) * sizeof(MuscleRecord),
        uint64_t(muscle_verts.size()) * 4u};
    return write_blob(host, header, data, sizes, out);
}

} // namespace flesh
} // namespace ages
