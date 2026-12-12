// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// world.hpp - worlds, vehicles, step slots, events and the API functions.
#ifndef AGES_VEHICLE_WORLD_HPP
#define AGES_VEHICLE_WORLD_HPP

#include "ages/ages_vehicle.h"
#include "ages/core/core.hpp"
#include "frame.hpp"
#include "vehicle_sim.hpp"

namespace ages {
namespace vehicle {

constexpr uint32_t kMaxEventCapacity = 1u << 20;
constexpr uint32_t kMaxWheelCapacity = 1u << 20;

struct Vehicle {
    VehicleSim sim;
    Host host;
    ages_vehicle_desc* desc = nullptr; // desc_copy block, ABI units
    uint64_t user = 0;
    uint32_t wheel_count = 0;
    uint32_t stamp = 0; // duplicate detection in step_begin
    // The last completed step, committed by step_end (what READ calls see).
    ages_vehicle_body_force force = {};
    ages_vehicle_telemetry telemetry = {};
    ages_vehicle_wheel_state wheels[AGES_VEHICLE_MAX_WHEELS] = {};

    explicit Vehicle(Host h) : host(h) {}
    ~Vehicle() { host.free(desc); }
};

enum : uint32_t { kSlotBegun = 0, kSlotQueried = 1, kSlotSimulated = 2 };

// One step slot. RANGE calls write only their own slots (and their wheels).
struct Slot {
    Vehicle* vehicle;
    uint64_t handle;
    uint32_t first_wheel;
    uint32_t wheel_count;
    ages_vec3 origin; // chassis position the sim frame is centred on
    uint32_t phase;
    SimStepEvents events;
    ages_vehicle_body_force force;
    ages_vehicle_telemetry telemetry;
};

struct World {
    Host host;
    Frame frame;
    uint32_t vehicle_capacity = 0;
    uint32_t wheel_capacity = 0;
    uint32_t event_capacity = 0;
    HandlePool pool;
    Array<Vehicle*> vehicles; // by pool index
    Array<ages_vehicle_event> ring;
    uint32_t ring_head = 0;
    uint32_t ring_count = 0;
    // The open step.
    bool stepping = false;
    uint32_t stamp = 0;
    uint32_t slot_count = 0;
    uint32_t wheel_total = 0;
    Array<Slot> slots;
    Array<ages_vehicle_wheel_state> pending; // wheel_total elements

    World(Host h, const Frame& fr)
        : host(h), frame(fr), pool(h, AGES_VEHICLE_MAX_VEHICLES), vehicles(h), ring(h), slots(h), pending(h)
    {
    }
    ~World();

    Vehicle* vehicle(uint64_t id) { return pool.valid(id) ? vehicles[HandlePool::index(id)] : nullptr; }
    void push_event(const ages_vehicle_event& e, bool* dropped);
    ages_vehicle_event event_at(uint32_t i) const { return ring[(ring_head + i) % event_capacity]; }
};

// A world ready for use, or null when out of memory. Capacities must be non-zero.
World* world_new(Host host, const Frame& frame, uint32_t vehicle_capacity, uint32_t wheel_capacity,
                 uint32_t event_capacity);

// A configured vehicle from a setup already in the library's own block (the
// vehicle takes it over, also on failure).
ages_result vehicle_new(World& world, ages_vehicle_desc* desc, uint64_t user, Vehicle** out);

} // namespace vehicle
} // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::HandlePool pool;
    ages::Array<ages::vehicle::World*> worlds;

    explicit ages_plugin_ctx(ages::Host h) : host(h), pool(h, AGES_VEHICLE_MAX_WORLDS), worlds(h) {}

    ages::vehicle::World* world(ages_vehicle_world w)
    {
        return pool.valid(w.id) ? worlds[ages::HandlePool::index(w.id)] : nullptr;
    }
    // Destroy every world.
    void clear_state();
};

namespace ages {
namespace vehicle {

// The API table's functions (plugin.cpp) and the state entry points.
extern const ages_vehicle_api kApi;
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_WORLD_HPP
