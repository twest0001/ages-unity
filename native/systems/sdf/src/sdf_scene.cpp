// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Meshes (per context), scenes, instances, change boxes and the committed instance tree.
#include <string.h>

#include "sdf_core.hpp"

namespace ages::sdf {
namespace {

constexpr uint32_t kDefaultInstances = 65536;

Mesh* mesh_from(ages_plugin_ctx& ctx, uint64_t id)
{
    uint32_t slot = 0;
    return id && ctx.mesh_ids.find(id, &slot) ? &ctx.mesh_slots[slot] : nullptr;
}

void add_box(Scene& s, const Instance& i)
{
    Box b;
    for (int a = 0; a < 3; ++a) {
        b.min[a] = i.bounds_min[a];
        b.max[a] = i.bounds_max[a];
    }
    b.is_static = (i.desc.flags & AGES_SDF_INSTANCE_STATIC) ? 1u : 0u;
    s.pending.push(b);  // callers reserve first
}

void destroy_tree(Host host, InstanceTree*& tree)
{
    host.destroy(tree);
    tree = nullptr;
}

}  // namespace

Scene* scene_from(ages_plugin_ctx* ctx, ages_sdf_scene scene)
{
    if (!ctx || !ctx->scenes.valid(scene.id)) return nullptr;
    return ctx->scene_slots[HandlePool::index(scene.id)];
}

Scene* scene_new(ages_plugin_ctx& ctx, const ages_sdf_scene_desc& desc)
{
    const Host host = ctx.host;
    Scene* s = host.create<Scene>();
    if (!s) return nullptr;
    s->desc = desc;
    if (!s->desc.max_instances) s->desc.max_instances = kDefaultInstances;
    s->mesh_ids = &ctx.mesh_ids;
    s->mesh_slots = &ctx.mesh_slots;
    s->instances.init(host, s->desc.max_instances);
    s->instance_slots.init(host);
    s->pending.init(host);
    s->views.init(host, AGES_SDF_MAX_VIEWS);
    return s;
}

void scene_free(ages_plugin_ctx& ctx, Scene* s)
{
    if (!s) return;
    views_destroy_all(ctx, *s);
    destroy_tree(ctx.host, s->tree);
    ctx.host.destroy(s);
}

void meshes_free(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.mesh_slots.size(); ++i) ctx.host.free(ctx.mesh_slots[i].blob);
    ctx.mesh_slots.clear();
    ctx.free_mesh_slots.clear();
    ctx.mesh_ids.clear();
}

bool instance_desc_valid(const Scene& s, const ages_sdf_instance_desc& d)
{
    if (!s.mesh_ids->find(d.mesh.id, nullptr) || !finite(d.self_shadow_bias)) return false;
    const ages_transform& t = d.transform;
    const float v[10] = {t.rot.x, t.rot.y, t.rot.z, t.rot.w, t.pos.x, t.pos.y, t.pos.z, t.scale.x, t.scale.y, t.scale.z};
    for (float f : v)
        if (!finite(f)) return false;
    const float q = t.rot.x * t.rot.x + t.rot.y * t.rot.y + t.rot.z * t.rot.z + t.rot.w * t.rot.w;
    return q > 1e-12f && __builtin_fabsf(t.scale.x) > 1e-8f && __builtin_fabsf(t.scale.y) > 1e-8f &&
           __builtin_fabsf(t.scale.z) > 1e-8f;
}

void instance_set(const Scene& s, Instance& i, const ages_sdf_instance_desc& desc)
{
    i.desc = desc;
    i.desc.transform.rot = dmath::quat_normalize(desc.transform.rot);
    // Whatever the caller left in the padding must not reach the state blob.
    i.desc.transform._pad0 = 0.0f;
    i.desc.transform._pad1 = 0.0f;
    s.mesh_ids->find(desc.mesh.id, &i.mesh);  // the caller checked the id
    const ages_sdf_asset_header& h = *(*s.mesh_slots)[i.mesh].header;
    const ages_transform& t = i.desc.transform;
    for (int c = 0; c < 8; ++c) {
        const ages_vec3 local{(c & 1) ? h.bounds_max[0] : h.bounds_min[0], (c & 2) ? h.bounds_max[1] : h.bounds_min[1],
                              (c & 4) ? h.bounds_max[2] : h.bounds_min[2]};
        const ages_vec3 w = dmath::add(t.pos, dmath::quat_rotate(t.rot, dmath::mul(t.scale, local)));
        const float p[3] = {w.x, w.y, w.z};
        for (int a = 0; a < 3; ++a) {
            if (c == 0 || p[a] < i.bounds_min[a]) i.bounds_min[a] = p[a];
            if (c == 0 || p[a] > i.bounds_max[a]) i.bounds_max[a] = p[a];
        }
    }
}

ages_result scene_commit_now(ages_plugin_ctx& ctx, Scene& s)
{
    InstanceTree* tree = ctx.host.create<InstanceTree>();
    if (!tree) return AGES_ERR_OUT_OF_MEMORY;
    tree->nodes.init(ctx.host);
    tree->items.init(ctx.host);
    const uint32_t n = s.instances.size();
    Array<Aabb> boxes(ctx.host, AGES_MEM_TEMP);
    Array<uint32_t> order(ctx.host, AGES_MEM_TEMP);
    bool ok = boxes.resize(n) && tree->items.resize(n);
    for (uint32_t i = 0; ok && i < n; ++i) {
        const Instance& inst = s.instance_slots[s.instances.index_at(i)];
        for (int a = 0; a < 3; ++a) {
            boxes[i].min[a] = inst.bounds_min[a];
            boxes[i].max[a] = inst.bounds_max[a];
        }
    }
    ok = ok && tree_build(ctx.host, boxes.data(), n, 4, tree->nodes, order);
    if (!ok) {
        destroy_tree(ctx.host, tree);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t from = order[i];
        tree->items[i].id = s.instances.id_at(from);
        tree->items[i].instance = s.instance_slots[s.instances.index_at(from)];
    }
    destroy_tree(ctx.host, s.tree);
    s.tree = tree;
    ++s.commit_serial;
    views_on_commit(ctx, s, s.pending.data(), s.pending.size());
    s.pending.clear();
    return AGES_OK;
}

bool scene_overlap(const Scene& s, const float box_min[3], const float box_max[3], Array<uint32_t>& out)
{
    const InstanceTree* tree = s.tree;
    if (!tree || tree->nodes.empty()) return true;
    const uint32_t first_out = out.size();
    const auto overlaps = [&](const float* mn, const float* mx) {
        for (int a = 0; a < 3; ++a)
            if (mn[a] > box_max[a] || mx[a] < box_min[a]) return false;
        return true;
    };
    uint32_t stack[64];
    uint32_t top = 0;
    stack[top++] = 0;
    while (top) {
        const TreeNode& node = tree->nodes[stack[--top]];
        if (!overlaps(node.box.min, node.box.max)) continue;
        if (!node.count) {
            if (top + 2 <= 64) {
                stack[top++] = node.first;
                stack[top++] = node.first + 1;
            }
            continue;
        }
        for (uint32_t i = node.first; i < node.first + node.count; ++i) {
            const TreeItem& item = tree->items[i];
            if (s.instances.valid(item.id) && overlaps(item.instance.bounds_min, item.instance.bounds_max) &&
                !out.push(HandlePool::index(item.id)))
                return false;
        }
    }
    // Shell sort: ascending slot index.
    uint32_t* v = out.data() + first_out;
    const uint32_t count = out.size() - first_out;
    for (uint32_t gap = count / 2; gap; gap /= 2) {
        for (uint32_t i = gap; i < count; ++i) {
            const uint32_t x = v[i];
            uint32_t j = i;
            for (; j >= gap && v[j - gap] > x; j -= gap) v[j] = v[j - gap];
            v[j] = x;
        }
    }
    return true;
}

ages_result AGES_CALL scene_create(ages_plugin_ctx* ctx, const ages_sdf_scene_desc* desc, ages_sdf_scene* out_scene)
{
    if (!ctx || !desc || !out_scene) return AGES_ERR_INVALID_ARG;
    out_scene->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_SDF_SCENE_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->max_instances > AGES_SDF_MAX_INSTANCES)
        return AGES_ERR_INVALID_ARG;
    const uint64_t id = ctx->scenes.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    Scene* s = scene_new(*ctx, *desc);
    if (!s) {
        ctx->scenes.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->scene_slots[HandlePool::index(id)] = s;
    out_scene->id = id;
    return AGES_OK;
}

ages_result AGES_CALL scene_destroy(ages_plugin_ctx* ctx, ages_sdf_scene scene)
{
    Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < s->instances.size(); ++i)
        --(*s->mesh_slots)[s->instance_slots[s->instances.index_at(i)].mesh].users;
    scene_free(*ctx, s);
    ctx->scene_slots[HandlePool::index(scene.id)] = nullptr;
    ctx->scenes.free(scene.id);
    return AGES_OK;
}

ages_result AGES_CALL mesh_register(ages_plugin_ctx* ctx, ages_sdf_mesh mesh, const ages_cview* blob)
{
    if (!ctx || !mesh.id || !blob || !blob->data || blob->stride != 1u || !blob->count) return AGES_ERR_INVALID_ARG;
    if (ctx->mesh_ids.find(mesh.id, nullptr)) return AGES_ERR_STATE;
    if (ctx->mesh_ids.size() >= AGES_SDF_MAX_MESHES) return AGES_SDF_ERR_TOO_LARGE;
    const bool reuse = !ctx->free_mesh_slots.empty();
    const uint32_t slot = reuse ? ctx->free_mesh_slots[ctx->free_mesh_slots.size() - 1] : ctx->mesh_slots.size();
    // Room to free every slot later, so that release cannot fail half way.
    if (!reuse && (!ctx->free_mesh_slots.reserve(slot + 1) || !ctx->mesh_slots.resize(slot + 1)))
        return AGES_ERR_OUT_OF_MEMORY;
    if (!reuse) ctx->free_mesh_slots.push(slot);  // free until adopted
    uint8_t* copy = static_cast<uint8_t*>(ctx->host.alloc_bytes(blob->count, 16, AGES_MEM_ASSET));
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, blob->data, blob->count);
    ages_result r = asset_validate(copy, blob->count);
    if (r == AGES_OK && !ctx->mesh_ids.set(mesh.id, slot)) r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) {
        ctx->host.free(copy);
        return r;
    }
    ctx->free_mesh_slots.pop();
    Mesh& m = ctx->mesh_slots[slot];
    m.id = mesh.id;
    m.blob = copy;
    m.blob_size = blob->count;
    m.header = reinterpret_cast<const ages_sdf_asset_header*>(copy);
    m.mips = reinterpret_cast<const ages_sdf_asset_mip*>(copy + sizeof(ages_sdf_asset_header));
    m.users = 0;
    return AGES_OK;
}

ages_result AGES_CALL mesh_release(ages_plugin_ctx* ctx, ages_sdf_mesh mesh)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Mesh* m = mesh_from(*ctx, mesh.id);
    if (!m) return AGES_ERR_INVALID_HANDLE;
    if (m->users) return AGES_ERR_STATE;
    const uint32_t slot = uint32_t(m - ctx->mesh_slots.data());
    for (Scene* s : ctx->scene_slots) {
        if (!s) continue;
        // Drop destroyed instances that still refer to it from the committed tree.
        if (!s->pending.empty()) {
            const ages_result r = scene_commit_now(*ctx, *s);
            if (r != AGES_OK) return r;
        }
        views_on_mesh_released(*ctx, *s, slot);
    }
    ctx->mesh_ids.erase(mesh.id);
    ctx->host.free(m->blob);
    memset(m, 0, sizeof(*m));
    ctx->free_mesh_slots.push(slot);  // reserved at registration
    return AGES_OK;
}

ages_result AGES_CALL mesh_info(ages_plugin_ctx* ctx, ages_sdf_mesh mesh, ages_sdf_mesh_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Mesh* m = mesh_from(*ctx, mesh.id);
    if (!m) return AGES_ERR_INVALID_HANDLE;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SDF_MESH_INFO_VERSION;
    for (int a = 0; a < 3; ++a) {
        out->bounds_min[a] = m->header->bounds_min[a];
        out->bounds_max[a] = m->header->bounds_max[a];
    }
    out->flags = m->header->flags;
    out->mip_count = m->header->mip_count;
    for (uint32_t i = 0; i < AGES_SDF_NUM_MIPS; ++i) {
        for (int a = 0; a < 3; ++a) out->mip_dims[i * 3 + uint32_t(a)] = m->mips[i].dims[a];
        out->mip_bricks[i] = m->mips[i].brick_count;
    }
    out->blob_size = m->blob_size;
    return AGES_OK;
}

ages_result AGES_CALL instances_create(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_instance_desc* descs,
                                       uint32_t count, ages_sdf_instance* out_instances)
{
    Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (count && (!descs || !out_instances)) return AGES_ERR_INVALID_ARG;
    if (count > s->desc.max_instances - s->instances.size()) return AGES_SDF_ERR_TOO_LARGE;
    for (uint32_t i = 0; i < count; ++i)
        if (!instance_desc_valid(*s, descs[i])) return AGES_ERR_INVALID_ARG;
    if (!s->pending.reserve(s->pending.size() + count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t id = s->instances.alloc();
        const uint32_t slot = id ? HandlePool::index(id) : 0;
        if (!id || (slot >= s->instance_slots.size() && !s->instance_slots.resize(slot + 1))) {
            if (id) s->instances.free(id);
            for (uint32_t k = 0; k < i; ++k) {
                --(*s->mesh_slots)[s->instance_slots[HandlePool::index(out_instances[k].id)].mesh].users;
                s->instances.free(out_instances[k].id);
                out_instances[k].id = AGES_NULL_ID;
            }
            return AGES_ERR_OUT_OF_MEMORY;
        }
        instance_set(*s, s->instance_slots[slot], descs[i]);
        ++(*s->mesh_slots)[s->instance_slots[slot].mesh].users;
        out_instances[i].id = id;
    }
    // Only after every allocation succeeded.
    for (uint32_t i = 0; i < count; ++i) add_box(*s, s->instance_slots[HandlePool::index(out_instances[i].id)]);
    return AGES_OK;
}

ages_result AGES_CALL instances_destroy(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_instance* instances,
                                        uint32_t count)
{
    Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (count && !instances) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (!s->instances.valid(instances[i].id)) {
            if (result == AGES_OK) result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        if (!s->pending.reserve(s->pending.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
        Instance& inst = s->instance_slots[HandlePool::index(instances[i].id)];
        add_box(*s, inst);
        --(*s->mesh_slots)[inst.mesh].users;
        s->instances.free(instances[i].id);
    }
    return result;
}

ages_result AGES_CALL instances_update(ages_plugin_ctx* ctx, ages_sdf_scene scene, const ages_sdf_instance* instances,
                                       const ages_sdf_instance_desc* descs, uint32_t count)
{
    Scene* s = scene_from(ctx, scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (count && (!instances || !descs)) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_result one = AGES_OK;
        if (!s->instances.valid(instances[i].id)) one = AGES_ERR_INVALID_HANDLE;
        else if (!instance_desc_valid(*s, descs[i])) one = AGES_ERR_INVALID_ARG;
        if (one != AGES_OK) {
            if (result == AGES_OK) result = one;
            continue;
        }
        if (!s->pending.reserve(s->pending.size() + 2)) return AGES_ERR_OUT_OF_MEMORY;
        Instance& inst = s->instance_slots[HandlePool::index(instances[i].id)];
        Instance next = inst;
        instance_set(*s, next, descs[i]);
        if (!memcmp(&next.desc, &inst.desc, sizeof(next.desc))) continue;  // nothing changed
        add_box(*s, inst);
        --(*s->mesh_slots)[inst.mesh].users;
        ++(*s->mesh_slots)[next.mesh].users;
        inst = next;
        add_box(*s, inst);
    }
    return result;
}

ages_result AGES_CALL scene_commit(ages_plugin_ctx* ctx, ages_sdf_scene scene)
{
    Scene* s = scene_from(ctx, scene);
    return s ? scene_commit_now(*ctx, *s) : AGES_ERR_INVALID_HANDLE;
}

}  // namespace ages::sdf
