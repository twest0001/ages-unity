// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hot swap of an animation library (anim, motion, retarget) to an image whose
// state format is incompatible is refused cleanly: the old image keeps running
// with its state untouched, the report names the stage, and the loader log says
// why. Each <sys>_schema2 image is the release library built with
// AGES_TEST_STATE_SCHEMA=2: it writes and reads only schema 2 but claims to read
// 1 (a format change that forgot its migration), so both directions must fail.
//   ages_test_anim_swap_refusal <staging_dir> (<name> <v1 image> <schema2 image>)...
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "ages/ages_loader.h"
#include "test_support.hpp"

namespace {

using Bytes = std::vector<unsigned char>;

ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    static_cast<Bytes*>(user)->insert(static_cast<Bytes*>(user)->end(), p, p + size);
    return AGES_OK;
}

ages_loader_binding binding(ages_loader_plugin* p)
{
    ages_loader_binding b = {};
    b.size = sizeof b;
    CHECK(ages_loader_get(p, &b) == AGES_OK);
    return b;
}

Bytes state(ages_loader_plugin* p)
{
    const ages_loader_binding b = binding(p);
    Bytes out;
    ages_writer w = {&out, append};
    CHECK(b.desc->state_save(b.ctx, &w) == AGES_OK);
    CHECK(!out.empty());
    return out;
}

void drain(bool print, const char* why, bool* said)
{
    ages_log_record log[64];
    uint32_t n;
    while ((n = ages_loader_drain_log(log, 64)) > 0) {
        for (uint32_t i = 0; i < n; ++i) {
            if (print && log[i].level >= AGES_LOG_WARN) printf("    log: %s\n", log[i].message);
            if (said && why && strstr(log[i].message, why)) *said = true;
        }
        if (n < 64) break;
    }
}

// Swapping `name` (running `from`) to `to` is refused at `stage` with
// AGES_ERR_VERSION; the old image, its context and its state are unchanged.
void expect_refused(const char* name, const std::string& from, const std::string& to, int32_t stage,
                    uint32_t from_schema, const char* why)
{
    ages_loader_plugin* p = nullptr;
    CHECK(ages_loader_open(name, from.c_str(), &p) == AGES_OK && p);
    CHECK(binding(p).desc->state_schema == from_schema);
    drain(false, nullptr, nullptr);
    const ages_loader_binding was = binding(p);
    const Bytes before = state(p);

    ages_loader_pending* pending = nullptr;
    ages_loader_binding next = {};
    next.size = sizeof next;
    ages_swap_report r = {};
    r.size = sizeof r;
    r.version = AGES_SWAP_REPORT_VERSION;
    if (ages_loader_swap_begin(p, to.c_str(), &pending, &next, &r) >= 0) {
        CHECK(pending);
        ages_loader_swap_commit(pending, &r);
    }
    printf("  %s %s -> %s: stage %d, result %d, schema %u -> %u\n", name, strrchr(from.c_str(), '/') + 1,
           strrchr(to.c_str(), '/') + 1, r.stage, r.result, r.old_schema, r.new_schema);
    CHECK(r.result == AGES_ERR_VERSION && r.stage == stage);

    const ages_loader_binding now = binding(p);
    CHECK(now.ctx == was.ctx && now.api == was.api && now.desc == was.desc && now.generation == was.generation);
    CHECK(state(p) == before);  // still answers, state untouched

    bool said = false;
    drain(true, why, &said);
    CHECK(said);
    CHECK(ages_loader_close(p) == AGES_OK);
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 5 || (argc - 2) % 3 != 0) {
        fprintf(stderr, "usage: %s <staging_dir> (<name> <v1 image> <schema2 image>)...\n", argv[0]);
        return 2;
    }
    ages_loader_config config = {};
    config.size = sizeof config;
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.staging_dir = argv[1];
    config.flags = AGES_LOADER_SHADOW_COPY;
    CHECK(ages_loader_init(&config) == AGES_OK);

    for (int i = 2; i + 2 < argc; i += 3) {
        const char* name = argv[i];
        const std::string v1 = argv[i + 1], v2 = argv[i + 2];
        // Upgrade to an image that claims schema 1 but cannot read it: its
        // state_load refuses, the new image is dropped, the old one runs on.
        expect_refused(name, v1, v2, AGES_SWAP_STAGE_LOAD_STATE, 1, "rolled back");
        // Back from schema 2 to a build that only knows 1: preflight refuses.
        expect_refused(name, v2, v1, AGES_SWAP_STAGE_PREFLIGHT, 2, "cannot load the current state schema");
    }
    printf("animation hot swaps to an incompatible state format are refused\n");
    return 0;
}
