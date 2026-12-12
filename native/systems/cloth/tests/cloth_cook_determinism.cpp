// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same input cooks to the same bytes, twice and with an 8-thread host.
#include "cloth_c_common.hpp"

int main()
{
    test::section("ages_cloth_cook_determinism", [] {
        // Cape, flag, 16k sheet, and three LODs.
        const std::vector<std::vector<rig::Mesh>> samples = {
            {rig::grid(17, 25, 0.04f)},
            {rig::grid(33, 21, 0.03f)},
            {rig::grid(128, 128, 0.01f)},
            {rig::grid(33, 33, 0.03f), rig::grid(17, 17, 0.06f), rig::grid(9, 9, 0.12f)},
        };
        rig::Cloth serial;
        rig::Cloth threaded(rig::threaded_host());
        for (const std::vector<rig::Mesh>& meshes : samples) {
            test::Bytes a, b, c;
            CHECK(rig::cook(serial, meshes, nullptr, a) == AGES_OK);
            CHECK(rig::cook(serial, meshes, nullptr, b) == AGES_OK);
            CHECK(rig::cook(threaded, meshes, nullptr, c) == AGES_OK);
            CHECK(!a.empty() && a == b && a == c);

            const rig::Mesh render = rig::grid(41, 41, 0.01f);
            const std::vector<ages_vec3> normals = rig::normals_of(render.positions, render.indices);
            test::Bytes ra, rc;
            CHECK(rig::cook_binding(serial, a, render, normals, {}, AGES_CLOTH_BIND_MULTIPLE_INFLUENCES, 0.1f, true, ra)
                  == AGES_OK);
            CHECK(rig::cook_binding(threaded, a, render, normals, {}, AGES_CLOTH_BIND_MULTIPLE_INFLUENCES, 0.1f, true, rc)
                  == AGES_OK);
            CHECK(!ra.empty() && ra == rc);
        }
    });
    return test::g_failures ? 1 : 0;
}
