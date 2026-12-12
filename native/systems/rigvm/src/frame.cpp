// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// frame_begin (MAIN), evaluate_range (RANGE), frame_end (MAIN) and read-back.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace rigvm {
namespace {

bool frame_ok(const ages_rigvm_frame* f)
{
    return f && f->size >= sizeof(*f) && f->version == AGES_RIGVM_FRAME_VERSION && (f->items || !f->item_count);
}

// The checks that make one item safe to evaluate. evaluate_range repeats them,
// so a frame changed after frame_begin still cannot crash the library.
ages_result check_item(const Instance* inst, const ages_rigvm_item& item)
{
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const auto* h = inst->data.view.header;
    if (item.bone_count != h->bone_count || (h->bone_count && (!item.in_local || !item.out_local))) {
        return AGES_ERR_INVALID_ARG;
    }
    if ((item.in_curves || item.out_curves) && item.curve_count != h->curve_count) return AGES_ERR_INVALID_ARG;
    if ((item.hit_count && !item.hits) || (item.request_capacity && !item.requests)) return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

void pass_through(const ages_rigvm_item& item)
{
    if (item.bone_count && item.in_local && item.out_local) {
        memmove(item.out_local, item.in_local, size_t(item.bone_count) * sizeof(ages_transform));
    }
    if (item.curve_count && item.in_curves && item.out_curves) {
        memmove(item.out_curves, item.in_curves, size_t(item.curve_count) * sizeof(float));
    }
}

void evaluate_item(ages_plugin_ctx* ctx, ages_rigvm_item& item)
{
    Instance* inst = find_instance(ctx, item.inst);
    item.warnings = 0;
    item.request_count = 0;
    item.result = check_item(inst, item);
    if (item.result != AGES_OK) return;
    const ages::anim::Asset* program = ctx->registry.find(inst->program);
    const auto* h = reinterpret_cast<const ages_rigvm_program_header*>(program->blob);
    const ProgramAsset* asset = static_cast<const ProgramAsset*>(program->attachment);

    hierarchy_set_pose(inst->data, item.in_local, item.in_curves);
    if (++inst->evaluation == 0) inst->evaluation = 1;

    Execution ex = {};
    ex.program = h;
    ex.blob = program->blob;
    ex.functions = asset->functions;
    ex.work = inst->work;
    ex.external = inst->external;
    ex.state = inst->state;
    ex.hierarchy = &inst->hierarchy;
    ex.space = &ctx->space;
    ex.rng = &inst->rng;
    ex.time = item.time;
    ex.delta_time = item.delta_time > 0.0f ? item.delta_time : 0.0f;
    ex.root_to_world = item.root_to_world;
    ex.hits = item.hits;
    ex.hit_count = item.hit_count;
    ex.requests = item.requests;
    ex.request_capacity = item.request_capacity;
    ex.instruction_budget = inst->max_instructions;
    ex.evaluation = inst->evaluation;
    if (inst->debug_flags & AGES_RIGVM_DEBUG_TRACE) {
        memset(inst->debug, 0, size_t(h->node_count) * sizeof(ages_rigvm_debug_node));
        const auto* nodes = reinterpret_cast<const ages_rigvm_node_record*>(program->blob + h->nodes_offset);
        for (uint32_t i = 0; i < h->node_count; ++i) inst->debug[i].node_id = nodes[i].node_id;
        ex.debug = inst->debug;
    }

    const NodeDef* const* table = ctx->nodes.data();
    ages_result result = AGES_OK;
    if (inst->needs_setup) {
        result = execute(ex, table, AGES_RIGVM_EVENT_SETUP, 0);
        if (result == AGES_ERR_NOT_FOUND) result = AGES_OK;
        if (result == AGES_OK) inst->needs_setup = 0;
    }
    if (result == AGES_OK) {
        result = execute(ex, table, AGES_RIGVM_EVENT_SOLVE, 0);
        if (result == AGES_ERR_NOT_FOUND) result = AGES_OK;
    }

    item.result = result;
    item.warnings = ex.warnings;
    item.request_count = ex.request_count;
    inst->warnings = ex.warnings;
    hierarchy_resolve(inst->data);
    if (result == AGES_OK) hierarchy_get_pose(inst->data, item.out_local, item.out_curves);
    else pass_through(item);
}

}  // namespace

ages_result AGES_CALL frame_begin(ages_plugin_ctx* ctx, ages_rigvm_frame* frame)
{
    if (!ctx || !frame_ok(frame)) return AGES_ERR_INVALID_ARG;
    if (++ctx->frame_serial == 0) ctx->frame_serial = 1;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < frame->item_count; ++i) {
        ages_rigvm_item& item = frame->items[i];
        Instance* inst = find_instance(ctx, item.inst);
        item.result = check_item(inst, item);
        if (item.result == AGES_OK && inst->frame_mark == ctx->frame_serial) {
            return AGES_ERR_INVALID_ARG;  // listed twice: ranges would race
        }
        if (inst) inst->frame_mark = ctx->frame_serial;
        if (item.result != AGES_OK) result = item.result;
    }
    return result;
}

void AGES_CALL evaluate_range(ages_plugin_ctx* ctx, const ages_rigvm_frame* frame, uint32_t begin, uint32_t end,
                              uint32_t worker_index)
{
    (void)worker_index;  // all scratch memory is per instance
    if (!ctx || !frame_ok(frame)) return;
    if (end > frame->item_count) end = frame->item_count;
    for (uint32_t i = begin; i < end; ++i) evaluate_item(ctx, frame->items[i]);
}

ages_result AGES_CALL frame_end(ages_plugin_ctx* ctx, ages_rigvm_frame* frame)
{
    return ctx && frame_ok(frame) ? AGES_OK : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL get_transforms(ages_plugin_ctx* ctx, ages_rigvm_instance handle, int32_t space,
                                     const ages_rigvm_item_ref* elements, uint32_t count, ages_transform* out)
{
    Instance* inst = find_instance(ctx, handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (count && (!elements || !out)) return AGES_ERR_INVALID_ARG;
    if (space != AGES_RIGVM_SPACE_LOCAL && space != AGES_RIGVM_SPACE_MODEL) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t e = inst->hierarchy.find(elements[i].kind, elements[i].name_id);
        if (e < 0) {
            memset(&out[i], 0, sizeof out[i]);
            result = AGES_ERR_NOT_FOUND;
            continue;
        }
        // Everything is resolved after each MAIN or evaluate call: these only read.
        out[i] = space == AGES_RIGVM_SPACE_MODEL ? inst->hierarchy.model(e) : inst->hierarchy.local(e);
    }
    return result;
}

ages_result AGES_CALL debug_nodes(ages_plugin_ctx* ctx, ages_rigvm_instance handle, ages_rigvm_debug_node* out,
                                  uint32_t capacity, uint32_t* out_count)
{
    const Instance* inst = find_instance(ctx, handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || (!out && capacity)) return AGES_ERR_INVALID_ARG;
    const auto* h = reinterpret_cast<const ages_rigvm_program_header*>(ctx->registry.find(inst->program)->blob);
    *out_count = h->node_count;
    const uint32_t n = h->node_count < capacity ? h->node_count : capacity;
    if (n) memcpy(out, inst->debug, size_t(n) * sizeof(*out));
    return capacity < h->node_count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

// The value of a non-exec pin of a called node, as it stands now.
ages_result AGES_CALL debug_pin(ages_plugin_ctx* ctx, ages_rigvm_instance handle, uint32_t node_id, uint32_t pin,
                                int32_t* out_type, uint32_t* out_value)
{
    const Instance* inst = find_instance(ctx, handle);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (!out_type || !out_value) return AGES_ERR_INVALID_ARG;
    const ages::anim::Asset* program = ctx->registry.find(inst->program);
    const auto* h = reinterpret_cast<const ages_rigvm_program_header*>(program->blob);
    const auto* nodes = reinterpret_cast<const ages_rigvm_node_record*>(program->blob + h->nodes_offset);
    const auto* code = reinterpret_cast<const ages_rigvm_instruction*>(program->blob + h->instructions_offset);
    const auto* operands = reinterpret_cast<const uint32_t*>(program->blob + h->operands_offset);
    for (uint32_t i = 0; i < h->instruction_count; ++i) {
        if (code[i].op != AGES_RIGVM_OP_CALL || nodes[code[i].a].node_id != node_id) continue;
        const NodeDef& def = *ctx->nodes[static_cast<uint32_t>(find_node(ctx, nodes[code[i].a].type_id))];
        if (pin >= def.pin_count || def.pins[pin].type == AGES_RIGVM_TYPE_EXEC) return AGES_ERR_NOT_FOUND;
        uint32_t k = 0;
        for (uint32_t p = 0; p < pin; ++p) k += def.pins[p].type != AGES_RIGVM_TYPE_EXEC;
        const int32_t type = def.pins[pin].type == AGES_RIGVM_TYPE_GENERIC ? nodes[code[i].a].value_type
                                                                          : def.pins[pin].type;
        const uint32_t op = operands[code[i].first_operand + k];
        const uint32_t offset = AGES_RIGVM_OPERAND_OFFSET(op);
        const uint8_t* base = program->blob + h->literals_offset;
        if (AGES_RIGVM_OPERAND_MEMORY(op) == AGES_RIGVM_MEMORY_WORK) base = inst->work;
        else if (AGES_RIGVM_OPERAND_MEMORY(op) == AGES_RIGVM_MEMORY_EXTERNAL) base = inst->external;
        *out_type = type;
        memset(out_value, 0, AGES_RIGVM_VALUE_WORDS * 4);
        memcpy(out_value, base + offset, type_bytes(type));
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

}  // namespace rigvm
}  // namespace ages
