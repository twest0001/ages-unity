// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The solver assumes no up axis and no handedness (DESIGN section 8.5): a pinned
// sheet with tethers, wind and a moving component gives the same result in Z-up,
// Y-up and mirrored bases. The sheet only (capes and boxes wait for Track B), and
// instance_step only: unit scale belongs to the ABI glue, which needs a cooked asset.
#include "tests/cloth_sheet.hpp"

using namespace clt;

namespace {

enum Basis { kZUp, kYUp, kYUpMirrored };

Vec3 to_basis(Basis b, const Vec3& v)
{
    if (b == kYUp) return Vec3(v.y, v.z, v.x);
    if (b == kYUpMirrored) return Vec3(v.x, v.z, v.y);
    return v;
}
Vec3 from_basis(Basis b, const Vec3& v)
{
    if (b == kYUp) return Vec3(v.z, v.x, v.y);
    if (b == kYUpMirrored) return Vec3(v.x, v.z, v.y);
    return v;
}

// Final positions mapped back to the Z-up basis. Triangle indices stay as they are:
// with no outer drag or lift and no pressure, the forces do not depend on which side
// of a face is the front.
std::vector<Vec3> run(Basis basis)
{
    TestHost host;
    Sheet sheet(16, 3);
    sheet.pin(0);
    sheet.pin(15);
    sheet.add_tethers({0, 15});
    for (size_t i = 0; i < sheet.positions.size(); ++i) {
        sheet.positions[i] = to_basis(basis, sheet.positions[i]);
        sheet.normals[i] = to_basis(basis, sheet.normals[i]);
    }
    const LodView& lod = sheet.finish();
    const ages_cloth_config cfg = default_config();
    Instance inst{ages::Host(&host.api)};
    CHECK(instance_init(inst, lod, cfg) == AGES_OK);
    StepInput in = still_input();
    in.world_gravity = to_basis(basis, Vec3(0, 0, Real(-980.665)));
    // Off the sheet plane: at exactly edge-on wind (V.N == 0) the 5.9 lift side follows the triangle winding.
    in.wind_velocity = to_basis(basis, Vec3(300, 150, 60));
    for (int s = 0; s < 120; ++s) {
        in.component_to_world.translation = to_basis(basis, Vec3(Real(s), Real(s) * Real(0.5), 0));
        steps(inst, in, 1);
    }
    CHECK(finite_state(inst));
    std::vector<Vec3> out;
    for (int32_t i = 0; i < inst.particle_count(); ++i) out.push_back(from_basis(basis, inst.x[uint32_t(i)]));
    return out;
}

}  // namespace

int main()
{
    const std::vector<Vec3> reference = run(kZUp);
    const float tolerance = 1.e-3f * 45.f;   // relative to the sheet's side
    for (Basis basis : {kYUp, kYUpMirrored}) {
        const std::vector<Vec3> got = run(basis);
        float worst = 0;
        for (size_t i = 0; i < got.size(); ++i) {
            const float d = (got[i] - reference[i]).size();
            if (d > worst) worst = d;
        }
        printf("basis %d: worst difference %.6f cm\n", int(basis), double(worst));
        CHECK(worst <= tolerance);
    }
    printf("AGES-PASS ages_cloth_space_invariance\n");
    return 0;
}
