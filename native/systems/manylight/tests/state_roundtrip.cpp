// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A saved and reloaded library continues exactly, and rejects damaged blobs.
#include "ml_test.hpp"

using namespace test;

namespace {

void populate(Fixture& fx)
{
    fx.add({5, 0, 0});
    const ages_manylight_light gone = fx.add({6, 0, 0});
    fx.add({7, 1, 0}, 4.0, AGES_MANYLIGHT_TYPE_SPOT);
    fx.add({8, -1, 0}, 4.0, AGES_MANYLIGHT_TYPE_RECT);
    CHECK(fx.api->light_destroy(fx.ctx, fx.scene, gone) == AGES_OK);
    Frame f;
    CHECK(f.build(fx, frame_input(fx.host)) == AGES_OK);
    CHECK(f.build(fx, frame_input(fx.host, {0.5, 0, 0})) == AGES_OK);
}

// A second library instance on the same host, empty.
struct Loaded {
    ages_plugin_ctx* ctx = nullptr;
    explicit Loaded(Fixture& fx) { CHECK(fx.desc->init(&fx.host.api, &ctx) == AGES_OK); }
    Loaded(const Loaded&) = delete;
};

// Rewrite the header's CRC so that damage reaches the record validation.
void fix_crc(Bytes& blob)
{
    if (blob.size() < sizeof(ages_state_header)) return;
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.crc32 = ages::crc32(blob.data() + sizeof(h), blob.size() - sizeof(h));
    memcpy(blob.data(), &h, sizeof(h));
}

} // namespace

int main()
{
    section("manylight.state_roundtrip", [] {
        Fixture fx;
        populate(fx);
        const Bytes blob = save_state(fx.desc, fx.ctx);
        Loaded other(fx);
        CHECK(fx.desc->state_load(other.ctx, blob.data(), blob.size()) == AGES_OK);
        CHECK(save_state(fx.desc, other.ctx) == blob);

        const ages_manylight_frame_input in = frame_input(fx.host, {1.0, 0, 0});
        Frame a, b;
        CHECK(a.build(fx, in) == AGES_OK);
        ages_plugin_ctx* first = fx.ctx;
        fx.ctx = other.ctx; // ids are the same in the loaded library
        CHECK(b.build(fx, in) == AGES_OK);
        CHECK(b.out.history_valid == 1 && b.out.dirty == 0);
        CHECK(memcmp(&a, &b, sizeof(a)) == 0);
        CHECK(fx.desc->state_load(fx.ctx, blob.data(), blob.size()) == AGES_ERR_STATE);
        fx.ctx = first;
        fx.desc->shutdown(other.ctx);
    });
    section("manylight.fuzz_state", [] {
        Fixture fx;
        populate(fx);
        const Bytes blob = save_state(fx.desc, fx.ctx);
        uint64_t seed = 12345;
        for (int round = 0; round < 3000; ++round) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            Bytes bad = blob;
            const size_t at = size_t((seed >> 33) % bad.size());
            const int kind = round % 4;
            if (kind == 0) bad.resize(at);
            else if (kind == 1) bad[at] ^= uint8_t(1u << (seed & 7u));
            else if (kind == 2) {
                const uint32_t hostile = (seed & 1u) ? 0xFFFFFFFFu : 0x7FC00000u; // all ones, quiet NaN
                if (at + 4 <= bad.size()) memcpy(&bad[at & ~size_t(3)], &hostile, 4);
            } else bad[at] = uint8_t(seed >> 8);
            if (kind != 0) fix_crc(bad);
            Loaded other(fx);
            const ages_result res = fx.desc->state_load(other.ctx, bad.data(), bad.size());
            // Either way the library stays usable.
            Bytes again = save_state(fx.desc, other.ctx);
            CHECK(res == AGES_OK || again.size() < blob.size());
            fx.desc->shutdown(other.ctx);
        }
    });
    return done();
}
