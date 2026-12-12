// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// cards_build: our argument checks and triangle gathering around the card
// generator in epic/ (surfel voxelisation and cluster fitting). sort_u64 is
// shared by the whole plugin.
#include "gi_internal.hpp"

#include "epic/src/gi_card_gen.hpp"

namespace ages {
namespace gi {

void sort_u64(uint64_t* keys, uint32_t count)
{
    auto sift = [keys](uint32_t root, uint32_t end) {
        const uint64_t v = keys[root];
        for (;;) {
            uint64_t child = uint64_t(root) * 2 + 1;
            if (child >= end) break;
            if (child + 1 < end && keys[child + 1] > keys[child]) ++child;
            if (keys[child] <= v) break;
            keys[root] = keys[child];
            root = uint32_t(child);
        }
        keys[root] = v;
    };
    for (uint32_t i = count / 2; i > 0; --i) sift(i - 1, count);
    for (uint32_t end = count; end > 1; --end) {
        const uint64_t t = keys[0];
        keys[0] = keys[end - 1];
        keys[end - 1] = t;
        sift(0, end - 1);
    }
}

namespace {

constexpr uint32_t kMaxTriangles = 1u << 24;

ages_vec3 read_vec3(const ages_cview& v, uint64_t i)
{
    ages_vec3 out;
    memcpy(&out, static_cast<const uint8_t*>(v.data) + i * v.stride, sizeof(out));
    return out;
}

uint32_t read_u32(const ages_cview& v, uint64_t i)
{
    uint32_t out;
    memcpy(&out, static_cast<const uint8_t*>(v.data) + i * v.stride, sizeof(out));
    return out;
}

}  // namespace

ages_result AGES_CALL cards_build(ages_plugin_ctx* ctx, const ages_gi_card_build_desc* desc,
                                  const ages_cview* positions, const ages_cview* indices,
                                  const ages_view* out_cards, uint32_t* out_count)
{
    if (!ctx || !desc || !positions || !indices || !out_cards || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_GI_CARD_BUILD_VERSION) return AGES_ERR_VERSION;
    if (!finite(desc->min_area) || !finite(desc->split_gap) || desc->max_cards > AGES_GI_MAX_CARDS_PER_MESH)
        return AGES_ERR_INVALID_ARG;
    if (!positions->data || !indices->data || !out_cards->data) return AGES_ERR_INVALID_ARG;
    if (positions->stride < sizeof(ages_vec3) || indices->stride < sizeof(uint32_t) ||
        out_cards->stride < sizeof(ages_gi_card))
        return AGES_ERR_INVALID_ARG;
    if (indices->count % 3 != 0 || indices->count / 3 > kMaxTriangles || positions->count > 0xFFFFFFFFull)
        return AGES_ERR_INVALID_ARG;
    const uint32_t max_cards = desc->max_cards ? desc->max_cards : 12;
    if (out_cards->count < max_cards) return AGES_ERR_BUFFER_TOO_SMALL;
    const uint32_t tri_count = uint32_t(indices->count / 3);
    if (tri_count == 0) return AGES_OK;

    const float meters = ctx->host.space().meters_per_unit;
    const float one_cm = 0.01f / meters;
    RayMesh mesh(ctx->host);
    float lo[3] = {__builtin_inff(), __builtin_inff(), __builtin_inff()};
    float hi[3] = {-__builtin_inff(), -__builtin_inff(), -__builtin_inff()};
    for (uint32_t t = 0; t < tri_count; ++t) {
        ages_vec3 p[3];
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t i = read_u32(*indices, uint64_t(t) * 3 + k);
            if (i >= positions->count) return AGES_ERR_INVALID_ARG;
            p[k] = read_vec3(*positions, i);
            if (!finite(p[k])) return AGES_ERR_INVALID_ARG;
            const float c[3] = {p[k].x, p[k].y, p[k].z};
            for (uint32_t a = 0; a < 3; ++a) {
                if (c[a] < lo[a]) lo[a] = c[a];
                if (c[a] > hi[a]) hi[a] = c[a];
            }
        }
        const RayTri tri = {p[0], dmath::sub(p[1], p[0]), dmath::sub(p[2], p[0])};
        // Degenerate triangles have no facing direction.
        if (!(dmath::length_sq(dmath::cross(tri.e1, tri.e2)) > 1e-8f * one_cm * one_cm * one_cm * one_cm)) continue;
        if (!mesh.add(tri)) return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t a = 0; a < 3; ++a)
        if (!finite(hi[a] - lo[a])) return AGES_ERR_INVALID_ARG;
    if (!mesh.build()) return AGES_ERR_OUT_OF_MEMORY;

    CardGenParams params = {};
    params.units_per_cm = one_cm;
    params.max_cards = max_cards;
    params.two_sided = desc->two_sided != 0;
    params.min_area = desc->min_area > 0.0f ? desc->min_area : 0.0f;
    ages_gi_card cards[AGES_GI_MAX_CARDS_PER_MESH];
    uint32_t count = 0;
    const ages_result built = generate_mesh_cards(ctx->host, mesh, lo, hi, params, cards, &count);
    if (built != AGES_OK) return built;
    for (uint32_t k = 0; k < count; ++k)
        memcpy(static_cast<uint8_t*>(out_cards->data) + uint64_t(k) * out_cards->stride, &cards[k], sizeof(cards[k]));
    *out_count = count;
    return AGES_OK;
}

}  // namespace gi
}  // namespace ages
