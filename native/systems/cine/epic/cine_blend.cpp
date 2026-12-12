// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/MovieSceneTracks/Private/Systems/MovieScenePiecewiseDoubleBlenderSystem.cpp
//   (accumulation, AddOverrideResults, BlendResults, BlendResultsWithInitial)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: one scalar at a time instead of entity buffers; additive-from-base
// is folded into additive by the caller.

#include "ages/epic/ages_cine_epic.h"

extern "C" void ages_cine_epic_accum_add(ages_cine_epic_accum* accum, int32_t blend, double value, float weight)
{
    switch (blend) {
    case AGES_CINE_BLEND_RELATIVE:
        accum->relative_total += value * weight;
        accum->relative_weight += weight;
        break;
    case AGES_CINE_BLEND_ADDITIVE:
    case AGES_CINE_BLEND_ADDITIVE_FROM_BASE:
        accum->additive_total += value * weight;
        accum->additive_weight += weight;
        break;
    default:
        accum->absolute_total += value * weight;
        accum->absolute_weight += weight;
        break;
    }
}

namespace {

/* Overrides and ordered additives, applied on top of the blend in blending order. */
double apply_overrides(double value, const ages_cine_epic_override* overrides, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        const ages_cine_epic_override& o = overrides[i];
        if (o.additive) value += o.value * o.weight;
        else if (o.weight >= 1.0) value = o.value;
        else value = value * (1.0 - o.weight) + o.value * o.weight;
    }
    return value;
}

} // namespace

extern "C" double ages_cine_epic_accum_resolve(const ages_cine_epic_accum* accum,
                                               const ages_cine_epic_override* overrides, uint32_t override_count,
                                               int32_t has_initial, double initial)
{
    double result = 0.0;

    if (!has_initial) {
        // Nothing to ramp from: absolutes are normalised, additives sit on top.
        if (accum->absolute_weight != 0)
            result = accum->absolute_total / accum->absolute_weight + accum->additive_total;
        else
            result = accum->additive_total;
        return apply_overrides(result, overrides, override_count);
    }

    const double relative_total = accum->relative_weight != 0
                                      ? accum->relative_total + initial * accum->relative_weight
                                      : accum->relative_total;
    const float total_weight = accum->absolute_weight + accum->relative_weight;
    if (total_weight != 0) {
        // A partial absolute weight (easing) ramps from the initial value, whose
        // weight then joins the normalisation.
        const bool initial_contributes = 0.f < accum->absolute_weight && accum->absolute_weight < 1.f;
        const double absolute = initial_contributes
                                    ? initial * (1.f - accum->absolute_weight) + accum->absolute_total
                                    : accum->absolute_total;
        const float final_weight =
            initial_contributes ? total_weight + (1.f - accum->absolute_weight) : total_weight;
        result = (absolute + relative_total) / final_weight + accum->additive_total;
    } else if (accum->additive_weight != 0) {
        result = accum->additive_total + initial;
    } else {
        result = initial;
    }
    return apply_overrides(result, overrides, override_count);
}

// Integer channels. Each weighted contribution is truncated to an integer as in
// FIntegerAccumulationTask, and the combined value is truncated again.
extern "C" void ages_cine_epic_int_accum_add(ages_cine_epic_accum* accum, int32_t blend, double value, float weight)
{
    const double part = double(int64_t(value * weight));
    switch (blend) {
    case AGES_CINE_BLEND_RELATIVE:
        accum->relative_total += part;
        accum->relative_weight += weight;
        break;
    case AGES_CINE_BLEND_ADDITIVE:
    case AGES_CINE_BLEND_ADDITIVE_FROM_BASE:
        accum->additive_total += part;
        accum->additive_weight += weight;
        break;
    default:
        accum->absolute_total += part;
        accum->absolute_weight += weight;
        break;
    }
}

extern "C" double ages_cine_epic_int_accum_resolve(const ages_cine_epic_accum* accum,
                                                   const ages_cine_epic_override* overrides, uint32_t override_count,
                                                   int32_t has_initial, double initial)
{
    ages_cine_epic_accum a = *accum;
    a.absolute_total = double(int64_t(a.absolute_total));
    a.relative_total = double(int64_t(a.relative_total));
    a.additive_total = double(int64_t(a.additive_total));
    double r = ages_cine_epic_accum_resolve(&a, nullptr, 0, has_initial, initial);
    r = double(int64_t(r));
    for (uint32_t i = 0; i < override_count; ++i) {
        const ages_cine_epic_override& o = overrides[i];
        if (o.additive) r += double(int64_t(o.value * o.weight));
        else if (o.weight >= 1.0) r = o.value;
        else r = double(int64_t(r * (1.0 - o.weight) + o.value * o.weight));
    }
    return r;
}

extern "C" double ages_cine_epic_bool_or(double accumulated, double contributor)
{
    return (accumulated != 0.0 || contributor != 0.0) ? 1.0 : 0.0;
}

extern "C" int32_t ages_cine_epic_step_pick(int32_t has_pick, int32_t pick_order, int32_t order, float weight)
{
    if (weight <= 0.f) return 0;
    return !has_pick || order >= pick_order;
}
