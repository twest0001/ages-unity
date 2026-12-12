// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/CurveRemapOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: curves are (name id, value) lists; there is no pre-existing output
// curve set, so without copy_all_source_curves only remapped curves are written.

#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct CurveData {
    const ages_rt_curve_remap_settings* settings;
    const ages_rt_curve_pair* pairs;
    uint32_t pair_count;
};

bool create(Host host, Context&, const OpDef& def, const IkTarget*, void** data)
{
    CurveData* d = host.create<CurveData>();
    if (!d) return false;
    *data = d;
    d->settings = static_cast<const ages_rt_curve_remap_settings*>(def.settings);
    d->pairs = static_cast<const ages_rt_curve_pair*>(def.items);
    d->pair_count = def.item_count;
    return true;
}

void destroy(Host host, void* data) { host.destroy(static_cast<CurveData*>(data)); }

void set_curve(Context& c, uint32_t name, float value)
{
    if (c.target_curve_count > c.target_curve_capacity) return;  // already overflowed
    for (uint32_t i = 0; i < c.target_curve_count; ++i)
        if (c.target_curves[i].name_id == name) {
            c.target_curves[i].value = value;
            return;
        }
    if (c.target_curve_count < c.target_curve_capacity) {
        c.target_curves[c.target_curve_count].name_id = name;
        c.target_curves[c.target_curve_count].value = value;
    }
    ++c.target_curve_count;
}

void run(Context& c, void* data, float)
{
    const CurveData& d = *static_cast<const CurveData*>(data);
    if (!c.target_curves) return;
    if (d.settings->copy_all_source_curves)
        for (uint32_t i = 0; i < c.source_curve_count; ++i)
            set_curve(c, c.source_curves[i].name_id, c.source_curves[i].value);
    if (!d.settings->remap_curves) return;
    for (uint32_t p = 0; p < d.pair_count; ++p)
        for (uint32_t i = 0; i < c.source_curve_count; ++i)
            if (c.source_curves[i].name_id == d.pairs[p].source_curve) {
                set_curve(c, d.pairs[p].target_curve, c.source_curves[i].value);
                break;
            }
}

}  // namespace

const OpType kCurveRemapOp = {create,  destroy, nullptr, nullptr, nullptr, run,
                              nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
