// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 100k mutated state blobs with a good checksum: each is rejected, or loads as
// meshes that stay valid under use. A first argument overrides the count.
#include <cstdlib>

#include "test_geom.hpp"

namespace {

uint32_t crc(const uint8_t* p, size_t n)
{
    static uint32_t table[256];
    if (!table[1]) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
            table[i] = c;
        }
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void mutate(std::vector<uint8_t>& blob, Rng& rng)
{
    const uint32_t at = 48 + rng.below(static_cast<uint32_t>(blob.size()) - 52);
    int32_t value = 0;
    std::memcpy(&value, &blob[at & ~3u], 4);
    switch (rng.below(6)) {
    case 0: blob[at] = static_cast<uint8_t>(rng.next()); return;
    case 1: value = static_cast<int32_t>(static_cast<uint32_t>(value) + 1u); break;
    case 2: value = static_cast<int32_t>(static_cast<uint32_t>(value) - 1u); break;
    case 3: value = -1; break;
    case 4: value = static_cast<int32_t>(rng.below(64)); break;
    default: std::memcpy(&value, &blob[48 + (rng.below(static_cast<uint32_t>(blob.size()) - 52) & ~3u)], 4); break;
    }
    std::memcpy(&blob[at & ~3u], &value, 4);
}

// Whatever loaded must hold up under reading and editing.
void exercise(Geom& g)
{
    ages_geom_mesh_entry entries[8];
    uint32_t count = 0;
    CHECK(g.api->mesh_list(g.ctx, entries, 8, &count) == AGES_OK && count <= 8);
    for (uint32_t i = 0; i < count; ++i) {
        const ages_geom_mesh m = entries[i].mesh;
        g.info(m);
        const ages_geom_mesh_check report = g.inspect(m, AGES_GEOM_CHECK_SELF_INTERSECTIONS);
        CHECK(!(report.problems & AGES_GEOM_PROBLEM_INVALID));
        export_mesh(g, m, AGES_GEOM_EXPORT_BY_MATERIAL);
        const ages_geom_mesh copy = g.mesh();
        CHECK(g.api->mesh_copy(g.ctx, m, copy) == AGES_OK);
        CHECK(g.api->mesh_append(g.ctx, copy, m, nullptr) == AGES_OK);
        CHECK(g.api->mesh_compact(g.ctx, copy) == AGES_OK);
        CHECK(g.primitive(copy, AGES_GEOM_PRIM_PLANE, {1, 0, 1}) == AGES_OK);
        CHECK(g.api->mesh_destroy(g.ctx, copy) == AGES_OK);
    }
    save_state(g);
}

}  // namespace

int main(int argc, char** argv)
{
    const int iterations = argc > 1 ? std::atoi(argv[1]) : 100000;
    std::vector<uint8_t> base;
    {
        Geom g;
        const ages_geom_mesh a = rich_mesh(g, 3, 4);
        const ages_geom_mesh gone = g.mesh();
        const ages_geom_mesh b = g.mesh();
        CHECK(g.primitive(b, AGES_GEOM_PRIM_DISC, {1, 0, 0}, 12, 2) == AGES_OK);
        CHECK(g.api->mesh_destroy(g.ctx, gone) == AGES_OK);
        ages_geom_spatial s{};
        CHECK(g.api->spatial_create(g.ctx, a, AGES_GEOM_SPATIAL_WINDING, &s) == AGES_OK);
        CHECK(g.api->spatial_build(g.ctx, s, nullptr) == AGES_OK);
        base = save_state(g);
    }

    Rng rng(5);
    int accepted = 0;
    for (int i = 0; i < iterations; ++i) {
        std::vector<uint8_t> blob = base;
        for (uint32_t k = 1 + rng.below(3); k; --k) mutate(blob, rng);
        const uint32_t sum = crc(blob.data() + 48, blob.size() - 48);
        std::memcpy(&blob[40], &sum, 4);  // ages_state_header.crc32

        Geom g;
        g.host.quiet = true;
        if (load_state(g, blob) == AGES_OK) {
            ++accepted;
            exercise(g);
        }
    }
    CHECK(accepted > 0 && accepted < iterations);
    std::printf("AGES-PASS geom fuzz_state (%d of %d accepted)\n", accepted, iterations);
    return 0;
}
