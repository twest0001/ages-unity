// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hot swap to a phys library whose state format is incompatible is refused
// cleanly: the old image keeps running with its state untouched, the report names
// the stage and the error, and the loader log says why. ages_phys_schema2 is this
// library writing state schema 2; it claims to read 1 but cannot (a format change
// that forgot its migration), so both directions must be refused.
#include <stdio.h>
#include <string.h>

#include <vector>

#include "ages/ages_loader.h"
#include "solver_common.hpp"

using namespace test;

namespace {

using Bytes = std::vector<uint8_t>;

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b = {};
    b.size = sizeof b;
    CHECK_OK(ages_loader_get(p, &b));
    return b;
}

const ages_phys_api* api_of(const ages_loader_binding& b) { return static_cast<const ages_phys_api*>(b.api); }

ages_phys_shape_desc shape(int32_t geom)
{
    ages_phys_shape_desc s = {};
    s.local.rot = identity();
    s.local.scale = v3(1, 1, 1);
    s.geom = geom;
    s.flags = AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_QUERY;
    s.filter.block_mask = ~0ull;
    s.filter.overlap_mask = ~0ull;
    return s;
}

ages_phys_body_desc body(int32_t type, ages_vec3 pos, const ages_phys_shape_desc* s)
{
    ages_phys_body_desc d = {};
    d.size = sizeof d;
    d.version = AGES_PHYS_BODY_DESC_VERSION;
    d.type = type;
    d.transform.rot = identity();
    d.transform.pos = pos;
    d.transform.scale = v3(1, 1, 1);
    d.shapes = s;
    d.shape_count = 1;
    return d;
}

// Falling spheres on a box, in the image `path` opened as "phys". Primitive
// shapes only, so a new image needs no assets registered before the state moves.
struct Running {
    ages_loader_plugin* p = nullptr;
    ages_phys_world world = {};

    explicit Running(const char* path)
    {
        CHECK_OK(ages_loader_open("phys", path, &p));
        const ages_loader_binding b = binding(p);
        ages_phys_world_desc wd = {};
        wd.size = sizeof wd;
        wd.version = AGES_PHYS_WORLD_DESC_VERSION;
        wd.collision_cull_distance = -1;
        CHECK_OK(api_of(b)->world_create(b.ctx, &wd, &world));

        ages_phys_shape_desc ground = shape(AGES_PHYS_GEOM_BOX);
        ground.p0 = v3(10, 0.5f, 10);
        ages_phys_body_desc descs[9];
        descs[0] = body(AGES_PHYS_BODY_STATIC, v3(0, -0.5f, 0), &ground);
        ages_phys_shape_desc ball = shape(AGES_PHYS_GEOM_SPHERE);
        ball.radius = 0.3f;
        for (int i = 0; i < 8; ++i)
            descs[1 + i] = body(AGES_PHYS_BODY_DYNAMIC, v3(float(i % 3) * 0.7f, 1.0f + float(i) * 0.65f, float(i / 3) * 0.7f), &ball);
        ages_phys_body out[9];
        CHECK_OK(api_of(b)->bodies_create(b.ctx, world, descs, 9, out));
        for (int i = 0; i < 20; ++i) frame();
    }
    ~Running() { CHECK_OK(ages_loader_close(p)); }
    void frame()
    {
        const ages_loader_binding b = binding(p);
        const ages_phys_step_desc step = {sizeof step, AGES_PHYS_STEP_DESC_VERSION, 1.0f / 60, 1, 0, 0};
        CHECK_OK(api_of(b)->world_step(b.ctx, world, &step));
    }
    Bytes state()
    {
        const ages_loader_binding b = binding(p);
        Bytes out;
        ages_writer w;
        w.user = &out;
        w.write = [](void* u, const void* src, uint64_t n) -> ages_result {
            Bytes& o = *static_cast<Bytes*>(u);
            o.insert(o.end(), static_cast<const uint8_t*>(src), static_cast<const uint8_t*>(src) + n);
            return AGES_OK;
        };
        CHECK_OK(b.desc->state_save(b.ctx, &w));
        return out;
    }
};

// Refused at `stage` with AGES_ERR_VERSION, nothing changed, a log line says why.
void expect_refused(Running& old, const char* path, int32_t stage, const char* why)
{
    ages_log_record drop[64];
    while (ages_loader_drain_log(drop, 64) == 64) {
    }
    const ages_loader_binding was = binding(old.p);
    const Bytes before = old.state();

    ages_loader_pending* pending = nullptr;
    ages_loader_binding next = {};
    next.size = sizeof next;
    ages_swap_report r = {};
    r.size = sizeof r;
    r.version = AGES_SWAP_REPORT_VERSION;
    if (ages_loader_swap_begin(old.p, path, &pending, &next, &r) >= 0) {
        CHECK(pending);
        ages_loader_swap_commit(pending, &r);
    }
    printf("  %s: stage %d, result %d, schema %u -> %u\n", strrchr(path, '/') + 1, r.stage, r.result, r.old_schema,
           r.new_schema);
    CHECK(r.result == AGES_ERR_VERSION && r.stage == stage);

    const ages_loader_binding now = binding(old.p);
    CHECK(now.ctx == was.ctx && now.api == was.api && now.desc == was.desc && now.generation == was.generation);
    CHECK(old.state() == before);
    old.frame();  // and it still runs
    CHECK(old.state() != before);

    ages_log_record log[64];
    bool said = false;
    for (uint32_t n = ages_loader_drain_log(log, 64), i = 0; i < n; ++i) {
        if (log[i].level >= AGES_LOG_WARN) printf("    log: %s\n", log[i].message);
        said = said || strstr(log[i].message, why) != nullptr;
    }
    CHECK(said);
}

}  // namespace

int main()
{
    ages_loader_config config = {};
    config.size = sizeof config;
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.staging_dir = AGES_PHYS_STAGING;
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK_OK(ages_loader_init(&config));
    {
        // Upgrade to an image that claims schema 1 but cannot read it: the new
        // state_load refuses, the new image is dropped, the old one runs on.
        Running v1(AGES_PHYS_LIB_V1);
        CHECK(binding(v1.p).desc->state_schema == AGES_PHYS_STATE_SCHEMA);
        expect_refused(v1, AGES_PHYS_LIB_SCHEMA2, AGES_SWAP_STAGE_LOAD_STATE, "rolled back");
    }
    {
        // Back from schema 2 to a build that only knows 1: preflight refuses.
        Running v2(AGES_PHYS_LIB_SCHEMA2);
        CHECK(binding(v2.p).desc->state_schema == 2);
        expect_refused(v2, AGES_PHYS_LIB_V1, AGES_SWAP_STAGE_PREFLIGHT, "cannot load the current state schema");
    }
    printf("AGES-PASS ages_phys_swap_refusal\n");
    return 0;
}
