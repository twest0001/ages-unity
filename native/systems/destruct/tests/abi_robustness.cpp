// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad handles and sizes are refused; truncated and corrupted assets and state never
// crash.
#include "destruct_test.hpp"

using namespace test;

// Recomputes the checksums, so corrupted content reaches the structural checks.
static void reseal(std::vector<uint8_t>& blob)
{
    ages_destruct_asset_header h;
    memcpy(&h, blob.data(), sizeof(h));
    const uint8_t* body = blob.data() + sizeof(h);
    const uint64_t body_size = blob.size() - sizeof(h);
    h.crc32 = ages::crc32(body, body_size);
    h.content_hash = 14695981039346656037ull;
    for (uint64_t i = 0; i < body_size; ++i) h.content_hash = (h.content_hash ^ body[i]) * 1099511628211ull;
    memcpy(blob.data(), &h, sizeof(h));
}

static void refuses_bad_handles()
{
    Fixture f;
    f.make_world();
    const ages_destruct_world gone = {0};
    ages_destruct_object_info info = {};
    CHECK(f.api->object_info(f.ctx, f.world, ages_destruct_object{12345}, &info) == AGES_ERR_INVALID_HANDLE);
    CHECK(f.api->world_destroy(f.ctx, gone) == AGES_ERR_INVALID_HANDLE);

    ages_destruct_object_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_OBJECT_DESC_VERSION;
    d.asset_id = 99; // never registered
    d.transform = identity();
    ages_destruct_object o = {};
    CHECK(f.api->object_create(f.ctx, f.world, &d, &o) < 0);

    ages_destruct_step_desc s = {}; // size and version left at zero
    s.dt = 0.02f;
    CHECK(f.api->step(f.ctx, f.world, &s) == AGES_ERR_INVALID_ARG);
}

static void survives_bad_assets()
{
    Fixture f;
    f.make_world();
    const std::vector<uint8_t> good = bar_asset(10, 0);
    for (size_t length = 0; length < good.size(); length += 7)
        CHECK(f.api->asset_register(f.ctx, 1, good.data(), length) < 0);

    for (size_t at = sizeof(ages_destruct_asset_header); at < good.size(); ++at) {
        std::vector<uint8_t> blob = good;
        blob[at] ^= 0xA5;
        reseal(blob);
        if (f.api->asset_register(f.ctx, 1, blob.data(), blob.size()) != AGES_OK) continue;
        ages_destruct_object_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_DESTRUCT_OBJECT_DESC_VERSION;
        d.asset_id = 1;
        d.transform = identity();
        ages_destruct_object o = {};
        if (f.api->object_create(f.ctx, f.world, &d, &o) == AGES_OK) {
            const auto ops = f.ops();
            if (!ops.empty()) f.hit(ops[0].body, 4, 150.0f);
            f.step();
            f.ops();
            CHECK(f.api->object_destroy(f.ctx, f.world, o) == AGES_OK);
            f.ops();
        }
        CHECK(f.api->asset_unregister(f.ctx, 1) == AGES_OK);
    }
}

// A broken bar's state: cut short or altered, it is refused or loads cleanly, and a
// refused load leaves the context ready for a good one.
static void survives_bad_state()
{
    const std::vector<uint8_t> asset = bar_asset(10);
    std::vector<uint8_t> state;
    {
        Fixture f;
        CHECK(f.api->asset_register(f.ctx, 1, asset.data(), asset.size()) == AGES_OK);
        f.make_world();
        f.spawn(1);
        f.hit(f.ops()[0].body, 4, 150.0f);
        f.step();
        ages_writer w = {&state, write_vector};
        CHECK(f.desc->state_save(f.ctx, &w) == AGES_OK);
    }
    Fixture g;
    CHECK(g.api->asset_register(g.ctx, 1, asset.data(), asset.size()) == AGES_OK);
    for (size_t length = 0; length < state.size(); length += 11)
        CHECK(g.desc->state_load(g.ctx, state.data(), length) < 0);
    CHECK(g.desc->state_load(g.ctx, state.data(), state.size()) == AGES_OK);

    for (size_t at = 0; at < state.size(); at += 3) {
        std::vector<uint8_t> bad = state;
        bad[at] ^= 0x5A;
        Fixture h;
        CHECK(h.api->asset_register(h.ctx, 1, asset.data(), asset.size()) == AGES_OK);
        h.desc->state_load(h.ctx, bad.data(), bad.size()); // either way: no crash, no leak
    }
}

int main()
{
    refuses_bad_handles();
    survives_bad_assets();
    survives_bad_state();
    return finish("abi_robustness");
}
