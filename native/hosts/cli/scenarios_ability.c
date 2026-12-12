/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* effects_arena: 1000 actors applying damage over time, haste, regeneration and
 * instant hits to each other (systems/ability/cli/arena.h). The tags library is
 * a companion only to build the tag dictionary. */
#include <stdio.h>
#include <string.h>

#include "ages/ages_tags.h"
#include "scenarios.h"
#include "systems/ability/cli/arena.h"

typedef struct ability_state {
    ages_ab_arena arena;
    uint64_t dictionary_size;
    uint8_t dictionary[4096];
} ability_state;

static ages_result AGES_CALL keep(void* user, const void* data, uint64_t size)
{
    ability_state* s = (ability_state*)user;
    if (size > sizeof s->dictionary - s->dictionary_size) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(s->dictionary + s->dictionary_size, data, size);
    s->dictionary_size += size;
    return AGES_OK;
}

static ages_result build_dictionary(ability_state* s)
{
    ages_loader_plugin* plugin = 0;
    ages_loader_binding tags;
    ages_result r = ages_loader_find("tags", &plugin);
    if (r >= 0) r = ages_loader_get(plugin, &tags);
    if (r < 0) return r;
    uint32_t count = 0;
    const char* const* names = ages_ab_arena_tags(&count);
    ages_tag_source sources[32];
    if (count > 32) return AGES_ERR_INTERNAL;
    memset(sources, 0, sizeof sources);
    for (uint32_t i = 0; i < count; ++i) sources[i].name = names[i];
    const ages_writer writer = {s, keep};
    s->dictionary_size = 0;
    return ((const ages_tags_api*)tags.api)->dict_build(tags.ctx, sources, count, 0, &writer);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    ability_state* s = (ability_state*)state;
    (void)env;
    if (!s->dictionary_size) {
        const ages_result r = build_dictionary(s);
        if (r < 0) return r;
    }
    return ages_ab_arena_register((const ages_ability_api*)target->api, target->ctx, s->dictionary,
                                  s->dictionary_size);
}

static void trace(void* user, const void* data, uint64_t size) { ages_cli_trace((ages_cli_env*)user, data, size); }

static ages_result setup(ages_cli_env* env, void* state)
{
    ability_state* s = (ability_state*)state;
    return ages_ab_arena_setup(&s->arena, (const ages_ability_api*)env->system.api, env->system.ctx,
                               ARENA_ACTORS);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    ability_state* s = (ability_state*)state;
    const ages_ability_api* api = (const ages_ability_api*)env->system.api;
    ages_result r = ages_ab_arena_script(&s->arena, api, env->system.ctx, trace, env);
    if (r >= 0) r = api->frame_step(env->system.ctx, s->arena.world, ARENA_DT);
    if (r >= 0) r = ages_ab_arena_events(&s->arena, api, env->system.ctx, trace, env);
    return r;
}

static const char* const companions[] = {"tags", 0};

const ages_cli_scenario ages_cli_scenario_ability = {
    "ability", companions, sizeof(ability_state), assets, setup, frame, 0,
};
