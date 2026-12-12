/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The parts of the gplay scenario that other tracks own: targeting
 * (gplay_target_toy.c) and interactions (gplay_interact.c). */
#ifndef AGES_CLI_SCENARIOS_GPLAY_H
#define AGES_CLI_SCENARIOS_GPLAY_H

#include "ages/ages_gplay.h"
#include "scenarios.h"

#define GPLAY_PART_ASSETS 0u /* register assets into `system`; world is 0 */
#define GPLAY_PART_SETUP  1u
#define GPLAY_PART_FRAME  2u

/* Zeroed host-side state of one part, kept across swaps and 16-byte aligned. */
#define GPLAY_PART_STATE_BYTES 16384u

ages_result gplay_scenario_target(ages_cli_env* env, const ages_loader_binding* system, ages_gplay_world world,
                                  uint32_t phase, void* part_state);
ages_result gplay_scenario_interact(ages_cli_env* env, const ages_loader_binding* system, ages_gplay_world world,
                                    uint32_t phase, void* part_state);

#endif
