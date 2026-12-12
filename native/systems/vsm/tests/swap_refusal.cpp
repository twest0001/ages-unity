// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hot swap to a vsm library whose state format is incompatible is refused
// cleanly: the old image keeps running with its state untouched, the report
// names the stage, and the loader log says why. ages_vsm_schema2 is this library
// writing state schema 2; it claims to read 1 but cannot (a format change that
// forgot its migration), so both directions must be refused.
#include <memory>

#include "ages/ages_loader.h"
#include "tests/vsm_script.hpp"

using namespace test;

namespace {

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b = {};
    b.size = sizeof b;
    CHECK(ages_loader_get(p, &b) == AGES_OK);
    return b;
}

// A cached shadow scene in the image `path`, opened as "vsm".
struct Running {
    ages_loader_plugin* p = nullptr;
    Script script;
    uint32_t frame_number = 0;

    explicit Running(const char* path)
    {
        CHECK(ages_loader_open("vsm", path, &p) == AGES_OK && p);
        with([&](Vsm& v) { script.setup(v); });
        for (int i = 0; i < 12; ++i) frame();
    }
    ~Running() { CHECK(ages_loader_close(p) == AGES_OK); }
    // Runs f on a view of the binding's current context.
    template <class F>
    void with(F&& f)
    {
        const ages_loader_binding b = binding(p);
        Vsm v(b.desc, b.ctx);
        v.frame_number = frame_number;
        f(v);
        frame_number = v.frame_number;
    }
    void frame()
    {
        with([&](Vsm& v) { script.step(v); });
    }
    Bytes state()
    {
        Bytes out;
        with([&](Vsm& v) { out = v.save(); });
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

void refusals()
{
    ages_loader_config config = {};
    config.size = sizeof config;
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.staging_dir = AGES_VSM_STAGING;
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK(ages_loader_init(&config) == AGES_OK);
    {
        // Upgrade to an image that claims schema 1 but cannot read it: the new
        // state_load refuses, the new image is dropped, the old one runs on.
        Running v1(AGES_VSM_LIB_V1);
        expect_refused(v1, AGES_VSM_LIB_SCHEMA2, AGES_SWAP_STAGE_LOAD_STATE, "rolled back");
    }
    {
        // Back from schema 2 to a build that only knows 1: preflight refuses.
        Running v2(AGES_VSM_LIB_SCHEMA2);
        CHECK(binding(v2.p).desc->state_schema == 2);
        expect_refused(v2, AGES_VSM_LIB_V1, AGES_SWAP_STAGE_PREFLIGHT, "cannot load the current state schema");
    }
}

}  // namespace

int main()
{
    section("vsm hot swap to an incompatible state format is refused", refusals);
    return finish();
}
