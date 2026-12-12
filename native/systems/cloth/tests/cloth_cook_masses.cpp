// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Uniform, total and density mass modes against hand-computed values; the minimum
// mass and the kinematic threshold.
#include "cloth_c_common.hpp"

using ages::cloth::AssetView;

namespace {

// A 1 m square split along the 0-2 diagonal. Vertex 1 is kinematic (below 0.1 cm).
// In cm^2: vertices 0 and 2 get two thirds of 5000 each, vertex 3 one third.
rig::Mesh square()
{
    rig::Mesh m;
    m.positions = {{0, 0, 0}, {1, 0, 0}, {1, 0, -1}, {0, 0, -1}};
    m.indices = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 4; ++i) m.influences.push_back(rig::one_bone(0));
    m.max_distance = {1.0f, 0.0005f, 1.0f, 1.0f};
    return m;
}

void expect(rig::Cloth& cloth, const ages_cloth_config& config, const float (&inverse)[4])
{
    test::Bytes blob;
    CHECK(rig::cook(cloth, {square()}, &config, blob) == AGES_OK);
    AssetView view;
    CHECK(ages::cloth::validate_asset(blob.data(), blob.size(), &view) == AGES_OK);
    if (test::g_failures) return;
    for (int i = 0; i < 4; ++i)
        CHECK(fabsf(view.lods[0].inv_mass[i] - inverse[i]) <= 1e-4f * (inverse[i] + 1.0f));
}

}  // namespace

int main()
{
    test::section("ages_cloth_cook_masses", [] {
        rig::Cloth cloth;
        ages_cloth_config c = cloth.defaults();
        c.min_per_particle_mass = 0.0001f;

        c.mass_mode = AGES_CLOTH_MASS_UNIFORM;
        c.uniform_mass = 0.25f;
        const float uniform[4] = {4, 0, 4, 4};
        expect(cloth, c, uniform);

        c.mass_mode = AGES_CLOTH_MASS_DENSITY;
        c.density = 0.35f;   // kg/m^2: 3.5e-5 kg/cm^2
        const float two_thirds = 10000.0f / 3.0f * 3.5e-5f, one_third = 5000.0f / 3.0f * 3.5e-5f;
        const float density[4] = {1 / two_thirds, 0, 1 / two_thirds, 1 / one_third};
        expect(cloth, c, density);

        c.mass_mode = AGES_CLOTH_MASS_TOTAL;
        c.total_mass = 0.5f;   // over 10000 cm^2
        const float total[4] = {6, 0, 6, 12};
        expect(cloth, c, total);

        c.min_per_particle_mass = 1.0f;
        const float clamped[4] = {1, 0, 1, 1};
        expect(cloth, c, clamped);
    });
    return test::g_failures ? 1 : 0;
}
