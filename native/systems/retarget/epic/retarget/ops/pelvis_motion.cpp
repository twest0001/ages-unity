// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/PelvisMotionOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: heights and per-axis weights go through the host's axes; lengths are
// given in centimetres; the target pelvis keeps its scale.

#include "epic/retarget/ops/ops.hpp"
#include "src/util.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct PelvisData {
    const ages_rt_pelvis_motion_settings* settings;
    int32_t source;
    int32_t target;
    float inverse_source_height;
    float target_height;
    Transform source_initial;
    Transform target_initial;
    bool primary;  // the first pelvis op is the one the other ops read
};

bool create(Host host, Context& c, const OpDef& def, const IkTarget*, void** data)
{
    PelvisData* d = host.create<PelvisData>();
    if (!d) return false;
    *data = d;
    d->settings = static_cast<const ages_rt_pelvis_motion_settings*>(def.settings);
    d->source = d->settings->source_pelvis >= 0 ? d->settings->source_pelvis : c.source.pelvis;
    d->target = d->settings->target_pelvis >= 0 ? d->settings->target_pelvis : c.target.pelvis;
    if (d->source < 0 || d->target < 0) return false;
    d->source_initial = c.source.ref_global[d->source];
    d->target_initial = c.target.ref_global[d->target];
    float source_height = c.space.vertical(d->source_initial.t);
    if (source_height < c.space.cm(1.0e-4f)) source_height = c.space.cm(1.0f);
    d->inverse_source_height = 1.0f / source_height;
    d->target_height = c.space.vertical(d->target_initial.t);
    d->primary = !c.has_pelvis;
    if (d->primary) {
        c.has_pelvis = true;
        c.pelvis.scale_factor = d->inverse_source_height * d->target_height;
        c.pelvis.scale_horizontal = d->settings->scale_horizontal;
        c.pelvis.scale_vertical = d->settings->scale_vertical;
        c.pelvis.affect_ik_horizontal = d->settings->affect_ik_horizontal;
        c.pelvis.affect_ik_vertical = d->settings->affect_ik_vertical;
    }
    return true;
}

void destroy(Host host, void* data) { host.destroy(static_cast<PelvisData*>(data)); }

void collect(const Context&, const void* data, uint8_t* retargeted)
{
    retargeted[static_cast<const PelvisData*>(data)->target] = 1;
}

void run(Context& c, void* data, float)
{
    const PelvisData& d = *static_cast<const PelvisData*>(data);
    const ages_rt_pelvis_motion_settings& m = *d.settings;
    const Space& space = c.space;
    const Transform& source = c.source_pose[d.source];
    const ages_vec3 initial = d.target_initial.t;

    const ages_quat retargeted_rotation =
        (source.q * anim::quat_inverse(d.source_initial.q)) * d.target_initial.q;
    ages_quat rotation = m.rotation_offset_global * (retargeted_rotation * m.rotation_offset_local);
    rotation = anim::quat_nlerp(d.target_initial.q, rotation, m.rotation_alpha);

    const ages_vec3 scaled = source.t * d.inverse_source_height * d.target_height;
    const ages_vec3 absolute = initial + (source.t - d.source_initial.t);
    ages_vec3 position =
        space.from_components(anim::lerpf(space.component(scaled, AGES_AXIS_RIGHT),
                                          space.component(absolute, AGES_AXIS_RIGHT),
                                          m.blend_to_absolute[AGES_AXIS_RIGHT]),
                              anim::lerpf(space.component(scaled, AGES_AXIS_UP),
                                          space.component(absolute, AGES_AXIS_UP), m.blend_to_absolute[AGES_AXIS_UP]),
                              anim::lerpf(space.component(scaled, AGES_AXIS_FORWARD),
                                          space.component(absolute, AGES_AXIS_FORWARD),
                                          m.blend_to_absolute[AGES_AXIS_FORWARD]));

    // Below its rest height, keep the pelvis in proportion to the leg length.
    const float source_height = space.vertical(source.t);
    const float source_initial_height = space.vertical(d.source_initial.t);
    if (anim::absf(m.floor_constraint_weight) > 1.0e-4f && source_height <= source_initial_height) {
        const float source_initial_crotch = source_initial_height - m.source_crotch_offset;
        const float source_crotch = source_height - m.source_crotch_offset;
        const float percent = source_crotch * (1.0f / anim::maxf(space.cm(1.0f), source_initial_crotch));
        const float target_initial_crotch = space.vertical(initial) - m.target_crotch_offset;
        const float constrained = target_initial_crotch * percent + m.target_crotch_offset;
        float weight = m.floor_constraint_weight;
        const float height = space.vertical(position);
        if (m.use_ground_falloff) {
            const float start = d.target_height * m.ground_falloff_height_percent;
            if (start > 0.0f) weight *= 1.0f - anim::clampf(height, 0.0f, start) / start;
        }
        position = position + space.up() * (anim::lerpf(height, constrained, weight) - height);
    }

    const ages_vec3 retargeted = position;
    float to_source[3];
    for (int i = 0; i < 3; ++i) to_source[i] = m.blend_to_source_translation * m.blend_to_source_weights[i];
    position = position + scale_space_axes(space, source.t - position, to_source);

    const float height = space.vertical(position) * m.scale_vertical;
    const ages_vec3 horizontal = space.horizontal(position - initial) * m.scale_horizontal;
    position = initial + horizontal + space.up() * (height - space.vertical(initial));
    position = position + m.translation_offset_global;
    position = position + rotation * m.translation_offset_local;
    position = dmath::lerp(initial, position, m.translation_alpha);
    if (d.primary) c.pelvis.translation_delta = position - retargeted;

    const Transform value(rotation, position, c.out[d.target].s);
    set_global_and_children(c.target.skeleton(), c.out, c.mark.data(), d.target, value);
}

}  // namespace

const OpType kPelvisMotionOp = {create,  destroy, collect, nullptr, nullptr, run,
                                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
