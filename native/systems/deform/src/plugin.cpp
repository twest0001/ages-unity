// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "deform" plugin: descriptor, function table and cooked handles. The
// compiler is behind compile_graph, the runtime behind rt_*, state in state.cpp.

#include <string.h>

#include "src/internal/ages_deform_model.h"

namespace ages {
namespace deform {

struct Cooked {
    Program program;
    Array<ages_deform_diagnostic> diagnostics;
    ages_result status;
    uint64_t blob_size;
};

}  // namespace deform
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : host(h)
    {
        ages::deform::world_init(world, h);
        cooked_ids.init(h);
        cooked.init(h);
    }
    ~ages_plugin_ctx()
    {
        for (ages::deform::Cooked* c : cooked) destroy_cooked(c);
        ages::deform::world_destroy(world);
    }
    void destroy_cooked(ages::deform::Cooked* c)
    {
        if (!c) return;
        c->program.reset();
        host.destroy(c);
    }
    ages::Host host;
    ages::deform::World world;
    ages::HandlePool cooked_ids;
    ages::Array<ages::deform::Cooked*> cooked;  // by HandlePool::index
};

namespace ages {
namespace deform {
namespace {

#define AGES_NEED(condition) \
    do {                     \
        if (!(condition)) return AGES_ERR_INVALID_ARG; \
    } while (0)

Cooked* find_cooked(ages_plugin_ctx* ctx, ages_deform_cooked handle)
{
    return ctx->cooked_ids.valid(handle.id) ? ctx->cooked[HandlePool::index(handle.id)] : nullptr;
}

ages_result AGES_CALL count_bytes(void* user, const void*, uint64_t size)
{
    *static_cast<uint64_t*>(user) += size;
    return AGES_OK;
}

// ---- cook ---------------------------------------------------------------------
ages_result AGES_CALL cook(ages_plugin_ctx* ctx, const ages_deform_graph_desc* desc, ages_deform_cooked* out)
{
    AGES_NEED(ctx && desc && out);
    out->id = AGES_NULL_ID;
    Cooked* c = ctx->host.create<Cooked>();
    if (!c) return AGES_ERR_OUT_OF_MEMORY;
    c->program.init(ctx->host);
    c->diagnostics.init(ctx->host);
    c->blob_size = 0;
    c->status = compile_graph(ctx->host, *desc, c->program, c->diagnostics);
    if (c->status == AGES_OK) {
        const ages_writer counter = {&c->blob_size, count_bytes};
        c->status = program_write(ctx->host, c->program, &counter);
    }
    if (c->status != AGES_OK && c->status != AGES_DEFORM_ERR_GRAPH) {
        const ages_result status = c->status;
        ctx->destroy_cooked(c);
        return status;
    }
    const uint64_t id = ctx->cooked_ids.alloc();
    if (id == AGES_NULL_ID ||
        (HandlePool::index(id) >= ctx->cooked.size() && !ctx->cooked.resize(HandlePool::index(id) + 1))) {
        ctx->cooked_ids.free(id);
        ctx->destroy_cooked(c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->cooked[HandlePool::index(id)] = c;
    out->id = id;
    return c->status;
}

ages_result AGES_CALL cooked_get_info(ages_plugin_ctx* ctx, ages_deform_cooked cooked, ages_deform_cooked_info* out)
{
    AGES_NEED(ctx && out);
    const Cooked* c = find_cooked(ctx, cooked);
    if (!c) return AGES_ERR_NOT_FOUND;
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = 1;
    for (const ages_deform_diagnostic& d : c->diagnostics) {
        if (d.severity == AGES_DEFORM_SEVERITY_ERROR) ++out->error_count;
        else ++out->warning_count;
    }
    out->kernel_count = c->program.kernels.size();
    out->dispatch_count = c->program.dispatches.size();
    out->buffer_count = c->program.buffers.size();
    out->variable_count = c->program.variables.size();
    out->blob_size = c->blob_size;
    return AGES_OK;
}

template <class T>
ages_result copy_out(const T* from, uint32_t total, T* out, uint32_t capacity, uint32_t* out_count)
{
    AGES_NEED(out_count && (out || !capacity));
    const uint32_t n = total < capacity ? total : capacity;
    if (n) memcpy(out, from, size_t(n) * sizeof(T));
    *out_count = total;
    return AGES_OK;
}

ages_result AGES_CALL cooked_get_diagnostics(ages_plugin_ctx* ctx, ages_deform_cooked cooked,
                                             ages_deform_diagnostic* out, uint32_t capacity, uint32_t* out_count)
{
    AGES_NEED(ctx);
    const Cooked* c = find_cooked(ctx, cooked);
    if (!c) return AGES_ERR_NOT_FOUND;
    return copy_out(c->diagnostics.data(), c->diagnostics.size(), out, capacity, out_count);
}

ages_result AGES_CALL cooked_serialize(ages_plugin_ctx* ctx, ages_deform_cooked cooked, const ages_writer* out)
{
    AGES_NEED(ctx && out && out->write);
    const Cooked* c = find_cooked(ctx, cooked);
    if (!c) return AGES_ERR_NOT_FOUND;
    if (c->status != AGES_OK) return AGES_ERR_STATE;
    return program_write(ctx->host, c->program, out);
}

ages_result AGES_CALL cooked_destroy(ages_plugin_ctx* ctx, ages_deform_cooked cooked)
{
    AGES_NEED(ctx);
    Cooked* c = find_cooked(ctx, cooked);
    if (!c) return AGES_ERR_NOT_FOUND;
    ctx->cooked[HandlePool::index(cooked.id)] = nullptr;
    ctx->cooked_ids.free(cooked.id);
    ctx->destroy_cooked(c);
    return AGES_OK;
}

// ---- programs -----------------------------------------------------------------
ages_result AGES_CALL program_register(ages_plugin_ctx* ctx, uint64_t id, const void* blob, uint64_t size)
{
    AGES_NEED(ctx && blob && size && id != AGES_NULL_ID);
    return rt_program_register(ctx->world, id, blob, size);
}

ages_result AGES_CALL program_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    AGES_NEED(ctx);
    return rt_program_unregister(ctx->world, id);
}

ages_result AGES_CALL program_get_info(ages_plugin_ctx* ctx, uint64_t id, ages_deform_program_info* out)
{
    AGES_NEED(ctx && out);
    const ProgramEntry* e = find_program(ctx->world, id);
    if (!e) return AGES_ERR_NOT_FOUND;
    const Program& p = e->program;
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = 1;
    out->kernel_count = p.kernels.size();
    out->dispatch_count = p.dispatches.size();
    out->buffer_count = p.buffers.size();
    out->variable_count = p.variables.size();
    for (const ProgramDispatch& d : p.dispatches)
        out->constant_bytes += (p.kernels[d.kernel].constant_size + AGES_DEFORM_CONSTANT_ALIGN - 1) &
                               ~(AGES_DEFORM_CONSTANT_ALIGN - 1);
    out->di_mask = p.di_mask;
    return AGES_OK;
}

ages_result AGES_CALL program_get_kernel(ages_plugin_ctx* ctx, uint64_t id, uint32_t index,
                                         ages_deform_kernel_info* out)
{
    AGES_NEED(ctx && out);
    const ProgramEntry* e = find_program(ctx->world, id);
    if (!e || index >= e->program.kernels.size()) return AGES_ERR_NOT_FOUND;
    const ProgramKernel& k = e->program.kernels[index];
    memset(out, 0, sizeof *out);
    memcpy(out->group_size, k.group_size, sizeof k.group_size);
    out->binding_count = k.slot_count;
    out->constant_size = k.constant_size;
    out->source_length = k.source_length;
    memcpy(out->entry, k.entry, sizeof out->entry);
    out->source = e->program.text.data() + k.source_offset;
    return AGES_OK;
}

ages_result AGES_CALL program_get_bindings(ages_plugin_ctx* ctx, uint64_t id, uint32_t index,
                                           ages_deform_binding_info* out, uint32_t capacity, uint32_t* out_count)
{
    AGES_NEED(ctx);
    const ProgramEntry* e = find_program(ctx->world, id);
    if (!e || index >= e->program.kernels.size()) return AGES_ERR_NOT_FOUND;
    const ProgramKernel& k = e->program.kernels[index];
    return copy_out(e->program.slots.data() + k.first_slot, k.slot_count, out, capacity, out_count);
}

ages_result AGES_CALL program_get_variables(ages_plugin_ctx* ctx, uint64_t id, ages_deform_variable_info* out,
                                            uint32_t capacity, uint32_t* out_count)
{
    AGES_NEED(ctx && out_count && (out || !capacity));
    const ProgramEntry* e = find_program(ctx->world, id);
    if (!e) return AGES_ERR_NOT_FOUND;
    const uint32_t total = e->program.variables.size();
    for (uint32_t i = 0; i < total && i < capacity; ++i) {
        const ProgramVariable& v = e->program.variables[i];
        out[i].name_id = v.name_id;
        out[i].type = v.type;
        memcpy(out[i].name, v.name, sizeof out[i].name);
    }
    *out_count = total;
    return AGES_OK;
}

// ---- meshes -------------------------------------------------------------------
ages_result AGES_CALL mesh_register(ages_plugin_ctx* ctx, uint64_t id, const ages_deform_mesh_desc* desc)
{
    AGES_NEED(ctx && desc && id != AGES_NULL_ID);
    AGES_NEED(desc->size >= sizeof *desc && desc->version == AGES_DEFORM_MESH_DESC_VERSION);
    return rt_mesh_register(ctx->world, id, desc);
}

ages_result AGES_CALL mesh_unregister(ages_plugin_ctx* ctx, uint64_t id)
{
    AGES_NEED(ctx);
    return rt_mesh_unregister(ctx->world, id);
}

ages_result AGES_CALL mesh_get_stream(ages_plugin_ctx* ctx, uint64_t id, int32_t stream, ages_deform_stream* out)
{
    AGES_NEED(ctx && out && stream > 0 && stream < static_cast<int32_t>(AGES_DEFORM_STREAM_SLOTS));
    const Mesh* m = find_mesh(ctx->world, id);
    if (!m || !m->streams[stream].count) return AGES_ERR_NOT_FOUND;
    out->data = m->streams[stream].bytes.data();
    out->stride = m->streams[stream].stride;
    out->count = m->streams[stream].count;
    return AGES_OK;
}

// ---- instances ----------------------------------------------------------------
ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, uint64_t program_id, uint64_t mesh_id,
                                      ages_deform_instance* out)
{
    AGES_NEED(ctx && out);
    return rt_instance_create(ctx->world, program_id, mesh_id, out);
}
ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_deform_instance i)
{
    AGES_NEED(ctx);
    return rt_instance_destroy(ctx->world, i);
}
ages_result AGES_CALL instance_set_output_layout(ages_plugin_ctx* ctx, ages_deform_instance i,
                                                 const ages_deform_vertex_layout* layout)
{
    AGES_NEED(ctx && layout);
    return rt_instance_set_output_layout(ctx->world, i, layout);
}
ages_result AGES_CALL instance_set_variables(ages_plugin_ctx* ctx, ages_deform_instance i, const uint32_t* ids,
                                             const float* values, uint32_t count)
{
    AGES_NEED(ctx && (!count || (ids && values)));
    return rt_instance_set_variables(ctx->world, i, ids, values, count);
}
ages_result AGES_CALL instance_set_morph_weights(ages_plugin_ctx* ctx, ages_deform_instance i, const float* weights,
                                                 uint32_t count)
{
    AGES_NEED(ctx && (!count || weights));
    return rt_instance_set_morph_weights(ctx->world, i, weights, count);
}
ages_result AGES_CALL instance_set_mask(ages_plugin_ctx* ctx, ages_deform_instance i, uint32_t name_id,
                                        const uint16_t* bones, uint32_t count)
{
    AGES_NEED(ctx && (!count || bones));
    return rt_instance_set_mask(ctx->world, i, name_id, bones, count);
}
ages_result AGES_CALL instance_set_transform(ages_plugin_ctx* ctx, ages_deform_instance i,
                                             const ages_deform_affine* mesh_to_world)
{
    AGES_NEED(ctx && mesh_to_world);
    return rt_instance_set_transform(ctx->world, i, mesh_to_world);
}
ages_result AGES_CALL instance_trigger(ages_plugin_ctx* ctx, ages_deform_instance i, uint32_t name_id)
{
    AGES_NEED(ctx);
    return rt_instance_trigger(ctx->world, i, name_id);
}
ages_result AGES_CALL instance_reset(ages_plugin_ctx* ctx, ages_deform_instance i)
{
    AGES_NEED(ctx);
    return rt_instance_reset(ctx->world, i);
}
ages_result AGES_CALL instance_get_buffers(ages_plugin_ctx* ctx, ages_deform_instance i, ages_deform_buffer_desc* out,
                                           uint32_t capacity, uint32_t* out_count)
{
    AGES_NEED(ctx && out_count && (out || !capacity));
    return rt_instance_get_buffers(ctx->world, i, out, capacity, out_count);
}
ages_result AGES_CALL instance_get_buffer_data(ages_plugin_ctx* ctx, ages_deform_instance i, uint32_t index,
                                               ages_deform_stream* out)
{
    AGES_NEED(ctx && out);
    return rt_instance_get_buffer_data(ctx->world, i, index, out);
}

// ---- jobs and frame -----------------------------------------------------------
ages_result AGES_CALL skin_matrices_range(ages_plugin_ctx* ctx, const ages_deform_skin_job* job, uint32_t begin,
                                          uint32_t end)
{
    AGES_NEED(ctx && job);
    return rt_skin_matrices(*job, begin, end);
}
ages_result AGES_CALL skin_reference_range(ages_plugin_ctx* ctx, const ages_deform_reference_job* job, uint32_t begin,
                                           uint32_t end)
{
    AGES_NEED(ctx && job);
    return rt_skin_reference(*job, begin, end);
}
ages_result AGES_CALL frame_plan(ages_plugin_ctx* ctx, const ages_deform_frame* frame,
                                 const ages_deform_instance* instances, uint32_t count, ages_deform_dispatch* out_d,
                                 uint32_t cap_d, ages_deform_binding* out_b, uint32_t cap_b, uint8_t* out_c,
                                 uint32_t cap_c, ages_deform_plan_counts* out_counts)
{
    AGES_NEED(ctx && frame && out_counts && (!count || instances));
    AGES_NEED(frame->size >= sizeof *frame && frame->version == AGES_DEFORM_FRAME_VERSION);
    AGES_NEED((out_d || !cap_d) && (out_b || !cap_b) && (out_c || !cap_c));
    return rt_frame_plan(ctx->world, *frame, instances, count, out_d, cap_d, out_b, cap_b, out_c, cap_c, out_counts);
}
ages_result AGES_CALL stats_get(ages_plugin_ctx* ctx, ages_deform_stats* out)
{
    AGES_NEED(ctx && out);
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = 1;
    out->instance_count = ctx->world.instance_ids.size();
    out->program_count = ctx->world.programs.size();
    out->mesh_count = ctx->world.meshes.size();
    out->last_dispatch_count = ctx->world.last_dispatch_count;
    return AGES_OK;  // bytes_allocated: the host's allocator counts by tag
}

const ages_deform_api kApi = {
    sizeof(ages_deform_api), AGES_DEFORM_API_MINOR,
    cook, cooked_get_info, cooked_get_diagnostics, cooked_serialize, cooked_destroy,
    program_register, program_unregister, program_get_info, program_get_kernel, program_get_bindings,
    program_get_variables,
    mesh_register, mesh_unregister, mesh_get_stream,
    instance_create, instance_destroy, instance_set_output_layout, instance_set_variables, instance_set_morph_weights,
    instance_set_mask, instance_set_transform, instance_trigger, instance_reset, instance_get_buffers,
    instance_get_buffer_data,
    skin_matrices_range, skin_reference_range, frame_plan, stats_get,
};

// ---- plugin -------------------------------------------------------------------
ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    AGES_NEED(host && out && host->size >= sizeof(*host));
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    AGES_NEED(ctx && out && out->write);
    return world_save(ctx->world, out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    AGES_NEED(ctx && blob);
    return world_load(ctx->world, blob, size);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    AGES_NEED(ctx && key && out);
    if (!strcmp(key, "max_vertices")) *out = AGES_DEFORM_MAX_VERTICES;
    else if (!strcmp(key, "max_bones")) *out = AGES_DEFORM_MAX_BONES;
    else if (!strcmp(key, "max_influences")) *out = AGES_DEFORM_MAX_INFLUENCES;
    else if (!strcmp(key, "max_morphs")) *out = AGES_DEFORM_MAX_MORPHS;
    else if (!strcmp(key, "max_instances")) *out = AGES_DEFORM_MAX_INSTANCES;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "deform", AGES_BUILD_ID, AGES_DEFORM_API_MAJOR, AGES_DEFORM_API_MINOR,
    AGES_DEFORM_STATE_SCHEMA, AGES_DEFORM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace deform
}  // namespace ages

AGES_PLUGIN_ENTRY(deform) { return host_abi_major == AGES_ABI_MAJOR ? &ages::deform::kDesc : nullptr; }
