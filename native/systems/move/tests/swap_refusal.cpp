// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hot swap to a move library whose state format is incompatible is refused
// cleanly: the old image keeps running with its state untouched, the report
// names the stage, and the loader log says why. ages_move_schema2 is this
// library writing state schema 2; it claims to read 1 but cannot (a format
// change that forgot its migration), so both directions must be refused.
#include <stdio.h>
#include <string.h>

#include "core_common.hpp"
#include "ages/ages_loader.h"

namespace {

using test::Bytes;

constexpr uint64_t kSetId = 7;

const ages_move_api* api_of(const ages_loader_binding& b) { return static_cast<const ages_move_api*>(b.api); }

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b = {};
    b.size = sizeof b;
    CHECK(ages_loader_get(p, &b) == AGES_OK);
    return b;
}

// The movement set, cooked once by the statically linked copy.
const Bytes& set_blob()
{
    static const Bytes blob = [] {
        ages_plugin_ctx* ctx = nullptr;
        CHECK(rig::desc()->init(test::host(), &ctx) == AGES_OK);
        Bytes b = rig::cook_set(ctx);
        rig::desc()->shutdown(ctx);
        return b;
    }();
    return blob;
}

void register_set(const ages_loader_binding& b)
{
    const ages_cview v = {set_blob().data(), set_blob().size(), 1, 0};
    CHECK(api_of(b)->asset_register(b.ctx, kSetId, v) == AGES_OK);
}

// A world of walking characters on the toy playground in the image `path`,
// opened as "move". Queries are answered in-library by the toy provider.
struct Running {
    ages_loader_plugin* p = nullptr;
    toy_world toy;
    ages_move_world world = {0};
    std::vector<ages_move_character> characters;
    int64_t tick = 0;

    explicit Running(const char* path)
    {
        CHECK(ages_loader_open("move", path, &p) == AGES_OK && p);
        toy_playground(&toy, test::host()->space, rig::kPlatform);
        const ages_loader_binding b = binding(p);
        register_set(b);
        ages_move_world_desc d = {};
        d.size = sizeof d;
        d.version = AGES_MOVE_WORLD_DESC_VERSION;
        d.tick_seconds = 1.0 / 60.0;
        d.flags = AGES_MOVE_WORLD_CHARACTER_COLLISION;
        d.history_capacity = 16;
        d.max_query_rounds = AGES_MOVE_MAX_QUERY_ROUNDS;
        d.speculation = AGES_MOVE_SPECULATE_PREVIOUS_TICK;
        CHECK(api_of(b)->world_create(b.ctx, &d, &world) == AGES_OK);
        const ages_move_query_provider provider = {&toy, toy_provider};
        CHECK(api_of(b)->world_set_query_provider(b.ctx, world, &provider) == AGES_OK);
        for (int i = 0; i < 4; ++i) {
            ages_move_character_desc c = rig::Rig::character_desc(toy, -6.0 + 3.0 * i, 0, 2);
            c.set_id = kSetId;
            c.user = uint64_t(i) + 1;
            ages_move_character h = {0};
            CHECK(api_of(b)->character_create(b.ctx, world, &c, &h) == AGES_OK);
            characters.push_back(h);
        }
        for (int i = 0; i < 30; ++i) frame();
    }
    ~Running() { CHECK(ages_loader_close(p) == AGES_OK); }

    void frame()
    {
        const ages_loader_binding b = binding(p);
        const ages_move_api* api = api_of(b);
        const ages_vec3 f = test::host()->space->forward;
        for (const ages_move_character& c : characters) {
            ages_move_input_write w = {};
            w.character = c;
            w.tick = AGES_MOVE_NO_TICK;
            w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
            w.input.move_input = f;
            CHECK(api->inputs_write(b.ctx, &w, 1) == AGES_OK);
        }
        uint32_t count = 0;
        CHECK(api->tick_begin(b.ctx, world, tick, 0, &count) == AGES_OK);
        std::vector<ages_move_query> queries(size_t(count) * AGES_MOVE_MAX_QUERIES_PER_ROUND + 1);
        for (uint32_t round = 0; round < AGES_MOVE_MAX_QUERY_ROUNDS; ++round) {
            const ages_view v = {queries.data(), queries.size(), sizeof(ages_move_query), 0};
            const ages_move_step_packet packet = {world, round, 0, &v};
            uint32_t n = 0;
            CHECK(api->step_range(b.ctx, &packet, 0, count, &n) == AGES_OK);
            CHECK(n == 0);  // the provider answered them all
            if (n == 0) break;
        }
        std::vector<ages_move_event> events(size_t(count) * AGES_MOVE_MAX_EVENTS_PER_TICK + 1);
        const ages_view ev = {events.data(), events.size(), sizeof(ages_move_event), 0};
        uint32_t event_count = 0;
        CHECK(api->tick_end(b.ctx, world, &ev, &event_count) == AGES_OK);
        ++tick;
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
        register_set(next);  // as a host does: the assets first, then the state moves across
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
    ages_host_api host = {};
    host.size = sizeof host;
    host.version = AGES_HOST_API_VERSION;
    host.space = test::host()->space;  // everything else: the loader's defaults and log ring
    ages_loader_config config = {};
    config.size = sizeof config;
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.staging_dir = AGES_MOVE_STAGING;
    config.host = &host;
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK(ages_loader_init(&config) == AGES_OK);
    {
        // Upgrade to an image that claims schema 1 but cannot read it: the new
        // state_load refuses, the new image is dropped, the old one runs on.
        Running v1(AGES_MOVE_LIB_V1);
        expect_refused(v1, AGES_MOVE_LIB_SCHEMA2, AGES_SWAP_STAGE_LOAD_STATE, "rolled back");
    }
    {
        // Back from schema 2 to a build that only knows 1: preflight refuses.
        Running v2(AGES_MOVE_LIB_SCHEMA2);
        CHECK(binding(v2.p).desc->state_schema == 2);
        expect_refused(v2, AGES_MOVE_LIB_V1, AGES_SWAP_STAGE_PREFLIGHT, "cannot load the current state schema");
    }
}

}  // namespace

int main()
{
    test::section("move hot swap to an incompatible state format is refused", refusals);
    return test::g_failures ? 1 : 0;
}
