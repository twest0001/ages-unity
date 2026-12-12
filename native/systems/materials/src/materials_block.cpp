// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The float4 parameter block and texture slots of a compiled instance.
#include "materials_internal.hpp"

namespace ages {
namespace materials {
namespace {

ages_mat_f4 f4(float x, float y, float z, float w)
{
    ages_mat_f4 v = {x, y, z, w};
    return v;
}
ages_mat_f4 rgb_a(const float rgb[4], float a) { return f4(rgb[0], rgb[1], rgb[2], a); }

void write_slab(const Layer& l, const Overrides& ov, uint32_t path, ages_mat_f4* dst)
{
    float v[AGES_MAT_ATTR_COUNT][4];
    memcpy(v, l.value, sizeof(v));
    for (uint32_t i = 0; i < ov.param_count; ++i) {
        const ages_mat_param& p = ov.params[i];
        if (p.target != AGES_MAT_TARGET_ATTR || p.entry_path != path) continue;
        float* x = v[p.index];
        x[0] = p.value.x;
        x[1] = p.value.y;
        x[2] = p.value.z;
        x[3] = p.value.w;
        clamp_attr(p.index, x);
    }
    ages_mat_gpu_slab g;
    g.diffuse_coverage = rgb_a(v[AGES_MAT_ATTR_DIFFUSE_ALBEDO], v[AGES_MAT_ATTR_COVERAGE][0]);
    g.f0_roughness = rgb_a(v[AGES_MAT_ATTR_F0], v[AGES_MAT_ATTR_ROUGHNESS][0]);
    g.f90_anisotropy = rgb_a(v[AGES_MAT_ATTR_F90], v[AGES_MAT_ATTR_ANISOTROPY][0]);
    g.lobe2 = f4(v[AGES_MAT_ATTR_ROUGHNESS2][0], v[AGES_MAT_ATTR_ROUGHNESS2_WEIGHT][0],
                 v[AGES_MAT_ATTR_NORMAL_STRENGTH][0], v[AGES_MAT_ATTR_OCCLUSION][0]);
    g.fuzz = rgb_a(v[AGES_MAT_ATTR_FUZZ_COLOR], v[AGES_MAT_ATTR_FUZZ_AMOUNT][0]);
    g.mfp_fuzz_roughness = rgb_a(v[AGES_MAT_ATTR_MEAN_FREE_PATH], v[AGES_MAT_ATTR_FUZZ_ROUGHNESS][0]);
    g.emissive_thickness = rgb_a(v[AGES_MAT_ATTR_EMISSIVE], v[AGES_MAT_ATTR_THICKNESS][0]);
    g.metal_film = f4(v[AGES_MAT_ATTR_METALLIC][0], v[AGES_MAT_ATTR_SPECULAR][0],
                      v[AGES_MAT_ATTR_FILM_THICKNESS][0], v[AGES_MAT_ATTR_FILM_IOR][0]);
    g.uv = f4(l.uv[0], l.uv[1], l.uv[2], l.uv[3]);
    memcpy(dst, &g, sizeof(g));
}

void write_blend(const ages_plugin_ctx& ctx, const Overrides& ov, uint32_t blend_id, uint32_t path, ages_mat_f4* dst)
{
    float weight = 1.0f, contrast = 0.0f, bias = 0.0f, slope_min = 0.0f, slope_max = 1.0f;
    const Blend* doc = blend_id ? find_doc(ctx.blends, blend_id) : nullptr;
    if (doc) {
        weight = doc->desc.weight;
        contrast = doc->desc.contrast;
        bias = doc->desc.bias;
        slope_min = doc->desc.slope_min;
        slope_max = doc->desc.slope_max;
    }
    for (uint32_t i = 0; blend_id && i < ov.param_count; ++i) {
        const ages_mat_param& p = ov.params[i];
        if (p.entry_path != path) continue;
        const float x = p.value.x;
        if (p.target == AGES_MAT_TARGET_BLEND_WEIGHT) weight = x < 0 ? 0 : x > 1 ? 1 : x;
        else if (p.target == AGES_MAT_TARGET_BLEND_CONTRAST) contrast = x < 0 ? 0 : x > 100 ? 100 : x;
        else if (p.target == AGES_MAT_TARGET_BLEND_BIAS) bias = x < -1 ? -1 : x > 1 ? 1 : x;
    }
    ages_mat_gpu_blend g;
    g.mask = f4(weight, contrast, bias, 0);
    g.slope = f4(slope_min, slope_max, 0, 0);
    memcpy(dst, &g, sizeof(g));
}

}  // namespace

void write_block(const ages_plugin_ctx& ctx, const Overrides& ov, const Compiled& c, ages_mat_f4* block,
                 ages_mat_texture_slot* slots)
{
    const Ir& ir = c.ir;
    float cutoff = c.alpha_cutoff;
    for (uint32_t i = 0; i < ov.param_count; ++i) {
        const ages_mat_param& p = ov.params[i];
        if (p.target == AGES_MAT_TARGET_ALPHA_CUTOFF) cutoff = p.value.x < 0 ? 0 : p.value.x > 1 ? 1 : p.value.x;
    }
    const ages_vec3 up = ctx.host.space().up;
    block[0] = f4(cutoff, float(ir.slab_count), float(ir.blend_count), float(ir.flags));
    block[1] = f4(up.x, up.y, up.z, 0);  // AGES-AXIS-OK: copies the host's up vector

    ages_mat_f4* at = block + AGES_MAT_PARAM_HEADER_F4;
    for (uint32_t i = 0; i < ir.slab_count; ++i, at += AGES_MAT_PARAM_SLAB_F4) {
        // Present: the compile that produced `c` has just found it.
        const Layer* l = find_doc(ctx.layers, c.slab_layer[i]);
        if (l) write_slab(*l, ov, ir.slabs[i].path, at);
    }
    for (uint32_t j = 0; j < ir.blend_count; ++j, at += AGES_MAT_PARAM_BLEND_F4)
        write_blend(ctx, ov, c.blend_id[j], c.blend_path[j], at);

    for (uint32_t k = 0; k < ir.texture_count; ++k) {
        ages_mat_texture_slot& s = slots[k];
        s.default_id = ir.texture_default_ids[k];
        s.texture_id = s.default_id;
        s.flags = ir.texture_flags[k];
        for (uint32_t i = 0; i < ov.texture_count; ++i)
            if (ov.textures[i].default_id == s.default_id) s.texture_id = ov.textures[i].texture_id;
    }
}

}  // namespace materials
}  // namespace ages
