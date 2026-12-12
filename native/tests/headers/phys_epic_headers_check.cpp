// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Compile-only check of the phys internal C++ contract headers (check_phys_headers.sh).
// Includes headers only; contains no derived code.
#include "ages/phys/math.hpp"
#include "ages/phys/geometry.hpp"
#include "ages/phys/spatial.hpp"
#include "ages/phys/joint_settings.hpp"
#include "ages/phys/solver.hpp"
#include "../../systems/phys/src/units.hpp"

int ages_phys_epic_headers_check();
int ages_phys_epic_headers_check()
{
    ages::phys::GeomRef g{};
    ages::phys::JointSettings j;
    ages::phys::Units u;
    ages::phys::Rotation3 q = ages::phys::Rotation3::identity() * ages::phys::Rotation3::identity();
    return int(g.type) + int(j.stiffness) + int(u.k) + int(q.w);
}
