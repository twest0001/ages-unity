// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "ephem" plugin: descriptor and function table.
#include "ephem_internal.hpp"

namespace ages {
namespace ephem {
namespace {

// In the order of ages_ephem_api.
const ages_ephem_api kApi = {
    sizeof(ages_ephem_api), AGES_EPHEM_API_MINOR,
    default_desc, default_observer, default_clock, default_dst,
    julian_from_utc, utc_from_julian, sidereal_time, bodies_at, sun_events, is_dst, star_color, stars_transform,
    create, destroy, set_desc, set_observer, set_date, set_clock, set_dst, set_moon, set_time_curve,
    get_observer, get_date, get_clock,
    channel_set, channel_remove, modifier_set, modifier_remove, modifiers_update,
    advance, evaluate, sample_channels, modifier_weights,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_instances")) *out = AGES_EPHEM_MAX_INSTANCES;
    else if (!strcmp(key, "max_channels")) *out = AGES_EPHEM_MAX_CHANNELS;
    else if (!strcmp(key, "max_modifiers")) *out = AGES_EPHEM_MAX_MODIFIERS;
    else if (!strcmp(key, "max_overrides")) *out = AGES_EPHEM_MAX_OVERRIDES;
    else if (!strcmp(key, "max_keys")) *out = AGES_EPHEM_MAX_KEYS;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "ephem", AGES_BUILD_ID, AGES_EPHEM_API_MAJOR, AGES_EPHEM_API_MINOR,
    AGES_EPHEM_STATE_SCHEMA, AGES_EPHEM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace ephem
}  // namespace ages

AGES_PLUGIN_ENTRY(ephem) { return host_abi_major == AGES_ABI_MAJOR ? &ages::ephem::kDesc : nullptr; }
