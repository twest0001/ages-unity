/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Eight vehicles on a ground plane with a ramp, driven through the public API
 * the way an engine would: the host owns the rigid bodies, answers the wheel
 * traces and applies the returned forces. Scripted inputs accelerate, shift,
 * corner, brake, reverse and idle to sleep; now and then a vehicle is retuned,
 * given wheel torques or put back at its start. The host space is the CLI's:
 * right-handed, Z up, X forward, metres, so right is -Y. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_vehicle.h"
#include "scenarios.h"

#define VEHICLES 8
#define WHEELS_MAX (VEHICLES * AGES_VEHICLE_MAX_WHEELS)
#define EVENT_BATCH 64
#define STEP_DT (1.0f / 60.0f)
#define RESPAWN_PERIOD 1500u
#define RAMP_START 30.0f
#define RAMP_END 45.0f
#define RAMP_HALF_WIDTH 6.0f
#define RAMP_SLOPE 0.17632698f /* tan 10 degrees */

typedef struct body {
    ages_vec3 com, v, w; /* centre of mass, velocity, angular velocity (world) */
    ages_quat q;
    ages_vec3 com_local; /* centre of mass in the vehicle frame */
    ages_vec3 inertia;   /* principal moments about the vehicle's axes */
    float mass;
    int asleep, teleported;
} body;

typedef struct sim_state {
    ages_vehicle_world world;
    ages_vehicle_handle handles[VEHICLES];
    body bodies[VEHICLES];
    uint32_t wheel_counts[VEHICLES];
    ages_vehicle_wheel_query queries[WHEELS_MAX];
    ages_vehicle_wheel_hit hits[WHEELS_MAX];
    ages_vehicle_wheel_state wheels[WHEELS_MAX];
    uint64_t events;
    uint64_t gear_changes, sleeps, airborne_steps;
    float top_speed;
} sim_state;

/* ---- small vector maths ---------------------------------------------------- */

static ages_vec3 v3(float x, float y, float z)
{
    ages_vec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}
static ages_vec3 add(ages_vec3 a, ages_vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static ages_vec3 sub(ages_vec3 a, ages_vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static ages_vec3 mul(ages_vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static float dot(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static ages_vec3 cross(ages_vec3 a, ages_vec3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = v3(q.x, q.y, q.z);
    const ages_vec3 t = mul(cross(u, v), 2.0f);
    return add(add(v, mul(t, q.w)), cross(u, t));
}
static ages_vec3 unrotate(ages_quat q, ages_vec3 v)
{
    q.x = -q.x;
    q.y = -q.y;
    q.z = -q.z;
    return rotate(q, v);
}

/* Semi-implicit Euler with box inertia: velocities first, then the pose. The
 * same maths as tests/sim_test_body.hpp (no gyroscopic term). */
static void integrate(body* b, const ages_vehicle_body_force* f, ages_vec3 gravity, float dt)
{
    ages_vec3 w, tau;
    ages_quat q = b->q, dq;
    float n;
    if (f->flags & AGES_VEHICLE_FORCE_ASLEEP) {
        b->asleep = 1;
        b->v = v3(0, 0, 0);
        b->w = v3(0, 0, 0);
        return;
    }
    b->asleep = 0;
    b->v = add(b->v, mul(add(gravity, mul(f->force, 1.0f / b->mass)), dt));
    w = unrotate(q, b->w);
    tau = unrotate(q, f->torque);
    w = add(w, v3(tau.x / b->inertia.x * dt, tau.y / b->inertia.y * dt, tau.z / b->inertia.z * dt));
    b->w = add(rotate(q, w), mul(f->angular_acceleration, dt));
    b->com = add(b->com, mul(b->v, dt));
    dq.x = 0.5f * dt * (b->w.x * q.w + b->w.y * q.z - b->w.z * q.y);
    dq.y = 0.5f * dt * (b->w.y * q.w + b->w.z * q.x - b->w.x * q.z);
    dq.z = 0.5f * dt * (b->w.z * q.w + b->w.x * q.y - b->w.y * q.x);
    dq.w = -0.5f * dt * (b->w.x * q.x + b->w.y * q.y + b->w.z * q.z);
    q.x += dq.x;
    q.y += dq.y;
    q.z += dq.z;
    q.w += dq.w;
    n = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    q.x /= n;
    q.y /= n;
    q.z /= n;
    q.w /= n;
    b->q = q;
}

/* ---- the ground ------------------------------------------------------------ */

/* Sweep a sphere (radius 0: a ray) against the plane through p0 with unit
 * normal n. Returns the centre travel, or -1. */
static float sweep_plane(const ages_vehicle_wheel_query* q, ages_vec3 p0, ages_vec3 n)
{
    const float toward = -dot(q->direction, n);
    float t;
    if (toward <= 1e-6f) return -1.0f;
    t = (dot(sub(q->origin, p0), n) - q->radius) / toward;
    return t >= 0.0f && t <= q->distance ? t : -1.0f;
}

static void trace(const ages_vehicle_wheel_query* q, ages_vehicle_wheel_hit* hit)
{
    const ages_vec3 up = v3(0, 0, 1);
    const float len = sqrtf(1.0f + RAMP_SLOPE * RAMP_SLOPE);
    const ages_vec3 ramp_n = v3(-RAMP_SLOPE / len, 0, 1.0f / len);
    float best, t;
    ages_vec3 n = up, centre;
    memset(hit, 0, sizeof *hit);
    if (q->distance <= 0.0f) return;
    best = sweep_plane(q, v3(0, 0, 0), up);
    t = sweep_plane(q, v3(RAMP_START, 0, 0), ramp_n);
    if (t >= 0.0f) {
        centre = add(q->origin, mul(q->direction, t));
        if (centre.x >= RAMP_START && centre.x <= RAMP_END && centre.y > -RAMP_HALF_WIDTH
            && centre.y < RAMP_HALF_WIDTH && (best < 0.0f || t < best)) {
            best = t;
            n = ramp_n;
        }
    }
    if (best < 0.0f) return;
    centre = add(q->origin, mul(q->direction, best));
    hit->position = sub(centre, mul(n, q->radius));
    hit->distance = best;
    hit->normal = n;
    /* A slippery patch beside the ramp. */
    hit->friction = centre.y > 8.0f && centre.y < 20.0f && centre.x > 20.0f && centre.x < 60.0f ? 0.2f : 0.7f;
    hit->flags = AGES_VEHICLE_HIT;
    hit->surface = n.x != 0.0f ? 2u : (hit->friction < 0.5f ? 3u : 1u);
}

/* ---- setups ---------------------------------------------------------------- */

typedef struct setup {
    ages_vehicle_desc desc;
    ages_vehicle_wheel_desc wheels[6];
    ages_vehicle_engine_desc engine;
    ages_vehicle_transmission_desc transmission;
    ages_vehicle_steering_desc steering;
    ages_vehicle_aerofoil_desc aerofoil;
    ages_vehicle_input_desc input;
} setup_t;

static const ages_vehicle_curve_point kTorque[4] = {{0, 0.6f}, {1500, 0.9f}, {3000, 1.0f}, {4500, 0.7f}};
static const ages_vehicle_curve_point kSteer[4] = {{0, 1.0f}, {8.94f, 0.8f}, {26.82f, 0.4f}, {53.64f, 0.3f}};

static void rate(ages_vehicle_input_rate* r, float rise, float fall, int32_t function)
{
    r->rise_rate = rise;
    r->fall_rate = fall;
    r->function = function;
}

/* kind 0..6: sedan variants; kind 7: a six-wheel truck. */
static void build_setup(setup_t* s, int kind)
{
    const int truck = kind == 7;
    const uint32_t wheels = truck ? 6u : 4u;
    uint32_t i;
    memset(s, 0, sizeof *s);
    for (i = 0; i < wheels; ++i) {
        ages_vehicle_wheel_desc* w = &s->wheels[i];
        const int front = i < 2;
        const float x = front ? 1.4f : (i < 4 && truck ? -0.9f : (truck ? -2.2f : -1.4f));
        const float right = (i & 1) ? 0.8f : -0.8f;
        w->position = v3(x, -right, 0.0f);
        w->radius = truck ? 0.45f : 0.32f;
        w->width = 0.22f;
        w->mass = truck ? 60.0f : 20.0f;
        w->suspension_max_raise = truck ? 0.15f : 0.1f;
        w->suspension_max_drop = truck ? 0.15f : 0.1f;
        w->spring_rate = truck ? 90000.0f : 30000.0f;
        w->spring_preload = 50.0f;
        w->damping_ratio = 0.6f;
        w->wheel_load_ratio = 0.5f;
        w->rollbar_scaling = 0.15f;
        w->suspension_smoothing = (uint32_t)kind;
        w->cornering_stiffness = truck ? 200000.0f : 80000.0f;
        w->friction_multiplier = 2.0f;
        w->side_slip_modifier = 1.0f;
        w->slip_threshold = 0.2f;
        w->skid_threshold = 0.2f;
        w->max_steer_angle = front ? 40.0f : 0.0f;
        w->max_brake_torque = truck ? 4000.0f : 1500.0f;
        w->max_handbrake_torque = truck ? 6000.0f : 3000.0f;
        w->max_wheelspin_rotation = 30.0f;
        w->flags = AGES_VEHICLE_WHEEL_BRAKE | AGES_VEHICLE_WHEEL_ENGINE
                   | (front ? AGES_VEHICLE_WHEEL_STEERING : AGES_VEHICLE_WHEEL_HANDBRAKE)
                   | (kind == 3 ? AGES_VEHICLE_WHEEL_ABS | AGES_VEHICLE_WHEEL_TRACTION_CONTROL : 0u);
        w->axle = front ? AGES_VEHICLE_AXLE_FRONT : AGES_VEHICLE_AXLE_REAR;
        w->sweep_shape = kind == 4 ? AGES_VEHICLE_SWEEP_SPHERE : AGES_VEHICLE_SWEEP_RAY;
        w->external_torque_combine = AGES_VEHICLE_TORQUE_COMBINE_ADDITIVE;
    }
    s->engine.max_torque = truck ? 900.0f : 250.0f + 25.0f * (float)kind;
    s->engine.max_rpm = 4500.0f;
    s->engine.idle_rpm = 1200.0f;
    s->engine.brake_effect = 0.05f;
    s->engine.rev_up_moi = 5.0f;
    s->engine.rev_down_rate = 600.0f;
    s->engine.torque_curve.points = kTorque;
    s->engine.torque_curve.count = 4;
    s->transmission.type = kind == 5 ? AGES_VEHICLE_TRANSMISSION_MANUAL : AGES_VEHICLE_TRANSMISSION_AUTOMATIC;
    s->transmission.flags = AGES_VEHICLE_TRANSMISSION_AUTO_REVERSE;
    s->transmission.forward_gear_count = 4;
    s->transmission.reverse_gear_count = 1;
    s->transmission.forward_ratios[0] = 2.85f;
    s->transmission.forward_ratios[1] = 2.02f;
    s->transmission.forward_ratios[2] = 1.35f;
    s->transmission.forward_ratios[3] = 1.0f;
    s->transmission.reverse_ratios[0] = 2.86f;
    s->transmission.final_drive_ratio = truck ? 4.5f : 3.08f;
    s->transmission.change_up_rpm = 4000.0f;
    s->transmission.change_down_rpm = 2000.0f;
    s->transmission.gear_change_time = 0.4f;
    s->transmission.efficiency = 0.9f;
    s->steering.type = kind % 3;
    s->steering.angle_ratio = 0.7f;
    s->steering.speed_curve.points = kSteer;
    s->steering.speed_curve.count = 4;
    s->aerofoil.offset = v3(-1.8f, 0, 0.6f);
    s->aerofoil.area = 0.4f;
    s->aerofoil.up_axis = v3(0, 0, 1);
    s->aerofoil.camber = 3.0f;
    s->aerofoil.stall_angle = 16.0f;
    s->aerofoil.lift_multiplier = 1.0f;
    s->aerofoil.drag_multiplier = 1.0f;
    rate(&s->input.throttle, 6, 10, AGES_VEHICLE_RESPONSE_LINEAR);
    rate(&s->input.brake, 6, 10, AGES_VEHICLE_RESPONSE_LINEAR);
    rate(&s->input.steering, 2.5f, 5, AGES_VEHICLE_RESPONSE_SQUARED);
    rate(&s->input.handbrake, 12, 12, AGES_VEHICLE_RESPONSE_LINEAR);
    rate(&s->input.pitch, 6, 10, AGES_VEHICLE_RESPONSE_LINEAR);
    rate(&s->input.roll, 6, 10, AGES_VEHICLE_RESPONSE_LINEAR);
    rate(&s->input.yaw, 6, 10, AGES_VEHICLE_RESPONSE_LINEAR);
    s->input.stop_threshold = 0.1f;
    s->input.wrong_direction_threshold = 1.0f;
    s->input.flags = AGES_VEHICLE_DRIVE_REVERSE_AS_BRAKE;

    s->desc.size = sizeof s->desc;
    s->desc.version = AGES_VEHICLE_DESC_VERSION;
    s->desc.wheel_count = wheels;
    s->desc.differential = truck ? AGES_VEHICLE_DIFF_AWD
                                 : (kind % 3 == 0 ? AGES_VEHICLE_DIFF_RWD
                                                  : (kind % 3 == 1 ? AGES_VEHICLE_DIFF_FWD : AGES_VEHICLE_DIFF_AWD));
    s->desc.front_rear_split = 0.5f;
    s->desc.drag_coefficient = 0.3f;
    s->desc.downforce_coefficient = 0.3f;
    s->desc.drag_area = truck ? 5.0f : 2.52f;
    s->desc.sleep_threshold = 0.1f;
    s->desc.sleep_slope_limit = 0.866f;
    s->desc.wheels = s->wheels;
    s->desc.engine = &s->engine;
    s->desc.transmission = &s->transmission;
    s->desc.steering = &s->steering;
    s->desc.aerofoils = &s->aerofoil;
    s->desc.aerofoil_count = kind == 6 ? 1u : 0u;
    s->desc.input = &s->input;
}

static void spawn(body* b, int index)
{
    const float truck = index == 7;
    const float length = truck ? 6.0f : 4.4f, width = 1.9f, height = truck ? 2.4f : 1.4f;
    memset(b, 0, sizeof *b);
    b->mass = truck ? 4500.0f : 1500.0f;
    b->inertia = v3(b->mass / 12.0f * (width * width + height * height),
                    b->mass / 12.0f * (length * length + height * height),
                    b->mass / 12.0f * (length * length + width * width));
    b->com_local = v3(0.0f, 0.0f, 0.15f);
    b->q.w = 1.0f;
    /* Four lanes at the ramp, four beside it. */
    b->com = add(v3(-4.0f * (float)(index / 4), index % 4 == 0 ? 0.0f : 4.0f * (float)(index % 4), 0.0f),
                 v3(0.0f, 0.0f, (truck ? 0.65f : 0.45f) + 0.15f));
}

/* ---- the script ------------------------------------------------------------ */

static void script(uint32_t frame, int index, ages_vehicle_input* in)
{
    const uint32_t t = (frame + 37u * (uint32_t)index) % 900u;
    memset(in, 0, sizeof *in);
    if (t < 300) {
        in->throttle = 1.0f;
        if (t > 150 && index >= 2) in->steering = 0.15f;
    } else if (t < 420) {
        in->throttle = 0.5f;
        in->steering = index & 1 ? 0.6f : -0.6f;
        if (index == 2 && t > 390) in->handbrake = 1.0f;
    } else if (t < 640) {
        in->brake = 1.0f; /* to a stop, then auto-reverse */
        if (t > 560) in->steering = 0.3f;
    } else if (t < 680) {
        in->throttle = 0.4f;
    } /* else idle until asleep */
    if (index == 5) { /* the manual one shifts by hand */
        if (t == 60 || t == 120 || t == 200) in->flags |= AGES_VEHICLE_INPUT_GEAR_UP;
        if (t == 330 || t == 400) in->flags |= AGES_VEHICLE_INPUT_GEAR_DOWN;
        if (t == 640) {
            in->flags |= AGES_VEHICLE_INPUT_SET_GEAR;
            in->target_gear = 1;
        }
    }
    if (index == 6) in->pitch = t < 200 ? 0.2f : 0.0f;
}

/* ---- scenario -------------------------------------------------------------- */

static ages_result setup(ages_cli_env* env, void* state)
{
    sim_state* s = (sim_state*)state;
    const ages_vehicle_api* api = (const ages_vehicle_api*)env->system.api;
    ages_vehicle_world_desc wd;
    ages_result r;
    int i;
    memset(&wd, 0, sizeof wd);
    wd.size = sizeof wd;
    wd.version = AGES_VEHICLE_WORLD_DESC_VERSION;
    wd.space = *env->space;
    r = api->world_create(env->system.ctx, &wd, &s->world);
    if (r < 0) return r;
    for (i = 0; i < VEHICLES; ++i) {
        setup_t v;
        build_setup(&v, i);
        r = api->vehicle_create(env->system.ctx, s->world, &v.desc, (uint64_t)i, &s->handles[i]);
        if (r < 0) return r;
        s->wheel_counts[i] = v.desc.wheel_count;
        spawn(&s->bodies[i], i);
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    sim_state* s = (sim_state*)state;
    const ages_vehicle_api* api = (const ages_vehicle_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    ages_vehicle_input inputs[VEHICLES];
    ages_vehicle_body bodies[VEHICLES];
    ages_vehicle_body_force forces[VEHICLES];
    ages_vehicle_step_desc step;
    ages_view qv, fv, wv;
    ages_cview hv;
    ages_vehicle_event events[EVENT_BATCH];
    uint32_t first[VEHICLES], total = 0, count = 0, i, k;
    const ages_vec3 gravity = v3(0.0f, 0.0f, -9.81f);
    ages_result r;

    /* Changes between steps. */
    if (env->frame && env->frame % RESPAWN_PERIOD == 0) {
        const uint32_t which = (env->frame / RESPAWN_PERIOD) % VEHICLES;
        r = api->vehicle_reset(ctx, s->world, s->handles[which]);
        if (r < 0) return r;
        spawn(&s->bodies[which], (int)which);
        s->bodies[which].teleported = 1;
    }
    if (env->frame % 700u == 350u) { /* live retune, same wheel count */
        setup_t v;
        build_setup(&v, 1);
        v.engine.max_torque = 200.0f + (float)(env->frame % 300u);
        r = api->vehicle_set_desc(ctx, s->world, s->handles[1], &v.desc);
        if (r < 0) return r;
    }
    if (env->frame % 200u == 100u) {
        float drive[AGES_VEHICLE_MAX_WHEELS] = {0}, brake[AGES_VEHICLE_MAX_WHEELS] = {0};
        for (k = 0; k < s->wheel_counts[0]; ++k) drive[k] = (env->frame / 200u) & 1u ? 150.0f : 0.0f;
        r = api->vehicle_set_wheel_torques(ctx, s->world, s->handles[0], drive, brake, s->wheel_counts[0]);
        if (r < 0) return r;
    }

    for (i = 0; i < VEHICLES; ++i) {
        const body* b = &s->bodies[i];
        script(env->frame, (int)i, &inputs[i]);
        memset(&bodies[i], 0, sizeof bodies[i]);
        bodies[i].transform.rot = b->q;
        bodies[i].transform.pos = sub(b->com, rotate(b->q, b->com_local));
        bodies[i].transform.scale = v3(1, 1, 1);
        bodies[i].linear_velocity = b->v;
        bodies[i].angular_velocity = b->w;
        bodies[i].center_of_mass = b->com;
        bodies[i].mass = b->mass;
        bodies[i].flags = (b->asleep ? AGES_VEHICLE_BODY_SLEEPING : 0u)
                          | (b->teleported ? AGES_VEHICLE_BODY_TELEPORTED : 0u);
        s->bodies[i].teleported = 0;
    }
    memset(&step, 0, sizeof step);
    step.size = sizeof step;
    step.version = AGES_VEHICLE_STEP_DESC_VERSION;
    step.dt = STEP_DT;
    step.count = VEHICLES;
    step.gravity = gravity;
    step.vehicles = s->handles;
    step.inputs = inputs;
    step.bodies = bodies;
    r = api->step_begin(ctx, s->world, &step, first, &total);
    if (r < 0) return r;
    if (total > WHEELS_MAX) return AGES_ERR_INTERNAL;

    memset(&qv, 0, sizeof qv);
    qv.data = s->queries;
    qv.count = total;
    qv.stride = sizeof s->queries[0];
    r = api->wheel_queries_range(ctx, s->world, 0, VEHICLES, &qv);
    if (r < 0) return r;
    for (k = 0; k < total; ++k) trace(&s->queries[k], &s->hits[k]);

    memset(&hv, 0, sizeof hv);
    hv.data = s->hits;
    hv.count = total;
    hv.stride = sizeof s->hits[0];
    memset(&fv, 0, sizeof fv);
    fv.data = forces;
    fv.count = VEHICLES;
    fv.stride = sizeof forces[0];
    memset(&wv, 0, sizeof wv);
    wv.data = s->wheels;
    wv.count = total;
    wv.stride = sizeof s->wheels[0];
    r = api->simulate_range(ctx, s->world, 0, VEHICLES, &hv, &fv, &wv);
    if (r < 0) return r;

    for (i = 0; i < VEHICLES; ++i) {
        float speed;
        uint32_t grounded = 0;
        integrate(&s->bodies[i], &forces[i], gravity, STEP_DT);
        speed = sqrtf(dot(s->bodies[i].v, s->bodies[i].v));
        if (!isfinite(speed) || !isfinite(dot(s->bodies[i].com, s->bodies[i].com))) {
            fprintf(stderr, "vehicle %u diverged at frame %u\n", i, env->frame);
            return AGES_ERR_INTERNAL;
        }
        if (speed > s->top_speed) s->top_speed = speed;
        for (k = 0; k < s->wheel_counts[i]; ++k)
            grounded += s->wheels[first[i] + k].flags & AGES_VEHICLE_WHEEL_STATE_IN_CONTACT;
        if (!grounded) ++s->airborne_steps;
    }
    r = api->step_end(ctx, s->world);
    if (r < 0) return r;

    ages_cli_trace(env, forces, sizeof forces);
    ages_cli_trace(env, s->wheels, (uint64_t)total * sizeof s->wheels[0]);
    ages_cli_trace(env, s->bodies, sizeof s->bodies);
    do {
        r = api->events_drain(ctx, s->world, events, EVENT_BATCH, &count);
        if (r < 0) return r;
        for (k = 0; k < count; ++k) {
            s->gear_changes += events[k].kind == AGES_VEHICLE_EVENT_GEAR_CHANGED;
            s->sleeps += events[k].kind == AGES_VEHICLE_EVENT_SLEEP;
        }
        s->events += count;
        ages_cli_trace(env, events, (uint64_t)count * sizeof events[0]);
    } while (count == EVENT_BATCH);
    for (i = 0; i < VEHICLES; ++i) {
        ages_vehicle_telemetry t;
        memset(&t, 0, sizeof t);
        t.size = sizeof t;
        t.version = AGES_VEHICLE_TELEMETRY_VERSION;
        r = api->vehicle_get_telemetry(ctx, s->world, s->handles[i], &t);
        if (r < 0) return r;
        ages_cli_trace(env, &t, sizeof t);
    }
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    const sim_state* s = (const sim_state*)state;
    (void)env;
    printf("vehicle: top speed %.1f m/s, %llu events (%llu gear changes, %llu sleeps), %llu airborne steps\n",
           (double)s->top_speed, (unsigned long long)s->events, (unsigned long long)s->gear_changes,
           (unsigned long long)s->sleeps, (unsigned long long)s->airborne_steps);
}

const ages_cli_scenario ages_cli_scenario_vehicle = {
    "vehicle", NULL, sizeof(sim_state), NULL, setup, frame, teardown,
};
