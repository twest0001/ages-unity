/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The effects_arena scenario: actors that keep applying damage over time,
 * haste, regeneration and instant hits to each other. Plain C over the public
 * API, shared by ages_host_cli and the determinism, fuzz and perf tests. */
#ifndef AGES_AB_CLI_ARENA_H
#define AGES_AB_CLI_ARENA_H

#include "ages/ages_ability.h"

AGES_BEGIN_C

#define ARENA_MAX_ACTORS 10000u
#define ARENA_ACTORS     1000u  /* the size ages_host_cli runs */
#define ARENA_MAX_APPLY  128u
#define ARENA_RECENT     64u
#define ARENA_DT         (1.0f / 30.0f)

/* asset ids */
#define ARENA_ASSET_TAGS     0xA001u
#define ARENA_ASSET_CURVES   0xA002u
#define ARENA_ASSET_SCHEMA   0xA003u
#define ARENA_CALC_SHIELD    0xA010u  /* meta rule: Shield soaks Damage, then Health */
#define ARENA_CALC_NOVA      0xA011u  /* execution with a random draw */
#define ARENA_CALC_PLATING   0xA012u  /* magnitude: armour from the source's level */
#define ARENA_CALC_HEALTHY   0xA013u  /* can-apply: target is alive */
#define ARENA_ABILITY        0xC001u  /* a passive; exercised by the asset fuzz test */
#define ARENA_FX_BURN        0xB001u  /* damage over time, stacks by source up to 3 */
#define ARENA_FX_HASTE       0xB002u  /* refreshes */
#define ARENA_FX_REGEN       0xB003u  /* inhibited while burning */
#define ARENA_FX_STRIKE      0xB004u  /* instant damage */
#define ARENA_FX_NOVA        0xB005u  /* instant execution */
#define ARENA_FX_WARD        0xB006u  /* instant shield grant */
#define ARENA_FX_FORTIFY     0xB007u  /* armour and maximum health */
#define ARENA_FX_STORM       0xB008u  /* periodic execution (needs the main thread) */
#define ARENA_FX_PERF_A      0xB101u  /* perf: long duration effects, two modifiers each */
#define ARENA_FX_PERF_B      0xB102u
#define ARENA_FX_PERF_C      0xB103u
#define ARENA_FX_PERF_DOT    0xB104u  /* perf: long periodic effect */

/* Tag names the caller's dictionary must contain. */
const char* const* ages_ab_arena_tags(uint32_t* count);

typedef ages_result (*ages_ab_arena_emit)(void* user, const void* blob, uint64_t size);
/* Build every arena asset around a tag dictionary (AGTD) of ages_ab_arena_tags
 * and pass each blob to emit. */
ages_result ages_ab_arena_assets(const void* dictionary, uint64_t dictionary_size, ages_ab_arena_emit emit,
                                 void* user);
/* asset_register for all of them, then assets_link. */
ages_result ages_ab_arena_register(const ages_ability_api* api, ages_plugin_ctx* ctx, const void* dictionary,
                                   uint64_t dictionary_size);

/* Host-side state; plain data that survives hot swaps. */
typedef struct ages_ab_arena {
    ages_ab_world  world;
    uint32_t       actor_count;
    uint32_t       frame;
    uint64_t       lcg;
    ages_ab_actor  actors[ARENA_MAX_ACTORS];
    ages_ab_effect recent[ARENA_RECENT];
    uint32_t       recent_next, _pad0;
} ages_ab_arena;

typedef void (*ages_ab_arena_trace)(void* user, const void* data, uint64_t size);

ages_result ages_ab_arena_setup(ages_ab_arena* a, const ages_ability_api* api, ages_plugin_ctx* ctx,
                                uint32_t actors);
/* This frame's applications, removals, spawns and reads. Call before the frame. */
ages_result ages_ab_arena_script(ages_ab_arena* a, const ages_ability_api* api, ages_plugin_ctx* ctx,
                                 ages_ab_arena_trace trace, void* user);
/* Fold the queued events into the trace and consume them. */
ages_result ages_ab_arena_events(ages_ab_arena* a, const ages_ability_api* api, ages_plugin_ctx* ctx,
                                 ages_ab_arena_trace trace, void* user);

AGES_END_C

#endif
