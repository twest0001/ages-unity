// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// API minor 1: runtime pins (forces, moving targets, breaking, re-arming), tearing
// (stretch tears, replay on another instance, repair), particle write and the state
// round trip with pins and tears; then the cost of a 32 x 32 tarp under storm wind.
// Host: Z up, centimetres (cloth_abi.hpp), so forces read in kg cm / s^2.
#include <math.h>
#include <time.h>

#include <algorithm>

#include "tests/cloth_abi.hpp"

using namespace clt;

#if defined(__SANITIZE_ADDRESS__)
#define RUNTIME_TEST_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define RUNTIME_TEST_ASAN 1
#endif
#endif

namespace {

double now_ms()
{
    timespec t = {};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return double(t.tv_sec) * 1.e3 + double(t.tv_nsec) * 1.e-6;
}

ages_cloth_pin pin_at(const AbiCloth& c, int particle, float break_force = 0)
{
    ages_cloth_pin p = {};
    p.particle = uint32_t(particle);
    p.flags = AGES_CLOTH_PIN_ENABLED;
    const Vec3 at = c.sheet.positions[size_t(particle)];
    p.target = ages_vec3{at.x, at.y, at.z};
    p.strength = 1;
    p.break_force = break_force;
    return p;
}

std::vector<ages_cloth_pin> corners(const AbiCloth& c, int n)
{
    return {pin_at(c, 0), pin_at(c, n - 1), pin_at(c, n * (n - 1)), pin_at(c, n * n - 1)};
}

std::vector<ages_cloth_pin_state> states(AbiCloth& c, int i = 0)
{
    std::vector<ages_cloth_pin_state> s(AGES_CLOTH_MAX_PINS);
    uint32_t n = 0;
    CHECK(c.api->instance_read_pins(c.ctx, c.instances[size_t(i)], s.data(), uint32_t(s.size()), &n) == AGES_OK);
    s.resize(n);
    return s;
}

std::vector<ages_vec3> particles(AbiCloth& c, int i = 0)
{
    std::vector<ages_vec3> out(size_t(c.sheet.n * c.sheet.n));
    const ages_view v = {out.data(), out.size(), uint32_t(sizeof(ages_vec3)), 0};
    uint32_t n = 0;
    CHECK(c.api->instance_read_particles(c.ctx, c.instances[size_t(i)], AGES_CLOTH_SPACE_WORLD, &v, nullptr, &n) == AGES_OK);
    return out;
}

std::vector<ages_cloth_tear> tears(AbiCloth& c, int i = 0)
{
    uint32_t total = 0;
    CHECK(c.api->instance_read_tears(c.ctx, c.instances[size_t(i)], 0, nullptr, 0, &total) == AGES_OK);
    std::vector<ages_cloth_tear> out(total);
    CHECK(c.api->instance_read_tears(c.ctx, c.instances[size_t(i)], 0, out.data(), total, &total) == AGES_OK);
    return out;
}

void set_pins(AbiCloth& c, const std::vector<ages_cloth_pin>& pins, int i = 0)
{
    CHECK(c.api->instance_set_pins(c.ctx, c.instances[size_t(i)], pins.data(), uint32_t(pins.size())) == AGES_OK);
}

float length(const ages_vec3& v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }
float dist(const ages_vec3& a, const ages_vec3& b) { return length(ages_vec3{a.x - b.x, a.y - b.y, a.z - b.z}); }

// Four rigid corner pins carry the sheet's weight; a pin follows its moving target.
void pins_hold_and_follow()
{
    const int n = 16;
    AbiCloth c(n, 2, false);
    c.spawn(1);
    std::vector<ages_cloth_pin> pins = corners(c, n);
    set_pins(c, pins);
    for (int s = 0; s < 600; ++s) c.step();
    double fz = 0, peak = 0;
    const int avg = 60;
    for (int s = 0; s < avg; ++s) {
        c.step();
        for (const ages_cloth_pin_state& st : states(c)) {
            CHECK(st.flags == AGES_CLOTH_PIN_STATE_HOLDING);
            CHECK(st.force.z > 0);   // the pins push up on the cloth
            fz += st.force.z;
            peak = std::max(peak, double(st.peak));
        }
    }
    fz /= avg;
    const double weight = double(n * n) * 0.001 * 980.665;
    printf("pins: four corners carry %.2f of a %.2f kg cm/s^2 weight (peak substep %.2f)\n", fz, weight, peak);
    CHECK(fabs(fz / weight - 1.0) < 0.1);
    const std::vector<ages_cloth_pin_state> st = states(c);
    for (size_t k = 0; k < pins.size(); ++k) CHECK(dist(st[k].position, pins[k].target) < 0.05f);

    // Drag corner 0 50 cm along X over one second: it stays on its target.
    for (int s = 1; s <= 60; ++s) {
        pins[0].target.x = -50.f * float(s) / 60.f;
        set_pins(c, pins);
        c.step();
        CHECK(dist(states(c)[0].position, pins[0].target) < 0.5f);
    }
    CHECK(finite_state(c.sim(0)));

    // A pin with a free radius only pulls once the particle leaves it.
    pins[0].max_distance = 5;
    set_pins(c, pins);
    for (int s = 0; s < 120; ++s) c.step();
    const float d = dist(states(c)[0].position, pins[0].target);
    CHECK(d > 0.5f && d < 5.2f);
    printf("AGES-PASS pins hold the weight and follow their targets\n");
}

// break_force pops a pin; it stays released until re-armed.
void pins_break_and_rearm()
{
    const int n = 12;
    AbiCloth c(n, 2, false);
    c.spawn(1);
    std::vector<ages_cloth_pin> pins = corners(c, n);
    set_pins(c, pins);
    for (int s = 0; s < 300; ++s) c.step();
    const float held = length(states(c)[3].force);
    CHECK(held > 0);
    pins[3].break_force = held * 0.5f;
    set_pins(c, pins);
    c.step();
    std::vector<ages_cloth_pin_state> st = states(c);
    CHECK(st[3].flags == AGES_CLOTH_PIN_STATE_BROKE);
    CHECK(st[0].flags == AGES_CLOTH_PIN_STATE_HOLDING);
    const float z0 = st[3].position.z;
    set_pins(c, pins);   // sent again unchanged: stays released
    for (int s = 0; s < 30; ++s) c.step();
    st = states(c);
    CHECK(st[3].flags == AGES_CLOTH_PIN_STATE_RELEASED);
    CHECK(length(st[3].force) == 0);
    CHECK(st[3].position.z < z0 - 1.f);   // the corner fell
    pins[3].break_force = 0;
    pins[3].flags |= AGES_CLOTH_PIN_REARM;
    set_pins(c, pins);
    for (int s = 0; s < 120; ++s) c.step();
    st = states(c);
    CHECK(st[3].flags == AGES_CLOTH_PIN_STATE_HOLDING);
    CHECK(dist(st[3].position, pins[3].target) < 0.1f);

    // Unpinning: a slot without ENABLED does nothing; dropping slots shrinks the list.
    pins[1].flags = 0;
    set_pins(c, pins);
    c.step();
    CHECK(states(c)[1].flags == 0);
    pins.resize(2);
    set_pins(c, pins);
    CHECK(states(c).size() == 2);
    printf("AGES-PASS pins break under load and re-arm\n");
}

void pins_on_kinematic_and_validation()
{
    AbiCloth c(8, 2);   // corners 0 and 7 kinematic
    c.spawn(1);
    std::vector<ages_cloth_pin> pins = {pin_at(c, 0), pin_at(c, 20)};
    set_pins(c, pins);
    c.step();
    std::vector<ages_cloth_pin_state> st = states(c);
    CHECK(st[0].flags == AGES_CLOTH_PIN_STATE_KINEMATIC);
    CHECK(st[1].flags == AGES_CLOTH_PIN_STATE_HOLDING);

    ages_cloth_pin bad = pin_at(c, 3);
    bad.strength = 0;
    CHECK(c.api->instance_set_pins(c.ctx, c.instances[0], &bad, 1) == AGES_ERR_INVALID_ARG);
    bad = pin_at(c, 3);
    bad.particle = 64;
    CHECK(c.api->instance_set_pins(c.ctx, c.instances[0], &bad, 1) == AGES_ERR_INVALID_ARG);
    bad = pin_at(c, 3);
    bad.max_distance = -1;
    CHECK(c.api->instance_set_pins(c.ctx, c.instances[0], &bad, 1) == AGES_ERR_INVALID_ARG);
    std::vector<ages_cloth_pin> many(AGES_CLOTH_MAX_PINS + 1, pin_at(c, 3));
    CHECK(c.api->instance_set_pins(c.ctx, c.instances[0], many.data(), uint32_t(many.size())) == AGES_ERR_INVALID_ARG);
    CHECK(states(c).size() == 2);   // a refused call changes nothing
    ages_cloth_pin_state one;
    uint32_t count = 0;
    CHECK(c.api->instance_read_pins(c.ctx, c.instances[0], &one, 1, &count) == AGES_ERR_BUFFER_TOO_SMALL && count == 2);

    ages_cloth_tearing t = {sizeof t, AGES_CLOTH_DESC_VERSION, 0.5f, 0, 0, 0};
    CHECK(c.api->instance_set_tearing(c.ctx, c.instances[0], &t) == AGES_ERR_INVALID_ARG);
    t.stretch_limit = 1.5f;
    t.max_per_step = AGES_CLOTH_MAX_TEARS_PER_STEP + 1;
    CHECK(c.api->instance_set_tearing(c.ctx, c.instances[0], &t) == AGES_ERR_INVALID_ARG);
    const uint32_t not_edge[2] = {0, 63};
    CHECK(c.api->instance_tear_edges(c.ctx, c.instances[0], not_edge, 1) == AGES_ERR_INVALID_ARG);
    printf("AGES-PASS pins on kinematic particles do nothing; bad input is refused\n");
}

int torn_masks(Instance& sim)
{
    int off = 0;
    for (uint32_t i = 0; i < sim.constraints.edge.off.size(); ++i) off += sim.constraints.edge.off[i];
    for (uint32_t i = 0; i < sim.constraints.area.off.size(); ++i) off += sim.constraints.area.off[i];
    for (uint32_t i = 0; i < sim.constraints.bending.off.size(); ++i) off += sim.constraints.bending.off[i];
    for (uint32_t i = 0; i < sim.constraints.elements.off.size(); ++i) off += sim.constraints.elements.off[i];
    return off;
}

// Pull one corner far away: edges past the limit tear, at most max_per_step a step.
void tearing()
{
    const int n = 12;
    AbiCloth c(n, 2, false);
    c.spawn(2);
    std::vector<ages_cloth_pin> pins = corners(c, n);
    set_pins(c, pins);
    for (int s = 0; s < 300; ++s) c.step();
    double mean = 0, worst = 0;
    edge_strain(c.sim(0), mean, worst);
    // Tear well above what hanging does, so only the drag below tears.
    const float limit = float(1.0 + 1.5 * worst > 1.5 ? 1.0 + 1.5 * worst : 1.5);
    ages_cloth_tearing t = {sizeof t, AGES_CLOTH_DESC_VERSION, limit, 4, 0, 0};
    CHECK(c.api->instance_set_tearing(c.ctx, c.instances[0], &t) == AGES_OK);
    for (int s = 0; s < 120; ++s) c.step();
    CHECK(tears(c).empty());   // hanging under its weight tears nothing
    uint32_t seen = 0;
    for (int s = 1; s <= 60; ++s) {
        pins[0].target.x = -400.f * float(s) / 60.f;
        set_pins(c, pins);
        c.step();
        const uint32_t now = uint32_t(tears(c).size());
        CHECK(now - seen <= 4);
        seen = now;
    }
    const std::vector<ages_cloth_tear> torn = tears(c);
    CHECK(!torn.empty());
    for (const ages_cloth_tear& e : torn) {
        CHECK(e.stretch > limit);
        CHECK(e.triangles[0] != AGES_CLOTH_INDEX_NONE || e.triangles[1] != AGES_CLOTH_INDEX_NONE);
    }
    CHECK(finite_state(c.sim(0)));
    CHECK(tears(c, 1).empty());   // the other instance is untouched
    printf("tearing: %zu edges tore past %.2f x rest while a corner was dragged 4 m (hanging worst strain %.3f)\n", torn.size(), double(limit), worst);

    // Replay on the second instance: same torn triangles and constraint masks.
    std::vector<uint32_t> pairs;
    for (const ages_cloth_tear& e : torn) pairs.insert(pairs.end(), {e.a, e.b});
    CHECK(c.api->instance_tear_edges(c.ctx, c.instances[1], pairs.data(), uint32_t(pairs.size() / 2)) == AGES_OK);
    const std::vector<ages_cloth_tear> replayed = tears(c, 1);
    CHECK(replayed.size() == torn.size());
    for (size_t i = 0; i < torn.size(); ++i) {
        CHECK(replayed[i].triangles[0] == torn[i].triangles[0] && replayed[i].triangles[1] == torn[i].triangles[1]);
        CHECK(replayed[i].stretch == 0);
    }
    CHECK(torn_masks(c.sim(0)) == torn_masks(c.sim(1)) && torn_masks(c.sim(0)) > 0);

    // State round trip keeps pins and tears and continues bit for bit.
    const std::vector<uint8_t> blob = c.save();
    AbiCloth loaded(n, 2, false);
    CHECK(loaded.desc->state_load(loaded.ctx, blob.data(), blob.size()) == AGES_OK);
    CHECK(loaded.save() == blob);
    loaded.instances = c.instances;
    loaded.items = c.items;
    loaded.bones = c.bones;
    loaded.results = c.results;
    for (int s = 0; s < 60; ++s) {
        c.step();
        loaded.step();
    }
    CHECK(loaded.save() == c.save());
    CHECK(tears(loaded).size() == tears(c).size());

    // Repair mends everything.
    t.flags = AGES_CLOTH_TEARING_REPAIR;
    CHECK(c.api->instance_set_tearing(c.ctx, c.instances[0], &t) == AGES_OK);
    CHECK(tears(c).empty() && torn_masks(c.sim(0)) == 0);
    printf("AGES-PASS edges tear past the stretch limit; replay, save/load and repair agree\n");
}

void write_particles()
{
    const int n = 10;
    AbiCloth a(n, 2), b(n, 2);
    a.spawn(1);
    b.spawn(1);
    std::vector<ages_vec3> p(size_t(n * n));
    const ages_cview pv = {p.data(), p.size(), uint32_t(sizeof(ages_vec3)), 0};
    CHECK(b.api->instance_write_particles(b.ctx, b.instances[0], AGES_CLOTH_SPACE_WORLD, &pv, nullptr) == AGES_ERR_STATE);
    for (int s = 0; s < 90; ++s) a.step();
    b.step();
    const std::vector<ages_vec3> shape = particles(a);
    std::copy(shape.begin(), shape.end(), p.begin());   // pv views p's storage
    CHECK(b.api->instance_write_particles(b.ctx, b.instances[0], AGES_CLOTH_SPACE_WORLD, &pv, nullptr) == AGES_OK);
    const std::vector<ages_vec3> got = particles(b);
    for (size_t i = 0; i < p.size(); ++i)
        if (b.sim(0).inv_m[uint32_t(i)] != 0) CHECK(dist(got[i], p[i]) < 1e-4f);
    const ages_cview shorter = {p.data(), p.size() - 1, uint32_t(sizeof(ages_vec3)), 0};
    CHECK(b.api->instance_write_particles(b.ctx, b.instances[0], AGES_CLOTH_SPACE_WORLD, &shorter, nullptr)
          == AGES_ERR_INVALID_ARG);
    b.step();
    CHECK(finite_state(b.sim(0)));
    printf("AGES-PASS particle write puts another instance into the same shape\n");
}

// The cost a game pays: a 32 x 32 tarp (1,024 particles, 2 cm cells scaled to a 3 m
// tarp) on four corner pins with tearing on, in gusting storm wind, serial.
void storm_cost()
{
    const int n = 32;
    const int frames = 600;
    double ms[2];
    size_t torn = 0;
    for (int mode = 0; mode < 2; ++mode) {
        AbiCloth c(n, 10, false);   // 3.1 m square
        c.spawn(1);
        c.items[0].velocity_scale = 1;
        if (mode == 1) {
            set_pins(c, corners(c, n));
            ages_cloth_tearing t = {sizeof t, AGES_CLOTH_DESC_VERSION, 2.0f, 0, 0, 0};
            CHECK(c.api->instance_set_tearing(c.ctx, c.instances[0], &t) == AGES_OK);
        }   // mode 0: the same sheet with no pins and no tearing (it falls free in the same wind)
        double total = 0;
        for (int s = 0; s < frames; ++s) {
            // 25 m/s storm with gusts and veer.
            const float g = 0.6f + 0.4f * sinf(float(s) * 0.37f) * sinf(float(s) * 0.11f);
            c.items[0].wind_velocity = ages_vec3{2500.f * g, 900.f * sinf(float(s) * 0.05f), 300.f * cosf(float(s) * 0.23f)};
            const double t0 = now_ms();
            const ages_cloth_step_frame f = c.frame();
            CHECK(c.api->step_range(c.ctx, &f, 0, 1, 0) == AGES_OK);
            total += now_ms() - t0;
        }
        ms[mode] = total / frames;
        CHECK(finite_state(c.sim(0)));
        if (mode == 1) torn = tears(c).size();
    }
    printf("cloth_api_runtime: 32x32 tarp in storm wind %.4f ms per step with 4 pins + tearing (%zu tears), "
           "%.4f ms without (target < 0.5 ms; this build%s)\n",
           ms[1], torn, ms[0],
#ifdef RUNTIME_TEST_ASAN
           " has ASan, so slower"
#else
           " is optimised"
#endif
    );
}

}  // namespace

int main()
{
    pins_hold_and_follow();
    pins_break_and_rearm();
    pins_on_kinematic_and_validation();
    tearing();
    write_particles();
    storm_cost();
    printf("AGES-PASS ages_cloth_api_runtime\n");
    return 0;
}
