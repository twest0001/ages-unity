// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hot swap to an ability library whose state format is incompatible is
// refused cleanly: the old image keeps running with its state untouched, the
// report names the stage, and the loader log says why. ages_ability_schema2 is
// this library writing state schema 2; it claims to read 1 but cannot (a format
// change that forgot its migration), so both directions must be refused.
#include <stdio.h>
#include <string.h>

#include <memory>

#include "ages/ages_loader.h"
#include "systems/ability/tests/arena_support.hpp"

using namespace abt;

namespace {

void ignore(void*, const void*, uint64_t) {}

const ages_ability_api* api_of(const ages_loader_binding& b) { return static_cast<const ages_ability_api*>(b.api); }

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b = {};
    b.size = sizeof b;
    CHECK(ages_loader_get(p, &b) == AGES_OK);
    return b;
}

// An effects_arena world in the image `path` opened as "ability".
struct Running {
    ages_loader_plugin* p = nullptr;
    std::unique_ptr<ages_ab_arena> arena{new ages_ab_arena()};

    explicit Running(const char* path)
    {
        CHECK(ages_loader_open("ability", path, &p) == AGES_OK && p);
        const ages_loader_binding b = binding(p);
        const Bytes dictionary = arena_dictionary();
        CHECK(ages_ab_arena_register(api_of(b), b.ctx, dictionary.data(), dictionary.size()) == AGES_OK);
        CHECK(ages_ab_arena_setup(arena.get(), api_of(b), b.ctx, 64) == AGES_OK);
        for (int i = 0; i < 30; ++i) frame();
    }
    ~Running() { CHECK(ages_loader_close(p) == AGES_OK); }
    void frame()
    {
        const ages_loader_binding b = binding(p);
        CHECK(ages_ab_arena_script(arena.get(), api_of(b), b.ctx, ignore, nullptr) == AGES_OK);
        CHECK(api_of(b)->frame_step(b.ctx, arena->world, ARENA_DT) == AGES_OK);
        const ages_ab_event* e = nullptr;
        uint64_t n = 0;
        CHECK(api_of(b)->events_get(b.ctx, arena->world, &e, &n) == AGES_OK);
        CHECK(api_of(b)->events_consume(b.ctx, arena->world, n) == AGES_OK);
    }
    Bytes state() { return test::save_state(binding(p).desc, binding(p).ctx); }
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
        // As a host does: the assets first, then the state moves across.
        const Bytes dictionary = arena_dictionary();
        CHECK(ages_ab_arena_register(api_of(next), next.ctx, dictionary.data(), dictionary.size()) == AGES_OK);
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
    config.staging_dir = AGES_AB_STAGING;
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK(ages_loader_init(&config) == AGES_OK);
    {
        // Upgrade to an image that claims schema 1 but cannot read it: the new
        // state_load refuses, the new image is dropped, the old one runs on.
        Running v1(AGES_AB_LIB_V1);
        expect_refused(v1, AGES_AB_LIB_SCHEMA2, AGES_SWAP_STAGE_LOAD_STATE, "rolled back");
    }
    {
        // Back from schema 2 to a build that only knows 1: preflight refuses.
        Running v2(AGES_AB_LIB_SCHEMA2);
        CHECK(binding(v2.p).desc->state_schema == 2);
        expect_refused(v2, AGES_AB_LIB_V1, AGES_SWAP_STAGE_PREFLIGHT, "cannot load the current state schema");
    }
}

}  // namespace

int main()
{
    test::section("ability hot swap to an incompatible state format is refused", refusals);
    return test::g_failures ? 1 : 0;
}
