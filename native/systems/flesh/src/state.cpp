// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State save and load (hot swap, save games): chunk FINS with the handle pool and
// every instance. Scratch arrays and rest shapes are rebuilt by the next step.
#include "context.hpp"

#include "ages/core/blob.hpp"

namespace ages {
namespace flesh {
namespace {

constexpr uint32_t kChunk = AGES_FOURCC('F', 'I', 'N', 'S');

template <class T>
void write_array(BlobWriter& w, const Array<T>& a)
{
    w.put(uint32_t(a.size()));
    if (a.size()) w.write(a.data(), uint64_t(a.size()) * sizeof(T));
}

// Reads into an array whose size the asset already fixed.
template <class T>
ages_result read_exact(BlobReader& r, Array<T>& a)
{
    uint32_t count = 0;
    const ages_result got = r.get(&count);
    if (got != AGES_OK) return got;
    if (count != a.size()) return AGES_ERR_CORRUPT_DATA;
    return count ? r.read(a.data(), uint64_t(count) * sizeof(T)) : AGES_OK;
}

bool all_finite(const Array<ages_vec3>& a)
{
    for (const ages_vec3& v : a)
        if (!(v.x - v.x == 0.0f && v.y - v.y == 0.0f && v.z - v.z == 0.0f)) return false;
    return true;
}

#define AGES_TRY(call)                  \
    do {                                \
        const ages_result r_ = (call);  \
        if (r_ != AGES_OK) return r_;   \
    } while (0)

ages_result load_instance(ages_plugin_ctx* ctx, BlobReader& r, uint32_t index)
{
    uint64_t asset_id = 0;
    AGES_TRY(r.get(&asset_id));
    AssetEntry* asset = find_asset(ctx, asset_id);
    if (!asset || asset->kind != AGES_FLESH_BLOB_ASSET) return AGES_ERR_CORRUPT_DATA;
    Instance* instance = new_instance(ctx->host);
    if (!instance) return AGES_ERR_OUT_OF_MEMORY;
    ctx->instances[index] = instance; // clear_instances frees it from here on
    if (!sim_init_instance(ctx->host, instance, *asset)) return AGES_ERR_OUT_OF_MEMORY;
    instance->asset_id = asset_id;
    ++asset->users;
    AGES_TRY(r.get(&instance->user));
    AGES_TRY(r.get(&instance->params));
    AGES_TRY(r.get(&instance->flags));
    AGES_TRY(r.get(&instance->state_flags));
    AGES_TRY(r.get(&instance->teleport_distance));
    AGES_TRY(r.get(&instance->teleport_rotation));
    AGES_TRY(r.get(&instance->bone_count));
    AGES_TRY(read_exact(r, instance->bone_map));
    AGES_TRY(read_exact(r, instance->x));
    AGES_TRY(read_exact(r, instance->v));
    AGES_TRY(read_exact(r, instance->kinematic_prev));
    AGES_TRY(read_exact(r, instance->attach_target_prev));
    AGES_TRY(read_exact(r, instance->activation));
    AGES_TRY(r.get(&instance->component_to_world));
    uint32_t has_previous = 0;
    AGES_TRY(r.get(&has_previous));
    AGES_TRY(r.get(&instance->time));
    instance->has_previous = has_previous != 0;

    const ages_flesh_params& p = instance->params;
    if (!p.substeps || p.substeps > AGES_FLESH_MAX_SUBSTEPS || !p.iterations || p.iterations > AGES_FLESH_MAX_ITERATIONS ||
        instance->bone_count > AGES_FLESH_MAX_BONES || !all_finite(instance->x) || !all_finite(instance->v) ||
        !all_finite(instance->kinematic_prev) || !all_finite(instance->attach_target_prev))
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t b : instance->bone_map)
        if (b >= instance->bone_count) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    BlobReader r;
    AGES_TRY(r.open(blob, size, "flesh"));
    if (r.schema() != AGES_FLESH_STATE_SCHEMA) return AGES_ERR_VERSION;
    ages_state_chunk chunk{};
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != kChunk) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_VERSION;
            continue;
        }
        AGES_TRY(ctx->pool.load(r));
        if (ctx->pool.slot_count() > AGES_FLESH_MAX_INSTANCES || !ctx->instances.resize(ctx->pool.slot_count()))
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t i = 0; i < ctx->pool.size(); ++i) AGES_TRY(load_instance(ctx, r, ctx->pool.index_at(i)));
        return AGES_OK;
    }
    return AGES_ERR_CORRUPT_DATA;
}

#undef AGES_TRY

} // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "flesh", AGES_FLESH_STATE_SCHEMA);
    w.begin_chunk(kChunk, 1, AGES_CHUNK_REQUIRED);
    if (!ctx->pool.save(w)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        const Instance& instance = *ctx->instances[ctx->pool.index_at(i)];
        w.put(instance.asset_id);
        w.put(instance.user);
        w.put(instance.params);
        w.put(instance.flags);
        w.put(instance.state_flags);
        w.put(instance.teleport_distance);
        w.put(instance.teleport_rotation);
        w.put(instance.bone_count);
        write_array(w, instance.bone_map);
        write_array(w, instance.x);
        write_array(w, instance.v);
        write_array(w, instance.kinematic_prev);
        write_array(w, instance.attach_target_prev);
        write_array(w, instance.activation);
        ages_transform transform = instance.component_to_world;
        transform._pad0 = transform._pad1 = 0.0f;
        w.put(transform);
        w.put(uint32_t(instance.has_previous ? 1u : 0u));
        w.put(instance.time);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    clear_instances(ctx);
    const ages_result result = load_all(ctx, blob, size);
    if (result != AGES_OK) clear_instances(ctx);
    return result;
}

} // namespace flesh
} // namespace ages
