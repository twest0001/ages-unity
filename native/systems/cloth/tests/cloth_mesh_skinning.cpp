// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// skin_sim_mesh matches a double-precision linear-blend reference with twelve
// influences and non-uniformly scaled bind poses.
#include "cloth_c_common.hpp"

using ages::cloth::AssetView;
using ages::cloth::SkinMatrix;
using ages::cloth::Vec3;

namespace {

struct D3 {
    double x, y, z;
};

D3 rotate(const ages_quat& q, const D3& v)
{
    const double tx = 2 * (q.y * v.z - q.z * v.y), ty = 2 * (q.z * v.x - q.x * v.z), tz = 2 * (q.x * v.y - q.y * v.x);
    return D3{v.x + q.w * tx + (q.y * tz - q.z * ty), v.y + q.w * ty + (q.z * tx - q.x * tz),
              v.z + q.w * tz + (q.x * ty - q.y * tx)};
}

ages_transform random_transform(test::Random& rng)
{
    ages_transform t = rig::identity();
    float q[4], len = 0;
    for (float& c : q) c = rng.range(-1, 1), len += c * c;
    len = sqrtf(len);
    t.rot = ages_quat{q[0] / len, q[1] / len, q[2] / len, q[3] / len};
    t.pos = ages_vec3{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
    t.scale = ages_vec3{rng.range(0.5f, 2), rng.range(0.5f, 2), rng.range(0.5f, 2)};
    return t;
}

}  // namespace

int main()
{
    test::section("ages_cloth_mesh_skinning", [] {
        rig::Cloth cloth;
        test::Random rng(11);
        rig::Mesh mesh = rig::grid(7, 7, 0.1f);
        for (ages_cloth_influence& f : mesh.influences) {
            float sum = 0;
            f.count = 12;
            for (uint32_t k = 0; k < 12; ++k) {
                f.bones[k] = uint16_t(rng.below(12));
                f.weights[k] = rng.range(0.1f, 1.0f);
                sum += f.weights[k];
            }
            for (float& w : f.weights) w /= sum;
        }
        std::vector<ages_transform> binds, bones;
        for (int b = 0; b < 12; ++b) binds.push_back(random_transform(rng)), bones.push_back(random_transform(rng));
        test::Bytes blob;
        CHECK(rig::cook(cloth, {mesh}, nullptr, blob, binds) == AGES_OK);
        AssetView av;
        CHECK(ages::cloth::validate_asset(blob.data(), blob.size(), &av) == AGES_OK);
        if (test::g_failures) return;

        // Skin matrices in centimetres; solver space = component space.
        std::vector<SkinMatrix> matrices;
        for (int b = 0; b < 12; ++b) {
            ages::cloth::RigidTransform3 bone;
            bone.rotation = ages::cloth::Rotation3::from_ages(bones[b].rot);
            bone.translation = Vec3(bones[b].pos.x, bones[b].pos.y, bones[b].pos.z) * 100.0f;
            bone.scale = Vec3(bones[b].scale.x, bones[b].scale.y, bones[b].scale.z);
            matrices.push_back(ages::cloth::make_skin_matrix(av.inverse_bind_poses[b], bone,
                                                             ages::cloth::RigidTransform3::identity()));
        }
        const ages::cloth::LodView& lod = av.lods[0];
        std::vector<Vec3> p(mesh.vertices()), n(mesh.vertices());
        ages::cloth::skin_sim_mesh(lod.positions, lod.normals, lod.influences, matrices.data(), 12, 0,
                                   lod.particle_count, p.data(), n.data());

        for (uint32_t v = 0; v < mesh.vertices(); ++v) {
            const ages_cloth_influence& f = mesh.influences[v];
            D3 sum = {0, 0, 0};
            for (uint32_t k = 0; k < 12; ++k) {
                const ages_transform &bind = binds[f.bones[k]], &bone = bones[f.bones[k]];
                const ages_quat conj = {-bind.rot.x, -bind.rot.y, -bind.rot.z, bind.rot.w};
                const D3 local = rotate(conj, D3{100.0 * (mesh.positions[v].x - bind.pos.x),
                                                 100.0 * (mesh.positions[v].y - bind.pos.y),
                                                 100.0 * (mesh.positions[v].z - bind.pos.z)});
                const D3 r = rotate(bone.rot, D3{local.x / bind.scale.x * bone.scale.x,
                                                 local.y / bind.scale.y * bone.scale.y,
                                                 local.z / bind.scale.z * bone.scale.z});
                sum.x += f.weights[k] * (r.x + 100.0 * bone.pos.x);
                sum.y += f.weights[k] * (r.y + 100.0 * bone.pos.y);
                sum.z += f.weights[k] * (r.z + 100.0 * bone.pos.z);
            }
            const double scale = 1.0 + sqrt(sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
            // 1e-5 relative to the point; bone translations of up to 100 cm cancel in the sum.
            CHECK(fabs(p[v].x - sum.x) < 1e-5 * (scale + 400) && fabs(p[v].y - sum.y) < 1e-5 * (scale + 400)
                  && fabs(p[v].z - sum.z) < 1e-5 * (scale + 400));
        }
    });
    return test::g_failures ? 1 : 0;
}
