// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CelestialVault/Source/CelestialVault/Private/VSOP87.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// This is the only translation unit that includes the coefficient tables.
// The VSOP87 theory is the work of the Bureau des Longitudes; Epic's code was
// adapted from Greg Miller's public-domain vsop87-multilang.

#include <math.h>
#include <stddef.h>

#include "ages/epic/ages_ephem_epic.h"

#include "tables/VSOP87A_Mercury.h"
#include "tables/VSOP87A_Venus.h"
#include "tables/VSOP87A_Earth.h"
#include "tables/VSOP87A_Emb.h"
#include "tables/VSOP87A_Mars.h"
#include "tables/VSOP87A_Jupiter.h"
#include "tables/VSOP87A_Saturn.h"
#include "tables/VSOP87A_Uranus.h"
#include "tables/VSOP87A_Neptune.h"

#define MOON_EARTH_MASS_RATIO 0.01230073677

static double evaluate_coordinate(const VSOP87Block blocks[6], const int32 counts[6], double t)
{
    double result = 0.0;
    double time_power = 1.0;
    for (int exponent = 0; exponent < 6; ++exponent) {
        const VSOP87Block* block = &blocks[exponent];
        const int32 count = counts[exponent] < block->TermsCount ? counts[exponent] : block->TermsCount;
        double sum = 0.0;
        for (int32 i = 0; i < count; ++i) {
            const VSOP87Term* term = &block->Terms[i];
            sum += term->A * cos(term->B + term->C * t);
        }
        result += sum * time_power;
        time_power *= t;
    }
    return result;
}

// AU per day (t is in Julian millennia, hence the final 365250).
static double evaluate_velocity(const VSOP87Block blocks[6], const int32 counts[6], double t)
{
    double powers[6];
    powers[0] = 1.0;
    for (int n = 1; n < 6; ++n) {
        powers[n] = powers[n - 1] * t;
    }
    double derivative = 0.0;
    for (int exponent = 0; exponent < 6; ++exponent) {
        const VSOP87Block* block = &blocks[exponent];
        const int32 count = counts[exponent] < block->TermsCount ? counts[exponent] : block->TermsCount;
        for (int32 i = 0; i < count; ++i) {
            const VSOP87Term* term = &block->Terms[i];
            const double phi = term->B + term->C * t;
            double contribution = 0.0;
            if (exponent > 0) {
                contribution += exponent * powers[exponent - 1] * term->A * cos(phi);
            }
            contribution -= powers[exponent] * term->A * term->C * sin(phi);
            derivative += contribution;
        }
    }
    return derivative / 365250.0;
}

#define EVALUATE_BODY(NAME)                                                                         \
    do {                                                                                            \
        out_location[0] = evaluate_coordinate(VSOP87A_##NAME##_X, VSOP87A_##NAME##_TRUNC_COUNT[accuracy][0], t); \
        out_location[1] = evaluate_coordinate(VSOP87A_##NAME##_Y, VSOP87A_##NAME##_TRUNC_COUNT[accuracy][1], t); \
        out_location[2] = evaluate_coordinate(VSOP87A_##NAME##_Z, VSOP87A_##NAME##_TRUNC_COUNT[accuracy][2], t); \
        if (out_velocity != NULL) {                                                                 \
            out_velocity[0] = evaluate_velocity(VSOP87A_##NAME##_X, VSOP87A_##NAME##_TRUNC_COUNT[accuracy][0], t); \
            out_velocity[1] = evaluate_velocity(VSOP87A_##NAME##_Y, VSOP87A_##NAME##_TRUNC_COUNT[accuracy][1], t); \
            out_velocity[2] = evaluate_velocity(VSOP87A_##NAME##_Z, VSOP87A_##NAME##_TRUNC_COUNT[accuracy][2], t); \
        }                                                                                           \
    } while (0)

void ages_ephem_epic_vsop87(int32_t vsop_body, double t, int32_t accuracy, double out_location[3],
                            double out_velocity[3])
{
    if (accuracy < 0) {
        accuracy = 0;
    }
    if (accuracy > 10) {
        accuracy = 10;
    }
    for (int i = 0; i < 3; ++i) {
        out_location[i] = 0.0;
        if (out_velocity != NULL) {
            out_velocity[i] = 0.0;
        }
    }
    switch (vsop_body) {
    case EPHEM_EPIC_VSOP_MERCURY: EVALUATE_BODY(MERCURY); break;
    case EPHEM_EPIC_VSOP_VENUS:   EVALUATE_BODY(VENUS); break;
    case EPHEM_EPIC_VSOP_EARTH:   EVALUATE_BODY(EARTH); break;
    case EPHEM_EPIC_VSOP_EMB:     EVALUATE_BODY(EMB); break;
    case EPHEM_EPIC_VSOP_MARS:    EVALUATE_BODY(MARS); break;
    case EPHEM_EPIC_VSOP_JUPITER: EVALUATE_BODY(JUPITER); break;
    case EPHEM_EPIC_VSOP_SATURN:  EVALUATE_BODY(SATURN); break;
    case EPHEM_EPIC_VSOP_URANUS:  EVALUATE_BODY(URANUS); break;
    case EPHEM_EPIC_VSOP_NEPTUNE: EVALUATE_BODY(NEPTUNE); break;
    case EPHEM_EPIC_VSOP_MOON: {
        // The Moon from the Earth and the Earth-Moon barycentre.
        double earth[3], emb[3], earth_v[3], emb_v[3];
        double* ev = out_velocity != NULL ? earth_v : NULL;
        double* bv = out_velocity != NULL ? emb_v : NULL;
        ages_ephem_epic_vsop87(EPHEM_EPIC_VSOP_EARTH, t, accuracy, earth, ev);
        ages_ephem_epic_vsop87(EPHEM_EPIC_VSOP_EMB, t, accuracy, emb, bv);
        const double k = 1.0 + 1.0 / MOON_EARTH_MASS_RATIO;
        for (int i = 0; i < 3; ++i) {
            out_location[i] = (emb[i] - earth[i]) * k + earth[i];
            if (out_velocity != NULL) {
                out_velocity[i] = (emb_v[i] - earth_v[i]) * k + earth_v[i];
            }
        }
        break;
    }
    default: // the Sun is the origin
        break;
    }
}
