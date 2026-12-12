// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tet meshing, asset and binding cooking, blob validation, rest-pose deformation
// and the fiber field.
#include "flesh_test.hpp"
#include "ages/flesh/fiber.hpp"

using namespace ages::flesh;

int main()
{
    test::section("a meshed box has positive tets that fill it", [] {
        test::Host host;
        test::Box box;
        CHECK(box.build(host.core()));
        double volume = 0;
        for (size_t t = 0; t < box.tets.size(); t += 4) {
            const float v = mat3_det(tet_edges(box.positions.data(), &box.tets[t])) / 6.0f;
            CHECK(v > 0);
            volume += v;
        }
        CHECK(fabs(volume - 0.2 * 0.4 * 0.2) < 0.1 * 0.2 * 0.4 * 0.2);
    });
    test::section("recooking gives the same bytes and the blob parses", [] {
        test::Host host;
        test::Box box;
        CHECK(box.build(host.core()));
        std::vector<uint8_t> a, b;
        CHECK(cook_asset(host.core(), box.desc, test::writer(a)) == AGES_OK);
        CHECK(cook_asset(host.core(), box.desc, test::writer(b)) == AGES_OK);
        CHECK(a == b && a.size() >= sizeof(AssetHeader));
        test::Aligned blob(a);
        AssetView view = {};
        CHECK(parse_asset(blob.data(), blob.size, &view) == AGES_OK);
        blob.data()[blob.size - 1] ^= 1;
        CHECK(parse_asset(blob.data(), blob.size, &view) == AGES_ERR_CORRUPT_DATA);
        blob.data()[blob.size - 1] ^= 1;
        CHECK(parse_asset(blob.data(), blob.size - 8, &view) == AGES_ERR_CORRUPT_DATA);
    });
    test::section("bad cook input is refused", [] {
        test::Host host;
        test::Box box;
        CHECK(box.build(host.core()));
        std::vector<uint8_t> out;
        box.tets[0] = 0xFFFFFFFFu;
        CHECK(cook_asset(host.core(), box.desc, test::writer(out)) < 0);
        CHECK(box.build(host.core()));
        box.desc.material.youngs_modulus_pa = 0.0f;
        CHECK(cook_asset(host.core(), box.desc, test::writer(out)) < 0);
    });
    test::section("the binding reproduces the rest pose", [] {
        test::Host host;
        {
            test::Box box;
            CHECK(box.build(host.core()));
            std::vector<uint8_t> a, b;
            CHECK(cook_asset(host.core(), box.desc, test::writer(a)) == AGES_OK);
            std::vector<ages_vec3> points = {{0.05f, 0.1f, 0.05f}, {0.2f, 0.4f, 0.2f}, {0.21f, 0.2f, 0.1f}};
            std::vector<ages_vec3> normals(3, ages_vec3{1, 0, 0});
            test::Aligned asset_blob(a);
            ages_flesh_binding_cook_desc d = {};
            d.size = sizeof(d);
            d.version = AGES_FLESH_DESC_VERSION;
            d.asset_blob = asset_blob.data();
            d.asset_blob_size = asset_blob.size;
            d.positions = test::view(points);
            d.normals = test::view(normals);
            CHECK(cook_binding(host.core(), d, test::writer(b)) == AGES_OK);
            test::Aligned binding_blob(b);
            AssetEntry asset = {}, binding = {};
            asset.kind = AGES_FLESH_BLOB_ASSET;
            binding.kind = AGES_FLESH_BLOB_BINDING;
            CHECK(parse_asset(asset_blob.data(), asset_blob.size, &asset.asset) == AGES_OK);
            CHECK(parse_binding(binding_blob.data(), binding_blob.size, &binding.binding) == AGES_OK);
            CHECK(sim_prepare_asset(host.core(), &asset));
            Instance instance = {};
            CHECK(sim_init_instance(host.core(), &instance, asset));
            const ages_vec3* rest = static_cast<const ages_vec3*>(asset.asset.section[kRest]);
            for (uint32_t i = 0; i < instance.x.size(); ++i) instance.x[i] = rest[i];
            instance.component_to_world.rot.w = 1;
            instance.component_to_world.scale = {1, 1, 1};
            std::vector<ages_vec3> out_p(3), out_n(3);
            ages_flesh_deform_frame frame = {};
            frame.size = sizeof(frame);
            frame.version = AGES_FLESH_DESC_VERSION;
            frame.positions = {out_p.data(), 3, sizeof(ages_vec3), 0};
            frame.normals = {out_n.data(), 3, sizeof(ages_vec3), 0};
            ages_flesh_deform_item item = {};
            item.space = AGES_FLESH_SPACE_COMPONENT;
            CHECK(deform(host.space, instance, asset, binding, frame, item) == AGES_OK);
            for (int i = 0; i < 3; ++i) {
                CHECK(fabsf(out_p[i].x - points[i].x) < 1e-5f);
                CHECK(fabsf(out_p[i].y - points[i].y) < 1e-5f);
                CHECK(fabsf(out_p[i].z - points[i].z) < 1e-5f);
                CHECK(out_n[i].x > 0.999f);
            }
        }
        CHECK(test::g_live == 0);
    });
    test::section("fibers run from origin to insertion", [] {
        test::Host host;
        test::Box box;
        CHECK(box.build(host.core(), 0.2f, 0.8f, 0.2f, 0.1f));
        std::vector<uint32_t> origin, insertion, all;
        for (uint32_t i = 0; i < box.positions.size(); ++i) {
            if (box.positions[i].y < 0.01f) origin.push_back(i);
            if (box.positions[i].y > 0.79f) insertion.push_back(i);
        }
        const uint32_t count = uint32_t(box.tets.size() / 4);
        for (uint32_t t = 0; t < count; ++t) all.push_back(t);
        std::vector<Mat3> fibers(count);
        CHECK(fiber_field(host.core(), box.positions.data(), uint32_t(box.positions.size()),
                          reinterpret_cast<const uint32_t(*)[4]>(box.tets.data()), all.data(), count, origin.data(),
                          uint32_t(origin.size()), insertion.data(), uint32_t(insertion.size()),
                          fibers.data()) == AGES_OK);
        for (const Mat3& f : fibers) {
            CHECK(f.m[1][0] > 0.99f);
            CHECK(fabsf(mat3_det(f) - 1.0f) < 1e-3f);
        }
    });
    return test::done();
}
