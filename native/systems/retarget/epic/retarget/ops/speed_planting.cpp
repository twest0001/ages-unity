// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/IKRig/Source/IKRig/Private/Retargeter/RetargetOps/SpeedPlantingOp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Changes: the speed curves come from the frame; the spring step is the exact
// critically damped solution at the strength's frequency; the state is saved.

#include "epic/retarget/ops/ops.hpp"

namespace ages {
namespace retarget {
namespace rt {

namespace {

struct PlantState {
    ages_vec3 current, plant, last_goal, velocity;
    float timer;
    float speed;  // last curve value, negative until one is seen
    uint32_t planted, tracking, restart;
};

struct Plant {
    int32_t goal;
    uint32_t item;
    PlantState state;
};

struct PlantData {
    const IkTarget* target = nullptr;
    const ages_rt_speed_planting_settings* settings = nullptr;
    const ages_rt_speed_plant_chain* items = nullptr;
    Array<Plant> plants;
};

void plant_restart(PlantState& s)
{
    s.planted = 0;
    s.restart = 1;
    s.velocity = ages_vec3{};
}

bool plant_create(Host host, Context& c, const OpDef& def, const IkTarget* parent, void** data)
{
    PlantData* d = host.create<PlantData>();
    if (!d) return false;
    *data = d;
    d->target = parent;
    d->settings = static_cast<const ages_rt_speed_planting_settings*>(def.settings);
    d->items = static_cast<const ages_rt_speed_plant_chain*>(def.items);
    d->plants.init(host, AGES_MEM_STATE);
    if (!parent) return false;
    for (uint32_t i = 0; i < def.item_count; ++i) {
        ChainGoal at;
        if (!find_chain_goal(c, *parent, def.item_chains[i], &at)) continue;
        Plant plant = {at.goal, i, {}};
        plant.state.speed = -1.0f;
        plant_restart(plant.state);
        if (!d->plants.push(plant)) return false;
    }
    return d->plants.size() != 0;
}

void plant_destroy(Host host, void* data) { host.destroy(static_cast<PlantData*>(data)); }

void plant_run(Context& c, void* data, float alpha)
{
    PlantData& d = *static_cast<PlantData*>(data);
    const ages_rt_speed_planting_settings& settings = *d.settings;
    for (uint32_t i = 0; i < d.plants.size(); ++i) {
        Plant& plant = d.plants[i];
        const ages_rt_speed_plant_chain& item = d.items[plant.item];
        PlantState& s = plant.state;
        for (uint32_t k = 0; k < c.source_curve_count; ++k)
            if (c.source_curves[k].name_id == item.speed_curve && anim::finitef(c.source_curves[k].value))
                s.speed = c.source_curves[k].value;
        if (s.speed < 0.0f) continue;

        Goal& goal = d.target->goals[plant.goal];
        if (s.restart) {
            s.current = s.plant = s.last_goal = goal.position;
            s.velocity = ages_vec3{};
            s.timer = 0.0f;
            s.tracking = 1;
            s.restart = 0;
        }
        const bool was_planted = s.planted != 0;
        s.planted = s.speed < settings.speed_threshold ? 1u : 0u;
        if (s.planted && !was_planted) s.plant = goal.position;
        if (was_planted && !s.planted) s.tracking = 0;
        const ages_vec3 wanted = s.planted ? s.plant : goal.position;

        if (settings.blend_method == AGES_RT_PLANT_SPRING) {
            const float omega = anim::maxf(0.0f, settings.spring_strength) * 2.0f * anim::kPi;
            s.current = critically_damped_spring(s.current, wanted, &s.velocity, omega, c.dt);
        } else {
            const ages_vec3 goal_velocity = (goal.position - s.last_goal) * (1.0f / anim::maxf(1.0e-4f, c.dt));
            s.last_goal = goal.position;
            if (s.tracking) {
                s.current = wanted;
            } else {
                const ages_vec3 to_wanted = wanted - s.current;
                const float distance = dmath::length(to_wanted);
                const float max_boost = anim::maxf(0.0f, settings.max_blend_speed - dmath::length(goal_velocity));
                s.timer += c.dt;
                float time_alpha = anim::saturate(s.timer / anim::maxf(0.001f, settings.time_to_max_speed));
                time_alpha *= time_alpha;
                const float boost = anim::minf(time_alpha * max_boost, distance * settings.arrival_speed_gain);
                const ages_vec3 step = (goal_velocity + dmath::normalize(to_wanted) * boost) * c.dt;
                if (dmath::length(step) >= distance || distance < c.space.cm(0.1f)) {
                    s.current = wanted;
                    s.tracking = 1;
                    s.timer = 0.0f;
                } else {
                    s.current += step;
                }
            }
        }
        goal.position = dmath::lerp(goal.position, s.current, item.alpha * alpha);
    }
}

void plant_reset(void* data)
{
    PlantData& d = *static_cast<PlantData*>(data);
    for (uint32_t i = 0; i < d.plants.size(); ++i) plant_restart(d.plants[i].state);
}

bool plant_save(const void* data, BlobWriter& w)
{
    const PlantData& d = *static_cast<const PlantData*>(data);
    w.put(d.plants.size());
    for (uint32_t i = 0; i < d.plants.size(); ++i) w.put(d.plants[i].state);
    return w.ok();
}

ages_result plant_load(void* data, BlobReader& r)
{
    PlantData& d = *static_cast<PlantData*>(data);
    uint32_t count = 0;
    if (r.get(&count) < 0 || count != d.plants.size()) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < count; ++i) {
        PlantState s;
        if (r.get(&s) < 0 || !finite_vec(s.current) || !finite_vec(s.plant) || !finite_vec(s.last_goal) ||
            !finite_vec(s.velocity) || !anim::finitef(s.timer) || !anim::finitef(s.speed) || s.planted > 1 ||
            s.tracking > 1 || s.restart > 1)
            return AGES_ERR_CORRUPT_DATA;
        d.plants[i].state = s;
    }
    return AGES_OK;
}

const float* plant_alpha(const OpDef& def)
{
    return &static_cast<const ages_rt_speed_planting_settings*>(def.settings)->alpha;
}

}  // namespace

const OpType kSpeedPlantingOp = {plant_create, plant_destroy, nullptr,    nullptr,    nullptr, plant_run,
                                 nullptr,      plant_reset,   plant_save, plant_load, nullptr, plant_alpha};

}  // namespace rt
}  // namespace retarget
}  // namespace ages
