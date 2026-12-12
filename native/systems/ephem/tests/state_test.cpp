// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// space_invariance, state_roundtrip, fuzz_state (DESIGN section 6).
#include "ephem_test.hpp"

#include "ages/core/blob.hpp"

using test::Fixture;

namespace {

// A host vector as (forward, right, up) = (north, east, up) with no north offset.
void compass(const ages_space& s, ages_vec3 v, double out[3])
{
    out[0] = double(v.x) * s.forward.x + double(v.y) * s.forward.y + double(v.z) * s.forward.z;
    out[1] = double(v.x) * s.right.x + double(v.y) * s.right.y + double(v.z) * s.right.z;
    out[2] = double(v.x) * s.up.x + double(v.y) * s.up.y + double(v.z) * s.up.z;
}

ages_ephem_frame frame_of(const Fixture& f)
{
    const ages_ephem e = f.instance();
    const ages_ephem_observer o = f.observer(37.0, -122.0, -8.0);
    CHECK(f.api->set_observer(f.ctx, e, &o) == AGES_OK);
    f.at(e, 2026, 3, 1, 15.5);
    return f.frame(e);
}

void space_invariance()
{
    Fixture a(test::kZUpRight), b(test::kYUpLeft);
    const ages_ephem_frame fa = frame_of(a), fb = frame_of(b);
    const ages_vec3 va[5] = { fa.sun.direction, fa.moon.direction, fa.star_x, fa.star_y, fa.star_z };
    const ages_vec3 vb[5] = { fb.sun.direction, fb.moon.direction, fb.star_x, fb.star_y, fb.star_z };
    for (int i = 0; i < 5; ++i) {
        double ca[3], cb[3];
        compass(a.space, va[i], ca);
        compass(b.space, vb[i], cb);
        for (int k = 0; k < 3; ++k) CHECK_NEAR(ca[k], cb[k], 1e-6);
    }
}

ages_ephem populate(const Fixture& f)
{
    const ages_ephem e = f.instance();
    f.at(e, 2026, 8, 12, 20.0);
    const ages_ephem_key curve[3] = { { 0, 0, 1, 1 }, { 12, 14, 1, 1 }, { 20, 22, 1, 1 } };
    CHECK(f.api->set_time_curve(f.ctx, e, curve, 3, AGES_EPHEM_INTERP_HERMITE) == AGES_OK);
    ages_ephem_channel_desc c = {};
    c.size = sizeof(c);
    c.version = 1;
    c.id = 7;
    c.kind = AGES_EPHEM_CHANNEL_KEYS;
    c.interp = AGES_EPHEM_INTERP_LINEAR;
    c.keys.data = curve;
    c.keys.count = 3;
    c.keys.stride = sizeof(ages_ephem_key);
    CHECK(f.api->channel_set(f.ctx, e, &c) == AGES_OK);
    const ages_ephem_override o = { 7, 3.0f };
    ages_ephem_modifier_desc m = {};
    m.size = sizeof(m);
    m.version = 1;
    m.id = 9;
    m.mode = AGES_EPHEM_MODIFIER_GLOBAL;
    m.blend_time_s = 4.0f;
    m.overrides.data = &o;
    m.overrides.count = 1;
    m.overrides.stride = sizeof(o);
    CHECK(f.api->modifier_set(f.ctx, e, &m) == AGES_OK);
    CHECK(f.api->advance(f.ctx, e, 1.0) == AGES_OK);
    return e;
}

void state_roundtrip()
{
    Fixture a, b;
    const ages_ephem e = populate(a);
    const std::vector<unsigned char> blob = a.save();
    CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(b.save() == blob);
    for (int i = 0; i < 4; ++i) {
        const ages_ephem_frame fa = a.frame(e), fb = b.frame(e);
        CHECK(memcmp(&fa, &fb, sizeof(fa)) == 0);
        const uint32_t id = 7;
        float va = 0, vb = 1;
        CHECK(a.api->sample_channels(a.ctx, e, &id, 1, &va, nullptr) == AGES_OK);
        CHECK(b.api->sample_channels(b.ctx, e, &id, 1, &vb, nullptr) == AGES_OK);
        CHECK(va == vb);
        CHECK(a.api->advance(a.ctx, e, 1.0) == AGES_OK);
        CHECK(b.api->advance(b.ctx, e, 1.0) == AGES_OK);
    }
    CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_ERR_STATE);
}

// Damages the blob and repairs its CRC, so the parser itself is exercised.
void fuzz_state()
{
    Fixture a;
    populate(a);
    const std::vector<unsigned char> blob = a.save();
    uint32_t rng = 0x9E3779B9u;
    auto next = [&rng] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    };
    Fixture b;
    for (int round = 0; round < 3000; ++round) {
        std::vector<unsigned char> bad = blob;
        const int flips = 1 + int(next() % 4);
        for (int i = 0; i < flips; ++i) bad[sizeof(ages_state_header) + next() % (bad.size() - sizeof(ages_state_header))] ^= static_cast<unsigned char>(1u << (next() % 8));
        if (round % 5 == 0) bad.resize(next() % bad.size());
        if (bad.size() > sizeof(ages_state_header)) {
            const uint32_t crc = ages::crc32(bad.data() + sizeof(ages_state_header), bad.size() - sizeof(ages_state_header));
            memcpy(bad.data() + offsetof(ages_state_header, crc32), &crc, sizeof(crc));
            const uint64_t total = bad.size();
            memcpy(bad.data() + offsetof(ages_state_header, total_size), &total, sizeof(total));
        }
        if (b.desc->state_load(b.ctx, bad.data(), bad.size()) == AGES_OK) {
            b.desc->shutdown(b.ctx);  // loaded: start again from an empty context
            b.ctx = nullptr;
            CHECK(b.desc->init(&b.host, &b.ctx) == AGES_OK);
        }
    }
    CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
}

}  // namespace

int main()
{
    test::section("space_invariance", [] { space_invariance(); });
    test::section("state_roundtrip", [] { state_roundtrip(); });
    test::section("fuzz_state", [] { fuzz_state(); });
    CHECK(test::g_live == 0);
    return test::done();
}
