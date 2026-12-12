// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The state blob is untrusted: 10 000 damaged copies, most of them resealed
// (size and checksum fixed up) so that the damage reaches the chunk parser. A
// rejected blob leaves the context empty; an accepted one must still work.
#include "vt_test.hpp"

#include "ages/core/blob.hpp"

using namespace test;

static uint64_t rng_state = 0x565446757A7A0000ull;
static uint32_t below(uint32_t n)   // splitmix64
{
    uint64_t z = (rng_state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return uint32_t((z ^ (z >> 31)) % n);
}

static Bytes mutate(const Bytes& in)
{
    Bytes b = in;
    const uint32_t kind = below(10);
    if (kind == 0) b.resize(below(uint32_t(b.size())));
    else if (kind == 1) b.resize(b.size() + 1 + below(64), uint8_t(below(256)));
    const uint32_t edits = 1 + below(6);
    for (uint32_t i = 0; i < edits && b.size() >= 4; ++i) {
        const uint32_t at = below(uint32_t(b.size() - 3));
        if (below(2)) {
            b[at] = uint8_t(b[at] ^ (1u << below(8)));
        } else {
            static const uint32_t words[] = { 0,          1,          2,          7,          16,
                                              255,        65535,      0x7FFFFFFF, 0x80000000, 0xFFFFFFFF,
                                              0x7FC00000, 0x7F800000, 0x00000001, 0x3F800000 };
            const uint32_t w = words[below(14)];
            memcpy(&b[at & ~3u], &w, 4);
        }
    }
    return b;
}

static void reseal(Bytes& blob)
{
    if (blob.size() < sizeof(ages_state_header)) return;
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.total_size = blob.size();
    h.crc32 = ages::crc32(blob.data() + sizeof(h), blob.size() - sizeof(h));
    memcpy(blob.data(), &h, sizeof(h));
}

static void run()
{
    Bytes source;
    ages_vt vt = {};
    ages_vt_texture texture = {};
    {
        Fixture f;
        f.generous();
        const ages_vt_pool pool = f.pool(8);
        texture = f.texture(pool, 16, 16, volume(160, 160));
        f.texture(f.pool(4), 8, 2, volume(80, 20));
        const uint32_t id = f.info(texture).table_id;
        Output out;
        for (uint64_t frame = 1; frame < 8; ++frame) {
            f.submit({ word(id, uint32_t(frame), 3, 0), word(id, 2, uint32_t(frame), 1) }, frame - 1);
            OK(f.update(out, frame));
        }
        source = f.save();
        vt = f.vt;
    }

    uint32_t accepted = 0, rejected = 0;
    for (uint32_t i = 0; i < 10000; ++i) {
        Bytes b = mutate(source);
        if (i % 8 != 0) reseal(b);
        Fixture g(false);
        // An exact-size copy, so that the sanitizer catches a read past the end.
        uint8_t* exact = static_cast<uint8_t*>(malloc(b.size() ? b.size() : 1));
        if (!b.empty()) memcpy(exact, b.data(), b.size());
        const ages_result r = g.desc->state_load(g.ctx, exact, b.size());
        free(exact);
        if (r == AGES_OK) {
            ++accepted;
            g.vt = vt;
            Output out;
            const double lo[3] = { 0, 0, 0 }, hi[3] = { 80, 80, 1 };
            (void)g.api->invalidate(g.ctx, g.vt, texture, lo, hi, AGES_VT_INVALIDATE_NORMAL);
            (void)g.api->request_region(g.ctx, g.vt, texture, lo, hi, 0);
            (void)g.update(out, 100);   // a damaged frame number or handle may refuse
            CHECK(!g.save().empty());
        } else {
            ++rejected;
            // Left valid and empty: the intact blob still loads.
            if (i % 97 == 0) OK(g.desc->state_load(g.ctx, source.data(), source.size()));
        }
    }
    printf("  accepted %u, rejected %u (blob of %zu bytes)\n", accepted, rejected, source.size());
    CHECK(rejected > 1000);
}

int main()
{
    run();
    return done("fuzz_state");
}
