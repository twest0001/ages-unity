// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A closed rod of known radius and length bakes to the mass and centre of a
// solid, and its two-bone chain and path lengths are those of the skeleton.
#include "wind_test.hpp"

namespace {

constexpr int kSides = 64;
const double kPi = 3.14159265358979323846;
const double kRadius = 0.1, kLength = 2.0, kDensity = 700.0;

}  // namespace

int main()
{
    test::section("solid rod", [] {
        const test::SpaceKind kinds[3] = {test::kZUpCm, test::kYUpLeft, test::kYUpRight};
        for (test::SpaceKind kind : kinds) {
            test::Fixture fx(kind, 8, false);
            std::vector<ages_vec3> positions;
            std::vector<uint32_t> indices;
            for (int end = 0; end < 2; ++end)
                for (int i = 0; i < kSides; ++i) {
                    const double a = 2 * kPi * i / kSides;
                    positions.push_back(fx.host.point({kRadius * cos(a), kRadius * sin(a), kLength * end}));
                }
            positions.push_back(fx.host.point({0, 0, 0}));
            positions.push_back(fx.host.point({0, 0, kLength}));
            const uint32_t bottom = 2 * kSides, top = bottom + 1;
            for (uint32_t i = 0; i < uint32_t(kSides); ++i) {
                const uint32_t j = (i + 1) % kSides;
                const uint32_t tris[12] = {i, j, kSides + j, i, kSides + j, kSides + i,
                                           bottom, j, i, top, kSides + i, kSides + j};
                indices.insert(indices.end(), tris, tris + 12);
            }
            std::vector<uint16_t> bone_of(positions.size(), 0);
            const int32_t parent[2] = {-1, 0};
            const uint32_t group[2] = {0, 0};
            const ages_transform bind[2] = {fx.at({0, 0, 0}), fx.at({0, 0, kLength})};

            ages_wind_bake_input in = {};
            in.size = sizeof(in);
            in.version = AGES_WIND_STRUCT_VERSION;
            REQUIRE_OK(fx.api->default_bake_input(fx.ctx, &in));
            in.positions = positions.data();
            in.indices = indices.data();
            in.vertex_bone = bone_of.data();
            in.bone_parent = parent;
            in.bone_bind = bind;
            in.bone_group = group;
            in.vertex_count = uint32_t(positions.size());
            in.index_count = uint32_t(indices.size());
            in.bone_count = 2;
            in.group_count = 1;
            std::vector<uint8_t> blob;
            const ages_writer writer = {&blob, test::vector_write};
            REQUIRE_OK(fx.api->bake_skeleton(fx.ctx, &in, &writer));

            ages::wind::AssetBone root, tip;
            memcpy(&root, blob.data() + sizeof(ages::wind::AssetHeader), sizeof(root));
            memcpy(&tip, blob.data() + sizeof(ages::wind::AssetHeader) + sizeof(root), sizeof(tip));
            // The polygonal prism is a little smaller than the cylinder.
            const double solid = kDensity * 0.5 * kSides * kRadius * kRadius * sin(2 * kPi / kSides) * kLength;
            const double tip_mass = tip.subtree_mass_kg;
            CHECK_NEAR(root.subtree_mass_kg - tip_mass, solid, 0.02 * solid);
            const double com = test::Vec(fx.host.scene(root.subtree_com_offset_m)).z;
            const double expected = (solid * kLength / 2 + tip_mass * kLength) / (solid + tip_mass);
            CHECK_NEAR(com, expected, 0.02 * expected);
            CHECK_NEAR(root.chain_length_m, kLength, 1e-3);
            CHECK_NEAR(root.chain_ratio, 0.0, 1e-6);
            CHECK_NEAR(tip.chain_ratio, 1.0, 1e-6);
            CHECK_NEAR(tip.height_ratio, 1.0, 1e-3);
            CHECK_NEAR(root.longest_path_m, tip.longest_path_m, 1e-3);

            REQUIRE_OK(fx.api->asset_register(fx.ctx, 9, blob.data(), blob.size()));
            std::vector<uint8_t> again;
            const ages_writer second = {&again, test::vector_write};
            REQUIRE_OK(fx.api->bake_skeleton(fx.ctx, &in, &second));
            CHECK(again == blob);
            indices[0] = 100000;
            CHECK(fx.api->bake_skeleton(fx.ctx, &in, &second) == AGES_ERR_INVALID_ARG);
        }
    });
    return test::done();
}
