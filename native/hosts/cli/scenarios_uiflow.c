/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The uiflow session of its tests: four layers, nesting, a hold, a rollback, a
 * modal, back, a device switch and a toast, repeated. */
#include "scenarios.h"

#include "../../systems/uiflow/tests/uiflow_fixture.h"

static void trace(void* user, const void* data, uint64_t size)
{
    ages_cli_trace((ages_cli_env*)user, data, size);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    (void)state;
    return fix_register((const ages_uiflow_api*)target->api, target->ctx);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    return fix_setup((const ages_uiflow_api*)env->system.api, env->system.ctx, (fix_session*)state);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    return fix_frame((const ages_uiflow_api*)env->system.api, env->system.ctx, (fix_session*)state, env->frame, env,
                     trace);
}

const ages_cli_scenario ages_cli_scenario_uiflow = {
    "uiflow", 0, sizeof(fix_session), assets, setup, frame, 0,
};
