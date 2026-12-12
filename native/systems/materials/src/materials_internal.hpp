// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal records of the "materials" plugin.
#ifndef AGES_MATERIALS_INTERNAL_HPP
#define AGES_MATERIALS_INTERNAL_HPP

#include <string.h>

#include "ages/ages_materials.h"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/materials/ir.hpp"

namespace ages {
namespace materials {

// ---- documents (host assets: not saved) ------------------------------------

struct Layer {
    uint32_t id;
    uint32_t flags;
    float    value[AGES_MAT_ATTR_COUNT][4];
    ages_mat_texture_binding tex[AGES_MAT_ATTR_COUNT];  // texture_id 0 = none
    float    uv[4];                                     // scale.xy, offset.xy
};

struct Blend {
    uint32_t id;
    ages_mat_blend_desc desc;
};

struct Material {
    uint32_t id;
    int32_t  blend_mode;
    uint32_t flags;
    float    alpha_cutoff;
    uint32_t entry_count;
    ages_mat_entry entries[AGES_MAT_MAX_ENTRIES];
};

// ---- instances -------------------------------------------------------------

struct Switch {
    uint32_t path;
    uint32_t enabled;
};

// The saved part of an instance (apart from `params`).
struct Overrides {
    uint32_t material_id;
    uint32_t max_closures;  // 1..AGES_MAT_MAX_CLOSURES
    uint32_t feature_mask;
    uint32_t param_count;
    uint32_t param_cap;
    uint32_t texture_count;
    uint32_t switch_count;
    ages_mat_param* params;  // host memory, owned by the instance
    ages_mat_texture_override textures[AGES_MAT_MAX_TEXTURES];
    Switch switches[AGES_MAT_MAX_SWITCHES];
};

// What a compile produces, before the numbers: the IR and where its numbers
// come from.
struct Compiled {
    Ir       ir;
    uint64_t hash;
    uint32_t features;
    float    alpha_cutoff;
    uint32_t slab_layer[AGES_MAT_MAX_SLABS];  // layer id per slab
    uint32_t blend_id[AGES_MAT_MAX_SLABS];    // 0 = constant 1
    uint32_t blend_path[AGES_MAT_MAX_SLABS];  // entry path that owns the blend
};

struct Instance {
    Overrides ov;
    // Derived, rebuilt from documents + overrides; not saved.
    ages_mat_compiled info;  // info.param_f4_count == 0: never compiled
    ages_mat_f4* block;      // host memory, AGES_MAT_MAX_PARAM_F4 or null
    ages_mat_texture_slot slots[AGES_MAT_MAX_TEXTURES];
    uint32_t dirty;          // AGES_MAT_DIRTY_*
    int32_t  error;          // of the last compile
    uint32_t pending;        // set_params_batch scratch
};

struct Topology {
    uint64_t hash;
    Ir*      ir;  // host memory
};

}  // namespace materials
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    // Documents, each sorted by id.
    ::ages::Array<::ages::materials::Layer> layers;
    ::ages::Array<::ages::materials::Blend> blends;
    ::ages::Array<::ages::materials::Material> materials;
    ::ages::HandlePool instances;
    ::ages::Array<::ages::materials::Instance> instance_data;  // by HandlePool::index
    ::ages::Array<::ages::materials::Topology> topologies;     // sorted by hash

    explicit ages_plugin_ctx(::ages::Host h) : host(h)
    {
        layers.init(h, AGES_MEM_ASSET);
        blends.init(h, AGES_MEM_ASSET);
        materials.init(h, AGES_MEM_ASSET);
        instances.init(h, AGES_MAT_MAX_INSTANCES);
        instance_data.init(h);
        topologies.init(h, AGES_MEM_GENERAL);
    }
    ~ages_plugin_ctx()
    {
        clear_instances();
        for (uint32_t i = 0; i < topologies.size(); ++i) host.free(topologies[i].ir);
    }
    ages_plugin_ctx(const ages_plugin_ctx&) = delete;
    ages_plugin_ctx& operator=(const ages_plugin_ctx&) = delete;

    void release(::ages::materials::Instance& in)
    {
        if (in.ov.params) host.free(in.ov.params);
        if (in.block) host.free(in.block);
        memset(static_cast<void*>(&in), 0, sizeof(in));
    }
    void clear_instances()
    {
        for (uint32_t i = 0; i < instance_data.size(); ++i) release(instance_data[i]);
        instance_data.clear();
        instances.clear();
    }
    ::ages::materials::Instance* instance(ages_mat_instance h)
    {
        return instances.valid(h.id) ? &instance_data[::ages::HandlePool::index(h.id)] : nullptr;
    }
};

namespace ages {
namespace materials {

// Position of `id` in a document array sorted by id (or where it would go).
template <class T>
uint32_t lower_bound(const Array<T>& a, uint32_t id)
{
    uint32_t lo = 0, hi = a.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (a[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
template <class T>
const T* find_doc(const Array<T>& a, uint32_t id)
{
    const uint32_t i = lower_bound(a, id);
    return i < a.size() && a[i].id == id ? &a[i] : nullptr;
}

inline bool finite4(const ages_mat_f4& v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z) && __builtin_isfinite(v.w);
}

// materials_docs.cpp
void clamp_attr(uint32_t attr, float v[4]);
bool attr_enabled(uint32_t attr, uint32_t features);
ages_result AGES_CALL layer_set(ages_plugin_ctx* ctx, uint32_t id, const ages_mat_layer_desc* desc);
ages_result AGES_CALL layer_remove(ages_plugin_ctx* ctx, uint32_t id);
ages_result AGES_CALL blend_set(ages_plugin_ctx* ctx, uint32_t id, const ages_mat_blend_desc* desc);
ages_result AGES_CALL blend_remove(ages_plugin_ctx* ctx, uint32_t id);
ages_result AGES_CALL material_set(ages_plugin_ctx* ctx, uint32_t id, const ages_mat_material_desc* desc);
ages_result AGES_CALL material_remove(ages_plugin_ctx* ctx, uint32_t id);

// materials_compile.cpp. `ov` supplies material id, switches and options.
ages_result compile(const ages_plugin_ctx& ctx, const Overrides& ov, Compiled* out);
ages_result add_topology(ages_plugin_ctx& ctx, uint64_t hash, const Ir& ir);
const Ir* find_topology(const ages_plugin_ctx& ctx, uint64_t hash);
void fill_info(const Compiled& c, ages_mat_compiled* out);

// materials_block.cpp. `block` holds AGES_MAT_MAX_PARAM_F4 zeroed entries,
// `slots` AGES_MAT_MAX_TEXTURES zeroed entries.
void write_block(const ages_plugin_ctx& ctx, const Overrides& ov, const Compiled& c, ages_mat_f4* block,
                 ages_mat_texture_slot* slots);

// materials_instance.cpp
ages_result rebuild(ages_plugin_ctx& ctx, Instance& in);
void rebuild_all(ages_plugin_ctx& ctx);
bool param_ok(const ages_mat_param& p);
ages_result AGES_CALL material_compile(ages_plugin_ctx* ctx, uint32_t material_id,
                                       const ages_mat_compile_options* options, ages_mat_compiled* out);
ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, uint32_t material_id,
                                      const ages_mat_compile_options* options, ages_mat_instance* out);
ages_result AGES_CALL instance_clone(ages_plugin_ctx* ctx, ages_mat_instance source, ages_mat_instance* out);
ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_mat_instance instance);
ages_result AGES_CALL instance_reset(ages_plugin_ctx* ctx, ages_mat_instance instance);
ages_result AGES_CALL instance_set_params(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                          const ages_mat_param* params, uint32_t count);
ages_result AGES_CALL set_params_batch(ages_plugin_ctx* ctx, const ages_mat_instance* instances,
                                       const ages_mat_param* params, uint32_t count, uint32_t* out_skipped);
ages_result AGES_CALL instance_set_textures(ages_plugin_ctx* ctx, ages_mat_instance instance,
                                            const ages_mat_texture_override* items, uint32_t count);
ages_result AGES_CALL instance_set_layer(ages_plugin_ctx* ctx, ages_mat_instance instance, uint32_t entry_path,
                                         uint32_t enabled);
ages_result AGES_CALL take_dirty(ages_plugin_ctx* ctx, ages_mat_dirty* out, uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_mat_instance instance, ages_mat_compiled* out);
ages_result AGES_CALL instance_write_params(ages_plugin_ctx* ctx, ages_mat_instance instance, ages_mat_f4* out,
                                            uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL instance_textures(ages_plugin_ctx* ctx, ages_mat_instance instance, ages_mat_texture_slot* out,
                                        uint32_t capacity, uint32_t* out_count);
ages_result AGES_CALL topology_hlsl(ages_plugin_ctx* ctx, uint64_t topology_hash, char* out, uint64_t capacity,
                                    uint64_t* out_size);
ages_result AGES_CALL stats(ages_plugin_ctx* ctx, ages_mat_stats* out);

// materials_state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace materials
}  // namespace ages

#endif  // AGES_MATERIALS_INTERNAL_HPP
