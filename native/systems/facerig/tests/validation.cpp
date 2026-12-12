// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad handles, sizes, indices and NaN are errors; nothing crashes or half-writes.
#include <limits>

#include "synthetic_rig.hpp"

namespace {

const float kNan = std::numeric_limits<float>::quiet_NaN();

template <class F>
void expect_rejected(const test::Plugin& p, F&& change, ages_result expect = AGES_ERR_INVALID_ARG)
{
    test::SyntheticRig rig = test::small_rig();
    change(rig);
    const ages_facerig_rig_desc d = rig.desc();
    test::Bytes out;
    const ages_writer w = {&out, test::write_bytes};
    CHECK(p.api->rig_cook(p.ctx, &d, &w) == expect);
    CHECK(out.empty());
}

void bad_descriptions()
{
    test::Plugin p;
    expect_rejected(p, [](test::SyntheticRig& r) { r.parents[1] = 2; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.joint[2] = "jaw"; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.raw[0] = ""; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.neutral[0].pos.x = kNan; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.groups[1].outputs[0] = r.groups[0].outputs[0]; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.groups[0].outputs[0] = 27; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.groups[0].inputs[0] = 4; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.groups[0].lod_rows = {3, 5, 1}; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.groups[0].values[3] = kNan; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.terms[0].input = 3; });  // a corrective
    expect_rejected(p, [](test::SyntheticRig& r) { r.terms[0].corrective = 1; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.gui_rows[0].output = 3; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.blends[0].channel = 2; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.blend_lods[0] = 3; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.map_rows[0].slope = kNan; });
    expect_rejected(p, [](test::SyntheticRig& r) { r.lods = 0; });

    test::SyntheticRig rig = test::small_rig();
    ages_facerig_rig_desc d = rig.desc();
    test::Bytes out;
    const ages_writer w = {&out, test::write_bytes};
    d.size = sizeof(d) - 1;
    CHECK(p.api->rig_cook(p.ctx, &d, &w) == AGES_ERR_INVALID_ARG);
    d.size = sizeof(d);
    d.version = 99;
    CHECK(p.api->rig_cook(p.ctx, &d, &w) == AGES_ERR_VERSION);
    CHECK(p.api->rig_cook(p.ctx, nullptr, &w) == AGES_ERR_INVALID_ARG);
}

void bad_calls()
{
    test::Plugin p;
    test::SyntheticRig rig = test::small_rig();
    test::Bytes blob = p.cook(rig.desc());
    CHECK(p.api->asset_register(p.ctx, 0, blob.data(), blob.size(), 0) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->asset_register(p.ctx, 1, blob.data(), blob.size() - 1, 0) == AGES_ERR_CORRUPT_DATA);
    CHECK(p.api->asset_register(p.ctx, 1, blob.data(), 8, 0) == AGES_ERR_CORRUPT_DATA);
    test::Bytes bad = blob;
    bad[0] ^= 0xff;
    CHECK(p.add(1, bad) == AGES_ERR_CORRUPT_DATA);
    bad = blob;
    bad.back() ^= 1;  // content hash
    CHECK(p.add(1, bad) == AGES_ERR_CORRUPT_DATA);
    CHECK(p.add(1, blob) == AGES_OK);

    ages_facerig_instance_desc desc = {};
    desc.size = sizeof(desc);
    desc.version = AGES_FACERIG_INSTANCE_DESC_VERSION;
    desc.rig = 2;
    ages_facerig_instance h = {};
    CHECK(p.api->instance_create(p.ctx, &desc, &h) == AGES_ERR_NOT_FOUND);
    desc.rig = 1;
    desc.lod = 3;
    CHECK(p.api->instance_create(p.ctx, &desc, &h) == AGES_ERR_INVALID_ARG);
    desc.lod = 0;
    CHECK(p.api->instance_create(p.ctx, &desc, &h) == AGES_OK);
    CHECK(p.api->instance_set_lod(p.ctx, h, 3) == AGES_ERR_INVALID_ARG);

    const float good[3] = {0.1f, 0.2f, 0.3f}, nan[3] = {0.5f, kNan, 0.5f};
    CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_RAW_CONTROL, nullptr, good, 3) == AGES_OK);
    CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_RAW_CONTROL, nullptr, nan, 3) == AGES_ERR_INVALID_ARG);
    CHECK(p.values(h, AGES_FACERIG_STAGE_RAW) == std::vector<float>(good, good + 3));  // nothing written
    const uint16_t past = 3;
    CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_RAW_CONTROL, &past, good, 1) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_JOINT, nullptr, good, 1) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_GUI_CONTROL, nullptr, good, 3) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->instance_set_controls(p.ctx, h, AGES_FACERIG_KIND_GUI_CONTROL, nullptr, nullptr, 0) == AGES_OK);
    CHECK(p.values(h, AGES_FACERIG_STAGE_RAW)[1] == 0.2f);  // the empty GUI write did not take over
    CHECK(p.api->instance_set_network_mask(p.ctx, h, good, 1) == AGES_ERR_INVALID_ARG);

    uint32_t n = 0;
    float few[1];
    CHECK(p.api->instance_get_values(p.ctx, h, 99, few, 1, &n) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->instance_get_values(p.ctx, h, AGES_FACERIG_STAGE_RAW, few, 1, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 3);
    char name[4];
    CHECK(p.api->rig_name(p.ctx, 1, AGES_FACERIG_KIND_RAW_CONTROL, 0, name, sizeof(name)) == AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(p.api->rig_name(p.ctx, 1, AGES_FACERIG_KIND_RAW_CONTROL, 3, name, sizeof(name)) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->rig_name(p.ctx, 1, -1, 0, name, sizeof(name)) == AGES_ERR_INVALID_ARG);

    // Frame errors are per item.
    test::Output out(p.info(1));
    out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_GUI | AGES_FACERIG_FRAME_INPUT_RAW, good);
    CHECK(out.result == AGES_ERR_INVALID_ARG);
    out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, nan);
    CHECK(out.result == AGES_ERR_INVALID_ARG);
    CHECK(p.values(h, AGES_FACERIG_STAGE_RAW)[1] == 0.0f);
    CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);
    CHECK(p.api->instance_destroy(p.ctx, h) == AGES_ERR_INVALID_HANDLE);
    out.evaluate(p, h);
    CHECK(out.result == AGES_ERR_INVALID_HANDLE);
    CHECK(p.api->instance_set_lod(p.ctx, h, 0) == AGES_ERR_INVALID_HANDLE);

    int64_t value = 0;
    CHECK(p.desc->query(p.ctx, "max_instances", &value) == AGES_OK && value == AGES_FACERIG_MAX_INSTANCES);
    CHECK(p.desc->query(p.ctx, "nonsense", &value) == AGES_ERR_NOT_FOUND);

    // There is no .dna reader (owner decision): dna_cook refuses everything.
    const char junk[16] = "not a rig file";
    test::Bytes cooked;
    const ages_writer w = {&cooked, test::write_bytes};
    CHECK(p.api->dna_cook(p.ctx, junk, sizeof(junk), nullptr, &w) < 0);
    CHECK(cooked.empty());
    CHECK(p.api->dna_cook(p.ctx, nullptr, 0, nullptr, &w) == AGES_ERR_INVALID_ARG);
}

}  // namespace

int main()
{
    test::section("bad rig descriptions", bad_descriptions);
    test::section("bad calls", bad_calls);
    CHECK(test::g_live == 0);
    return test::done();
}
