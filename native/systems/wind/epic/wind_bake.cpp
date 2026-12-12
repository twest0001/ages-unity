// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindMeshAnalyzer.cpp,
//           Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Public/DynamicWindSkeletalData.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Differences: assemblies, authored radius profiles, occlusion rays, projected
// area fits and modal data are left out; wood and leaf are told apart per
// connected set of a bone's triangles (welded by position) instead of per
// material section, unless the caller says which is which; bone chains follow
// the same-group child that reaches furthest.
#include "ages/epic/ages_wind_bake.hpp"

#include <string.h>

#include <algorithm>

#include "../src/wind_asset.hpp"
#include "ages/core/array.hpp"
#include "ages/core/blob.hpp"

namespace ages {
namespace wind {
namespace bake {
namespace {

constexpr double kSheetNetNormalFractionMin = 0.05;
constexpr double kTiny = 1e-12;

struct D3 {
    double x, y, z;
};
inline D3 add(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }  // AGES-AXIS-OK: component-wise
inline D3 sub(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }  // AGES-AXIS-OK: component-wise
inline D3 mul(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }  // AGES-AXIS-OK: component-wise
inline double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }  // AGES-AXIS-OK: dot product
inline D3 cross(D3 a, D3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }  // AGES-AXIS-OK: cross product
inline double length(D3 a) { return __builtin_sqrt(dot(a, a)); }
inline double dabs(double v) { return v < 0 ? -v : v; }
inline float to_float01(double v) { return float(v < 0 ? 0 : (v > 1 ? 1 : v)); }
inline ages_vec3 to_vec3(D3 a) { return {float(a.x), float(a.y), float(a.z)}; }  // AGES-AXIS-OK: component copy

struct Corner {
    uint32_t bone, vertex, triangle;
};

// A connected set of one bone's triangles.
struct Set {
    double area, volume;
    D3 net_normal, area_moment, volume_moment;
};

struct Bone {
    double wood_volume, wood_area, leaf_area, area;
    D3 volume_moment, area_moment, leaf_moment;  // relative to the bind position
    // After the per-bone pass:
    double mass, length, drag_area, phys_area;
    double sub_mass, sub_inertia, sub_drag, sub_phys, sub_leaf, reach;
    D3 sub_com_sum, sub_cop_sum;  // weighted absolute positions
    double dist_from_root, chain_length, chain_ratio;
    int32_t next;  // the child that continues this bone's chain, or -1
};

uint32_t find_root(uint32_t* parent, uint32_t i)
{
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

}  // namespace

ages_result build_skeleton(const ages::Host& host, const ages_wind_bake_input& in, float meters_per_unit,
                           const ages_vec3& up_axis, const ages_writer& out)
{
    const uint32_t bone_count = in.bone_count;
    const uint32_t triangle_count = in.index_count / 3u;
    const double unit = double(meters_per_unit);
    const D3 up = {up_axis.x, up_axis.y, up_axis.z};  // AGES-AXIS-OK: component copy of the caller's up axis

    ages::Array<D3> bind;
    ages::Array<Bone> bones;
    ages::Array<uint32_t> order, canonical, triangle_bone, link;
    ages::Array<Corner> corners;
    ages::Array<Set> sets;
    bind.init(host, AGES_MEM_GENERAL);
    bones.init(host, AGES_MEM_GENERAL);
    order.init(host, AGES_MEM_GENERAL);
    canonical.init(host, AGES_MEM_GENERAL);
    triangle_bone.init(host, AGES_MEM_GENERAL);
    link.init(host, AGES_MEM_GENERAL);
    corners.init(host, AGES_MEM_GENERAL);
    sets.init(host, AGES_MEM_GENERAL);
    if (!bind.resize(bone_count) || !bones.resize(bone_count) || !order.resize(in.vertex_count) ||
        !canonical.resize(in.vertex_count) || !triangle_bone.resize(triangle_count) || !link.resize(triangle_count) ||
        !corners.resize(triangle_count * 3u) || !sets.resize(triangle_count))
        return AGES_ERR_OUT_OF_MEMORY;

    for (uint32_t i = 0; i < bone_count; ++i) {
        const ages_vec3 p = in.bone_bind[i].pos;
        bind[i] = {p.x * unit, p.y * unit, p.z * unit};  // AGES-AXIS-OK: unit scale, all components
    }

    // Weld vertices by exact position so hard edges do not split a closed shell.
    const ages_vec3* positions = in.positions;
    const auto less = [positions](uint32_t a, uint32_t b) {
        const ages_vec3 p = positions[a], q = positions[b];
        if (p.x != q.x) return p.x < q.x;
        if (p.y != q.y) return p.y < q.y;
        if (p.z != q.z) return p.z < q.z;  // AGES-AXIS-OK: sort order only
        return a < b;
    };
    for (uint32_t i = 0; i < in.vertex_count; ++i) order[i] = i;
    std::sort(order.begin(), order.end(), less);
    for (uint32_t i = 0; i < in.vertex_count; ++i) {
        const uint32_t v = order[i];
        if (i) {
            const uint32_t u = order[i - 1];
            const ages_vec3 p = positions[v], q = positions[u];
            if (p.x == q.x && p.y == q.y && p.z == q.z) {  // AGES-AXIS-OK: equality of all components
                canonical[v] = canonical[u];
                continue;
            }
        }
        canonical[v] = v;
    }

    // A triangle belongs to the bone that dominates two or more of its corners.
    for (uint32_t t = 0; t < triangle_count; ++t) {
        const uint32_t* index = in.indices + t * 3u;
        const uint32_t a = in.vertex_bone[index[0]], b = in.vertex_bone[index[1]], c = in.vertex_bone[index[2]];
        triangle_bone[t] = b == c ? b : a;
        link[t] = t;
        for (uint32_t k = 0; k < 3u; ++k) corners[t * 3u + k] = {triangle_bone[t], canonical[index[k]], t};
    }
    std::sort(corners.begin(), corners.end(), [](const Corner& a, const Corner& b) {
        if (a.bone != b.bone) return a.bone < b.bone;
        if (a.vertex != b.vertex) return a.vertex < b.vertex;
        return a.triangle < b.triangle;
    });
    for (uint32_t i = 1; i < corners.size(); ++i) {
        if (corners[i].bone != corners[i - 1].bone || corners[i].vertex != corners[i - 1].vertex) continue;
        const uint32_t a = find_root(link.data(), corners[i - 1].triangle);
        const uint32_t b = find_root(link.data(), corners[i].triangle);
        if (a != b) link[a > b ? a : b] = a > b ? b : a;
    }

    // Accumulate area and signed volume per connected set, about the bone.
    for (uint32_t t = 0; t < triangle_count; ++t) {
        const uint32_t* index = in.indices + t * 3u;
        const D3 origin = bind[triangle_bone[t]];
        D3 q[3];
        for (uint32_t k = 0; k < 3u; ++k) {
            const ages_vec3 p = positions[index[k]];
            q[k] = sub({p.x * unit, p.y * unit, p.z * unit}, origin);  // AGES-AXIS-OK: unit scale, all components
        }
        const D3 normal = cross(sub(q[1], q[0]), sub(q[2], q[0]));
        const double area = 0.5 * length(normal);
        const D3 centroid = mul(add(add(q[0], q[1]), q[2]), 1.0 / 3.0);
        const double volume = dot(q[0], cross(q[1], q[2])) / 6.0;
        Set& s = sets[find_root(link.data(), t)];
        const uint8_t material = in.triangle_material ? in.triangle_material[t] : uint8_t(AGES_WIND_TRIANGLE_AUTO);
        if (material == AGES_WIND_TRIANGLE_AUTO) {
            s.area += area;
            s.net_normal = add(s.net_normal, mul(normal, 0.5));
            s.area_moment = add(s.area_moment, mul(centroid, area));
            s.volume += volume;
            s.volume_moment = add(s.volume_moment, mul(add(add(q[0], q[1]), q[2]), volume / 4.0));
        } else {
            Bone& bone = bones[triangle_bone[t]];
            if (material == AGES_WIND_TRIANGLE_LEAF) {
                const double leaf = area * double(in.leaf_double_sided_factor);
                bone.leaf_area += leaf;
                bone.leaf_moment = add(bone.leaf_moment, mul(centroid, leaf));
                bone.area += leaf;
                bone.area_moment = add(bone.area_moment, mul(centroid, leaf));
            } else {
                bone.wood_area += area;
                bone.area += area;
                bone.area_moment = add(bone.area_moment, mul(centroid, area));
                bone.wood_volume += volume;
                bone.volume_moment = add(bone.volume_moment, mul(add(add(q[0], q[1]), q[2]), volume / 4.0));
            }
        }
    }
    for (uint32_t t = 0; t < triangle_count; ++t) {
        const Set& s = sets[t];
        if (!(s.area > kTiny)) continue;
        Bone& bone = bones[triangle_bone[t]];
        // An open surface makes the volume depend on the origin: that is a leaf.
        if (length(s.net_normal) / s.area < kSheetNetNormalFractionMin && dabs(s.volume) > kTiny) {
            const double sign = s.volume < 0 ? -1.0 : 1.0;  // either winding
            bone.wood_area += s.area;
            bone.area += s.area;
            bone.area_moment = add(bone.area_moment, s.area_moment);
            bone.wood_volume += s.volume * sign;
            bone.volume_moment = add(bone.volume_moment, mul(s.volume_moment, sign));
        } else {
            const double factor = double(in.leaf_double_sided_factor);
            bone.leaf_area += s.area * factor;
            bone.leaf_moment = add(bone.leaf_moment, mul(s.area_moment, factor));
            bone.area += s.area * factor;
            bone.area_moment = add(bone.area_moment, mul(s.area_moment, factor));
        }
    }

    // Per-bone mass, centres and drag area, stored as weighted absolute sums.
    const double radius = double(in.min_bone_radius_m);
    for (uint32_t i = 0; i < bone_count; ++i) {
        Bone& b = bones[i];
        const int32_t parent = in.bone_parent[i];
        const double segment = parent < 0 ? 0.0 : length(sub(bind[i], bind[uint32_t(parent)]));
        b.length = segment > 0.01 ? segment : 0.01;
        b.phys_area = b.area;
        b.drag_area = b.area * double(in.self_occlusion_scale);

        const D3 area_centroid = b.area > kTiny ? mul(b.area_moment, 1.0 / b.area) : D3{0, 0, 0};
        const D3 leaf_centroid = b.leaf_area > kTiny ? mul(b.leaf_moment, 1.0 / b.leaf_area) : area_centroid;
        double reliable = 0.1 * 0.5 * b.wood_area * radius;
        if (reliable < kTiny) reliable = kTiny;
        const double volume = dabs(b.wood_volume) > reliable ? dabs(b.wood_volume) : 0.0;
        const D3 wood_centroid = volume > 0 ? mul(b.volume_moment, 1.0 / b.wood_volume) : area_centroid;

        const double wood_mass = double(in.density_kg_m3) * volume;
        const double leaf_mass = double(in.leaf_areal_density_kg_m2) * b.leaf_area;
        const double geometry_mass = wood_mass + leaf_mass;
        const D3 com = geometry_mass > kTiny
                           ? mul(add(mul(wood_centroid, wood_mass), mul(leaf_centroid, leaf_mass)), 1.0 / geometry_mass)
                           : area_centroid;
        const double min_mass = double(in.density_kg_m3) * 3.14159265358979323846 * radius * radius * b.length;
        b.mass = geometry_mass > min_mass ? geometry_mass : min_mass;

        b.sub_mass = b.mass;
        b.sub_drag = b.drag_area;
        b.sub_phys = b.phys_area;
        b.sub_leaf = b.leaf_area;
        b.sub_inertia = b.mass * b.length * b.length / 12.0;  // a rod
        b.sub_com_sum = mul(add(bind[i], com), b.mass);
        b.sub_cop_sum = mul(add(bind[i], area_centroid), b.drag_area);
        b.reach = 0.0;
        b.next = -1;
    }

    // Bottom-up: parallel axis about the combined centre of mass.
    for (uint32_t i = bone_count; i-- > 1u;) {
        const int32_t parent = in.bone_parent[i];
        Bone& c = bones[i];
        Bone& p = bones[uint32_t(parent)];
        const double mass = p.sub_mass + c.sub_mass;
        if (mass > kTiny) {
            const D3 sum = add(p.sub_com_sum, c.sub_com_sum);
            const D3 com = mul(sum, 1.0 / mass);
            const D3 pc = p.sub_mass > kTiny ? mul(p.sub_com_sum, 1.0 / p.sub_mass) : com;
            const D3 cc = c.sub_mass > kTiny ? mul(c.sub_com_sum, 1.0 / c.sub_mass) : com;
            p.sub_inertia += p.sub_mass * dot(sub(pc, com), sub(pc, com)) + c.sub_inertia +
                             c.sub_mass * dot(sub(cc, com), sub(cc, com));
            p.sub_mass = mass;
            p.sub_com_sum = sum;
        }
        p.sub_drag += c.sub_drag;
        p.sub_phys += c.sub_phys;
        p.sub_leaf += c.sub_leaf;
        p.sub_cop_sum = add(p.sub_cop_sum, c.sub_cop_sum);
        if (in.bone_group[i] == in.bone_group[uint32_t(parent)]) {
            const double reach = c.length + c.reach;
            if (reach > p.reach) p.reach = reach;
            // Ties go to the lowest index: children are visited from the highest.
            if (p.next < 0 || reach >= bones[uint32_t(p.next)].length + bones[uint32_t(p.next)].reach)
                p.next = int32_t(i);
        }
    }

    // Chains and path lengths, root to tips.
    for (uint32_t i = 0; i < bone_count; ++i) {
        const int32_t parent = in.bone_parent[i];
        const bool same = parent >= 0 && in.bone_group[uint32_t(parent)] == in.bone_group[i];
        bones[i].dist_from_root = (same ? bones[uint32_t(parent)].dist_from_root : 0.0) + bones[i].length;
    }
    for (uint32_t i = 0; i < bone_count; ++i) {
        const int32_t parent = in.bone_parent[i];
        const bool continues = parent >= 0 && bones[uint32_t(parent)].next == int32_t(i);
        if (continues) continue;  // not the origin of a chain
        uint32_t count = 1;
        double arc = 0;
        for (int32_t k = bones[i].next; k >= 0; k = bones[uint32_t(k)].next) {
            arc += bones[uint32_t(k)].length;
            ++count;
        }
        uint32_t index = 0;
        for (int32_t k = int32_t(i); k >= 0; k = bones[uint32_t(k)].next, ++index) {
            bones[uint32_t(k)].chain_length = arc;
            bones[uint32_t(k)].chain_ratio = count > 1 ? double(index) / double(count - 1) : 0.0;
        }
    }

    // Extents from the root.
    const D3 root = bind[0];
    double height = 0, bounds = 0;
    const auto extend = [&](D3 p) {
        const D3 d = sub(p, root);
        const double h = dot(d, up), r = length(d);
        if (h > height) height = h;
        if (r > bounds) bounds = r;
    };
    for (uint32_t i = 0; i < bone_count; ++i) extend(bind[i]);
    for (uint32_t i = 0; i < in.vertex_count; ++i)
        extend({positions[i].x * unit, positions[i].y * unit, positions[i].z * unit});  // AGES-AXIS-OK: unit scale, all components

    ages::Array<uint8_t> blob;
    blob.init(host, AGES_MEM_GENERAL);
    const uint32_t size = uint32_t(sizeof(AssetHeader) + bone_count * sizeof(AssetBone));
    if (!blob.resize(size)) return AGES_ERR_OUT_OF_MEMORY;

    double total_mass = 0, total_drag = 0;
    for (uint32_t i = 0; i < bone_count; ++i) {
        const Bone& b = bones[i];
        const int32_t parent = in.bone_parent[i];
        total_mass += b.mass;
        total_drag += b.drag_area;

        AssetBone a;
        memset(&a, 0, sizeof(a));
        a.parent = parent;
        a.group = in.bone_group[i];
        a.chain_ratio = to_float01(b.chain_ratio);
        a.chain_length_m = float(b.chain_length);
        a.bind_pos_m = to_vec3(bind[i]);
        a.segment_length_m = parent < 0 ? 0.0f : float(length(sub(bind[i], bind[uint32_t(parent)])));
        const ages_quat q = in.bone_bind[i].rot;
        const double norm = __builtin_sqrt(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w);  // AGES-AXIS-OK: quaternion norm
        a.bind_rot = {float(q.x / norm), float(q.y / norm), float(q.z / norm), float(q.w / norm)};  // AGES-AXIS-OK: quaternion copy
        a.longest_path_m = float(b.dist_from_root + b.reach);
        a.subtree_mass_kg = float(b.sub_mass);
        a.subtree_inertia_com = float(b.sub_inertia);
        a.subtree_drag_area_m2 = float(b.sub_drag);
        if (b.sub_mass > kTiny) a.subtree_com_offset_m = to_vec3(sub(mul(b.sub_com_sum, 1.0 / b.sub_mass), bind[i]));
        if (b.sub_drag > kTiny) a.subtree_cop_offset_m = to_vec3(sub(mul(b.sub_cop_sum, 1.0 / b.sub_drag), bind[i]));
        a.subtree_leaf_fraction = to_float01(b.sub_phys > kTiny ? b.sub_leaf / b.sub_phys : 0.0);
        a.height_ratio = to_float01(height > kTiny ? dot(sub(bind[i], root), up) / height : 0.0);
        memcpy(blob.data() + sizeof(AssetHeader) + i * sizeof(AssetBone), &a, sizeof(a));
    }

    AssetHeader header;
    memset(&header, 0, sizeof(header));
    header.magic = kAssetMagic;
    header.version = kAssetVersion;
    header.total_size = size;
    header.bone_count = bone_count;
    header.group_count = in.group_count;
    header.height_m = float(height);
    header.bounds_radius_m = float(bounds);
    header.mass_kg = float(total_mass);
    header.drag_area_m2 = float(total_drag);
    header.crc32 = ages::crc32(blob.data() + sizeof(AssetHeader), size - sizeof(AssetHeader));
    memcpy(blob.data(), &header, sizeof(header));

    // Absurd inputs can overflow to infinity: never write a blob we would refuse.
    if (asset_validate(blob.data(), size) != AGES_OK) return AGES_ERR_INVALID_ARG;
    return out.write(out.user, blob.data(), size);
}

}  // namespace bake
}  // namespace wind
}  // namespace ages
