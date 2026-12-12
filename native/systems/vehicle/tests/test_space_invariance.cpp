// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The same drives in four host spaces must give the same physical result
// (DESIGN section 8.2): Z-up left-handed centimetres, Y-up left-handed metres,
// Y-up right-handed metres, and the Y-up left-handed one 50 km from the origin.
//
// The test keeps its rigid body in one canonical frame (forward, right, up in
// metres, double) and does the basis change to each host itself, so the only
// differences left are the library's conversions and float rounding.

#include <math.h>

#include <string>

#include "test_glue_util.hpp"

using namespace glue;
namespace dm = ages::dmath;

namespace {

struct D3 {
    double x = 0, y = 0, z = 0;
};
D3 operator+(D3 a, D3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
D3 operator-(D3 a, D3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
D3 operator*(D3 a, double s) { return { a.x * s, a.y * s, a.z * s }; }
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 cross(D3 a, D3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
double norm(D3 a) { return sqrt(dot(a, a)); }

struct Quat {
    double x = 0, y = 0, z = 0, w = 1;
};
D3 rotate(Quat q, D3 v)
{
    const D3 u = { q.x, q.y, q.z };
    const D3 t = cross(u, v) * 2.0;
    return v + t * q.w + cross(u, t);
}

// ---- host <-> canonical ---------------------------------------------------------

struct Host {
    Space space;
    D3 origin; // canonical metres added to every position
    const char* name;
    // Round positions as a host this far out would (float), without moving:
    // the reference for the far-origin case.
    D3 snap = {};

    D3 axis(ages_vec3 a) const { return { a.x, a.y, a.z }; }
    ages_vec3 combine(D3 c, double s) const
    {
        const D3 v = (axis(space.value.forward) * c.x + axis(space.value.right) * c.y + axis(space.value.up) * c.z) * s;
        return { float(v.x), float(v.y), float(v.z) };
    }
    D3 split(ages_vec3 h, double s) const
    {
        const D3 v = axis(h);
        return D3{ dot(v, axis(space.value.forward)), dot(v, axis(space.value.right)),
                   dot(v, axis(space.value.up)) }
               * s;
    }
    double mpu() const { return space.value.meters_per_unit; }
    D3 rounded(D3 c) const
    {
        return { double(float(c.x + snap.x)) - snap.x, double(float(c.y + snap.y)) - snap.y,
                 double(float(c.z + snap.z)) - snap.z };
    }
    ages_vec3 position(D3 c) const { return combine(rounded(c) + origin, 1.0 / mpu()); }
    ages_vec3 vector(D3 c) const { return combine(c, 1.0 / mpu()); } // velocity, acceleration
    ages_vec3 axial(D3 c) const { return combine(c, space.h); }
    ages_quat rotation(Quat q) const
    {
        const ages_vec3 v = axial({ q.x, q.y, q.z });
        return { v.x, v.y, v.z, float(q.w) };
    }
    D3 from_position(ages_vec3 h) const { return rounded(split(h, mpu()) - origin); }
    D3 from_vector(ages_vec3 h) const { return split(h, mpu()); }
    D3 from_torque(ages_vec3 h) const { return split(h, mpu() * mpu() * space.h); }
    D3 from_axial(ages_vec3 h) const { return split(h, space.h); }
};

std::vector<Host> hosts()
{
    return { { ue_like(), {}, "Z-up LH cm" },
             { y_up_left(), {}, "Y-up LH m" },
             { y_up_right(), {}, "Y-up RH m" },
             { y_up_left(), { 50000.0, 0.0, 0.0 }, "Y-up LH m, 50 km out" } };
}

// ---- scenarios ------------------------------------------------------------------

struct Scenario {
    const char* name;
    uint32_t steps;
    double height;   // start height of the vehicle frame, m
    double speed;    // start forward speed, m/s
    bool craft;      // wings and a thruster, no wheels in use
    void (*input)(uint32_t step, ages_vehicle_input& in);
};

const Scenario kScenarios[] = {
    { "rest", 150, 0.42, 0.0, false, [](uint32_t, ages_vehicle_input&) {} },
    { "accelerate", 200, 0.40, 0.0, false, [](uint32_t, ages_vehicle_input& in) { in.throttle = 1.0f; } },
    { "brake", 200, 0.40, 12.0, false, [](uint32_t, ages_vehicle_input& in) { in.brake = 1.0f; } },
    { "corner", 200, 0.40, 10.0, false,
      [](uint32_t step, ages_vehicle_input& in) {
          in.throttle = 0.4f;
          in.steering = step < 100 ? 0.5f : -0.5f;
      } },
    { "airborne", 100, 1.5, 8.0, false, [](uint32_t step, ages_vehicle_input& in) { in.throttle = step % 20 < 10; } },
    { "aerofoil craft", 150, 20.0, 30.0, true,
      [](uint32_t step, ages_vehicle_input& in) {
          in.throttle = 0.8f;
          in.pitch = step < 50 ? 0.3f : -0.1f;
          in.roll = step > 80 ? 0.2f : 0.0f;
          in.yaw = 0.1f;
      } },
};

struct Sample {
    D3 position, velocity, force, torque, angular_acceleration;
    double wheel[4][6]; // spring force, angular velocity, suspension offset, steering, drive torque, brake torque
    uint32_t flags[4];
    int32_t gear;
    double rpm;
};

std::vector<Sample> run(const Host& host, const Scenario& scenario)
{
    Context c;
    Rig rig(c.ctx, host.space);
    Setup setup(host.space);
    if (scenario.craft) {
        setup.desc.differential = AGES_VEHICLE_DIFF_RWD;
        setup.aerofoils[0].area = 8.0f;
        setup.aerofoils[0].type = AGES_VEHICLE_AEROFOIL_ELEVATOR;
        setup.aerofoils[0].max_control_angle = 15.0f;
        setup.thrusters[0].max_thrust_force = 8000.0f;
    }
    ages_vehicle_handle car = {};
    CHECK(api()->vehicle_create(c.ctx, rig.world, &setup.desc, 0, &car) == AGES_OK);
    rig.handles = { car };
    rig.inputs = { ages_vehicle_input{} };
    rig.bodies = { ages_vehicle_body{} };

    const double mass = 1500.0, dt = 1.0 / 60.0;
    const D3 inertia = { mass / 12.0 * (1.9 * 1.9 + 1.4 * 1.4), mass / 12.0 * (4.4 * 4.4 + 1.4 * 1.4),
                         mass / 12.0 * (4.4 * 4.4 + 1.9 * 1.9) };
    const D3 com_local = { 0.0, 0.0, 0.15 }, gravity = { 0.0, 0.0, -9.81 };
    D3 com = { 0.0, 0.0, scenario.height + 0.15 }, v = { scenario.speed, 0.0, 0.0 }, w;
    Quat q;
    std::vector<Sample> samples;
    for (uint32_t step = 0; step < scenario.steps; ++step) {
        ages_vehicle_input& in = rig.inputs[0];
        in = {};
        scenario.input(step, in);
        ages_vehicle_body& body = rig.bodies[0];
        body = {};
        body.transform.rot = host.rotation(q);
        body.transform.pos = host.position(com - rotate(q, com_local));
        body.linear_velocity = host.vector(v);
        body.angular_velocity = host.axial(w);
        body.center_of_mass = host.position(com);
        body.mass = float(mass);

        CHECK(rig.begin() == AGES_OK);
        // step_desc's gravity comes from the space; keep it canonical here.
        CHECK(rig.query(0, 1) == AGES_OK);
        for (uint32_t i = 0; i < rig.wheel_total; ++i) {
            const ages_vehicle_wheel_query& query = rig.queries[i];
            const D3 origin = host.from_position(query.origin), dir = host.from_vector(query.direction) * (1.0 / host.mpu());
            const double radius = query.radius * host.mpu(), reach = query.distance * host.mpu();
            ages_vehicle_wheel_hit& hit = rig.hits[i];
            const double t = dir.z < -0.5 ? (origin.z - radius) / -dir.z : -1.0;
            if (t < 0.0 || t > reach) continue;
            const D3 centre = origin + dir * t;
            hit.position = host.position({ centre.x, centre.y, centre.z - radius });
            hit.distance = float(t / host.mpu());
            hit.normal = host.combine({ 0, 0, 1 }, 1.0);
            hit.friction = 0.7f;
            hit.flags = AGES_VEHICLE_HIT;
            hit.surface = 1;
        }
        CHECK(rig.simulate(0, 1) == AGES_OK);
        CHECK(rig.end() == AGES_OK);

        const ages_vehicle_body_force& f = rig.forces[0];
        Sample s = {};
        s.force = host.from_vector(f.force);
        s.torque = host.from_torque(f.torque);
        s.angular_acceleration = host.from_axial(f.angular_acceleration);
        for (uint32_t i = 0; i < 4 && i < rig.wheel_total; ++i) {
            const ages_vehicle_wheel_state& ws = rig.wheels[i];
            s.wheel[i][0] = ws.spring_force * host.mpu();
            s.wheel[i][1] = ws.angular_velocity;
            s.wheel[i][2] = ws.suspension_offset * host.mpu();
            s.wheel[i][3] = ws.steering_angle;
            s.wheel[i][4] = ws.drive_torque;
            s.wheel[i][5] = ws.brake_torque;
            s.flags[i] = ws.flags;
        }
        ages_vehicle_telemetry t = {};
        t.size = sizeof t;
        t.version = AGES_VEHICLE_TELEMETRY_VERSION;
        CHECK(api()->vehicle_get_telemetry(c.ctx, rig.world, car, &t) == AGES_OK);
        s.gear = t.gear;
        s.rpm = t.engine_rpm;

        // Semi-implicit Euler in the canonical frame.
        v = v + (gravity + s.force * (1.0 / mass)) * dt;
        const Quat inv = { -q.x, -q.y, -q.z, q.w };
        D3 wb = rotate(inv, w);
        const D3 tau = rotate(inv, s.torque) - cross(wb, { inertia.x * wb.x, inertia.y * wb.y, inertia.z * wb.z });
        wb = wb + D3{ tau.x / inertia.x, tau.y / inertia.y, tau.z / inertia.z } * dt;
        w = rotate(q, wb) + s.angular_acceleration * dt;
        com = com + v * dt;
        const Quat dq = { 0.5 * dt * (w.x * q.w + w.y * q.z - w.z * q.y), 0.5 * dt * (w.y * q.w + w.z * q.x - w.x * q.z),
                          0.5 * dt * (w.z * q.w + w.x * q.y - w.y * q.x),
                          -0.5 * dt * (w.x * q.x + w.y * q.y + w.z * q.z) };
        q = { q.x + dq.x, q.y + dq.y, q.z + dq.z, q.w + dq.w };
        const double n = sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        q = { q.x / n, q.y / n, q.z / n, q.w / n };
        s.position = com;
        s.velocity = v;
        samples.push_back(s);
    }
    return samples;
}

// ---- comparison -----------------------------------------------------------------

struct Worst {
    double value = 0;
    std::string what;
    uint32_t step = 0;
    // The difference relative to the larger of the value and a natural scale.
    void note(const char* name, double a, double b, double scale, uint32_t at_step)
    {
        const double size = fabs(a) > scale ? fabs(a) : scale;
        const double rel = fabs(a - b) / size;
        if (!(rel <= value)) { // also catches NaN
            value = rel;
            what = name;
            step = at_step;
        }
    }
    void note(const char* name, D3 a, D3 b, double scale, uint32_t at_step)
    {
        const double size = norm(a) > scale ? norm(a) : scale;
        note(name, 0.0, norm(a - b) / size, 1.0, at_step);
    }
};

void compare(const Scenario& scenario, const std::vector<Sample>& a, const std::vector<Sample>& b, const char* host,
             double tolerance)
{
    const double weight = 1500.0 * 9.81;
    Worst worst;
    bool states_equal = true;
    CHECK(a.size() == b.size());
    for (uint32_t i = 0; i < a.size() && i < b.size(); ++i) {
        const Sample &x = a[i], &y = b[i];
        worst.note("position", x.position, y.position, 10.0, i);
        worst.note("velocity", x.velocity, y.velocity, 10.0, i);
        worst.note("force", x.force, y.force, weight, i);
        worst.note("torque", x.torque, y.torque, weight, i);
        worst.note("angular acceleration", x.angular_acceleration, y.angular_acceleration, 10.0, i);
        worst.note("rpm", x.rpm, y.rpm, 1000.0, i);
        static const char* const names[6] = { "spring force", "wheel speed", "suspension", "steering", "drive torque",
                                              "brake torque" };
        static const double scales[6] = { 1500.0 * 9.81, 30.0, 0.2, 45.0, 1000.0, 1500.0 };
        for (uint32_t w = 0; w < 4; ++w) {
            for (uint32_t k = 0; k < 6; ++k)
                worst.note(names[k], x.wheel[w][k], y.wheel[w][k], scales[k], i);
            states_equal = states_equal && x.flags[w] == y.flags[w];
        }
        states_equal = states_equal && x.gear == y.gear;
    }
    if (!(worst.value <= tolerance) || !states_equal)
        printf("  %s in %s: worst %.2e (%s, step %u), flags and gears %s\n", scenario.name, host, worst.value,
               worst.what.c_str(), worst.step, states_equal ? "equal" : "DIFFER");
    CHECK(worst.value <= tolerance);
    CHECK(states_equal);
}

} // namespace

int main()
{
    const std::vector<Host> all = hosts();
    for (const Scenario& scenario : kScenarios) {
        const std::string name = std::string("vehicle space invariance: ") + scenario.name;
        section(name.c_str(), [&] {
            const std::vector<Sample> reference = run(all[0], scenario);
            for (uint32_t i = 1; i < all.size(); ++i) {
                if (all[i].origin.x == 0.0) {
                    compare(scenario, reference, run(all[i], scenario), all[i].name, 1e-4);
                    continue;
                }
                // 50 km out a float position has about 4 mm steps, which the
                // host's own inputs carry. Compare with the same rounded inputs
                // given near the origin.
                Host rounded = all[i];
                rounded.snap = rounded.origin;
                rounded.origin = {};
                compare(scenario, run(rounded, scenario), run(all[i], scenario), all[i].name, 1e-3);
            }
        });
    }
    section("vehicle space invariance: nothing leaks", [] { CHECK(g_live == 0); });
    return result();
}
