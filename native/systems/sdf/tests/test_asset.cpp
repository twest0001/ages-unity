// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The asset blob is untrusted input.
#include "sdf_test.hpp"

using namespace test;

int main()
{
    section("register, info, truncate", [] {
        Plugin p;
        const std::vector<uint8_t> blob = bake(p, box(0.5f));
        const ages_sdf_scene s = scene(p);
        add_mesh(p, s, blob);
        for (size_t n : {size_t(1), size_t(63), size_t(64), size_t(255), blob.size() - 8, blob.size() - 1}) {
            const ages_cview view = {blob.data(), n, 1, 0};
            CHECK(p.api->mesh_register(p.ctx, {1}, &view) != AGES_OK);
            ages_sdf_mesh_info info = {};
            info.size = sizeof(info);
            CHECK(p.api->mesh_info(p.ctx, {1}, &info) == AGES_ERR_INVALID_HANDLE);
        }
    });

    section("fuzz: mutated blobs never crash", [] {
        Plugin p;
        const std::vector<uint8_t> blob = bake(p, box(0.5f));
        const ages_sdf_scene s = scene(p);
        uint32_t seed = 1;
        const auto next = [&] { return seed = seed * 1664525u + 1013904223u; };
        for (int round = 0; round < 10000; ++round) {
            std::vector<uint8_t> bad = blob;
            // Mostly the header and mip records, where the offsets are.
            const size_t span = (round & 1) ? bad.size() : size_t(256);
            for (int k = 0; k < 1 + int(next() % 4); ++k) bad[next() % span] ^= uint8_t(next() >> 8);
            if (round % 4) {  // repair the checksum, to reach the structural checks
                const uint32_t crc = ages::crc32(bad.data() + 64, bad.size() - 64);
                memcpy(bad.data() + 16, &crc, 4);
            }
            const ages_cview view = {bad.data(), bad.size(), 1, 0};
            const ages_sdf_mesh mesh = {uint64_t(round) + 1u};
            if (p.api->mesh_register(p.ctx, mesh, &view) != AGES_OK) continue;
            const ages_sdf_instance i = add_instance(p, s, instance_desc(mesh, {0, 0, 0}));
            distance(p, s, {0.3f, 0.55f, -0.2f});
            CHECK(p.api->instances_destroy(p.ctx, s, &i, 1) == AGES_OK);
            CHECK(p.api->mesh_release(p.ctx, mesh) == AGES_OK);
        }
    });
    return done();
}
