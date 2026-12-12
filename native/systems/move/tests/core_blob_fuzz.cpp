// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 100k damaged set blobs and state blobs: never a crash. Damage the checksum
// catches is AGES_ERR_CORRUPT_DATA; damage behind a recomputed checksum is an
// error or a state the library can run.
#include "core_common.hpp"

using namespace rig;

namespace {

// The set blob's checksum covers the whole blob with the field (offset 12) zero.
void reseal_set(Bytes& b)
{
    if (b.size() < 48) return;
    const uint32_t total = uint32_t(b.size()), zero = 0;
    memcpy(&b[8], &total, 4);
    memcpy(&b[12], &zero, 4);
    const uint32_t crc = ages::crc32(b.data(), b.size());
    memcpy(&b[12], &crc, 4);
}

void fuzz_sets(int iterations)
{
    Rig r;
    r.make_world();
    const Bytes good = cook_set(r.ctx);
    test::Random rng(11);
    int loaded = 0;
    for (int i = 0; i < iterations; ++i) {
        Bytes bad = test::mutate(good, rng);
        const bool sealed = i % 2 == 1;
        if (sealed) reseal_set(bad);
        const ages_result res = add_set(r.ctx, 1000, bad);
        if (!sealed && bad != good) CHECK(res == AGES_ERR_CORRUPT_DATA || bad.empty());
        if (res == AGES_OK) {
            ++loaded;
            if (loaded <= 200) {  // what registers must also run
                ages_move_character_desc d = Rig::character_desc(r.toy, 0, 0, 0);
                d.set_id = 1000;
                ages_move_character c = {0};
                if (api()->character_create(r.ctx, r.world, &d, &c) == AGES_OK) {
                    r.run_tick();
                    CHECK(api()->character_destroy(r.ctx, c) == AGES_OK);
                }
            }
            CHECK(api()->asset_unregister(r.ctx, 1000) == AGES_OK);
        }
    }
    printf("  sets: %d damaged blobs, %d still valid\n", iterations, loaded);
}

void fuzz_states(int iterations)
{
    Options o;
    o.history = 4;
    Rig source(o);
    source.make_world();
    source.add(0, 0, 2);
    source.add(3, 0, 3);
    for (int t = 0; t < 6; ++t) source.step();
    ages_move_command c = {};
    c.character = source.characters[0];
    c.tick = source.tick_number + 3;
    c.type = AGES_MOVE_CMD_CANCEL_TAG;
    c.tag = 4;
    CHECK(api()->commands_queue(source.ctx, &c, 1, nullptr) == AGES_OK);
    const Bytes good = source.save();

    Rig target(o);
    test::Random rng(23);
    int loaded = 0;
    for (int i = 0; i < iterations; ++i) {
        Bytes bad = test::mutate(good, rng);
        const bool sealed = i % 5 == 4;  // a fifth go past the checksum
        if (sealed) test::reseal(bad);
        const ages_result res = desc()->state_load(target.ctx, bad.data(), bad.size());
        if (!sealed && bad != good)
            // The header fields outside the checksum may answer "version".
            CHECK(res == AGES_ERR_CORRUPT_DATA || res == AGES_ERR_VERSION || bad.empty());
        if (res != AGES_OK) continue;
        ++loaded;
        uint32_t n = 0;
        ages_move_character list[8];
        // The handle values come from the blob: find the world by trying its id.
        const ages_move_world world = source.world;
        if (api()->characters_list(target.ctx, world, list, 8, &n) == AGES_OK) {
            ages_move_world_stats stats = {};
            stats.size = sizeof(stats);
            stats.version = AGES_MOVE_WORLD_STATS_VERSION;
            CHECK(api()->world_stats(target.ctx, world, &stats) == AGES_OK);
        }
        // Start over from an empty context.
        target.world = world;
        if (loaded % 8 == 0) {
            const int64_t next = source.tick_number;
            uint32_t count = 0;
            if (api()->tick_begin(target.ctx, world, next, 0, &count) == AGES_OK && count <= 8) {
                target.rounds(count);
                target.end_tick(count);
            }
        }
        desc()->shutdown(target.ctx);
        CHECK(desc()->init(test::host(), &target.ctx) == AGES_OK);
        CHECK(add_set(target.ctx, kSet, cook_set(target.ctx)) == AGES_OK);
    }
    printf("  states: %d damaged blobs of %zu bytes, %d still loadable\n", iterations, good.size(), loaded);
}

}  // namespace

int main()
{
    test::g_quiet = true;
    test::section("ages_move_core_blob_fuzz", [] {
        const long live = test::g_live;
        fuzz_sets(40000);
        fuzz_states(60000);
        CHECK(test::g_live == live);
    });
    return test::g_failures ? 1 : 0;
}
