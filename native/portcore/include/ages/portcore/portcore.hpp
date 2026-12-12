// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// All of portcore. The headers under native/portcore/include with Unreal Engine's
// Core names include this and nothing else.
#ifndef AGES_PORTCORE_HPP
#define AGES_PORTCORE_HPP

#include <atomic>
#include <initializer_list>

#include "ages/portcore/platform.hpp"
#include "ages/portcore/templates.hpp"
#include "ages/portcore/math.hpp"
#include "ages/portcore/hash.hpp"
#include "ages/portcore/sort.hpp"
#include "ages/portcore/array.hpp"
#include "ages/portcore/function.hpp"
#include "ages/portcore/map.hpp"
#include "ages/portcore/string.hpp"
#include "ages/portcore/vector.hpp"
#include "ages/portcore/parallel.hpp"
#include "ages/portcore/misc.hpp"

// Ported geometry code lives in ages::geom (was UE::Geometry) and names other
// UE:: members (Math, Tasks) without qualification.
namespace UE {}
namespace ages {
namespace geom {
using namespace ::UE;
}
}  // namespace ages

#endif
