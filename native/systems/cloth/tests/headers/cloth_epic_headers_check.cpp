// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Compile-only check of the cloth internal C++ contract headers (check_cloth_headers.sh).
// Includes headers only; contains no derived code.
#include "ages/cloth/math.hpp"
#include "ages/cloth/particles.hpp"
#include "ages/cloth/colliders.hpp"
#include "ages/cloth/mesh.hpp"
#include "ages/cloth/solver.hpp"
#include "ages/epic/ages_cloth_config.h"
#include "../../src/units.hpp"
#include "../../src/asset_view.hpp"

int ages_cloth_epic_headers_check();
int ages_cloth_epic_headers_check()
{
    ages::cloth::Shape s{};
    ages::cloth::Units u;
    ages::cloth::StepContext c{};
    ages::cloth::Parallel p{};
    ages::cloth::AssetView a{};
    ages::cloth::Rotation3 q = ages::cloth::Rotation3::identity().inverse();
    return int(s.type) + int(u.k) + c.num_substeps + int(p.allowed) + a.lod_count + int(q.w) +
           int(ages::cloth::chunk_count(10, 4)) + int(ages::cloth::Phase::PostStep);
}
