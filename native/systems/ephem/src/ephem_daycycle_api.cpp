// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The clock, keyframed channels and blend modifiers.
#include "ephem_internal.hpp"

namespace ages {
namespace ephem {
namespace {

bool keys_ok(const ages_ephem_key* keys, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        const ages_ephem_key& k = keys[i];
        if (!finite(k.time_hours) || !finite(k.value) || !finite(k.in_tangent) || !finite(k.out_tangent)) return false;
        if (i && !(k.time_hours > keys[i - 1].time_hours)) return false;
    }
    return true;
}

uint32_t find_channel(const Instance& inst, uint32_t id)
{
    for (uint32_t i = 0; i < inst.channels.size(); ++i)
        if (inst.channels[i].id == id) return i;
    return UINT32_MAX;
}

uint32_t find_modifier(const Instance& inst, uint32_t id)
{
    for (uint32_t i = 0; i < inst.modifiers.size(); ++i)
        if (inst.modifiers[i].id == id) return i;
    return UINT32_MAX;
}

double base_time(const Instance& inst)
{
    return (inst.clock.flags & AGES_EPHEM_CLOCK_STATIC_TIME) ? inst.clock.static_time_hours : inst.clock.time_hours;
}

}  // namespace

float evaluate_keys(const ages_ephem_key* keys, uint32_t count, int32_t interp, float time, float day_length)
{
    if (count == 0) return 0.0f;
    if (count == 1) return keys[0].value;
    // The segment from the last key at or before `time`, wrapping over midnight.
    uint32_t i = count - 1;
    for (uint32_t k = 0; k < count && keys[k].time_hours <= time; ++k) i = k;
    const bool wraps = time < keys[0].time_hours || i == count - 1;
    if (wraps) i = count - 1;
    const ages_ephem_key& a = keys[i];
    const ages_ephem_key& b = keys[wraps ? 0 : i + 1];
    float span = b.time_hours - a.time_hours;
    float offset = time - a.time_hours;
    if (wraps) {
        span += day_length;
        if (offset < 0.0f) offset += day_length;
    }
    if (interp == AGES_EPHEM_INTERP_STEP || !(span > 0.0f)) return a.value;
    float t = offset / span;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    if (interp == AGES_EPHEM_INTERP_LINEAR) return a.value + (b.value - a.value) * t;
    const float t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * a.value + (t3 - 2 * t2 + t) * span * a.out_tangent + (-2 * t3 + 3 * t2) * b.value +
           (t3 - t2) * span * b.in_tangent;
}

void free_channels(const Host& host, Instance* instance)
{
    for (uint32_t i = 0; i < instance->channels.size(); ++i) host.free(instance->channels[i].keys);
    instance->channels.clear();
}

ages_result AGES_CALL set_time_curve(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_key* keys,
                                     uint32_t count, int32_t interp)
{
    if (!ctx || count > AGES_EPHEM_MAX_KEYS || (count && !keys) || interp < 0 || interp > 2)
        return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (!keys_ok(keys, count)) return AGES_ERR_INVALID_ARG;
    if (!inst->curve.reserve(count)) return AGES_ERR_OUT_OF_MEMORY;
    inst->curve.clear();
    inst->curve.append(keys, count);
    inst->curve_interp = interp;
    return AGES_OK;
}

ages_result AGES_CALL channel_set(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_channel_desc* desc)
{
    if (!ctx || !desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != 1) return AGES_ERR_VERSION;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (desc->kind < 0 || desc->kind > AGES_EPHEM_CHANNEL_SUN_ANGLE || desc->interp < 0 || desc->interp > 2 ||
        !finite(desc->amplitude) || !finite(desc->frequency) || !finite(desc->phase_shift) ||
        !finite(desc->vertical_shift))
        return AGES_ERR_INVALID_ARG;

    Channel c = {};
    c.id = desc->id;
    c.kind = desc->kind;
    c.interp = desc->interp;
    c.amplitude = desc->amplitude;
    c.frequency = desc->frequency;
    c.phase_shift = desc->phase_shift;
    c.vertical_shift = desc->vertical_shift;
    if (c.kind == AGES_EPHEM_CHANNEL_KEYS) {
        const ages_cview& v = desc->keys;
        if (v.count > AGES_EPHEM_MAX_KEYS || (v.count && (!v.data || v.stride != sizeof(ages_ephem_key))))
            return AGES_ERR_INVALID_ARG;
        const ages_ephem_key* keys = static_cast<const ages_ephem_key*>(v.data);
        if (!keys_ok(keys, uint32_t(v.count))) return AGES_ERR_INVALID_ARG;
        c.key_count = uint32_t(v.count);
        if (c.key_count) {
            c.keys = ctx->host.alloc<ages_ephem_key>(c.key_count, AGES_MEM_STATE);
            if (!c.keys) return AGES_ERR_OUT_OF_MEMORY;
            memcpy(c.keys, keys, size_t(c.key_count) * sizeof(ages_ephem_key));
        }
    }
    const uint32_t at = find_channel(*inst, c.id);
    if (at != UINT32_MAX) {
        ctx->host.free(inst->channels[at].keys);
        inst->channels[at] = c;
        return AGES_OK;
    }
    if (inst->channels.size() >= AGES_EPHEM_MAX_CHANNELS) {
        ctx->host.free(c.keys);
        return AGES_ERR_STATE;
    }
    if (!inst->channels.push(c)) {
        ctx->host.free(c.keys);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL channel_remove(ages_plugin_ctx* ctx, ages_ephem ephem, uint32_t channel_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const uint32_t at = find_channel(*inst, channel_id);
    if (at == UINT32_MAX) return AGES_ERR_NOT_FOUND;
    ctx->host.free(inst->channels[at].keys);
    inst->channels.remove_at(at);
    return AGES_OK;
}

ages_result AGES_CALL modifier_set(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_modifier_desc* desc)
{
    if (!ctx || !desc || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != 1) return AGES_ERR_VERSION;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const ages_cview& v = desc->overrides;
    if (desc->id == 0 || desc->mode < 0 || desc->mode > AGES_EPHEM_MODIFIER_TIME || !finite(desc->blend_distance) ||
        !finite(desc->blend_time_s) || !finite(desc->static_time_hours) || v.count > AGES_EPHEM_MAX_OVERRIDES ||
        (v.count && (!v.data || v.stride != sizeof(ages_ephem_override))))
        return AGES_ERR_INVALID_ARG;

    Modifier m = {};
    m.id = desc->id;
    m.priority = desc->priority;
    m.mode = desc->mode;
    m.flags = desc->flags & AGES_EPHEM_MODIFIER_STATIC_TIME;
    m.blend_distance = desc->blend_distance;
    m.blend_time_s = desc->blend_time_s;
    m.static_time_hours = float(ages_ephem_epic_wrap_time(desc->static_time_hours, inst->clock.day_length_hours));
    m.override_count = uint32_t(v.count);
    const ages_ephem_override* overrides = static_cast<const ages_ephem_override*>(v.data);
    for (uint32_t i = 0; i < m.override_count; ++i) {
        if (!finite(overrides[i].value)) return AGES_ERR_INVALID_ARG;
        m.overrides[i] = overrides[i];
    }
    m.enabled = 1;

    const uint32_t old = find_modifier(*inst, m.id);
    if (old != UINT32_MAX) {  // keep the blend state of a replaced modifier
        m.enabled = inst->modifiers[old].enabled;
        m.signed_distance = inst->modifiers[old].signed_distance;
        m.ramp = inst->modifiers[old].ramp;
        inst->modifiers.remove_at(old);
    } else if (inst->modifiers.size() >= AGES_EPHEM_MAX_MODIFIERS) {
        return AGES_ERR_STATE;
    }
    uint32_t at = 0;
    while (at < inst->modifiers.size() && inst->modifiers[at].priority >= m.priority) ++at;
    return inst->modifiers.insert(at, m) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result AGES_CALL modifier_remove(ages_plugin_ctx* ctx, ages_ephem ephem, uint32_t modifier_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const uint32_t at = find_modifier(*inst, modifier_id);
    if (at == UINT32_MAX) return AGES_ERR_NOT_FOUND;
    inst->modifiers.remove_at(at);
    return AGES_OK;
}

ages_result AGES_CALL modifiers_update(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_modifier_input* inputs,
                                       uint32_t count)
{
    if (!ctx || (count && !inputs)) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t at = find_modifier(*inst, inputs[i].id);
        if (at == UINT32_MAX || !finite(inputs[i].signed_distance)) continue;
        inst->modifiers[at].enabled = inputs[i].enabled ? 1u : 0u;
        inst->modifiers[at].signed_distance = inputs[i].signed_distance;
    }
    return AGES_OK;
}

ages_result AGES_CALL advance(ages_plugin_ctx* ctx, ages_ephem ephem, double dt_s)
{
    if (!ctx || !finite(dt_s) || !(dt_s >= 0.0)) return AGES_ERR_INVALID_ARG;
    Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    if (dt_s > 1e9) dt_s = 1e9;  // keeps the new time finite
    ages_ephem_clock& clock = inst->clock;
    if (clock.flags & AGES_EPHEM_CLOCK_RUN) {
        int32_t days = 0;
        clock.time_hours = ages_ephem_epic_clock_advance(clock.time_hours, clock.day_length_hours,
                                                         clock.time_per_cycle_s, dt_s, &days);
        if (days && (clock.flags & AGES_EPHEM_CLOCK_ADVANCE_DATE)) {
            ephem_epic_datetime noon = { inst->date.year, inst->date.month, inst->date.day, 12, 0, 0.0 };
            ephem_epic_datetime next;
            ages_ephem_epic_utc_from_julian(ages_ephem_epic_julian_from_utc(&noon) + days, &next);
            if (next.year >= 1 && next.year <= 9999) {
                inst->date.year = next.year;
                inst->date.month = next.month;
                inst->date.day = next.day;
            }
        }
    }

    ephem_epic_time_vote votes[AGES_EPHEM_MAX_MODIFIERS];
    uint32_t vote_count = 0;
    float vote_weight = 0.0f;
    const float dt = float(dt_s);
    for (uint32_t i = 0; i < inst->modifiers.size(); ++i) {
        Modifier& m = inst->modifiers[i];
        float wanted = 0.0f;
        if (m.enabled) {
            if (m.mode == AGES_EPHEM_MODIFIER_GLOBAL) wanted = 1.0f;
            else if (m.mode == AGES_EPHEM_MODIFIER_VOLUME)
                wanted = ages_ephem_epic_volume_weight(m.signed_distance, m.blend_distance);
            else wanted = m.signed_distance < 0.0f ? 1.0f : 0.0f;
        }
        const float weight = ages_ephem_epic_ramp_step(&m.ramp, wanted, m.blend_time_s, dt,
                                                       m.mode == AGES_EPHEM_MODIFIER_TIME);
        if (m.flags & AGES_EPHEM_MODIFIER_STATIC_TIME) {
            votes[vote_count].priority = m.priority;
            votes[vote_count].weight = weight;
            votes[vote_count].time_hours = m.static_time_hours;
            vote_weight += weight;
            ++vote_count;
        }
    }
    if (vote_weight > 0.0f) {
        inst->time_used = ages_ephem_epic_static_time(votes, vote_count, float(base_time(*inst)),
                                                      float(clock.day_length_hours), &inst->blend);
    } else {
        inst->blend = {};
        inst->time_used = base_time(*inst);
    }
    return AGES_OK;
}

ages_result AGES_CALL sample_channels(ages_plugin_ctx* ctx, ages_ephem ephem, const uint32_t* ids, uint32_t count,
                                      float* values, uint8_t* found)
{
    if (!ctx || (count && (!ids || !values))) return AGES_ERR_INVALID_ARG;
    const Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const float day = float(inst->clock.day_length_hours);
    float time = float(inst->time_used);
    if (!inst->curve.empty())
        time = float(ages_ephem_epic_wrap_time(
            evaluate_keys(inst->curve.data(), inst->curve.size(), inst->curve_interp, time, day), day));
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t at = find_channel(*inst, ids[i]);
        if (found) found[i] = at != UINT32_MAX;
        float v = 0.0f;
        if (at != UINT32_MAX) {
            const Channel& c = inst->channels[at];
            if (c.kind == AGES_EPHEM_CHANNEL_KEYS) {
                v = evaluate_keys(c.keys, c.key_count, c.interp, time, day);
            } else if (c.kind == AGES_EPHEM_CHANNEL_SINE) {
                v = float(c.amplitude * sin(kTwoPi * c.frequency * (time / day - c.phase_shift)) + c.vertical_shift);
            } else {
                v = float(0.5 * kPi + kTwoPi * (time / day));
            }
            // Lowest priority first, so higher priorities win.
            for (uint32_t k = inst->modifiers.size(); k > 0; --k) {
                const Modifier& m = inst->modifiers[k - 1];
                for (uint32_t o = 0; o < m.override_count; ++o)
                    if (m.overrides[o].channel == ids[i]) v += (m.overrides[o].value - v) * m.ramp.weight;
            }
        }
        values[i] = v;
    }
    return AGES_OK;
}

ages_result AGES_CALL modifier_weights(ages_plugin_ctx* ctx, ages_ephem ephem, const uint32_t* ids, uint32_t count,
                                       float* weights)
{
    if (!ctx || (count && (!ids || !weights))) return AGES_ERR_INVALID_ARG;
    const Instance* inst = ctx->get(ephem);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t at = find_modifier(*inst, ids[i]);
        weights[i] = at == UINT32_MAX ? 0.0f : inst->modifiers[at].ramp.weight;
    }
    return AGES_OK;
}

}  // namespace ephem
}  // namespace ages
