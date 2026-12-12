// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The step pipeline: wheel layout, results that do not depend on how the range
// calls are split, committed READ data, events and the bounded event queue.

#include <thread>

#include "test_glue_util.hpp"

using namespace glue;

namespace {

// The same drive, with the range calls split three ways.
enum class Split { Whole, PerSlot, Threads };

struct Record {
    Bytes bytes;
    void add(const void* data, size_t size)
    {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        bytes.insert(bytes.end(), p, p + size);
    }
};

Record drive(Split split)
{
    Context c;
    Rig rig(c.ctx, y_up_left());
    for (uint32_t i = 0; i < 9; ++i)
        rig.add(i % 3 == 2 ? 6 : 4, i);
    Record record;
    for (uint32_t frame = 0; frame < 60; ++frame) {
        for (uint32_t i = 0; i < rig.inputs.size(); ++i) {
            ages_vehicle_input& in = rig.inputs[i];
            in = {};
            in.throttle = (frame + i * 5) % 40 < 20 ? 0.6f : 0.0f;
            in.steering = (frame / 20) % 2 ? 0.3f : -0.1f * float(i % 3);
            in.flags = frame == 10 + i ? AGES_VEHICLE_INPUT_GEAR_UP : 0u;
            rig.bodies[i].transform.pos = at(rig.space, 0.1f * float(frame), 3.0f * float(i), 0.4f + 0.001f * float(i));
            rig.bodies[i].center_of_mass = rig.bodies[i].transform.pos;
        }
        CHECK(rig.begin() == AGES_OK);
        const uint32_t n = static_cast<uint32_t>(rig.handles.size());
        if (split == Split::Whole) {
            CHECK(rig.query(0, n) == AGES_OK);
            rig.trace(0, rig.wheel_total);
            CHECK(rig.simulate(0, n) == AGES_OK);
        } else if (split == Split::PerSlot) {
            for (uint32_t i = n; i-- > 0;)
                CHECK(rig.query(i, i + 1) == AGES_OK);
            rig.trace(0, rig.wheel_total);
            for (uint32_t i = n; i-- > 0;)
                CHECK(rig.simulate(i, i + 1) == AGES_OK);
        } else {
            auto parallel = [&](auto&& f) {
                std::vector<std::thread> threads;
                for (uint32_t t = 0; t < 4; ++t)
                    threads.emplace_back([&, t] { f(n * t / 4, n * (t + 1) / 4); });
                for (std::thread& th : threads)
                    th.join();
            };
            parallel([&](uint32_t b, uint32_t e) { CHECK(rig.query(b, e) == AGES_OK); });
            rig.trace(0, rig.wheel_total);
            parallel([&](uint32_t b, uint32_t e) { CHECK(rig.simulate(b, e) == AGES_OK); });
        }
        CHECK(rig.end() == AGES_OK);
        record.add(rig.queries.data(), rig.queries.size() * sizeof(rig.queries[0]));
        record.add(rig.forces.data(), rig.forces.size() * sizeof(rig.forces[0]));
        record.add(rig.wheels.data(), rig.wheels.size() * sizeof(rig.wheels[0]));
        ages_vehicle_event events[64];
        uint32_t count = 0;
        CHECK(api()->events_drain(c.ctx, rig.world, events, 64, &count) == AGES_OK);
        record.add(events, count * sizeof(events[0]));
    }
    return record;
}

void range_split()
{
    const Record whole = drive(Split::Whole);
    CHECK(!whole.bytes.empty());
    CHECK(drive(Split::PerSlot).bytes == whole.bytes);
    CHECK(drive(Split::Threads).bytes == whole.bytes);
}

void layout_and_reads()
{
    Context c;
    Rig rig(c.ctx, ue_like());
    const ages_vehicle_handle car = rig.add(4);
    rig.add(6);
    rig.add(0);
    CHECK(rig.begin() == AGES_OK);
    CHECK(rig.first[0] == 0 && rig.first[1] == 4 && rig.first[2] == 10 && rig.wheel_total == 10);
    CHECK(rig.query(0, 3) == AGES_OK);
    for (uint32_t w = 0; w < rig.wheel_total; ++w) {
        // Traces start above the wheel and run down (host Z here).
        CHECK(rig.queries[w].direction.z < -0.99f && rig.queries[w].distance > 0.0f);
    }
    rig.trace(0, rig.wheel_total);
    CHECK(rig.simulate(0, 3) == AGES_OK);

    // Before step_end the READ calls still show the rest state.
    ages_vehicle_wheel_state wheels[4];
    uint32_t n = 0;
    CHECK(api()->vehicle_get_wheels(c.ctx, rig.world, car, wheels, 4, &n) == AGES_OK);
    CHECK((wheels[0].flags & AGES_VEHICLE_WHEEL_STATE_IN_CONTACT) == 0);
    const Setup rest(rig.space);
    for (uint32_t w = 0; w < 4; ++w)
        CHECK(memcmp(&wheels[w].local.pos, &rest.wheels[w].position, sizeof(ages_vec3)) == 0);
    CHECK(rig.end() == AGES_OK);
    CHECK(api()->vehicle_get_wheels(c.ctx, rig.world, car, wheels, 4, &n) == AGES_OK);
    CHECK(memcmp(wheels, rig.wheels.data(), sizeof wheels) == 0);
    CHECK((wheels[0].flags & AGES_VEHICLE_WHEEL_STATE_IN_CONTACT) != 0 && wheels[0].surface == 7);
    CHECK(wheels[0].local.scale.x == 1.0f);
    ages_vehicle_telemetry t = {};
    t.size = sizeof t;
    t.version = AGES_VEHICLE_TELEMETRY_VERSION;
    CHECK(api()->vehicle_get_telemetry(c.ctx, rig.world, car, &t) == AGES_OK);
    CHECK(t.size == sizeof t && t.wheel_count == 4);

    // simulate_range may skip the wheel states.
    CHECK(rig.begin() == AGES_OK);
    CHECK(rig.query(0, 3) == AGES_OK);
    rig.trace(0, rig.wheel_total);
    const ages_cview hits = rig.hit_view();
    const ages_view forces = rig.force_view();
    CHECK(api()->simulate_range(c.ctx, rig.world, 0, 3, &hits, &forces, nullptr) == AGES_OK);
    CHECK(rig.end() == AGES_OK);
    CHECK(rig.wheels[0].flags == 0);
}

uint32_t drain(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_event* out, uint32_t capacity)
{
    uint32_t n = 0;
    CHECK(api()->events_drain(ctx, world, out, capacity, &n) == AGES_OK);
    return n;
}

// A manual box that shifts at once: a gear request is a gear change on the same
// step, and nothing else changes gear while the throttle is closed.
void manual_box(Setup& s)
{
    s.transmission.type = AGES_VEHICLE_TRANSMISSION_MANUAL;
    s.transmission.flags = 0;
    s.transmission.gear_change_time = 0.0f;
}

void events()
{
    Context c;
    Rig rig(c.ctx, ue_like());
    const ages_vehicle_handle car = rig.add(4, 77, manual_box);
    ages_vehicle_event e[32];

    rig.inputs[0].flags = AGES_VEHICLE_INPUT_GEAR_UP;
    rig.step();
    uint32_t n = drain(c.ctx, rig.world, e, 32);
    CHECK(n == 5);
    CHECK(e[0].kind == AGES_VEHICLE_EVENT_GEAR_CHANGED && e[0].from_gear + 1 == e[0].to_gear);
    for (uint32_t w = 0; w < 4 && n == 5; ++w) {
        CHECK(e[1 + w].kind == AGES_VEHICLE_EVENT_WHEEL_CONTACT_BEGIN && e[1 + w].wheel == w);
        CHECK(e[1 + w].vehicle.id == car.id && e[1 + w].user == 77 && e[1 + w].surface == 7 + w % 3);
    }

    // Lifted off the ground: contacts end and report the surface they left.
    rig.inputs[0].flags = 0;
    rig.bodies[0].transform.pos = at(rig.space, 0.0f, 3.0f, 10.0f);
    rig.step();
    n = drain(c.ctx, rig.world, e, 32);
    CHECK(n == 4);
    for (uint32_t w = 0; w < 4 && n == 4; ++w)
        CHECK(e[w].kind == AGES_VEHICLE_EVENT_WHEEL_CONTACT_END && e[w].wheel == w && e[w].surface == 7 + w % 3);

    // Back on its wheels: sleeps once after enough idle steps, then wakes.
    rig.bodies[0].transform.pos = at(rig.space, 0.0f, 3.0f, 0.4f);
    uint32_t slept = 0;
    for (uint32_t i = 0; i < 40; ++i)
        rig.step();
    n = drain(c.ctx, rig.world, e, 32);
    for (uint32_t i = 0; i < n; ++i)
        slept += e[i].kind == AGES_VEHICLE_EVENT_SLEEP;
    CHECK(slept == 1);
    CHECK(rig.forces[0].flags == AGES_VEHICLE_FORCE_ASLEEP);
    rig.inputs[0].throttle = 1.0f;
    rig.step();
    n = drain(c.ctx, rig.world, e, 32);
    CHECK(n == 1 && e[0].kind == AGES_VEHICLE_EVENT_WAKE);
    CHECK(rig.forces[0].flags == AGES_VEHICLE_FORCE_WAKE);

    // Draining in pieces keeps the order.
    rig.inputs[0].flags = AGES_VEHICLE_INPUT_GEAR_UP;
    rig.step();
    rig.inputs[0].flags = AGES_VEHICLE_INPUT_GEAR_DOWN;
    rig.step();
    CHECK(drain(c.ctx, rig.world, e, 1) == 1 && e[0].from_gear + 1 == e[0].to_gear);
    CHECK(drain(c.ctx, rig.world, e, 32) == 1 && e[0].from_gear - 1 == e[0].to_gear);
    CHECK(drain(c.ctx, rig.world, nullptr, 0) == 0);
}

void queue_overflow()
{
    Context c;
    Rig rig(c.ctx, ue_like(), 3);
    rig.add(4, 0, manual_box);
    const long warnings = g_warnings;
    rig.inputs[0].flags = AGES_VEHICLE_INPUT_GEAR_UP;
    rig.step(); // five events into three places
    CHECK(g_warnings == warnings + 1);
    ages_vehicle_event e[8];
    const uint32_t n = drain(c.ctx, rig.world, e, 8);
    CHECK(n == 3);
    for (uint32_t i = 0; i < n; ++i) // the oldest two were dropped
        CHECK(e[i].kind == AGES_VEHICLE_EVENT_WHEEL_CONTACT_BEGIN && e[i].wheel == i + 1);
}

} // namespace

int main()
{
    section("vehicle glue step: layout and READ data", layout_and_reads);
    section("vehicle glue step: range split independence", range_split);
    section("vehicle glue step: events", events);
    section("vehicle glue step: event queue overflow", queue_overflow);
    section("vehicle glue step: nothing leaks", [] { CHECK(g_live == 0); });
    return result();
}
