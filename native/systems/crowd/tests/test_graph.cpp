// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooking: determinism, lane counts and lengths, links, corrupt blobs.
#include "crowd_test_util.hpp"

using namespace crowdtest;

int main()
{
    {
        Lib lib;
        const std::vector<Street> street = { { { 0, 0, 0 }, { 0, 0, 30 } } };
        const Bytes blob = lib.cook(street);
        CHECK(blob == lib.cook(street));
        CHECK(lib.api->graph_register(lib.ctx, 1, blob.data(), blob.size()) == AGES_OK);
        CHECK(lib.api->graph_register(lib.ctx, 1, blob.data(), blob.size()) == AGES_ERR_STATE);

        ages_crowd_graph_info info = {};
        info.size = sizeof info;
        info.version = AGES_CROWD_GRAPH_INFO_VERSION;
        CHECK(lib.api->graph_info(lib.ctx, 1, &info) == AGES_OK);
        CHECK(info.zone_count == 1 && info.lane_count == 2 && info.point_count >= 4);

        for (uint32_t lane = 0; lane < 2; ++lane) {
            ages_crowd_lane_info li;
            CHECK(lib.api->lane_info(lib.ctx, 1, lane, &li) == AGES_OK);
            CHECK(fabsf(li.length - 30.0f) < 0.01f && li.width == 1.5f && li.tags == 1);
            ages_crowd_link links[8];
            uint32_t n = 0;
            CHECK(lib.api->lane_links(lib.ctx, 1, lane, links, 8, &n) == AGES_OK);
            bool adjacent = false;
            for (uint32_t i = 0; i < n; ++i)
                if (links[i].type == AGES_CROWD_LINK_ADJACENT) {
                    adjacent = true;
                    CHECK(links[i].lane == 1 - lane && (links[i].flags & AGES_CROWD_LINK_OPPOSITE) != 0);
                }
            CHECK(adjacent);
        }
        CHECK(lib.api->graph_unregister(lib.ctx, 1) == AGES_OK);

        // Every truncation and every flipped byte is refused or loads cleanly.
        for (size_t cut = 0; cut < blob.size(); cut += 7)
            CHECK(lib.api->graph_register(lib.ctx, 2, blob.data(), cut) != AGES_OK);
        for (size_t at = 0; at < blob.size(); at += 3) {
            Bytes bad = blob;
            bad[at] ^= 0x40;
            if (lib.api->graph_register(lib.ctx, 2, bad.data(), bad.size()) == AGES_OK)
                CHECK(lib.api->graph_unregister(lib.ctx, 2) == AGES_OK);
        }
    }
    CHECK(g_live == 0);
    printf("AGES-PASS crowd graph\n");
    return 0;
}
