// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same box in metres and in centimetres gives the same cards and the same
// atlas layout.
#include "gi_test.hpp"

namespace {

const ages_host_api* centimetre_host()
{
    static ages_space space;
    static ages_host_api api;
    api = *test::host();
    space = *api.space;
    space.meters_per_unit = 0.01f;
    api.space = &space;
    return &api;
}

struct Result {
    std::vector<ages_gi_card> cards;
    std::vector<uint32_t> rects;
};

Result run(const ages_host_api* host, float units_per_metre)
{
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_gi_api& api = open_gi(host, &desc, &ctx);

    ages_vec3 box[8];
    for (int i = 0; i < 8; ++i)
        box[i] = ages_vec3{kBox[i].x * units_per_metre, kBox[i].y * units_per_metre, kBox[i].z * units_per_metre};
    ages_gi_card_build_desc build = {};
    build.size = sizeof(build);
    build.version = AGES_GI_CARD_BUILD_VERSION;
    const ages_cview positions = {box, 8, sizeof(ages_vec3), 0};
    const ages_cview indices = {kBoxIndices, 36, sizeof(uint32_t), 0};
    Result result;
    result.cards.resize(AGES_GI_MAX_CARDS_PER_MESH);
    const ages_view out = {result.cards.data(), result.cards.size(), sizeof(ages_gi_card), 0};
    uint32_t count = 0;
    CHECK(api.cards_build(ctx, &build, &positions, &indices, &out, &count) == AGES_OK);
    result.cards.resize(count);

    ages_gi_scene scene = {};
    CHECK(api.scene_create(ctx, &scene) == AGES_OK);
    const ages_cview cv = {result.cards.data(), result.cards.size(), sizeof(ages_gi_card), 0};
    ages_gi_mesh mesh = {};
    CHECK(api.mesh_register(ctx, &cv, &mesh) == AGES_OK);
    add_instance(api, ctx, scene, mesh, 0.0f);
    const ages_gi_settings s = default_settings_of(api, ctx);
    ages_gi_view view = {};
    CHECK(api.view_create(ctx, scene, &s, &view) == AGES_OK);
    const Frame f = run_frame(api, ctx, view, 5.0 * units_per_metre);
    for (const ages_gi_gpu_card& c : f.cards) {
        result.rects.push_back(c.atlas_xy);
        result.rects.push_back(c.atlas_size);
    }
    desc->shutdown(ctx);
    return result;
}

}  // namespace

int main()
{
    test::section("gi.space_invariance", [&] {
        const Result m = run(test::host(), 1.0f);
        const Result cm = run(centimetre_host(), 100.0f);
        CHECK(m.cards.size() == 6 && cm.cards.size() == m.cards.size());
        for (size_t i = 0; i < m.cards.size() && i < cm.cards.size(); ++i) {
            CHECK(m.cards[i].direction == cm.cards[i].direction);
            CHECK(__builtin_fabsf(m.cards[i].extent.x * 100.0f - cm.cards[i].extent.x) < 0.1f);
            CHECK(__builtin_fabsf(m.cards[i].center.x * 100.0f - cm.cards[i].center.x) < 0.1f);
        }
        CHECK(m.rects == cm.rects);
    });
    test::section("gi.space_leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
