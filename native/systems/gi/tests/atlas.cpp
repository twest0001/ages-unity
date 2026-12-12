// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The surface-cache page allocator: random sizes never overlap, and freeing
// everything gives every page back.
#include "gi_test.hpp"

#include "epic/src/gi_surface_cache.hpp"

int main()
{
    struct Rect {
        uint32_t x, y, w, h;
    };
    test::section("gi.atlas_random", [&] {
        ages::gi::SurfaceCacheAllocator atlas;
        const ages::Host host(test::host());
        CHECK(atlas.init(host, 1024, 512));
        test::Random rng(7);
        std::vector<Rect> live;
        uint64_t texels = 0;
        for (int step = 0; step < 20000; ++step) {
            if (live.empty() || rng.below(100) < 55) {
                Rect r = {0, 0, 8u << rng.below(7), 8u << rng.below(7)};
                if (!atlas.alloc(r.w, r.h, &r.x, &r.y)) continue;
                CHECK(r.x + r.w <= 1024 && r.y + r.h <= 512);
                for (const Rect& o : live)
                    CHECK(!(r.x < o.x + o.w && o.x < r.x + r.w && r.y < o.y + o.h && o.y < r.y + r.h));
                live.push_back(r);
                texels += uint64_t(r.w) * r.h;
            } else {
                const uint32_t at = rng.below(uint32_t(live.size()));
                const Rect r = live[at];
                atlas.free(r.x, r.y, r.w, r.h);
                texels -= uint64_t(r.w) * r.h;
                live[at] = live.back();
                live.pop_back();
            }
            CHECK(atlas.used_texels() == texels);
        }
        for (const Rect& r : live) atlas.free(r.x, r.y, r.w, r.h);
        CHECK(atlas.used_texels() == 0);
        CHECK(atlas.free_pages() == 8 * 4);
        uint32_t x = 0, y = 0;
        CHECK(atlas.alloc(1024, 512, &x, &y) && x == 0 && y == 0);
        CHECK(!atlas.alloc(8, 8, &x, &y));
        CHECK(!atlas.alloc(12, 8, &x, &y));
    });
    test::section("gi.atlas_leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
