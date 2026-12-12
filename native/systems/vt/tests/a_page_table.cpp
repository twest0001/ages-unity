// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Page map: replay the drained writes into a CPU copy of the page table and
// compare every texel of every mip with "the nearest mapped ancestor".
#include <map>
#include <vector>

#include "a_common.hpp"

namespace {

uint32_t g_random = 12345;
uint32_t random_below(uint32_t n)
{
    g_random = g_random * 1664525u + 1013904223u;
    return (g_random >> 8) % n;
}

struct Table {
    uint32_t width, height, max_level;
    std::vector<std::vector<uint32_t>> mips;
    uint32_t mip_width(uint32_t m) const { return width >> m ? width >> m : 1u; }
    uint32_t mip_height(uint32_t m) const { return height >> m ? height >> m : 1u; }
};

// A texel of mip m is written when its centre lies inside the quad.
void raster(Table& t, uint32_t m, const ages_vt_table_write& w)
{
    const uint64_t x0 = ages_vt_epic_compact_bits(w.vaddress), y0 = ages_vt_epic_compact_bits(w.vaddress >> 1);
    const uint64_t side = 1u << w.vlog_size;
    const uint32_t mw = t.mip_width(m), mh = t.mip_height(m);
    const uint32_t value = w.vlevel | (uint32_t(w.ptile & 0xff) << 4) | (uint32_t(w.ptile >> 8) << 12);
    for (uint32_t j = 0; j < mh; ++j) {
        const uint64_t cy = (2ull * j + 1) * t.height;       // 2 * centre * mh
        if (cy < 2 * y0 * mh || cy >= 2 * (y0 + side) * mh) continue;
        for (uint32_t i = 0; i < mw; ++i) {
            const uint64_t cx = (2ull * i + 1) * t.width;
            if (cx < 2 * x0 * mw || cx >= 2 * (x0 + side) * mw) continue;
            t.mips[m][j * mw + i] = value;
        }
    }
}

typedef std::map<uint64_t, uint32_t> Model;   // level << 32 | vaddress -> ptile

uint32_t expected(const Model& model, const Table& t, uint32_t m, uint32_t i, uint32_t j)
{
    const uint32_t x = uint32_t((2ull * i + 1) * t.width / (2ull * t.mip_width(m)));
    const uint32_t y = uint32_t((2ull * j + 1) * t.height / (2ull * t.mip_height(m)));
    for (uint32_t l = m; l <= t.max_level; ++l) {
        const uint32_t address = ages_vt_epic_morton((x >> l) << l, (y >> l) << l);
        const auto it = model.find((uint64_t(l) << 32) | address);
        if (it != model.end())
            return l | ((it->second & 0xff) << 4) | ((it->second >> 8) << 12);
    }
    return 0;
}

void run(uint32_t width, uint32_t height, uint32_t max_level, uint32_t operations)
{
    const ages_host_api host = a_test::host();
    ages_vt_epic_map* map = nullptr;
    CHECK(ages_vt_epic_map_create(&host, width, height, max_level, &map) == AGES_OK);

    Table table = { width, height, max_level, {} };
    table.mips.resize(max_level + 1);
    for (uint32_t m = 0; m <= max_level; ++m)
        table.mips[m].assign(size_t(table.mip_width(m)) * table.mip_height(m), 0xDEADBEEFu);

    Model model;
    std::vector<ages_vt_table_write> writes(4096);
    for (uint32_t op = 0; op < operations; ++op) {
        const uint32_t level = random_below(max_level + 1);
        const uint32_t span = 1u << level;
        const uint32_t x = random_below((width + span - 1) >> level), y = random_below((height + span - 1) >> level);
        const uint32_t address = ages_vt_epic_morton(x << level, y << level);
        const uint64_t key = (uint64_t(level) << 32) | address;
        if (random_below(3) == 0) {
            ages_vt_epic_map_clear(map, address, level);
            model.erase(key);
        } else {
            const uint32_t ptile = (1 + random_below(31)) | (random_below(32) << 8);
            CHECK(ages_vt_epic_map_set(map, address, level, ptile) == AGES_OK);
            model[key] = ptile;
        }
        if (op % 97 == 0)
            ages_vt_epic_map_mark_all(map);
        // Several operations may be pending at once; check when all is drained.
        if (random_below(4) != 0 && op + 1 != operations)
            continue;
        int more = 1;
        for (int guard = 0; more && guard < 100000; ++guard) {
            const uint32_t capacity = guard % 3 == 0 ? 1 + random_below(16) : 4096;
            uint32_t counts[AGES_VT_MAX_LEVELS];
            const uint32_t n = ages_vt_epic_map_drain(map, writes.data(), capacity, counts, &more);
            CHECK(n <= capacity);
            uint32_t at = 0;
            for (uint32_t m = 0; m < AGES_VT_MAX_LEVELS; ++m)
                for (uint32_t i = 0; i < counts[m]; ++i, ++at)
                    raster(table, m, writes[at]);
            CHECK(at == n);
        }
        CHECK(!more);
        for (uint32_t m = 0; m <= max_level; ++m)
            for (uint32_t j = 0; j < table.mip_height(m); ++j)
                for (uint32_t i = 0; i < table.mip_width(m); ++i)
                    CHECK(table.mips[m][j * table.mip_width(m) + i] == expected(model, table, m, i, j));
        if (a_test::g_failures)
            break;
    }
    ages_vt_epic_map_destroy(map);
}

}  // namespace

int main()
{
    run(32, 32, 5, 4000);
    run(64, 16, 6, 3000);
    run(8, 32, 5, 3000);
    run(32, 32, 2, 3000);   // several root pages (low mips removed)
    run(1, 1, 0, 100);
    return a_test::done("a_page_table");
}
