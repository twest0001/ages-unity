/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The public texgraph header compiles alone in C and C++, and the node
 * catalogue expands to dense slots within the ABI limits. */
#include <stdio.h>
#include <string.h>

#include "ages/ages_texgraph.h"

typedef struct check_pin { const char* op; int cls; int slot; float def, mn, mx; int unused; } check_pin;

static const char* const OPS[] = {
#define AGES_TG_OP(op, d, cat, ch, f) #op,
#include "ages/ages_tg_catalog.def"
};
static const check_pin PINS[] = {
#define AGES_TG_IN(op, s, k, d, t, x, y, z, w, f) {#op, 0, s, 0.0f, 0.0f, 0.0f, 0},
#define AGES_TG_PARAM(op, s, k, d, t, x, y, z, w, mn, mx, e, f) {#op, 1, s, (float)(x), (float)(mn), (float)(mx), 0},
#include "ages/ages_tg_catalog.def"
};

int main(void)
{
    int failures = 0;
    for (size_t o = 0; o < sizeof(OPS) / sizeof(OPS[0]); ++o) {
        int next[2] = {0, 0};
        for (size_t other = 0; other < o; ++other) failures += strcmp(OPS[o], OPS[other]) == 0;
        for (size_t i = 0; i < sizeof(PINS) / sizeof(PINS[0]); ++i) {
            const check_pin* p = &PINS[i];
            if (strcmp(p->op, OPS[o])) continue;
            failures += p->slot != next[p->cls]++;
            if (p->mn < p->mx) failures += p->def < p->mn || p->def > p->mx;
        }
        failures += next[0] > (int)AGES_TG_MAX_OP_INPUTS || next[1] > (int)AGES_TG_MAX_OP_PARAMS;
    }
    if (failures) printf("AGES-FAIL texgraph catalogue: %d\n", failures);
    return failures != 0;
}
