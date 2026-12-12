// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Card generation on awkward meshes: empty, flat, two-sided, inward-facing,
// and bad input.
#include "gi_test.hpp"

namespace {

ages_result build(const ages_gi_api& api, ages_plugin_ctx* ctx, const ages_vec3* p, uint64_t vertices,
                  const uint32_t* i, uint64_t indices, uint32_t two_sided, uint32_t max_cards, ages_gi_card* out,
                  uint32_t* count)
{
    ages_gi_card_build_desc desc = {};
    desc.size = sizeof(desc);
    desc.version = AGES_GI_CARD_BUILD_VERSION;
    desc.two_sided = two_sided;
    desc.max_cards = max_cards;
    const ages_cview positions = {p, vertices, sizeof(ages_vec3), 0};
    const ages_cview index = {i, indices, sizeof(uint32_t), 0};
    const ages_view cards = {out, AGES_GI_MAX_CARDS_PER_MESH, sizeof(ages_gi_card), 0};
    return api.cards_build(ctx, &desc, &positions, &index, &cards, count);
}

}  // namespace

int main()
{
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_gi_api& api = open_gi(test::host(), &desc, &ctx);
    // A square in the xy plane, wound so that cross(e1, e2) is +z.
    const ages_vec3 plane[4] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    const uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
    ages_gi_card out[AGES_GI_MAX_CARDS_PER_MESH];
    uint32_t count = 99;

    test::section("gi.cards_empty", [&] {
        CHECK(build(api, ctx, plane, 4, quad, 0, 0, 0, out, &count) == AGES_OK);
        CHECK(count == 0);
        const uint32_t degenerate[3] = {0, 0, 0};
        CHECK(build(api, ctx, plane, 4, degenerate, 3, 0, 0, out, &count) == AGES_OK);
        CHECK(count == 0);
    });

    test::section("gi.cards_flat", [&] {
        CHECK(build(api, ctx, plane, 4, quad, 3, 0, 0, out, &count) == AGES_OK);
        CHECK(count == 1 && out[0].direction == AGES_GI_DIR_POS_Z);
        CHECK(build(api, ctx, plane, 4, quad, 6, 0, 0, out, &count) == AGES_OK);
        CHECK(count == 1 && out[0].direction == AGES_GI_DIR_POS_Z);
        CHECK(out[0].coverage > 0.99f && out[0].extent.z > 0.0f);
        CHECK(build(api, ctx, plane, 4, quad, 6, 1, 0, out, &count) == AGES_OK);
        CHECK(count == 2 && out[0].direction == AGES_GI_DIR_NEG_Z && out[1].direction == AGES_GI_DIR_POS_Z);
    });

    // A box wound inwards: each direction's card lies on the opposite wall,
    // found past the near wall's back face.
    test::section("gi.cards_room", [&] {
        uint32_t inward[36];
        for (uint32_t t = 0; t < 12; ++t) {
            inward[t * 3] = kBoxIndices[t * 3];
            inward[t * 3 + 1] = kBoxIndices[t * 3 + 2];
            inward[t * 3 + 2] = kBoxIndices[t * 3 + 1];
        }
        CHECK(build(api, ctx, kBox, 8, inward, 36, 0, 0, out, &count) == AGES_OK);
        CHECK(count == 6);
        for (uint32_t k = 0; k < count && k < 6; ++k) {
            const uint32_t d = out[k].direction;
            const float center[3] = {out[k].center.x, out[k].center.y, out[k].center.z};
            CHECK(d == k);
            CHECK((d & 1) ? center[d / 2] < -0.3f : center[d / 2] > 0.3f);
        }
    });

    test::section("gi.cards_limits", [&] {
        CHECK(build(api, ctx, kBox, 8, kBoxIndices, 36, 0, 3, out, &count) == AGES_OK);
        CHECK(count == 3);
        CHECK(build(api, ctx, kBox, 8, kBoxIndices, 36, 0, AGES_GI_MAX_CARDS_PER_MESH + 1, out, &count) ==
              AGES_ERR_INVALID_ARG);
        CHECK(build(api, ctx, kBox, 8, kBoxIndices, 35, 0, 0, out, &count) == AGES_ERR_INVALID_ARG);
        CHECK(build(api, ctx, kBox, 7, kBoxIndices, 36, 0, 0, out, &count) == AGES_ERR_INVALID_ARG);
        ages_vec3 bad[8];
        memcpy(bad, kBox, sizeof(bad));
        bad[3].y = __builtin_nanf("");
        CHECK(build(api, ctx, bad, 8, kBoxIndices, 36, 0, 0, out, &count) == AGES_ERR_INVALID_ARG);
        CHECK(count == 0);
    });

    desc->shutdown(ctx);
    test::section("gi.cards_leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
