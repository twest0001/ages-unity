// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Instances, graph variables, controls and asset queries.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace rigvm {
namespace {

uint64_t align16(uint64_t n) { return (n + 15u) & ~uint64_t(15u); }

const ages_rigvm_program_header* program_of(const ages::anim::Asset* a)
{
    return reinterpret_cast<const ages_rigvm_program_header*>(a->blob);
}

const ages_rigvm_variable_record* find_variable(const ages_plugin_ctx* ctx, const Instance& inst,
                                                uint32_t name_id)
{
    const ages::anim::Asset* a = ctx->registry.find(inst.program);
    const auto* h = program_of(a);
    const auto* v = reinterpret_cast<const ages_rigvm_variable_record*>(a->blob + h->variables_offset);
    for (uint32_t i = 0; i < h->variable_count; ++i) {
        if (v[i].name_id == name_id) return &v[i];
    }
    return nullptr;
}

// The ABI value type of a control.
int32_t control_value_type(int32_t control_type)
{
    switch (control_type) {
    case AGES_RIGVM_CONTROL_BOOL: return AGES_RIGVM_TYPE_BOOL;
    case AGES_RIGVM_CONTROL_FLOAT: return AGES_RIGVM_TYPE_FLOAT;
    case AGES_RIGVM_CONTROL_INT: return AGES_RIGVM_TYPE_INT;
    case AGES_RIGVM_CONTROL_VEC2: return AGES_RIGVM_TYPE_VEC2;
    case AGES_RIGVM_CONTROL_POSITION:
    case AGES_RIGVM_CONTROL_SCALE: return AGES_RIGVM_TYPE_VEC3;
    case AGES_RIGVM_CONTROL_ROTATION: return AGES_RIGVM_TYPE_QUAT;
    default: return AGES_RIGVM_TYPE_TRANSFORM;
    }
}

void words_to_control(int32_t control_type, const uint32_t* words, ages_transform& value)
{
    switch (control_type) {
    case AGES_RIGVM_CONTROL_BOOL: value.pos.x = words[0] ? 1.0f : 0.0f; break;
    case AGES_RIGVM_CONTROL_INT: value.pos.x = static_cast<float>(static_cast<int32_t>(words[0])); break;
    case AGES_RIGVM_CONTROL_FLOAT: memcpy(&value.pos.x, words, 4); break;
    case AGES_RIGVM_CONTROL_VEC2: memcpy(&value.pos.x, words, 8); break;
    case AGES_RIGVM_CONTROL_POSITION: memcpy(&value.pos, words, 12); break;
    case AGES_RIGVM_CONTROL_SCALE: memcpy(&value.scale, words, 12); break;
    case AGES_RIGVM_CONTROL_ROTATION: memcpy(&value.rot, words, 16); break;
    default: memcpy(&value, words, 48); break;
    }
}

void control_to_words(int32_t control_type, const ages_transform& value, uint32_t* words)
{
    memset(words, 0, 48);
    switch (control_type) {
    case AGES_RIGVM_CONTROL_BOOL: words[0] = value.pos.x != 0.0f; break;
    case AGES_RIGVM_CONTROL_INT: words[0] = static_cast<uint32_t>(static_cast<int32_t>(value.pos.x)); break;
    case AGES_RIGVM_CONTROL_FLOAT: memcpy(words, &value.pos.x, 4); break;
    case AGES_RIGVM_CONTROL_VEC2: memcpy(words, &value.pos.x, 8); break;
    case AGES_RIGVM_CONTROL_POSITION: memcpy(words, &value.pos, 12); break;
    case AGES_RIGVM_CONTROL_SCALE: memcpy(words, &value.scale, 12); break;
    case AGES_RIGVM_CONTROL_ROTATION: memcpy(words, &value.rot, 16); break;
    default: memcpy(words, &value, 48); break;
    }
}

bool finite_words(int32_t type, const uint32_t* words)
{
    if (type == AGES_RIGVM_TYPE_BOOL || type == AGES_RIGVM_TYPE_INT || type == AGES_RIGVM_TYPE_NAME ||
        type == AGES_RIGVM_TYPE_ITEM) {
        return true;
    }
    for (uint32_t i = 0; i < type_bytes(type) / 4; ++i) {
        if ((words[i] & 0x7f800000u) == 0x7f800000u) return false;  // NaN or infinity
    }
    return true;
}

void release_instance(ages_plugin_ctx* ctx, uint32_t index)
{
    Instance* inst = ctx->instances[index];
    if (!inst) return;
    ctx->registry.release(inst->program);
    ctx->registry.release(inst->hierarchy_id);
    ctx->host.free(inst->memory);
    ctx->host.destroy(inst);
    ctx->instances[index] = nullptr;
}

}  // namespace

void reset_instance(ages_plugin_ctx* ctx, Instance& inst)
{
    const ages::anim::Asset* a = ctx->registry.find(inst.program);
    const auto* h = program_of(a);
    if (h->work_bytes) memcpy(inst.work, a->blob + h->work_init_offset, h->work_bytes);
    if (h->external_bytes) memset(inst.external, 0, h->external_bytes);
    const auto* v = reinterpret_cast<const ages_rigvm_variable_record*>(a->blob + h->variables_offset);
    for (uint32_t i = 0; i < h->variable_count; ++i) {
        memcpy(inst.external + v[i].offset, v[i].initial, type_bytes(v[i].type));
    }
    if (h->state_bytes) memset(inst.state, 0, h->state_bytes);
    if (h->node_count) memset(inst.debug, 0, uint64_t(h->node_count) * sizeof(ages_rigvm_debug_node));
    hierarchy_reset(inst.data);
    inst.rng.seed(inst.seed);
    inst.evaluation = 0;
    inst.warnings = 0;
    inst.needs_setup = 1;
}

Instance* make_instance(ages_plugin_ctx* ctx, uint32_t index, uint64_t id, ages_asset_id program,
                        ages_asset_id hierarchy, ages_result* result)
{
    const ages::anim::Asset* p = ctx->registry.find(program);
    const ages::anim::Asset* hr = ctx->registry.find(hierarchy);
    if (!p || p->magic != AGES_ASSET_RIGVM_PROGRAM || !hr || hr->magic != AGES_ASSET_RIGVM_HIERARCHY) {
        *result = AGES_ERR_NOT_FOUND;
        return nullptr;
    }
    const auto* h = program_of(p);
    HierarchyView view;
    *result = hierarchy_open(hr->blob, hr->size, &view);
    if (*result != AGES_OK) return nullptr;

    const uint64_t work = align16(h->work_bytes);
    const uint64_t external = align16(h->external_bytes);
    const uint64_t state = align16(h->state_bytes);
    const uint64_t debug = align16(uint64_t(h->node_count) * sizeof(ages_rigvm_debug_node));
    Instance* inst = ctx->host.create<Instance>();
    void* memory = ctx->host.alloc_bytes(work + external + state + debug + hierarchy_bytes(view), 16,
                                         AGES_MEM_STATE);
    if (!inst || !memory) {
        if (inst) ctx->host.destroy(inst);
        ctx->host.free(memory);
        *result = AGES_ERR_OUT_OF_MEMORY;
        return nullptr;
    }
    uint8_t* at = static_cast<uint8_t*>(memory);
    inst->memory = memory;
    inst->work = at;
    inst->external = at + work;
    inst->state = at + work + external;
    inst->debug = reinterpret_cast<ages_rigvm_debug_node*>(at + work + external + state);
    hierarchy_init(inst->data, view, at + work + external + state + debug);
    inst->hierarchy.data = &inst->data;
    inst->id = id;
    inst->program = program;
    inst->hierarchy_id = hierarchy;
    inst->max_instructions = AGES_RIGVM_DEFAULT_INSTRUCTIONS;
    ctx->registry.add_ref(program);
    ctx->registry.add_ref(hierarchy);
    ctx->instances[index] = inst;
    reset_instance(ctx, *inst);
    return inst;
}

void destroy_instances(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) release_instance(ctx, i);
    ctx->instances.clear();
    ctx->pool.clear();
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, const ages_rigvm_instance_desc* desc,
                                      ages_rigvm_instance* out)
{
    if (!ctx || !out || !desc || desc->size < sizeof(*desc) ||
        desc->version != AGES_RIGVM_INSTANCE_DESC_VERSION) {
        return AGES_ERR_INVALID_ARG;
    }
    out->id = AGES_NULL_ID;
    const uint64_t id = ctx->pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if (index >= ctx->instances.size() && !ctx->instances.resize(index + 1)) {
        ctx->pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ages_result result = AGES_OK;
    Instance* inst = make_instance(ctx, index, id, desc->program, desc->hierarchy, &result);
    if (!inst) {
        ctx->pool.free(id);
        return result;
    }
    inst->user_data = desc->user_data;
    inst->seed = desc->seed;
    if (desc->max_instructions) inst->max_instructions = desc->max_instructions;
    inst->rng.seed(inst->seed);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_rigvm_instance inst)
{
    if (!find_instance(ctx, inst)) return AGES_ERR_INVALID_HANDLE;
    release_instance(ctx, HandlePool::index(inst.id));
    ctx->pool.free(inst.id);
    return AGES_OK;
}

ages_result AGES_CALL instance_reset(ages_plugin_ctx* ctx, ages_rigvm_instance handle)
{
    Instance* inst = find_instance(ctx, handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    reset_instance(ctx, *inst);
    return AGES_OK;
}

ages_result AGES_CALL set_variables(ages_plugin_ctx* ctx, const ages_rigvm_value* values, uint32_t count)
{
    if (!ctx || (!values && count)) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_rigvm_value& in = values[i];
        Instance* inst = find_instance(ctx, in.inst);
        if (!inst) {
            result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        const ages_rigvm_variable_record* v = find_variable(ctx, *inst, in.name_id);
        if (!v) result = AGES_ERR_NOT_FOUND;
        else if (v->type != in.type || !finite_words(in.type, in.value)) result = AGES_ERR_INVALID_ARG;
        else memcpy(inst->external + v->offset, in.value, type_bytes(v->type));
    }
    return result;  // the last failure; other entries are still applied
}

ages_result AGES_CALL get_variables(ages_plugin_ctx* ctx, ages_rigvm_value* values, uint32_t count)
{
    if (!ctx || (!values && count)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        ages_rigvm_value& io = values[i];
        io.type = 0;
        memset(io.value, 0, sizeof io.value);
        const Instance* inst = find_instance(ctx, io.inst);
        if (!inst) return AGES_ERR_INVALID_HANDLE;
        const ages_rigvm_variable_record* v = find_variable(ctx, *inst, io.name_id);
        if (!v) continue;
        io.type = v->type;
        memcpy(io.value, inst->external + v->offset, type_bytes(v->type));
    }
    return AGES_OK;
}

ages_result AGES_CALL set_controls(ages_plugin_ctx* ctx, const ages_rigvm_value* values, uint32_t count)
{
    if (!ctx || (!values && count)) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_rigvm_value& in = values[i];
        Instance* inst = find_instance(ctx, in.inst);
        if (!inst) {
            result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        const int32_t e = inst->hierarchy.find(AGES_RIGVM_ELEMENT_CONTROL, in.name_id);
        if (e < 0) {
            result = AGES_ERR_NOT_FOUND;
            continue;
        }
        const int32_t control = inst->data.view.elements[e].control_type;
        if (control_value_type(control) != in.type || !finite_words(in.type, in.value)) {
            result = AGES_ERR_INVALID_ARG;
            continue;
        }
        ages_transform value = inst->hierarchy.control_value(e);
        words_to_control(control, in.value, value);
        inst->hierarchy.set_control_value(e, value);
        hierarchy_resolve(inst->data);
    }
    return result;
}

ages_result AGES_CALL get_controls(ages_plugin_ctx* ctx, ages_rigvm_value* values, uint32_t count)
{
    if (!ctx || (!values && count)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        ages_rigvm_value& io = values[i];
        io.type = 0;
        memset(io.value, 0, sizeof io.value);
        Instance* inst = find_instance(ctx, io.inst);
        if (!inst) return AGES_ERR_INVALID_HANDLE;
        const int32_t e = inst->hierarchy.find(AGES_RIGVM_ELEMENT_CONTROL, io.name_id);
        if (e < 0) continue;
        const int32_t control = inst->data.view.elements[e].control_type;
        io.type = control_value_type(control);
        control_to_words(control, inst->hierarchy.control_value(e), io.value);
    }
    return AGES_OK;
}

ages_result AGES_CALL set_debug(ages_plugin_ctx* ctx, ages_rigvm_instance handle, uint32_t flags)
{
    Instance* inst = find_instance(ctx, handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    inst->debug_flags = flags & AGES_RIGVM_DEBUG_TRACE;
    return AGES_OK;
}

ages_result AGES_CALL program_variables(ages_plugin_ctx* ctx, ages_asset_id program,
                                        ages_rigvm_variable_info* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    const ages::anim::Asset* a = ctx->registry.find(program);
    if (!a || a->magic != AGES_ASSET_RIGVM_PROGRAM) return AGES_ERR_NOT_FOUND;
    const auto* h = program_of(a);
    const auto* v = reinterpret_cast<const ages_rigvm_variable_record*>(a->blob + h->variables_offset);
    const char* strings = reinterpret_cast<const char*>(a->blob + h->strings_offset);
    *out_count = h->variable_count;
    for (uint32_t i = 0; i < h->variable_count && i < capacity; ++i) {
        ages_rigvm_variable_info& info = out[i];
        memset(&info, 0, sizeof info);
        info.name_id = v[i].name_id;
        info.type = v[i].type;
        info.flags = v[i].flags;
        const char* name = strings + v[i].name_offset;  // NUL-terminated section
        for (uint32_t c = 0; c + 1 < sizeof info.name && name[c]; ++c) info.name[c] = name[c];
    }
    return capacity < h->variable_count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL hierarchy_elements(ages_plugin_ctx* ctx, ages_asset_id hierarchy,
                                         ages_rigvm_element_info* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    const ages::anim::Asset* a = ctx->registry.find(hierarchy);
    if (!a || a->magic != AGES_ASSET_RIGVM_HIERARCHY) return AGES_ERR_NOT_FOUND;
    HierarchyView view;
    const ages_result opened = hierarchy_open(a->blob, a->size, &view);
    if (opened != AGES_OK) return opened;
    *out_count = view.header->element_count;
    int32_t bone = 0, curve = 0;
    for (uint32_t i = 0; i < view.header->element_count && i < capacity; ++i) {
        const ages_rigvm_element_record& e = view.elements[i];
        out[i] = ages_rigvm_element_info{e.name_id, e.kind, e.parent, e.control_type,
                                         e.kind == AGES_RIGVM_ELEMENT_BONE ? bone++ : -1,
                                         e.kind == AGES_RIGVM_ELEMENT_CURVE ? curve++ : -1};
    }
    return capacity < view.header->element_count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

}  // namespace rigvm
}  // namespace ages
