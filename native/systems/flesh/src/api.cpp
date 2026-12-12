// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The function table: validation of everything the host passes, then tracks A and B.
#include "context.hpp"

#include <string.h>

#include "fmath.hpp"

namespace ages {
namespace flesh {
namespace {

bool finite(float v) { return v - v == 0.0f; }
bool finite(ages_vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool finite(const ages_quat& q) { return finite(q.x) && finite(q.y) && finite(q.z) && finite(q.w); }
bool finite(const ages_transform& t) { return finite(t.rot) && finite(t.pos) && finite(t.scale); }

float clamped(float v, float lo, float hi, float fallback)
{
    if (!finite(v)) return fallback;
    return v < lo ? lo : v > hi ? hi : v;
}

uint32_t clamped(uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

ages_flesh_params default_params()
{
    ages_flesh_params p{};
    p.size = sizeof(p);
    p.version = AGES_FLESH_DESC_VERSION;
    p.substeps = 4;
    p.iterations = 2;
    p.stiffness_scale = 1.0f;
    p.damping = 0.01f;
    p.friction = 0.2f;
    return p;
}

ages_flesh_params sanitize(const ages_flesh_params& in)
{
    ages_flesh_params p = in;
    p.size = sizeof(p);
    p.version = AGES_FLESH_DESC_VERSION;
    p.substeps = clamped(p.substeps, 1u, AGES_FLESH_MAX_SUBSTEPS);
    p.iterations = clamped(p.iterations, 1u, AGES_FLESH_MAX_ITERATIONS);
    p.stiffness_scale = clamped(p.stiffness_scale, 1e-4f, 1e4f, 1.0f);
    p.damping = clamped(p.damping, 0.0f, 1.0f, 0.01f);
    p.local_damping = clamped(p.local_damping, 0.0f, 1.0f, 0.0f);
    p.collision_thickness = clamped(p.collision_thickness, 0.0f, 1e6f, 0.0f);
    p.friction = clamped(p.friction, 0.0f, 1.0f, 0.2f);
    return p;
}

ages_result AGES_CALL params_default(ages_plugin_ctx*, ages_flesh_params* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = default_params();
    return AGES_OK;
}

ages_result AGES_CALL material_default(ages_plugin_ctx*, ages_flesh_material* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = ages_flesh_material{1e5f, 0.45f, 1000.0f, 0.0f};
    return AGES_OK;
}

ages_result AGES_CALL muscle_default(ages_plugin_ctx*, ages_flesh_muscle_desc* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = ages_flesh_muscle_desc{};
    out->fiber_length_ratio_at_max = 0.5f;
    out->length_ratio_threshold = 0.75f;
    out->contraction_volume_scale = 1.0f;
    out->inflation_volume_scale = 1.0f;
    return AGES_OK;
}

ages_result AGES_CALL api_tetrahedralize(ages_plugin_ctx* ctx, const ages_flesh_tetrahedralize_desc* desc,
                                         const ages_view* out_positions, uint32_t* out_vertex_count,
                                         const ages_view* out_tets, uint32_t* out_tet_count)
{
    if (!ctx || !desc || !out_positions || !out_tets) return AGES_ERR_INVALID_ARG;
    return tetrahedralize(ctx->host, *desc, *out_positions, out_vertex_count, *out_tets, out_tet_count);
}

ages_result AGES_CALL api_asset_cook(ages_plugin_ctx* ctx, const ages_flesh_asset_cook_desc* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    return cook_asset(ctx->host, *desc, *out);
}

ages_result AGES_CALL api_binding_cook(ages_plugin_ctx* ctx, const ages_flesh_binding_cook_desc* desc,
                                       const ages_writer* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    return cook_binding(ctx->host, *desc, *out);
}

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, uint64_t id, const void* blob, uint64_t size, uint32_t flags)
{
    if (!ctx || !id || !blob || size < 8 || size > 0x7FFFFFFFu) return AGES_ERR_INVALID_ARG;
    if (find_asset(ctx, id)) return AGES_ERR_STATE;
    const Host host = ctx->host;
    AssetEntry* entry = host.create<AssetEntry>();
    if (!entry) return AGES_ERR_OUT_OF_MEMORY;
    entry->id = id;
    entry->owned = nullptr;
    entry->users = 0;
    const void* data = blob;
    if (!(flags & AGES_FLESH_REG_RETAIN)) {
        entry->owned = host.alloc_bytes(size, 8);
        if (!entry->owned) {
            host.destroy(entry);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memcpy(entry->owned, blob, size_t(size));
        data = entry->owned;
    }
    uint32_t magic;
    memcpy(&magic, blob, 4);
    ages_result result;
    entry->kind = magic;
    if (magic == AGES_FLESH_BLOB_ASSET) {
        result = parse_asset(data, size, &entry->asset);
        if (result == AGES_OK && !sim_prepare_asset(host, entry)) result = AGES_ERR_OUT_OF_MEMORY;
    } else if (magic == AGES_FLESH_BLOB_BINDING) {
        result = parse_binding(data, size, &entry->binding);
    } else {
        result = AGES_ERR_CORRUPT_DATA;
    }
    if (result == AGES_OK && !ctx->assets.push(entry)) result = AGES_ERR_OUT_OF_MEMORY;
    if (result != AGES_OK) free_asset(host, entry);
    return result;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        AssetEntry* entry = ctx->assets[i];
        if (entry->id != id) continue;
        if (entry->users) return AGES_ERR_STATE;
        ctx->assets.remove_at(i);
        free_asset(ctx->host, entry);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL asset_info(ages_plugin_ctx* ctx, uint64_t id, ages_flesh_asset_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const AssetEntry* entry = find_asset(ctx, id);
    if (!entry) return AGES_ERR_NOT_FOUND;
    *out = ages_flesh_asset_info{};
    out->size = sizeof(*out);
    out->version = AGES_FLESH_DESC_VERSION;
    out->kind = entry->kind;
    if (entry->kind == AGES_FLESH_BLOB_ASSET) {
        const AssetHeader& h = *entry->asset.header;
        out->vertex_count = h.vertex_count;
        out->tet_count = h.tet_count;
        out->kinematic_count = h.kinematic_count;
        out->muscle_count = h.muscle_count;
        out->bone_count = h.bone_count;
        out->color_count = h.color_count;
        out->content_hash = h.content_hash;
    } else {
        const BindingHeader& h = *entry->binding.header;
        out->render_vertex_count = h.render_count;
        out->content_hash = h.content_hash;
        out->asset_hash = h.asset_hash;
    }
    return AGES_OK;
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_flesh_instance_desc* desc,
                                      ages_flesh_instance* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || desc->version != AGES_FLESH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    out->id = 0;
    AssetEntry* asset = find_asset(ctx, desc->asset_id);
    if (!asset || asset->kind != AGES_FLESH_BLOB_ASSET) return AGES_ERR_NOT_FOUND;
    const uint32_t asset_bones = asset->asset.header->bone_count;
    if (desc->bone_count > AGES_FLESH_MAX_BONES) return AGES_ERR_INVALID_ARG;
    for (uint32_t b = 0; b < asset_bones; ++b)
        if ((desc->bone_map ? desc->bone_map[b] : b) >= desc->bone_count) return AGES_ERR_INVALID_ARG;

    const Host host = ctx->host;
    Instance* instance = new_instance(host);
    if (!instance || !sim_init_instance(host, instance, *asset)) {
        host.destroy(instance);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    instance->asset_id = desc->asset_id;
    instance->user = desc->user;
    instance->params = desc->params ? sanitize(*desc->params) : default_params();
    instance->flags = desc->flags & (AGES_FLESH_INSTANCE_DISABLED | AGES_FLESH_INSTANCE_SERIAL);
    instance->teleport_distance = clamped(desc->teleport_distance, 0.0f, 1e9f, 0.0f);
    instance->teleport_rotation = clamped(desc->teleport_rotation, 0.0f, 7.0f, 0.0f);
    instance->bone_count = desc->bone_count;
    if (desc->bone_map)
        for (uint32_t b = 0; b < asset_bones; ++b) instance->bone_map[b] = desc->bone_map[b];
    instance->component_to_world.rot.w = 1.0f;
    instance->component_to_world.scale = {1.0f, 1.0f, 1.0f};

    const uint64_t id = ctx->pool.alloc();
    if (!id) {
        host.destroy(instance);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint32_t index = HandlePool::index(id);
    if (index >= ctx->instances.size() && !ctx->instances.resize(index + 1u)) {
        ctx->pool.free(id);
        host.destroy(instance);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->instances[index] = instance;
    ++asset->users;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_flesh_instance handle)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* instance = find_instance(ctx, handle.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    if (AssetEntry* asset = find_asset(ctx, instance->asset_id)) --asset->users;
    ctx->instances[HandlePool::index(handle.id)] = nullptr;
    ctx->host.destroy(instance);
    ctx->pool.free(handle.id);
    return AGES_OK;
}

ages_result AGES_CALL instance_set_params(ages_plugin_ctx* ctx, ages_flesh_instance handle, const ages_flesh_params* params)
{
    if (!ctx || !params || params->size < sizeof(*params)) return AGES_ERR_INVALID_ARG;
    Instance* instance = find_instance(ctx, handle.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    instance->params = sanitize(*params);
    return AGES_OK;
}

ages_result AGES_CALL instances_command(ages_plugin_ctx* ctx, const ages_flesh_command* commands, uint32_t count)
{
    if (!ctx || (count && !commands)) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Instance* instance = find_instance(ctx, commands[i].instance.id);
        if (!instance) {
            result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        switch (commands[i].type) {
        case AGES_FLESH_CMD_ENABLE:
            if (instance->flags & AGES_FLESH_INSTANCE_DISABLED) instance->has_previous = false;
            instance->flags &= ~AGES_FLESH_INSTANCE_DISABLED;
            break;
        case AGES_FLESH_CMD_DISABLE: instance->flags |= AGES_FLESH_INSTANCE_DISABLED; break;
        case AGES_FLESH_CMD_RESET: instance->has_previous = false; break;
        default: result = AGES_ERR_INVALID_ARG; break;
        }
    }
    return result;
}

bool frame_ok(const ages_flesh_step_frame* f)
{
    return f && f->size >= sizeof(*f) && f->version == AGES_FLESH_DESC_VERSION && (!f->item_count || (f->items && f->results));
}

ages_result check_item(const ages_flesh_step_frame& f, const ages_flesh_step_item& item, const Instance& instance,
                       const AssetEntry& asset)
{
    const AssetHeader& h = *asset.asset.header;
    if (!finite(item.component_to_world) || !finite(item.gravity) || !finite(item.dt)) return AGES_ERR_INVALID_ARG;
    if (h.bone_count) {
        if (!f.bones || uint64_t(item.bone_offset) + instance.bone_count > f.bone_total) return AGES_ERR_INVALID_ARG;
        for (uint32_t b = 0; b < instance.bone_count; ++b)
            if (!finite(f.bones[item.bone_offset + b])) return AGES_ERR_INVALID_ARG;
    }
    if (item.collider_count) {
        if (item.collider_count > AGES_FLESH_MAX_COLLIDERS || !f.colliders ||
            uint64_t(item.collider_offset) + item.collider_count > f.collider_total)
            return AGES_ERR_INVALID_ARG;
        for (uint32_t i = 0; i < item.collider_count; ++i) {
            const ages_flesh_collider& c = f.colliders[item.collider_offset + i];
            const bool known = c.type == AGES_FLESH_COLLIDER_SPHERE || c.type == AGES_FLESH_COLLIDER_CAPSULE ||
                               c.type == AGES_FLESH_COLLIDER_BOX || c.type == AGES_FLESH_COLLIDER_PLANE;
            if (!known || !finite(c.p0) || !finite(c.p1) || !finite(c.radius0) || !finite(c.radius1) ||
                !finite(c.rotation) || !finite(c.half_extents))
                return AGES_ERR_INVALID_ARG;
        }
    }
    if (item.activation_count &&
        (item.activation_count != h.muscle_count || !f.activations ||
         uint64_t(item.activation_offset) + item.activation_count > f.activation_total))
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

void run_item(ages_plugin_ctx* ctx, const ages_flesh_step_frame& f, uint32_t i, bool may_fan_out)
{
    const ages_flesh_step_item& item = f.items[i];
    ages_flesh_step_result& out = f.results[i];
    out = ages_flesh_step_result{};
    Instance* instance = find_instance(ctx, item.instance.id);
    const AssetEntry* asset = instance ? find_asset(ctx, instance->asset_id) : nullptr;
    if (!asset) {
        out.result = AGES_ERR_INVALID_HANDLE;
        return;
    }
    out.result = check_item(f, item, *instance, *asset);
    if (out.result == AGES_OK) out.result = sim_step(ctx->host, instance, *asset, f, item, may_fan_out);
    if (out.result != AGES_OK) return;
    const float k = 1.0f / ctx->host.space().meters_per_unit;
    out.bounds_min = {instance->bounds_min.x * k, instance->bounds_min.y * k, instance->bounds_min.z * k};
    out.bounds_max = {instance->bounds_max.x * k, instance->bounds_max.y * k, instance->bounds_max.z * k};
    out.flags = instance->state_flags;
}

ages_result AGES_CALL step_range(ages_plugin_ctx* ctx, const ages_flesh_step_frame* frame, uint32_t begin, uint32_t end)
{
    if (!ctx || !frame_ok(frame) || begin > end || end > frame->item_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) run_item(ctx, *frame, i, false);
    return AGES_OK;
}

ages_result AGES_CALL step(ages_plugin_ctx* ctx, const ages_flesh_step_frame* frame)
{
    if (!ctx || !frame_ok(frame)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < frame->item_count; ++i) run_item(ctx, *frame, i, true);
    return AGES_OK;
}

ages_result AGES_CALL deform_range(ages_plugin_ctx* ctx, const ages_flesh_deform_frame* frame, uint32_t begin,
                                   uint32_t end)
{
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_FLESH_DESC_VERSION || begin > end ||
        end > frame->item_count || (end > begin && !frame->items))
        return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        const ages_flesh_deform_item& item = frame->items[i];
        const Instance* instance = find_instance(ctx, item.instance.id);
        const AssetEntry* asset = instance ? find_asset(ctx, instance->asset_id) : nullptr;
        const AssetEntry* binding = find_asset(ctx, item.binding_id);
        ages_result r = asset ? AGES_ERR_NOT_FOUND : AGES_ERR_INVALID_HANDLE;
        if (asset && binding && binding->kind == AGES_FLESH_BLOB_BINDING)
            r = deform(ctx->host.space(), *instance, *asset, *binding, *frame, item);
        if (r != AGES_OK && result == AGES_OK) result = r;
    }
    return result;
}

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_flesh_instance handle, ages_flesh_instance_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const Instance* instance = find_instance(ctx, handle.id);
    const AssetEntry* asset = instance ? find_asset(ctx, instance->asset_id) : nullptr;
    if (!asset) return AGES_ERR_INVALID_HANDLE;
    const float k = 1.0f / ctx->host.space().meters_per_unit;
    *out = ages_flesh_instance_info{};
    out->size = sizeof(*out);
    out->version = AGES_FLESH_DESC_VERSION;
    out->asset_id = instance->asset_id;
    out->user = instance->user;
    out->vertex_count = asset->asset.header->vertex_count;
    out->tet_count = asset->asset.header->tet_count;
    out->muscle_count = asset->asset.header->muscle_count;
    out->flags = instance->flags;
    out->substeps = instance->params.substeps;
    out->iterations = instance->params.iterations;
    out->bounds_min = {instance->bounds_min.x * k, instance->bounds_min.y * k, instance->bounds_min.z * k};
    out->bounds_max = {instance->bounds_max.x * k, instance->bounds_max.y * k, instance->bounds_max.z * k};
    out->time = instance->time;
    return AGES_OK;
}

// A simulated position (world, metres) in the requested space, host units.
ages_vec3 to_space(const ages_plugin_ctx* ctx, const Instance& instance, ages_vec3 p, int32_t space)
{
    const float k = 1.0f / ctx->host.space().meters_per_unit;
    p = {p.x * k, p.y * k, p.z * k};
    if (space == AGES_FLESH_SPACE_WORLD) return p;
    const ages_transform& t = instance.component_to_world;
    const float x = -t.rot.x, y = -t.rot.y, z = -t.rot.z, w = t.rot.w;
    const ages_vec3 v{p.x - t.pos.x, p.y - t.pos.y, p.z - t.pos.z};
    const ages_vec3 c{2.0f * (y * v.z - z * v.y), 2.0f * (z * v.x - x * v.z), 2.0f * (x * v.y - y * v.x)};
    const float s = t.scale.x != 0.0f ? 1.0f / t.scale.x : 0.0f;
    return {(v.x + w * c.x + (y * c.z - z * c.y)) * s, (v.y + w * c.y + (z * c.x - x * c.z)) * s,
            (v.z + w * c.z + (x * c.y - y * c.x)) * s};
}

ages_result AGES_CALL instance_read_vertices(ages_plugin_ctx* ctx, ages_flesh_instance handle, int32_t space,
                                             const ages_view* out)
{
    if (!ctx || !out || (space != AGES_FLESH_SPACE_WORLD && space != AGES_FLESH_SPACE_COMPONENT))
        return AGES_ERR_INVALID_ARG;
    const Instance* instance = find_instance(ctx, handle.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    if (!out->data || out->stride < 12 || out->count < instance->x.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < instance->x.size(); ++i) {
        const ages_vec3 p = to_space(ctx, *instance, instance->x[i], space);
        memcpy(static_cast<unsigned char*>(out->data) + uint64_t(i) * out->stride, &p, sizeof(p));
    }
    return AGES_OK;
}

ages_result AGES_CALL instance_read_activations(ages_plugin_ctx* ctx, ages_flesh_instance handle, float* out,
                                                uint32_t capacity, uint32_t* count)
{
    if (!ctx || !count) return AGES_ERR_INVALID_ARG;
    const Instance* instance = find_instance(ctx, handle.id);
    if (!instance) return AGES_ERR_INVALID_HANDLE;
    *count = instance->activation.size();
    if (capacity < *count || (*count && !out)) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < *count; ++i) out[i] = instance->activation[i];
    return AGES_OK;
}

// World-space lines in host units. `count` is the number there are; the first
// `capacity` are written.
ages_result AGES_CALL debug_lines(ages_plugin_ctx* ctx, ages_flesh_instance handle, uint32_t what,
                                  ages_flesh_debug_line* lines, uint32_t capacity, uint32_t* count)
{
    if (!ctx || !count || (capacity && !lines)) return AGES_ERR_INVALID_ARG;
    const Instance* instance = find_instance(ctx, handle.id);
    const AssetEntry* asset = instance ? find_asset(ctx, instance->asset_id) : nullptr;
    if (!asset) return AGES_ERR_INVALID_HANDLE;
    uint32_t n = 0;
    auto line = [&](ages_vec3 a, ages_vec3 b, uint32_t color, uint32_t kind) {
        if (n < capacity)
            lines[n] = ages_flesh_debug_line{to_space(ctx, *instance, a, AGES_FLESH_SPACE_WORLD), color,
                                             to_space(ctx, *instance, b, AGES_FLESH_SPACE_WORLD), kind};
        ++n;
    };
    const AssetHeader& h = *asset->asset.header;
    const auto* tets = static_cast<const uint32_t(*)[4]>(asset->asset.section[kTets]);
    const float* inv_mass = static_cast<const float*>(asset->asset.section[kInvMass]);
    const uint32_t* tet_muscle = static_cast<const uint32_t*>(asset->asset.section[kTetMuscle]);
    const Mat3* fibers = static_cast<const Mat3*>(asset->asset.section[kFibers]);
    static const uint8_t kEdges[6][2] = {{0, 1}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 3}};
    for (uint32_t t = 0; t < h.tet_count; ++t) {
        if (what & AGES_FLESH_DEBUG_TETS)
            for (const auto& e : kEdges)
                line(instance->x[tets[t][e[0]]], instance->x[tets[t][e[1]]], 0xFFB0B0B0u, AGES_FLESH_DEBUG_TETS);
        if ((what & AGES_FLESH_DEBUG_KINEMATIC))
            for (const auto& e : kEdges)
                if (inv_mass[tets[t][e[0]]] == 0.0f && inv_mass[tets[t][e[1]]] == 0.0f)
                    line(instance->x[tets[t][e[0]]], instance->x[tets[t][e[1]]], 0xFF3060FFu, AGES_FLESH_DEBUG_KINEMATIC);
        if ((what & AGES_FLESH_DEBUG_FIBERS) && tet_muscle && fibers && tet_muscle[t] != AGES_FLESH_INDEX_NONE) {
            // F = Ds Dm^-1 carries the rest fiber into the current shape.
            const Mat3 f = mat3_mul(tet_edges(instance->x.data(), tets[t]), asset->dm_inv_rest[t]);
            const ages_vec3 d = mat3_mul_vec(f, {fibers[t].m[0][0], fibers[t].m[1][0], fibers[t].m[2][0]});
            ages_vec3 c{0.0f, 0.0f, 0.0f};
            for (uint32_t k = 0; k < 4; ++k) {
                c.x += 0.25f * instance->x[tets[t][k]].x;
                c.y += 0.25f * instance->x[tets[t][k]].y;
                c.z += 0.25f * instance->x[tets[t][k]].z;
            }
            line(c, {c.x + d.x * 0.02f, c.y + d.y * 0.02f, c.z + d.z * 0.02f}, 0xFF30C0FFu, AGES_FLESH_DEBUG_FIBERS);
        }
    }
    // Attachment targets as of the last step, then the volume links' edges.
    if (what & AGES_FLESH_DEBUG_ATTACHMENTS) {
        const auto* attachments = static_cast<const ages_flesh_attachment*>(asset->asset.section[kAttachments]);
        for (uint32_t i = 0; i < h.attachment_count; ++i)
            line(instance->x[attachments[i].vertex], instance->attach_target_prev[i], 0xFF40FF60u,
                 AGES_FLESH_DEBUG_ATTACHMENTS);
    }
    if (what & AGES_FLESH_DEBUG_VOLUME_LINKS) {
        const auto* links = static_cast<const ages_flesh_volume_link*>(asset->asset.section[kVolumeLinks]);
        for (uint32_t i = 0; i < h.volume_link_count; ++i)
            for (const auto& e : kEdges)
                line(instance->x[links[i].vertices[e[0]]], instance->x[links[i].vertices[e[1]]], 0xFFFF60C0u,
                     AGES_FLESH_DEBUG_VOLUME_LINKS);
    }
    *count = n;
    return AGES_OK;
}

ages_result AGES_CALL stats(ages_plugin_ctx* ctx, ages_flesh_stats* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    *out = ages_flesh_stats{};
    out->size = sizeof(*out);
    out->version = AGES_FLESH_DESC_VERSION;
    for (const Instance* instance : ctx->instances) {
        if (!instance) continue;
        ++out->instances;
        if (!(instance->flags & AGES_FLESH_INSTANCE_DISABLED)) ++out->enabled_instances;
        out->vertices += instance->x.size();
        out->tets += instance->dm_inv.size();
        out->state_bytes += uint64_t(instance->x.size()) * 5u * sizeof(ages_vec3) +
                            uint64_t(instance->dm_inv.size()) * (sizeof(Mat3) + 12u);
    }
    for (const AssetEntry* entry : ctx->assets)
        out->asset_bytes += entry->kind == AGES_FLESH_BLOB_ASSET ? entry->asset.header->total_size
                                                                  : entry->binding.header->total_size;
    return AGES_OK;
}

} // namespace

const ages_flesh_api kApi = {
    sizeof(ages_flesh_api), AGES_FLESH_API_MINOR,
    params_default, material_default, muscle_default, api_tetrahedralize, api_asset_cook, api_binding_cook,
    asset_register, asset_unregister, asset_info, instance_create, instance_destroy, instance_set_params,
    instances_command, step_range, step, deform_range, instance_info, instance_read_vertices,
    instance_read_activations, debug_lines, stats,
};

} // namespace flesh
} // namespace ages
