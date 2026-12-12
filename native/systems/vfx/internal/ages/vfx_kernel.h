/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * vfx_kernel.h - the seam inside ages_vfx between the library's own code
 * (src/, Track A) and the simulation kernel (epic/, Track B). Not part of the
 * public ABI. Lead-owned.
 *
 * The kernel is pure: no host services, no globals, no allocation. Inputs are
 * validated by the caller (effect registration), so the kernel may rely on:
 * finite floats, indices in range, loop_duration >= AGES_VFX_MIN_LOOP_DURATION,
 * spawn_rate_max * loop_duration <= AGES_VFX_MAX_PER_LOOP, lifetime_max > 0,
 * burst_count <= AGES_VFX_MAX_BURSTS.
 *
 * The library also writes kernel state directly: to resume after a stop it sets
 * AGES_VFX_KERNEL_SPAWNING, loop_end = age and residual_time = 0; to kill it
 * clears flags, residual_time and group_count.
 */
#ifndef AGES_VFX_KERNEL_H
#define AGES_VFX_KERNEL_H

#include "ages/ages_vfx.h"

AGES_BEGIN_C

/* Particles spawned at start_time + i * interval, i < count, ids id_first + i. */
typedef struct ages_vfx_kernel_group {
    double start_time;              /* emitter age, seconds */
    float interval;                 /* 0 for a burst */
    float probability;
    float lifetime_min;
    float lifetime_max;
    uint32_t id_first;
    uint32_t count;
} ages_vfx_kernel_group;
AGES_ASSERT_SIZE(ages_vfx_kernel_group, 32);

#define AGES_VFX_KERNEL_SPAWNING (1u << 0) /* cleared by stop, or after the last loop */

/* Everything an emitter of an instance remembers; saved as is (VFXE chunk). */
typedef struct ages_vfx_kernel_emitter {
    double age;                     /* seconds since reset */
    double loop_end;                /* age at which the next loop is appended */
    double residual_time;           /* rate time not yet turned into a particle */
    uint32_t loop_index;            /* loops appended so far */
    uint32_t next_id;
    uint32_t flags;                 /* AGES_VFX_KERNEL_* */
    uint32_t group_count;
    ages_vfx_kernel_group groups[32]; /* AGES_VFX_MAX_SPAWN_GROUPS, oldest first */
} ages_vfx_kernel_emitter;
AGES_ASSERT_SIZE(ages_vfx_kernel_emitter, 1064);

/* Age 0, no groups, spawning on. */
void ages_vfx_kernel_reset(ages_vfx_kernel_emitter* e);

/* Advance by dt: append the groups of every loop that has started, then drop
 * groups whose last particle is older than lifetime_max. `bursts` is the
 * emitter's own array (burst_count entries); `seed` is the batch seed. Returns
 * the number of groups dropped because the array was full. The set of
 * (id, spawn time) never depends on how a time span is split into steps. */
uint32_t ages_vfx_kernel_step(ages_vfx_kernel_emitter* e, const ages_vfx_emitter_desc* desc,
                              const ages_vfx_burst* bursts, uint32_t seed, double dt);

/* Stop spawning: drop every particle not yet born. */
void ages_vfx_kernel_stop(ages_vfx_kernel_emitter* e);

/* Write the live groups with unborn and surely dead slots trimmed, slot_first
 * assigned from 0, capped at desc->max_particles (oldest slots are cut first).
 * `out` holds AGES_VFX_MAX_SPAWN_GROUPS. Returns the group count. */
uint32_t ages_vfx_kernel_plan(const ages_vfx_kernel_emitter* e, const ages_vfx_emitter_desc* desc,
                              ages_vfx_spawn_group* out, uint32_t* out_slot_count);

/* Simulate batch slots [slot_begin, slot_begin + slot_count) into `out`
 * (records `stride` bytes apart). `curves` holds the effect's curves,
 * `groups` the batch's own groups (constants->group_count of them). Returns the
 * number written, in slot order. */
uint32_t ages_vfx_kernel_simulate(const ages_vfx_emitter_desc* desc, const ages_vfx_curve* curves,
                                  const ages_vfx_batch_constants* constants, const ages_vfx_spawn_group* groups,
                                  uint32_t slot_begin, uint32_t slot_count, void* out, uint32_t stride);

AGES_END_C

#endif /* AGES_VFX_KERNEL_H */
