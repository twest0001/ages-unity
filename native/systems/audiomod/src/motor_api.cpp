// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The motor pool: validation, storage, the RANGE update and the AMMO chunk.
#include <string.h>

#include "ages/core/handle_pool.hpp"
#include "epic/motor/motor.hpp"
#include "src/am_internal.hpp"

namespace ages {
namespace am {

struct Motor {
    uint32_t component_count;
    uint32_t gear_count;
    uint32_t key_count;
    uint32_t _pad0;
    ages_am_motor_component components[AGES_AM_MAX_MOTOR_COMPONENTS];
    ages_am_gear gears[AGES_AM_MAX_GEARS];
    MotorComponentState states[AGES_AM_MAX_MOTOR_COMPONENTS];
    MotorRuntime runtime;
    Array<ages_am_curve_key> keys;
};

struct Motors {
    HandlePool pool;
    Motor* items[AGES_AM_MAX_MOTORS];
};

namespace {

constexpr uint32_t kMotorsChunkVersion = 1;

MotorModel model_of(const Motor& m)
{
    return MotorModel{m.components, m.component_count, m.gears, m.keys.data()};
}

bool range_ok(uint32_t first, uint32_t count, uint32_t total) { return first <= total && count <= total - first; }

/* A curve's keys must be finite and in time order. */
bool curve_ok(const Motor& m, uint32_t first, uint32_t count)
{
    if (!range_ok(first, count, m.key_count)) return false;
    for (uint32_t i = first; i < first + count; ++i) {
        if (!__builtin_isfinite(m.keys[i].time) || !__builtin_isfinite(m.keys[i].value)) return false;
        if (i > first && m.keys[i].time < m.keys[i - 1].time) return false;
    }
    return true;
}

/* Used for descriptions from the host and from a state blob. */
bool motor_ok(const Motor& m)
{
    for (uint32_t i = 0; i < m.component_count; ++i) {
        const ages_am_motor_component& c = m.components[i];
        if (c.kind < AGES_AM_MOTOR_THROTTLE_STATE || c.kind > AGES_AM_MOTOR_VELOCITY_SYNC) return false;
        for (float v : c.p)
            if (!__builtin_isfinite(v)) return false;
        if (!curve_ok(m, c.first_key, c.key_count) || !range_ok(c.first_gear, c.gear_count, m.gear_count))
            return false;
    }
    for (uint32_t i = 0; i < m.gear_count; ++i)
        if (!__builtin_isfinite(m.gears[i].ratio) || !__builtin_isfinite(m.gears[i].speed_top) ||
            !curve_ok(m, m.gears[i].first_key, m.gears[i].key_count))
            return false;
    return true;
}

Motor* motor_new(const ages_plugin_ctx* ctx)
{
    Motor* m = ctx->host.create<Motor>();
    if (m) m->keys.init(ctx->host);
    return m;
}

Motor* motor_find(const ages_plugin_ctx* ctx, ages_am_motor id)
{
    const Motors& motors = *ctx->motors;
    return motors.pool.valid(id.id) ? motors.items[HandlePool::index(id.id)] : nullptr;
}

ages_result load_motor(ages_plugin_ctx* ctx, BlobReader& reader, uint32_t slot)
{
    uint32_t head[4];
    ages_result r = reader.read(head, sizeof head);
    if (r < 0) return r;
    if (head[0] > AGES_AM_MAX_MOTOR_COMPONENTS || head[1] > AGES_AM_MAX_GEARS || head[2] > AGES_AM_MAX_CURVE_KEYS)
        return AGES_ERR_CORRUPT_DATA;
    Motor* m = motor_new(ctx);
    if (!m) return AGES_ERR_OUT_OF_MEMORY;
    ctx->motors->items[slot] = m; /* from here motors_shutdown owns it */
    m->component_count = head[0];
    m->gear_count = head[1];
    m->key_count = head[2];
    if ((r = reader.read(m->components, uint64_t(head[0]) * sizeof(ages_am_motor_component))) < 0) return r;
    if ((r = reader.read(m->gears, uint64_t(head[1]) * sizeof(ages_am_gear))) < 0) return r;
    if ((r = reader.read_array(&m->keys, head[2])) < 0) return r;
    if ((r = reader.read(m->states, uint64_t(head[0]) * sizeof(MotorComponentState))) < 0) return r;
    if ((r = reader.get(&m->runtime)) < 0) return r;
    return motor_ok(*m) ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result motors_init(ages_plugin_ctx* ctx)
{
    ctx->motors = ctx->host.create<Motors>();
    if (!ctx->motors) return AGES_ERR_OUT_OF_MEMORY;
    ctx->motors->pool.init(ctx->host, AGES_AM_MAX_MOTORS);
    return AGES_OK;
}

void motors_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx->motors) return;
    for (Motor* m : ctx->motors->items) ctx->host.destroy(m);
    ctx->host.destroy(ctx->motors);
    ctx->motors = nullptr;
}

ages_result motors_save(ages_plugin_ctx* ctx, BlobWriter& writer)
{
    const Motors& motors = *ctx->motors;
    writer.begin_chunk(kChunkMotors, kMotorsChunkVersion, AGES_CHUNK_REQUIRED);
    if (!motors.pool.save(writer)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < motors.pool.size(); ++i) {
        const Motor& m = *motors.items[motors.pool.index_at(i)];
        const uint32_t head[4] = {m.component_count, m.gear_count, m.key_count, 0u};
        writer.write(head, sizeof head);
        writer.write(m.components, uint64_t(m.component_count) * sizeof(ages_am_motor_component));
        writer.write(m.gears, uint64_t(m.gear_count) * sizeof(ages_am_gear));
        writer.write(m.keys.data(), uint64_t(m.key_count) * sizeof(ages_am_curve_key));
        writer.write(m.states, uint64_t(m.component_count) * sizeof(MotorComponentState));
        writer.put(m.runtime);
    }
    writer.end_chunk();
    return writer.ok() ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result motors_load_chunk(ages_plugin_ctx* ctx, BlobReader& reader, const ages_state_chunk& chunk)
{
    if (chunk.version != kMotorsChunkVersion) return AGES_ERR_VERSION;
    Motors& motors = *ctx->motors;
    ages_result r = motors.pool.load(reader);
    if (r >= 0 && motors.pool.size() > AGES_AM_MAX_MOTORS) r = AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; r >= 0 && i < motors.pool.size(); ++i) {
        const uint32_t slot = motors.pool.index_at(i);
        r = slot < AGES_AM_MAX_MOTORS ? load_motor(ctx, reader, slot) : AGES_ERR_CORRUPT_DATA;
    }
    return r; /* the caller resets the module on failure */
}

namespace api {

ages_result AGES_CALL motor_create(ages_plugin_ctx* ctx, const ages_am_motor_desc* desc, ages_am_motor* out_motor)
{
    if (!ctx || !desc || !out_motor || desc->size < sizeof *desc || desc->version != 1) return AGES_ERR_INVALID_ARG;
    out_motor->id = AGES_NULL_ID;
    const ages_am_motor_desc& d = *desc;
    if (d.component_count > AGES_AM_MAX_MOTOR_COMPONENTS || d.gear_count > AGES_AM_MAX_GEARS ||
        d.curve_key_count > AGES_AM_MAX_CURVE_KEYS || (d.component_count && !d.components) ||
        (d.gear_count && !d.gears) || (d.curve_key_count && !d.curve_keys))
        return AGES_ERR_INVALID_ARG;
    Motor* m = motor_new(ctx);
    if (!m) return AGES_ERR_OUT_OF_MEMORY;
    m->component_count = d.component_count;
    m->gear_count = d.gear_count;
    m->key_count = d.curve_key_count;
    if (!m->keys.append(d.curve_keys, d.curve_key_count)) {
        ctx->host.destroy(m);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (d.gear_count) memcpy(m->gears, d.gears, size_t(d.gear_count) * sizeof(ages_am_gear));
    /* Run order: ascending sort_order, equal ones as given. */
    for (uint32_t i = 0; i < d.component_count; ++i) {
        uint32_t at = i;
        while (at && m->components[at - 1].sort_order > d.components[i].sort_order) {
            m->components[at] = m->components[at - 1];
            --at;
        }
        m->components[at] = d.components[i];
    }
    if (!motor_ok(*m)) {
        ctx->host.destroy(m);
        return AGES_ERR_INVALID_ARG;
    }
    motor_state_init(model_of(*m), m->runtime, m->states);
    const uint64_t id = ctx->motors->pool.alloc();
    if (id == AGES_NULL_ID) {
        ctx->host.destroy(m);
        return AGES_ERR_BUFFER_TOO_SMALL;
    }
    ctx->motors->items[HandlePool::index(id)] = m;
    out_motor->id = id;
    return AGES_OK;
}

ages_result AGES_CALL motor_destroy(ages_plugin_ctx* ctx, ages_am_motor motor)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Motor* m = motor_find(ctx, motor);
    if (!m) return AGES_ERR_INVALID_HANDLE;
    ctx->host.destroy(m);
    ctx->motors->items[HandlePool::index(motor.id)] = nullptr;
    ctx->motors->pool.free(motor.id);
    return AGES_OK;
}

ages_result AGES_CALL motor_reset(ages_plugin_ctx* ctx, ages_am_motor motor)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Motor* m = motor_find(ctx, motor);
    if (!m) return AGES_ERR_INVALID_HANDLE;
    motor_state_init(model_of(*m), m->runtime, m->states);
    return AGES_OK;
}

ages_result AGES_CALL motors_update(ages_plugin_ctx* ctx, const ages_am_motors_packet* packet, uint32_t begin,
                                    uint32_t end)
{
    if (!ctx || !packet || begin > end || end > packet->count) return AGES_ERR_INVALID_ARG;
    if (begin < end && (!packet->motors || !packet->inputs || !packet->outputs)) return AGES_ERR_INVALID_ARG;
    if (!(packet->dt >= 0.0f) || !__builtin_isfinite(packet->dt)) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        Motor* m = motor_find(ctx, packet->motors[i]);
        if (!m) {
            packet->outputs[i] = ages_am_motor_output{};
            result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        motor_step(model_of(*m), m->runtime, m->states, packet->inputs[i], packet->dt, packet->outputs[i]);
    }
    return result;
}

}  // namespace api
}  // namespace am
}  // namespace ages
