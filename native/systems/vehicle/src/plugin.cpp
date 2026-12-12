// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// plugin.cpp - the "vehicle" system library: descriptor, context lifetime and
// the query keys.

#include <string.h>

#include "alloc.hpp"
#include "world.hpp"

namespace {

using ages::Host;

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    if (!*out) return AGES_ERR_OUT_OF_MEMORY;
    ages::vehicle::sim_alloc_bind(host);
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    ctx->clear_state();
    const Host host = ctx->host;
    host.destroy(ctx);
    ages::vehicle::sim_alloc_unbind();
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        { "max_worlds", AGES_VEHICLE_MAX_WORLDS },
        { "max_vehicles", AGES_VEHICLE_MAX_VEHICLES },
        { "max_wheels", AGES_VEHICLE_MAX_WHEELS },
        { "max_curve_points", AGES_VEHICLE_MAX_CURVE_POINTS },
        { "max_forward_gears", AGES_VEHICLE_MAX_FORWARD_GEARS },
        { "max_reverse_gears", AGES_VEHICLE_MAX_REVERSE_GEARS },
        { "max_aerofoils", AGES_VEHICLE_MAX_AEROFOILS },
        { "max_thrusters", AGES_VEHICLE_MAX_THRUSTERS },
    };
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "vehicle", AGES_BUILD_ID, AGES_VEHICLE_API_MAJOR, AGES_VEHICLE_API_MINOR,
    AGES_VEHICLE_STATE_SCHEMA, AGES_VEHICLE_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS,
    init, shutdown, ages::vehicle::state_save, ages::vehicle::state_load, query_key, &ages::vehicle::kApi,
};

} // namespace

AGES_PLUGIN_ENTRY(vehicle) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
