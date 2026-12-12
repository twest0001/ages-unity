// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The navmesh of one world (Detour) and the objects that build and query it.
#ifndef AGES_NAV_NAVMESH_HPP
#define AGES_NAV_NAVMESH_HPP

#include "nav_world.hpp"

class dtNavMesh;
class dtNavMeshQuery;
class dtCrowd;

namespace ages {
namespace nav {

constexpr uint32_t kMaxQueryWorkers = 128;  // one query object per job thread (the job system's thread limit); larger indices wrap

struct Nav {
    Host host;
    dtNavMesh* mesh = nullptr;
    dtNavMeshQuery* query[kMaxQueryWorkers] = {};
    dtCrowd* crowd = nullptr;  // steering of all agents; created by the first frame
    explicit Nav(Host h) : host(h) {}
    ~Nav();
};

void navmesh_destroy(Nav* nav);

}  // namespace nav
}  // namespace ages

#endif
