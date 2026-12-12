// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Developer/MeshUtilities/Private/MeshCardRepresentationUtilities.cpp
//           (surfel voxelisation, surfel visibility, cluster fitting, card output),
//           Engine/Source/Developer/MeshUtilities/Private/MeshRepresentationCommon.cpp (hemisphere
//           samples, two-sided rule), Engine/Source/Runtime/MeshUtilitiesCommon/Public/
//           MeshUtilitiesCommon.h (tangent basis), Engine/Source/Runtime/Core/Public/Math/
//           RandomStream.h, Engine/Source/Runtime/Engine/Private/MeshCardRepresentation.cpp (thresholds)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: rays go to our BVH instead of Embree; lengths scale to host units;
// the front normal follows the host winding; cards are written as mesh-axis boxes;
// surfels use 32-bit indices; the span scan reads from the current cell's offset
// (the original compares samples from the column's start).
#include "epic/src/gi_card_gen.hpp"

namespace ages {
namespace gi {
namespace {

constexpr uint32_t kNumDirections = 6;
constexpr uint32_t kNumSurfelSamples = 32;   // rays per cell of a column
constexpr uint32_t kHemisphereDim = 5;       // trunc(sqrt(32)) strata per axis
constexpr uint32_t kHemisphereRays = kHemisphereDim * kHemisphereDim;
constexpr uint32_t kTargetNumSurfels = 10000;
constexpr float kMaxVoxels = 64.0f;
constexpr float kTargetVoxelSizeCm = 10.0f;
constexpr float kMarginZCm = 10.0f;
constexpr float kSurfaceRayBiasCm = 0.1f;
constexpr float kMinDensity = 0.2f;          // r.MeshCardRepresentation.MinDensity
constexpr float kNormalThreshold = 0.25f;    // r.MeshCardRepresentation.NormalTreshold
constexpr float kMinClusterCoverage = 15.0f;

// Mesh axes of the basis X, Y and the direction's own axis.
constexpr uint32_t kAxisX[3] = {1, 0, 0};
constexpr uint32_t kAxisY[3] = {2, 2, 1};

struct Basis {
    ages_vec3 x, y, z;   // z is the ray direction: minus the card normal
    ages_vec3 offset;    // voxel (0, 0, 0)
    uint32_t size[3];    // voxels along x, y, z
};

struct Params {
    float voxel;
    float min_cluster_coverage;
    float min_outer_cluster_coverage;
    float min_density;
    Basis basis[kNumDirections];
};

struct Surfel {
    uint32_t x, y, z;
    uint32_t min_ray_z;     // a card's near plane may not be below this
    float coverage;         // share of the cell's rays that hit
    float weighted;         // coverage weighted by visibility from outside
};

struct Sample {
    ages_vec3 position, normal;
    uint32_t cell_z, min_ray_z;
};

struct Cluster {
    uint32_t lo[3], hi[3];
    uint32_t near_plane;
    uint32_t surfels;
    float coverage;
    float weighted;
};

ages_vec3 axis_vector(uint32_t axis, float s)
{
    return dmath::v3(axis == 0 ? s : 0.0f, axis == 1 ? s : 0.0f, axis == 2 ? s : 0.0f);
}

float component(const ages_vec3& v, uint32_t a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }

ages_vec3 transform_vector(const Basis& b, const ages_vec3& v)
{
    return dmath::add(dmath::add(dmath::scale(b.x, v.x), dmath::scale(b.y, v.y)), dmath::scale(b.z, v.z));
}

float clamp_float(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

template <class T, class Less>
void heap_sort(T* v, uint32_t count, Less less)
{
    auto sift = [&](uint32_t root, uint32_t end) {
        while (2 * root + 1 < end) {
            uint32_t child = 2 * root + 1;
            if (child + 1 < end && less(v[child], v[child + 1])) ++child;
            if (!less(v[root], v[child])) return;
            const T t = v[root];
            v[root] = v[child];
            v[child] = t;
            root = child;
        }
    };
    for (uint32_t i = count / 2; i-- > 0;) sift(i, count);
    for (uint32_t end = count; end-- > 1;) {
        const T t = v[0];
        v[0] = v[end];
        v[end] = t;
        sift(0, end);
    }
}

// FRandomStream(0).GetFraction().
float next_fraction(uint32_t* seed)
{
    *seed = *seed * 196314165u + 907633515u;
    const uint32_t bits = 0x3F800000u | (*seed >> 9);
    float result;
    memcpy(&result, &bits, sizeof(result));
    return result - 1.0f;
}

ages_vec3 uniform_sample_hemisphere(float u1, float u2)
{
    const float x = u1 * 2.0f - 1.0f, y = u2 * 2.0f - 1.0f;
    if (x == 0.0f && y == 0.0f) return dmath::v3(0.0f, 0.0f, 0.0f);

    constexpr float kPi = 3.14159265358979f;
    float r, theta;
    if (__builtin_fabsf(x) > __builtin_fabsf(y)) {
        r = x;
        theta = kPi / 4 * (y / x);
    } else {
        r = y;
        theta = kPi / 2 - kPi / 4 * (x / y);
    }
    // concentric disk sample
    const float u = r * __builtin_cosf(theta);
    const float v = r * __builtin_sinf(theta);
    const float r2 = r * r;
    // map to hemisphere [Shirley, Chiu 1997]
    return dmath::v3(u * dmath::sqrt(2 - r2), v * dmath::sqrt(2 - r2), 1.0f - r2);
}

void hemisphere_samples(ages_vec3 out[kHemisphereRays])
{
    uint32_t seed = 0;
    for (uint32_t x = 0; x < kHemisphereDim; ++x) {
        for (uint32_t y = 0; y < kHemisphereDim; ++y) {
            const float u1 = next_fraction(&seed);
            const float u2 = next_fraction(&seed);
            out[x * kHemisphereDim + y] =
                uniform_sample_hemisphere((float(x) + u1) / float(kHemisphereDim), (float(y) + u2) / float(kHemisphereDim));
        }
    }
}

Basis tangent_basis_frisvad(const ages_vec3& n)
{
    Basis b = {};
    if (n.z < -0.9999999f) {
        b.x = dmath::v3(0, -1, 0);
        b.y = dmath::v3(-1, 0, 0);
    } else {
        const float a = 1.0f / (1.0f + n.z);
        const float c = -n.x * n.y * a;
        b.x = dmath::v3(1.0f - n.x * n.x * a, c, -n.x);
        b.y = dmath::v3(c, 1.0f - n.y * n.y * a, -n.y);
    }
    b.z = n;
    return b;
}

ages_vec3 hit_normal(const RayMesh& mesh, uint32_t triangle)
{
    const RayTri& t = mesh.triangle(triangle);
    return dmath::normalize(dmath::cross(t.e1, t.e2));
}

// Rays over the hemisphere; surfels which mostly see back faces are inside the mesh.
bool surfel_visibility(const RayMesh& mesh, const CardGenParams& card, const Sample* samples, uint32_t count,
                       const ages_vec3 directions[kHemisphereRays], float* out_visibility)
{
    uint32_t hits = 0, back_hits = 0;
    float visibility = 0.0f;
    for (uint32_t i = 0; i < kHemisphereRays; ++i) {
        const Sample& sample = samples[i % count];
        const ages_vec3 direction = transform_vector(tangent_basis_frisvad(sample.normal), directions[i]);
        const RayHit hit =
            mesh.trace(sample.position, direction, kSurfaceRayBiasCm * card.units_per_cm, kNoTriangle);
        if (hit.triangle != kNoTriangle) {
            ++hits;
            if (dmath::dot(direction, hit_normal(mesh, hit.triangle)) > 0.0f && !card.two_sided) ++back_hits;
        } else {
            visibility += 1.0f;
        }
    }
    *out_visibility = visibility / float(kHemisphereRays);
    return !(float(hits) > 0.8f * float(kHemisphereRays) && float(back_hits) > 0.2f * float(kHemisphereRays));
}

// Voxelize the mesh by casting multiple rays per cell.
bool generate_surfels(const RayMesh& mesh, const CardGenParams& card, const Basis& basis, float voxel,
                      const ages_vec3 directions[kHemisphereRays], Array<Sample>& samples, Array<Surfel>& surfels)
{
    const ages_vec3 ray = basis.z;
    const uint32_t depth = basis.size[2];
    surfels.clear();
    for (uint32_t cy = 0; cy < basis.size[1]; ++cy) {
        for (uint32_t cx = 0; cx < basis.size[0]; ++cx) {
            samples.clear();
            for (uint32_t s = 0; s < kNumSurfelSamples; ++s) {
                const float jx = (float(s) + 0.5f) / float(kNumSurfelSamples);
                uint32_t reversed = 0;
                for (uint32_t bit = 0; bit < 32; ++bit) reversed |= ((s >> bit) & 1u) << (31 - bit);
                const float jy = float(double(reversed) / double(0x100000000ull));

                ages_vec3 origin = dmath::add(
                    dmath::add(dmath::scale(basis.x, (float(cx) + jx) * voxel), dmath::scale(basis.y, (float(cy) + jy) * voxel)),
                    basis.offset);
                // Pull back so the ray starts outside of the geometry.
                const float near_offset = 2.0f * voxel;
                origin = dmath::sub(origin, dmath::scale(ray, near_offset));

                int32_t last_z = -2;
                uint32_t skip = kNoTriangle;
                float t_near = 0.0f;
                while (last_z + 1 < int32_t(depth)) {
                    const RayHit hit = mesh.trace(origin, ray, t_near, skip);
                    if (hit.triangle == kNoTriangle) break;
                    const int32_t hit_z = int32_t(clamp_float((hit.t - near_offset) / voxel, 0.0f, float(depth - 1)));

                    ages_vec3 normal = hit_normal(mesh, hit.triangle);
                    float n_dot_d = -dmath::dot(ray, normal);
                    if (n_dot_d < 0.0f && card.two_sided) {
                        n_dot_d = -n_dot_d;
                        normal = dmath::scale(normal, -1.0f);
                    }
                    if (n_dot_d >= kNormalThreshold && hit_z > last_z + 1) {
                        Sample sample = {};
                        sample.position = dmath::add(origin, dmath::scale(ray, hit.t));
                        sample.normal = normal;
                        sample.cell_z = uint32_t(hit_z);
                        sample.min_ray_z = last_z >= 0 ? uint32_t(last_z + 1) : 0;
                        if (!samples.push(sample)) return false;
                    }

                    last_z = hit_z;
                    const float safe_t = hit.t > t_near ? hit.t : t_near;
                    const float next = near_offset + float(last_z + 1) * voxel;
                    t_near = __builtin_nextafterf(next > safe_t ? next : safe_t, __builtin_inff());
                    skip = hit.triangle;
                }
            }

            heap_sort(samples.data(), samples.size(), [](const Sample& a, const Sample& b) {
                if (a.cell_z != b.cell_z) return a.cell_z < b.cell_z;
                if (a.min_ray_z != b.min_ray_z) return a.min_ray_z > b.min_ray_z;
                if (a.position.x != b.position.x) return a.position.x < b.position.x;
                if (a.position.y != b.position.y) return a.position.y < b.position.y;
                return a.position.z < b.position.z;
            });

            // Every run of equal min_ray_z within a cell spawns one surfel.
            for (uint32_t begin = 0; begin < samples.size();) {
                const uint32_t cell = samples[begin].cell_z;
                uint32_t cell_end = begin;
                while (cell_end < samples.size() && samples[cell_end].cell_z == cell) ++cell_end;
                uint32_t span = begin;
                while (span + 1 < cell_end) {
                    uint32_t size = 0;
                    while (span + size < cell_end && samples[span + size].min_ray_z == samples[span].min_ray_z) ++size;
                    float visibility = 0.0f;
                    if (surfel_visibility(mesh, card, samples.data() + span, size, directions, &visibility)) {
                        Surfel surfel = {};
                        surfel.x = cx;
                        surfel.y = cy;
                        surfel.z = cell;
                        surfel.min_ray_z = samples[span].min_ray_z;
                        surfel.coverage = float(size) / float(kNumSurfelSamples);
                        surfel.weighted = surfel.coverage * (visibility + 1.0f);
                        if (!surfels.push(surfel)) return false;
                    }
                    span += size;
                }
                begin = cell_end;
            }
        }
    }
    return true;
}

void init_params(Params& p, const CardGenParams& card, const float lo[3], const float hi[3], float max_voxels)
{
    const float target = kTargetVoxelSizeCm * card.units_per_cm;
    float size[3], largest = 0.0f;
    for (uint32_t a = 0; a < 3; ++a) {
        size[a] = hi[a] - lo[a];
        if (size[a] > largest) largest = size[a];
    }
    // Target object space detail size.
    const float max_size_in_voxels = clamp_float(largest / target + 0.5f, 1.0f, max_voxels);
    const float voxel = largest / max_size_in_voxels > target ? largest / max_size_in_voxels : target;

    uint32_t voxels[3];
    float v_lo[3], v_hi[3];
    for (uint32_t a = 0; a < 3; ++a) {
        voxels[a] = uint32_t(clamp_float(__builtin_roundf(size[a] / voxel), 1.0f, max_voxels));
        const float center = 0.5f * (lo[a] + hi[a]);
        const float extent = float(voxels[a]) * voxel * 0.5f;
        v_lo[a] = center - extent;
        v_hi[a] = center + extent;
    }

    for (uint32_t d = 0; d < kNumDirections; ++d) {
        Basis& b = p.basis[d];
        const uint32_t axis = d / 2;
        b.x = axis_vector(kAxisX[axis], 1.0f);
        b.y = axis_vector(kAxisY[axis], 1.0f);
        b.z = axis_vector(axis, d & 1 ? -1.0f : 1.0f);
        float offset[3] = {v_lo[0], v_lo[1], v_lo[2]};
        if (d & 1) offset[axis] = v_hi[axis];
        b.offset = dmath::v3(offset[0], offset[1], offset[2]);
        b.size[0] = voxels[kAxisX[axis]];
        b.size[1] = voxels[kAxisY[axis]];
        b.size[2] = voxels[axis];
    }

    const float average_face_area =
        2.0f * float(voxels[0] * voxels[1] + voxels[0] * voxels[2] + voxels[1] * voxels[2]) / 6.0f;
    p.voxel = voxel;
    p.min_density = kMinDensity / 3.0f;
    p.min_cluster_coverage = kMinClusterCoverage;
    p.min_outer_cluster_coverage =
        kMinClusterCoverage < 0.5f * average_face_area ? kMinClusterCoverage : 0.5f * average_face_area;
}

bool belongs(const Surfel& s, uint32_t near_plane) { return s.z >= near_plane && s.min_ray_z <= near_plane; }

float face_area(const Cluster& c) { return float((c.hi[0] + 1 - c.lo[0]) * (c.hi[1] + 1 - c.lo[1])); }

bool is_valid(const Cluster& c, const Params& p)
{
    if (!c.surfels) return false;
    return c.weighted >= (c.near_plane == 0 ? p.min_outer_cluster_coverage : p.min_cluster_coverage) &&
           c.coverage / face_area(c) > p.min_density;
}

// All unassigned surfels a card with this near plane would see.
Cluster build_cluster(uint32_t near_plane, const Array<Surfel>& surfels, const Array<uint8_t>& assigned)
{
    Cluster c = {};
    c.near_plane = near_plane;
    for (uint32_t a = 0; a < 3; ++a) c.lo[a] = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < surfels.size(); ++i) {
        const Surfel& s = surfels[i];
        if (assigned[i] || !belongs(s, near_plane)) continue;
        const uint32_t at[3] = {s.x, s.y, s.z};
        for (uint32_t a = 0; a < 3; ++a) {
            if (at[a] < c.lo[a]) c.lo[a] = at[a];
            if (at[a] > c.hi[a]) c.hi[a] = at[a];
        }
        ++c.surfels;
        c.coverage += s.coverage;
        c.weighted += s.weighted;
    }
    return c;
}

bool commit_cluster(Array<Cluster>& clusters, const Array<Surfel>& surfels, Array<uint8_t>& assigned, const Cluster& c)
{
    for (uint32_t i = 0; i < surfels.size(); ++i)
        if (belongs(surfels[i], c.near_plane)) assigned[i] = 1;
    return clusters.push(c);
}

bool build_clusters(const CardGenParams& card, const Params& p, uint32_t depth, const Array<Surfel>& surfels,
                    Array<uint8_t>& assigned, Array<Cluster>& clusters)
{
    clusters.clear();
    if (!assigned.resize(surfels.size())) return false;
    for (uint32_t i = 0; i < assigned.size(); ++i) assigned[i] = 0;

    const Cluster outer = build_cluster(0, surfels, assigned);
    if (is_valid(outer, p) && !commit_cluster(clusters, surfels, assigned, outer)) return false;

    // Two-sided meshes are assumed to be foliage: a simple box projection.
    if (card.two_sided) return true;
    for (;;) {
        Cluster best = {};
        for (uint32_t near_plane = 1; near_plane < depth; ++near_plane) {
            const Cluster c = build_cluster(near_plane, surfels, assigned);
            if (is_valid(c, p) && c.weighted > best.weighted) best = c;
        }
        if (!is_valid(best, p)) return true;
        if (!commit_cluster(clusters, surfels, assigned, best)) return false;
    }
}

}  // namespace

ages_result generate_mesh_cards(Host host, const RayMesh& mesh, const float lo[3], const float hi[3],
                                const CardGenParams& card, ages_gi_card* out, uint32_t* out_count)
{
    *out_count = 0;
    if (!mesh.size()) return AGES_OK;

    // The bounds may not be empty (infinitely thin planes): at least 1 cm of margin.
    const float one_cm = card.units_per_cm;
    float b_lo[3], b_hi[3];
    for (uint32_t a = 0; a < 3; ++a) {
        const float center = 0.5f * (lo[a] + hi[a]);
        float extent = 0.5f * (hi[a] - lo[a]) + one_cm;
        if (extent < one_cm) extent = one_cm;
        b_lo[a] = center - extent;
        b_hi[a] = center + extent;
    }

    ages_vec3 directions[kHemisphereRays];
    hemisphere_samples(directions);

    Params p = {};
    Array<Sample> samples(host, AGES_MEM_TEMP);
    Array<Surfel> surfels[kNumDirections];
    for (auto& s : surfels) s.init(host, AGES_MEM_TEMP);

    // Limit the number of surfels: dense two-sided meshes make many more than walls.
    float max_voxels = kMaxVoxels;
    uint32_t total = 0;
    do {
        init_params(p, card, b_lo, b_hi, max_voxels);
        total = 0;
        for (uint32_t d = 0; d < kNumDirections; ++d) {
            if (!generate_surfels(mesh, card, p.basis[d], p.voxel, directions, samples, surfels[d]))
                return AGES_ERR_OUT_OF_MEMORY;
            total += surfels[d].size();
        }
        max_voxels *= 0.5f;
    } while (total > kTargetNumSurfels && max_voxels > 1.0f);

    Array<uint8_t> assigned(host, AGES_MEM_TEMP);
    Array<Cluster> clusters[kNumDirections];
    uint32_t count = 0;
    for (uint32_t d = 0; d < kNumDirections; ++d) {
        clusters[d].init(host, AGES_MEM_TEMP);
        if (!build_clusters(card, p, p.basis[d].size[2], surfels[d], assigned, clusters[d]))
            return AGES_ERR_OUT_OF_MEMORY;
        // Drop what the caller's area filter rejects, then sort by importance.
        if (card.min_area > 0.0f) {
            uint32_t kept = 0;
            for (uint32_t i = 0; i < clusters[d].size(); ++i)
                if (clusters[d][i].coverage * p.voxel * p.voxel >= card.min_area) clusters[d][kept++] = clusters[d][i];
            if (!clusters[d].resize(kept)) return AGES_ERR_OUT_OF_MEMORY;
        }
        heap_sort(clusters[d].data(), clusters[d].size(), [](const Cluster& a, const Cluster& b) {
            if (a.weighted != b.weighted) return a.weighted > b.weighted;
            for (uint32_t k = 0; k < 3; ++k)
                if (a.lo[k] + a.hi[k] != b.lo[k] + b.hi[k]) return a.lo[k] + a.hi[k] < b.lo[k] + b.hi[k];
            return false;
        });
        count += clusters[d].size();
    }

    // Limit the number of cards: drop the least covering last card of any direction.
    uint32_t kept[kNumDirections];
    for (uint32_t d = 0; d < kNumDirections; ++d) kept[d] = clusters[d].size();
    while (count > card.max_cards) {
        float smallest = __builtin_inff();
        uint32_t from = 0;
        for (uint32_t d = 0; d < kNumDirections; ++d) {
            if (kept[d] && clusters[d][kept[d] - 1].weighted < smallest) {
                smallest = clusters[d][kept[d] - 1].weighted;
                from = d;
            }
        }
        --kept[from];
        --count;
    }

    uint32_t written = 0;
    for (uint32_t d = 0; d < kNumDirections; ++d) {
        const Basis& b = p.basis[d];
        const uint32_t axis = d / 2;
        // The mesh bounds in this direction's voxel space.
        float local_lo[3], local_hi[3];
        const uint32_t mesh_axis[3] = {kAxisX[axis], kAxisY[axis], axis};
        const float sign_z = component(b.z, axis);
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t m = mesh_axis[k];
            const float sign = k == 2 ? sign_z : 1.0f;
            const float x = sign * (b_lo[m] - component(b.offset, m));
            const float y = sign * (b_hi[m] - component(b.offset, m));
            local_lo[k] = x < y ? x : y;
            local_hi[k] = x < y ? y : x;
        }
        for (uint32_t i = 0; i < kept[d]; ++i) {
            const Cluster& c = clusters[d][i];
            // Cover the voxels, with a half voxel margin for the near and far plane.
            float c_lo[3], c_hi[3];
            for (uint32_t k = 0; k < 3; ++k) {
                c_lo[k] = (float(c.lo[k]) - (k == 2 ? 0.5f : 0.0f)) * p.voxel;
                c_hi[k] = (float(c.hi[k]) + (k == 2 ? 1.5f : 1.0f)) * p.voxel;
                // Clamp to the mesh bounds, leaving a margin in depth.
                const float margin = k == 2 ? kMarginZCm * card.units_per_cm : 0.0f;
                if (c_lo[k] < local_lo[k] - margin) c_lo[k] = local_lo[k] - margin;
                if (c_hi[k] > local_hi[k] + margin) c_hi[k] = local_hi[k] + margin;
            }
            const ages_vec3 local = dmath::v3(0.5f * (c_lo[0] + c_hi[0]), 0.5f * (c_lo[1] + c_hi[1]), 0.5f * (c_lo[2] + c_hi[2]));
            float extent[3];
            for (uint32_t k = 0; k < 3; ++k) extent[mesh_axis[k]] = 0.5f * (c_hi[k] - c_lo[k]);

            ages_gi_card record = {};
            record.center = dmath::add(transform_vector(b, local), b.offset);
            record.direction = d;
            record.extent = dmath::v3(extent[0], extent[1], extent[2]);
            record.coverage = clamp_float(c.coverage / face_area(c), 0.0f, 1.0f);
            out[written++] = record;
        }
    }
    *out_count = written;
    return AGES_OK;
}

}  // namespace gi
}  // namespace ages
