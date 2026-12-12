// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A flat card is a leaf: mass from its area, not from a volume.
#include "wind_test.hpp"

int main()
{
    test::section("one card", [] {
        test::Fixture fx(test::kYUpLeft, 8, false);
        const ages_vec3 positions[4] = {fx.host.point({0, 0, 1}), fx.host.point({0, 1, 1}), fx.host.point({0, 1, 2}),
                                        fx.host.point({0, 0, 2})};
        const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        const uint16_t bone_of[4] = {0, 0, 0, 0};
        const int32_t parent[1] = {-1};
        const uint32_t group[1] = {0};
        const ages_transform bind[1] = {fx.at({0, 0, 0})};
        ages_wind_bake_input in = {};
        in.size = sizeof(in);
        in.version = AGES_WIND_STRUCT_VERSION;
        REQUIRE_OK(fx.api->default_bake_input(fx.ctx, &in));
        in.positions = positions;
        in.indices = indices;
        in.vertex_bone = bone_of;
        in.bone_parent = parent;
        in.bone_bind = bind;
        in.bone_group = group;
        in.vertex_count = 4;
        in.index_count = 6;
        in.bone_count = 1;
        in.group_count = 1;
        std::vector<uint8_t> blob;
        const ages_writer writer = {&blob, test::vector_write};
        REQUIRE_OK(fx.api->bake_skeleton(fx.ctx, &in, &writer));
        ages::wind::AssetBone bone;
        memcpy(&bone, blob.data() + sizeof(ages::wind::AssetHeader), sizeof(bone));
        CHECK_NEAR(bone.subtree_mass_kg, 0.6 * 0.5, 1e-4);          // 1 m2, double-sided factor 0.5
        CHECK_NEAR(bone.subtree_drag_area_m2, 0.5 * 0.471, 1e-4);
        CHECK_NEAR(bone.subtree_leaf_fraction, 1.0, 1e-6);
        const test::Vec cop = fx.host.scene(bone.subtree_cop_offset_m);
        CHECK_NEAR(cop.y, 0.5, 1e-4);
        CHECK_NEAR(cop.z, 1.5, 1e-4);
    });
    return test::done();
}
