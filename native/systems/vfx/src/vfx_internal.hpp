// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal data of the vfx plugin.
#ifndef AGES_VFX_INTERNAL_HPP
#define AGES_VFX_INTERNAL_HPP

#include <stddef.h>
#include <string.h>

#include "ages/core/core.hpp"
#include "ages/vfx_kernel.h"

namespace ages {
namespace vfx {

using ::ages::Array;
using ::ages::HandlePool;
using ::ages::Host;

// A registered effect: one validated, 16-byte aligned copy of its blob.
struct Effect {
    uint32_t id;
    uint32_t size;
    uint8_t* bytes;

    const ages_vfx_effect_blob_header& header() const
    {
        return *reinterpret_cast<const ages_vfx_effect_blob_header*>(bytes);
    }
    const ages_vfx_emitter_desc* emitters() const
    {
        return reinterpret_cast<const ages_vfx_emitter_desc*>(bytes + header().emitters_offset);
    }
    const ages_vfx_burst* bursts() const
    {
        return reinterpret_cast<const ages_vfx_burst*>(bytes + header().bursts_offset);
    }
    const ages_vfx_curve* curves() const
    {
        return reinterpret_cast<const ages_vfx_curve*>(bytes + header().curves_offset);
    }
};

struct Instance {
    uint32_t effect_id;
    uint32_t seed;
    uint32_t content_hash;               // of the effect the emitter states belong to
    uint32_t emitter_count;
    ages_transform transform;
    float wind[3];
    float params[16];
    float age;                           // seconds since play or restart
    uint32_t slot_count;                 // of the last step
    uint32_t group_count;
    ages_vfx_kernel_emitter* emitters;   // emitter_count, host memory
};

struct World {
    explicit World(Host h) : data(h), batches(h), constants(h), groups(h) {}

    ages_vfx_world_desc desc{};
    HandlePool instances;
    Array<Instance> data;                // indexed by HandlePool::index
    // The plan of the last step.
    Array<ages_vfx_batch> batches;
    Array<ages_vfx_batch_constants> constants;
    Array<ages_vfx_spawn_group> groups;
    uint32_t dropped_groups = 0;         // since creation

    void clear_plan()
    {
        batches.clear();
        constants.clear();
        groups.clear();
    }
};

}  // namespace vfx
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::HandlePool worlds;
    ::ages::Array<::ages::vfx::World*> world_data;  // indexed by HandlePool::index
    ::ages::Array<::ages::vfx::Effect> effects;     // sorted by id

    explicit ages_plugin_ctx(::ages::Host h) : host(h), world_data(h), effects(h)
    {
        worlds.init(h, AGES_VFX_MAX_WORLDS);
    }
};

namespace ages {
namespace vfx {

// vfx_effects.cpp
const Effect* find_effect(const ages_plugin_ctx* ctx, uint32_t effect_id);
ages_result AGES_CALL effect_register(ages_plugin_ctx* ctx, uint32_t effect_id, const ages_cview* blob);
ages_result AGES_CALL effect_unregister(ages_plugin_ctx* ctx, uint32_t effect_id);
ages_result AGES_CALL effect_info(ages_plugin_ctx* ctx, uint32_t effect_id, ages_vfx_effect_info* out);
void destroy_effects(ages_plugin_ctx* ctx);

// vfx_world.cpp
World* find_world(const ages_plugin_ctx* ctx, ages_vfx_world world);
Instance* find_instance(World* world, ages_vfx_instance instance);
// Allocate the emitter states for `effect` and start from age 0.
ages_result bind_instance(const Host& host, const Effect& effect, Instance* instance, bool spawning);
void release_instance(const Host& host, Instance* instance);
void destroy_world(const Host& host, World* world);
void destroy_worlds(ages_plugin_ctx* ctx);
ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_vfx_world_desc* desc, ages_vfx_world* out);
ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_vfx_world world);
ages_result AGES_CALL world_info(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_world_info* out);
ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_vfx_instance_desc* desc,
                                      ages_vfx_instance* out);
ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance);
ages_result AGES_CALL instances_update(ages_plugin_ctx* ctx, ages_vfx_world world,
                                       const ages_vfx_instance_update* updates, uint32_t count);
ages_result AGES_CALL instance_play(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance,
                                    uint32_t command);
ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance,
                                    ages_vfx_instance_info* out);

// vfx_plan.cpp
ages_result AGES_CALL world_step(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_vfx_frame_input* input,
                                 ages_vfx_frame_stats* out_stats);
ages_result AGES_CALL world_batches(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_view* batches,
                                    const ages_view* groups, const ages_view* constants);
ages_result AGES_CALL batch_simulate(ages_plugin_ctx* ctx, ages_vfx_world world, uint32_t batch_index,
                                     uint32_t slot_begin, uint32_t slot_count, const ages_view* out_particles,
                                     uint32_t* out_written);

// vfx_state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

inline bool finite_all(const float* v, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        if (!__builtin_isfinite(v[i])) return false;
    return true;
}

}  // namespace vfx
}  // namespace ages

#endif
