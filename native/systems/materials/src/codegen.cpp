// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// HLSL generation (DESIGN section 3.5). The postfix program of the IR becomes
// straight-line code over one variable set per slab:
//   s<k>  the working layer, w<k> its coverage weight, t<k> its throughput,
// and a<k> the coverage of the list whose first closure is slab k.
// The names it calls are those of ShaderLibrary/ages_mat_surface.hlsl.
#include "ages/materials/ir.hpp"

namespace ages {
namespace materials {
namespace {

struct Writer {
    const TextOut& out;
    bool ok;

    void bytes(const char* s, uint32_t n)
    {
        if (ok && n) ok = out.append(out.user, s, n);
    }
    Writer& operator<<(const char* s)
    {
        uint32_t n = 0;
        while (s[n]) ++n;
        bytes(s, n);
        return *this;
    }
    Writer& operator<<(uint32_t v)
    {
        char d[10];
        uint32_t n = 0;
        do {
            d[9 - n++] = char('0' + v % 10);
            v /= 10;
        } while (v);
        bytes(d + 10 - n, n);
        return *this;
    }
    void hex64(uint64_t v)
    {
        char d[16];
        for (int i = 0; i < 16; ++i) d[15 - i] = "0123456789abcdef"[(v >> (4 * i)) & 15u];
        bytes(d, 16);
    }
};

struct Attr {
    const char* member;  // of AgesMatLayer
    bool colour;
};

const Attr kAttrs[AGES_MAT_ATTR_COUNT] = {
    {"diffuseAlbedo", true},   {"f0", true},          {"f90", true},
    {"roughness", false},      {"anisotropy", false}, {"roughness2", false},
    {"roughness2Weight", false}, {"normalTS", true},  {"normalStrength", false},
    {"coverage", false},       {"emissive", true},    {"occlusion", false},
    {"meanFreePath", true},    {"thickness", false},  {"fuzzAmount", false},
    {"fuzzColor", true},       {"fuzzRoughness", false}, {"filmThickness", false},
    {"filmIor", false},        {"metallic", false},   {"specular", false},
};

const char* channel_swizzle(uint32_t channels, bool colour)
{
    switch (channels) {
    case AGES_MAT_CHANNEL_R: return ".r";
    case AGES_MAT_CHANNEL_G: return ".g";
    case AGES_MAT_CHANNEL_B: return ".b";
    case AGES_MAT_CHANNEL_A: return ".a";
    default: return colour ? ".rgb" : ".r";
    }
}

uint32_t slab_offset(uint32_t i) { return AGES_MAT_PARAM_HEADER_F4 + i * AGES_MAT_PARAM_SLAB_F4; }
uint32_t blend_offset(const Ir& ir, uint32_t j) { return slab_offset(ir.slab_count) + j * AGES_MAT_PARAM_BLEND_F4; }

// Load slab i, sample its textures, drop what its features disable, convert
// the metalness workflow.
void emit_slab(Writer& w, const Ir& ir, uint32_t i, bool base)
{
    const IrSlab& s = ir.slabs[i];
    w << "\n    AgesMatLayer s" << i << " = AgesMatLoadLayer(base + " << slab_offset(i) << "u);\n";

    bool uv_declared[2] = {false, false};
    for (uint32_t a = 0; a < AGES_MAT_ATTR_COUNT; ++a) {
        const IrSample& t = s.tex[a];
        if (t.slot < 0) continue;
        const uint32_t set = t.uv_set ? 1u : 0u;
        if (!uv_declared[set]) {
            uv_declared[set] = true;
            w << "    const float2 uv" << set << "_" << i << " = IN.uv" << set << " * s" << i << ".uv.xy + s" << i
              << ".uv.zw;\n";
        }
        const uint32_t slot = uint32_t(t.slot);
        if (a == AGES_MAT_ATTR_NORMAL) {
            const bool unpack = (ir.texture_flags[slot] & AGES_MAT_TEX_NORMAL) != 0;
            w << "    s" << i << ".normalTS = ";
            if (unpack) w << "AGES_MAT_UNPACK_NORMAL(";
            w << "AGES_MAT_SAMPLE(" << slot << ", uv" << set << "_" << i << ")";
            if (unpack) w << ");\n";
            else w << ".rgb * 2.0 - 1.0;\n";
            continue;
        }
        w << "    s" << i << "." << kAttrs[a].member << " *= AGES_MAT_SAMPLE(" << slot << ", uv" << set << "_" << i
          << ")" << channel_swizzle(t.channels, kAttrs[a].colour) << ";\n";
    }

    const uint32_t f = s.features;
    if (!(f & AGES_MAT_LAYER_ANISOTROPY)) w << "    s" << i << ".anisotropy = 0.0;\n";
    if (!(f & AGES_MAT_LAYER_SECOND_LOBE)) w << "    s" << i << ".roughness2Weight = 0.0;\n";
    if (!(f & AGES_MAT_LAYER_FUZZ)) w << "    s" << i << ".fuzzAmount = 0.0;\n";
    if (!(f & AGES_MAT_LAYER_THIN_FILM)) w << "    s" << i << ".filmThickness = 0.0;\n";
    if (!(f & AGES_MAT_LAYER_SUBSURFACE)) w << "    s" << i << ".meanFreePath = 0.0;\n";
    if (f & AGES_MAT_LAYER_METALLIC) w << "    AgesMatApplyMetalness(s" << i << ");\n";
    if (f & AGES_MAT_LAYER_UNLIT) {
        w << "    s" << i << ".diffuseAlbedo = 0.0;\n    s" << i << ".f0 = 0.0;\n    s" << i << ".f90 = 0.0;\n";
        w << "    s" << i << ".fuzzAmount = 0.0;\n";
    }
    w << "    float w" << i << " = ";
    if (base) w << "saturate(s" << i << ".coverage);\n";
    else w << "s" << i << ".coverage;\n";
    w << "    float3 t" << i << " = 1.0;\n";
}

// Declares m<n>, the mask of this operator.
void emit_mask(Writer& w, const Ir& ir, int blend, uint32_t n)
{
    if (blend < 0) {
        w << "    const float m" << n << " = 1.0;\n";
        return;
    }
    const IrBlend& b = ir.blends[blend];
    const uint32_t at = blend_offset(ir, uint32_t(blend));
    w << "    const float m" << n << " = AgesMatShapeMask(";
    const uint32_t channels = b.mask.channels ? b.mask.channels : AGES_MAT_CHANNEL_R;
    switch (b.mask_source) {
    case AGES_MAT_MASK_TEXTURE:
    case AGES_MAT_MASK_HEIGHT:
        w << "AGES_MAT_SAMPLE(" << uint32_t(b.mask.slot) << ", IN.uv" << (b.mask.uv_set ? 1u : 0u) << ")"
          << channel_swizzle(channels, false);
        break;
    case AGES_MAT_MASK_VERTEX_COLOR:
        w << "IN.vertexColor" << channel_swizzle(channels, false);
        break;
    case AGES_MAT_MASK_SLOPE:
        w << "AgesMatSlopeValue(IN.normalWS, AGES_MAT_PARAM(base + 1u).xyz, AGES_MAT_PARAM(base + " << (at + 1u)
          << "u).xy)";
        break;
    default:
        w << "1.0";
        break;
    }
    w << ", AGES_MAT_PARAM(base + " << at << "u));\n";
}

// Parameter blending of slab `from` into slab `to`.
void emit_blend(Writer& w, const Ir& ir, int blend, uint32_t n, uint32_t to, uint32_t from, uint32_t to_list,
                uint32_t from_list)
{
    const uint64_t mask = blend < 0 ? ~uint64_t(0) : ir.blends[blend].attr_mask;
    const auto has = [mask](uint32_t a) { return (mask & (uint64_t(1) << a)) != 0; };
    w << "    const float x" << n << " = AgesMatCoverageNormalMix(w" << to << ", w" << from << ", m" << n << ");\n";

    const bool metal = has(AGES_MAT_ATTR_METALLIC);
    for (uint32_t a = 0; a < AGES_MAT_ATTR_COUNT; ++a) {
        // Already folded into diffuseAlbedo and f0 by AgesMatApplyMetalness.
        if (a == AGES_MAT_ATTR_METALLIC || a == AGES_MAT_ATTR_SPECULAR || a == AGES_MAT_ATTR_COVERAGE) continue;
        bool use = has(a);
        if (a == AGES_MAT_ATTR_DIFFUSE_ALBEDO) use = use || metal;
        if (a == AGES_MAT_ATTR_F0) use = use || metal || has(AGES_MAT_ATTR_SPECULAR);
        if (!use) continue;
        const char* m = kAttrs[a].member;
        w << "    s" << to << "." << m << " = lerp(s" << to << "." << m << ", s" << from << "." << m << ", x" << n
          << ");\n";
    }
    if (has(AGES_MAT_ATTR_COVERAGE)) {
        w << "    w" << to << " = lerp(w" << to << ", w" << from << ", m" << n << ");\n";
        w << "    a" << to_list << " = lerp(a" << to_list << ", a" << from_list << ", m" << n << ");\n";
    }
}

ages_result emit(Writer& w, const Ir& ir, uint64_t topology_hash)
{
    if (!ir.slab_count || ir.slab_count > AGES_MAT_MAX_SLABS || ir.inst_count > AGES_MAT_IR_MAX_INSTS ||
        ir.blend_count > AGES_MAT_MAX_SLABS || ir.texture_count > AGES_MAT_MAX_TEXTURES || !ir.closure_count ||
        ir.closure_count > AGES_MAT_MAX_CLOSURES)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ir.slab_count; ++i)
        for (uint32_t a = 0; a < AGES_MAT_ATTR_COUNT; ++a)
            if (ir.slabs[i].tex[a].slot >= int32_t(ir.texture_count)) return AGES_ERR_INVALID_ARG;
    for (uint32_t j = 0; j < ir.blend_count; ++j) {
        const IrBlend& b = ir.blends[j];
        const bool sampled = b.mask_source == AGES_MAT_MASK_TEXTURE || b.mask_source == AGES_MAT_MASK_HEIGHT;
        if (sampled && (b.mask.slot < 0 || b.mask.slot >= int32_t(ir.texture_count))) return AGES_ERR_INVALID_ARG;
    }

    w << "// ages_materials topology ";
    w.hex64(topology_hash);
    w << ". Generated; do not edit.\n";
    w << "#define AGES_MAT_CLOSURES " << ir.closure_count << "\n";
    w << "#define AGES_MAT_TEXTURES " << ir.texture_count << "\n";
    w << "#include \"ages_mat_surface.hlsl\"\n\n";
    w << "void AgesMatBuildSurface(AgesMatInputs IN, uint base, out AgesMatSurface S)\n{\n";

    uint8_t closures[AGES_MAT_MAX_SLABS];  // slab of each closure, bottom first
    uint8_t first[AGES_MAT_MAX_SLABS];     // start of each list on the stack
    uint8_t features[AGES_MAT_MAX_SLABS];
    bool used[AGES_MAT_MAX_SLABS] = {};
    uint32_t count = 0, depth = 0, ops = 0;

    for (uint32_t k = 0; k < ir.inst_count; ++k) {
        const IrInst& in = ir.insts[k];
        if (in.kind == AGES_MAT_IR_SLAB) {
            if (in.slab >= ir.slab_count || used[in.slab]) return AGES_ERR_INVALID_ARG;
            used[in.slab] = true;
            emit_slab(w, ir, in.slab, k == 0);
            w << "    float a" << uint32_t(in.slab) << " = w" << uint32_t(in.slab) << ";\n";
            features[in.slab] = uint8_t(ir.slabs[in.slab].features);
            first[depth++] = uint8_t(count);
            closures[count++] = in.slab;
            continue;
        }

        if (depth < 2 || in.blend >= int32_t(ir.blend_count)) return AGES_ERR_INVALID_ARG;
        const uint32_t top = first[depth - 1];
        const uint32_t low = first[depth - 2];
        const uint32_t la = closures[low], ta = closures[top];  // name the two lists
        const uint32_t n = ops++;
        w << "\n";
        emit_mask(w, ir, in.blend, n);

        switch (in.op) {
        case AGES_MAT_OP_BLEND: {
            if (count - top != 1) return AGES_ERR_INVALID_ARG;
            const uint32_t to = closures[top - 1], from = closures[top];
            emit_blend(w, ir, in.blend, n, to, from, la, ta);
            features[to] = uint8_t(features[to] | features[from]);
            --count;
            break;
        }
        case AGES_MAT_IR_OP_COAT: {
            if (count - top != 1) return AGES_ERR_INVALID_ARG;
            const uint32_t to = closures[top - 1], from = closures[top];
            w << "    w" << to << " = AgesMatCoatBlend(s" << to << ", s" << from << ", w" << to << ", m" << n << " * w"
              << from << ", IN);\n";
            w << "    a" << la << " = AgesMatVerticalLayeringInfo(m" << n << " * a" << ta << ", a" << la
              << ").coverage;\n";
            features[to] = uint8_t(features[to] | features[from]);
            --count;
            break;
        }
        case AGES_MAT_OP_HORIZONTAL:
            for (uint32_t c = low; c < top; ++c)
                w << "    w" << uint32_t(closures[c]) << " *= 1.0 - m" << n << ";\n";
            for (uint32_t c = top; c < count; ++c) w << "    w" << uint32_t(closures[c]) << " *= m" << n << ";\n";
            w << "    a" << la << " = lerp(a" << la << ", a" << ta << ", m" << n << ");\n";
            break;
        case AGES_MAT_OP_VERTICAL:
            for (uint32_t c = top; c < count; ++c) w << "    w" << uint32_t(closures[c]) << " *= m" << n << ";\n";
            for (uint32_t c = top; c < count; ++c) {
                const uint32_t s = closures[c];
                w << "    const float3 T" << n << "_" << s << " = lerp(float3(1.0, 1.0, 1.0), AgesMatLayerTransmittance(s"
                  << s << ", IN), saturate(w" << s << "));\n";
                for (uint32_t d = low; d < top; ++d)
                    w << "    t" << uint32_t(closures[d]) << " *= T" << n << "_" << s << ";\n";
            }
            w << "    a" << la << " = AgesMatVerticalLayeringInfo(m" << n << " * a" << ta << ", a" << la
              << ").coverage;\n";
            break;
        case AGES_MAT_OP_ADD:
            for (uint32_t c = top; c < count; ++c) w << "    w" << uint32_t(closures[c]) << " *= m" << n << ";\n";
            w << "    a" << la << " = saturate(a" << la << " + m" << n << " * a" << ta << ");\n";
            break;
        default:
            return AGES_ERR_INVALID_ARG;
        }
        --depth;
    }
    if (depth != 1 || count != ir.closure_count) return AGES_ERR_INVALID_ARG;

    w << "\n    S.emissive = 0.0;\n";
    for (uint32_t c = 0; c < count; ++c) {
        const uint32_t s = closures[c];
        w << "    S.closures[" << c << "] = AgesMatMakeClosure(IN, s" << s << ", " << uint32_t(features[s]) << "u, w" << s
          << ", t" << s << ");\n";
        w << "    S.emissive += s" << s << ".emissive * t" << s << " * saturate(w" << s << ");\n";
    }
    w << "    S.closureCount = " << count << "u;\n";
    w << "    S.normalWS = S.closures[" << (count - 1u) << "].normalWS;\n";
    w << "    S.smoothness = 1.0 - S.closures[" << (count - 1u) << "].roughness;\n";
    if (ir.blend_mode == AGES_MAT_BLEND_OPAQUE) w << "    S.opacity = 1.0;\n";
    else w << "    S.opacity = saturate(a" << uint32_t(closures[0]) << ");\n";
    w << "    S.alphaCutoff = AGES_MAT_PARAM(base).x;\n}\n";
    return w.ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

}  // namespace

ages_result ir_emit_hlsl(const Ir& ir, uint64_t topology_hash, const TextOut& out)
{
    if (!out.append) return AGES_ERR_INVALID_ARG;
    Writer w = {out, true};
    return emit(w, ir, topology_hash);
}

}  // namespace materials
}  // namespace ages
