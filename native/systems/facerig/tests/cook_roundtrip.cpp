// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What is cooked is what the queries return.
#include <string>

#include "synthetic_rig.hpp"

namespace {

void check_names(const test::Plugin& p, int32_t kind, const std::vector<std::string>& names)
{
    std::vector<uint32_t> ids(names.size() + 1);
    uint32_t n = 0;
    CHECK(p.api->rig_name_ids(p.ctx, 5, kind, ids.data(), uint32_t(ids.size()), &n) == AGES_OK);
    CHECK(n == names.size());
    for (uint32_t i = 0; i < names.size(); ++i) {
        char buf[AGES_FACERIG_NAME_CAPACITY];
        CHECK(p.api->rig_name(p.ctx, 5, kind, i, buf, sizeof(buf)) == AGES_OK);
        CHECK(names[i] == buf);
        CHECK(i < n && ids[i] == ages_name_id(names[i].c_str()));
    }
}

void queries(test::SyntheticRig rig)
{
    test::Plugin p;
    const ages_facerig_rig_desc d = rig.desc();
    const test::Bytes blob = p.cook(d);
    CHECK(blob == p.cook(d));  // cooking is a pure function of the description
    CHECK(p.add(5, blob) == AGES_OK);
    CHECK(p.add(5, blob) == AGES_ERR_STATE);

    const ages_facerig_rig_info i = p.info(5);
    CHECK(i.blob_version == AGES_FACERIG_BLOB_VERSION);
    CHECK((i.flags & AGES_FACERIG_RIG_HOST_SPACE) != 0);
    CHECK(i.lod_count == d.lod_count && i.joint_count == d.joint_count && i.gui_count == d.gui_count);
    CHECK(i.raw_count == d.raw_count && i.corrective_count == d.corrective_count);
    CHECK(i.blend_shape_count == d.blend_shape_count && i.anim_map_count == d.anim_map_count);
    CHECK(i.network_count == 0 && i.pose_count == 0 && i.ref_count == 0);
    CHECK(i.total_size == blob.size() && i.source_file_version == 0);

    check_names(p, AGES_FACERIG_KIND_GUI_CONTROL, rig.gui);
    check_names(p, AGES_FACERIG_KIND_RAW_CONTROL, rig.raw);
    check_names(p, AGES_FACERIG_KIND_JOINT, rig.joint);
    check_names(p, AGES_FACERIG_KIND_BLEND_SHAPE, rig.shape);
    check_names(p, AGES_FACERIG_KIND_ANIM_MAP, rig.map);

    std::vector<int32_t> parents(rig.parents.size());
    CHECK(p.api->rig_joint_parents(p.ctx, 5, parents.data(), uint32_t(parents.size())) == AGES_OK);
    CHECK(parents == rig.parents);
    std::vector<ages_transform> neutral(rig.neutral.size());
    CHECK(p.api->rig_joint_neutral(p.ctx, 5, neutral.data(), uint32_t(neutral.size())) == AGES_OK);
    for (size_t j = 0; j < neutral.size(); ++j) {
        CHECK_NEAR(neutral[j].pos.x, rig.neutral[j].pos.x, 0.0);
        CHECK_NEAR(neutral[j].pos.y, rig.neutral[j].pos.y, 0.0);
        CHECK_NEAR(neutral[j].pos.z, rig.neutral[j].pos.z, 0.0);
        CHECK_NEAR(neutral[j].rot.x, rig.neutral[j].rot.x, 1e-7);
        CHECK_NEAR(neutral[j].rot.w, rig.neutral[j].rot.w, 1e-7);
        CHECK_NEAR(neutral[j].scale.x, rig.neutral[j].scale.x, 0.0);
    }

    const ages_facerig_instance h = p.create(5);
    CHECK(p.info(5).ref_count == 1);
    CHECK(p.api->asset_unregister(p.ctx, 5) == AGES_ERR_STATE);
    CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);
    CHECK(p.api->asset_unregister(p.ctx, 5) == AGES_OK);
    CHECK(p.api->asset_unregister(p.ctx, 5) == AGES_ERR_NOT_FOUND);
}

void small() { queries(test::small_rig()); }
void large() { queries(test::large_rig()); }

}  // namespace

int main()
{
    test::section("small rig round trip", small);
    test::section("large rig round trip", large);
    CHECK(test::g_live == 0);
    return test::done();
}
