// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The asset_cook and binding_cook table entries (ANY): check the host's desc,
// convert it to internal units and call the cook (epic/cook). They read only the
// context's host and units, so they may run on any thread.
#include <string.h>

#include "context.hpp"
#include "epic/cook/cook.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr uint32_t kMaxMaps = 32;
constexpr uint64_t kMaxIndices = uint64_t(AGES_CLOTH_MAX_PARTICLES) * 12;
constexpr uint64_t kMaxBlobSize = 1ull << 30;

// `count` elements of T at the view's stride are readable.
template <class T>
bool view_ok(const ages_cview& v, uint64_t max)
{
    return v.count <= max && (v.count == 0 || (v.data && v.stride >= sizeof(T)));
}

template <class T>
T read(const ages_cview& v, uint64_t i)
{
    T out;
    memcpy(&out, static_cast<const uint8_t*>(v.data) + i * v.stride, sizeof out);
    return out;
}

bool finite1(float f) { return __builtin_isfinite(f); }

ages_result read_points(const Units& units, const ages_cview& in, Array<Vec3>& out)
{
    if (!out.resize(uint32_t(in.count))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < out.size(); ++i) {
        const ages_vec3 p = read<ages_vec3>(in, i);
        if (!finite3(p)) return AGES_ERR_INVALID_ARG;
        out[i] = units.vec_in(p);
    }
    return AGES_OK;
}

ages_result read_directions(const ages_cview& in, Array<Vec3>& out)
{
    if (!out.resize(uint32_t(in.count))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < out.size(); ++i) {
        const ages_vec3 n = read<ages_vec3>(in, i);
        if (!finite3(n)) return AGES_ERR_INVALID_ARG;
        out[i] = Units::dir_in(n).get_safe_normal();
    }
    return AGES_OK;
}

ages_result read_indices(const ages_cview& in, uint32_t vertices, Array<int32_t>& out)
{
    if (!out.resize(uint32_t(in.count))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < out.size(); ++i) {
        const uint32_t v = read<uint32_t>(in, i);
        if (v >= vertices) return AGES_ERR_INVALID_ARG;
        out[i] = int32_t(v);
    }
    return AGES_OK;
}

// Weights normalized; unused slots zeroed so the blob bytes depend only on used ones.
ages_result read_influences(const ages_cview& in, uint32_t bone_count, Array<BoneInfluence>& out)
{
    if (!out.resize(uint32_t(in.count))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < out.size(); ++i) {
        const ages_cloth_influence src = read<ages_cloth_influence>(in, i);
        if (src.count < 1 || src.count > AGES_CLOTH_MAX_INFLUENCES) return AGES_ERR_INVALID_ARG;
        Real sum = 0;
        for (uint32_t k = 0; k < src.count; ++k) {
            if (src.bones[k] >= bone_count || !finite1(src.weights[k]) || src.weights[k] < 0) return AGES_ERR_INVALID_ARG;
            sum += src.weights[k];
        }
        if (!(sum > 0) || !finite1(sum)) return AGES_ERR_INVALID_ARG;
        BoneInfluence& dst = out[i];   // zero-filled by resize
        for (uint32_t k = 0; k < src.count; ++k) {
            dst.bones[k] = src.bones[k];
            dst.weights[k] = src.weights[k] / sum;
        }
        dst.count = int32_t(src.count);
    }
    return AGES_OK;
}

bool is_length_map(uint32_t target)
{
    return target == AGES_CLOTH_MAP_MAX_DISTANCE || target == AGES_CLOTH_MAP_BACKSTOP_DISTANCE
        || target == AGES_CLOTH_MAP_BACKSTOP_RADIUS;
}

ages_result read_maps(const Units& units, const ages_cview& in, uint32_t vertices, CookLod& lod)
{
    if (!view_ok<ages_cloth_weight_map_desc>(in, kMaxMaps)) return AGES_ERR_INVALID_ARG;
    const uint32_t count = uint32_t(in.count);
    ages_cloth_weight_map_desc maps[kMaxMaps] = {};
    uint32_t order[kMaxMaps] = {};
    for (uint32_t i = 0; i < count; ++i) {
        maps[i] = read<ages_cloth_weight_map_desc>(in, i);
        const int32_t target = maps[i].target;
        if (target < AGES_CLOTH_MAP_MAX_DISTANCE || target > AGES_CLOTH_MAP_TETHER_ENDS_MASK
            || maps[i].values.count != vertices || !view_ok<float>(maps[i].values, vertices))
            return AGES_ERR_INVALID_ARG;
        uint32_t at = i;
        while (at > 0 && maps[order[at - 1]].target > target) {
            order[at] = order[at - 1];
            --at;
        }
        if (at > 0 && maps[order[at - 1]].target == target) return AGES_ERR_INVALID_ARG;
        order[at] = i;
    }
    if (!lod.map_targets.resize(count) || !lod.maps.resize(count * vertices)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_cloth_weight_map_desc& m = maps[order[i]];
        const uint32_t target = uint32_t(m.target);
        lod.map_targets[i] = target;
        Real* out = lod.maps.data() + size_t(i) * vertices;
        for (uint32_t v = 0; v < vertices; ++v) {
            const float value = read<float>(m.values, v);
            if (!finite1(value)) return AGES_ERR_INVALID_ARG;
            if (is_length_map(target))
                out[v] = units.length_in(value);
            else
                out[v] = value < 0.f ? 0.f : (value > 1.f ? 1.f : value);
        }
    }
    return AGES_OK;
}

ages_result read_lod(Host host, const Units& units, const ages_cloth_lod_desc& desc, uint32_t bone_count, CookLod& out)
{
    if (desc.size < sizeof(desc) || desc.version != AGES_CLOTH_DESC_VERSION) return AGES_ERR_INVALID_ARG;
    const uint64_t n = desc.positions.count;
    if (n < 1 || n > AGES_CLOTH_MAX_PARTICLES || !view_ok<ages_vec3>(desc.positions, n)) return AGES_ERR_INVALID_ARG;
    if ((desc.normals.count != 0 && desc.normals.count != n) || !view_ok<ages_vec3>(desc.normals, n)
        || desc.indices.count < 3 || desc.indices.count % 3 || !view_ok<uint32_t>(desc.indices, kMaxIndices)
        || desc.influences.count != n || !view_ok<ages_cloth_influence>(desc.influences, n)
        || !view_ok<uint32_t>(desc.self_collision_vertices, n))
        return AGES_ERR_INVALID_ARG;

    ages_result r = read_points(units, desc.positions, out.positions);
    if (r == AGES_OK) r = read_directions(desc.normals, out.normals);
    if (r == AGES_OK) r = read_indices(desc.indices, uint32_t(n), out.indices);
    if (r == AGES_OK) r = read_influences(desc.influences, bone_count, out.influences);
    if (r == AGES_OK) r = read_maps(units, desc.weight_maps, uint32_t(n), out);
    if (r != AGES_OK) return r;

    // The self-collision set, stored ascending and unique.
    if (desc.self_collision_vertices.count) {
        Array<uint8_t> marked(host, AGES_MEM_TEMP);
        if (!marked.resize(uint32_t(n))) return AGES_ERR_OUT_OF_MEMORY;
        for (uint64_t i = 0; i < desc.self_collision_vertices.count; ++i) {
            const uint32_t v = read<uint32_t>(desc.self_collision_vertices, i);
            if (v >= n) return AGES_ERR_INVALID_ARG;
            marked[v] = 1;
        }
        for (uint32_t v = 0; v < uint32_t(n); ++v)
            if (marked[v] && !out.self_vertices.push(int32_t(v))) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

// The config's own conversions are Track A's; the cook needs these values only.
void read_config(const ages_cloth_config& c, AssetCookInput& in)
{
    in.config = &c;
    in.mass_mode = c.mass_mode;
    in.geodesic = c.use_geodesic_distance;
    in.uniform_mass = c.uniform_mass;
    in.total_mass = c.total_mass;
    in.density = Units::area_density_in(c.density);
    in.min_mass = c.min_per_particle_mass;
}

// The inverse of a bind pose, applied rotate, then translate, then scale
// (see make_skin_matrix).
ages_result invert_bind(const Units& units, const ages_transform& t, RigidTransform3& out)
{
    const ages_quat& q = t.rot;
    if (!finite1(q.x) || !finite1(q.y) || !finite1(q.z) || !finite1(q.w) || !finite3(t.pos) || !finite3(t.scale))
        return AGES_ERR_INVALID_ARG;
    const float length_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(length_sq > 1.e-8f) || !finite1(length_sq)) return AGES_ERR_INVALID_ARG;
    const float s = 1.f / __builtin_sqrtf(length_sq);
    out.rotation = Rotation3{-q.x * s, -q.y * s, -q.z * s, q.w * s};
    out.translation = out.rotation.rotate_vector(-units.vec_in(t.pos));
    const float scale[3] = {t.scale.x, t.scale.y, t.scale.z};
    for (int i = 0; i < 3; ++i) {
        if (!(scale[i] > 1.e-8f || scale[i] < -1.e-8f)) return AGES_ERR_INVALID_ARG;
        out.scale[i] = 1.f / scale[i];
    }
    return AGES_OK;
}

}  // namespace

void CookLod::init(Host host)
{
    positions.init(host, AGES_MEM_TEMP);
    normals.init(host, AGES_MEM_TEMP);
    indices.init(host, AGES_MEM_TEMP);
    influences.init(host, AGES_MEM_TEMP);
    map_targets.init(host, AGES_MEM_TEMP);
    maps.init(host, AGES_MEM_TEMP);
    self_vertices.init(host, AGES_MEM_TEMP);
}

const Real* CookLod::map(uint32_t target) const
{
    for (uint32_t i = 0; i < map_targets.size(); ++i)
        if (map_targets[i] == target) return maps.data() + size_t(i) * positions.size();
    return nullptr;
}

ages_result AGES_CALL cloth_asset_cook(ages_plugin_ctx* ctx, const ages_cloth_asset_cook_desc* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(*desc) || desc->version != AGES_CLOTH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    const uint32_t kFlags = AGES_CLOTH_COOK_NO_LOD_TRANSITIONS | AGES_CLOTH_COOK_SMOOTH_TRANSITIONS
        | AGES_CLOTH_COOK_MULTIPLE_INFLUENCES;
    if (!desc->lods || desc->lod_count < 1 || desc->lod_count > AGES_CLOTH_MAX_LODS || (desc->flags & ~kFlags)
        || !desc->bone_name_ids || !desc->bind_poses || desc->bone_count < 1 || desc->bone_count > AGES_CLOTH_MAX_BONES
        || desc->reference_bone >= desc->bone_count)
        return AGES_ERR_INVALID_ARG;

    const Host host = context_host(ctx);
    const Units& units = context_units(ctx);

    ages_cloth_config config;
    if (desc->config) {
        const ages_result r = validate_config(desc->config, &config);
        if (r != AGES_OK) return r;
    } else {
        fill_default_config(units, &config);
    }

    Array<RigidTransform3> binds(host, AGES_MEM_TEMP);
    if (!binds.resize(desc->bone_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t b = 0; b < desc->bone_count; ++b) {
        const ages_result r = invert_bind(units, desc->bind_poses[b], binds[b]);
        if (r != AGES_OK) return r;
    }

    AssetCookInput in;
    in.flags = desc->flags;
    in.bone_name_ids = desc->bone_name_ids;
    in.bone_count = desc->bone_count;
    in.reference_bone = desc->reference_bone;
    in.inverse_binds = binds.data();
    in.lod_count = desc->lod_count;
    read_config(config, in);
    for (uint32_t l = 0; l < desc->lod_count; ++l) {
        in.lods[l].init(host);
        const ages_result r = read_lod(host, units, desc->lods[l], desc->bone_count, in.lods[l]);
        if (r != AGES_OK) return r;
    }
    return cook_asset(host, in, out);
}

ages_result AGES_CALL cloth_binding_cook(ages_plugin_ctx* ctx, const ages_cloth_binding_cook_desc* desc,
                                         const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(*desc) || desc->version != AGES_CLOTH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    const uint32_t kFlags = AGES_CLOTH_BIND_MULTIPLE_INFLUENCES | AGES_CLOTH_BIND_SMOOTH_TRANSITIONS;
    const uint64_t vertices = desc->positions.count;
    if (!desc->asset_blob || desc->asset_blob_size < sizeof(BlobHeader) || desc->asset_blob_size > kMaxBlobSize
        || (desc->flags & ~kFlags) || vertices < 1 || vertices > AGES_CLOTH_MAX_RENDER_VERTICES
        || !view_ok<ages_vec3>(desc->positions, vertices) || desc->normals.count != vertices
        || !view_ok<ages_vec3>(desc->normals, vertices)
        || (desc->tangents.count != 0 && desc->tangents.count != vertices)
        || !view_ok<ages_cloth_vec4>(desc->tangents, vertices) || desc->indices.count % 3
        || !view_ok<uint32_t>(desc->indices, uint64_t(AGES_CLOTH_MAX_RENDER_VERTICES) * 12)
        || (desc->influences.count != 0 && desc->influences.count != vertices)
        || !view_ok<ages_cloth_influence>(desc->influences, vertices) || !finite1(desc->kernel_max_distance)
        || desc->kernel_max_distance < 0.f)
        return AGES_ERR_INVALID_ARG;

    const Host host = context_host(ctx);
    const Units& units = context_units(ctx);

    // The views need 16-byte alignment.
    const void* blob = desc->asset_blob;
    Array<uint8_t> copy(host, AGES_MEM_TEMP);
    if (reinterpret_cast<uintptr_t>(blob) & 15u) {
        // host->mem_alloc through Array gives the element alignment only, so align by hand.
        if (!copy.resize(uint32_t(desc->asset_blob_size) + 16u)) return AGES_ERR_OUT_OF_MEMORY;
        uint8_t* at = copy.data() + ((16u - (reinterpret_cast<uintptr_t>(copy.data()) & 15u)) & 15u);
        memcpy(at, blob, size_t(desc->asset_blob_size));
        blob = at;
    }
    AssetView asset;
    ages_result r = validate_asset(blob, desc->asset_blob_size, &asset);
    if (r != AGES_OK) return r;

    const uint32_t bone_count = uint32_t(asset.bone_names.count);
    Array<Vec3> positions(host, AGES_MEM_TEMP), normals(host, AGES_MEM_TEMP);
    Array<Vec4> tangents(host, AGES_MEM_TEMP);
    Array<int32_t> indices(host, AGES_MEM_TEMP);
    Array<BoneInfluence> influences(host, AGES_MEM_TEMP);
    r = read_points(units, desc->positions, positions);
    if (r == AGES_OK) r = read_directions(desc->normals, normals);
    if (r == AGES_OK) r = read_indices(desc->indices, uint32_t(vertices), indices);   // checked only
    if (r == AGES_OK) r = read_influences(desc->influences, bone_count, influences);
    if (r != AGES_OK) return r;
    if (!tangents.resize(uint32_t(desc->tangents.count))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < tangents.size(); ++i) {
        const ages_cloth_vec4 t = read<ages_cloth_vec4>(desc->tangents, i);
        if (!finite1(t.x) || !finite1(t.y) || !finite1(t.z) || !finite1(t.w)) return AGES_ERR_INVALID_ARG;
        const Vec3 d = Vec3(t.x, t.y, t.z).get_safe_normal();
        tangents[i] = Vec4{d.x, d.y, d.z, t.w < 0.f ? -1.f : 1.f};
    }

    BindingCookInput in;
    in.lod = desc->lod;
    in.flags = desc->flags;
    in.positions = View<const Vec3>{positions.data(), int32_t(positions.size())};
    in.normals = View<const Vec3>{normals.data(), int32_t(normals.size())};
    in.tangents = View<const Vec4>{tangents.data(), int32_t(tangents.size())};
    in.influences = View<const BoneInfluence>{influences.data(), int32_t(influences.size())};
    in.kernel_max_distance = units.length_in(desc->kernel_max_distance);
    return cook_binding(host, asset, in, out);
}

}  // namespace cloth
}  // namespace ages
