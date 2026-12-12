// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The function table of ages_custom.h: argument checks and copies to the host.
// The work is in epic/ (model loader and VM).
#include "custom_internal.hpp"

namespace ages {
namespace custom {
namespace {

// `out` is a caller struct that starts with size and version.
template <class T>
ages_result check_out(const T* out, uint32_t version)
{
    if (!out || out->size < sizeof(T)) return AGES_ERR_INVALID_ARG;
    return out->version == version ? AGES_OK : AGES_ERR_VERSION;
}

// Writes `count` elements of `elem` bytes into a view; a null view is skipped.
ages_result copy_view(const ages_view& view, const void* src, uint64_t count, uint32_t elem)
{
    if (!view.data) return AGES_OK;
    if (view.count < count) return AGES_ERR_BUFFER_TOO_SMALL;
    if (view.stride < elem) return AGES_ERR_INVALID_ARG;
    const uint8_t* from = static_cast<const uint8_t*>(src);
    uint8_t* to = static_cast<uint8_t*>(view.data);
    for (uint64_t i = 0; i < count; ++i) memcpy(to + i * view.stride, from + i * elem, elem);
    return AGES_OK;
}

// The instance's value for parameter `p`: the stored one if its type still
// matches, else the model's default.
ages_custom_value value_of(const Model& m, const Instance& in, uint32_t p)
{
    const ParamRec& rec = m.params()[p];
    for (uint32_t i = 0; i < in.count; ++i)
        if (in.values[i].name_id == rec.name_id && in.values[i].value.type == rec.type) return in.values[i].value;
    return rec.default_value;
}

ages_result AGES_CALL config_set(ages_plugin_ctx* ctx, const ages_custom_config* config)
{
    if (!ctx || !config || config->size < sizeof(*config)) return AGES_ERR_INVALID_ARG;
    if (config->version != AGES_CUSTOM_CONFIG_VERSION) return AGES_ERR_VERSION;
    if (config->flags) return AGES_ERR_INVALID_ARG;
    ctx->config = *config;
    ctx->config.size = sizeof(ctx->config);
    return AGES_OK;
}

// ---- models ----------------------------------------------------------------------
ages_result AGES_CALL model_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size,
                                     uint32_t flags)
{
    if (!ctx || !id || !blob || flags > AGES_ASSET_REG_RETAIN) return AGES_ERR_INVALID_ARG;
    if (size < sizeof(ages_asset_header) || size > (1ull << 31)) return AGES_ERR_CORRUPT_DATA;
    if (ctx->model(id)) return AGES_ERR_STATE;

    void* owned = nullptr;
    // A retained blob must be 8-byte aligned to be read in place; otherwise copy.
    if (flags == AGES_ASSET_REG_COPY || (reinterpret_cast<uintptr_t>(blob) & 7u)) {
        owned = ctx->host.alloc_bytes(size, 16, AGES_MEM_ASSET);
        if (!owned) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(owned, blob, size);
    }
    ModelEntry* entry = ctx->host.create<ModelEntry>();
    ages_result r = entry ? model_load(ctx->host.api(), owned ? owned : blob, size, entry->model)
                          : AGES_ERR_OUT_OF_MEMORY;
    if (r == AGES_OK) {
        entry->id = id;
        entry->owned = owned;
        if (!ctx->models.push(entry)) r = AGES_ERR_OUT_OF_MEMORY;
    }
    if (r != AGES_OK) {
        ctx->host.destroy(entry);
        ctx->host.free(owned);
    }
    return r;
}

ages_result AGES_CALL model_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->models.size(); ++i) {
        ModelEntry* e = ctx->models[i];
        if (e->id != id) continue;
        for (uint32_t k = 0; k < ctx->instances.size(); ++k)
            if (ctx->instance_data[ctx->instances.index_at(k)].model == id) return AGES_ERR_STATE;
        for (uint32_t k = 0; k < ctx->builds.size(); ++k)
            if (ctx->build_data[ctx->builds.index_at(k)]->model == id) return AGES_ERR_STATE;
        ctx->host.free(e->owned);
        ctx->host.destroy(e);
        ctx->models.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL model_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_custom_model_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_out(out, AGES_CUSTOM_MODEL_INFO_VERSION);
    if (r != AGES_OK) return r;
    const ModelEntry* e = ctx->model(id);
    if (!e) return AGES_ERR_NOT_FOUND;
    out->param_count = e->model.param_count();
    out->state_count = e->model.header->state_count;
    out->component_count = e->model.header->component_count;
    out->op_count = e->model.op_count();
    out->content_hash = e->model.content_hash;
    return AGES_OK;
}

ages_result AGES_CALL param_info(ages_plugin_ctx* ctx, ages_asset_id id, uint32_t param, ages_custom_param_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_out(out, AGES_CUSTOM_PARAM_INFO_VERSION);
    if (r != AGES_OK) return r;
    const ModelEntry* e = ctx->model(id);
    if (!e) return AGES_ERR_NOT_FOUND;
    if (param >= e->model.param_count()) return AGES_ERR_INVALID_ARG;
    const ParamRec& p = e->model.params()[param];
    out->name_id = p.name_id;
    out->type = p.type;
    out->option_count = p.option_count;
    out->flags = 0;
    out->min_value = p.min_value;
    out->max_value = p.max_value;
    out->default_value = p.default_value;
    memcpy(out->name, p.name, sizeof(out->name));
    return AGES_OK;
}

ages_result AGES_CALL param_option(ages_plugin_ctx* ctx, ages_asset_id id, uint32_t param, uint32_t option,
                                   ages_custom_option* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const ModelEntry* e = ctx->model(id);
    if (!e) return AGES_ERR_NOT_FOUND;
    if (param >= e->model.param_count() || option >= e->model.params()[param].option_count) return AGES_ERR_INVALID_ARG;
    *out = e->model.section<ages_custom_option>(SEC_OPTIONS)[e->model.params()[param].first_option + option];
    out->name[AGES_CUSTOM_NAME_SIZE - 1] = 0;
    return AGES_OK;
}

ages_result AGES_CALL state_info(ages_plugin_ctx* ctx, ages_asset_id id, uint32_t state, ages_custom_state_info* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_out(out, AGES_CUSTOM_STATE_INFO_VERSION);
    if (r != AGES_OK) return r;
    const ModelEntry* e = ctx->model(id);
    if (!e) return AGES_ERR_NOT_FOUND;
    if (state >= e->model.header->state_count) return AGES_ERR_INVALID_ARG;
    const StateRec& s = e->model.section<StateRec>(SEC_STATES)[state];
    out->name_id = s.name_id;
    out->runtime_param_count = s.param_count;
    memcpy(out->name, s.name, sizeof(out->name));
    return AGES_OK;
}

// Texture parameters are milestone 2.
ages_result AGES_CALL image_register(ages_plugin_ctx*, ages_asset_id, const ages_custom_image_desc*)
{
    return AGES_ERR_UNSUPPORTED;
}
ages_result AGES_CALL image_unregister(ages_plugin_ctx*, ages_asset_id) { return AGES_ERR_UNSUPPORTED; }

// ---- instances ----------------------------------------------------------------------
ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_custom_instance_desc* desc,
                                      ages_custom_instance* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_CUSTOM_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    const ModelEntry* e = ctx->model(desc->model);
    if (!e) return AGES_ERR_NOT_FOUND;
    if (desc->state_index >= e->model.header->state_count || desc->flags) return AGES_ERR_INVALID_ARG;
    const uint64_t id = ctx->instances.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if (index >= ctx->instance_data.size() && !ctx->instance_data.resize(index + 1)) {
        ctx->instances.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Instance in = {};
    in.model = desc->model;
    in.state = desc->state_index;
    ctx->instance_data[index] = in;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_custom_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    ctx->host.free(in->values);
    *in = Instance();
    ctx->instances.free(instance.id);
    return AGES_OK;
}

ages_result AGES_CALL instance_set_state(ages_plugin_ctx* ctx, ages_custom_instance instance, uint32_t state)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const ModelEntry* e = ctx->model(in->model);
    if (!e) return AGES_ERR_STATE;
    if (state >= e->model.header->state_count) return AGES_ERR_INVALID_ARG;
    in->state = state;
    return AGES_OK;
}

ages_result AGES_CALL instance_reset(ages_plugin_ctx* ctx, ages_custom_instance instance)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    in->count = 0;
    return AGES_OK;
}

ages_result AGES_CALL param_set(ages_plugin_ctx* ctx, ages_custom_instance instance, uint32_t param,
                                const ages_custom_value* value)
{
    if (!ctx || !value) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const ModelEntry* e = ctx->model(in->model);
    if (!e) return AGES_ERR_STATE;
    if (param >= e->model.param_count() || value->type != e->model.params()[param].type) return AGES_ERR_INVALID_ARG;
    return store_value(ctx, *in, e->model.params()[param].name_id, *value) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result AGES_CALL param_get(ages_plugin_ctx* ctx, ages_custom_instance instance, uint32_t param,
                                ages_custom_value* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const ModelEntry* e = ctx->model(in->model);
    if (!e) return AGES_ERR_STATE;
    if (param >= e->model.param_count()) return AGES_ERR_INVALID_ARG;
    *out = value_of(e->model, *in, param);
    return AGES_OK;
}

// ---- builds ----------------------------------------------------------------------------
ages_result AGES_CALL build_create(ages_plugin_ctx* ctx, ages_custom_instance instance,
                                   const ages_custom_build_desc* desc, ages_custom_build* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_CUSTOM_BUILD_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->lod_first >= AGES_CUSTOM_MAX_LODS || (desc->flags & ~AGES_CUSTOM_BUILD_PARALLEL))
        return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(instance);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const ModelEntry* e = ctx->model(in->model);
    if (!e) return AGES_ERR_STATE;

    VmOptions options;
    options.lod_first = desc->lod_first;
    options.lod_count = desc->lod_count < AGES_CUSTOM_MAX_LODS ? desc->lod_count : 0;
    options.mips_to_skip = desc->mips_to_skip;
    options.parallel = (desc->flags & AGES_CUSTOM_BUILD_PARALLEL) != 0;
    // The budget covers all builds: a new one gets what the others do not hold now.
    if (ctx->config.memory_budget_bytes) {
        uint64_t held = 0;
        for (uint32_t k = 0; k < ctx->builds.size(); ++k)
            held += ctx->build_data[ctx->builds.index_at(k)]->vm.memory_bytes();
        if (held >= ctx->config.memory_budget_bytes) return AGES_CUSTOM_ERR_BUDGET;
        options.memory_budget = ctx->config.memory_budget_bytes - held;
    }

    Array<ages_custom_value> values(ctx->host, AGES_MEM_GENERAL);
    const uint32_t params = e->model.param_count();
    if (!values.resize(params)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < params; ++i) values[i] = value_of(e->model, *in, i);

    const uint64_t id = ctx->builds.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    Build* build = ctx->host.create<Build>();
    if (!build || (index >= ctx->build_data.size() && !ctx->build_data.resize(index + 1))) {
        ctx->host.destroy(build);
        ctx->builds.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    build->model = in->model;
    build->vm.start(ctx->host.api(), &e->model, values.data(), options);
    ctx->build_data[index] = build;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL build_step(ages_plugin_ctx* ctx, ages_custom_build handle, uint64_t budget_ns,
                                 const int32_t* cancel, ages_custom_build_status* status)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (status) {
        const ages_result r = check_out(status, AGES_CUSTOM_BUILD_STATUS_VERSION);
        if (r != AGES_OK) return r;
    }
    Build* build = ctx->build(handle);
    if (!build) return AGES_ERR_INVALID_HANDLE;
    const ages_host_api* host = ctx->host.api();
    const uint64_t begin = host->time_ns(host->user);
    const ages_result r = build->vm.step(budget_ns, cancel);
    build->time_ns += host->time_ns(host->user) - begin;
    if (r == AGES_OK) build->state = AGES_CUSTOM_BUILD_DONE;
    else if (r < 0) {
        build->state = AGES_CUSTOM_BUILD_FAILED;
        build->result = r;
    }
    if (status) {
        status->state = build->state;
        status->result = build->result;
        status->ops_done = build->vm.ops_done();
        status->ops_scheduled = build->vm.ops_scheduled();
        status->memory_bytes = build->vm.memory_bytes();
        status->time_ns = build->time_ns;
    }
    return r;
}

ages_result AGES_CALL build_release(ages_plugin_ctx* ctx, ages_custom_build handle)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Build* build = ctx->build(handle);
    if (!build) return AGES_ERR_INVALID_HANDLE;
    ctx->build_data[HandlePool::index(handle.id)] = nullptr;
    ctx->builds.free(handle.id);
    ctx->host.destroy(build);
    return AGES_OK;
}

// ---- results ------------------------------------------------------------------------------
ages_result results_of(ages_plugin_ctx* ctx, ages_custom_build handle, const Results** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Build* build = ctx->build(handle);
    if (!build) return AGES_ERR_INVALID_HANDLE;
    if (build->state != AGES_CUSTOM_BUILD_DONE) return AGES_ERR_STATE;
    *out = &build->vm.results();
    return AGES_OK;
}

ages_result lod_of(ages_plugin_ctx* ctx, ages_custom_build handle, uint32_t component, uint32_t lod,
                   const ResultLod** out)
{
    const Results* results = nullptr;
    const ages_result r = results_of(ctx, handle, &results);
    if (r != AGES_OK) return r;
    if (component >= uint32_t(results->components.Num()) ||
        lod >= uint32_t(results->components[int32(component)].lods.Num()))
        return AGES_ERR_INVALID_ARG;
    *out = &results->components[int32(component)].lods[int32(lod)];
    return AGES_OK;
}

ages_result AGES_CALL build_info(ages_plugin_ctx* ctx, ages_custom_build build, ages_custom_build_info* out)
{
    const Results* results = nullptr;
    ages_result r = results_of(ctx, build, &results);
    if (r == AGES_OK) r = check_out(out, AGES_CUSTOM_BUILD_INFO_VERSION);
    if (r != AGES_OK) return r;
    out->component_count = uint32_t(results->components.Num());
    out->image_count = uint32_t(results->images.Num());
    out->memory_bytes = ctx->build(build)->vm.memory_bytes();
    return AGES_OK;
}

ages_result AGES_CALL component_info(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component,
                                     ages_custom_component_info* out)
{
    const Results* results = nullptr;
    ages_result r = results_of(ctx, build, &results);
    if (r == AGES_OK) r = check_out(out, AGES_CUSTOM_COMPONENT_INFO_VERSION);
    if (r != AGES_OK) return r;
    if (component >= uint32_t(results->components.Num())) return AGES_ERR_INVALID_ARG;
    const ResultComponent& c = results->components[int32(component)];
    out->name_id = c.name_id;
    out->lod_count = uint32_t(c.lods.Num());
    out->bone_count = uint32_t(c.bones.Num());
    out->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL bones_copy(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component,
                                 const ages_view* out_bones)
{
    const Results* results = nullptr;
    const ages_result r = results_of(ctx, build, &results);
    if (r != AGES_OK) return r;
    if (!out_bones || component >= uint32_t(results->components.Num())) return AGES_ERR_INVALID_ARG;
    const ResultComponent& c = results->components[int32(component)];
    return copy_view(*out_bones, c.bones.GetData(), uint64_t(c.bones.Num()), sizeof(ages_custom_bone));
}

ages_result AGES_CALL lod_info(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component, uint32_t lod,
                               ages_custom_lod_info* out)
{
    const ResultLod* l = nullptr;
    ages_result r = lod_of(ctx, build, component, lod, &l);
    if (r == AGES_OK) r = check_out(out, AGES_CUSTOM_LOD_INFO_VERSION);
    if (r != AGES_OK) return r;
    const Mesh& m = l->mesh;
    out->vertex_count = m.vertex_count();
    out->index_count = uint32_t(m.indices.Num());
    out->surface_count = uint32_t(l->surfaces.Num());
    out->uv_count = 0;
    for (uint32_t i = 0; i < AGES_CUSTOM_MAX_UVS; ++i)
        if (m.uvs[i].Num()) out->uv_count = i + 1;
    out->influences = m.bone_indices.Num() ? m.influences : 0;
    out->attributes = (m.normals.Num() ? AGES_CUSTOM_MESH_NORMALS : 0u) |
                      (m.tangents.Num() ? AGES_CUSTOM_MESH_TANGENTS : 0u) |
                      (m.colors.Num() ? AGES_CUSTOM_MESH_COLORS : 0u) | (out->influences ? AGES_CUSTOM_MESH_SKIN : 0u);
    return AGES_OK;
}

ages_result AGES_CALL mesh_copy(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component, uint32_t lod,
                                const ages_custom_mesh_out* out)
{
    const ResultLod* l = nullptr;
    ages_result r = lod_of(ctx, build, component, lod, &l);
    if (r == AGES_OK) r = check_out(out, AGES_CUSTOM_MESH_OUT_VERSION);
    if (r != AGES_OK) return r;
    const Mesh& m = l->mesh;
    // A stream the mesh lacks leaves its view untouched.
    auto stream = [&](const ages_view& view, const void* data, int64_t count, uint32_t elem) {
        if (r == AGES_OK && count) r = copy_view(view, data, uint64_t(count), elem);
    };
    stream(out->positions, m.positions.GetData(), m.positions.Num(), 12);
    stream(out->normals, m.normals.GetData(), m.normals.Num(), 12);
    stream(out->tangents, m.tangents.GetData(), m.tangents.Num(), 16);
    stream(out->colors, m.colors.GetData(), m.colors.Num(), 16);
    for (uint32_t i = 0; i < AGES_CUSTOM_MAX_UVS; ++i)
        stream(out->uvs[i], m.uvs[i].GetData(), m.uvs[i].Num(), 8);
    // bone_indices and bone_weights are one element per (vertex, influence).
    stream(out->bone_indices, m.bone_indices.GetData(), m.bone_indices.Num(), 2);
    stream(out->bone_weights, m.bone_weights.GetData(), m.bone_weights.Num(), 4);
    stream(out->indices, m.indices.GetData(), m.indices.Num(), 4);
    return r;
}

ages_result AGES_CALL surface_info(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component, uint32_t lod,
                                   uint32_t surface, ages_custom_surface_info* out)
{
    const ResultLod* l = nullptr;
    ages_result r = lod_of(ctx, build, component, lod, &l);
    if (r == AGES_OK) r = check_out(out, AGES_CUSTOM_SURFACE_INFO_VERSION);
    if (r != AGES_OK) return r;
    if (surface >= uint32_t(l->surfaces.Num())) return AGES_ERR_INVALID_ARG;
    const ResultSurface& s = l->surfaces[int32(surface)];
    out->name_id = s.name_id;
    out->value_count = uint32_t(s.values.Num());
    out->material_ref = s.material_ref;
    out->first_index = s.first_index;
    out->index_count = s.index_count;
    return AGES_OK;
}

ages_result AGES_CALL surface_values_copy(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t component,
                                          uint32_t lod, uint32_t surface, const ages_view* out_values)
{
    const ResultLod* l = nullptr;
    const ages_result r = lod_of(ctx, build, component, lod, &l);
    if (r != AGES_OK) return r;
    if (!out_values || surface >= uint32_t(l->surfaces.Num())) return AGES_ERR_INVALID_ARG;
    const ResultSurface& s = l->surfaces[int32(surface)];
    return copy_view(*out_values, s.values.GetData(), uint64_t(s.values.Num()), sizeof(ages_custom_surface_value));
}

ages_result AGES_CALL image_info(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t image,
                                 ages_custom_image_info* out)
{
    const Results* results = nullptr;
    ages_result r = results_of(ctx, build, &results);
    if (r == AGES_OK) r = check_out(out, AGES_CUSTOM_IMAGE_INFO_VERSION);
    if (r != AGES_OK) return r;
    if (image >= uint32_t(results->images.Num())) return AGES_ERR_INVALID_ARG;
    const ResultImage& im = results->images[int32(image)];
    out->width = im.image.width;
    out->height = im.image.height;
    out->mip_count = im.image.mips;
    out->format = im.image.format;
    out->byte_size = uint64_t(im.image.data.Num());
    out->content_hash = im.content_hash;
    return AGES_OK;
}

ages_result AGES_CALL image_copy(ages_plugin_ctx* ctx, ages_custom_build build, uint32_t image, const ages_buffer* out)
{
    const Results* results = nullptr;
    const ages_result r = results_of(ctx, build, &results);
    if (r != AGES_OK) return r;
    if (!out || !out->data || image >= uint32_t(results->images.Num())) return AGES_ERR_INVALID_ARG;
    const Image& im = results->images[int32(image)].image;
    if (out->size < uint64_t(im.data.Num())) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(out->data, im.data.GetData(), size_t(im.data.Num()));
    return AGES_OK;
}

}  // namespace

bool store_value(ages_plugin_ctx* ctx, Instance& in, uint32_t name_id, const ages_custom_value& value)
{
    for (uint32_t i = 0; i < in.count; ++i)
        if (in.values[i].name_id == name_id) {
            in.values[i].value = value;
            return true;
        }
    if (in.count == in.capacity) {
        const uint32_t capacity = in.capacity ? in.capacity * 2 : 8;
        if (capacity > 2 * AGES_CUSTOM_MAX_PARAMS) return false;
        StoredValue* bigger = ctx->host.alloc<StoredValue>(capacity, AGES_MEM_STATE);
        if (!bigger) return false;
        if (in.count) memcpy(bigger, in.values, in.count * sizeof(StoredValue));
        ctx->host.free(in.values);
        in.values = bigger;
        in.capacity = capacity;
    }
    StoredValue stored = {};
    stored.name_id = name_id;
    stored.value = value;
    in.values[in.count++] = stored;
    return true;
}

void clear_state(ages_plugin_ctx* ctx, bool keep_models)
{
    for (uint32_t k = 0; k < ctx->builds.size(); ++k) ctx->host.destroy(ctx->build_data[ctx->builds.index_at(k)]);
    for (uint32_t k = 0; k < ctx->instances.size(); ++k) {
        // A failed state load can leave ids without a record behind them.
        const uint32_t index = ctx->instances.index_at(k);
        if (index < ctx->instance_data.size()) ctx->host.free(ctx->instance_data[index].values);
    }
    ctx->builds.clear();
    ctx->build_data.clear();
    ctx->instances.clear();
    ctx->instance_data.clear();
    if (keep_models) return;
    for (ModelEntry* e : ctx->models) {
        ctx->host.free(e->owned);
        ctx->host.destroy(e);
    }
    ctx->models.clear();
}

const ages_custom_api kApi = {
    sizeof(ages_custom_api), AGES_CUSTOM_API_MINOR,
    config_set,
    model_register, model_unregister, model_info, param_info, param_option, state_info,
    image_register, image_unregister,
    instance_create, instance_destroy, instance_set_state, instance_reset, param_set, param_get,
    build_create, build_step, build_release,
    build_info, component_info, bones_copy, lod_info, mesh_copy, surface_info, surface_values_copy,
    image_info, image_copy,
};

}  // namespace custom
}  // namespace ages
