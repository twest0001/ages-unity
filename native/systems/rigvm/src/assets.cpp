// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Asset registration. The program validator is the security boundary: after it,
// the interpreter and node functions trust every offset, size, index and target.
// Run-time values (slice indices, branch labels) are checked while running.
#include <string.h>

#include "ages/animcore/asset_blob.hpp"
#include "context.hpp"

namespace ages {
namespace rigvm {
namespace {

constexpr uint32_t kMaxInstructions = 1u << 20;
constexpr uint32_t kMaxOperands = 1u << 20;
constexpr uint32_t kMaxLiteralBytes = 1u << 20;
constexpr uint32_t kMaxWorkBytes = 1u << 22;
constexpr uint32_t kMaxStateBytes = 1u << 20;
constexpr uint32_t kMaxExternalBytes = 1u << 16;
constexpr uint32_t kMaxNodeSlices = 1u << 16;

struct Program {
    const ages_rigvm_program_header* h;
    const ages_rigvm_instruction* instructions;
    const uint32_t* operands;
    const ages_rigvm_branch* branches;
    const ages_rigvm_entry* entries;
    const ages_rigvm_variable_record* variables;
    const ages_rigvm_node_record* nodes;
};

bool operand_ok(const Program& p, uint32_t op, uint32_t bytes, bool written)
{
    const uint32_t memory = AGES_RIGVM_OPERAND_MEMORY(op);
    const uint32_t offset = AGES_RIGVM_OPERAND_OFFSET(op);
    uint32_t limit = 0;
    if (memory == AGES_RIGVM_MEMORY_LITERAL) {
        if (written) return false;
        limit = p.h->literal_bytes;
    } else if (memory == AGES_RIGVM_MEMORY_WORK) {
        limit = p.h->work_bytes;
    } else if (memory == AGES_RIGVM_MEMORY_EXTERNAL) {
        limit = p.h->external_bytes;
    } else {
        return false;
    }
    return bytes != 0 && offset % 4 == 0 && bytes <= limit && offset <= limit - bytes;
}

bool call_ok(const ages_plugin_ctx* ctx, const Program& p, const ages_rigvm_instruction& in, const uint32_t* ops)
{
    if (in.a >= p.h->node_count) return false;
    const ages_rigvm_node_record& record = p.nodes[in.a];
    const int32_t index = find_node(ctx, record.type_id);
    if (index < 0) return false;
    const NodeDef& def = *ctx->nodes[index];
    if (!def.fn) return false;  // events and variables are never called
    uint32_t k = 0;
    for (uint32_t pin = 0; pin < def.pin_count; ++pin) {
        const PinDef& d = def.pins[pin];
        if (d.type == AGES_RIGVM_TYPE_EXEC) continue;
        const int32_t type = d.type == AGES_RIGVM_TYPE_GENERIC ? record.value_type : d.type;
        if (k >= in.operand_count ||
            !operand_ok(p, ops[k], type_bytes(type), d.direction != AGES_RIGVM_PIN_INPUT)) {
            return false;
        }
        ++k;
    }
    if (def.flags & AGES_RIGVM_NODE_CONTROL_FLOW) {  // the hidden block output
        if (k >= in.operand_count || !operand_ok(p, ops[k], 4, true)) return false;
        ++k;
    }
    return k == in.operand_count;
}

bool instruction_ok(const ages_plugin_ctx* ctx, const Program& p, const ages_rigvm_instruction& in)
{
    if (in.operand_count > p.h->operand_count || in.first_operand > p.h->operand_count - in.operand_count) {
        return false;
    }
    const uint32_t* ops = p.operands + in.first_operand;
    const uint32_t count = p.h->instruction_count;
    switch (in.op) {
    case AGES_RIGVM_OP_EXIT:
    case AGES_RIGVM_OP_END_SLICE: return in.operand_count == 0;
    case AGES_RIGVM_OP_CALL: return call_ok(ctx, p, in, ops);
    case AGES_RIGVM_OP_ZERO: return in.operand_count == 1 && operand_ok(p, ops[0], in.a, true);
    case AGES_RIGVM_OP_FALSE:
    case AGES_RIGVM_OP_TRUE:
    case AGES_RIGVM_OP_INC:
    case AGES_RIGVM_OP_DEC: return in.operand_count == 1 && operand_ok(p, ops[0], 4, true);
    case AGES_RIGVM_OP_COPY:
        return in.operand_count == 2 && operand_ok(p, ops[0], in.a, false) && operand_ok(p, ops[1], in.a, true);
    case AGES_RIGVM_OP_EQ:
    case AGES_RIGVM_OP_NE:
        return in.operand_count == 3 && operand_ok(p, ops[0], in.a, false) &&
               operand_ok(p, ops[1], in.a, false) && operand_ok(p, ops[2], 4, true);
    case AGES_RIGVM_OP_JUMP: return in.operand_count == 0 && in.a <= count;
    case AGES_RIGVM_OP_JUMP_IF: return in.operand_count == 1 && in.a <= count && operand_ok(p, ops[0], 4, false);
    case AGES_RIGVM_OP_JUMP_TO_BRANCH:
        return in.operand_count == 1 && in.a < p.h->branch_count && operand_ok(p, ops[0], 4, false);
    case AGES_RIGVM_OP_BEGIN_SLICE:
        return in.operand_count == 2 && operand_ok(p, ops[0], 4, false) && operand_ok(p, ops[1], 4, false);
    case AGES_RIGVM_OP_RUN_LAZY:
        return in.operand_count == 1 && in.a <= in.b && in.b < count && operand_ok(p, ops[0], 8, true) &&
               AGES_RIGVM_OPERAND_MEMORY(ops[0]) == AGES_RIGVM_MEMORY_WORK;
    case AGES_RIGVM_OP_INVOKE_ENTRY: return in.operand_count == 0 && in.a < p.h->entry_count;
    default: return false;
    }
}

ages_result validate_program(void* user, const ages::anim::Registry&, const void* blob, uint64_t size)
{
    const ages_plugin_ctx* ctx = static_cast<const ages_plugin_ctx*>(user);
    if (size < sizeof(ages_rigvm_program_header)) return AGES_ERR_CORRUPT_DATA;
    const auto* h = static_cast<const ages_rigvm_program_header*>(blob);
    if (h->instruction_count == 0 || h->instruction_count > kMaxInstructions || h->operand_count > kMaxOperands ||
        h->node_count > AGES_RIGVM_MAX_NODES || h->variable_count > AGES_RIGVM_MAX_VARIABLES ||
        h->entry_count > AGES_RIGVM_MAX_NODES || h->branch_count > kMaxInstructions ||
        h->literal_bytes > kMaxLiteralBytes || h->work_bytes > kMaxWorkBytes || h->state_bytes > kMaxStateBytes ||
        h->external_bytes > kMaxExternalBytes || h->query_count > AGES_RIGVM_MAX_NODES) {
        return AGES_ERR_CORRUPT_DATA;
    }
    using ages::anim::asset_array;
    Program p = {h,
                 asset_array<ages_rigvm_instruction>(blob, size, h->instructions_offset, h->instruction_count),
                 asset_array<uint32_t>(blob, size, h->operands_offset, h->operand_count),
                 asset_array<ages_rigvm_branch>(blob, size, h->branches_offset, h->branch_count),
                 asset_array<ages_rigvm_entry>(blob, size, h->entries_offset, h->entry_count),
                 asset_array<ages_rigvm_variable_record>(blob, size, h->variables_offset, h->variable_count),
                 asset_array<ages_rigvm_node_record>(blob, size, h->nodes_offset, h->node_count)};
    if (!p.instructions || !p.operands || !p.branches || !p.entries || !p.variables || !p.nodes ||
        !asset_array<uint8_t>(blob, size, h->literals_offset, h->literal_bytes) ||
        !asset_array<uint8_t>(blob, size, h->work_init_offset, h->work_bytes) ||
        !asset_array<uint8_t>(blob, size, h->strings_offset, h->strings_size)) {
        return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h->node_count; ++i) {
        const ages_rigvm_node_record& r = p.nodes[i];
        const int32_t index = find_node(ctx, r.type_id);
        if (index < 0) return AGES_ERR_CORRUPT_DATA;
        const NodeDef& def = *ctx->nodes[index];
        if ((def.flags & AGES_RIGVM_NODE_GENERIC) && type_bytes(r.value_type) == 0) return AGES_ERR_CORRUPT_DATA;
        if (r.state_stride != def.state_size) return AGES_ERR_CORRUPT_DATA;
        if (r.state_stride != 0) {
            const uint64_t bytes = uint64_t(r.state_stride) * r.max_slices;
            if (r.max_slices == 0 || r.max_slices > kMaxNodeSlices || r.state_offset % 8 != 0 ||
                bytes > h->state_bytes || r.state_offset > h->state_bytes - bytes) {
                return AGES_ERR_CORRUPT_DATA;
            }
        }
    }
    for (uint32_t i = 0; i < h->instruction_count; ++i) {
        if (!instruction_ok(ctx, p, p.instructions[i])) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h->branch_count; ++i) {
        const ages_rigvm_branch& b = p.branches[i];
        if (b.instruction >= h->instruction_count || b.first > b.last || b.last >= h->instruction_count) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    for (uint32_t i = 0; i < h->entry_count; ++i) {
        const ages_rigvm_entry& e = p.entries[i];
        if (e.event < AGES_RIGVM_EVENT_SETUP || e.event > AGES_RIGVM_EVENT_NAMED ||
            e.instruction >= h->instruction_count) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    for (uint32_t i = 0; i < h->variable_count; ++i) {
        const ages_rigvm_variable_record& v = p.variables[i];
        const uint32_t bytes = type_bytes(v.type);
        if (bytes == 0 || v.offset % 4 != 0 || bytes > h->external_bytes || v.offset > h->external_bytes - bytes ||
            v.name_offset >= h->strings_size) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    const char* strings = static_cast<const char*>(blob) + h->strings_offset;
    if (h->strings_size != 0 && strings[h->strings_size - 1] != 0) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

ages_result validate_hierarchy(void*, const ages::anim::Registry&, const void* blob, uint64_t size)
{
    HierarchyView view;
    return hierarchy_open(blob, size, &view);
}

void detach_program(void* user, void* attachment)
{
    ages_plugin_ctx* ctx = static_cast<ages_plugin_ctx*>(user);
    ProgramAsset* asset = static_cast<ProgramAsset*>(attachment);
    ctx->host.free(asset->functions);
    ctx->host.destroy(asset);
}

}  // namespace

ages_result assets_init(ages_plugin_ctx* ctx)
{
    ctx->registry.init(ctx->host);
    if (!ctx->registry.add_kind(AGES_ASSET_RIGVM_HIERARCHY, AGES_RIGVM_HIERARCHY_BLOB_VERSION,
                                validate_hierarchy, ctx) ||
        !ctx->registry.add_kind(AGES_ASSET_RIGVM_PROGRAM, AGES_RIGVM_PROGRAM_BLOB_VERSION, validate_program, ctx)) {
        return AGES_ERR_INTERNAL;
    }
    return AGES_OK;
}

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size,
                                     uint32_t flags)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    const ages_result added = ctx->registry.add(id, blob, size, flags);
    if (added != AGES_OK) return added;
    const ages::anim::Asset* record = ctx->registry.find(id);
    if (record->magic != AGES_ASSET_RIGVM_PROGRAM) return AGES_OK;

    const auto* h = reinterpret_cast<const ages_rigvm_program_header*>(record->blob);
    const auto* nodes = reinterpret_cast<const ages_rigvm_node_record*>(record->blob + h->nodes_offset);
    ProgramAsset* asset = ctx->host.create<ProgramAsset>();
    uint16_t* functions = ctx->host.alloc<uint16_t>(h->node_count + 1u, AGES_MEM_ASSET);
    if (!asset || !functions) {
        if (asset) ctx->host.destroy(asset);
        ctx->host.free(functions);
        ctx->registry.remove(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < h->node_count; ++i) {
        functions[i] = static_cast<uint16_t>(find_node(ctx, nodes[i].type_id));
    }
    asset->functions = functions;
    ctx->registry.attach(id, asset, detach_program, ctx);
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    return ctx ? ctx->registry.remove(id) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_asset_info* out)
{
    return ctx && out ? ctx->registry.info(id, out) : AGES_ERR_INVALID_ARG;
}

ages_result AGES_CALL program_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_rigvm_program_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const ages::anim::Asset* record = ctx->registry.find(id);
    if (!record || record->magic != AGES_ASSET_RIGVM_PROGRAM) return AGES_ERR_NOT_FOUND;
    const auto* h = reinterpret_cast<const ages_rigvm_program_header*>(record->blob);
    *out = ages_rigvm_program_info{sizeof(*out),          AGES_RIGVM_PROGRAM_INFO_VERSION,
                                   h->node_count,         h->instruction_count,
                                   h->variable_count,     h->query_count,
                                   h->work_bytes,         h->state_bytes,
                                   record->content_hash};
    return AGES_OK;
}

}  // namespace rigvm
}  // namespace ages
