/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Asset blobs of the gplay CLI scenario. The layouts are derived, so they are
 * written in epic/cli; this header is plain C and names none of them. */
#ifndef AGES_GPLAY_CLI_ASSETS_H
#define AGES_GPLAY_CLI_ASSETS_H

#include <stdint.h>

/* Writes the blob to `out` (4-byte aligned) and returns its size, or 0 if
 * `capacity` is too small. */

/* Context: 0 "level" (persistent i32), 1 "distance" (dynamic i32),
 * 2 "ready" (dynamic bool). level == 2 OR (distance == 0 AND ready). */
uint32_t gplay_cli_cond_mixed(void* out, uint32_t capacity);
/* One persistent i32: level >= 1. Its result is cacheable. */
uint32_t gplay_cli_cond_cached(void* out, uint32_t capacity);
/* Block 0 {float, int32} to block 1 {int32, int32 pad, double}. */
uint32_t gplay_cli_copy_batch(void* out, uint32_t capacity);
/* Targeting: sphere selection of radius 6, nearest first. */
uint32_t gplay_cli_preset_area(void* out, uint32_t capacity);
/* Targeting: every hit of a forward line trace of length 20. */
uint32_t gplay_cli_preset_trace(void* out, uint32_t capacity);
/* Interaction: a state machine with a tag task (undone on exit) and a slot
 * event listener, task kinds 1 and 2. */
uint32_t gplay_cli_interaction_machine(void* out, uint32_t capacity);
/* Interaction: a host behavior. */
uint32_t gplay_cli_interaction_behavior(void* out, uint32_t capacity);

#endif
