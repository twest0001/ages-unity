// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "facerig" plugin: descriptor, function table, asset registry and
// instances. Cooked blobs are in blob.cpp, the frame in frame.cpp, hot-swap
// state in state.cpp.
#include "internal.hpp"

namespace ages {
namespace facerig {

bool bind_instance(const Host& host, Instance* inst, const Rig* rig)
{
    Instance n = *inst;
    if (rig) {
        n.gui_count = rig->view.gui_count;
        n.raw_count = rig->view.raw_count;
        n.mask_count = rig->view.network_mask_count;
    }
    const uint64_t inputs = rig ? rig->view.input_count : 0u;
    const uint64_t attrs = rig ? uint64_t(rig->view.joint_count) * AGES_FACERIG_JOINT_ATTRS : 0u;
    const uint64_t scratch = rig ? ages_facerig_epic_ext_scratch_floats(&rig->view) : 0u;
    const uint64_t total = uint64_t(n.gui_count) + n.raw_count + n.mask_count + inputs + attrs + scratch;
    float* mem = host.alloc<float>(total ? total : 1u, AGES_MEM_STATE);
    if (!mem) return false;
    memset(mem, 0, size_t(total ? total : 1u) * sizeof(float));
    n.mem = mem;
    n.gui = mem;
    n.raw = n.gui + n.gui_count;
    n.mask = n.raw + n.raw_count;
    float* rest = n.mask + n.mask_count;
    n.inputs = rig ? rest : nullptr;
    n.attrs = rig ? rest + inputs : nullptr;
    n.scratch = rig ? rest + inputs + attrs : nullptr;
    for (uint32_t i = 0; i < n.mask_count; ++i) n.mask[i] = 1.0f;
    if (rig) apply_raw_defaults(*rig, n.raw);

    if (inst->mem) {
        if (inst->gui_count == n.gui_count && inst->raw_count == n.raw_count && inst->mask_count == n.mask_count) {
            memcpy(n.gui, inst->gui, size_t(n.gui_count) * sizeof(float));
            memcpy(n.raw, inst->raw, size_t(n.raw_count) * sizeof(float));
            memcpy(n.mask, inst->mask, size_t(n.mask_count) * sizeof(float));
        } else {
            host.logf(AGES_LOG_WARN, "facerig", "rig %llu changed its controls: an instance was reset to neutral",
                      static_cast<unsigned long long>(n.rig));
            n.source = kSourceRaw;
        }
        host.free(inst->mem);
    }
    if (rig && n.lod >= rig->view.lod_count) n.lod = rig->view.lod_count - 1u;
    *inst = n;
    return true;
}

void clear_instances(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) ctx->host.free(ctx->instances[i].mem);
    ctx->instances.clear();
    ctx->pool.clear();
}

namespace {

uint32_t ref_count(const ages_plugin_ctx* ctx, ages_asset_id id)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i)
        if (ctx->instances[ctx->pool.index_at(i)].rig == id) ++n;
    return n;
}

uint32_t kind_count(const Rig& rig, int32_t kind) { return rig.name_first[kind + 1] - rig.name_first[kind]; }

// ---- cooking ------------------------------------------------------------------

ages_result AGES_CALL rig_cook(ages_plugin_ctx* ctx, const ages_facerig_rig_desc* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_FACERIG_RIG_DESC_VERSION) return AGES_ERR_VERSION;
    return write_blob(ctx->host, *desc, nullptr, out);
}

ages_result AGES_CALL dna_cook(ages_plugin_ctx* ctx, const void* bytes, uint64_t byte_count,
                               const ages_facerig_dna_options* options, const ages_writer* out)
{
    if (!ctx || !bytes || !byte_count || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (options) {
        if (options->size < sizeof(*options)) return AGES_ERR_INVALID_ARG;
        if (options->version != AGES_FACERIG_DNA_OPTIONS_VERSION) return AGES_ERR_VERSION;
    }
    ages_facerig_epic_parsed parsed;
    memset(&parsed, 0, sizeof(parsed));
    ages_result res = ages_facerig_epic_dna_parse(ctx->host.api(), bytes, byte_count, options, &parsed);
    if (res != AGES_OK) return res;
    res = write_blob(ctx->host, parsed.desc, &parsed.source, out);
    ages_facerig_epic_dna_free(ctx->host.api(), &parsed);
    return res;
}

// ---- assets ----------------------------------------------------------------------

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t blob_size,
                                     uint32_t flags)
{
    if (!ctx || !id || !blob || flags > AGES_ASSET_REG_RETAIN) return AGES_ERR_INVALID_ARG;
    if (blob_size > AGES_FACERIG_MAX_BLOB_BYTES) return AGES_ERR_CORRUPT_DATA;
    if (ctx->find_rig(id) || ctx->rigs.size() >= AGES_FACERIG_MAX_ASSETS) return AGES_ERR_STATE;
    if (!ctx->rigs.reserve(ctx->rigs.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
    Rig* rig = ctx->host.alloc<Rig>(1, AGES_MEM_ASSET);
    if (!rig) return AGES_ERR_OUT_OF_MEMORY;
    memset(static_cast<void*>(rig), 0, sizeof(Rig));
    rig->id = id;
    rig->blob_size = blob_size;
    if (flags == AGES_ASSET_REG_RETAIN) {
        rig->blob = static_cast<const uint8_t*>(blob);
    } else {
        rig->owned_blob = ctx->host.alloc_bytes(blob_size ? blob_size : 1u, 16, AGES_MEM_ASSET);
        if (!rig->owned_blob) {
            free_rig(ctx->host, rig);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memcpy(rig->owned_blob, blob, size_t(blob_size));
        rig->blob = static_cast<const uint8_t*>(rig->owned_blob);
    }
    const ages_result res = load_rig(ctx->host, rig);
    if (res != AGES_OK) {
        free_rig(ctx->host, rig);
        return res;
    }
    ctx->rigs.push(rig);
    // Instances restored from state before their rig arrived.
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        Instance& inst = ctx->instances[ctx->pool.index_at(i)];
        if (inst.rig == id && !inst.inputs && !bind_instance(ctx->host, &inst, rig))
            ctx->host.logf(AGES_LOG_ERROR, "facerig", "out of memory binding an instance");
    }
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->rigs.size(); ++i) {
        if (ctx->rigs[i]->id != id) continue;
        if (ref_count(ctx, id)) return AGES_ERR_STATE;
        free_rig(ctx->host, ctx->rigs[i]);
        ctx->rigs.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

// ---- queries -------------------------------------------------------------------

ages_result AGES_CALL rig_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_facerig_rig_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Rig* rig = ctx->find_rig(id);
    if (!rig) return AGES_ERR_NOT_FOUND;
    *out = rig->info;
    out->ref_count = ref_count(ctx, id);
    return AGES_OK;
}

ages_result AGES_CALL rig_name(ages_plugin_ctx* ctx, ages_asset_id id, int32_t kind, uint32_t index, char* buf,
                               uint32_t capacity)
{
    if (!ctx || !buf || !capacity || kind < 0 || kind >= AGES_FACERIG_KIND_COUNT) return AGES_ERR_INVALID_ARG;
    buf[0] = 0;
    const Rig* rig = ctx->find_rig(id);
    if (!rig) return AGES_ERR_NOT_FOUND;
    if (index >= kind_count(*rig, kind)) return AGES_ERR_INVALID_ARG;
    const char* name = rig->strings + rig->name_offsets[rig->name_first[kind] + index];
    const size_t len = strlen(name) + 1u;
    if (len > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(buf, name, len);
    return AGES_OK;
}

ages_result AGES_CALL rig_name_ids(ages_plugin_ctx* ctx, ages_asset_id id, int32_t kind, uint32_t* out,
                                   uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || kind < 0 || kind >= AGES_FACERIG_KIND_COUNT || (capacity && !out))
        return AGES_ERR_INVALID_ARG;
    const Rig* rig = ctx->find_rig(id);
    if (!rig) return AGES_ERR_NOT_FOUND;
    const uint32_t n = kind_count(*rig, kind);
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    if (n) memcpy(out, rig->name_ids + rig->name_first[kind], size_t(n) * sizeof(uint32_t));
    return AGES_OK;
}

ages_result AGES_CALL rig_joint_parents(ages_plugin_ctx* ctx, ages_asset_id id, int32_t* out, uint32_t capacity)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Rig* rig = ctx->find_rig(id);
    if (!rig) return AGES_ERR_NOT_FOUND;
    const uint32_t n = rig->view.joint_count;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    if (n && !out) return AGES_ERR_INVALID_ARG;
    if (n) memcpy(out, rig->parents, size_t(n) * sizeof(int32_t));
    return AGES_OK;
}

ages_result AGES_CALL rig_joint_neutral(ages_plugin_ctx* ctx, ages_asset_id id, ages_transform* out,
                                        uint32_t capacity)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Rig* rig = ctx->find_rig(id);
    if (!rig) return AGES_ERR_NOT_FOUND;
    const uint32_t n = rig->view.joint_count;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    if (n && !out) return AGES_ERR_INVALID_ARG;
    if (n) memcpy(out, rig->neutral, size_t(n) * sizeof(ages_transform));
    return AGES_OK;
}

ages_result AGES_CALL rig_lod_indices(ages_plugin_ctx* ctx, ages_asset_id id, int32_t kind, uint32_t lod,
                                      uint16_t* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Rig* rig = ctx->find_rig(id);
    if (!rig) return AGES_ERR_NOT_FOUND;
    const ages_facerig_epic_rig& v = rig->view;
    if (lod >= v.lod_count) return AGES_ERR_INVALID_ARG;
    if (kind == AGES_FACERIG_KIND_JOINT) {
        const uint32_t n = rig->lod_joint_counts[lod];
        *out_count = n;
        if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
        if (n) memcpy(out, rig->lod_joint_indices + rig->lod_joint_first[lod], size_t(n) * sizeof(uint16_t));
        return AGES_OK;
    }
    uint32_t items, used;
    if (kind == AGES_FACERIG_KIND_BLEND_SHAPE) {
        items = v.blend_shape_count;
        used = v.blend_binding_count ? v.lod_blend_binding_counts[lod] : 0u;
    } else if (kind == AGES_FACERIG_KIND_ANIM_MAP) {
        items = v.anim_map_count;
        used = v.map_row_count ? v.lod_map_row_counts[lod] : 0u;
    } else {
        return AGES_ERR_INVALID_ARG;
    }
    Array<uint8_t> marks(ctx->host, AGES_MEM_TEMP);
    if (!marks.resize(items)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < used; ++i)
        marks[kind == AGES_FACERIG_KIND_BLEND_SHAPE ? v.blend_bindings[i].channel : v.map_rows[i].output] = 1;
    uint32_t n = 0;
    for (uint32_t i = 0; i < items; ++i)
        if (marks[i]) ++n;
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0, at = 0; i < items; ++i)
        if (marks[i]) out[at++] = uint16_t(i);
    return AGES_OK;
}

// ---- instances --------------------------------------------------------------------

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_facerig_instance_desc* desc,
                                      ages_facerig_instance* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_FACERIG_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    const Rig* rig = ctx->find_rig(desc->rig);
    if (!rig) return AGES_ERR_NOT_FOUND;
    if (desc->lod >= rig->view.lod_count) return AGES_ERR_INVALID_ARG;
    if (ctx->pool.size() >= AGES_FACERIG_MAX_INSTANCES) return AGES_ERR_STATE;
    const uint64_t id = ctx->pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if (index >= ctx->instances.size() && !ctx->instances.resize(index + 1)) {
        ctx->pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Instance& inst = ctx->instances[index];
    memset(static_cast<void*>(&inst), 0, sizeof(inst));
    inst.rig = desc->rig;
    inst.user_data = desc->user_data;
    inst.lod = desc->lod;
    if (!bind_instance(ctx->host, &inst, rig)) {
        ctx->pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_facerig_instance handle)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->instance(handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    ctx->host.free(inst->mem);
    memset(static_cast<void*>(inst), 0, sizeof(*inst));
    ctx->pool.free(handle.id);
    return AGES_OK;
}

ages_result AGES_CALL instance_set_lod(ages_plugin_ctx* ctx, ages_facerig_instance handle, uint32_t lod)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->instance(handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Rig* rig = ctx->find_rig(inst->rig);
    if (!rig) return AGES_ERR_NOT_FOUND;
    if (lod >= rig->view.lod_count) return AGES_ERR_INVALID_ARG;
    inst->lod = lod;
    return AGES_OK;
}

// Before GUI-driven raw values are edited or read, derive them from the GUI.
void materialise_raw(const Rig& rig, const Instance& inst, float* raw)
{
    ages_facerig_epic_map_forward(rig.view.gui_rows, rig.view.gui_row_count, inst.gui, raw, inst.raw_count);
    apply_raw_defaults(rig, raw);
}

ages_result AGES_CALL instance_set_controls(ages_plugin_ctx* ctx, ages_facerig_instance handle, int32_t kind,
                                            const uint16_t* indices, const float* values, uint32_t count)
{
    if (!ctx || (count && !values) ||
        (kind != AGES_FACERIG_KIND_GUI_CONTROL && kind != AGES_FACERIG_KIND_RAW_CONTROL))
        return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->instance(handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const bool gui = kind == AGES_FACERIG_KIND_GUI_CONTROL;
    const uint32_t n = gui ? inst->gui_count : inst->raw_count;
    if (!indices && count > n) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!finite(values[i]) || (indices && indices[i] >= n)) return AGES_ERR_INVALID_ARG;
    if (!count) return AGES_OK; // writes nothing, so GUI/raw ownership stays
    if (!gui && inst->source == kSourceGui) {
        const Rig* rig = ctx->find_rig(inst->rig);
        if (rig) materialise_raw(*rig, *inst, inst->raw);
    }
    float* dst = gui ? inst->gui : inst->raw;
    for (uint32_t i = 0; i < count; ++i) dst[indices ? indices[i] : i] = values[i];
    inst->source = gui ? kSourceGui : kSourceRaw;
    return AGES_OK;
}

ages_result AGES_CALL instance_set_network_mask(ages_plugin_ctx* ctx, ages_facerig_instance handle,
                                                const float* values, uint32_t count)
{
    if (!ctx || (count && !values)) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->instance(handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (count != inst->mask_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!finite(values[i])) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        inst->mask[i] = values[i] < 0.0f ? 0.0f : (values[i] > 1.0f ? 1.0f : values[i]);
    return AGES_OK;
}

// ---- readback ----------------------------------------------------------------------

ages_result AGES_CALL instance_get_values(ages_plugin_ctx* ctx, ages_facerig_instance handle, int32_t stage,
                                          float* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Instance* inst = ctx->instance(handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Rig* rig = ctx->find_rig(inst->rig);
    if (!rig || !inst->inputs) return AGES_ERR_NOT_FOUND;
    const ages_facerig_epic_rig& v = rig->view;
    const float* src = nullptr;
    uint32_t n = 0;
    switch (stage) {
    case AGES_FACERIG_STAGE_GUI: src = inst->gui; n = v.gui_count; break;
    case AGES_FACERIG_STAGE_RAW: src = inst->raw; n = v.raw_count; break;
    case AGES_FACERIG_STAGE_CORRECTIVE: src = inst->inputs + v.raw_count; n = v.corrective_count; break;
    case AGES_FACERIG_STAGE_NETWORK: src = inst->inputs + v.raw_count + v.corrective_count; n = v.network_count; break;
    case AGES_FACERIG_STAGE_POSE:
        src = inst->inputs + v.raw_count + v.corrective_count + v.network_count;
        n = v.pose_count;
        break;
    case AGES_FACERIG_STAGE_NETWORK_MASK: src = inst->mask; n = inst->mask_count; break;
    default: return AGES_ERR_INVALID_ARG;
    }
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    if (stage == AGES_FACERIG_STAGE_RAW && inst->source == kSourceGui)
        materialise_raw(*rig, *inst, out); // not evaluated since the GUI write
    else if (n)
        memcpy(out, src, size_t(n) * sizeof(float));
    return AGES_OK;
}

ages_result AGES_CALL raw_to_gui(ages_plugin_ctx* ctx, ages_facerig_instance handle, float* out, uint32_t capacity,
                                 uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Instance* inst = ctx->instance(handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Rig* rig = ctx->find_rig(inst->rig);
    if (!rig) return AGES_ERR_NOT_FOUND;
    const uint32_t n = rig->view.gui_count;
    *out_count = n;
    if (capacity < n) return AGES_ERR_BUFFER_TOO_SMALL;
    if (inst->source == kSourceGui) {
        if (n) memcpy(out, inst->gui, size_t(n) * sizeof(float));
    } else {
        ages_facerig_epic_map_reverse(rig->view.gui_rows, rig->view.gui_row_count, inst->raw, out, n);
    }
    return AGES_OK;
}

// ---- .dna geometry and blending (API minor 1) -------------------------------------

ages_result AGES_CALL dna_mesh_info(ages_plugin_ctx* ctx, const void* bytes, uint64_t byte_count, uint32_t mesh,
                                    ages_facerig_dna_mesh_info* out)
{
    if (!ctx || !bytes || !byte_count || !out) return AGES_ERR_INVALID_ARG;
    return ages_facerig_epic_dna_mesh_info(ctx->host.api(), bytes, byte_count, mesh, out);
}

ages_result AGES_CALL dna_mesh_read(ages_plugin_ctx* ctx, const void* bytes, uint64_t byte_count, uint32_t mesh,
                                    ages_facerig_dna_mesh* out)
{
    if (!ctx || !bytes || !byte_count || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_FACERIG_DNA_MESH_VERSION) return AGES_ERR_VERSION;
    return ages_facerig_epic_dna_mesh_read(ctx->host.api(), bytes, byte_count, mesh, out);
}

ages_result AGES_CALL rig_blend(ages_plugin_ctx* ctx, const ages_asset_id* ids, const float* weights, uint32_t count,
                                const ages_writer* out)
{
    if (!ctx || !ids || !weights || !count || count > AGES_FACERIG_MAX_ASSETS || !out || !out->write)
        return AGES_ERR_INVALID_ARG;
    const Rig* rigs[AGES_FACERIG_MAX_ASSETS];
    for (uint32_t i = 0; i < count; ++i) {
        rigs[i] = ctx->find_rig(ids[i]);
        if (!rigs[i]) return AGES_ERR_NOT_FOUND;
    }
    return blend_blobs(ctx->host, rigs, weights, count, out);
}

// ---- plugin --------------------------------------------------------------------------

const ages_facerig_api kApi = {
    sizeof(ages_facerig_api), AGES_FACERIG_API_MINOR,
    rig_cook, dna_cook,
    asset_register, asset_unregister,
    rig_info, rig_name, rig_name_ids, rig_joint_parents, rig_joint_neutral, rig_lod_indices,
    instance_create, instance_destroy, instance_set_lod, instance_set_controls, instance_set_network_mask,
    instance_get_values, raw_to_gui,
    evaluate_range,
    dna_mesh_info, dna_mesh_read, rig_blend,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    if (!(host->space->meters_per_unit > 0.0f) || !finite(host->space->meters_per_unit)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    clear_instances(ctx);
    for (uint32_t i = 0; i < ctx->rigs.size(); ++i) free_rig(ctx->host, ctx->rigs[i]);
    ctx->rigs.clear();
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_instances")) *out = AGES_FACERIG_MAX_INSTANCES;
    else if (!strcmp(key, "max_assets")) *out = AGES_FACERIG_MAX_ASSETS;
    else if (!strcmp(key, "features")) *out = 1; // bit 0: M1. Raise as later stages land (DESIGN section 6).
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    AGES_FACERIG_SYSTEM_NAME, AGES_BUILD_ID, AGES_FACERIG_API_MAJOR, AGES_FACERIG_API_MINOR,
    AGES_FACERIG_STATE_SCHEMA, AGES_FACERIG_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace facerig
}  // namespace ages

AGES_PLUGIN_ENTRY(facerig) { return host_abi_major == AGES_ABI_MAJOR ? &ages::facerig::kDesc : nullptr; }
