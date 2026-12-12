// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: one REQUIRED chunk 'PAIN' with the instance pool and every
// instance. All runtime structs are explicit 4- and 8-byte fields without
// padding. The blob is untrusted: counts come from the re-registered asset,
// never from the blob.
#include "physanim_internal.hpp"

namespace ages {
namespace physanim {
namespace {

constexpr uint32_t kChunkVersion = 1;

template <class T>
void put_array(BlobWriter& w, const Array<T>& a)
{
    if (a.size()) w.write(a.data(), uint64_t(a.size()) * sizeof(T));
}
// ages_transform's explicit pad fields hold whatever the host's memory did;
// they must not make two equal states differ.
ages_transform zero_pads(ages_transform t)
{
    t._pad0 = 0.0f;
    t._pad1 = 0.0f;
    return t;
}
// The array is already sized from the asset.
template <class T>
ages_result get_array(BlobReader& r, Array<T>* a)
{
    return a->size() ? r.read(a->data(), uint64_t(a->size()) * sizeof(T)) : AGES_OK;
}

void clear_instances(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->instance_data.size(); ++i)
        if (ctx->instance_data[i]) delete_instance(ctx, ctx->instance_data[i]);
    ctx->instance_data.clear();
    ctx->instances.clear();
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) ctx->assets[i]->ref_count = 0;
}

ages_result load_instance(ages_plugin_ctx* ctx, BlobReader& r, uint32_t index)
{
    ages_physanim_instance_desc desc;
    uint64_t content_hash = 0;
    if (r.get(&desc) != AGES_OK || r.get(&content_hash) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    const int32_t asset = find_asset(ctx, desc.ragdoll);
    if (asset < 0) {
        ctx->host.logf(AGES_LOG_ERROR, kLog, "state_load: ragdoll asset is not registered");
        return AGES_ERR_NOT_FOUND;
    }
    Asset& a = *ctx->assets[uint32_t(asset)];
    if (a.content_hash != content_hash) return AGES_ERR_CORRUPT_DATA;  // handles would not match
    if (desc.sim_space < AGES_PHYSANIM_SPACE_WORLD || desc.sim_space > AGES_PHYSANIM_SPACE_BONE ||
        (desc.sim_space == AGES_PHYSANIM_SPACE_BONE &&
         (desc.space_bone < 0 || desc.space_bone >= int32_t(a.view.n.bone_count))) ||
        !(desc.scale > 0.0f) || !finite(desc.scale))
        return AGES_ERR_CORRUPT_DATA;
    Instance* inst = new_instance(ctx, uint32_t(asset));
    if (!inst) return AGES_ERR_OUT_OF_MEMORY;
    ctx->instance_data[index] = inst;  // owned now: clear_instances frees it
    ++a.ref_count;
    inst->desc = desc;
    if (r.get(&inst->space) != AGES_OK || r.get(&inst->bodies_bound) != AGES_OK ||
        r.get(&inst->joints_bound) != AGES_OK || r.get(&inst->has_previous_component) != AGES_OK ||
        r.get(&inst->previous_component) != AGES_OK || r.get(&inst->motion) != AGES_OK ||
        get_array(r, &inst->bodies) != AGES_OK || get_array(r, &inst->controls) != AGES_OK ||
        get_array(r, &inst->body_handles) != AGES_OK || get_array(r, &inst->joint_handles) != AGES_OK)
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < inst->bodies.size(); ++i) {
        const ages_physanim_modifier_data& m = inst->bodies[i].modifier;
        if (m.movement < AGES_PHYSANIM_MOVEMENT_DEFAULT || m.movement > AGES_PHYSANIM_MOVEMENT_SIMULATED ||
            m.kinematic_target_space < AGES_PHYSANIM_TARGET_WORLD ||
            m.kinematic_target_space > AGES_PHYSANIM_TARGET_IGNORE)
            return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, AGES_PHYSANIM_SYSTEM_NAME, AGES_PHYSANIM_STATE_SCHEMA);
    w.begin_chunk(AGES_PHYSANIM_CHUNK_INSTANCES, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->instances.save(w);
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        const Instance& inst = *ctx->instance_data[ctx->instances.index_at(i)];
        w.put(inst.desc);
        w.put(ctx->assets[inst.asset_index]->content_hash);
        w.put(inst.space);
        w.put(inst.bodies_bound);
        w.put(inst.joints_bound);
        w.put(inst.has_previous_component);
        w.put(zero_pads(inst.previous_component));
        epic::SpaceMotionState motion = inst.motion;
        motion.previous = zero_pads(motion.previous);
        motion.previous_previous = zero_pads(motion.previous_previous);
        w.put(motion);
        for (uint32_t b = 0; b < inst.bodies.size(); ++b) {
            BodyRt body = inst.bodies[b];
            body.kinematic_target = zero_pads(body.kinematic_target);
            w.put(body);
        }
        for (uint32_t c = 0; c < inst.controls.size(); ++c) {
            ControlRt control = inst.controls[c];
            control.previous_target = zero_pads(control.previous_target);
            w.put(control);
        }
        put_array(w, inst.body_handles);
        put_array(w, inst.joint_handles);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->instances.size()) return AGES_ERR_STATE;
    BlobReader r;
    const ages_result opened = r.open(blob, blob_size, AGES_PHYSANIM_SYSTEM_NAME);
    if (opened != AGES_OK) return opened;
    if (r.schema() != AGES_PHYSANIM_STATE_SCHEMA) return AGES_ERR_VERSION;
    ages_result result = AGES_OK;
    ages_state_chunk chunk;
    while (result == AGES_OK && r.next_chunk(&chunk)) {
        if (chunk.tag != AGES_PHYSANIM_CHUNK_INSTANCES) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) result = AGES_ERR_VERSION;
            continue;
        }
        if (chunk.version != kChunkVersion || ctx->instances.size()) {
            result = AGES_ERR_VERSION;
            continue;
        }
        result = ctx->instances.load(r);
        if (result != AGES_OK) break;
        if (ctx->instances.slot_count() > AGES_PHYSANIM_MAX_INSTANCES) result = AGES_ERR_CORRUPT_DATA;
        else if (!ctx->instance_data.resize(ctx->instances.slot_count())) result = AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; result == AGES_OK && i < ctx->instances.size(); ++i)
            result = load_instance(ctx, r, ctx->instances.index_at(i));
    }
    if (result != AGES_OK) clear_instances(ctx);
    return result;
}

}  // namespace physanim
}  // namespace ages
