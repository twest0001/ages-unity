// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ir.hpp - the compiled-material IR: the seam between the core (track A, which
// builds it) and the HLSL generator (track B, which reads it). Lead-owned.
// Internal C++: it never crosses the C ABI, and gen_bindings.py does not read it
// (it only scans include/ages/*.h).
#ifndef AGES_MATERIALS_IR_HPP
#define AGES_MATERIALS_IR_HPP

#include <stdint.h>

#include "ages/ages_materials.h"

namespace ages {
namespace materials {

// Where an attribute or mask comes from. slot < 0: the constant in the parameter block.
struct IrSample {
    int8_t  slot;      // index into _AgesMatTex0..15
    uint8_t channels;  // AGES_MAT_CHANNEL*
    uint8_t uv_set;    // 0 or 1
    uint8_t flags;     // AGES_MAT_TEX_*
};

// Slab i's numbers are at base + AGES_MAT_PARAM_HEADER_F4 + i * AGES_MAT_PARAM_SLAB_F4.
struct IrSlab {
    uint32_t features;  // AGES_MAT_LAYER_*, after feature_mask
    uint32_t path;      // entry path (see ages_mat_param)
    IrSample tex[AGES_MAT_ATTR_COUNT];
};

// Blend j's numbers are at base + AGES_MAT_PARAM_HEADER_F4
//   + slab_count * AGES_MAT_PARAM_SLAB_F4 + j * AGES_MAT_PARAM_BLEND_F4.
struct IrBlend {
    int32_t  mask_source;  // AGES_MAT_MASK_*
    IrSample mask;         // TEXTURE and HEIGHT: slot; VERTEX_COLOR: channels only
    uint64_t attr_mask;    // OP_BLEND: bits of AGES_MAT_ATTR_*, never 0 here
};

// The material is a postfix (RPN) program over closure lists:
//   IR_SLAB  push a list holding slab `slab` as one closure, weighted by the
//            slab's coverage; that coverage is also the list's coverage;
//   IR_OP    pop the layer L (top), combine it into the list below with `op`
//            and the operator's mask m. L's weights are scaled by m.
// The first instruction is always IR_SLAB (the base). OP semantics: DESIGN
// section 3.4. OP_BLEND always has a one-closure L (the compiler turns a
// multi-closure blend into HORIZONTAL).
#define AGES_MAT_IR_SLAB 0
#define AGES_MAT_IR_OP   1
// An op value only the compiler makes: a vertical operator folded to fit the
// closure budget. Like OP_BLEND it has a one-closure L and leaves one closure.
#define AGES_MAT_IR_OP_COAT 4

struct IrInst {
    uint8_t kind;   // AGES_MAT_IR_*
    uint8_t op;     // AGES_MAT_OP_* for IR_OP
    uint8_t slab;   // IR_SLAB
    int8_t  blend;  // IR_OP: index into blends, or -1 for a constant mask of 1
};

#define AGES_MAT_IR_MAX_INSTS (2u * AGES_MAT_MAX_SLABS)

// Plain data, no pointers: value-initialise it (Ir ir = {};) so that equal
// materials give equal bytes.
struct Ir {
    int32_t  blend_mode;  // AGES_MAT_BLEND_*
    uint32_t flags;       // AGES_MAT_MATERIAL_*
    uint32_t inst_count;
    uint32_t slab_count;
    uint32_t blend_count;
    uint32_t texture_count;
    uint32_t closure_count;  // 1 + number of IR_OP whose op != OP_BLEND
    uint32_t folded_ops;
    IrInst   insts[AGES_MAT_IR_MAX_INSTS];
    IrSlab   slabs[AGES_MAT_MAX_SLABS];
    IrBlend  blends[AGES_MAT_MAX_SLABS];  // at most one per IR_OP
    uint32_t texture_default_ids[AGES_MAT_MAX_TEXTURES];  // NOT part of the topology
    uint32_t texture_flags[AGES_MAT_MAX_TEXTURES];
};

// Core (src/compile.cpp). FNV-1a 64 over structure only: blend_mode, flags, the
// instructions, per slab features and tex[], per blend mask_source, mask and
// attr_mask, and texture_flags. Never texture ids, paths or numeric values.
uint64_t ir_topology_hash(const Ir& ir);

// Where the generator writes. append() returns false when out of memory.
struct TextOut {
    void* user;
    bool (*append)(void* user, const char* text, uint32_t length);
};

// Generator (src/codegen.cpp). Writes the HLSL of this topology, without a NUL.
// Output depends only on the fields ir_topology_hash covers, so it is the same
// for every Ir with that hash. Allocates nothing and uses no stdio float formats.
ages_result ir_emit_hlsl(const Ir& ir, uint64_t topology_hash, const TextOut& out);

}  // namespace materials
}  // namespace ages

#endif  // AGES_MATERIALS_IR_HPP
