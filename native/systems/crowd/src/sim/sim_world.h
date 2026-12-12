// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The simulation's private world data: a snapshot of every agent and obstacle,
// taken at the start of a frame, in a hashed ground-plane grid. RANGE phases
// read other agents only from here.
#ifndef AGES_CROWD_SIM_WORLD_H
#define AGES_CROWD_SIM_WORLD_H

#include "src/crowd_internal.h"

namespace ages {
namespace crowd {

#define AGES_CROWD_NEIGHBOR_MOVING 1u
#define AGES_CROWD_NEIGHBOR_GHOST  2u  // standing, with a valid ghost
#define AGES_CROWD_NEIGHBOR_AGENT  4u  // can step aside (obstacles cannot)

constexpr uint32_t kMaxNeighbors = 16;
// Queue spacing at a closed lane, in agent radii (a little over two, so neighbours do not overlap).
constexpr float kQueueSpacing = 2.2f;

struct Neighbor {
    ages_vec3 position, velocity, forward, ghost, center;
    float radius;
    uint32_t flags;  // AGES_CROWD_NEIGHBOR_*
    uint32_t key;    // slot; obstacles are 0x80000000 | index
    int32_t cx, cy;
    uint32_t next;   // in the same bucket
};

struct LodKey {
    float distance_sq;
    uint32_t slot;
};

struct WaitKey {
    uint32_t lane;
    float distance;
    uint32_t slot;
};

struct SimWorld {
    Array<uint32_t> wait_count;  // per lane: agents holding a queue slot, from the last step_end
    Array<WaitKey> waiters;      // scratch for slot assignment
    Array<Neighbor> items;
    Array<uint32_t> head;
    Array<LodKey> order;  // scratch for the LOD count caps
    float cell = 1.0f;
};

struct Near {
    uint32_t item;
    float distance_sq;
};

namespace dm = ages::dmath;

inline ages_vec3 flat(const Frame& f, const ages_vec3& v) { return dm::sub(v, dm::scale(f.up, dm::dot(v, f.up))); }
inline ages_vec3 left_of(const Frame& f, const ages_vec3& dir) { return dm::scale(right_of(f, dir), -1.0f); }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline ages_vec3 clamp_length(const ages_vec3& v, float limit)
{
    const float sq = dm::length_sq(v);
    return sq > limit * limit ? dm::scale(v, limit / dm::sqrt(sq)) : v;
}
// UE's centimetre constants, in host units.
inline float cm(const Frame& f, float value) { return value * 0.01f * f.units_per_meter; }

inline const ages_crowd_agent_type& type_of(const World& w, const AgentRow& row)
{
    return (*w.types)[row.type_index].desc;
}

bool sim_grid_build(World& w);  // MAIN
// The closest items within radius, nearest first, ties by key. Returns the count.
uint32_t sim_grid_query(const World& w, const ages_vec3& p, float radius, uint32_t self_key, Near* out);

}  // namespace crowd
}  // namespace ages

#endif
