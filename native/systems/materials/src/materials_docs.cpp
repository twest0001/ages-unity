// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Layer, blend and material documents: validation and storage. Every set or
// remove rebuilds the instances, so READ calls never compile.
#include "materials_internal.hpp"

namespace ages {
namespace materials {
namespace {

float clamp1(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void set_default(float v[4], float x, float y, float z)
{
    v[0] = x;
    v[1] = y;
    v[2] = z;
    v[3] = 0.0f;
}

void default_attrs(Layer* l)
{
    for (uint32_t a = 0; a < AGES_MAT_ATTR_COUNT; ++a) set_default(l->value[a], 0, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_DIFFUSE_ALBEDO], 0.18f, 0.18f, 0.18f);
    set_default(l->value[AGES_MAT_ATTR_F0], 0.04f, 0.04f, 0.04f);
    set_default(l->value[AGES_MAT_ATTR_F90], 1, 1, 1);
    set_default(l->value[AGES_MAT_ATTR_ROUGHNESS], 0.5f, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_ROUGHNESS2], 0.5f, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_NORMAL], 0, 0, 1);
    set_default(l->value[AGES_MAT_ATTR_NORMAL_STRENGTH], 1, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_COVERAGE], 1, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_OCCLUSION], 1, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_THICKNESS], 0.001f, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_FUZZ_ROUGHNESS], 0.5f, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_FILM_IOR], 1.4f, 0, 0);
    set_default(l->value[AGES_MAT_ATTR_SPECULAR], 0.5f, 0, 0);
}

// Insert or replace in an array sorted by id.
template <class T>
ages_result put_doc(Array<T>& a, const T& doc)
{
    const uint32_t i = lower_bound(a, doc.id);
    if (i < a.size() && a[i].id == doc.id) {
        a[i] = doc;
        return AGES_OK;
    }
    if (a.size() >= AGES_MAT_MAX_ASSETS) return AGES_ERR_STATE;
    return a.insert(i, doc) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

template <class T>
ages_result remove_doc(ages_plugin_ctx* ctx, Array<T>& a, uint32_t id)
{
    const uint32_t i = lower_bound(a, id);
    if (i >= a.size() || a[i].id != id) return AGES_ERR_NOT_FOUND;
    a.remove_at(i);
    rebuild_all(*ctx);
    return AGES_OK;
}

}  // namespace

void clamp_attr(uint32_t attr, float v[4])
{
    float lo = 0.0f, hi = 1.0f;
    switch (attr) {
    case AGES_MAT_ATTR_ANISOTROPY: lo = -1.0f; break;
    case AGES_MAT_ATTR_NORMAL: lo = -1.0f; break;
    case AGES_MAT_ATTR_NORMAL_STRENGTH: hi = 8.0f; break;
    case AGES_MAT_ATTR_EMISSIVE: hi = 1.0e6f; break;
    case AGES_MAT_ATTR_MEAN_FREE_PATH: hi = 1.0e3f; break;
    case AGES_MAT_ATTR_THICKNESS: hi = 1.0e3f; break;
    case AGES_MAT_ATTR_FILM_THICKNESS: hi = 1.0e4f; break;
    case AGES_MAT_ATTR_FILM_IOR: lo = 1.0f; hi = 3.0f; break;
    default: break;
    }
    for (int i = 0; i < 4; ++i) v[i] = clamp1(v[i], lo, hi);
}

bool attr_enabled(uint32_t attr, uint32_t features)
{
    if (features & AGES_MAT_LAYER_UNLIT) return attr == AGES_MAT_ATTR_EMISSIVE || attr == AGES_MAT_ATTR_COVERAGE;
    switch (attr) {
    case AGES_MAT_ATTR_METALLIC:
    case AGES_MAT_ATTR_SPECULAR: return (features & AGES_MAT_LAYER_METALLIC) != 0;
    case AGES_MAT_ATTR_F0: return (features & AGES_MAT_LAYER_METALLIC) == 0;
    case AGES_MAT_ATTR_ANISOTROPY: return (features & AGES_MAT_LAYER_ANISOTROPY) != 0;
    case AGES_MAT_ATTR_ROUGHNESS2:
    case AGES_MAT_ATTR_ROUGHNESS2_WEIGHT: return (features & AGES_MAT_LAYER_SECOND_LOBE) != 0;
    case AGES_MAT_ATTR_FUZZ_AMOUNT:
    case AGES_MAT_ATTR_FUZZ_COLOR:
    case AGES_MAT_ATTR_FUZZ_ROUGHNESS: return (features & AGES_MAT_LAYER_FUZZ) != 0;
    case AGES_MAT_ATTR_FILM_THICKNESS:
    case AGES_MAT_ATTR_FILM_IOR: return (features & AGES_MAT_LAYER_THIN_FILM) != 0;
    case AGES_MAT_ATTR_MEAN_FREE_PATH:
    case AGES_MAT_ATTR_THICKNESS: return (features & AGES_MAT_LAYER_SUBSURFACE) != 0;
    default: return true;
    }
}

ages_result AGES_CALL layer_set(ages_plugin_ctx* ctx, uint32_t id, const ages_mat_layer_desc* desc)
{
    if (!ctx || !id || !desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_MAT_LAYER_DESC_VERSION) return AGES_ERR_VERSION;
    if ((desc->flags & ~AGES_MAT_LAYER_ALL) || desc->attr_count > AGES_MAT_ATTR_COUNT ||
        desc->texture_count > AGES_MAT_ATTR_COUNT || (desc->attr_count && !desc->attrs) ||
        (desc->texture_count && !desc->textures))
        return AGES_ERR_INVALID_ARG;

    Layer l;
    memset(&l, 0, sizeof(l));
    l.id = id;
    l.flags = desc->flags;
    default_attrs(&l);
    for (int i = 0; i < 2; ++i) {
        if (!__builtin_isfinite(desc->uv_scale[i]) || !__builtin_isfinite(desc->uv_offset[i]))
            return AGES_ERR_INVALID_ARG;
        l.uv[i] = desc->uv_scale[i];
        l.uv[2 + i] = desc->uv_offset[i];
    }

    for (uint32_t i = 0; i < desc->texture_count; ++i) {
        const ages_mat_texture_binding& t = desc->textures[i];
        if (t.attr >= AGES_MAT_ATTR_COUNT || !t.texture_id || t.channels > AGES_MAT_CHANNEL_A || t.uv_set > 1 ||
            (t.flags & ~(AGES_MAT_TEX_SRGB | AGES_MAT_TEX_NORMAL)) || l.tex[t.attr].texture_id)
            return AGES_ERR_INVALID_ARG;
        l.tex[t.attr] = t;
        // A textured attribute defaults to the texture alone.
        if (t.attr != AGES_MAT_ATTR_NORMAL)
            for (int c = 0; c < 4; ++c) l.value[t.attr][c] = 1.0f;
    }

    uint32_t listed = 0;
    for (uint32_t i = 0; i < desc->attr_count; ++i) {
        const ages_mat_attr_value& a = desc->attrs[i];
        if (a.attr >= AGES_MAT_ATTR_COUNT || (listed & (1u << a.attr)) || !finite4(a.value))
            return AGES_ERR_INVALID_ARG;
        listed |= 1u << a.attr;
        float* v = l.value[a.attr];
        v[0] = a.value.x;
        v[1] = a.value.y;
        v[2] = a.value.z;
        v[3] = a.value.w;
    }
    for (uint32_t a = 0; a < AGES_MAT_ATTR_COUNT; ++a) clamp_attr(a, l.value[a]);

    const ages_result r = put_doc(ctx->layers, l);
    if (r == AGES_OK) rebuild_all(*ctx);
    return r;
}

ages_result AGES_CALL blend_set(ages_plugin_ctx* ctx, uint32_t id, const ages_mat_blend_desc* desc)
{
    if (!ctx || !id || !desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_MAT_BLEND_DESC_VERSION) return AGES_ERR_VERSION;
    Blend b;
    memset(&b, 0, sizeof(b));
    b.id = id;
    b.desc = *desc;
    b.desc.size = sizeof(*desc);
    b.desc._pad0 = 0;
    ages_mat_blend_desc& d = b.desc;
    const bool textured = d.mask_source == AGES_MAT_MASK_TEXTURE || d.mask_source == AGES_MAT_MASK_HEIGHT;
    if (d.mask_source < AGES_MAT_MASK_CONSTANT || d.mask_source > AGES_MAT_MASK_SLOPE || d.uv_set > 1 ||
        (textured && !d.texture_id) || (d.attr_mask >> AGES_MAT_ATTR_COUNT))
        return AGES_ERR_INVALID_ARG;
    if ((textured || d.mask_source == AGES_MAT_MASK_VERTEX_COLOR) &&
        (d.channel < AGES_MAT_CHANNEL_R || d.channel > AGES_MAT_CHANNEL_A))
        return AGES_ERR_INVALID_ARG;
    if (!textured) d.texture_id = 0;
    if (!__builtin_isfinite(d.weight) || !__builtin_isfinite(d.contrast) || !__builtin_isfinite(d.bias) ||
        !__builtin_isfinite(d.slope_min) || !__builtin_isfinite(d.slope_max))
        return AGES_ERR_INVALID_ARG;
    d.weight = clamp1(d.weight, 0.0f, 1.0f);
    d.contrast = clamp1(d.contrast, 0.0f, 100.0f);
    d.bias = clamp1(d.bias, -1.0f, 1.0f);

    const ages_result r = put_doc(ctx->blends, b);
    if (r == AGES_OK) rebuild_all(*ctx);
    return r;
}

ages_result AGES_CALL material_set(ages_plugin_ctx* ctx, uint32_t id, const ages_mat_material_desc* desc)
{
    if (!ctx || !id || !desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_MAT_MATERIAL_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->blend_mode < AGES_MAT_BLEND_OPAQUE || desc->blend_mode > AGES_MAT_BLEND_TRANSLUCENT ||
        (desc->flags & ~AGES_MAT_MATERIAL_TWO_SIDED) || !__builtin_isfinite(desc->alpha_cutoff) ||
        !desc->entry_count || desc->entry_count > AGES_MAT_MAX_ENTRIES || !desc->entries)
        return AGES_ERR_INVALID_ARG;
    Material m;
    memset(&m, 0, sizeof(m));
    m.id = id;
    m.blend_mode = desc->blend_mode;
    m.flags = desc->flags;
    m.alpha_cutoff = clamp1(desc->alpha_cutoff, 0.0f, 1.0f);
    m.entry_count = desc->entry_count;
    for (uint32_t i = 0; i < desc->entry_count; ++i) {
        const ages_mat_entry& e = desc->entries[i];
        if (!e.source_id || e.op < AGES_MAT_OP_BLEND || e.op > AGES_MAT_OP_ADD ||
            (e.flags & ~(AGES_MAT_ENTRY_SUBMATERIAL | AGES_MAT_ENTRY_DISABLED)))
            return AGES_ERR_INVALID_ARG;
        m.entries[i] = e;
    }
    const ages_result r = put_doc(ctx->materials, m);
    if (r == AGES_OK) rebuild_all(*ctx);
    return r;
}

ages_result AGES_CALL layer_remove(ages_plugin_ctx* ctx, uint32_t id)
{
    return ctx ? remove_doc(ctx, ctx->layers, id) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL blend_remove(ages_plugin_ctx* ctx, uint32_t id)
{
    return ctx ? remove_doc(ctx, ctx->blends, id) : AGES_ERR_INVALID_ARG;
}
ages_result AGES_CALL material_remove(ages_plugin_ctx* ctx, uint32_t id)
{
    return ctx ? remove_doc(ctx, ctx->materials, id) : AGES_ERR_INVALID_ARG;
}

}  // namespace materials
}  // namespace ages
