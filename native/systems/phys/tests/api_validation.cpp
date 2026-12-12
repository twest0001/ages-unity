// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad handles, NaNs, oversized counts, wrong struct sizes and corrupt blobs are
// refused with the documented errors and never crash.
#include <stddef.h>

#include "solver_scene.hpp"

using namespace test;

static void bad_inputs()
{
    Phys p(space_unity());
    const float nan = NAN, inf = INFINITY;

    ages_phys_world_desc wd = {};
    wd.size = sizeof(wd);
    wd.version = AGES_PHYS_WORLD_DESC_VERSION;
    wd.collision_cull_distance = -1;
    ages_phys_world w = {};
    CHECK(p.api->world_create(nullptr, &wd, &w) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->world_create(p.ctx, nullptr, &w) == AGES_ERR_INVALID_ARG);
    ages_phys_world_desc bad = wd;
    bad.size = 4;
    CHECK(p.api->world_create(p.ctx, &bad, &w) == AGES_ERR_INVALID_ARG);
    bad = wd;
    bad.version = 99;
    CHECK(p.api->world_create(p.ctx, &bad, &w) == AGES_ERR_VERSION);
    bad = wd;
    bad.flags = 0x1000;
    CHECK(p.api->world_create(p.ctx, &bad, &w) == AGES_ERR_INVALID_ARG);
    bad = wd;
    bad.gravity.x = nan;
    CHECK(p.api->world_create(p.ctx, &bad, &w) == AGES_ERR_INVALID_ARG);
    bad = wd;
    bad.position_iterations = 100000;
    CHECK(p.api->world_create(p.ctx, &bad, &w) == AGES_ERR_INVALID_ARG);
    CHECK_OK(p.api->world_create(p.ctx, &wd, &w));

    const ages_phys_world gone = {w.id + (1ull << 32)};
    ages_phys_step_desc step = {sizeof(step), AGES_PHYS_STEP_DESC_VERSION, 1.0f / 60, 1, 0, 0};
    CHECK(p.api->world_step(p.ctx, gone, &step) == AGES_ERR_INVALID_HANDLE);
    CHECK(p.api->world_destroy(p.ctx, gone) == AGES_ERR_INVALID_HANDLE);
    const float bad_dt[] = {0, -1, nan, inf};
    for (float dt : bad_dt) {
        ages_phys_step_desc s = step;
        s.dt = dt;
        CHECK(p.api->world_step(p.ctx, w, &s) == AGES_ERR_INVALID_ARG);
    }
    ages_phys_step_desc s = step;
    s.substeps = 1000000;
    CHECK(p.api->world_step(p.ctx, w, &s) == AGES_ERR_INVALID_ARG);

    const ages_phys_shape_desc ball = p.sphere(0.5f);
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, v3(0, 1, 0), &ball, 1);
    ages_phys_body b = {};
    auto create = [&](const ages_phys_body_desc& desc) { return p.api->bodies_create(p.ctx, w, &desc, 1, &b); };
    ages_phys_body_desc e = d;
    e.transform.pos.y = nan;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    e = d;
    e.transform.rot = ages_quat{0, 0, 0, 0};
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    e = d;
    e.linear_velocity.x = inf;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    e = d;
    e.size = 8;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    e = d;
    e.type = 9;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    e = d;
    e.shape_count = 1u << 30;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    e = d;
    e.shapes = nullptr;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);

    ages_phys_shape_desc shape = ball;
    e = d;
    e.shapes = &shape;
    shape.radius = -1;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    shape.radius = nan;
    CHECK(create(e) == AGES_ERR_INVALID_ARG);
    shape = p.shape(AGES_PHYS_GEOM_MESH);
    shape.geometry_id = 7;
    CHECK(create(e) != AGES_OK);   // meshes are static only, and none is registered
    shape = p.shape(AGES_PHYS_GEOM_CONVEX);
    shape.geometry_id = 7;
    CHECK(create(e) == AGES_ERR_NOT_FOUND);
    shape = p.shape(77);
    CHECK(create(e) == AGES_ERR_INVALID_ARG);

    // A batch with one bad desc creates nothing.
    const ages_phys_body_desc batch[2] = {d, e};
    ages_phys_body out[2] = {{1}, {1}};
    CHECK(p.api->bodies_create(p.ctx, w, batch, 2, out) == AGES_ERR_INVALID_ARG);
    ages_phys_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_PHYS_STATS_VERSION;
    CHECK_OK(p.api->world_stats(p.ctx, w, &stats));
    CHECK(stats.bodies_dynamic == 0);

    CHECK_OK(create(d));
    ages_phys_body_cmd c = p.cmd(b, AGES_PHYS_CMD_ADD_FORCE);
    c.v.x = nan;
    CHECK(p.api->bodies_apply(p.ctx, w, &c, 1) == AGES_ERR_INVALID_ARG);
    c = p.cmd(b, 999);
    CHECK(p.api->bodies_apply(p.ctx, w, &c, 1) == AGES_ERR_INVALID_ARG);
    c = p.cmd(ages_phys_body{b.id + (1ull << 32)}, AGES_PHYS_CMD_WAKE);
    CHECK(p.api->bodies_apply(p.ctx, w, &c, 1) == AGES_ERR_INVALID_HANDLE);
    const ages_phys_body stale = {b.id + (1ull << 32)};
    CHECK(p.api->bodies_destroy(p.ctx, w, &stale, 1) == AGES_ERR_INVALID_HANDLE);
    CHECK(p.api->bodies_apply(p.ctx, w, nullptr, 5) == AGES_ERR_INVALID_ARG);

    ages_phys_material m = {};
    m.size = sizeof(m);
    m.version = AGES_PHYS_MATERIAL_VERSION;
    m.density = 1000;
    m.friction = nan;
    CHECK(p.api->material_set(p.ctx, 1, &m) == AGES_ERR_INVALID_ARG);

    const uint8_t junk[64] = {1, 2, 3};
    CHECK(p.api->geometry_register(p.ctx, 5, junk, sizeof(junk), 0) != AGES_OK);
    CHECK(p.api->geometry_register(p.ctx, 5, junk, 3, 0) != AGES_OK);
    CHECK(p.api->geometry_register(p.ctx, 5, nullptr, 64, 0) == AGES_ERR_INVALID_ARG);

    ages_phys_convex_cook_desc cook = {};
    cook.size = sizeof(cook);
    cook.version = AGES_PHYS_CONVEX_COOK_DESC_VERSION;
    const ages_vec3 two[2] = {v3(0, 0, 0), v3(1, 0, 0)};
    cook.points = {two, 2, sizeof(ages_vec3), 0};
    Blob blob;
    CHECK(p.api->convex_cook(p.ctx, &cook, &blob.writer) != AGES_OK);

    uint32_t count = 0;
    CHECK(p.api->contacts_get(p.ctx, w, nullptr, 16, &count) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->events_drain(p.ctx, w, nullptr, 16, &count, nullptr) == AGES_ERR_INVALID_ARG);

    CHECK(p.desc->state_load(p.ctx, junk, sizeof(junk)) == AGES_ERR_CORRUPT_DATA);
    CHECK(p.desc->state_load(p.ctx, junk, 3) == AGES_ERR_CORRUPT_DATA);
    CHECK(p.desc->state_load(p.ctx, nullptr, 64) == AGES_ERR_INVALID_ARG);
}

static uint32_t crc32_of(const uint8_t* data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// Damaged state with a valid checksum, so the loader's own checks are what stand
// between it and a crash.
static void damaged_state()
{
    Phys source(space_cli());
    Scene scene = mixed_scene(source, 12);
    advance(source, scene, 45);
    Blob good;
    save(source, good);

    Phys p(space_cli());
    register_geometry(p);

    // Truncated at many lengths.
    for (size_t size = 0; size < good.size; size += 97)
        CHECK(p.desc->state_load(p.ctx, good.data, size) == AGES_ERR_CORRUPT_DATA);

    uint8_t* blob = static_cast<uint8_t*>(malloc(good.size));
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    auto next = [&seed]() {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return seed;
    };
    const size_t header = sizeof(ages_state_header);
    int loaded = 0, refused = 0;
    for (int round = 0; round < 3000; ++round) {
        memcpy(blob, good.data, good.size);
        const int edits = 1 + int(next() % 4);
        for (int k = 0; k < edits; ++k) {
            const size_t at = header + size_t(next() % (good.size - header - 8));
            switch (next() % 3) {
            case 0: blob[at] ^= uint8_t(1u << (next() % 8)); break;
            case 1: memset(blob + at, 0xFF, 4); break;
            default: memset(blob + at, 0, 8); break;
            }
        }
        const uint32_t crc = crc32_of(blob + header, good.size - header);
        memcpy(blob + offsetof(ages_state_header, crc32), &crc, sizeof(crc));
        const ages_result r = p.desc->state_load(p.ctx, blob, good.size);
        if (r != AGES_OK) {
            ++refused;
            continue;
        }
        ++loaded;
        // Whatever loaded must be safe to run.
        ages_phys_step_desc step = {sizeof(step), AGES_PHYS_STEP_DESC_VERSION, 1.0f / 60, 1, 0, 0};
        for (int i = 0; i < 3; ++i) p.api->world_step(p.ctx, scene.world, &step);
    }
    fprintf(stderr, "damaged state: %d loaded, %d refused\n", loaded, refused);
    free(blob);
    CHECK_OK(p.desc->state_load(p.ctx, good.data, good.size));
}

// A state blob from an incompatible library (a newer schema, or a required chunk
// this build does not know) is refused with AGES_ERR_VERSION before anything is
// touched, so a hot swap to that library fails at LOAD_STATE and the loader keeps
// the old image (native/tests/loader). The state already loaded stays as it was.
static void incompatible_state()
{
    Phys source(space_cli());
    Scene scene = mixed_scene(source, 12);
    advance(source, scene, 30);
    Blob good;
    save(source, good);

    Phys p(space_cli());
    register_geometry(p);
    CHECK_OK(p.desc->state_load(p.ctx, good.data, good.size));
    Blob before;
    save(p, before);

    const size_t header = sizeof(ages_state_header);
    uint8_t* blob = static_cast<uint8_t*>(malloc(good.size));
    auto refuse = [&](const char* what) {
        const uint32_t crc = crc32_of(blob + header, good.size - header);
        memcpy(blob + offsetof(ages_state_header, crc32), &crc, sizeof(crc));
        const ages_result r = p.desc->state_load(p.ctx, blob, good.size);
        if (r != AGES_ERR_VERSION) fprintf(stderr, "incompatible state (%s): result %d\n", what, r);
        CHECK(r == AGES_ERR_VERSION);
        Blob after;
        save(p, after);
        CHECK(after.size == before.size && memcmp(after.data, before.data, before.size) == 0);
    };

    memcpy(blob, good.data, good.size);
    const uint32_t newer = AGES_PHYS_STATE_SCHEMA + 1;
    memcpy(blob + offsetof(ages_state_header, schema), &newer, sizeof(newer));
    refuse("newer schema");

    memcpy(blob, good.data, good.size);
    const uint32_t unknown = AGES_FOURCC('P', 'Z', 'Z', 'Z');
    memcpy(blob + header + offsetof(ages_state_chunk, tag), &unknown, sizeof(unknown));
    uint32_t flags = 0;
    memcpy(&flags, blob + header + offsetof(ages_state_chunk, flags), sizeof(flags));
    CHECK(flags & AGES_CHUNK_REQUIRED);
    refuse("unknown required chunk");
    free(blob);

    ages_phys_step_desc step = {sizeof(step), AGES_PHYS_STEP_DESC_VERSION, 1.0f / 60, 1, 0, 0};
    CHECK_OK(p.api->world_step(p.ctx, scene.world, &step));
}

int main()
{
    bad_inputs();
    damaged_state();
    incompatible_state();
    printf("AGES-PASS ages_phys_api_validation\n");
    return 0;
}
