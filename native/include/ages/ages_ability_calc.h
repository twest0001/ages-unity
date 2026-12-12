/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_ability_calc.h - calc programs: the data-driven replacement for custom
 * magnitude classes, execution classes, custom can-apply classes and
 * attribute-set execute hooks. Our own design (AGES licence).
 *
 * A program is a tiny stack machine over 32-bit floats. It is validated when
 * registered: at most AGES_AB_CALC_MAX_CODE instructions, jumps forward only
 * (so every program terminates), stack depth proven <= AGES_AB_CALC_MAX_STACK
 * on every path, every index in range. Evaluation is deterministic (library
 * maths only) and allocation-free, so it runs inside RANGE jobs.
 *
 * A program may instead be NATIVE: the host binds a C callback with
 * calc_bind_native (ages_ability.h). Native programs run only on the main
 * thread: periodic executions that need one are deferred to frame_end.
 *
 * Purposes and what the result means:
 *   MAGNITUDE  RETURN value = the magnitude (before coefficient/pre/post)
 *   EXECUTION  OUT_MOD lines = modifiers on the target's base values, applied
 *              in order and scaled by stack count; RETURN value ignored
 *   CAN_APPLY  RETURN value != 0 allows the application
 *   META_RULE  input META = the meta attribute's value; OUT_MOD lines apply
 */
#ifndef AGES_ABILITY_CALC_H
#define AGES_ABILITY_CALC_H

#include "ages_ability.h"

AGES_BEGIN_C

#define AGES_AB_CALC_VERSION    1u
#define AGES_AB_CALC_MAX_CODE   256u
#define AGES_AB_CALC_MAX_STACK  16u
#define AGES_AB_CALC_MAX_CAPTURES 16u

#define AGES_AB_CALC_MAGNITUDE 0
#define AGES_AB_CALC_EXECUTION 1
#define AGES_AB_CALC_CAN_APPLY 2
#define AGES_AB_CALC_META_RULE 3

/* ages_ab_calc_program.flags */
#define AGES_AB_CALC_NATIVE 1u   /* no code: a host callback bound by id */

/* An attribute captured for the program (like a capture definition). */
#define AGES_AB_CALC_CAPTURE_SNAPSHOT 1u
typedef struct ages_ab_calc_capture {
    uint32_t attribute;
    int32_t  source;      /* 0 source actor, 1 target actor */
    int32_t  attr_calc;   /* 0 current, 1 base, 2 bonus (current - base) */
    uint32_t flags;       /* AGES_AB_CALC_CAPTURE_* */
} ages_ab_calc_capture;
AGES_ASSERT_SIZE(ages_ab_calc_capture, 16);

/* One instruction. imm is a float (bit pattern) or an id, per opcode. */
typedef struct ages_ab_calc_instr {
    uint8_t  op;          /* AGES_AB_OP_* */
    uint8_t  a;
    uint16_t b;
    uint32_t imm;
} ages_ab_calc_instr;
AGES_ASSERT_SIZE(ages_ab_calc_instr, 8);

/* Stack effect in brackets: [pops -> pushes]. */
#define AGES_AB_OP_NOP       0  /* [0->0] */
#define AGES_AB_OP_PUSH      1  /* [0->1] imm = float bits */
#define AGES_AB_OP_CAPTURE   2  /* [0->1] a = capture index */
#define AGES_AB_OP_SBC       3  /* [0->1] imm = set-by-caller tag (0 if missing) */
#define AGES_AB_OP_INPUT     4  /* [0->1] a = AGES_AB_IN_* */
#define AGES_AB_OP_CURVE     5  /* [1->1] imm = curve row id; y = curve(x) */
#define AGES_AB_OP_HAS_TAG   6  /* [0->1] a = AGES_AB_TAGS_OF_*, imm = tag id; 1 or 0 (parents count) */
#define AGES_AB_OP_ADD      10  /* [2->1] */
#define AGES_AB_OP_SUB      11  /* [2->1] a - b (b on top) */
#define AGES_AB_OP_MUL      12  /* [2->1] */
#define AGES_AB_OP_DIV      13  /* [2->1] a / b; 0 when |b| < 1e-8 */
#define AGES_AB_OP_MIN      14  /* [2->1] */
#define AGES_AB_OP_MAX      15  /* [2->1] */
#define AGES_AB_OP_NEG      16  /* [1->1] */
#define AGES_AB_OP_ABS      17  /* [1->1] */
#define AGES_AB_OP_FLOOR    18  /* [1->1] */
#define AGES_AB_OP_CEIL     19  /* [1->1] */
#define AGES_AB_OP_ROUND    20  /* [1->1] half away from zero */
#define AGES_AB_OP_CLAMP    21  /* [3->1] clamp(x, lo, hi), hi on top */
#define AGES_AB_OP_LERP     22  /* [3->1] lerp(a, b, t), t on top */
#define AGES_AB_OP_SQRT     23  /* [1->1] 0 for x < 0 */
#define AGES_AB_OP_POWI     24  /* [1->1] x^b with b as int16 (repeated multiply) */
#define AGES_AB_OP_DUP      25  /* [1->2] */
#define AGES_AB_OP_SWAP     26  /* [2->2] */
#define AGES_AB_OP_POP      27  /* [1->0] */
#define AGES_AB_OP_LT       30  /* [2->1] 1 or 0 */
#define AGES_AB_OP_LE       31
#define AGES_AB_OP_GT       32
#define AGES_AB_OP_GE       33
#define AGES_AB_OP_EQ       34
#define AGES_AB_OP_NE       35
#define AGES_AB_OP_AND      36  /* [2->1] both non-zero */
#define AGES_AB_OP_OR       37
#define AGES_AB_OP_NOT      38  /* [1->1] */
#define AGES_AB_OP_SELECT   39  /* [3->1] cond ? a : b, with (cond, a, b) pushed in that order */
#define AGES_AB_OP_JZ       40  /* [1->0] if zero, skip b instructions forward */
#define AGES_AB_OP_JMP      41  /* [0->0] skip b instructions forward */
#define AGES_AB_OP_OUT_MOD  50  /* [1->0] modifier: imm = attribute, a = AGES_AB_MOD_* op; at most AGES_AB_CALC_MAX_OUT_MODS run */
#define AGES_AB_OP_RETURN   60  /* [1->0] result; stops */

/* AGES_AB_OP_INPUT slots */
#define AGES_AB_IN_LEVEL          0  /* effect level */
#define AGES_AB_IN_STACKS         1
#define AGES_AB_IN_ABILITY_LEVEL  2
#define AGES_AB_IN_META           3  /* META_RULE: the meta attribute value */
#define AGES_AB_IN_DURATION       4  /* the spec's duration, -1 infinite */
#define AGES_AB_IN_PERIOD         5
#define AGES_AB_IN_RANDOM         6  /* [0,1) from the world RNG; draws are in actor-id then call order */
/* AGES_AB_OP_HAS_TAG sets */
#define AGES_AB_TAGS_OF_SOURCE    0  /* the spec's captured source tags */
#define AGES_AB_TAGS_OF_TARGET    1  /* the target's current tags */
#define AGES_AB_TAGS_OF_SPEC      2  /* the effect's asset + dynamic tags */

typedef struct ages_ab_calc_program {
    ages_ab_asset_header header;  /* kind CALC, version AGES_AB_CALC_VERSION */
    int32_t  purpose;             /* AGES_AB_CALC_* */
    uint32_t flags;               /* AGES_AB_CALC_NATIVE */
    ages_ab_span captures;        /* ages_ab_calc_capture[] */
    ages_ab_span code;            /* ages_ab_calc_instr[]; empty when NATIVE */
    uint32_t max_stack;           /* filled by the cooker; re-verified on register */
    uint32_t _pad0;
} ages_ab_calc_program;
AGES_ASSERT_SIZE(ages_ab_calc_program, 64);

AGES_END_C

#endif /* AGES_ABILITY_CALC_H */
