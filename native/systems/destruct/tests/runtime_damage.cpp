// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Continuous damage and cracks on a bar of pieces: hit points (COOK_ACCUMULATE)
// add up over hits, STRAIN_ACCUMULATE adds a load over steps, object_node_damage
// reads the sum, crack_ratio cracks a piece once (event, bitmask, drawn apart)
// before it breaks, RELEASE_CRACK cracks on request, and the sums survive a state
// round trip. Then convex parts: a concave leaf (a U) cooks into convex parts that
// leave its notch empty and collides with one shape per part; a convex cook has
// no parts section.
#include <math.h>

#include "destruct_test.hpp"

using namespace test;

namespace {

// bar_asset with its settings changed, the checksums redone.
std::vector<uint8_t> bar_with(uint32_t pieces, uint32_t flags, float crack_ratio)
{
    std::vector<uint8_t> blob = bar_asset(pieces);
    ages_destruct_asset_header h;
    memcpy(&h, blob.data(), sizeof(h));
    ages_destruct_cook_desc s;
    memcpy(&s, blob.data() + h.settings_offset, sizeof(s));
    s.flags |= flags;
    s.crack_ratio = crack_ratio;
    memcpy(blob.data() + h.settings_offset, &s, sizeof(s));
    const uint8_t* body = blob.data() + sizeof(h);
    const uint64_t body_size = h.total_size - sizeof(h);
    h.crc32 = ages::crc32(body, body_size);
    h.content_hash = 14695981039346656037ull;
    for (uint64_t i = 0; i < body_size; ++i) h.content_hash = (h.content_hash ^ body[i]) * 1099511628211ull;
    memcpy(blob.data(), &h, sizeof(h));
    return blob;
}

std::vector<ages_destruct_event> events(Fixture& f)
{
    std::vector<ages_destruct_event> all;
    ages_destruct_event buffer[64];
    uint32_t count = 0, remaining = 0;
    do {
        CHECK(f.api->events_drain(f.ctx, f.world, buffer, 64, &count, &remaining) == AGES_OK);
        all.insert(all.end(), buffer, buffer + count);
    } while (remaining);
    return all;
}

uint32_t count_kind(const std::vector<ages_destruct_event>& e, int32_t kind)
{
    uint32_t n = 0;
    for (const auto& x : e) n += x.kind == kind;
    return n;
}

std::vector<float> damage(Fixture& f, ages_destruct_object o)
{
    uint32_t count = 0;
    CHECK(f.api->object_node_damage(f.ctx, f.world, o, nullptr, 0, &count) == AGES_ERR_BUFFER_TOO_SMALL);
    std::vector<float> d(count);
    CHECK(f.api->object_node_damage(f.ctx, f.world, o, d.data(), count, &count) == AGES_OK);
    return d;
}

uint32_t released(Fixture& f, ages_destruct_object o)
{
    ages_destruct_object_info info = {};
    info.size = sizeof(info);
    info.version = AGES_DESTRUCT_OBJECT_INFO_VERSION;
    CHECK(f.api->object_info(f.ctx, f.world, o, &info) == AGES_OK);
    return info.released_count;
}

uint32_t cracked_bits(Fixture& f, ages_destruct_object o)
{
    uint32_t word = 0, count = 0;
    CHECK(f.api->object_node_bits(f.ctx, f.world, o, AGES_DESTRUCT_BITS_CRACKED, &word, 1, &count) == AGES_OK && count == 1);
    return word;
}

void hit_points()
{
    Fixture f;
    const auto blob = bar_with(10, AGES_DESTRUCT_COOK_ACCUMULATE, 0.0f);
    CHECK(f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object o = f.spawn(1);
    const ages_destruct_body body = f.ops()[0].body;
    // Threshold 100: two hits of 40 hold, the third breaks piece 4 (node 5).
    for (int i = 0; i < 2; ++i) {
        f.hit(body, 4, 40.0f);
        f.step();
    }
    CHECK(f.ops().empty() && released(f, o) == 0);
    auto d = damage(f, o);
    CHECK(d.size() == 11 && fabs(d[5] - 0.8f) < 1e-5f && d[4] == 0.0f);

    // Save with the sum, load, and the next hit breaks the copy too.
    std::vector<uint8_t> state;
    ages_writer w = {&state, write_vector};
    CHECK(f.desc->state_save(f.ctx, &w) == AGES_OK);
    Fixture g;
    CHECK(g.api->asset_register(g.ctx, 1, blob.data(), blob.size()) == AGES_OK);
    CHECK(g.desc->state_load(g.ctx, state.data(), state.size()) == AGES_OK);
    std::vector<uint8_t> again;
    w.user = &again;
    CHECK(g.desc->state_save(g.ctx, &w) == AGES_OK);
    CHECK(again == state);

    f.hit(body, 4, 40.0f);
    f.step();
    CHECK(released(f, o) == 1);
    d = damage(f, o);
    CHECK(d[5] == 1.0f);
}

void load_over_time()
{
    Fixture f;
    const auto blob = bar_asset(10);              // no hit points: plain hits do not add up
    CHECK(f.api->asset_register(f.ctx, 2, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object o = f.spawn(2);
    const ages_destruct_body body = f.ops()[0].body;
    for (int i = 0; i < 3; ++i) {
        f.hit(body, 4, 60.0f);
        f.step();
    }
    CHECK(released(f, o) == 0 && damage(f, o)[5] == 0.0f);

    // A wind load of 30 per step on piece 2 (node 3): breaks on the fourth step.
    ages_destruct_strain s = {};
    s.object = o;
    s.node = 3;
    s.flags = AGES_DESTRUCT_STRAIN_ACCUMULATE;
    s.strain = 30.0f;
    for (int i = 0; i < 3; ++i) {
        CHECK(f.api->strain_apply(f.ctx, f.world, &s, 1) == AGES_OK);
        f.step();
    }
    CHECK(released(f, o) == 0 && fabs(damage(f, o)[3] - 0.9f) < 1e-5f);
    CHECK(f.api->strain_apply(f.ctx, f.world, &s, 1) == AGES_OK);
    f.step();
    CHECK(released(f, o) == 1);
    s.flags = 2;                                  // unknown flag
    CHECK(f.api->strain_apply(f.ctx, f.world, &s, 1) == AGES_ERR_INVALID_ARG);
}

void cracks()
{
    Fixture f;
    const auto blob = bar_with(10, 0, 0.5f);
    CHECK(f.api->asset_register(f.ctx, 3, blob.data(), blob.size()) == AGES_OK);
    f.make_world();
    const ages_destruct_object o = f.spawn(3);
    const ages_destruct_body body = f.ops()[0].body;

    ages_transform before[11], after[11];
    const uint32_t first = 0;
    ages_destruct_pieces_batch batch = {};
    batch.world = f.world;
    batch.objects = {&o, 1, sizeof(o), 0};
    batch.first_slot = {&first, 1, sizeof(first), 0};
    batch.out = {before, 11, sizeof(ages_transform), 0};
    CHECK(f.api->pieces_write_range(f.ctx, &batch, 0, 1) == AGES_OK);

    f.hit(body, 4, 40.0f);                        // under half the threshold: nothing
    f.step();
    CHECK(count_kind(events(f), AGES_DESTRUCT_EVENT_CRACKED) == 0 && cracked_bits(f, o) == 0);
    f.hit(body, 4, 60.0f);                        // half or more: cracks, holds
    f.step();
    auto e = events(f);
    CHECK(count_kind(e, AGES_DESTRUCT_EVENT_CRACKED) == 1 && e[0].node == 5 && e[0].flags == 0);
    CHECK(cracked_bits(f, o) == (1u << 5) && released(f, o) == 0 && f.ops().empty());
    f.hit(body, 4, 70.0f);                        // cracks once only
    f.step();
    CHECK(count_kind(events(f), AGES_DESTRUCT_EVENT_CRACKED) == 0);

    // Drawn a little apart from the bar's centre (x 5), the rest unmoved.
    batch.out = {after, 11, sizeof(ages_transform), 0};
    CHECK(f.api->pieces_write_range(f.ctx, &batch, 0, 1) == AGES_OK);
    CHECK(after[5].pos.x < before[5].pos.x && before[5].pos.x - after[5].pos.x < 0.1f);
    CHECK(after[4].pos.x == before[4].pos.x && after[6].pos.x == before[6].pos.x);

    // Forced cracks: marked, FORCED, no release; a released node cannot crack.
    const uint32_t nodes[] = {2, 5};
    ages_destruct_release_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_RELEASE_DESC_VERSION;
    d.object = o;
    d.nodes = {nodes, 2, sizeof(uint32_t), 0};
    d.flags = AGES_DESTRUCT_RELEASE_CRACK;
    CHECK(f.api->object_release(f.ctx, f.world, &d) == AGES_OK);
    e = events(f);
    CHECK(e.size() == 1 && e[0].kind == AGES_DESTRUCT_EVENT_CRACKED && e[0].node == 2 &&
          e[0].flags == AGES_DESTRUCT_EVENT_FORCED);
    CHECK(cracked_bits(f, o) == ((1u << 5) | (1u << 2)) && released(f, o) == 0);
    d.flags = 4;
    CHECK(f.api->object_release(f.ctx, f.world, &d) == AGES_ERR_INVALID_ARG);

    // Crack state survives a round trip.
    std::vector<uint8_t> state;
    ages_writer w = {&state, write_vector};
    CHECK(f.desc->state_save(f.ctx, &w) == AGES_OK);
    Fixture g;
    CHECK(g.api->asset_register(g.ctx, 3, blob.data(), blob.size()) == AGES_OK);
    CHECK(g.desc->state_load(g.ctx, state.data(), state.size()) == AGES_OK);
    std::vector<uint8_t> again;
    w.user = &again;
    CHECK(g.desc->state_save(g.ctx, &w) == AGES_OK);
    CHECK(again == state);

    // Cracks are off by default.
    ages_destruct_cook_desc c = {};
    CHECK(f.api->default_cook(f.ctx, &c) == AGES_OK);
    CHECK(c.crack_ratio == 0.0f);
}

// A closed surface around unit cells (as fracture_concave.cpp).
struct Cells {
    std::vector<ages_vec3> positions;
    std::vector<uint32_t> indices;
    void quad(ages_vec3 a, ages_vec3 b, ages_vec3 c, ages_vec3 d)
    {
        const uint32_t base = uint32_t(positions.size());
        positions.insert(positions.end(), {a, b, c, d});
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    // A U in z 0..1: the base y 0..1, x 0..3; arms x 0..1 and 2..3, y 1..3.
    Cells()
    {
        bool filled[3][3] = {};
        for (int x = 0; x < 3; ++x) filled[x][0] = true;
        filled[0][1] = filled[0][2] = filled[2][1] = filled[2][2] = true;
        const auto at = [&](int x, int y) { return x >= 0 && y >= 0 && x < 3 && y < 3 && filled[x][y]; };
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x) {
                if (!at(x, y)) continue;
                const float X = float(x), Y = float(y);
                if (!at(x + 1, y)) quad({X + 1, Y, 0}, {X + 1, Y + 1, 0}, {X + 1, Y + 1, 1}, {X + 1, Y, 1});
                if (!at(x - 1, y)) quad({X, Y, 0}, {X, Y, 1}, {X, Y + 1, 1}, {X, Y + 1, 0});
                if (!at(x, y + 1)) quad({X, Y + 1, 0}, {X, Y + 1, 1}, {X + 1, Y + 1, 1}, {X + 1, Y + 1, 0});
                if (!at(x, y - 1)) quad({X, Y, 0}, {X + 1, Y, 0}, {X + 1, Y, 1}, {X, Y, 1});
                quad({X, Y, 1}, {X + 1, Y, 1}, {X + 1, Y + 1, 1}, {X, Y + 1, 1});
                quad({X, Y, 0}, {X, Y + 1, 0}, {X + 1, Y + 1, 0}, {X + 1, Y, 0});
            }
    }
    ages_destruct_mesh_desc desc() const
    {
        ages_destruct_mesh_desc m = {};
        m.size = sizeof(m);
        m.version = AGES_DESTRUCT_MESH_DESC_VERSION;
        m.positions = {positions.data(), positions.size(), sizeof(ages_vec3), 0};
        m.indices = {indices.data(), indices.size(), sizeof(uint32_t), 0};
        return m;
    }
};

std::vector<uint8_t> cook_mesh(Fixture& f, const ages_destruct_mesh_desc& m)
{
    ages_destruct_builder b = {};
    CHECK(f.api->builder_create(f.ctx, &m, &b) == AGES_OK);
    ages_destruct_cook_desc c = {};
    CHECK(f.api->default_cook(f.ctx, &c) == AGES_OK);
    std::vector<uint8_t> blob;
    ages_writer w = {&blob, write_vector};
    CHECK(f.api->builder_cook(f.ctx, b, &c, &w) == AGES_OK);
    c.crack_ratio = 1.0f;
    std::vector<uint8_t> refused;
    w.user = &refused;
    CHECK(f.api->builder_cook(f.ctx, b, &c, &w) == AGES_ERR_INVALID_ARG);
    CHECK(f.api->builder_destroy(f.ctx, b) == AGES_OK);
    return blob;
}

void convex_parts()
{
    Fixture f;
    const Cells u;
    const auto blob = cook_mesh(f, u.desc());
    ages_destruct_asset_header h;
    memcpy(&h, blob.data(), sizeof(h));
    CHECK(h.flags == AGES_DESTRUCT_ASSET_HAS_PARTS);
    CHECK(f.api->asset_register(f.ctx, 4, blob.data(), blob.size()) == AGES_OK);
    ages_destruct_node root = {};
    uint32_t count = 0;
    CHECK(f.api->asset_nodes(f.ctx, 4, &root, 1, &count) == AGES_OK && count == 1);
    CHECK((root.flags & AGES_DESTRUCT_NODE_LEAF) && (root.flags & AGES_DESTRUCT_NODE_CONCAVE));
    const uint32_t parts = root.hull_part_count;
    CHECK(parts >= 2 && parts <= AGES_DESTRUCT_MAX_HULL_PARTS);
    uint32_t total = 0;
    for (uint32_t p = 0; p < parts; ++p) {
        ages_vec3 points[AGES_DESTRUCT_MAX_HULL_POINTS];
        CHECK(f.api->asset_hull_part(f.ctx, 4, 0, p, points, AGES_DESTRUCT_MAX_HULL_POINTS, &count) == AGES_OK);
        CHECK(count >= 4);
        total += count;
        // The notch (x 1..2, y 1..3) stays empty: its centre is outside every part's box.
        ages_vec3 lo = points[0], hi = points[0];
        for (uint32_t i = 0; i < count; ++i) {
            lo = {fminf(lo.x, points[i].x), fminf(lo.y, points[i].y), fminf(lo.z, points[i].z)};
            hi = {fmaxf(hi.x, points[i].x), fmaxf(hi.y, points[i].y), fmaxf(hi.z, points[i].z)};
        }
        const ages_vec3 c = {1.5f - root.rest.pos.x, 2.0f - root.rest.pos.y, 0.5f - root.rest.pos.z};
        const bool inside = c.x > lo.x + 1e-3f && c.x < hi.x - 1e-3f && c.y > lo.y + 1e-3f && c.y < hi.y - 1e-3f;
        CHECK(!inside);
    }
    CHECK(total == root.hull_point_count);
    ages_vec3 none[4];
    CHECK(f.api->asset_hull_part(f.ctx, 4, 0, parts, none, 4, &count) == AGES_ERR_INVALID_ARG);

    // One shape per part, each naming its part.
    f.make_world();
    const ages_destruct_object o = f.spawn(4);
    const auto ops = f.ops();
    CHECK(ops.size() == 1 && ops[0].shape_count == parts);
    std::vector<ages_destruct_body_shape> shapes(parts);
    CHECK(f.api->body_shapes(f.ctx, f.world, ops[0].body, shapes.data(), parts, &count) == AGES_OK);
    for (uint32_t p = 0; p < parts; ++p) CHECK(shapes[p].node == 0 && (shapes[p].flags & AGES_DESTRUCT_SHAPE_PART_HULL) && AGES_DESTRUCT_SHAPE_PART(shapes[p].flags) == p);
    CHECK(f.api->object_destroy(f.ctx, f.world, o) == AGES_OK);
    f.ops();

    // A convex source: no parts, no section, hull_part_count 0; part 0 is the hull.
    Cells cube;
    cube.positions.clear();
    cube.indices.clear();
    cube.quad({1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1});
    cube.quad({0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0});
    cube.quad({0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0});
    cube.quad({0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1});
    cube.quad({0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1});
    cube.quad({0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0});
    const auto plain = cook_mesh(f, cube.desc());
    memcpy(&h, plain.data(), sizeof(h));
    CHECK(h.flags == 0 && h.total_size == ((h.hull_offset + h.hull_point_count * sizeof(ages_vec3) + 7) & ~7ull));
    CHECK(f.api->asset_register(f.ctx, 5, plain.data(), plain.size()) == AGES_OK);
    CHECK(f.api->asset_nodes(f.ctx, 5, &root, 1, &count) == AGES_OK && root.hull_part_count == 0);
    ages_vec3 points[AGES_DESTRUCT_MAX_HULL_POINTS];
    CHECK(f.api->asset_hull_part(f.ctx, 5, 0, 0, points, AGES_DESTRUCT_MAX_HULL_POINTS, &count) == AGES_OK &&
          count == root.hull_point_count);
    CHECK(f.api->asset_hull_part(f.ctx, 5, 0, 1, points, AGES_DESTRUCT_MAX_HULL_POINTS, &count) == AGES_ERR_INVALID_ARG);

    // A parts flag with no parts, and a part count that does not add up, are corrupt.
    std::vector<uint8_t> bad = plain;
    ages_destruct_asset_header bh;
    memcpy(&bh, bad.data(), sizeof(bh));
    bh.flags = AGES_DESTRUCT_ASSET_HAS_PARTS;
    memcpy(bad.data(), &bh, sizeof(bh));
    CHECK(f.api->asset_register(f.ctx, 6, bad.data(), bad.size()) == AGES_ERR_CORRUPT_DATA);
}

} // namespace

int main()
{
    hit_points();
    load_over_time();
    cracks();
    convex_parts();
    return finish("runtime_damage");
}
