// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/FX/Niagara/Source/Niagara/Private/Stateless/NiagaraStatelessEmitterInstance.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Spawn bookkeeping of an analytic emitter: loops append spawn groups, groups
// die with their last particle, and the plan trims them to the live slots.

#include "ages/vfx_kernel.h"
#include "ages/vfx_random.h"

namespace {

constexpr uint32_t kExtendCap = 1000000000u;  // a rate group is not extended past this
constexpr uint32_t kRollSalt = 0x4C4F4F50u;   // keeps per-loop rolls apart from particle randoms

// One float in [0, 1) per (emitter, loop, roll).
float roll(uint32_t seed, uint32_t loop, uint32_t which)
{
    uint32_t v[4] = {seed, loop, kRollSalt, which};
    ages_vfx_pcg4d(v);
    return ages_vfx_unorm(v[0]);
}

float mix(float lo, float hi, float r) { return lo + (hi - lo) * r; }

bool dead(const ages_vfx_kernel_group& g, double age)
{
    const double last = g.start_time + double(g.count ? g.count - 1 : 0) * double(g.interval);
    return !g.count || age >= last + double(g.lifetime_max);
}

void prune(ages_vfx_kernel_emitter* e)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < e->group_count; ++i)
        if (!dead(e->groups[i], e->age)) e->groups[kept++] = e->groups[i];
    e->group_count = kept;
}

// Returns 1 if the oldest group had to be dropped to make room.
uint32_t push(ages_vfx_kernel_emitter* e, const ages_vfx_kernel_group& g)
{
    uint32_t dropped = 0;
    if (e->group_count == AGES_VFX_MAX_SPAWN_GROUPS) prune(e);
    if (e->group_count == AGES_VFX_MAX_SPAWN_GROUPS) {
        for (uint32_t i = 1; i < e->group_count; ++i) e->groups[i - 1] = e->groups[i];
        --e->group_count;
        dropped = 1;
    }
    e->groups[e->group_count++] = g;
    return dropped;
}

// Particles of `g` born at or before `age`.
uint32_t born(const ages_vfx_kernel_group& g, double age)
{
    if (age < g.start_time) return 0;
    if (!(g.interval > 0.0f)) return g.count;
    const double n = __builtin_floor((age - g.start_time) / double(g.interval)) + 1.0;
    return n >= double(g.count) ? g.count : uint32_t(n);
}

// The delay ahead of loop `loop`.
double delay_of(const ages_vfx_emitter_desc* d, uint32_t loop)
{
    return loop && (d->flags & AGES_VFX_EMITTER_DELAY_FIRST_LOOP) ? 0.0 : double(d->loop_delay);
}

uint32_t append_loop(ages_vfx_kernel_emitter* e, const ages_vfx_emitter_desc* d, const ages_vfx_burst* bursts,
                     uint32_t seed, double loop_start, double loop_end)
{
    const uint32_t loop = e->loop_index;
    uint32_t dropped = 0;

    // Rate: rolled once per loop; the fraction of a particle carries over.
    const float rate = mix(d->spawn_rate_min, d->spawn_rate_max, roll(seed, loop, 0));
    if (rate > 0.0f && d->spawn_probability > 0.0f) {
        double start = loop_start + delay_of(d, loop) - e->residual_time;
        if (start > loop_end) start = loop_end;
        const double want = __builtin_floor((loop_end - start) * double(rate));
        const uint32_t n = want >= double(kExtendCap) ? kExtendCap : (want > 0.0 ? uint32_t(want) : 0u);
        const double spawn_end = start + double(n) / double(rate);
        if (n) {
            const float interval = 1.0f / rate;
            ages_vfx_kernel_group* last = e->group_count ? &e->groups[e->group_count - 1] : nullptr;
            const bool extend =
                last && last->interval == interval && last->probability == d->spawn_probability &&
                last->lifetime_min == d->lifetime_min && last->lifetime_max == d->lifetime_max &&
                last->id_first + last->count == e->next_id && last->count < kExtendCap - n &&
                __builtin_fabs(last->start_time + double(last->count) * double(interval) - start) < 1e-4;
            if (extend) {
                last->count += n;
            } else {
                const ages_vfx_kernel_group g = {start,           interval,   d->spawn_probability, d->lifetime_min,
                                                 d->lifetime_max, e->next_id, n};
                dropped += push(e, g);
            }
            e->next_id += n;
        }
        e->residual_time = loop_end - spawn_end;
    }

    // Bursts of this loop: one group each, probability rolled for the whole burst.
    for (uint32_t i = 0; i < d->burst_count; ++i) {
        const ages_vfx_burst& b = bursts[i];
        if (b.loop_limit && loop >= b.loop_limit) continue;
        if (!(b.time < d->loop_duration)) continue;
        if (!(roll(seed, loop, 16u + i) < b.probability)) continue;
        const uint32_t span = b.count_max - b.count_min;
        uint32_t extra = uint32_t(roll(seed, loop, 32u + i) * float(span + 1u));
        if (extra > span) extra = span;
        const uint32_t n = b.count_min + extra;
        if (!n) continue;
        const ages_vfx_kernel_group g = {loop_start + delay_of(d, loop) + double(b.time),
                                         0.0f,
                                         1.0f,
                                         d->lifetime_min,
                                         d->lifetime_max,
                                         e->next_id,
                                         n};
        dropped += push(e, g);
        e->next_id += n;
    }
    return dropped;
}

}  // namespace

void ages_vfx_kernel_reset(ages_vfx_kernel_emitter* e)
{
    __builtin_memset(e, 0, sizeof(*e));
    e->flags = AGES_VFX_KERNEL_SPAWNING;
}

uint32_t ages_vfx_kernel_step(ages_vfx_kernel_emitter* e, const ages_vfx_emitter_desc* desc,
                              const ages_vfx_burst* bursts, uint32_t seed, double dt)
{
    e->age += dt;
    uint32_t dropped = 0;
    while ((e->flags & AGES_VFX_KERNEL_SPAWNING) && e->loop_end <= e->age) {
        if (desc->loop_count && e->loop_index >= desc->loop_count) {
            e->flags &= ~AGES_VFX_KERNEL_SPAWNING;
            break;
        }
        const double start = e->loop_end;
        const double end = start + delay_of(desc, e->loop_index) + double(desc->loop_duration);
        dropped += append_loop(e, desc, bursts, seed, start, end);
        e->loop_end = end;
        ++e->loop_index;
    }
    prune(e);
    return dropped;
}

void ages_vfx_kernel_stop(ages_vfx_kernel_emitter* e)
{
    e->flags &= ~AGES_VFX_KERNEL_SPAWNING;
    e->residual_time = 0.0;
    for (uint32_t i = 0; i < e->group_count; ++i) e->groups[i].count = born(e->groups[i], e->age);
    prune(e);
}

uint32_t ages_vfx_kernel_plan(const ages_vfx_kernel_emitter* e, const ages_vfx_emitter_desc* desc,
                              ages_vfx_spawn_group* out, uint32_t* out_slot_count)
{
    uint32_t count = 0;
    uint64_t total = 0;
    for (uint32_t i = 0; i < e->group_count; ++i) {
        const ages_vfx_kernel_group& g = e->groups[i];
        const uint32_t alive_end = born(g, e->age);
        const double since = e->age - g.start_time;
        uint32_t first = 0;  // slots before this one are older than lifetime_max
        if (since >= double(g.lifetime_max)) {
            if (g.interval > 0.0f) {
                const double k = __builtin_floor((since - double(g.lifetime_max)) / double(g.interval)) + 1.0;
                first = k >= double(g.count) ? g.count : uint32_t(k);
            } else {
                first = g.count;
            }
        }
        if (alive_end <= first) continue;
        ages_vfx_spawn_group& s = out[count++];
        s.slot_first = 0;
        s.slot_count = alive_end - first;
        s.id_first = g.id_first + first;
        s.age_first = float(since - double(first) * double(g.interval));
        s.interval = g.interval;
        s.probability = g.probability;
        s.lifetime_min = g.lifetime_min;
        s.lifetime_max = g.lifetime_max;
        total += s.slot_count;
    }

    // Over the cap: cut the oldest slots.
    uint64_t excess = total > desc->max_particles ? total - desc->max_particles : 0;
    uint32_t kept = 0, slot = 0;
    for (uint32_t i = 0; i < count; ++i) {
        ages_vfx_spawn_group s = out[i];
        if (excess >= s.slot_count) {
            excess -= s.slot_count;
            continue;
        }
        const uint32_t cut = uint32_t(excess);
        excess = 0;
        s.slot_count -= cut;
        s.id_first += cut;
        s.age_first -= float(cut) * s.interval;
        s.slot_first = slot;
        slot += s.slot_count;
        out[kept++] = s;
    }
    *out_slot_count = slot;
    return kept;
}
