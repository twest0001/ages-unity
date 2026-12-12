// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load, save is byte-identical; handles, queries, staleness and what
// happens next are the same after a swap; bad blobs leave the context empty.
#include <cstddef>

#include "test_geom.hpp"

namespace {

std::vector<ages_geom_closest> closest(Geom& g, ages_geom_spatial s, ages_result expect = AGES_OK)
{
    const std::vector<ages_geom_point_query> in = {{{2, 0.3f, 0.1f}, 0}, {{0, 3, 0}, 0}, {{-1, -1, -1}, 0}};
    std::vector<ages_geom_closest> out(in.size());
    ages_geom_query_batch b{};
    b.size = sizeof(b);
    b.version = AGES_GEOM_QUERY_BATCH_VERSION;
    b.kind = AGES_GEOM_QUERY_CLOSEST_POINT;
    b.spatial = s;
    b.input = cview_of(in);
    b.output = view_of(out);
    CHECK(g.api->query_range(g.ctx, &b, 0, 3, 0) == expect);
    return out;
}

struct World {
    ages_geom_mesh rich{}, box{}, empty{}, gone{};
    ages_geom_spatial fresh{}, stale{}, unbuilt{};
};

World make(Geom& g)
{
    ages_geom_config config{};
    config.size = sizeof(config);
    config.version = AGES_GEOM_CONFIG_VERSION;
    config.uv_origin = AGES_GEOM_UV_ORIGIN_TOP_LEFT;
    CHECK(g.api->config_set(g.ctx, &config) == AGES_OK);

    World w;
    w.rich = rich_mesh(g);
    w.gone = g.mesh(1);
    w.box = g.mesh(2);
    CHECK(g.primitive(w.box, AGES_GEOM_PRIM_BOX, {1, 2, 3}, 2, 2, 2) == AGES_OK);
    w.empty = g.mesh(3);
    CHECK(g.api->mesh_destroy(g.ctx, w.gone) == AGES_OK);  // leaves a free slot

    CHECK(g.api->spatial_create(g.ctx, w.rich, AGES_GEOM_SPATIAL_WINDING, &w.fresh) == AGES_OK);
    CHECK(g.api->spatial_create(g.ctx, w.box, 0, &w.stale) == AGES_OK);
    CHECK(g.api->spatial_create(g.ctx, w.empty, 0, &w.unbuilt) == AGES_OK);
    CHECK(g.api->spatial_build(g.ctx, w.fresh, nullptr) == AGES_OK);
    CHECK(g.api->spatial_build(g.ctx, w.stale, nullptr) == AGES_OK);
    CHECK(g.api->mesh_fill_triangles(g.ctx, w.box, AGES_GEOM_KEY_MATERIAL, 3) == AGES_OK);
    return w;
}

// Operations after the (possible) swap, and what they give.
struct After {
    uint64_t new_mesh = 0;
    uint64_t stamp = 0;
    Exported appended;
    std::vector<ages_geom_closest> near;
    std::vector<uint8_t> blob;
};

After carry_on(Geom& g, const World& w)
{
    After a;
    const ages_geom_mesh m = g.mesh(9);
    a.new_mesh = m.id;
    CHECK(g.api->mesh_copy(g.ctx, w.box, m) == AGES_OK);
    CHECK(g.api->mesh_append(g.ctx, m, w.rich, nullptr) == AGES_OK);
    CHECK(g.api->mesh_compact(g.ctx, m) == AGES_OK);
    a.stamp = g.info(m).change_stamp;
    a.appended = export_mesh(g, m, AGES_GEOM_EXPORT_SOURCE_IDS);
    a.near = closest(g, w.fresh);
    a.blob = save_state(g);
    return a;
}

}  // namespace

int main()
{
    std::vector<uint8_t> blob;
    World w;
    After expected;
    {
        Geom g;
        CHECK(g.desc->capabilities & AGES_CAP_STATE_SAVE);
        w = make(g);
        blob = save_state(g);
        CHECK(save_state(g) == blob);
        int64_t estimate = 0;
        CHECK(g.desc->query(g.ctx, "state_bytes_estimate", &estimate) == AGES_OK);
        CHECK(estimate > static_cast<int64_t>(blob.size()) / 2 && estimate < static_cast<int64_t>(blob.size()) * 2);
        expected = carry_on(g, w);
        CHECK(load_state(g, blob) == AGES_ERR_STATE);  // not empty
    }
    {
        Geom g;
        CHECK(load_state(g, blob) == AGES_OK);
        CHECK(save_state(g) == blob);
        ages_geom_mesh_entry entries[8];
        uint32_t count = 0;
        CHECK(g.api->mesh_list(g.ctx, entries, 8, &count) == AGES_OK && count == 3);
        CHECK(entries[0].mesh.id == w.rich.id && entries[0].user == 42);
        CHECK(g.info(w.box).user == 2 && g.info(w.empty).triangle_count == 0);
        closest(g, w.stale, AGES_ERR_STATE);
        closest(g, w.unbuilt, AGES_ERR_STATE);
        CHECK(g.api->mesh_destroy(g.ctx, w.rich) == AGES_ERR_STATE);  // still named by a spatial
        const After got = carry_on(g, w);
        CHECK(got.new_mesh == expected.new_mesh && got.stamp == expected.stamp);
        CHECK(got.appended == expected.appended);
        CHECK(std::memcmp(got.near.data(), expected.near.data(), got.near.size() * sizeof(got.near[0])) == 0);
        CHECK(got.blob == expected.blob);
    }
    {
        Geom g;
        g.host.quiet = true;
        std::vector<uint8_t> bad = blob;
        bad[bad.size() / 2] ^= 1;
        CHECK(load_state(g, bad) == AGES_ERR_CORRUPT_DATA);
        bad = blob;
        bad.resize(bad.size() - 8);
        CHECK(load_state(g, bad) == AGES_ERR_CORRUPT_DATA);
        uint32_t count = 7;
        CHECK(g.api->mesh_list(g.ctx, nullptr, 0, &count) == AGES_OK && count == 0);
        CHECK(load_state(g, blob) == AGES_OK);  // and is still usable
    }
    {
        // A hot swap between builds whose state formats differ is refused. The
        // loader refuses at preflight from the descriptor's schema range, before the
        // old build is touched (loader test, counter library); state_load refuses
        // too, and leaves the context empty and usable.
        Geom g;
        g.host.quiet = true;
        CHECK(g.desc->state_schema == AGES_GEOM_STATE_SCHEMA);
        CHECK(g.desc->state_schema_min == AGES_GEOM_STATE_SCHEMA);
        const size_t schema_at = offsetof(ages_state_header, schema);
        for (uint32_t schema : { AGES_GEOM_STATE_SCHEMA + 1u, AGES_GEOM_STATE_SCHEMA - 1u }) {
            std::vector<uint8_t> other = blob;  // the header is outside the CRC
            std::memcpy(other.data() + schema_at, &schema, sizeof schema);
            CHECK(load_state(g, other) == AGES_ERR_VERSION);
            uint32_t count = 7;
            CHECK(g.api->mesh_list(g.ctx, nullptr, 0, &count) == AGES_OK && count == 0);
        }
        CHECK(load_state(g, blob) == AGES_OK);
        CHECK(save_state(g) == blob);
    }
    std::printf("AGES-PASS geom state\n");
    return 0;
}
