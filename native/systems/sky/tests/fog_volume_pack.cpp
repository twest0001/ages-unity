// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Local fog volumes as the shaders read them: record bits, the packed rotation
// in three engines' spaces, culling, draw order, the per-view cap and the
// local fog constants.
#include "sky_test.hpp"

using test::Vec;

namespace {

uint32_t bits(float v)
{
    uint32_t u;
    memcpy(&u, &v, 4);
    return u;
}
float from_bits(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}
double half_value(uint32_t h)
{
    const int exponent = int((h >> 10) & 31u);
    const double mantissa = double(h & 1023u) / 1024.0;
    const double v = exponent ? ldexp(1.0 + mantissa, exponent - 15) : ldexp(mantissa, -14);
    return (h & 0x8000u) ? -v : v;
}

ages_sky_fog_volume_desc volume(const test::Fixture& fx, Vec position_m, float scale = 1.0f)
{
    ages_sky_fog_volume_desc d = {};
    CHECK(fx.api->default_fog_volume(fx.ctx, &d) == AGES_OK);
    double p[3];
    fx.host.point(position_m, p);
    d.transform.pos = {float(p[0]), float(p[1]), float(p[2])};
    d.transform.scale = {scale, scale, scale};
    return d;
}

ages_sky_fog_volume add(const test::Fixture& fx, const ages_sky_fog_volume_desc& d)
{
    ages_sky_fog_volume v = {};
    CHECK(fx.api->fog_volume_create(fx.ctx, fx.sky, &d, &v) == AGES_OK);
    return v;
}

// q v q^-1 on components, as every host applies a unit quaternion.
Vec rotate(ages_quat q, Vec v)
{
    const Vec qv = {q.x, q.y, q.z};
    Vec t = test::cross(qv, v);
    t = {t.x + q.w * v.x, t.y + q.w * v.y, t.z + q.w * v.z};
    const Vec c = test::cross(qv, t);
    return {v.x + 2 * c.x, v.y + 2 * c.y, v.z + 2 * c.z};
}

// The local coordinates the record gives for a host-space vector.
Vec to_local(const ages_sky_gpu_fog_volume& r, Vec p)
{
    const Vec first = {half_value(r.data1[0] & 0xFFFFu), half_value(r.data1[0] >> 16), half_value(r.data1[1] & 0xFFFFu)};
    const Vec second = {half_value(r.data1[1] >> 16), half_value(r.data1[2] & 0xFFFFu), half_value(r.data1[2] >> 16)};
    const Vec third = test::cross(first, second);
    return {first.x * p.x + second.x * p.y + third.x * p.z, first.y * p.x + second.y * p.y + third.y * p.z,
            first.z * p.x + second.z * p.y + third.z * p.z};
}

void record_bits()
{
    // The same record in a Z-up centimetre host, but for the rotation words.
    for (int kind = 0; kind < 3; ++kind) {
        test::Fixture fx{test::SpaceKind(kind)};
        const float mpu = fx.host.space.meters_per_unit;
        ages_sky_fog_volume_desc d = volume(fx, {1, 2, 3});
        d.transform.scale = {2.0f, 1.0f, -3.0f};
        d.emissive = {2.0f, 0.5f, 4.0f};
        d.albedo = {1.0f, 0.5f, 0.0f};
        d.phase_g = 0.2f;
        d.start_distance_m = 1.5f;
        d.height_offset = 0.5f;
        add(fx, d);

        test::Frame f;
        ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
        // Whole centimetres, so the Z-up record can be compared bit for bit.
        if (kind == test::kZUpCm) in.camera_position[2] = 200.0;
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.fog_volume_count == 1);
        const ages_sky_gpu_fog_volume& r = f.volumes[0];

        // Camera-relative centre: 1 m ahead, 2 m right, 1 m up.
        const Vec c = fx.host.scene(from_bits(r.data0[0]), from_bits(r.data0[1]), from_bits(r.data0[2]));
        CHECK_NEAR(c.x * mpu, 1.0, 1e-5);
        CHECK_NEAR(c.y * mpu, 2.0, 1e-5);
        CHECK_NEAR(c.z * mpu, 1.0, 1e-5);
        CHECK_NEAR(from_bits(r.data0[3]), 15.0 / mpu, 1e-3); // largest |scale| 3 x 5 m
        CHECK_NEAR(from_bits(r.data1[3]), 1.5 / mpu, 1e-4);

        // UE's R11G11B10 puts the first value in the high bits.
        CHECK(r.data2[0] == 0x780F0248u); // 1, 1, falloff 1000 * 0.01
        CHECK(r.data2[1] == 0x800E0220u); // emissive 2, 0.5, 4
        CHECK(r.data2[2] == 0x33007FFFu); // albedo bytes, phase in the top byte
        CHECK(r.data2[3] == bits(0.5f));

        if (kind == test::kZUpCm) {
            const float expect[3] = {100.0f, 200.0f, 100.0f};
            for (int i = 0; i < 3; ++i) CHECK(r.data0[i] == bits(expect[i]));
            CHECK(r.data0[3] == bits(1500.0f));
            CHECK(r.data1[3] == bits(150.0f));
            CHECK(r.data1[0] == 0x00003C00u);
            CHECK(r.data1[1] == 0u);
            CHECK(r.data1[2] == 0x00003C00u);
        } else if (kind == test::kYUpLeft) {
            CHECK(r.data1[0] == 0x3C000000u);
            CHECK(r.data1[1] == 0u);
            CHECK(r.data1[2] == 0x3C000000u);
        }
    }
}

void rotation_recovery()
{
    test::Random rng(7);
    for (int kind = 0; kind < 3; ++kind) {
        test::Fixture fx{test::SpaceKind(kind)};
        ages_sky_fog_volume_desc d = volume(fx, {10, 0, 0});
        const ages_sky_fog_volume id = add(fx, d);
        const ages_vec3 u = fx.host.space.up, f = fx.host.space.forward;
        for (int n = 0; n < 200; ++n) {
            ages_quat q = {rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
            const double len = sqrt(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w);
            if (len < 0.1) continue;
            d.transform.rot = {float(q.x / len), float(q.y / len), float(q.z / len), float(q.w / len)};
            CHECK(fx.api->fog_volumes_update(fx.ctx, fx.sky, &id, &d, 1) == AGES_OK);
            test::Frame frame;
            CHECK(frame.build(fx, test::frame_input(fx.host, {0, 0, 0}, {1, 0, 0}, uint32_t(n))) == AGES_OK);
            CHECK(frame.out.fog_volume_count == 1);

            // The volume's up lands on local component 2, its forward on 0.
            const Vec up = to_local(frame.volumes[0], rotate(d.transform.rot, {u.x, u.y, u.z}));
            CHECK_NEAR(up.x, 0.0, 2e-3);
            CHECK_NEAR(up.y, 0.0, 2e-3);
            CHECK_NEAR(up.z, 1.0, 2e-3);
            const Vec fwd = to_local(frame.volumes[0], rotate(d.transform.rot, {f.x, f.y, f.z}));
            CHECK_NEAR(fwd.x, 1.0, 2e-3);
            CHECK_NEAR(fwd.y, 0.0, 2e-3);
            CHECK_NEAR(fwd.z, 0.0, 2e-3);
        }
    }
}

// Forward distance in metres of each record, in draw order.
std::vector<int> draw_order(const test::Fixture& fx, const ages_sky_gpu_fog_volume* records, uint32_t count,
                            uint32_t stride = sizeof(ages_sky_gpu_fog_volume))
{
    std::vector<int> out;
    for (uint32_t i = 0; i < count; ++i) {
        ages_sky_gpu_fog_volume r;
        memcpy(&r, reinterpret_cast<const uint8_t*>(records) + size_t(i) * stride, sizeof(r));
        const Vec c = fx.host.scene(from_bits(r.data0[0]), from_bits(r.data0[1]), from_bits(r.data0[2]));
        out.push_back(int(lround(c.x * fx.host.space.meters_per_unit)));
    }
    return out;
}

void sort_cap_cull()
{
    for (int kind = 0; kind < 3; ++kind) {
        test::Fixture fx{test::SpaceKind(kind)};
        const float mpu = fx.host.space.meters_per_unit;
        const struct {
            double forward;
            int priority;
        } shown[] = {{20, 0}, {5, -5}, {30, 0}, {40, 5}, {10, 0}};
        for (const auto& s : shown) {
            ages_sky_fog_volume_desc d = volume(fx, {s.forward, 0, 0}, 0.1f);
            d.sort_priority = s.priority;
            add(fx, d);
        }
        // Never drawn: behind, far to the side, disabled, empty.
        add(fx, volume(fx, {-100, 0, 0}, 0.1f));
        add(fx, volume(fx, {1, 500, 0}, 0.1f));
        ages_sky_fog_volume_desc off = volume(fx, {12, 0, 0}, 0.1f);
        off.enabled = 0;
        add(fx, off);
        ages_sky_fog_volume_desc empty = volume(fx, {13, 0, 0}, 0.1f);
        empty.radial_density = empty.height_density = 0.0f;
        add(fx, empty);

        const ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 0}, {1, 0, 0});
        test::Frame f;
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.fog_volume_count == 5);
        CHECK((draw_order(fx, f.volumes, f.out.fog_volume_count) == std::vector<int>{5, 30, 20, 10, 40}));

        // Local fog constants: counts, tiles and distances.
        const ages_sky_gpu_local_fog& lf = f.constants.local_fog;
        CHECK((f.out.passes & AGES_SKY_PASS_LOCAL_FOG) != 0);
        CHECK(lf.counts.x == 5 && lf.counts.y == 128 && lf.counts.z == 15 && lf.counts.w == 9);
        CHECK_NEAR(lf.params.x, 10.0 / mpu, 1e-3);
        CHECK_NEAR(lf.params.y, 0.01, 1e-7);
        CHECK_NEAR(lf.params.w, 10.0 / mpu, 1e-3); // the nearest volume starts closer than the global start
        CHECK(f.out.sizes.local_fog_tiles[0] == 15 && f.out.sizes.local_fog_tiles[1] == 9 &&
              f.out.sizes.local_fog_tiles[2] == 33);
        CHECK(lf.params.z == ((f.out.passes & AGES_SKY_PASS_VOLUMETRIC_FOG) ? 1.0f : 0.0f));

        // With no global start the depth bound is the nearest volume's edge.
        ages_sky_quality q = fx.quality();
        q.local_fog_global_start_distance_m = 0.0f;
        CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK_NEAR(f.constants.local_fog.params.x, 0.1 / mpu, 1e-4);
        CHECK_NEAR(f.constants.local_fog.params.w, 4.5 / mpu, 1e-2);

        // The cap keeps the highest priority, then the nearest.
        q.local_fog_tile_max_instance_count = 3;
        CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.fog_volume_count == 3);
        CHECK((draw_order(fx, f.volumes, f.out.fog_volume_count) == std::vector<int>{20, 10, 40}));
        CHECK(f.constants.local_fog.counts.x == 3);

        // A smaller caller buffer with a wider stride caps further.
        uint8_t buffer[3 * 64];
        memset(buffer, 0xAB, sizeof(buffer));
        const ages_view view = {buffer, 2, 64, 0};
        f.out.size = sizeof(f.out);
        f.out.version = AGES_SKY_FRAME_OUTPUT_VERSION;
        CHECK(fx.api->build_frame(fx.ctx, fx.sky, fx.view, &in, &f.out, &f.constants, &view) == AGES_OK);
        CHECK(f.out.fog_volume_count == 2);
        CHECK((draw_order(fx, reinterpret_cast<const ages_sky_gpu_fog_volume*>(buffer), 2, 64) ==
               std::vector<int>{10, 40}));
        CHECK(buffer[48] == 0xAB && buffer[63] == 0xAB && buffer[128] == 0xAB);

        // No record buffer: nothing written, nothing counted.
        CHECK(fx.api->build_frame(fx.ctx, fx.sky, fx.view, &in, &f.out, &f.constants, nullptr) == AGES_OK);
        CHECK(f.out.fog_volume_count == 0);
        CHECK((f.out.passes & AGES_SKY_PASS_LOCAL_FOG) == 0);
    }
}

void no_volumes()
{
    test::Fixture fx;
    test::Frame f;
    CHECK(f.build(fx, test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0})) == AGES_OK);
    CHECK(f.out.fog_volume_count == 0);
    CHECK((f.out.passes & AGES_SKY_PASS_LOCAL_FOG) == 0);
    CHECK(f.out.sizes.local_fog_tiles[0] == 0 && f.out.sizes.local_fog_tiles[2] == 0);
}

} // namespace

int main()
{
    test::section("fog_volume record bits", record_bits);
    test::section("fog_volume rotation recovered in three spaces", rotation_recovery);
    test::section("fog_volume culling, order and cap", sort_cap_cull);
    test::section("fog_volume absent without volumes", no_volumes);
    CHECK(test::g_live == 0);
    return test::done();
}
