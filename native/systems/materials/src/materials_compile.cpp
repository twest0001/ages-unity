// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Material documents -> Ir (postfix program), closure budget, topology hash.
#include "materials_internal.hpp"

namespace ages {
namespace materials {
namespace {

constexpr uint64_t bit64(uint32_t b) { return uint64_t(1) << b; }
constexpr uint64_t kAllAttrs = bit64(AGES_MAT_ATTR_COUNT) - 1;

struct Builder {
    const ages_plugin_ctx& ctx;
    const Overrides& ov;
    Compiled& c;
    uint32_t stack[AGES_MAT_MAX_DEPTH];  // material ids being expanded
};

ages_result slot_for(Builder& b, uint32_t texture_id, uint32_t flags, int8_t* out)
{
    Ir& ir = b.c.ir;
    for (uint32_t i = 0; i < ir.texture_count; ++i) {
        if (ir.texture_default_ids[i] == texture_id) {
            ir.texture_flags[i] |= flags;
            *out = int8_t(i);
            return AGES_OK;
        }
    }
    if (ir.texture_count >= AGES_MAT_MAX_TEXTURES) return AGES_MAT_ERR_TOO_MANY_TEXTURES;
    ir.texture_default_ids[ir.texture_count] = texture_id;
    ir.texture_flags[ir.texture_count] = flags;
    *out = int8_t(ir.texture_count++);
    return AGES_OK;
}

bool push_inst(Ir& ir, int kind, int op, uint32_t slab, int blend)
{
    if (ir.inst_count >= AGES_MAT_IR_MAX_INSTS) return false;
    IrInst& i = ir.insts[ir.inst_count++];
    i.kind = uint8_t(kind);
    i.op = uint8_t(op);
    i.slab = uint8_t(slab);
    i.blend = int8_t(blend);
    return true;
}

ages_result emit_slab(Builder& b, const Layer& l, uint32_t path)
{
    Ir& ir = b.c.ir;
    if (ir.slab_count >= AGES_MAT_MAX_SLABS) return AGES_MAT_ERR_TOO_MANY_SLABS;
    const uint32_t index = ir.slab_count++;
    IrSlab& s = ir.slabs[index];
    s.features = l.flags & (b.ov.feature_mask | AGES_MAT_LAYER_METALLIC | AGES_MAT_LAYER_UNLIT);
    s.path = path;
    for (uint32_t a = 0; a < AGES_MAT_ATTR_COUNT; ++a) {
        s.tex[a].slot = -1;
        const ages_mat_texture_binding& t = l.tex[a];
        if (!t.texture_id || !attr_enabled(a, s.features)) continue;
        const ages_result r = slot_for(b, t.texture_id, t.flags, &s.tex[a].slot);
        if (r != AGES_OK) return r;
        s.tex[a].channels = uint8_t(t.channels);
        s.tex[a].uv_set = uint8_t(t.uv_set);
        s.tex[a].flags = uint8_t(t.flags);
    }
    b.c.slab_layer[index] = l.id;
    b.c.features |= s.features;
    return push_inst(ir, AGES_MAT_IR_SLAB, 0, index, -1) ? AGES_OK : AGES_MAT_ERR_TOO_MANY_SLABS;
}

ages_result emit_blend(Builder& b, uint32_t blend_id, uint32_t path, int* out_index)
{
    Ir& ir = b.c.ir;
    const Blend* doc = find_doc(b.ctx.blends, blend_id);
    if (!doc) return AGES_MAT_ERR_MISSING_ASSET;
    if (ir.blend_count >= AGES_MAT_MAX_SLABS) return AGES_MAT_ERR_TOO_MANY_SLABS;
    const uint32_t j = ir.blend_count++;
    const ages_mat_blend_desc& d = doc->desc;
    IrBlend& ib = ir.blends[j];
    ib.mask_source = d.mask_source;
    ib.mask.slot = -1;
    ib.mask.channels = uint8_t(d.channel);
    ib.mask.uv_set = uint8_t(d.uv_set);
    ib.attr_mask = d.attr_mask ? d.attr_mask : kAllAttrs;
    if (d.mask_source == AGES_MAT_MASK_TEXTURE || d.mask_source == AGES_MAT_MASK_HEIGHT) {
        const ages_result r = slot_for(b, d.texture_id, 0, &ib.mask.slot);
        if (r != AGES_OK) return r;
    }
    b.c.blend_id[j] = blend_id;
    b.c.blend_path[j] = path;
    *out_index = int(j);
    return AGES_OK;
}

bool entry_enabled(const Overrides& ov, const ages_mat_entry& e, uint32_t path)
{
    for (uint32_t i = 0; i < ov.switch_count; ++i)
        if (ov.switches[i].path == path) return ov.switches[i].enabled != 0;
    return (e.flags & AGES_MAT_ENTRY_DISABLED) == 0;
}

// Appends the program of `m`. out_closures is 0 when nothing in it is enabled.
// Recursion is bounded by AGES_MAT_MAX_DEPTH.
ages_result emit_material(Builder& b, const Material& m, uint32_t prefix, uint32_t depth, uint32_t* out_closures)
{
    b.stack[depth] = m.id;
    uint32_t closures = 0;
    for (uint32_t i = 0; i < m.entry_count; ++i) {
        const ages_mat_entry& e = m.entries[i];
        const uint32_t path = prefix | ((i + 1u) << (8u * depth));
        if (!entry_enabled(b.ov, e, path)) continue;

        uint32_t operand = 0;
        if (e.flags & AGES_MAT_ENTRY_SUBMATERIAL) {
            const Material* sub = find_doc(b.ctx.materials, e.source_id);
            if (!sub) return AGES_MAT_ERR_MISSING_ASSET;
            for (uint32_t d = 0; d <= depth; ++d)
                if (b.stack[d] == sub->id) return AGES_MAT_ERR_CYCLE;
            if (depth + 1 >= AGES_MAT_MAX_DEPTH) return AGES_MAT_ERR_TOO_DEEP;
            const ages_result r = emit_material(b, *sub, path, depth + 1, &operand);
            if (r != AGES_OK) return r;
            if (!operand) continue;
        } else {
            const Layer* l = find_doc(b.ctx.layers, e.source_id);
            if (!l) return AGES_MAT_ERR_MISSING_ASSET;
            const ages_result r = emit_slab(b, *l, path);
            if (r != AGES_OK) return r;
            operand = 1;
        }

        if (!closures) {  // the base of this material
            closures = operand;
            continue;
        }
        int op = e.op;
        if (op == AGES_MAT_OP_BLEND && operand > 1) op = AGES_MAT_OP_HORIZONTAL;
        int blend = -1;
        if (e.blend_id) {
            const ages_result r = emit_blend(b, e.blend_id, path, &blend);
            if (r != AGES_OK) return r;
        }
        if (!push_inst(b.c.ir, AGES_MAT_IR_OP, op, 0, blend)) return AGES_MAT_ERR_TOO_MANY_SLABS;
        if (op != AGES_MAT_OP_BLEND) closures += operand;
    }
    *out_closures = closures;
    return AGES_OK;
}

// Turn the first foldable operator (program order, one-closure top operand) into
// a blend. The first non-blend operator always qualifies, so this terminates.
bool fold_one(Compiled& c)
{
    Ir& ir = c.ir;
    uint32_t counts[AGES_MAT_IR_MAX_INSTS];
    uint32_t sp = 0;
    for (uint32_t k = 0; k < ir.inst_count; ++k) {
        IrInst& in = ir.insts[k];
        if (in.kind == AGES_MAT_IR_SLAB) {
            counts[sp++] = 1;
            continue;
        }
        if (sp < 2) return false;
        const uint32_t top = counts[--sp];
        if (in.op == AGES_MAT_OP_BLEND || in.op == AGES_MAT_IR_OP_COAT) continue;
        if (top != 1) {
            counts[sp - 1] += top;
            continue;
        }
        // A folded vertical keeps what shows through it; the others mix everything.
        const bool vertical = in.op == AGES_MAT_OP_VERTICAL;
        in.op = vertical ? uint8_t(AGES_MAT_IR_OP_COAT) : uint8_t(AGES_MAT_OP_BLEND);
        if (in.blend >= 0) ir.blends[in.blend].attr_mask = kAllAttrs;
        ++ir.folded_ops;
        return true;
    }
    return false;
}

struct Fnv {
    uint64_t h = 14695981039346656037ull;
    void u32(uint32_t v)
    {
        for (int i = 0; i < 4; ++i) {
            h ^= (v >> (8 * i)) & 0xFFu;
            h *= 1099511628211ull;
        }
    }
    void sample(const IrSample& s)
    {
        u32(uint32_t(int32_t(s.slot)));
        if (s.slot < 0) {
            u32(s.channels);  // vertex-colour masks use channels without a slot
            return;
        }
        u32(s.channels);
        u32(s.uv_set);
        u32(s.flags);
    }
};

}  // namespace

uint64_t ir_topology_hash(const Ir& ir)
{
    Fnv f;
    f.u32(uint32_t(ir.blend_mode));
    f.u32(ir.flags);
    f.u32(ir.inst_count);
    for (uint32_t i = 0; i < ir.inst_count; ++i) {
        f.u32(ir.insts[i].kind);
        f.u32(ir.insts[i].op);
        f.u32(ir.insts[i].slab);
        f.u32(uint32_t(int32_t(ir.insts[i].blend)));
    }
    f.u32(ir.slab_count);
    for (uint32_t i = 0; i < ir.slab_count; ++i) {
        f.u32(ir.slabs[i].features);
        for (uint32_t a = 0; a < AGES_MAT_ATTR_COUNT; ++a) f.sample(ir.slabs[i].tex[a]);
    }
    f.u32(ir.blend_count);
    for (uint32_t i = 0; i < ir.blend_count; ++i) {
        f.u32(uint32_t(ir.blends[i].mask_source));
        f.sample(ir.blends[i].mask);
        f.u32(uint32_t(ir.blends[i].attr_mask));
        f.u32(uint32_t(ir.blends[i].attr_mask >> 32));
    }
    f.u32(ir.texture_count);
    for (uint32_t i = 0; i < ir.texture_count; ++i) f.u32(ir.texture_flags[i]);
    return f.h;
}

ages_result compile(const ages_plugin_ctx& ctx, const Overrides& ov, Compiled* out)
{
    memset(static_cast<void*>(out), 0, sizeof(*out));
    const Material* m = find_doc(ctx.materials, ov.material_id);
    if (!m) return AGES_MAT_ERR_MISSING_ASSET;
    out->ir.blend_mode = m->blend_mode;
    out->ir.flags = m->flags;
    out->alpha_cutoff = m->alpha_cutoff;

    Builder b = {ctx, ov, *out, {}};
    uint32_t closures = 0;
    const ages_result r = emit_material(b, *m, 0, 0, &closures);
    if (r != AGES_OK) return r;
    if (!closures) return AGES_MAT_ERR_EMPTY;
    while (closures > ov.max_closures && fold_one(*out)) --closures;
    out->ir.closure_count = closures;
    out->hash = ir_topology_hash(out->ir);
    return AGES_OK;
}

const Ir* find_topology(const ages_plugin_ctx& ctx, uint64_t hash)
{
    uint32_t lo = 0, hi = ctx.topologies.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (ctx.topologies[mid].hash < hash) lo = mid + 1;
        else hi = mid;
    }
    return lo < ctx.topologies.size() && ctx.topologies[lo].hash == hash ? ctx.topologies[lo].ir : nullptr;
}

ages_result add_topology(ages_plugin_ctx& ctx, uint64_t hash, const Ir& ir)
{
    uint32_t at = 0;
    while (at < ctx.topologies.size() && ctx.topologies[at].hash < hash) ++at;
    if (at < ctx.topologies.size() && ctx.topologies[at].hash == hash) return AGES_OK;
    if (ctx.topologies.size() >= AGES_MAT_MAX_TOPOLOGIES) return AGES_ERR_STATE;
    Ir* copy = ctx.host.alloc<Ir>(1, AGES_MEM_GENERAL);
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(static_cast<void*>(copy), &ir, sizeof(Ir));
    Topology t = {hash, copy};
    if (!ctx.topologies.insert(at, t)) {
        ctx.host.free(copy);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

void fill_info(const Compiled& c, ages_mat_compiled* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_MAT_COMPILED_VERSION;
    out->topology_hash = c.hash;
    out->closure_count = c.ir.closure_count;
    out->slab_count = c.ir.slab_count;
    out->blend_count = c.ir.blend_count;
    out->texture_count = c.ir.texture_count;
    out->param_f4_count = AGES_MAT_PARAM_HEADER_F4 + c.ir.slab_count * AGES_MAT_PARAM_SLAB_F4 +
                          c.ir.blend_count * AGES_MAT_PARAM_BLEND_F4;
    out->folded_ops = c.ir.folded_ops;
    out->features = c.features;
    out->blend_mode = c.ir.blend_mode;
    out->flags = c.ir.flags;
}

}  // namespace materials
}  // namespace ages
