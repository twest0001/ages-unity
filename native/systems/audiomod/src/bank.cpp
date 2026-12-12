// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bank registration: validate the host's arrays (untrusted) and copy them.
#include "src/world.hpp"

namespace ages {
namespace am {
namespace {

bool finite(float v) { return __builtin_isfinite(v); }

bool range_ok(uint32_t first, uint32_t count, uint32_t total) { return first <= total && count <= total - first; }

/* Ids are non-zero and unique within one array. */
template <class T>
bool ids_ok(const T* items, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        if (items[i].id == 0 || items[i].id == AGES_AM_ALL) return false;
        for (uint32_t j = 0; j < i; ++j)
            if (items[j].id == items[i].id) return false;
    }
    return true;
}

bool parameters_ok(const ages_am_bank_desc& d)
{
    for (uint32_t i = 0; i < d.parameter_count; ++i) {
        const ages_am_parameter& p = d.parameters[i];
        if (p.kind < AGES_AM_PARAM_PLAIN || p.kind > AGES_AM_PARAM_ADDITIVE) return false;
        if (!finite(p.default_value) || !finite(p.unit_min) || !finite(p.unit_max)) return false;
        if ((p.kind == AGES_AM_PARAM_LPF || p.kind == AGES_AM_PARAM_HPF) &&
            !(p.unit_min > 0.0f && p.unit_max >= p.unit_min))
            return false;
    }
    return ids_ok(d.parameters, d.parameter_count);
}

bool generators_ok(const ages_am_bank_desc& d)
{
    for (uint32_t i = 0; i < d.generator_count; ++i) {
        const ages_am_generator& g = d.generators[i];
        if (g.kind < AGES_AM_GEN_LFO || g.kind > AGES_AM_GEN_FOLLOWER) return false;
        if (g.kind == AGES_AM_GEN_LFO && (g.shape < AGES_AM_LFO_SINE || g.shape > AGES_AM_LFO_RANDOM_SAMPLE_HOLD))
            return false;
        const float values[] = {g.frequency,   g.amplitude,    g.offset,     g.phase,       g.pulse_width,
                                g.exponential_factor, g.attack_time, g.decay_time, g.attack_curve, g.decay_curve,
                                g.gain};
        for (float v : values)
            if (!finite(v)) return false;
    }
    return ids_ok(d.generators, d.generator_count);
}

bool buses_ok(const ages_am_bank_desc& d)
{
    for (uint32_t i = 0; i < d.bus_count; ++i) {
        const ages_am_bus& b = d.buses[i];
        if (b.parameter >= d.parameter_count || !finite(b.default_value)) return false;
        if (!range_ok(b.first_generator, b.generator_count, d.bus_generator_count)) return false;
    }
    for (uint32_t i = 0; i < d.bus_generator_count; ++i)
        if (d.bus_generators[i] >= d.generator_count) return false;
    return ids_ok(d.buses, d.bus_count);
}

bool patches_ok(const ages_am_bank_desc& d)
{
    for (uint32_t i = 0; i < d.patch_count; ++i) {
        const ages_am_patch& p = d.patches[i];
        if (p.parameter >= d.parameter_count || p.input_count > AGES_AM_MAX_PATCH_INPUTS) return false;
        if (!range_ok(p.first_input, p.input_count, d.patch_input_count)) return false;
    }
    for (uint32_t i = 0; i < d.patch_input_count; ++i) {
        const ages_am_patch_input& in = d.patch_inputs[i];
        const ages_am_transform& t = in.transform;
        if (in.bus >= d.bus_count || t.kind < AGES_AM_CURVE_LINEAR || t.kind > AGES_AM_CURVE_CUSTOM) return false;
        if (!finite(t.scalar) || !range_ok(t.first_key, t.key_count, d.curve_key_count)) return false;
    }
    for (uint32_t i = 0; i < d.curve_key_count; ++i)
        if (!finite(d.curve_keys[i].time) || !finite(d.curve_keys[i].value)) return false;
    return ids_ok(d.patches, d.patch_count);
}

bool mixes_ok(const ages_am_bank_desc& d)
{
    for (uint32_t i = 0; i < d.mix_count; ++i) {
        const ages_am_mix& m = d.mixes[i];
        if (m.stage_count > AGES_AM_MAX_STAGES_PER_MIX || !range_ok(m.first_stage, m.stage_count, d.stage_count))
            return false;
        if (!__builtin_isfinite(m.duration)) return false;
    }
    for (uint32_t i = 0; i < d.stage_count; ++i) {
        const ages_am_stage& s = d.stages[i];
        if (s.bus >= d.bus_count || !finite(s.value) || !(s.attack_time >= 0.0f) || !(s.release_time >= 0.0f) ||
            !finite(s.attack_time) || !finite(s.release_time))
            return false;
    }
    return ids_ok(d.mixes, d.mix_count);
}

bool ambience_ok(const ages_am_bank_desc& d)
{
    for (uint32_t i = 0; i < d.layer_count; ++i) {
        const ages_am_layer& l = d.layers[i];
        const float values[] = {l.sound_duration,  l.volume_base,     l.pitch_base,      l.volume_min,
                                l.volume_max,      l.pitch_min,       l.pitch_max,       l.fade_in_min,
                                l.fade_in_max,     l.fade_out_min,    l.fade_out_max,    l.first_delay_min,
                                l.first_delay_max, l.spawn_delay_min, l.spawn_delay_max, l.distance_min,
                                l.distance_max,    l.angle_min,       l.angle_max,       l.height_min,
                                l.height_max,      l.duration_min,    l.duration_max,    l.azimuth_min,
                                l.azimuth_max,     l.altitude_min,    l.altitude_max,    l.trace_distance,
                                l.trace_vector.x,  l.trace_vector.y,  l.trace_vector.z,  l.point_radius};
        for (float v : values)
            if (!finite(v)) return false;
        if (l.max_voices < 0 || l.max_voices > int32_t(AGES_AM_MAX_VOICES)) return false;
    }
    for (uint32_t i = 0; i < d.palette_entry_count; ++i) {
        const ages_am_palette_entry& e = d.palette_entries[i];
        if (e.layer >= d.layer_count || !finite(e.volume) || !finite(e.pitch) || !finite(e.fade_in) ||
            !finite(e.fade_out))
            return false;
    }
    for (uint32_t i = 0; i < d.palette_count; ++i)
        if (!range_ok(d.palettes[i].first_entry, d.palettes[i].entry_count, d.palette_entry_count)) return false;
    return ids_ok(d.layers, d.layer_count) && ids_ok(d.palettes, d.palette_count);
}

bool arrays_ok(const ages_am_bank_desc& d)
{
    struct Item {
        const void* data;
        uint32_t count;
        uint32_t limit;
    };
    const Item items[] = {
        {d.parameters, d.parameter_count, AGES_AM_MAX_PARAMETERS},
        {d.buses, d.bus_count, AGES_AM_MAX_BUSES},
        {d.bus_generators, d.bus_generator_count, AGES_AM_MAX_BUSES * 8u},
        {d.generators, d.generator_count, AGES_AM_MAX_GENERATORS},
        {d.patches, d.patch_count, AGES_AM_MAX_PATCHES},
        {d.patch_inputs, d.patch_input_count, AGES_AM_MAX_PATCHES * AGES_AM_MAX_PATCH_INPUTS},
        {d.mixes, d.mix_count, AGES_AM_MAX_MIXES},
        {d.stages, d.stage_count, AGES_AM_MAX_MIXES * AGES_AM_MAX_STAGES_PER_MIX},
        {d.curve_keys, d.curve_key_count, AGES_AM_MAX_CURVE_KEYS},
        {d.layers, d.layer_count, AGES_AM_MAX_LAYERS},
        {d.palette_entries, d.palette_entry_count, AGES_AM_MAX_LAYERS * AGES_AM_MAX_PALETTES},
        {d.palettes, d.palette_count, AGES_AM_MAX_PALETTES},
    };
    for (const Item& item : items)
        if (item.count > item.limit || (item.count && !item.data)) return false;
    return true;
}

template <class T>
bool copy(const Host& host, Array<T>& out, const T* data, uint32_t count)
{
    out.init(host, AGES_MEM_ASSET);
    return out.append(data, count);
}

Bank** bank_slot(const ages_plugin_ctx* ctx, uint32_t bank_id)
{
    for (Bank*& bank : ctx->banks->items)
        if (bank && bank->id == bank_id) return &bank;
    return nullptr;
}

}  // namespace

Bank* bank_find(const ages_plugin_ctx* ctx, uint32_t bank_id)
{
    Bank** slot = bank_slot(ctx, bank_id);
    return slot ? *slot : nullptr;
}

void bank_destroy(const ages_plugin_ctx* ctx, Bank* bank) { ctx->host.destroy(bank); }

namespace api {

ages_result AGES_CALL bank_register(ages_plugin_ctx* ctx, uint32_t bank_id, const ages_am_bank_desc* desc)
{
    if (!ctx || !bank_id || !desc || desc->size < sizeof *desc || desc->version != 1) return AGES_ERR_INVALID_ARG;
    const ages_am_bank_desc& d = *desc;
    if (!arrays_ok(d) || !parameters_ok(d) || !generators_ok(d) || !buses_ok(d) || !patches_ok(d) || !mixes_ok(d) ||
        !ambience_ok(d))
        return AGES_ERR_INVALID_ARG;

    Bank** slot = bank_slot(ctx, bank_id);
    if (!slot) {
        for (Bank*& candidate : ctx->banks->items)
            if (!candidate) {
                slot = &candidate;
                break;
            }
        if (!slot) return AGES_ERR_BUFFER_TOO_SMALL;
    }

    const Host& host = ctx->host;
    Bank* bank = host.create<Bank>();
    if (!bank) return AGES_ERR_OUT_OF_MEMORY;
    bank->id = bank_id;
    if (!copy(host, bank->parameters, d.parameters, d.parameter_count) ||
        !copy(host, bank->buses, d.buses, d.bus_count) ||
        !copy(host, bank->bus_generators, d.bus_generators, d.bus_generator_count) ||
        !copy(host, bank->generators, d.generators, d.generator_count) ||
        !copy(host, bank->patches, d.patches, d.patch_count) ||
        !copy(host, bank->patch_inputs, d.patch_inputs, d.patch_input_count) ||
        !copy(host, bank->mixes, d.mixes, d.mix_count) || !copy(host, bank->stages, d.stages, d.stage_count) ||
        !copy(host, bank->curve_keys, d.curve_keys, d.curve_key_count) ||
        !copy(host, bank->layers, d.layers, d.layer_count) ||
        !copy(host, bank->palette_entries, d.palette_entries, d.palette_entry_count) ||
        !copy(host, bank->palettes, d.palettes, d.palette_count)) {
        bank_destroy(ctx, bank);
        return AGES_ERR_OUT_OF_MEMORY;
    }

    /* Bring the worlds of a replaced bank over before the old one goes. */
    Worlds& worlds = *ctx->worlds;
    WorldArrays staged[AGES_AM_MAX_WORLDS];
    for (uint32_t i = 0; i < worlds.pool.size(); ++i) {
        const uint32_t w = worlds.pool.index_at(i);
        const World* world = worlds.items[w];
        if (world && world->bank_id == bank_id && !world_prepare(ctx, *bank, *world, staged[w])) {
            bank_destroy(ctx, bank);
            return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    for (uint32_t i = 0; i < worlds.pool.size(); ++i) {
        const uint32_t w = worlds.pool.index_at(i);
        World* world = worlds.items[w];
        if (world && world->bank_id == bank_id) world_commit(*world, staged[w]);
    }
    if (*slot) bank_destroy(ctx, *slot);
    *slot = bank;
    return AGES_OK;
}

ages_result AGES_CALL bank_unregister(ages_plugin_ctx* ctx, uint32_t bank_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Bank** slot = bank_slot(ctx, bank_id);
    if (!slot) return AGES_ERR_NOT_FOUND;
    const Worlds& worlds = *ctx->worlds;
    for (uint32_t i = 0; i < worlds.pool.size(); ++i) {
        const World* world = worlds.items[worlds.pool.index_at(i)];
        if (world && world->bank_id == bank_id) return AGES_ERR_STATE;
    }
    bank_destroy(ctx, *slot);
    *slot = nullptr;
    return AGES_OK;
}

}  // namespace api
}  // namespace am
}  // namespace ages
