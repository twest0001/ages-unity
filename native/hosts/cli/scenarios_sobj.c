/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The village, with sobj as the system under test and hsm beside it. */
#include "scenarios_village.h"

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    (void)state;
    return village_register_template(target);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    ages_loader_binding other;
    ages_result r = village_companion("hsm", &other);
    if (r >= 0) r = village_register_asset(&other);
    if (r >= 0) r = village_setup(env, (village*)state, &env->system, &other);
    return r;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    ages_loader_binding other;
    const ages_result r = village_companion("hsm", &other);
    return r < 0 ? r : village_frame(env, (village*)state, &env->system, &other);
}

static void teardown(ages_cli_env* env, void* state)
{
    (void)env;
    village_report((const village*)state);
}

static const char* const companions[] = {"hsm", 0};

const ages_cli_scenario ages_cli_scenario_sobj = {
    "sobj", companions, sizeof(village), assets, setup, frame, teardown,
};
