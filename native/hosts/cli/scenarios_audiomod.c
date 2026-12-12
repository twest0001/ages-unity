/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* A mix toggling over one bus, a motor revving through two gears and a meter
 * fed with audio. The bus values and the motor go into the trace, so a swap
 * must keep them; the meter's output does not, since an analyzer's history
 * restarts after a swap. */
#include "ages/ages_audiomod.h"
#include "scenarios.h"

#define BANK_ID 1u
#define BLOCK 800u /* 1/60 s at 48 kHz */

typedef struct am_scene {
    ages_am_world world;
    ages_am_motor motor;
    ages_am_analyzer meter;
} am_scene;

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    static const ages_am_parameter parameters[1] = {
        {1000u, AGES_AM_PARAM_PLAIN, AGES_AM_PARAM_FLAG_CLAMP, 1.0f, 0.0f, 1.0f}};
    static const ages_am_bus buses[1] = {{1u, 0u, 1.0f, 0u, 0u, 0u}};
    static const ages_am_stage stages[1] = {{0u, 0.25f, 0.5f, 0.5f}};
    static const ages_am_mix mixes[1] = {{1u, 0u, 0u, 1u, -1.0}};
    const ages_am_api* api = (const ages_am_api*)target->api;
    ages_am_bank_desc desc = {0};
    (void)env;
    (void)state;
    desc.size = sizeof desc;
    desc.version = 1;
    desc.parameters = parameters;
    desc.parameter_count = 1;
    desc.buses = buses;
    desc.bus_count = 1;
    desc.stages = stages;
    desc.stage_count = 1;
    desc.mixes = mixes;
    desc.mix_count = 1;
    return api->bank_register(target->ctx, BANK_ID, &desc);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    static const ages_am_curve_key keys[2] = {{0.0f, 0.2f}, {1.0f, 1.0f}};
    static const ages_am_gear gears[2] = {{1.0f, 36.0f, 0u, 2u}, {1.0f, 108.0f, 0u, 2u}};
    am_scene* scene = (am_scene*)state;
    const ages_am_api* api = (const ages_am_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_am_world_desc world = {sizeof(ages_am_world_desc), 1u, BANK_ID, 7u};
    ages_am_motor_component component = {0};
    ages_am_motor_desc motor = {0};
    ages_am_analyzer_desc meter = {0};
    ages_result r = api->world_create(ctx, &world, &scene->world);
    if (r < 0) return r;

    component.kind = AGES_AM_MOTOR_RPM_CURVE;
    component.flags = AGES_AM_MF_ENABLED;
    component.gear_count = 2;
    component.p[AGES_AM_P_RPM_INTERP_SPEED] = 4.0f;
    motor.size = sizeof motor;
    motor.version = 1;
    motor.components = &component;
    motor.component_count = 1;
    motor.gears = gears;
    motor.gear_count = 2;
    motor.curve_keys = keys;
    motor.curve_key_count = 2;
    r = api->motor_create(ctx, &motor, &scene->motor);
    if (r < 0) return r;

    meter.size = sizeof meter;
    meter.version = 1;
    meter.kind = AGES_AM_ANALYZER_METER;
    meter.mode = AGES_AM_METER_RMS;
    meter.channels = 1;
    meter.sample_rate = 48000;
    meter.attack_ms = 50.0f;
    meter.release_ms = 200.0f;
    return api->analyzer_create(ctx, &meter, &scene->meter);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    am_scene* scene = (am_scene*)state;
    const ages_am_api* api = (const ages_am_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_am_value_ref ref = {AGES_AM_VALUE_BUS, 1u};
    ages_am_value value;
    ages_am_motor_input input = {0};
    ages_am_motor_output output;
    ages_am_motors_packet packet;
    float audio[BLOCK];
    uint32_t i;
    ages_result r;

    if (env->frame % 120u == 0u)
        r = api->mix_activate(ctx, scene->world, 1u);
    else if (env->frame % 120u == 60u)
        r = api->mix_deactivate(ctx, scene->world, 1u);
    else
        r = AGES_OK;
    if (r < 0) return r;
    r = api->world_update(ctx, scene->world, 1.0 / 60.0);
    if (r < 0) return r;
    r = api->values_read(ctx, scene->world, &ref, 1u, &value);
    if (r < 0) return r;
    ages_cli_trace(env, &value.normalized, sizeof value.normalized);

    input.speed = (float)(env->frame % 400u) * 0.05f; /* m/s, through both gears */
    input.flags = AGES_AM_IN_CAN_SHIFT | AGES_AM_IN_DRIVING | AGES_AM_IN_GROUNDED;
    packet.motors = &scene->motor;
    packet.inputs = &input;
    packet.outputs = &output;
    packet.dt = 1.0f / 60.0f;
    packet.count = 1;
    r = api->motors_update(ctx, &packet, 0u, 1u);
    if (r < 0) return r;
    ages_cli_trace(env, &output.rpm, sizeof output.rpm);
    ages_cli_trace(env, &output.gear, sizeof output.gear);

    for (i = 0; i < BLOCK; ++i) audio[i] = (i & 32u) ? 0.5f : -0.5f;
    return api->analyzer_push(ctx, scene->meter, audio, BLOCK);
}

const ages_cli_scenario ages_cli_scenario_audiomod = {
    "audiomod", 0, sizeof(am_scene), assets, setup, frame, 0,
};
