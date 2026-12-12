// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame plan: step every instance, publish batches, groups and constants,
// and run the CPU kernel over a slot range.
#include "ages/vfx_random.h"
#include "vfx_internal.hpp"

namespace ages {
namespace vfx {
namespace {

uint32_t emitter_seed(uint32_t instance_seed, uint32_t emitter_index)
{
    uint32_t v[4] = {instance_seed, emitter_index, AGES_VFX_BLOB_MAGIC, 0u};
    ages_vfx_pcg4d(v);
    return v[0];
}

// v rotated by the unit quaternion q.
void rotate(const ages_quat& q, const float v[3], float out[3])
{
    const float tx = 2.0f * (q.y * v[2] - q.z * v[1]);
    const float ty = 2.0f * (q.z * v[0] - q.x * v[2]);
    const float tz = 2.0f * (q.x * v[1] - q.y * v[0]);
    out[0] = v[0] + q.w * tx + (q.y * tz - q.z * ty);
    out[1] = v[1] + q.w * ty + (q.z * tx - q.x * tz);
    out[2] = v[2] + q.w * tz + (q.x * ty - q.y * tx);
}

// World-space box of the emitter's local box.
void world_bounds(const ages_transform& t, const ages_vfx_emitter_desc& d, ages_vfx_batch* batch)
{
    const float scale[3] = {t.scale.x, t.scale.y, t.scale.z};
    const float pos[3] = {t.pos.x, t.pos.y, t.pos.z};
    for (int corner = 0; corner < 8; ++corner) {
        float local[3], world[3];
        for (int a = 0; a < 3; ++a)
            local[a] = ((corner >> a) & 1 ? d.bounds_max[a] : d.bounds_min[a]) * scale[a];
        rotate(t.rot, local, world);
        for (int a = 0; a < 3; ++a) {
            const float p = world[a] + pos[a];
            if (corner == 0 || p < batch->bounds_min[a]) batch->bounds_min[a] = p;
            if (corner == 0 || p > batch->bounds_max[a]) batch->bounds_max[a] = p;
        }
    }
}

// Draw order. Total: (instance, emitter) is unique.
bool before(const ages_vfx_batch& a, const ages_vfx_batch& b)
{
    if (a.renderer != b.renderer) return a.renderer < b.renderer;
    if (a.material_key != b.material_key) return a.material_key < b.material_key;
    if (a.mesh_key != b.mesh_key) return a.mesh_key < b.mesh_key;
    if (a.instance.id != b.instance.id) return a.instance.id < b.instance.id;
    return a.emitter_index < b.emitter_index;
}

void swap_pair(World* w, uint32_t i, uint32_t j)
{
    const ages_vfx_batch b = w->batches[i];
    w->batches[i] = w->batches[j];
    w->batches[j] = b;
    const ages_vfx_batch_constants c = w->constants[i];
    w->constants[i] = w->constants[j];
    w->constants[j] = c;
}

// Heap sort of batches, constants moving with them: no allocation, no libc sort.
void sift_down(World* w, uint32_t root, uint32_t count)
{
    for (;;) {
        uint32_t child = 2 * root + 1;
        if (child >= count) return;
        if (child + 1 < count && before(w->batches[child], w->batches[child + 1])) ++child;
        if (!before(w->batches[root], w->batches[child])) return;
        swap_pair(w, root, child);
        root = child;
    }
}

void sort_batches(World* w)
{
    const uint32_t n = w->batches.size();
    for (uint32_t i = n / 2; i-- > 0;) sift_down(w, i, n);
    for (uint32_t end = n; end > 1; --end) {
        swap_pair(w, 0, end - 1);
        sift_down(w, 0, end - 1);
    }
}

bool view_fits(const ages_view* v, uint32_t count, size_t element)
{
    return !v || !count || (v->data && v->count >= count && v->stride >= element);
}

template <class T>
void copy_out(const ages_view* v, const Array<T>& src)
{
    if (!v) return;
    uint8_t* at = static_cast<uint8_t*>(v->data);
    for (uint32_t i = 0; i < src.size(); ++i, at += v->stride) memcpy(at, &src[i], sizeof(T));
}

}  // namespace

ages_result AGES_CALL world_step(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_vfx_frame_input* input,
                                 ages_vfx_frame_stats* out_stats)
{
    if (!ctx || !input || !out_stats || input->size < sizeof(*input) || out_stats->size < sizeof(*out_stats))
        return AGES_ERR_INVALID_ARG;
    if (input->version != AGES_VFX_FRAME_INPUT_VERSION || out_stats->version != AGES_VFX_FRAME_STATS_VERSION)
        return AGES_ERR_VERSION;
    const float dt = input->delta_time;
    if (!(dt >= 0.0f && dt <= AGES_VFX_MAX_DELTA_TIME)) return AGES_ERR_INVALID_ARG;
    World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;

    w->clear_plan();
    uint32_t dropped = 0, slot_total = 0;
    bool out_of_memory = false;
    ages_vfx_spawn_group groups[AGES_VFX_MAX_SPAWN_GROUPS];

    for (uint32_t i = 0; i < w->instances.size(); ++i) {
        const uint64_t id = w->instances.id_at(i);
        Instance& inst = w->data[w->instances.index_at(i)];
        inst.slot_count = 0;
        inst.group_count = 0;
        const Effect* effect = find_effect(ctx, inst.effect_id);
        if (!effect || effect->header().emitter_count != inst.emitter_count) continue;
        inst.age += dt;
        for (uint32_t e = 0; e < inst.emitter_count; ++e) {
            const ages_vfx_emitter_desc& d = effect->emitters()[e];
            const uint32_t seed = emitter_seed(inst.seed, e);
            dropped += ages_vfx_kernel_step(&inst.emitters[e], &d, effect->bursts() + d.first_burst, seed, double(dt));
            uint32_t slots = 0;
            const uint32_t count = ages_vfx_kernel_plan(&inst.emitters[e], &d, groups, &slots);
            if (!count || !slots) continue;

            ages_vfx_batch batch;
            memset(&batch, 0, sizeof(batch));
            batch.instance.id = id;
            batch.effect_id = inst.effect_id;
            batch.emitter_index = e;
            batch.sim_target = d.sim_target;
            batch.renderer = d.renderer;
            batch.material_key = d.material_key;
            batch.mesh_key = d.mesh_key;
            batch.slot_count = slots;
            batch.first_group = w->groups.size();
            batch.group_count = count;
            world_bounds(inst.transform, d, &batch);

            ages_vfx_batch_constants c;
            memset(&c, 0, sizeof(c));
            const ages_transform& t = inst.transform;
            c.rotation[0] = t.rot.x;
            c.rotation[1] = t.rot.y;
            c.rotation[2] = t.rot.z;
            c.rotation[3] = t.rot.w;
            c.position[0] = t.pos.x;
            c.position[1] = t.pos.y;
            c.position[2] = t.pos.z;
            c.delta_time = dt;
            c.scale[0] = t.scale.x;
            c.scale[1] = t.scale.y;
            c.scale[2] = t.scale.z;
            c.seed = seed;
            memcpy(c.wind, inst.wind, sizeof(c.wind));
            c.group_count = count;
            c.first_group = batch.first_group;
            c.slot_count = slots;
            c.effect_id = inst.effect_id;
            c.emitter_index = e;

            if (!w->groups.append(groups, count) || !w->batches.push(batch) || !w->constants.push(c)) {
                out_of_memory = true;
                break;
            }
            inst.slot_count += slots;
            inst.group_count += count;
            slot_total += slots;
        }
        if (out_of_memory) break;
    }
    if (out_of_memory) {
        w->clear_plan();
        return AGES_ERR_OUT_OF_MEMORY;
    }
    sort_batches(w);
    w->dropped_groups += dropped;

    out_stats->batch_count = w->batches.size();
    out_stats->group_count = w->groups.size();
    out_stats->slot_count = slot_total;
    out_stats->instance_count = w->instances.size();
    out_stats->dropped_groups = dropped;
    out_stats->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL world_batches(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_view* batches,
                                    const ages_view* groups, const ages_view* constants)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!view_fits(batches, w->batches.size(), sizeof(ages_vfx_batch)) ||
        !view_fits(groups, w->groups.size(), sizeof(ages_vfx_spawn_group)) ||
        !view_fits(constants, w->constants.size(), sizeof(ages_vfx_batch_constants)))
        return AGES_ERR_BUFFER_TOO_SMALL;
    copy_out(batches, w->batches);
    copy_out(groups, w->groups);
    copy_out(constants, w->constants);
    return AGES_OK;
}

ages_result AGES_CALL batch_simulate(ages_plugin_ctx* ctx, ages_vfx_world world, uint32_t batch_index,
                                     uint32_t slot_begin, uint32_t slot_count, const ages_view* out_particles,
                                     uint32_t* out_written)
{
    if (!ctx || !out_written) return AGES_ERR_INVALID_ARG;
    *out_written = 0;
    const World* w = find_world(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (batch_index >= w->batches.size()) return AGES_ERR_INVALID_ARG;
    const ages_vfx_batch& batch = w->batches[batch_index];
    if (slot_begin > batch.slot_count || slot_count > batch.slot_count - slot_begin) return AGES_ERR_INVALID_ARG;
    if (!slot_count) return AGES_OK;
    if (!out_particles || !out_particles->data || out_particles->stride < sizeof(ages_vfx_particle))
        return AGES_ERR_INVALID_ARG;
    if (out_particles->count < slot_count) return AGES_ERR_BUFFER_TOO_SMALL;
    const Effect* effect = find_effect(ctx, batch.effect_id);
    if (!effect || batch.emitter_index >= effect->header().emitter_count) return AGES_ERR_STATE;
    const ages_vfx_batch_constants& c = w->constants[batch_index];
    *out_written = ages_vfx_kernel_simulate(&effect->emitters()[batch.emitter_index], effect->curves(), &c,
                                            w->groups.data() + c.first_group, slot_begin, slot_count,
                                            out_particles->data, out_particles->stride);
    return AGES_OK;
}

}  // namespace vfx
}  // namespace ages
