// Copyright (c) Tanner West. SPDX-License-Identifier: MIT

#include "src/sim/sim_world.h"

namespace ages {
namespace crowd {

namespace {

constexpr float kDefaultCellMeters = 4.0f;

int32_t cell_of(float v, float cell)
{
    const float c = v / cell;
    return __builtin_isfinite(c) ? int32_t(__builtin_floorf(clampf(c, -1e8f, 1e8f))) : 0;
}

uint32_t bucket(int32_t x, int32_t y, uint32_t mask)
{
    return (uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u) & mask;
}

}  // namespace

bool sim_grid_build(World& w)
{
    SimWorld& s = *w.sim;
    const Frame& f = w.frame;
    s.cell = w.cell_size > 0.0f ? w.cell_size : kDefaultCellMeters * f.units_per_meter;
    s.items.clear();
    for (uint32_t i = 0; i < w.slot_count; ++i) {
        const AgentRow& row = w.rows[i];
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) == 0) continue;
        Neighbor n = {};
        n.position = row.position;
        n.velocity = flat(f, row.velocity);
        n.forward = dm::quat_rotate(row.rotation, f.forward);
        n.ghost = row.ghost_position;
        n.center = row.target.center;
        n.radius = type_of(w, row).radius;
        n.flags = AGES_CROWD_NEIGHBOR_AGENT;
        if (row.target.action == AGES_CROWD_ACTION_MOVE) n.flags |= AGES_CROWD_NEIGHBOR_MOVING;
        else n.flags |= AGES_CROWD_NEIGHBOR_GHOST;
        n.key = i;
        if (!s.items.push(n)) return false;
    }
    for (uint32_t i = 0; i < w.obstacles.size(); ++i) {
        const ages_crowd_obstacle& o = w.obstacles[i];
        Neighbor n = {};
        n.position = o.position;
        n.velocity = flat(f, o.velocity);
        n.forward = dm::normalize(n.velocity, f.forward);
        n.radius = o.radius;
        n.flags = AGES_CROWD_NEIGHBOR_MOVING;
        n.key = 0x80000000u | i;
        if (!s.items.push(n)) return false;
    }

    uint32_t size = 16;
    while (size < s.items.size() * 2u) size *= 2u;
    if (!s.head.resize(size)) return false;
    for (uint32_t i = 0; i < size; ++i) s.head[i] = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < s.items.size(); ++i) {
        Neighbor& n = s.items[i];
        n.cx = cell_of(dm::dot(n.position, f.forward), s.cell);
        n.cy = cell_of(dm::dot(n.position, f.right), s.cell);
        const uint32_t b = bucket(n.cx, n.cy, size - 1u);
        n.next = s.head[b];
        s.head[b] = i;
    }
    return true;
}

uint32_t sim_grid_query(const World& w, const ages_vec3& p, float radius, uint32_t self_key, Near* out)
{
    const SimWorld& s = *w.sim;
    if (s.items.size() == 0) return 0;
    uint32_t count = 0;
    const float radius_sq = radius * radius;

    auto consider = [&](uint32_t i) {
        const Neighbor& n = s.items[i];
        if (n.key == self_key) return;
        const float d = dm::distance_sq(n.position, p);
        if (!(d <= radius_sq)) return;
        uint32_t at = count;
        while (at > 0 && (out[at - 1].distance_sq > d
                          || (out[at - 1].distance_sq == d && s.items[out[at - 1].item].key > n.key)))
            --at;
        if (at >= kMaxNeighbors) return;
        if (count < kMaxNeighbors) ++count;
        for (uint32_t k = count - 1u; k > at; --k) out[k] = out[k - 1];
        out[at] = { i, d };
    };

    const float span = __builtin_ceilf(radius / s.cell);
    if (!((2.0f * span + 1.0f) * (2.0f * span + 1.0f) <= float(s.items.size()))) {
        for (uint32_t i = 0; i < s.items.size(); ++i) consider(i);
        return count;
    }
    const int32_t r = int32_t(span);
    const int32_t x = cell_of(dm::dot(p, w.frame.forward), s.cell);
    const int32_t y = cell_of(dm::dot(p, w.frame.right), s.cell);
    for (int32_t cx = x - r; cx <= x + r; ++cx)
        for (int32_t cy = y - r; cy <= y + r; ++cy)
            for (uint32_t i = s.head[bucket(cx, cy, s.head.size() - 1u)]; i != 0xFFFFFFFFu; i = s.items[i].next)
                if (s.items[i].cx == cx && s.items[i].cy == cy) consider(i);
    return count;
}

}  // namespace crowd
}  // namespace ages
