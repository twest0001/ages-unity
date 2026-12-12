// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The state blob is untrusted: 10 000 damaged copies. Most are resealed (size
// and checksum fixed up) so the damage reaches the chunk parser. A rejected
// blob leaves the context empty; an accepted one must still render and save.
#include "sky_test.hpp"

namespace {

using test::Bytes;
using test::Random;

void reseal(Bytes& blob)
{
    if (blob.size() < sizeof(ages_state_header)) return;
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.total_size = blob.size();
    h.crc32 = ages::crc32(blob.data() + sizeof(h), blob.size() - sizeof(h));
    memcpy(blob.data(), &h, sizeof(h));
}

// Bytes flipped, words overwritten, floats made hostile or the tail cut.
Bytes mutate(const Bytes& in, Random& rng)
{
    Bytes b = in;
    const uint32_t kind = rng.below(10);
    if (kind == 0 && !b.empty()) b.resize(rng.below(uint32_t(b.size())));
    else if (kind == 1) b.resize(b.size() + 1 + rng.below(64), uint8_t(rng.u64()));
    const uint32_t edits = 1 + rng.below(6);
    for (uint32_t i = 0; i < edits && b.size() >= 4; ++i) {
        const uint32_t at = rng.below(uint32_t(b.size() - 3));
        if (rng.below(2)) {
            b[at] = uint8_t(b[at] ^ (1u << rng.below(8)));
        } else {
            static const uint32_t words[] = {0,          1,          2,          7,          8,          64,
                                             255,        65535,      0x7FFFFFFF, 0x80000000, 0xFFFFFFFE, 0xFFFFFFFF,
                                             0x7FC00000, 0x7F800000, 0xFF800000, 0x7F7FFFFF, 0x00000001, 0x3F800000};
            const uint32_t w = rng.below(2) ? words[rng.below(18)] : uint32_t(rng.u64());
            memcpy(&b[at & ~3u], &w, 4);
        }
    }
    return b;
}

struct Source {
    Bytes blob;
    std::vector<ages_sky> skies;
    std::vector<ages_sky_view> views;
};

Source make_source()
{
    test::Fixture fx;
    Source s;
    s.skies.push_back(fx.sky);
    s.views.push_back(fx.view);
    s.views.push_back(fx.create_view(AGES_SKY_VIEW_REFLECTION));
    const ages_sky_light lights[2] = {fx.sun(20), fx.sun(60, 100)};
    CHECK(fx.api->set_lights(fx.ctx, fx.sky, lights, 2) == AGES_OK);
    for (int i = 0; i < 4; ++i) {
        ages_sky_fog_volume_desc d = {};
        CHECK(fx.api->default_fog_volume(fx.ctx, &d) == AGES_OK);
        d.transform.pos = {float(1000 * (i + 1)), 0.0f, 100.0f};
        ages_sky_fog_volume id = {};
        CHECK(fx.api->fog_volume_create(fx.ctx, fx.sky, &d, &id) == AGES_OK);
    }
    for (uint32_t frame = 0; frame < 10; ++frame) {
        test::Frame f;
        CHECK(f.build(fx, test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0}, frame)) == AGES_OK);
    }
    s.blob = test::save_state(fx.desc, fx.ctx);
    return s;
}

void use(const test::Host& host, const ages_plugin_desc* desc, ages_plugin_ctx* ctx, const Source& s)
{
    const ages_sky_api* api = static_cast<const ages_sky_api*>(desc->api);
    for (const ages_sky sky : s.skies) {
        for (const ages_sky_view view : s.views) {
            test::Frame f;
            f.out.size = sizeof(f.out);
            f.out.version = AGES_SKY_FRAME_OUTPUT_VERSION;
            const ages_view records = {f.volumes, AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW, sizeof(f.volumes[0]), 0};
            const ages_sky_frame_input in = test::frame_input(host, {0, 0, 2}, {1, 0, 0}, 11);
            const ages_result r = api->build_frame(ctx, sky, view, &in, &f.out, &f.constants, &records);
            CHECK(r == AGES_OK || r == AGES_ERR_INVALID_HANDLE || r == AGES_ERR_INVALID_ARG);
        }
    }
    const Bytes again = test::save_state(desc, ctx);
    CHECK(!again.empty());
}

void fuzz()
{
    const Source s = make_source();
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    test::Host host;
    Random rng(0x536B7946757A7A00ull);
    uint32_t accepted = 0, rejected = 0;
    for (uint32_t i = 0; i < 10000; ++i) {
        Bytes b = mutate(s.blob, rng);
        if (i % 8 != 0) reseal(b);
        ages_plugin_ctx* ctx = nullptr;
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        // An exact-size copy, so the sanitizer catches a read past the end.
        uint8_t* exact = static_cast<uint8_t*>(malloc(b.size() ? b.size() : 1));
        if (!b.empty()) memcpy(exact, b.data(), b.size());
        const ages_result r = desc->state_load(ctx, exact, b.size());
        free(exact);
        if (r == AGES_OK) {
            ++accepted;
            use(host, desc, ctx, s);
        } else {
            ++rejected;
            // Left valid and empty: the intact blob still loads.
            if (i % 97 == 0) CHECK(desc->state_load(ctx, s.blob.data(), s.blob.size()) == AGES_OK);
        }
        desc->shutdown(ctx);
    }
    printf("  accepted %u, rejected %u (blob of %zu bytes)\n", accepted, rejected, s.blob.size());
    CHECK(rejected > 1000);
    CHECK(accepted > 100);
    CHECK(test::g_live == 0);
}

} // namespace

int main()
{
    test::section("fuzz_state 10000 blobs", fuzz);
    return test::done();
}
