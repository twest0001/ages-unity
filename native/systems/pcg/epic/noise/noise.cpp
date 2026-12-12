// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGSpatialNoise.cpp, Public/Elements/PCGSpatialNoise.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/noise/noise.hpp"

#include "math/trig.hpp"

namespace ages {
namespace pcg {
namespace {

double value_hash(Vec2 p)
{
    const double x = 50.0 * dfrac(p.x * 0.3183099 + 0.71);
    const double y = 50.0 * dfrac(p.y * 0.3183099 + 0.113);
    return -1.0 + 2.0 * dfrac(x * y * (x + y));
}

double value_noise(Vec2 p)
{
    const double fx = dfloor(p.x), fy = dfloor(p.y);
    const double tx = p.x - fx, ty = p.y - fy;
    const double ux = tx * tx * (3.0 - 2.0 * tx), uy = ty * ty * (3.0 - 2.0 * ty);
    return dlerp(dlerp(value_hash(Vec2{fx, fy}), value_hash(Vec2{fx + 1.0, fy}), ux),
                 dlerp(value_hash(Vec2{fx, fy + 1.0}), value_hash(Vec2{fx + 1.0, fy + 1.0}), ux), uy);
}

// p.x * m0 + p.y * m1.
Vec2 transform2(Vec2 p, double m0x, double m0y, double m1x, double m1y)
{
    return Vec2{p.x * m0x + p.y * m1x, p.x * m0y + p.y * m1y};
}

struct Cell {
    int32_t x, y;
};

int32_t positive_mod(int32_t v, int32_t m)
{
    const int32_t r = v % m;
    return r < 0 ? r + m : r;
}

int32_t wrap_add(int32_t a, int32_t b) { return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b)); }

Vec2 voronoi_hash(Cell c)
{
    const double px = c.x * 127.1 + c.y * 311.7;
    const double py = c.x * 269.5 + c.y * 183.3;
    return Vec2{dfrac(trig::sin(px) * 17.1717) - 0.5, dfrac(trig::sin(py) * 17.1717) - 0.5};
}

Vec2 cell_point(Cell c, double randomness, const VoronoiTiling& t)
{
    Cell key = c;
    if (t.enabled) {
        const int32_t last = t.resolution - t.blend;
        if (t.blend > 0 && (c.x < t.blend || c.y < t.blend || c.x >= last || c.y >= last))
            key = Cell{positive_mod(wrap_add(c.x, t.edge_offset[0]), t.resolution),
                       positive_mod(wrap_add(c.y, t.edge_offset[1]), t.resolution)};
        else
            key = Cell{wrap_add(c.x, t.interior_offset[0]), wrap_add(c.y, t.interior_offset[1])};
    }
    const Vec2 h = voronoi_hash(key);
    return Vec2{h.x * randomness, h.y * randomness};
}

}  // namespace

double noise_perlin2(Vec2 p, int32_t iterations)
{
    double value = 0.0, strength = 1.0;
    for (int32_t n = 0; n < iterations; ++n) {
        strength *= 0.5;
        value += strength * value_noise(p);
        p = transform2(p, 1.6, 1.2, -1.2, 1.6);
    }
    return 0.5 + 0.5 * value;
}

double noise_fbm2(Vec2 p, int32_t iterations)
{
    double z = 0.5, result = 0.0;
    for (int32_t i = 0; i < iterations; ++i) {
        result += dabs(value_noise(p)) * z;
        z *= 0.5;
        p = transform2(p, 1.910673, -0.5910404, 0.5910404, 1.910673);
    }
    return result;
}

double noise_caustic2(Vec2 position, int32_t iterations)
{
    const Vec2 p = {dfrac(position.x * 0.2) * (kPiD * 2.0) - 250.0, dfrac(position.y * 0.2) * (kPiD * 2.0) - 250.0};
    Vec2 i = p;
    double value = 0.0;
    for (int32_t n = 0; n < iterations; ++n) {
        const double t = 1.0 - (3.5 / double(n + 1));
        i = Vec2{p.x + (trig::cos(t - i.x) + trig::sin(t + i.y)), p.y + (trig::sin(t - i.y) + trig::cos(t + i.x))};
        const double s = trig::sin(i.x + t);
        const double c = trig::cos(i.y + t);
        if (dabs(s) <= 0.0001 || dabs(c) <= 0.0001) continue;
        const double tx = p.x / s, ty = p.y / c;
        value += 1.0 / dsqrt(tx * tx + ty * ty);
    }
    return value / (0.003 * double(iterations));
}

double noise_contrast(double value, double contrast)
{
    if (contrast == 1.0) return value;
    if (contrast <= 0.0) return 0.5;
    value = dclamp(value, 0.0, 1.0);
    if (value == 1.0) return 1.0;
    if (value == 0.0) return 0.0;
    return 1.0 / (1.0 + trig::pow(value / (1.0 - value), -contrast));
}

Voronoi noise_voronoi2(Vec2 p, double randomness, const VoronoiTiling& tiling)
{
    const int32_t wx = to_i32(dfloor(p.x + 0.5)), wy = to_i32(dfloor(p.y + 0.5));
    Vec2 hash = {0, 0}, position = {0, 0};
    Cell nearest = {0, 0};
    double best = DBL_MAX;
    for (int32_t y = -1; y <= 1; ++y) {
        for (int32_t x = -1; x <= 1; ++x) {
            const Cell c = {wrap_add(wx, x), wrap_add(wy, y)};
            const Vec2 h = cell_point(c, randomness, tiling);
            const Vec2 at = {c.x + h.x, c.y + h.y};
            const double d = (at.x - p.x) * (at.x - p.x) + (at.y - p.y) * (at.y - p.y);
            if (d > best) continue;
            best = d;
            hash = h;
            position = at;
            nearest = c;
        }
    }

    Voronoi r = {DBL_MAX, 0.5 + 0.5 * trig::cos((hash.x + hash.y) * 6.2831), Vec2{0, 0}};
    for (int32_t y = -2; y <= 2; ++y) {
        for (int32_t x = -2; x <= 2; ++x) {
            if (x == 0 && y == 0) continue;
            const Cell c = {wrap_add(nearest.x, x), wrap_add(nearest.y, y)};
            const Vec2 h = cell_point(c, randomness, tiling);
            const Vec2 edge = {c.x + h.x - position.x, c.y + h.y - position.y};
            if (dabs(edge.x) <= kKindaSmall && dabs(edge.y) <= kKindaSmall) continue;
            const double inv = 1.0 / dsqrt(edge.x * edge.x + edge.y * edge.y);
            const Vec2 normal = {edge.x * inv, edge.y * inv};
            const Vec2 on_plane = {position.x + edge.x * 0.5, position.y + edge.y * 0.5};
            const double d = dabs((p.x - on_plane.x) * normal.x + (p.y - on_plane.y) * normal.y);
            if (d > r.distance_to_edge) continue;
            r.distance_to_edge = d;
            r.edge_direction = normal;
        }
    }
    return r;
}

}  // namespace pcg
}  // namespace ages
