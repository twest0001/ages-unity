// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Ragdoll assets: cook, validation (shared by cook and register, since blobs are
// untrusted) and the registry.
#include "physanim_internal.hpp"

namespace ages {
namespace physanim {
namespace {

constexpr uint32_t kArrayCount = 13;

// Element size and count of each array, in AssetView order.
void array_layout(const AssetCounts& n, uint64_t size[kArrayCount], uint64_t count[kArrayCount])
{
    const uint64_t s[kArrayCount] = {4, sizeof(ages_transform), 4, sizeof(ages_physanim_body_def),
                                     sizeof(ages_physanim_shape_def), sizeof(ages_physanim_joint_def),
                                     sizeof(ages_physanim_control_def), 4, 4, sizeof(ages_physanim_profile_def),
                                     sizeof(ages_physanim_control_update), sizeof(ages_physanim_modifier_update), 4};
    const uint64_t c[kArrayCount] = {n.bone_count, n.bone_count, n.bone_count, n.body_count, n.shape_count,
                                     n.joint_count, n.control_count, n.control_set_count, n.body_set_count,
                                     n.profile_count, n.control_update_count, n.modifier_update_count,
                                     uint64_t(n.disabled_pair_count) * 2u};
    memcpy(size, s, sizeof(s));
    memcpy(count, c, sizeof(c));
}

void array_pointers(const AssetView& v, const void* out[kArrayCount])
{
    const void* p[kArrayCount] = {v.parents, v.ref_model, v.bone_name_ids, v.bodies, v.shapes, v.joints, v.controls,
                                  v.control_set_names, v.body_set_names, v.profiles, v.control_updates,
                                  v.modifier_updates, v.disabled_pairs};
    memcpy(out, p, sizeof(p));
}

uint64_t padded(uint64_t n) { return (n + 7u) & ~uint64_t(7); }

bool counts_ok(const AssetCounts& n)
{
    return n.bone_count >= 1 && n.bone_count <= AGES_ANIM_MAX_BONES && n.body_count >= 1 &&
           n.body_count <= AGES_PHYSANIM_MAX_BODIES && n.shape_count <= AGES_PHYSANIM_MAX_SHAPES &&
           n.joint_count <= AGES_PHYSANIM_MAX_JOINTS && n.control_count <= AGES_PHYSANIM_MAX_CONTROLS &&
           n.profile_count <= AGES_PHYSANIM_MAX_PROFILES &&
           n.control_update_count <= AGES_PHYSANIM_MAX_PROFILE_UPDATES &&
           n.modifier_update_count <= AGES_PHYSANIM_MAX_PROFILE_UPDATES &&
           n.disabled_pair_count <= AGES_PHYSANIM_MAX_BODIES * AGES_PHYSANIM_MAX_BODIES / 2 &&
           n.control_set_count <= AGES_PHYSANIM_MAX_SETS && n.body_set_count <= AGES_PHYSANIM_MAX_SETS && n.flags == 0;
}

bool set_mask_ok(uint64_t mask, uint32_t set_count) { return set_count >= 64 || (mask >> set_count) == 0; }

// Is body `ancestor`'s bone a proper ancestor of body `child`'s bone?
bool is_ancestor(const AssetView& v, int32_t ancestor, int32_t child)
{
    const int32_t target = v.bodies[ancestor].bone;
    for (int32_t b = v.parents[v.bodies[child].bone]; b >= 0; b = v.parents[b])
        if (b == target) return true;
    return false;
}

const char* validate(const AssetView& v)
{
    const AssetCounts& n = v.n;
    if (!counts_ok(n)) return "counts";
    for (uint32_t i = 0; i < n.bone_count; ++i) {
        if (v.parents[i] < -1 || v.parents[i] >= int32_t(i)) return "bone order";
        if (!finite(v.ref_model[i])) return "reference pose";
    }
    int32_t previous_bone = -1;
    for (uint32_t i = 0; i < n.body_count; ++i) {
        const ages_physanim_body_def& b = v.bodies[i];
        if (b.bone <= previous_bone || b.bone >= int32_t(n.bone_count)) return "body bone order";
        previous_bone = b.bone;
        if (b.movement != AGES_PHYSANIM_MOVEMENT_KINEMATIC && b.movement != AGES_PHYSANIM_MOVEMENT_SIMULATED)
            return "body movement";
        if (b.shape_count == 0 || b.first_shape > n.shape_count || b.shape_count > n.shape_count - b.first_shape)
            return "body shapes";
        if (!finite(b.mass) || b.mass < 0.0f || !finite(b.physics_blend_weight) || !finite(b.gravity_multiplier) ||
            !finite(b.linear_damping) || !finite(b.angular_damping) || !finite(b.center_of_mass))
            return "body values";
        if (!set_mask_ok(b.set_mask, n.body_set_count)) return "body sets";
    }
    for (uint32_t i = 0; i < n.shape_count; ++i) {
        const ages_physanim_shape_def& s = v.shapes[i];
        if (s.geom != AGES_PHYS_GEOM_SPHERE && s.geom != AGES_PHYS_GEOM_BOX && s.geom != AGES_PHYS_GEOM_CAPSULE &&
            s.geom != AGES_PHYS_GEOM_CONVEX)
            return "shape kind";
        if (!finite(s.local) || !finite(s.p0) || !finite(s.p1) || !finite(s.radius) || !finite(s.margin) ||
            s.radius < 0.0f)
            return "shape values";
    }
    const int32_t bodies = int32_t(n.body_count);
    for (uint32_t i = 0; i < n.joint_count; ++i) {
        const ages_physanim_joint_def& j = v.joints[i];
        if (j.child_body < 0 || j.child_body >= bodies || j.parent_body < 0 || j.parent_body >= bodies)
            return "joint bodies";
        if (!is_ancestor(v, j.parent_body, j.child_body)) return "joint parent is not an ancestor";
        for (int k = 0; k < 3; ++k)
            if (j.linear_motion[k] < 0 || j.linear_motion[k] > AGES_PHYS_MOTION_LOCKED || j.angular_motion[k] < 0 ||
                j.angular_motion[k] > AGES_PHYS_MOTION_LOCKED)
                return "joint motion";
        if (!finite(j.frame_child) || !finite(j.frame_parent) || !finite(j.linear_limit) || !finite(j.angular_limits))
            return "joint values";
    }
    for (uint32_t i = 0; i < n.control_count; ++i) {
        const ages_physanim_control_def& c = v.controls[i];
        if (c.child_body < 0 || c.child_body >= bodies || c.parent_body < -1 || c.parent_body >= bodies ||
            c.parent_body == c.child_body)
            return "control bodies";
        if (c.parent_body >= 0 && !is_ancestor(v, c.parent_body, c.child_body)) return "control parent is not an ancestor";
        if (!set_mask_ok(c.set_mask, n.control_set_count)) return "control sets";
        if (!data_finite(c.data)) return "control values";
        for (uint32_t k = 0; k < i; ++k)
            if (v.controls[k].name_id == c.name_id) return "duplicate control name";
    }
    for (uint32_t i = 0; i < n.profile_count; ++i) {
        const ages_physanim_profile_def& p = v.profiles[i];
        if (p.name_id == 0 || p.first_control_update > n.control_update_count ||
            p.control_update_count > n.control_update_count - p.first_control_update ||
            p.first_modifier_update > n.modifier_update_count ||
            p.modifier_update_count > n.modifier_update_count - p.first_modifier_update)
            return "profile ranges";
    }
    for (uint32_t i = 0; i < n.control_update_count; ++i)
        if (!data_finite(v.control_updates[i].data)) return "profile control values";
    for (uint32_t i = 0; i < n.modifier_update_count; ++i)
        if (!modifier_valid(v.modifier_updates[i].data)) return "profile modifier values";
    for (uint64_t i = 0; i < uint64_t(n.disabled_pair_count) * 2u; ++i)
        if (v.disabled_pairs[i] >= n.body_count) return "disabled pair";
    return nullptr;
}

// 64-bit FNV-1a.
uint64_t hash64(const uint8_t* data, uint64_t size)
{
    uint64_t h = 14695981039346656037ull;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ data[i]) * 1099511628211ull;
    return h;
}

// Point the view into an 8-aligned blob; checks every size.
ages_result parse(const uint8_t* blob, uint64_t size, AssetView* out)
{
    if (size < sizeof(ages_asset_header) + sizeof(AssetCounts)) return AGES_ERR_CORRUPT_DATA;
    ages_asset_header header;
    memcpy(&header, blob, sizeof(header));
    if (header.magic != AGES_PHYSANIM_ASSET_RAGDOLL) return AGES_ERR_CORRUPT_DATA;
    if (header.version != AGES_PHYSANIM_RAGDOLL_BLOB_VERSION) return AGES_ERR_VERSION;
    if (header.total_size != size ||
        header.content_hash != hash64(blob + sizeof(header), size - sizeof(header)))
        return AGES_ERR_CORRUPT_DATA;
    memcpy(&out->n, blob + sizeof(header), sizeof(AssetCounts));
    if (!counts_ok(out->n)) return AGES_ERR_CORRUPT_DATA;
    uint64_t sizes[kArrayCount], counts[kArrayCount];
    array_layout(out->n, sizes, counts);
    const uint8_t* at[kArrayCount];
    uint64_t offset = sizeof(header) + sizeof(AssetCounts);
    for (uint32_t i = 0; i < kArrayCount; ++i) {
        const uint64_t bytes = padded(sizes[i] * counts[i]);
        if (bytes > size - offset) return AGES_ERR_CORRUPT_DATA;
        at[i] = blob + offset;
        offset += bytes;
    }
    if (offset != size) return AGES_ERR_CORRUPT_DATA;
    out->parents = reinterpret_cast<const int32_t*>(at[0]);
    out->ref_model = reinterpret_cast<const ages_transform*>(at[1]);
    out->bone_name_ids = reinterpret_cast<const uint32_t*>(at[2]);
    out->bodies = reinterpret_cast<const ages_physanim_body_def*>(at[3]);
    out->shapes = reinterpret_cast<const ages_physanim_shape_def*>(at[4]);
    out->joints = reinterpret_cast<const ages_physanim_joint_def*>(at[5]);
    out->controls = reinterpret_cast<const ages_physanim_control_def*>(at[6]);
    out->control_set_names = reinterpret_cast<const uint32_t*>(at[7]);
    out->body_set_names = reinterpret_cast<const uint32_t*>(at[8]);
    out->profiles = reinterpret_cast<const ages_physanim_profile_def*>(at[9]);
    out->control_updates = reinterpret_cast<const ages_physanim_control_update*>(at[10]);
    out->modifier_updates = reinterpret_cast<const ages_physanim_modifier_update*>(at[11]);
    out->disabled_pairs = reinterpret_cast<const uint32_t*>(at[12]);
    return validate(*out) ? AGES_ERR_CORRUPT_DATA : AGES_OK;
}

}  // namespace

int32_t find_asset(const ages_plugin_ctx* ctx, ages_asset_id id)
{
    uint32_t lo = 0, hi = ctx->assets.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (ctx->assets[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo < ctx->assets.size() && ctx->assets[lo]->id == id ? int32_t(lo) : -1;
}

ages_result AGES_CALL ragdoll_cook(ages_plugin_ctx* ctx, const ages_physanim_ragdoll_desc* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_PHYSANIM_RAGDOLL_DESC_VERSION) return AGES_ERR_VERSION;
    AssetView v = {};
    AssetCounts& n = v.n;
    n.skeleton_hash = desc->skeleton_hash;
    n.bone_count = desc->bone_count;
    n.body_count = desc->body_count;
    n.shape_count = desc->shape_count;
    n.joint_count = desc->joint_count;
    n.control_count = desc->control_count;
    n.profile_count = desc->profile_count;
    n.control_update_count = desc->control_update_count;
    n.modifier_update_count = desc->modifier_update_count;
    n.disabled_pair_count = desc->disabled_pair_count;
    n.control_set_count = desc->control_set_count;
    n.body_set_count = desc->body_set_count;
    n.flags = desc->flags;
    n.filter = desc->filter;
    v.parents = desc->parents;
    v.ref_model = desc->ref_model;
    v.bone_name_ids = desc->bone_name_ids;
    v.bodies = desc->bodies;
    v.shapes = desc->shapes;
    v.joints = desc->joints;
    v.controls = desc->controls;
    v.control_set_names = desc->control_set_names;
    v.body_set_names = desc->body_set_names;
    v.profiles = desc->profiles;
    v.control_updates = desc->control_updates;
    v.modifier_updates = desc->modifier_updates;
    v.disabled_pairs = desc->disabled_pairs;
    if (!counts_ok(n)) return AGES_ERR_INVALID_ARG;

    uint64_t sizes[kArrayCount], counts[kArrayCount];
    array_layout(n, sizes, counts);
    const void* arrays[kArrayCount];
    array_pointers(v, arrays);
    uint64_t total = sizeof(ages_asset_header) + sizeof(AssetCounts);
    for (uint32_t i = 0; i < kArrayCount; ++i) {
        if (counts[i] && !arrays[i]) return AGES_ERR_INVALID_ARG;
        total += padded(sizes[i] * counts[i]);
    }
    if (const char* why = validate(v)) {
        ctx->host.logf(AGES_LOG_ERROR, kLog, "ragdoll_cook: %s", why);
        return AGES_ERR_INVALID_ARG;
    }

    Array<uint8_t> blob(ctx->host, AGES_MEM_TEMP);
    if (total > 0x7FFFFFFFu || !blob.resize(uint32_t(total))) return AGES_ERR_OUT_OF_MEMORY;  // zero filled
    uint64_t offset = sizeof(ages_asset_header);
    memcpy(blob.data() + offset, &n, sizeof(n));
    offset += sizeof(n);
    for (uint32_t i = 0; i < kArrayCount; ++i) {
        if (counts[i]) memcpy(blob.data() + offset, arrays[i], size_t(sizes[i] * counts[i]));
        offset += padded(sizes[i] * counts[i]);
    }
    ages_asset_header header = {};
    header.magic = AGES_PHYSANIM_ASSET_RAGDOLL;
    header.version = AGES_PHYSANIM_RAGDOLL_BLOB_VERSION;
    header.total_size = total;
    header.content_hash = hash64(blob.data() + sizeof(header), total - sizeof(header));
    memcpy(blob.data(), &header, sizeof(header));
    return out->write(out->user, blob.data(), total);
}

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* data, uint64_t size,
                                     uint32_t flags)
{
    (void)flags;  // the blob is always copied, which satisfies both ownership modes
    if (!ctx || !id || !data || size > 0x7FFFFFFFu) return AGES_ERR_INVALID_ARG;
    if (find_asset(ctx, id) >= 0 || ctx->assets.size() >= AGES_PHYSANIM_MAX_ASSETS) return AGES_ERR_STATE;
    uint8_t* copy = static_cast<uint8_t*>(ctx->host.alloc_bytes(size, 8, AGES_MEM_ASSET));
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, data, size_t(size));
    AssetView view = {};
    ages_result r = parse(copy, size, &view);
    Asset* asset = r == AGES_OK ? ctx->host.create<Asset>() : nullptr;
    if (r == AGES_OK && !asset) r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) {
        ctx->host.free(copy);
        return r;
    }
    ages_asset_header header;
    memcpy(&header, copy, sizeof(header));
    asset->id = id;
    asset->blob = copy;
    asset->size = size;
    asset->content_hash = header.content_hash;
    asset->ref_count = 0;
    asset->view = view;
    uint32_t at = 0;
    while (at < ctx->assets.size() && ctx->assets[at]->id < id) ++at;
    if (!ctx->assets.insert(at, asset)) {
        ctx->host.free(copy);
        ctx->host.destroy(asset);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    // Instances index into the sorted list.
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        Instance* inst = ctx->instance_data[ctx->instances.index_at(i)];
        if (inst->asset_index >= at) ++inst->asset_index;
    }
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const int32_t at = find_asset(ctx, id);
    if (at < 0) return AGES_ERR_NOT_FOUND;
    Asset* asset = ctx->assets[uint32_t(at)];
    if (asset->ref_count) return AGES_ERR_STATE;
    ctx->host.free(asset->blob);
    ctx->host.destroy(asset);
    ctx->assets.remove_at(uint32_t(at));
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        Instance* inst = ctx->instance_data[ctx->instances.index_at(i)];
        if (inst->asset_index > uint32_t(at)) --inst->asset_index;
    }
    return AGES_OK;
}

ages_result AGES_CALL ragdoll_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_physanim_ragdoll_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_PHYSANIM_RAGDOLL_INFO_VERSION) return AGES_ERR_VERSION;
    const int32_t at = find_asset(ctx, id);
    if (at < 0) return AGES_ERR_NOT_FOUND;
    const Asset& a = *ctx->assets[uint32_t(at)];
    const AssetCounts& n = a.view.n;
    out->skeleton_hash = n.skeleton_hash;
    out->content_hash = a.content_hash;
    out->bone_count = n.bone_count;
    out->body_count = n.body_count;
    out->shape_count = n.shape_count;
    out->joint_count = n.joint_count;
    out->control_count = n.control_count;
    out->profile_count = n.profile_count;
    out->control_set_count = n.control_set_count;
    out->body_set_count = n.body_set_count;
    return AGES_OK;
}

void free_assets(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        ctx->host.free(ctx->assets[i]->blob);
        ctx->host.destroy(ctx->assets[i]);
    }
    ctx->assets.clear();
}

}  // namespace physanim
}  // namespace ages
