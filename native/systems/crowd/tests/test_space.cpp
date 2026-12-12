// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same scene in two host spaces gives the same walk after mapping back.
#include "crowd_test_util.hpp"

using namespace crowdtest;

static std::vector<ages_vec3> simulate(const Space& space, uint32_t count, int frames)
{
    Lib lib(space);
    lib.assets(Lib::block());
    const ages_crowd_world w = lib.world();
    const auto agents = lib.spawn(w, count, 10);
    lib.run(w, frames);
    std::vector<ages_vec3> out;
    for (const auto& s : lib.states(w, agents)) out.push_back(lib.space.unmap(s.position));
    return out;
}

static float worst(uint32_t count, int frames)
{
    const auto a = simulate(unity_space(), count, frames);
    const auto b = simulate(zup_space(), count, frames);
    float d = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) d = dist(a[i], b[i]) > d ? dist(a[i], b[i]) : d;
    printf("%u agents, %d frames: %.6f m apart at most\n", count, frames, d);
    return d;
}

int main()
{
    // Few agents, a long walk: the spaces stay together.
    CHECK(worst(10, 150) < 0.25f);
    // A dense crowd amplifies rounding (a 10 um nudge in one space does the same), so only a short run is compared.
    // 70 is the most agents spawn() places without two on the same point.
    CHECK(worst(70, 3) < 0.001f);
    printf("AGES-PASS crowd space\n");
    return 0;
}
