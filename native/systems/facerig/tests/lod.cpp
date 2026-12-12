// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Rows, bindings and joints outside a LOD give zero deltas and weights.
#include "synthetic_rig.hpp"

namespace {

std::vector<uint16_t> indices(const test::Plugin& p, int32_t kind, uint32_t lod)
{
    std::vector<uint16_t> v(64);
    uint32_t n = 0;
    CHECK(p.api->rig_lod_indices(p.ctx, 1, kind, lod, v.data(), 64, &n) == AGES_OK);
    v.resize(n);
    return v;
}

void three_lods()
{
    test::Plugin p;
    test::SyntheticRig rig = test::small_rig();
    CHECK(p.add(1, p.cook(rig.desc())) == AGES_OK);
    const ages_facerig_instance h = p.create(1);
    const float raw[3] = {1.0f, 1.0f, 0.5f};

    for (uint32_t lod = 0; lod < 3; ++lod) {
        CHECK(p.api->instance_set_lod(p.ctx, h, lod) == AGES_OK);
        test::Output out(p.info(1)), composed(p.info(1));
        out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, raw);
        composed.evaluate(p, h, AGES_FACERIG_FRAME_OUTPUT_COMPOSED);
        CHECK(out.joints[1].pos.y != 0.0f);                   // row 0 is in every LOD
        CHECK((out.joints[1].rot.x != 0.0f) == (lod < 2));     // jaw rx: rows 0..2
        CHECK((out.joints[2].pos.y != 0.0f) == (lod < 1));     // brow ty: row 3
        CHECK((out.joints[0].rot.z != 0.0f) == (lod < 1));     // head rz: row 4
        CHECK((out.joints[2].scale.x != 0.0f) == (lod < 1));   // brow sx: second group row 1
        CHECK((out.blends[0] != 0.0f) == (lod < 2));
        CHECK((out.blends[1] != 0.0f) == (lod < 1));
        CHECK((out.maps[0] != 0.0f) == (lod < 2));
        if (lod > 0) {  // head is outside the LOD: exactly neutral, no junk
            CHECK(memcmp(&composed.joints[0].pos, &rig.neutral[0].pos, sizeof(ages_vec3)) == 0);
            CHECK_NEAR(composed.joints[0].rot.w, 1.0, 0.0);
            CHECK_NEAR(out.joints[0].rot.w, 1.0, 0.0);
            CHECK_NEAR(out.joints[0].pos.y, 0.0, 0.0);
        }
    }
    CHECK((indices(p, AGES_FACERIG_KIND_JOINT, 0) == std::vector<uint16_t>{0, 1, 2}));
    CHECK((indices(p, AGES_FACERIG_KIND_JOINT, 1) == std::vector<uint16_t>{1, 2}));  // brow rz is in group 2
    CHECK((indices(p, AGES_FACERIG_KIND_JOINT, 2) == std::vector<uint16_t>{1}));
    CHECK((indices(p, AGES_FACERIG_KIND_BLEND_SHAPE, 1) == std::vector<uint16_t>{0}));
    CHECK(indices(p, AGES_FACERIG_KIND_BLEND_SHAPE, 2).empty());
    CHECK((indices(p, AGES_FACERIG_KIND_ANIM_MAP, 1) == std::vector<uint16_t>{0}));
    CHECK(indices(p, AGES_FACERIG_KIND_ANIM_MAP, 2).empty());
}

}  // namespace

int main()
{
    test::section("levels of detail", three_lods);
    CHECK(test::g_live == 0);
    return test::done();
}
