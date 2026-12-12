// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// test_sim_state.cpp - VehicleSim determinism and memory: save/load, order and
// thread independence, no allocation after configure, and a wheel-less aero
// craft in trim.

#include <cmath>
#include <cstdlib>
#include <thread>

#include "test_sim_rig.hpp"
#include "epic/core/aerofoil.hpp"
#include "src/alloc.hpp"

using namespace sim_test;

namespace {

bool same(const Body& a, const Body& b)
{
    return std::memcmp(&a.pos, &b.pos, sizeof(a.pos)) == 0 && std::memcmp(&a.rot, &b.rot, sizeof(a.rot)) == 0
        && std::memcmp(&a.velocity, &b.velocity, sizeof(a.velocity)) == 0
        && std::memcmp(&a.omega, &b.omega, sizeof(a.omega)) == 0;
}

void save_load()
{
    static Rig a;
    static Rig b;
    if (!check(a.init() && b.init(), "save/load configure")) return;
    a.run(pedals(0.0f), 2.0f);
    a.run(pedals(1.0f, 0.0f, 0.2f), 4.0f); // mid drive, through a gear change
    SimDynamic saved;
    a.sim.save(&saved);
    if (!check(b.sim.load(saved) == AGES_OK, "load accepts a saved state")) return;
    b.body = a.body;

    bool forces_equal = true;
    for (int i = 0; i < 200; ++i) {
        const SimInput in = pedals(i < 150 ? 1.0f : 0.0f, i < 150 ? 0.0f : 0.5f, 0.2f);
        a.step(in);
        b.step(in);
        forces_equal &= std::memcmp(&a.forces, &b.forces, sizeof(a.forces)) == 0;
    }
    check(forces_equal, "200 steps after load: forces identical");
    check(same(a.body, b.body), "200 steps after load: body identical");
    SimDynamic end_a;
    SimDynamic end_b;
    a.sim.save(&end_a);
    b.sim.save(&end_b);
    check(std::memcmp(&end_a, &end_b, sizeof(end_a)) == 0, "200 steps after load: state identical");

    saved.wheel_count = 3;
    check(b.sim.load(saved) == AGES_ERR_INVALID_ARG, "load rejects a wrong wheel count");
}

constexpr int kVehicles = 8;

void step_vehicle(Rig& rig, int index, int step)
{
    const float throttle = 0.3f + 0.1f * static_cast<float>(index);
    const float steering = (index & 1) ? 0.05f * static_cast<float>(index) : -0.05f * static_cast<float>(index);
    rig.step(pedals(step < 20 ? 0.0f : throttle, 0.0f, steering));
}

void independence()
{
    static Rig forward[kVehicles];
    static Rig backward[kVehicles];
    static Rig threaded[kVehicles];
    bool ok = true;
    for (int i = 0; i < kVehicles; ++i) ok &= forward[i].init() && backward[i].init() && threaded[i].init();
    if (!check(ok, "independence configure")) return;

    constexpr int kSteps = 240;
    for (int s = 0; s < kSteps; ++s) {
        for (int i = 0; i < kVehicles; ++i) step_vehicle(forward[i], i, s);
        for (int i = kVehicles - 1; i >= 0; --i) step_vehicle(backward[i], i, s);
    }
    std::thread threads[4];
    for (int t = 0; t < 4; ++t) {
        threads[t] = std::thread([t] {
            for (int s = 0; s < kSteps; ++s) {
                for (int i = t; i < kVehicles; i += 4) step_vehicle(threaded[i], i, s);
            }
        });
    }
    for (std::thread& thread : threads) thread.join();

    bool order = true;
    bool jobs = true;
    for (int i = 0; i < kVehicles; ++i) {
        order &= same(forward[i].body, backward[i].body);
        jobs &= same(forward[i].body, threaded[i].body);
    }
    check(order, "two step orders identical");
    check(jobs, "4 threads identical");
}

struct Counter {
    int allocs = 0;
    int frees = 0;
};

void* AGES_CALL count_alloc(void* user, uint64_t size, uint64_t, uint32_t)
{
    ++static_cast<Counter*>(user)->allocs;
    return std::malloc(static_cast<size_t>(size));
}

void AGES_CALL count_free(void* user, void* ptr)
{
    ++static_cast<Counter*>(user)->frees;
    std::free(ptr);
}

void allocations()
{
    static Counter counter;
    static ages_host_api host = {};
    host.size = sizeof(host);
    host.version = AGES_HOST_API_VERSION;
    host.user = &counter;
    host.mem_alloc = count_alloc;
    host.mem_free = count_free;
    ages::vehicle::sim_alloc_bind(&host);
    {
        Rig* rig = new Rig();
        if (check(rig->init(), "alloc configure")) {
            const int after_configure = counter.allocs;
            check(after_configure > 0, "configure uses the host allocator", after_configure, 1);
            rig->run(pedals(1.0f, 0.0f, 0.1f), 5.0f);
            SimDynamic saved;
            rig->sim.save(&saved);
            rig->sim.load(saved);
            rig->sim.reset();
            rig->run(pedals(0.0f), 1.0f);
            check(counter.allocs == after_configure, "no allocation after configure", counter.allocs, after_configure);
        }
        delete rig;
    }
    check(counter.frees == counter.allocs, "every block freed", counter.frees, counter.allocs);
    ages::vehicle::sim_alloc_unbind();
}

// A craft with one fixed wing and one thruster, set to the speed at which the
// wing carries the weight and the thrust equal to the wing's drag.
void aero_craft()
{
    static Rig craft;
    static ages_vehicle_aerofoil_desc wing;
    static ages_vehicle_thruster_desc thruster;
    if (!check(sim_desc_defaults(AGES_VEHICLE_DEFAULTS_VEHICLE, &craft.sedan.desc, sizeof(craft.sedan.desc)) == AGES_OK
                   && sim_desc_defaults(AGES_VEHICLE_DEFAULTS_AEROFOIL, &wing, sizeof(wing)) == AGES_OK
                   && sim_desc_defaults(AGES_VEHICLE_DEFAULTS_THRUSTER, &thruster, sizeof(thruster)) == AGES_OK,
               "aero defaults")) {
        return;
    }
    constexpr float kMass = 1000.0f;
    const float weight_newtons = kMass * 9.8f;

    ages::vehicle::AerofoilConfig config;
    config.Area = 10.0f;
    config.Camber = 3.0f;
    config.StallAngle = 16.0f;
    const auto force_at = [&config](float speed) {
        ages::vehicle::Aerofoil foil(&config);
        return foil.GetForce(ages::vehicle::pose_identity(), ages::vehicle::vec3(speed, 0.0f, 0.0f), 10.0f, kDt);
    };
    config.UpAxis = {0.0f, 0.0f, 1.0f};
    if (force_at(50.0f).z <= 0.0f) config.UpAxis = {0.0f, 0.0f, -1.0f};
    if (!check(force_at(50.0f).z > 0.0f, "wing lifts upward", force_at(50.0f).z, 0.0)) return;

    float low = 1.0f;
    float high = 500.0f;
    for (int i = 0; i < 60; ++i) {
        const float mid = 0.5f * (low + high);
        (force_at(mid).z < weight_newtons ? low : high) = mid;
    }
    const float trim = 0.5f * (low + high); // m/s

    wing.offset = {0.0f, 0.0f, 0.0f};
    wing.up_axis = config.UpAxis;
    wing.area = config.Area;
    wing.camber = config.Camber;
    wing.stall_angle = config.StallAngle;
    wing.type = AGES_VEHICLE_AEROFOIL_FIXED;
    wing.lift_multiplier = 1.0f;
    wing.drag_multiplier = 1.0f;
    thruster.offset = {0.0f, 0.0f, 0.0f};
    thruster.axis = {1.0f, 0.0f, 0.0f};
    thruster.type = AGES_VEHICLE_THRUSTER_FIXED;
    thruster.max_thrust_force = -force_at(trim).x;
    craft.sedan.desc.aerofoils = &wing;
    craft.sedan.desc.aerofoil_count = 1;
    craft.sedan.desc.thrusters = &thruster;
    craft.sedan.desc.thruster_count = 1;
    craft.sedan.desc.drag_coefficient = 0.0f;
    craft.sedan.desc.downforce_coefficient = 0.0f;
    if (!check(craft.configure(), "aero configure")) return;
    craft.body.mass = kMass;
    craft.body.pos = {0.0f, 0.0f, 1000.0f};
    craft.body.velocity = {trim * 100.0f, 0.0f, 0.0f};

    // The body is held at the trim state; only the throttle ramps up.
    SimForces forces = {};
    for (int i = 0; i < 60; ++i) {
        craft.sim.begin(kDt, {0.0f, 0.0f, -kGravity}, craft.body.sim_body(), pedals(1.0f));
        craft.sim.simulate(nullptr, &forces, nullptr);
    }
    const float weight = kMass * kGravity;
    check(std::fabs(forces.force.z - weight) < 0.01f * weight, "aero: lift balances weight", forces.force.z, weight);
    check(std::fabs(forces.force.x) < 0.01f * weight, "aero: thrust balances drag", forces.force.x, 0.01 * weight);
}

} // namespace

int main()
{
    save_load();
    independence();
    allocations();
    aero_craft();
    return failures() ? 1 : 0;
}
