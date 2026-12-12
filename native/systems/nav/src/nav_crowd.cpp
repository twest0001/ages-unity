// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Agent steering: the vendored Detour crowd. Every agent of a world lives in one dtCrowd; each frame
// update_begin copies the host's positions and velocities in, passes new goals (move requests), steps the
// crowd (path corridor, corner steering with visibility and topology optimisation, obstacle avoidance,
// separation) and keeps the resulting velocity for update_range.
#include "DetourCommon.h"
#include "DetourCrowd.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshQuery.h"
#include "nav_navmesh.hpp"

namespace ages {
namespace nav {

namespace {

constexpr int kAvoidType = 3;  // the crowd's own high quality avoidance set-up (below)

void agent_params(const World& w, const SpaceMap& sp, const Agent& a, dtCrowdAgentParams* p)
{
    const float u = sp.units_per_meter;
    memset(p, 0, sizeof(*p));
    float r = a.params.radius_m > 0.0f ? a.params.radius_m : w.desc.settings.agent_radius_m;
    r *= u;
    p->radius = r;
    p->height = w.desc.settings.agent_height_m * u;
    p->maxSpeed = a.params.max_speed_m * u;
    p->maxAcceleration = a.params.max_accel_m * u;
    p->collisionQueryRange = r * 12.0f;
    p->pathOptimizationRange = r * 30.0f;
    p->separationWeight = 2.0f;
    p->updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS | DT_CROWD_OPTIMIZE_TOPO;
    if (a.params.flags & AGES_NAV_AGENT_AVOID) p->updateFlags |= DT_CROWD_OBSTACLE_AVOIDANCE | DT_CROWD_SEPARATION;
    p->obstacleAvoidanceType = uint8_t(kAvoidType);
    p->queryFilterType = uint8_t(a.params.filter_slot < AGES_NAV_MAX_FILTERS ? a.params.filter_slot : 0);
}

bool open_crowd(World& w, const SpaceMap& sp, Nav* nav)
{
    if (nav->crowd) return true;
    dtCrowd* crowd = dtAllocCrowd();
    if (!crowd) return false;
    const float max_radius = fmaxf(w.desc.settings.agent_radius_m * 2.0f, 1.0f) * sp.units_per_meter;
    if (!crowd->init(int(w.desc.max_agents), max_radius, nav->mesh)) {
        dtFreeCrowd(crowd);
        return false;
    }
    dtObstacleAvoidanceParams p;
    memset(&p, 0, sizeof(p));
    p.velBias = 0.4f;
    p.weightDesVel = 2.0f;
    p.weightCurVel = 0.75f;
    p.weightSide = 0.75f;
    p.weightToi = 2.5f;
    p.horizTime = 2.5f;
    p.gridSize = 33;
    p.adaptiveDivs = 7;
    p.adaptiveRings = 2;
    p.adaptiveDepth = 5;
    crowd->setObstacleAvoidanceParams(kAvoidType, &p);
    nav->crowd = crowd;
    return true;
}

}  // namespace

void crowd_remove(World& w, Agent& a)
{
    if (a.crowd_slot && w.nav && w.nav->crowd) w.nav->crowd->removeAgent(int(a.crowd_slot) - 1);
    a.crowd_slot = 0;
    a.crowd_rev = 0;
}

void crowd_step(World& w, const SpaceMap& sp, float dt)
{
    Nav* nav = w.nav;
    const uint32_t count = w.agents.size();
    if (!nav || !nav->mesh || !count || !(dt > 0.0f) || !open_crowd(w, sp, nav)) return;
    dtCrowd* crowd = nav->crowd;
    const float u = sp.units_per_meter;

    // Area costs of the filter slots; an excluded area costs enough to be taken only when there is no other way.
    for (uint32_t s = 0; s < AGES_NAV_MAX_FILTERS; ++s) {
        dtQueryFilter* f = crowd->getEditableFilter(int(s));
        f->setIncludeFlags(0xffff);
        f->setExcludeFlags(0);
        for (uint32_t area = 0; area < DT_MAX_AREAS; ++area) {
            const bool in = (w.filters[s].include_areas >> area) & 1u;
            f->setAreaCost(int(area), in ? w.filters[s].cost[area] : 1.0e6f);
        }
    }
    float extents[3];
    extents[0] = extents[2] = fmaxf(w.desc.settings.agent_radius_m * 4.0f, 1.0f) * u;
    extents[1] = fmaxf(w.desc.settings.agent_height_m * 1.5f, 2.0f) * u;
    dtNavMeshQuery* q = const_cast<dtNavMeshQuery*>(crowd->getNavMeshQuery());  // the crowd's own query object

    for (uint32_t i = 0; i < count; ++i) {
        Agent& a = w.agent_data[w.agents.index_at(i)];
        float pos[3], vel[3];
        sp.to_internal(a.position, pos);
        sp.to_internal(a.velocity, vel);
        dtCrowdAgentParams params;
        agent_params(w, sp, a, &params);
        if (a.crowd_slot) {
            const dtCrowdAgent* old = crowd->getAgent(int(a.crowd_slot) - 1);
            if (!old || !old->active || old->state == DT_CROWDAGENT_STATE_INVALID) crowd_remove(w, a);  // lost its polygon: start again
        }
        if (!a.crowd_slot) {
            const int idx = crowd->addAgent(pos, &params);
            if (idx < 0) continue;
            a.crowd_slot = uint32_t(idx) + 1;
            a.crowd_rev = 0;
        }
        const int idx = int(a.crowd_slot) - 1;
        crowd->updateAgentParameters(idx, &params);
        dtCrowdAgent* ag = crowd->getEditableAgent(idx);
        dtVcopy(ag->npos, pos);
        dtVcopy(ag->vel, vel);
        if (ag->corridor.getPathCount() > 0) ag->corridor.movePosition(pos, q, crowd->getFilter(params.queryFilterType));

        const bool want = (a.bits & kHasMove) && a.follow.status == AGES_NAV_STATUS_MOVING;
        if (want) {
            if (a.crowd_rev != a.path_revision) {
                float goal[3], near[3];
                sp.to_internal(a.goal, goal);
                dtPolyRef ref = 0;
                q->findNearestPoly(goal, extents, crowd->getFilter(params.queryFilterType), &ref, near);
                if (ref && crowd->requestMoveTarget(idx, ref, near)) a.crowd_rev = a.path_revision;
            }
        } else if (ag->targetState != DT_CROWDAGENT_TARGET_NONE) {
            crowd->resetMoveTarget(idx);
            a.crowd_rev = 0;
        }
    }

    crowd->update(dt, nullptr);

    for (uint32_t i = 0; i < count; ++i) {
        Agent& a = w.agent_data[w.agents.index_at(i)];
        a.crowd_velocity = ages_vec3{0.0f, 0.0f, 0.0f};
        if (!a.crowd_slot) continue;
        const dtCrowdAgent* ag = crowd->getAgent(int(a.crowd_slot) - 1);
        if (ag && ag->active && ag->state == DT_CROWDAGENT_STATE_WALKING) a.crowd_velocity = sp.to_host(ag->vel);
    }
}

}  // namespace nav
}  // namespace ages
