// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A good sequence cooks and registers; invalid descriptors, damaged blobs and
// misuse are rejected.
#include "cine_test.hpp"

using test::Seq;

namespace {

Seq simple()
{
    Seq s;
    const int32_t a = s.binding("a");
    s.track(AGES_CINE_TRACK_FLOAT, a, "x");
    s.add(0, 500, s.curve({test::key(0, 1.0), test::key(100, 2.0)}), 1);
    return s;
}

ages_result cook_result(test::Fixture& fx, const Seq& seq)
{
    const ages_cine_sequence_desc d = seq.desc();
    uint64_t size = 0;
    std::vector<uint8_t> out(65536);
    return fx.api->sequence_cook(fx.ctx, &d, out.data(), out.size(), &size);
}

void rejects(void (*damage)(Seq&), const char* name)
{
    test::Fixture fx;
    Seq s = simple();
    damage(s);
    const ages_result r = cook_result(fx, s);
    if (r != AGES_ERR_INVALID_ARG) printf("  accepted: %s (%d)\n", name, int(r));
    CHECK(r == AGES_ERR_INVALID_ARG);
}

} // namespace

int main()
{
    test::section("cook and register", [] {
        test::Fixture fx;
        const std::vector<uint8_t> blob = fx.cook(simple());
        fx.load(1, blob);
        const ages_cine_asset_info info = fx.info(1);
        CHECK(info.linked == 1);
        CHECK(info.slot_count == 1 && info.value_count == 1 && info.binding_count == 1);
        CHECK(info.content_hash == test::Fixture::hash_of(blob));
        CHECK(fx.api->asset_register(fx.ctx, 1, blob.data(), blob.size()) == AGES_ERR_STATE);
        CHECK(fx.api->asset_unregister(fx.ctx, 2) == AGES_ERR_NOT_FOUND);
    });

    test::section("short output reports the size", [] {
        test::Fixture fx;
        const Seq s = simple();
        const ages_cine_sequence_desc d = s.desc();
        uint64_t need = 0;
        uint8_t small[8] = {};
        CHECK(fx.api->sequence_cook(fx.ctx, &d, small, sizeof(small), &need) == AGES_ERR_BUFFER_TOO_SMALL);
        CHECK(need > sizeof(small));
    });

    test::section("invalid descriptors", [] {
        rejects([](Seq& s) { s.end = s.start; }, "empty range");
        rejects([](Seq& s) { s.keys[1].tick = s.keys[0].tick; }, "keys not increasing");
        rejects([](Seq& s) { s.keys[0].value = NAN; }, "NaN key");
        rejects([](Seq& s) { s.keys[0].flags = 7u; }, "interpolation mode");
        rejects([](Seq& s) { s.tracks[0].type = AGES_CINE_TRACK_COUNT; }, "track type");
        rejects([](Seq& s) { s.tracks[0].binding = 5; }, "binding index");
        rejects([](Seq& s) { s.tracks[0].section_count = 2; }, "section range");
        rejects([](Seq& s) { s.sections[0].end_tick = s.sections[0].start_tick; }, "empty section");
        rejects([](Seq& s) { s.sections[0].channel_count = 0; }, "channel count");
        rejects([](Seq& s) { s.sections[0].weight_channel = 9; }, "weight channel");
        rejects([](Seq& s) { s.sections[0].blend = 99; }, "blend");
        rejects([](Seq& s) { s.sections[0].ease_in_curve = AGES_CINE_EASE_COUNT; }, "easing");
        rejects([](Seq& s) { s.channels[0].key_count = 3; }, "key range");
        rejects([](Seq& s) { s.bindings[0].parent = 0; }, "binding parent");
    });

    test::section("damaged blobs", [] {
        test::Fixture fx;
        std::vector<uint8_t> blob = fx.cook(simple());
        CHECK(fx.api->asset_register(fx.ctx, 1, blob.data(), blob.size() - 1) == AGES_ERR_CORRUPT_DATA);
        CHECK(fx.api->asset_register(fx.ctx, 1, blob.data(), 4) == AGES_ERR_CORRUPT_DATA);
        blob.back() ^= 0x40;
        CHECK(fx.api->asset_register(fx.ctx, 1, blob.data(), blob.size()) == AGES_ERR_CORRUPT_DATA);
        CHECK(fx.api->asset_register(fx.ctx, 0, blob.data(), blob.size()) == AGES_ERR_INVALID_ARG);
    });

    test::section("assets in use", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(simple()));
        const ages_cine_player p = fx.create(1);
        CHECK(fx.api->asset_unregister(fx.ctx, 1) == AGES_ERR_STATE);
        CHECK(fx.api->player_destroy(fx.ctx, p) == AGES_OK);
        CHECK(fx.api->player_destroy(fx.ctx, p) == AGES_ERR_INVALID_HANDLE);
        CHECK(fx.api->asset_unregister(fx.ctx, 1) == AGES_OK);
    });

    test::section("missing sub-sequence", [] {
        test::Fixture fx;
        Seq s;
        ages_cine_sub_desc sub = {};
        sub.content_hash = 0x1234;
        sub.play_rate = 1.0f;
        s.subs.push_back(sub);
        s.track(AGES_CINE_TRACK_SEQUENCE);
        s.add(0, 100).payload = 0;
        fx.load(1, fx.cook(s));
        CHECK(fx.info(1).linked == 0);
        ages_cine_player_desc d = {};
        d.size = sizeof(d);
        d.version = 1u;
        d.asset = 1;
        ages_cine_player p = {};
        CHECK(fx.api->player_create(fx.ctx, &d, &p) == AGES_CINE_ERR_UNLINKED);
    });

    CHECK(test::g_live == 0);
    return test::done();
}
