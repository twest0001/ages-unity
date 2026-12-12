// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Context lifetime, config defaults and the accessors Track C's glue uses.
#include <stddef.h>

#include "context.hpp"

#include "epic/core/config_defaults.hpp"

namespace ages {
namespace cloth {

ages_result context_init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < offsetof(ages_host_api, flags) || !host->space || !host->mem_alloc
        || !host->mem_free)
        return AGES_ERR_INVALID_ARG;
    const float scale = host->space->meters_per_unit;
    if (!__builtin_isfinite(scale) || scale <= 0.f || !finite3(host->space->up)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void context_clear(ages_plugin_ctx& ctx)
{
    for (uint32_t i = 0; i < ctx.instances.size(); ++i) {
        InstanceRecord* r = ctx.instances[i];
        if (!r) continue;
        collision_destroy(r->collision);
        ctx.host.destroy(r);
    }
    ctx.instances.reset();
    ctx.pool.clear();
    for (uint32_t i = 0; i < ctx.assets.size(); ++i)
        ctx.assets[i]->users = 0;
}

void context_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    context_clear(*ctx);
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        if (ctx->assets[i]->owned) ctx->host.free(ctx->assets[i]->data);
        ctx->host.destroy(ctx->assets[i]);
    }
    const Host host = ctx->host;
    host.destroy(ctx);
}

Host context_host(ages_plugin_ctx* ctx) { return ctx->host; }
const Units& context_units(ages_plugin_ctx* ctx) { return ctx->units; }

void fill_default_config(const Units& units, ages_cloth_config* out)
{
    ages_cloth_config c = {};
    c.size = sizeof c;
    c.version = AGES_CLOTH_CONFIG_VERSION;
    config_defaults_ue(c);
    // Lengths, velocities and accelerations: UE centimetres -> host units.
    const Real inv_k = units.inv_k;
    c.collision_thickness *= inv_k;
    c.self_collision_thickness *= inv_k;
    c.self_collision_sphere_radius *= inv_k;
    c.max_linear_velocity = {c.max_linear_velocity.x * inv_k, c.max_linear_velocity.y * inv_k,
                             c.max_linear_velocity.z * inv_k};
    c.max_linear_acceleration = {c.max_linear_acceleration.x * inv_k, c.max_linear_acceleration.y * inv_k,
                                 c.max_linear_acceleration.z * inv_k};
    c.gravity = units.vec_out(units.default_gravity());
    *out = c;
}

ages_result AGES_CALL api_config_default(ages_plugin_ctx* ctx, void* out_config)
{
    if (!ctx || !out_config) return AGES_ERR_INVALID_ARG;
    ages_cloth_config* c = static_cast<ages_cloth_config*>(out_config);
    if (c->size < sizeof(ages_cloth_config)) return AGES_ERR_INVALID_ARG;
    if (c->version != AGES_CLOTH_CONFIG_VERSION) return AGES_ERR_VERSION;
    const uint32_t size = c->size;
    fill_default_config(ctx->units, c);
    c->size = size;
    return AGES_OK;
}

}  // namespace cloth
}  // namespace ages
