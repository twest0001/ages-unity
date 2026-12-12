// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/RigVM/Source/RigVM/Private/RigVMCore/RigVM.cpp, Public/RigVMCore/RigVMByteCode.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The interpreter. Memory is a typed register file instead of property bags, and
// the program has been validated at asset_register, so only conditions that
// depend on run-time values are checked here.

#include "ages/rigvm/vm.hpp"

namespace ages {
namespace rigvm {
namespace {

struct Run {
    Execution& ex;
    const NodeDef* const* table;
    const ages_rigvm_instruction* instructions;
    const uint32_t* operands;
    const ages_rigvm_branch* branches;
    const ages_rigvm_entry* entries;
    const ages_rigvm_node_record* nodes;
};

template <class T>
const T* section(const Execution& ex, uint32_t offset)
{
    return reinterpret_cast<const T*>(ex.blob + offset);
}

uint8_t* operand_ptr(const Run& run, uint32_t op)
{
    Node node = {&run.ex, nullptr, &op, 1};
    return node.ptr(0);
}

template <class T>
T load(const Run& run, uint32_t op)
{
    T value;
    memcpy(&value, operand_ptr(run, op), sizeof(T));
    return value;
}

template <class T>
void store(const Run& run, uint32_t op, const T& value)
{
    memcpy(operand_ptr(run, op), &value, sizeof(T));
}

// Identifies the current loop iteration, so a lazy range runs once per iteration.
uint32_t slice_hash(const Execution& ex)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < ex.slice_depth; ++i) {
        h = (h ^ ex.slices[i].index) * 16777619u;
    }
    return h;
}

ages_result fail(Execution& ex)
{
    ex.instruction_budget = 0;  // sticky: no caller can carry on after a limit
    return AGES_ERR_RIGVM_LIMIT;
}

// Runs from `first` until EXIT or until execution passes `last`.
ages_result run_range(const Run& run, uint32_t first, uint32_t last)
{
    Execution& ex = run.ex;
    if (ex.depth >= AGES_RIGVM_MAX_DEPTH) return fail(ex);
    ++ex.depth;

    ages_result result = AGES_OK;
    uint32_t i = first;
    while (i <= last && i < ex.program->instruction_count) {
        if (ex.instruction_budget == 0) {
            result = fail(ex);
            break;
        }
        --ex.instruction_budget;

        const ages_rigvm_instruction& in = run.instructions[i];
        const uint32_t* ops = run.operands + in.first_operand;
        uint32_t next = i + 1;

        switch (in.op) {
        case AGES_RIGVM_OP_EXIT:
            --ex.depth;
            return AGES_OK;
        case AGES_RIGVM_OP_CALL: {
            const NodeDef* def = run.table[ex.functions[in.a]];
            if (ex.debug) {
                ages_rigvm_debug_node& d = ex.debug[in.a];
                if (d.visits++ == 0) d.first_order = ++ex.debug_order;
            }
            if (def->fn) {
                const Node node = {&ex, &run.nodes[in.a], ops, in.operand_count};
                def->fn(node);
            }
            break;
        }
        case AGES_RIGVM_OP_ZERO:
            memset(operand_ptr(run, ops[0]), 0, in.a);
            break;
        case AGES_RIGVM_OP_FALSE:
            store<uint32_t>(run, ops[0], 0u);
            break;
        case AGES_RIGVM_OP_TRUE:
            store<uint32_t>(run, ops[0], 1u);
            break;
        case AGES_RIGVM_OP_COPY:
            memmove(operand_ptr(run, ops[1]), operand_ptr(run, ops[0]), in.a);
            break;
        case AGES_RIGVM_OP_INC:
            store<uint32_t>(run, ops[0], load<uint32_t>(run, ops[0]) + 1u);
            break;
        case AGES_RIGVM_OP_DEC:
            store<uint32_t>(run, ops[0], load<uint32_t>(run, ops[0]) - 1u);
            break;
        case AGES_RIGVM_OP_EQ:
        case AGES_RIGVM_OP_NE: {
            const bool same = memcmp(operand_ptr(run, ops[0]), operand_ptr(run, ops[1]), in.a) == 0;
            store<uint32_t>(run, ops[2], (same == (in.op == AGES_RIGVM_OP_EQ)) ? 1u : 0u);
            break;
        }
        case AGES_RIGVM_OP_JUMP:
            next = in.a;
            break;
        case AGES_RIGVM_OP_JUMP_IF:
            if ((load<uint32_t>(run, ops[0]) != 0) == (in.b != 0)) next = in.a;
            break;
        case AGES_RIGVM_OP_JUMP_TO_BRANCH: {
            uint32_t label = load<uint32_t>(run, ops[0]);
            const ages_rigvm_branch* found = nullptr;
            // An unknown label falls back to the "completed" block.
            for (int pass = 0; pass < 2 && !found; ++pass) {
                for (uint32_t b = in.a; b < ex.program->branch_count && run.branches[b].instruction == i; ++b) {
                    if (run.branches[b].label_id == label) {
                        found = &run.branches[b];
                        break;
                    }
                }
                label = ages_name_id(AGES_RIGVM_BRANCH_COMPLETED);
            }
            if (!found) {
                result = fail(ex);
                break;
            }
            next = found->first;
            break;
        }
        case AGES_RIGVM_OP_BEGIN_SLICE: {
            const int32_t count = load<int32_t>(run, ops[0]);
            const int32_t index = load<int32_t>(run, ops[1]);
            if (count < 0 || index < 0 || static_cast<uint32_t>(index) >= AGES_RIGVM_MAX_SLICE ||
                ex.slice_depth >= AGES_RIGVM_MAX_DEPTH) {
                result = fail(ex);
                break;
            }
            ex.slices[ex.slice_depth++] = Slice{static_cast<uint32_t>(count), static_cast<uint32_t>(index)};
            break;
        }
        case AGES_RIGVM_OP_END_SLICE:
            if (ex.slice_depth == 0) {
                result = fail(ex);
                break;
            }
            --ex.slice_depth;
            break;
        case AGES_RIGVM_OP_RUN_LAZY: {
            uint32_t memo[2];
            memcpy(memo, operand_ptr(run, ops[0]), sizeof(memo));
            const uint32_t hash = slice_hash(ex);
            if (memo[0] != ex.evaluation || memo[1] != hash) {
                memo[0] = ex.evaluation;
                memo[1] = hash;
                memcpy(operand_ptr(run, ops[0]), memo, sizeof(memo));
                const uint32_t slices = ex.slice_depth;
                result = run_range(run, in.a, in.b);
                if (ex.slice_depth > slices) ex.slice_depth = slices;
            }
            break;
        }
        case AGES_RIGVM_OP_INVOKE_ENTRY: {
            const uint32_t slices = ex.slice_depth;
            result = run_range(run, run.entries[in.a].instruction, ex.program->instruction_count - 1);
            if (ex.slice_depth > slices) ex.slice_depth = slices;
            break;
        }
        default:
            result = fail(ex);
            break;
        }

        if (result != AGES_OK) break;
        i = next;
    }

    --ex.depth;
    return result;
}

}  // namespace

uint8_t* Node::state() const
{
    if (record->state_stride == 0) return nullptr;
    // Flatten the open loop slices into one copy index.
    uint32_t index = 0;
    for (uint32_t i = 0; i < ex->slice_depth; ++i) {
        index = index * ex->slices[i].count + ex->slices[i].index;
    }
    if (index >= record->max_slices) {
        index = record->max_slices - 1;
        ex->warnings |= AGES_RIGVM_WARN_SLICE_CLAMPED;
    }
    return ex->state + record->state_offset + static_cast<size_t>(index) * record->state_stride;
}

ages_result execute(Execution& ex, const NodeDef* const* table, int32_t event, uint32_t name_id)
{
    const Run run = {ex,
                     table,
                     section<ages_rigvm_instruction>(ex, ex.program->instructions_offset),
                     section<uint32_t>(ex, ex.program->operands_offset),
                     section<ages_rigvm_branch>(ex, ex.program->branches_offset),
                     section<ages_rigvm_entry>(ex, ex.program->entries_offset),
                     section<ages_rigvm_node_record>(ex, ex.program->nodes_offset)};
    for (uint32_t e = 0; e < ex.program->entry_count; ++e) {
        const ages_rigvm_entry& entry = run.entries[e];
        if (entry.event != event || (event == AGES_RIGVM_EVENT_NAMED && entry.name_id != name_id)) continue;
        ex.depth = 0;
        ex.slice_depth = 0;
        return run_range(run, entry.instruction, ex.program->instruction_count - 1);
    }
    return AGES_ERR_NOT_FOUND;
}

}  // namespace rigvm
}  // namespace ages
