// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// alloc.hpp - which host sim_alloc (vehicle_sim.hpp) uses. The plugin binds its
// host at init and unbinds it at shutdown.
#ifndef AGES_VEHICLE_ALLOC_HPP
#define AGES_VEHICLE_ALLOC_HPP

#include "ages/ages_abi.h"

namespace ages {
namespace vehicle {

// MAIN only. Calls are counted, so two contexts of one image can share a host.
void sim_alloc_bind(const ages_host_api* host);
void sim_alloc_unbind();

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_ALLOC_HPP
