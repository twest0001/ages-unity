// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hot swap to an audiograph library whose state format is incompatible is
// refused cleanly: the old image keeps rendering with its state untouched, the
// report names the stage, and the loader log says why. ages_audiograph_schema2
// is this library writing state schema 2; it claims to read 1 but cannot (a
// format change that forgot its migration), so both directions must be refused.
#include <stdio.h>
#include <string.h>

#include <vector>

#include "ages/ages_loader.h"
#include "tests/control_graph.hpp"

using namespace ages::ag;
using namespace ages::ag::test;

namespace {

typedef std::vector<uint8_t> Bytes;

const uint64_t kGraph = 7;

ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    Bytes* v = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    v->insert(v->end(), p, p + size);
    return AGES_OK;
}

const ages_ag_api* api_of(const ages_loader_binding& b) { return static_cast<const ages_ag_api*>(b.api); }

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b = {};
    b.size = sizeof b;
    CHECK(ages_loader_get(p, &b) == AGES_OK);
    return b;
}

// As a host does: the graph assets go into a context before any state.
void register_graph(const ages_loader_binding& b)
{
    const Bytes blob = control_graph(1.5f);
    ages_cview view = {};
    view.data = blob.data();
    view.count = (uint32_t)blob.size();
    view.stride = 1;
    CHECK(api_of(b)->graph_register(b.ctx, kGraph, view, 0) == AGES_OK);
}

// Two playing instances of the control graph in the image `path`, opened as "audiograph".
struct Running {
    ages_loader_plugin* p = nullptr;
    ages_ag_instance instances[2] = {};
    uint32_t blocks = 0;

    explicit Running(const char* path)
    {
        CHECK(ages_loader_open("audiograph", path, &p) == AGES_OK && p);
        const ages_loader_binding b = binding(p);
        register_graph(b);
        for (ages_ag_instance& i : instances) {
            ages_ag_instance_desc d = {};
            d.size = sizeof d;
            d.version = AGES_AG_INSTANCE_DESC_VERSION;
            d.graph_id = kGraph;
            d.sample_rate = 48000;
            d.block_frames = 64;
            d.flags = AGES_AG_INSTANCE_PLAY;
            d.seed = 1;
            CHECK(api_of(b)->instance_create(b.ctx, &d, &i) == AGES_OK);
        }
        const ages_ag_command go[] = {
            command(instances[0], AGES_AG_CMD_SET, kLevel, 10, float_bits(3.0f), AGES_AG_TYPE_FLOAT),
            command(instances[0], AGES_AG_CMD_TRIGGER, kGo, 700),
            command(instances[1], AGES_AG_CMD_TRIGGER, kGo, 90),
        };
        CHECK(api_of(b)->instance_post(b.ctx, go, 3) == AGES_OK);
        for (int k = 0; k < 4; ++k) render();
    }
    ~Running() { CHECK(ages_loader_close(p) == AGES_OK); }

    // One 480-frame callback of both instances; every item must render.
    void render()
    {
        const ages_loader_binding b = binding(p);
        float out[2][480];
        ages_ag_render_item items[2] = {};
        for (int k = 0; k < 2; ++k) {
            items[k].instance = instances[k];
            items[k].out = out[k];
            items[k].out_channels = 1;
        }
        ages_ag_render_packet packet = {};
        packet.size = sizeof packet;
        packet.version = AGES_AG_RENDER_PACKET_VERSION;
        packet.items = items;
        packet.item_count = 2;
        packet.frames = 480;
        CHECK(api_of(b)->render_range(b.ctx, &packet, 0, 2) >= 0);
        for (const ages_ag_render_item& item : items) CHECK(item.status >= 0 && item.frames_written == 480);
        ++blocks;
    }
    Bytes state()
    {
        const ages_loader_binding b = binding(p);
        Bytes blob;
        const ages_writer w = {&blob, append};
        CHECK(b.desc->state_save(b.ctx, &w) == AGES_OK);
        return blob;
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
        register_graph(next);  // assets first, then the state moves across
        ages_loader_swap_commit(pending, &r);
    }
    printf("  %s: stage %d, result %d, schema %u -> %u\n", strrchr(path, '/') + 1, r.stage, r.result, r.old_schema,
           r.new_schema);
    CHECK(r.result == AGES_ERR_VERSION && r.stage == stage);

    const ages_loader_binding now = binding(old.p);
    CHECK(now.ctx == was.ctx && now.api == was.api && now.desc == was.desc && now.generation == was.generation);
    CHECK(old.state() == before);
    old.render();  // and it still renders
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
    config.staging_dir = AGES_AG_STAGING;
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK(ages_loader_init(&config) == AGES_OK);
    {
        // Upgrade to an image that claims schema 1 but cannot read it: the new
        // state_load refuses, the new image is dropped, the old one plays on.
        Running v1(AGES_AG_LIB_V1);
        expect_refused(v1, AGES_AG_LIB_SCHEMA2, AGES_SWAP_STAGE_LOAD_STATE, "rolled back");
    }
    {
        // Back from schema 2 to a build that only knows 1: preflight refuses.
        Running v2(AGES_AG_LIB_SCHEMA2);
        CHECK(binding(v2.p).desc->state_schema == 2);
        expect_refused(v2, AGES_AG_LIB_V1, AGES_SWAP_STAGE_PREFLIGHT, "cannot load the current state schema");
    }
}

}  // namespace

int main()
{
    printf("audiograph hot swap to an incompatible state format is refused\n");
    refusals();
    printf("ok\n");
    return 0;
}
