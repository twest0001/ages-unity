// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/AudioModulationSystem.cpp
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusProxy.cpp
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusMixProxy.cpp
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationPatchProxy.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Proxies, handles and reference counts become index-parallel arrays; every bus of a bank is active in a world.
//  - Mix instances hold their stage values; a global per-bus value is a one-stage override instance.
//  - A re-created stage keeps the current value of the old one (as 5.9's SetMixData does).
//  - Sample-and-hold patch inputs latch on the first update. In 5.9 the initialised flag is set before
//    the inputs are read, so they are never sampled.
//  - Generators run before the buses read them; there is no command queue (MAIN calls apply at once).
#include "epic/mod/modulation.hpp"

#include "epic/mod/parameters.hpp"
#include "epic/mod/transform.hpp"

namespace ages {
namespace am {
namespace {

float bus_mix(const ages_am_parameter& p, float mix_value, float v)
{
    return __builtin_isnan(mix_value) ? v : param_mix(p, mix_value, v);
}

void update_generators(const ages_plugin_ctx* ctx, const Bank& bank, World& world, double dt)
{
    for (uint32_t i = 0; i < bank.generators.size(); ++i) {
        const ages_am_generator& g = bank.generators[i];
        GeneratorRecord& r = world.generators[i];
        if (g.kind == AGES_AM_GEN_LFO) {
            lfo_update(r.state, g, dt);
        } else if (g.kind == AGES_AM_GEN_AD_ENVELOPE) {
            ad_envelope_update(r.state, g, dt);
        } else {
            float level = 0.0f;
            const bool have = r.analyzer != 0 && analyzer_level(ctx, ages_am_analyzer{r.analyzer}, &level);
            level = have ? clampf(level * g.gain, 0.0f, 1.0f) : 0.0f;
            r.state.value = (g.flags & AGES_AM_GEN_FLAG_INVERT) ? 1.0f - level : level;
        }
    }
}

void reset_buses(const Bank& bank, World& world)
{
    for (uint32_t i = 0; i < bank.buses.size(); ++i) {
        const ages_am_bus& bus = bank.buses[i];
        BusState& s = world.buses[i];
        s.mix_value = __builtin_nanf("");
        s.generator_value = 1.0f;
        for (uint32_t k = 0; k < bus.generator_count; ++k) {
            const uint32_t g = bank.bus_generators[bus.first_generator + k];
            if (!(bank.generators[g].flags & AGES_AM_GEN_FLAG_BYPASS))
                s.generator_value *= world.generators[g].state.value;
        }
    }
}

/* True while the instance stays alive. */
bool update_mix(const Bank& bank, World& world, MixState& mix, double dt)
{
    if (mix.status == kMixEnabled && mix.duration >= 0.0) {
        mix.time_left -= dt;
        if (mix.time_left <= 0.0) mix.status = kMixStopping;
    }
    bool request_stop = true;
    for (uint32_t i = 0; i < mix.stage_count; ++i) {
        StageState& stage = mix.stages[i];
        if (stage.bus_index == kNone) continue;
        const ages_am_bus& bus = bank.buses[stage.bus_index];
        const ages_am_parameter& param = bank.parameters[bus.parameter];
        MixValue& value = stage.value;
        value.update(dt);
        const float current = value.current();
        if (mix.status == kMixStopping) {
            value.target = clampf(bus.default_value, 0.0f, 1.0f);
            value.set_active_fade(kFadeRelease);
            if (!nearly_equal(value.target, current)) request_stop = false;
        } else {
            request_stop = false;
        }
        BusState& s = world.buses[stage.bus_index];
        s.mix_value = bus_mix(param, s.mix_value, current);
    }
    return !request_stop;
}

void finish_buses(const Bank& bank, World& world)
{
    for (uint32_t i = 0; i < bank.buses.size(); ++i) {
        const ages_am_bus& bus = bank.buses[i];
        const ages_am_parameter& param = bank.parameters[bus.parameter];
        BusState& s = world.buses[i];
        const float mixed = bus_mix(param, s.mix_value, clampf(bus.default_value, 0.0f, 1.0f)) * s.generator_value;
        s.value = param_clamps(param) ? clampf(mixed, 0.0f, 1.0f) : mixed;
    }
}

void update_patches(const Bank& bank, World& world)
{
    for (uint32_t i = 0; i < bank.patches.size(); ++i) {
        const ages_am_patch& patch = bank.patches[i];
        const ages_am_parameter& param = bank.parameters[patch.parameter];
        PatchState& s = world.patches[i];
        if (patch.flags & AGES_AM_PATCH_FLAG_BYPASS) {
            s.value = param.default_value;
            continue;
        }
        const bool first = !s.initialized;
        if (first) {
            s.sample_hold = param.default_value;
            s.initialized = 1;
        }
        float value = param.default_value;
        for (uint32_t k = 0; k < patch.input_count; ++k) {
            const ages_am_patch_input& in = bank.patch_inputs[patch.first_input + k];
            const bool hold = (in.flags & AGES_AM_INPUT_FLAG_SAMPLE_AND_HOLD) != 0;
            if (hold && !first) continue;
            if (bank.buses[in.bus].flags & AGES_AM_BUS_FLAG_BYPASS) continue;
            const float stage = apply_transform(in.transform, bank.curve_keys.data(), world.buses[in.bus].value);
            if (hold)
                s.sample_hold = param_mix(param, s.sample_hold, stage);
            else
                value = param_mix(param, value, stage);
        }
        value = param_mix(param, value, s.sample_hold);
        s.value = param_clamps(param) ? clampf(value, 0.0f, 1.0f) : value;
    }
}

} // namespace

uint32_t world_bus_index(const World& world, uint32_t bus_id)
{
    for (uint32_t i = 0; i < world.buses.size(); ++i)
        if (world.buses[i].id == bus_id) return i;
    return kNone;
}

MixState* world_find_mix(World& world, uint32_t mix_id, bool bus_override)
{
    const uint32_t flags = bus_override ? kMixIsBusOverride : 0u;
    for (MixState& mix : world.mixes)
        if (mix.mix_id == mix_id && (mix.flags & kMixIsBusOverride) == flags) return &mix;
    return nullptr;
}

ages_result world_activate_mix(const Bank& bank, World& world, const ages_am_mix& mix)
{
    MixState* existing = world_find_mix(world, mix.id, false);
    const bool retrigger = existing && (mix.flags & AGES_AM_MIX_FLAG_RETRIGGER);
    float kept[AGES_AM_MAX_STAGES_PER_MIX];
    for (uint32_t i = 0; i < mix.stage_count; ++i) {
        const ages_am_bus& bus = bank.buses[bank.stages[mix.first_stage + i].bus];
        /* A new stage starts at the parameter's default, an old one where it is. */
        kept[i] = bank.parameters[bus.parameter].default_value;
        if (retrigger) {
            kept[i] = clampf(bus.default_value, 0.0f, 1.0f);
        } else if (existing) {
            for (uint32_t k = 0; k < existing->stage_count; ++k)
                if (existing->stages[k].bus_id == bus.id) kept[i] = existing->stages[k].value.current();
        }
    }
    if (!existing) {
        if (world.mixes.size() >= kMaxMixInstances) return AGES_ERR_BUFFER_TOO_SMALL;
        if (!world.mixes.resize(world.mixes.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
        existing = &world.mixes.back();
        existing->mix_id = mix.id;
        existing->flags = 0;
    }
    existing->status = kMixEnabled;
    existing->duration = mix.duration;
    existing->time_left = mix.duration >= 0.0 ? mix.duration : 0.0;
    existing->stage_count = mix.stage_count;
    for (uint32_t i = 0; i < mix.stage_count; ++i) {
        const ages_am_stage& src = bank.stages[mix.first_stage + i];
        StageState& stage = existing->stages[i];
        stage.bus_id = bank.buses[src.bus].id;
        stage.bus_index = src.bus;
        stage.value.init(kept[i], src.value, src.attack_time, src.release_time);
    }
    return AGES_OK;
}

void world_evaluate(const ages_plugin_ctx* ctx, const Bank& bank, World& world, double dt)
{
    update_generators(ctx, bank, world, dt);
    reset_buses(bank, world);
    for (uint32_t i = 0; i < world.mixes.size();) {
        if (update_mix(bank, world, world.mixes[i], dt))
            ++i;
        else
            world.mixes.remove_at(i);
    }
    finish_buses(bank, world);
    update_patches(bank, world);
}

} // namespace am
} // namespace ages
