/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* scenarios_motion_content.h - the ids and skeleton facts the motion scenario
 * shares with the test that writes its settings (systems/motion/tests/
 * host_settings.cpp). Our own code. */
#ifndef AGES_CLI_SCENARIOS_MOTION_CONTENT_H
#define AGES_CLI_SCENARIOS_MOTION_CONTENT_H

#include <stdint.h>

#define BONES 13
#define CLIPS 12

#define SKELETON_ID 1ull
#define SCHEMA_ID 2ull
#define DATABASE_ID 3ull
#define CLIP_ID 10ull /* + clip index */

/* Mirror partner of every bone (-1 = itself). */
static const int32_t kMirrorBones[BONES] = {-1, -1, 5, 6, 7, 2, 3, 4, -1, -1, -1, 12, 11};

#endif /* AGES_CLI_SCENARIOS_MOTION_CONTENT_H */
