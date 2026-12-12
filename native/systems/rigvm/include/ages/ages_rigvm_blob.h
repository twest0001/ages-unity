/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_rigvm_blob.h - layouts of the hierarchy and program asset blobs.
 *
 * Lead-owned contract (docs/systems/rigvm/DESIGN.md section 4). Written by
 * src/compile and src/hierarchy cooks, read by the library only; hosts treat
 * blobs as opaque bytes. Little-endian, pointer-free. Every offset is in bytes
 * from the start of the blob and is a multiple of 8. Blobs are untrusted input:
 * asset_register checks every count, offset, index, jump target, operand and
 * block nesting before the interpreter sees them.
 */
#ifndef AGES_RIGVM_BLOB_H
#define AGES_RIGVM_BLOB_H

#include "ages/ages_rigvm.h"

AGES_BEGIN_C

/* ---- hierarchy -------------------------------------------------------------- */
typedef struct ages_rigvm_hierarchy_header {
    ages_asset_header asset;      /* magic AGES_ASSET_RIGVM_HIERARCHY */
    uint32_t element_count; uint32_t bone_count;
    uint32_t control_count; uint32_t curve_count;
    uint32_t elements_offset;     /* ages_rigvm_element_record[element_count] */
    uint32_t strings_offset; uint32_t strings_size;
    uint32_t _pad0;
} ages_rigvm_hierarchy_header;
AGES_ASSERT_SIZE(ages_rigvm_hierarchy_header, 64);

typedef struct ages_rigvm_element_record {
    uint32_t name_id; int32_t kind;
    int32_t parent; int32_t control_type;
    uint32_t name_offset;         /* into the string section, NUL-terminated */
    uint32_t flags;
    uint32_t limit_mask;
    uint32_t _pad0;
    ages_transform initial_local;
    ages_transform initial_value;
    float limit_min[3];
    float limit_max[3];
} ages_rigvm_element_record;
AGES_ASSERT_SIZE(ages_rigvm_element_record, 152);

/* ---- program ---------------------------------------------------------------- */
typedef struct ages_rigvm_program_header {
    ages_asset_header asset;      /* magic AGES_ASSET_RIGVM_PROGRAM */
    uint32_t instruction_count; uint32_t operand_count;
    uint32_t branch_count;      uint32_t entry_count;
    uint32_t variable_count;    uint32_t node_count;
    uint32_t literal_bytes;     uint32_t work_bytes;
    uint32_t state_bytes;       uint32_t external_bytes;
    uint32_t query_count;       uint32_t flags;
    uint32_t instructions_offset; uint32_t operands_offset;
    uint32_t branches_offset;     uint32_t entries_offset;
    uint32_t variables_offset;    uint32_t nodes_offset;
    uint32_t literals_offset;     uint32_t work_init_offset;  /* work_bytes of initial values */
    uint32_t strings_offset;      uint32_t strings_size;
    uint32_t _pad0;               uint32_t _pad1;
} ages_rigvm_program_header;
AGES_ASSERT_SIZE(ages_rigvm_program_header, 128);

/* An operand: memory class in the top 2 bits, byte offset (multiple of 4) below. */
#define AGES_RIGVM_MEMORY_LITERAL  0u
#define AGES_RIGVM_MEMORY_WORK     1u
#define AGES_RIGVM_MEMORY_EXTERNAL 2u
#define AGES_RIGVM_OPERAND(mem, offset) (((uint32_t)(mem) << 30) | (uint32_t)(offset))
#define AGES_RIGVM_OPERAND_MEMORY(op)   ((uint32_t)(op) >> 30)
#define AGES_RIGVM_OPERAND_OFFSET(op)   ((uint32_t)(op) & 0x3fffffffu)

/* Opcodes. `ops` = the instruction's operands. Jump targets are absolute. */
#define AGES_RIGVM_OP_EXIT            0
#define AGES_RIGVM_OP_CALL            1  /* a = node index; ops = one per non-exec pin */
#define AGES_RIGVM_OP_ZERO            2  /* ops[0]; a = byte size */
#define AGES_RIGVM_OP_FALSE           3  /* ops[0] bool */
#define AGES_RIGVM_OP_TRUE            4  /* ops[0] bool */
#define AGES_RIGVM_OP_COPY            5  /* ops[0] = source, ops[1] = target; a = byte size */
#define AGES_RIGVM_OP_INC             6  /* ops[0] int */
#define AGES_RIGVM_OP_DEC             7  /* ops[0] int */
#define AGES_RIGVM_OP_EQ              8  /* ops[0] A, [1] B, [2] bool result; a = byte size */
#define AGES_RIGVM_OP_NE              9
#define AGES_RIGVM_OP_JUMP           10  /* a = target */
#define AGES_RIGVM_OP_JUMP_IF        11  /* a = target; b = expected bool; ops[0] condition */
#define AGES_RIGVM_OP_JUMP_TO_BRANCH 12  /* a = first branch index; ops[0] name id */
#define AGES_RIGVM_OP_BEGIN_SLICE    13  /* ops[0] count, ops[1] index */
#define AGES_RIGVM_OP_END_SLICE      14
#define AGES_RIGVM_OP_RUN_LAZY       15  /* a = first, b = last instruction; ops[0] work memo */
#define AGES_RIGVM_OP_INVOKE_ENTRY   16  /* a = entry index */
#define AGES_RIGVM_OP_COUNT          17

typedef struct ages_rigvm_instruction {
    uint16_t op;             /* AGES_RIGVM_OP_* */
    uint16_t operand_count;
    uint32_t first_operand;  /* into the operand pool */
    uint32_t a;
    uint32_t b;
} ages_rigvm_instruction;
AGES_ASSERT_SIZE(ages_rigvm_instruction, 16);

/* Branches of one JUMP_TO_BRANCH are contiguous and share `instruction`. If the
 * label is not found the branch named "completed" is taken. */
#define AGES_RIGVM_BRANCH_COMPLETED "completed"

typedef struct ages_rigvm_branch {
    uint32_t instruction;    /* the JUMP_TO_BRANCH */
    uint32_t label_id;
    uint32_t first; uint32_t last;
} ages_rigvm_branch;
AGES_ASSERT_SIZE(ages_rigvm_branch, 16);

#define AGES_RIGVM_EVENT_SETUP   1
#define AGES_RIGVM_EVENT_SOLVE   2
#define AGES_RIGVM_EVENT_INVERSE 3
#define AGES_RIGVM_EVENT_NAMED   4

typedef struct ages_rigvm_entry {
    int32_t event;           /* AGES_RIGVM_EVENT_* */
    uint32_t name_id;        /* named entries */
    uint32_t instruction;
    uint32_t _pad0;
} ages_rigvm_entry;
AGES_ASSERT_SIZE(ages_rigvm_entry, 16);

typedef struct ages_rigvm_variable_record {
    uint32_t name_id; int32_t type;
    uint32_t flags; uint32_t offset;   /* in external memory */
    uint32_t name_offset; uint32_t _pad0;
    uint32_t initial[12];
} ages_rigvm_variable_record;
AGES_ASSERT_SIZE(ages_rigvm_variable_record, 72);

typedef struct ages_rigvm_node_record {
    uint32_t node_id; uint32_t type_id;
    int32_t value_type; uint32_t arg;
    uint32_t state_offset;   /* in state memory; max_slices copies of state_stride */
    uint32_t state_stride;
    uint32_t max_slices;
    uint32_t query_slot;     /* first query id of a query node */
} ages_rigvm_node_record;
AGES_ASSERT_SIZE(ages_rigvm_node_record, 32);

AGES_END_C

#endif /* AGES_RIGVM_BLOB_H */
