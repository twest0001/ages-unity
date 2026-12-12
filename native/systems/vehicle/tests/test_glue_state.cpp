// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The state blob: byte-identical round trip, a loaded context that continues
// bit for bit, and damaged blobs.

#include <math.h>

#include "test_glue_util.hpp"

using namespace glue;

namespace {

struct Random { // splitmix64
    uint64_t s;
    uint64_t u64()
    {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    uint32_t below(uint32_t n) { return n ? static_cast<uint32_t>(u64() % n) : 0; }
};

void drive(Rig& rig, uint32_t frame)
{
    for (uint32_t i = 0; i < rig.inputs.size(); ++i) {
        ages_vehicle_input& in = rig.inputs[i];
        in = {};
        in.throttle = (frame + i) % 7 < 4 ? 0.8f : 0.0f;
        in.steering = 0.25f * float(int((frame + i) % 5) - 2);
        in.flags = (frame + i) % 11 == 0 ? AGES_VEHICLE_INPUT_GEAR_UP : 0u;
        rig.bodies[i].transform.pos = at(rig.space, 0.05f * float(frame), 3.0f * float(i + 1), 0.4f);
        rig.bodies[i].center_of_mass = rig.bodies[i].transform.pos;
    }
    rig.step();
}

// Two worlds in different spaces with live, destroyed and re-created vehicles,
// external torques and undrained events.
struct Scene {
    Rig a, b;
    explicit Scene(ages_plugin_ctx* ctx) : a(ctx, y_up_left()), b(ctx, z_up_right())
    {
        for (uint32_t i = 0; i < 5; ++i)
            a.add(i == 2 ? 6 : 4, 100 + i);
        b.add(0, 200);
        b.add(4, 201);
        CHECK(api()->vehicle_destroy(ctx, a.world, a.handles[1]) == AGES_OK);
        a.handles.erase(a.handles.begin() + 1);
        a.inputs.erase(a.inputs.begin() + 1);
        a.bodies.erase(a.bodies.begin() + 1);
        a.add(4, 150); // takes the freed slot
        const float torques[4] = { 100, 200, 300, 400 };
        CHECK(api()->vehicle_set_wheel_torques(ctx, b.world, b.handles[1], torques, torques, 4) == AGES_OK);
        for (uint32_t f = 0; f < 25; ++f) {
            drive(a, f);
            drive(b, f);
        }
    }
};

ages_plugin_ctx* fresh()
{
    ages_plugin_ctx* ctx = nullptr;
    CHECK(plugin()->init(host(), &ctx) == AGES_OK);
    return ctx;
}

void round_trip()
{
    Context c;
    Scene scene(c.ctx);
    const Bytes blob = save_state(c.ctx);

    Context other;
    CHECK(plugin()->state_load(other.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(save_state(other.ctx) == blob);
    CHECK(plugin()->state_load(other.ctx, blob.data(), blob.size()) == AGES_ERR_STATE);

    // The same drive in both contexts, handles unchanged: identical outputs.
    for (uint32_t which = 0; which < 2; ++which) {
        Rig& src = which ? scene.b : scene.a;
        Rig dst = src;
        dst.ctx = other.ctx;
        for (uint32_t f = 25; f < 45; ++f) {
            drive(src, f);
            drive(dst, f);
            CHECK(memcmp(src.forces.data(), dst.forces.data(), src.forces.size() * sizeof(src.forces[0])) == 0);
            CHECK(memcmp(src.wheels.data(), dst.wheels.data(), src.wheels.size() * sizeof(src.wheels[0])) == 0);
        }
    }
    CHECK(save_state(other.ctx) == save_state(c.ctx));

    // The next handles match too: the free lists came back.
    const Setup setup(scene.a.space);
    ages_vehicle_handle x = {}, y = {};
    CHECK(api()->vehicle_create(c.ctx, scene.a.world, &setup.desc, 1, &x) == AGES_OK);
    CHECK(api()->vehicle_create(other.ctx, scene.a.world, &setup.desc, 1, &y) == AGES_OK);
    CHECK(x.id == y.id);

    // An empty context round-trips as well.
    Context empty, loaded;
    const Bytes nothing = save_state(empty.ctx);
    CHECK(plugin()->state_load(loaded.ctx, nothing.data(), nothing.size()) == AGES_OK);
    CHECK(save_state(loaded.ctx) == nothing);
}

void reseal(Bytes& blob)
{
    if (blob.size() < sizeof(ages_state_header)) return;
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof h);
    h.total_size = blob.size();
    h.crc32 = ages::crc32(blob.data() + sizeof h, blob.size() - sizeof h);
    memcpy(blob.data(), &h, sizeof h);
}

Bytes damage(const Bytes& in, Random& rng)
{
    Bytes b = in;
    if (rng.below(2) == 0) {
        b.resize(rng.below(static_cast<uint32_t>(b.size())));
        return b;
    }
    const uint32_t edits = 1 + rng.below(4);
    for (uint32_t i = 0; i < edits; ++i) {
        const uint32_t at_byte = rng.below(static_cast<uint32_t>(b.size() - 3));
        if (rng.below(2)) {
            b[at_byte] = static_cast<uint8_t>(b[at_byte] ^ (1u << rng.below(8)));
        } else {
            static const uint32_t words[] = { 0, 1, 2, 7, 16, 17, 64, 65535, 0x7FC00000u, 0x7FFFFFFFu, 0x80000000u,
                                              0xFFFFFFFFu };
            const uint32_t w = rng.below(2) ? words[rng.below(12)] : static_cast<uint32_t>(rng.u64());
            memcpy(&b[at_byte & ~3u], &w, 4);
        }
    }
    if (b == in) b[b.size() - 1] ^= 1;
    return b;
}

void corrupt()
{
    Context c;
    Scene scene(c.ctx);
    const Bytes blob = save_state(c.ctx);
    Context blank;
    const Bytes empty = save_state(blank.ctx);

    // A damaged blob never loads: the checksum or a header check catches it.
    Random rng{ 1 };
    ages_plugin_ctx* ctx = fresh();
    for (uint32_t i = 0; i < 10000; ++i) {
        const Bytes bad = damage(blob, rng);
        const ages_result r = plugin()->state_load(ctx, bad.data() ? bad.data() : blob.data(), bad.size());
        if (r != AGES_ERR_CORRUPT_DATA && r != AGES_ERR_VERSION) {
            printf("  damaged blob %u loaded with %d\n", i, int(r));
            CHECK(false);
            break;
        }
    }
    CHECK(save_state(ctx) == empty);

    // With the checksum repaired the parser itself has to cope. It may accept
    // an edit to a plain number; otherwise the context stays empty and usable.
    uint32_t accepted = 0;
    for (uint32_t i = 0; i < 10000; ++i) {
        Bytes bad = damage(blob, rng);
        reseal(bad);
        const ages_result r = plugin()->state_load(ctx, bad.data() ? bad.data() : blob.data(), bad.size());
        if (r == AGES_OK) {
            ++accepted;
            Rig a = scene.a;
            a.ctx = ctx;
            if (a.begin() == AGES_OK && a.query(0, static_cast<uint32_t>(a.handles.size())) == AGES_OK) {
                a.trace(0, a.wheel_total);
                a.simulate(0, static_cast<uint32_t>(a.handles.size()));
                a.end();
            }
            plugin()->shutdown(ctx);
            ctx = fresh();
        } else {
            CHECK(r == AGES_ERR_CORRUPT_DATA || r == AGES_ERR_VERSION || r == AGES_ERR_OUT_OF_MEMORY);
            if (i % 97 == 0) CHECK(save_state(ctx) == empty);
        }
    }
    printf("  %u of 10000 resealed edits changed only plain values\n", accepted);
    CHECK(plugin()->state_load(ctx, blob.data(), blob.size()) == AGES_OK);
    plugin()->shutdown(ctx);

    // Specific damage.
    auto load_of = [&](Bytes bad, bool fix = true) {
        if (fix) reseal(bad);
        Context t;
        return plugin()->state_load(t.ctx, bad.data(), bad.size());
    };
    Bytes bad = blob;
    bad[0] ^= 1;
    CHECK(load_of(bad, false) == AGES_ERR_CORRUPT_DATA);
    bad = blob;
    ages_state_header h;
    memcpy(&h, bad.data(), sizeof h);
    h.schema = 2;
    memcpy(bad.data(), &h, sizeof h);
    CHECK(load_of(bad) == AGES_ERR_VERSION);
    bad = blob;
    h.schema = 1;
    h.chunk_count = 1; // the vehicles, dynamic and event chunks go missing
    memcpy(bad.data(), &h, sizeof h);
    CHECK(load_of(bad) == AGES_ERR_CORRUPT_DATA);
    CHECK(plugin()->state_load(c.ctx, nullptr, 0) == AGES_ERR_INVALID_ARG);
}

// A vehicle saved asleep reads the same in the loaded context.
void asleep_round_trip()
{
    Context c;
    Rig rig(c.ctx, ue_like());
    const ages_vehicle_handle car = rig.add();
    for (uint32_t f = 0; f < 60; ++f)
        rig.step();
    CHECK(rig.forces[0].flags == AGES_VEHICLE_FORCE_ASLEEP);
    const Bytes blob = save_state(c.ctx);
    Context other;
    CHECK(plugin()->state_load(other.ctx, blob.data(), blob.size()) == AGES_OK);
    Rig loaded = rig;
    loaded.ctx = other.ctx;
    rig.step();
    loaded.step();
    CHECK(memcmp(rig.wheels.data(), loaded.wheels.data(), rig.wheels.size() * sizeof(rig.wheels[0])) == 0);
    ages_vehicle_telemetry a = {}, b = {};
    a.size = b.size = sizeof a;
    a.version = b.version = AGES_VEHICLE_TELEMETRY_VERSION;
    CHECK(api()->vehicle_get_telemetry(c.ctx, rig.world, car, &a) == AGES_OK);
    CHECK(api()->vehicle_get_telemetry(other.ctx, rig.world, car, &b) == AGES_OK);
    CHECK(memcmp(&a, &b, sizeof a) == 0);
}

// Every allocation of a load fails in turn: it reports it and leaves the context
// empty (ASan watches the clean-up of the half-built state).
void load_out_of_memory()
{
    Context c;
    Scene scene(c.ctx);
    const Bytes blob = save_state(c.ctx);
    Context blank;
    const Bytes empty = save_state(blank.ctx);

    bool loaded = false;
    for (long budget = 0; budget < 2000 && !loaded; ++budget) {
        Context t;
        g_alloc_budget = budget;
        const ages_result r = plugin()->state_load(t.ctx, blob.data(), blob.size());
        g_alloc_budget = -1;
        loaded = r == AGES_OK;
        if (!loaded) {
            CHECK(r == AGES_ERR_OUT_OF_MEMORY);
            CHECK(save_state(t.ctx) == empty);
        }
    }
    CHECK(loaded);
}

} // namespace

int main()
{
    section("vehicle glue state: round trip and continuation", round_trip);
    section("vehicle glue state: damaged blobs", corrupt);
    section("vehicle glue state: asleep round trip", asleep_round_trip);
    section("vehicle glue state: load out of memory", load_out_of_memory);
    section("vehicle glue state: nothing leaks", [] { CHECK(g_live == 0); });
    return result();
}
