// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Foliage/Private/ProceduralFoliageTile.cpp, ProceduralFoliageInstance.cpp,
//           ProceduralFoliageBroadphase.cpp, InstancedFoliage.cpp (UFoliageType ages and scales,
//           FFoliageDensityFalloff, placement checks)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Differences: a uniform grid instead of the quad tree; instances are visited in
// insertion order; two blockers never remove each other; random numbers come
// from ages::Rng, so layouts differ from Unreal's for the same seed. The tile
// plane is (space.right, space.forward) and the simulation runs in it.
#include "ages/epic/ages_wind_foliage.hpp"

#include "../src/wind_math.hpp"
#include "ages/core/array.hpp"
#include "ages/core/rng.hpp"

namespace ages {
namespace wind {
namespace foliage {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kSmall = 1e-8f;
constexpr float kMaxZScore = 1.64f;
constexpr uint32_t kMaxSeeds = 1u << 22;  // memory guard, dead ones included
constexpr int32_t kMaxGrid = 512;

float curve_eval(const ages_wind_curve& c, float x)
{
    if (c.count == 0u) return x;
    if (x <= c.x[0]) return c.y[0];
    for (uint32_t i = 1; i < c.count; ++i) {
        if (x <= c.x[i]) {
            const float span = c.x[i] - c.x[i - 1];
            return span > 0.0f ? flerp(c.y[i - 1], c.y[i], (x - c.x[i - 1]) / span) : c.y[i];
        }
    }
    return c.y[c.count - 1u];
}

float scale_for_age(const ages_wind_foliage_type& t, float age)
{
    const float time = saturate(t.max_age == 0.0f ? 1.0f : age / t.max_age);
    return t.scale_min + (t.scale_max - t.scale_min) * curve_eval(t.scale_curve, time);
}

float next_age(const ages_wind_foliage_type& t, float age, int32_t steps)
{
    for (int32_t i = 0; i < steps; ++i) {
        const float grown = age + 1.0f;
        if (!(grown <= t.max_age)) break;
        age = grown;
    }
    return age;
}

bool spawns_in_shade(const ages_wind_foliage_type& t)
{
    return (t.flags & AGES_WIND_FOLIAGE_CAN_GROW_IN_SHADE) != 0u && (t.flags & AGES_WIND_FOLIAGE_SPAWNS_IN_SHADE) != 0u;
}

float max_radius(const ages_wind_foliage_type& t) { return fmax2(t.collision_radius, t.shade_radius); }

struct Seed {
    float x, y;  // tile plane, host units: right, forward
    float age, scale, yaw, pitch;
    uint32_t type;
    int32_t next;  // in the same grid cell
    uint8_t blocker, alive;
};

struct Tile {
    const ages_wind_foliage_type* types;
    uint32_t type_count;
    float size, cell, reach;  // reach: the largest radius any instance can have
    int32_t grid;
    uint32_t alive_count, limit;
    int32_t step;
    bool only_in_shade;
    ages::Rng rng;
    ages::Array<Seed> seeds;
    ages::Array<int32_t> heads;
    ages::Array<uint32_t> hits;
    ages_result error;
    ages::Host host;

    int32_t cell_of(float v) const
    {
        const float c = ffloor((v + reach) / cell);
        if (!(c > 0.0f)) return 0;
        return c >= float(grid - 1) ? grid - 1 : int32_t(c);
    }

    void kill(uint32_t i)
    {
        if (!seeds[i].alive) return;
        seeds[i].alive = 0;
        --alive_count;
    }

    // Link a seed into the grid. Returns its index, or -1 on failure.
    int32_t insert(Seed s)
    {
        const int32_t index = int32_t(seeds.size());
        const int32_t c = cell_of(s.y) * grid + cell_of(s.x);
        s.next = heads[uint32_t(c)];
        s.alive = 1;
        if (seeds.size() >= kMaxSeeds) {
            error = AGES_WIND_ERR_LIMIT;
            return -1;
        }
        if (!seeds.push(s)) {
            error = AGES_ERR_OUT_OF_MEMORY;
            return -1;
        }
        heads[uint32_t(c)] = index;
        ++alive_count;
        return index;
    }

    // Which of the two loses, or -1 for neither.
    int32_t domination(uint32_t a, uint32_t b, bool shade_only) const
    {
        const Seed &sa = seeds[a], &sb = seeds[b];
        uint32_t loser;
        if (sa.blocker && sb.blocker) return -1;
        if (sa.blocker) {
            loser = b;
        } else if (sb.blocker) {
            loser = a;
        } else {
            const float pa = types[sa.type].overlap_priority, pb = types[sb.type].overlap_priority;
            if (pa != pb) loser = pa < pb ? a : b;
            else if (sa.age != sb.age) loser = sa.age < sb.age ? a : b;
            else loser = sa.scale < sb.scale ? a : b;
        }
        if (shade_only && (types[seeds[loser].type].flags & AGES_WIND_FOLIAGE_CAN_GROW_IN_SHADE)) return -1;
        return int32_t(loser);
    }

    bool handle_overlaps(uint32_t self)
    {
        const Seed s = seeds[self];
        const ages_wind_foliage_type& type = types[s.type];
        const float collision = type.collision_radius * s.scale, shade = type.shade_radius * s.scale;
        const float range = fmax2(collision, shade) + reach;
        const int32_t x0 = cell_of(s.x - range), x1 = cell_of(s.x + range);
        const int32_t y0 = cell_of(s.y - range), y1 = cell_of(s.y + range);
        hits.clear();
        for (int32_t cy = y0; cy <= y1; ++cy) {
            for (int32_t cx = x0; cx <= x1; ++cx) {
                for (int32_t i = heads[uint32_t(cy * grid + cx)]; i >= 0; i = seeds[uint32_t(i)].next) {
                    const Seed& o = seeds[uint32_t(i)];
                    if (uint32_t(i) == self || !o.alive) continue;
                    const float dx = s.x - o.x, dy = s.y - o.y, d2 = dx * dx + dy * dy;
                    const float rc = collision + types[o.type].collision_radius * o.scale;
                    const float rs = shade + types[o.type].shade_radius * o.scale;
                    const bool touching = d2 <= rc * rc;
                    if (!touching && !(d2 <= rs * rs)) continue;
                    const int32_t loser = domination(self, uint32_t(i), !touching);
                    if (loser == int32_t(self)) {
                        kill(self);
                        return false;
                    }
                    if (loser >= 0 && !hits.push(uint32_t(loser))) error = AGES_ERR_OUT_OF_MEMORY;
                }
            }
        }
        for (uint32_t i = 0; i < hits.size(); ++i) kill(hits[i]);
        return true;
    }

    void new_seed(float x, float y, float scale, uint32_t type_index, float age)
    {
        const ages_wind_foliage_type& t = types[type_index];
        ages::Rng local(rng.next());
        Seed s = {};
        s.x = x;
        s.y = y;
        s.age = age;
        s.scale = scale;
        s.type = type_index;
        const float yaw = local.next_float(), pitch = local.next_float();
        s.yaw = (t.flags & AGES_WIND_FOLIAGE_RANDOM_YAW) ? yaw * 2.0f * kPi : 0.0f;
        s.pitch = pitch * t.random_pitch_rad;
        const float radius = max_radius(t) * scale;
        if (!(x + radius >= 0.0f && x - radius <= size && y + radius >= 0.0f && y - radius <= size)) return;
        const int32_t index = insert(s);
        if (index >= 0) handle_overlaps(uint32_t(index));
        if (alive_count > limit) error = AGES_WIND_ERR_LIMIT;
    }

    float min_clear_distance(const Seed& parent, float new_age) const
    {
        const ages_wind_foliage_type& t = types[parent.type];
        const float left = t.max_age - float(step);
        const int32_t steps = left > 0.0f ? int32_t(left) : 0;
        const float a = scale_for_age(t, next_age(t, parent.age, steps));
        const float b = scale_for_age(t, next_age(t, new_age, steps));
        return a * max_radius(t) + b * max_radius(t);
    }

    void age_seeds()
    {
        const uint32_t count = seeds.size();
        for (uint32_t i = 0; i < count && error == AGES_OK; ++i) {
            const Seed s = seeds[i];
            if (!s.alive || s.blocker) continue;
            const ages_wind_foliage_type& t = types[s.type];
            if (step > t.num_steps || spawns_in_shade(t) != only_in_shade) continue;
            const float age = next_age(t, s.age, 1);
            kill(i);
            new_seed(s.x, s.y, scale_for_age(t, age), s.type, age);
        }
    }

    void spread_seeds()
    {
        const uint32_t count = seeds.size();
        for (uint32_t i = 0; i < count && error == AGES_OK; ++i) {
            const Seed parent = seeds[i];
            if (!parent.alive || parent.blocker) continue;
            const ages_wind_foliage_type& t = types[parent.type];
            if (step > t.num_steps || spawns_in_shade(t) != only_in_shade) continue;
            for (int32_t k = 0; k < t.seeds_per_step && error == AGES_OK; ++k) {
                const float age = t.max_initial_age * rng.next_float();
                const float scale = scale_for_age(t, age);
                const float clear = min_clear_distance(parent, age);
                // Box-Muller, clamped.
                const float r1 = fmax2(rng.next_float(), kSmall), r2 = fmax2(rng.next_float(), kSmall);
                const float radius = ages::dmath::sqrt(fmax2(-2.0f * log2_(r1) * 0.693147180559945f, 0.0f));
                const float z = fclamp(radius * ages::dmath::cos(r2 * 2.0f * kPi), -kMaxZScore, kMaxZScore);
                const float distance = clear + t.average_spread_distance + z * t.spread_variance / kMaxZScore;
                const float angle = fmax2(rng.next_float(), kSmall) * 2.0f * kPi;
                const float ox = ages::dmath::cos(angle) * distance, oy = ages::dmath::sin(angle) * distance;
                if (ox * ox + oy * oy + kSmall > clear * clear)
                    new_seed(parent.x + ox, parent.y + oy, scale, parent.type, age);
            }
        }
    }

    void add_random_seeds(const ages_wind_tile_desc& desc, float tile_m)
    {
        uint32_t left[AGES_WIND_MAX_FOLIAGE_TYPES] = {};
        float shade_reach[AGES_WIND_MAX_FOLIAGE_TYPES] = {};
        ages::Rng stream[AGES_WIND_MAX_FOLIAGE_TYPES];
        uint32_t remaining = 0;
        for (uint32_t i = 0; i < type_count; ++i) {
            const ages_wind_foliage_type& t = types[i];
            stream[i].seed(uint64_t(uint32_t(t.distribution_seed)) + desc.seed);
            if (spawns_in_shade(t) != only_in_shade) continue;
            const float seeds_f = t.initial_seed_density * t.initial_seed_density * (tile_m * tile_m / 100.0f);
            if (!(seeds_f < float(kMaxSeeds))) {
                error = AGES_WIND_ERR_LIMIT;
                return;
            }
            left[i] = uint32_t(seeds_f + 0.5f);
            if (left[i]) ++remaining;
            // Types sharing a distribution seed keep clear of the largest of them.
            for (uint32_t j = 0; j < type_count; ++j) {
                const ages_wind_foliage_type& o = types[j];
                if (o.distribution_seed == t.distribution_seed && spawns_in_shade(o) == only_in_shade)
                    shade_reach[i] = fmax2(shade_reach[i], scale_for_age(o, o.max_age) * o.shade_radius);
            }
        }

        // Shade growers start next to an instance that casts shade, if there is one.
        ages::Array<uint32_t> casters;
        casters.init(host, AGES_MEM_GENERAL);
        if (only_in_shade) {
            for (uint32_t i = 0; i < seeds.size(); ++i)
                if (seeds[i].alive && !seeds[i].blocker && !casters.push(i)) {
                    error = AGES_ERR_OUT_OF_MEMORY;
                    return;
                }
        }

        for (uint32_t i = 0; remaining > 0u && error == AGES_OK; i = (i + 1u) % type_count) {
            if (!left[i]) continue;
            const ages_wind_foliage_type& t = types[i];
            const float age = t.max_initial_age * rng.next_float();
            const float scale = scale_for_age(t, age);
            float x, y, needed;
            if (only_in_shade && casters.size()) {
                const Seed& c = seeds[casters[stream[i].next_below(casters.size())]];
                const ages_wind_foliage_type& ct = types[c.type];
                x = c.x;
                y = c.y;
                needed = ct.collision_radius * c.scale * (scale + scale_for_age(ct, c.age));
            } else {
                x = stream[i].next_float() * size;
                y = stream[i].next_float() * size;
                needed = shade_reach[i];
            }
            const float angle = rng.next_float() * 2.0f * kPi;
            const float distance = rng.next_float() * t.max_initial_seed_offset + needed;
            new_seed(x + ages::dmath::cos(angle) * distance, y + ages::dmath::sin(angle) * distance, scale, i, age);
            if (--left[i] == 0u) --remaining;
        }
    }

    void run(const ages_wind_tile_desc& desc, float tile_m, bool shade_pass)
    {
        int32_t steps = 0;
        for (uint32_t i = 0; i < type_count; ++i)
            if (spawns_in_shade(types[i]) == shade_pass && types[i].num_steps + 1 > steps)
                steps = types[i].num_steps + 1;
        if (desc.max_steps >= 0 && desc.max_steps < steps) steps = desc.max_steps;
        only_in_shade = shade_pass;
        for (step = 0; step < steps && error == AGES_OK; ++step) {
            if (step == 0) {
                add_random_seeds(desc, tile_m);
            } else {
                age_seeds();
                spread_seeds();
            }
        }
    }
};

ages_quat axis_angle(ages_vec3 axis, float angle)
{
    float s, c;
    ages::dmath::sincos(angle * 0.5f, &s, &c);
    return {axis.x * s, axis.y * s, axis.z * s, c};  // AGES-AXIS-OK: axis-angle quaternion, any axis
}

uint64_t mix(uint64_t z)
{
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

}  // namespace

ages_result simulate_tile(const ages::Host& host, const ages_wind_foliage_type* types, uint32_t type_count,
                          const ages_wind_tile_desc& desc, const ages_wind_foliage_instance* blockers,
                          uint32_t blocker_count, ages_wind_foliage_instance* out, uint32_t capacity,
                          uint32_t* out_count)
{
    const ages_space& space = host.space();
    Tile tile;
    tile.types = types;
    tile.type_count = type_count;
    tile.size = desc.tile_size;
    tile.alive_count = 0;
    const uint32_t wanted = desc.max_instances && desc.max_instances < AGES_WIND_MAX_INSTANCES ? desc.max_instances
                                                                                 : AGES_WIND_MAX_INSTANCES;
    tile.limit = wanted + blocker_count;
    tile.error = AGES_OK;
    tile.host = host;
    tile.rng.seed(desc.seed);
    tile.seeds.init(host, AGES_MEM_GENERAL);
    tile.heads.init(host, AGES_MEM_GENERAL);
    tile.hits.init(host, AGES_MEM_GENERAL);

    float reach = 0.0f;
    for (uint32_t i = 0; i < type_count; ++i)
        reach = fmax2(reach, max_radius(types[i]) * fmax2(types[i].scale_min, types[i].scale_max));
    for (uint32_t i = 0; i < blocker_count; ++i) {
        const ages_wind_foliage_instance& b = blockers[i];
        reach = fmax2(reach, max_radius(types[b.type]) * b.scale);
    }
    tile.reach = reach;
    const float extent = desc.tile_size + 2.0f * reach;
    float cell = desc.cell_size > 0.0f ? desc.cell_size : fmax2(reach, desc.tile_size / 64.0f);
    cell = fmax2(cell, extent / float(kMaxGrid));
    tile.cell = cell;
    const float across = ffloor(extent / cell) + 1.0f;
    tile.grid = across >= float(kMaxGrid) ? kMaxGrid : int32_t(across);
    if (!tile.heads.resize(uint32_t(tile.grid * tile.grid))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < tile.heads.size(); ++i) tile.heads[i] = -1;

    for (uint32_t i = 0; i < blocker_count && tile.error == AGES_OK; ++i) {
        const ages_wind_foliage_instance& b = blockers[i];
        const ages_vec3 d = ages::dmath::sub(b.position, desc.origin);
        Seed s = {};
        s.x = ages::dmath::dot(d, space.right);
        s.y = ages::dmath::dot(d, space.forward);
        s.age = b.age;
        s.scale = b.scale;
        s.type = b.type;
        s.blocker = 1;
        tile.insert(s);
    }

    const float tile_m = desc.tile_size * space.meters_per_unit;
    tile.run(desc, tile_m, false);
    tile.run(desc, tile_m, true);
    if (tile.error != AGES_OK) return tile.error;

    const auto inside = [&](const Seed& s) {
        return s.alive && !s.blocker && s.x >= 0.0f && s.x < desc.tile_size && s.y >= 0.0f && s.y < desc.tile_size;
    };
    uint32_t count = 0;
    for (uint32_t i = 0; i < tile.seeds.size(); ++i)
        if (inside(tile.seeds[i])) ++count;
    *out_count = count;
    if (count > capacity) return AGES_ERR_BUFFER_TOO_SMALL;

    uint32_t n = 0;
    for (uint32_t i = 0; i < tile.seeds.size(); ++i) {
        const Seed& s = tile.seeds[i];
        if (!inside(s)) continue;
        ages_wind_foliage_instance& o = out[n++];
        o = ages_wind_foliage_instance{};
        o.position = ages::dmath::add(desc.origin, ages::dmath::add(ages::dmath::scale(space.right, s.x),
                                                                    ages::dmath::scale(space.forward, s.y)));
        o.scale = s.scale;
        o.rotation = ages::dmath::quat_mul(axis_angle(space.up, s.yaw), axis_angle(space.right, s.pitch));
        o.age = s.age;
        o.type = s.type;
        o.collision_radius = types[s.type].collision_radius * s.scale;
    }
    return AGES_OK;
}

void place(const ages_space& space, const ages_wind_foliage_type* types, const ages_wind_tile_desc& tile,
           const ages_wind_foliage_instance* instances, const ages_wind_ground_hit* hits, uint32_t count,
           ages_transform* out_transforms, uint32_t* out_source, uint32_t* out_count)
{
    const ages_vec3 up = space.up;
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_wind_ground_hit& hit = hits[i];
        const ages_wind_foliage_instance& in = instances[i];
        if (!hit.hit) continue;
        const ages_wind_foliage_type& t = types[in.type];
        const ages_vec3 normal = ages::dmath::normalize(hit.normal, up);

        const float slope = fclamp(ages::dmath::dot(normal, up), -1.0f, 1.0f);
        if (slope < ages::dmath::cos(t.slope_max_rad) - 1e-6f || slope > ages::dmath::cos(t.slope_min_rad) + 1e-6f)
            continue;
        const float height = ages::dmath::dot(hit.position, up);
        if (height < t.height_min || height > t.height_max) continue;

        // One random stream per ground position, the same in any tile.
        const float to_cm = space.meters_per_unit * 100.0f;
        const float px = ages::dmath::dot(hit.position, space.right) * to_cm;
        const float py = ages::dmath::dot(hit.position, space.forward) * to_cm;
        const int32_t ix = int32_t(ffloor(fclamp(px, -2.0e9f, 2.0e9f)));
        const int32_t iy = int32_t(ffloor(fclamp(py, -2.0e9f, 2.0e9f)));
        ages::Rng rng(mix((uint64_t(uint32_t(ix)) << 32) | uint32_t(iy)));

        if (tile.falloff_radius > 0.0f) {
            const ages_vec3 d = ages::dmath::sub(hit.position, tile.falloff_center);
            const float dx = ages::dmath::dot(d, space.right), dy = ages::dmath::dot(d, space.forward);
            const float distance = saturate(ages::dmath::sqrt(dx * dx + dy * dy) / tile.falloff_radius);
            const float keep = saturate(curve_eval(t.falloff_curve, distance));
            if (keep < 1.0f && rng.next_float() > keep) continue;
        }

        ages_quat rotation = in.rotation;
        if (t.flags & AGES_WIND_FOLIAGE_ALIGN_TO_NORMAL) {
            const ages_vec3 axis = ages::dmath::cross(up, normal);
            const float sine = ages::dmath::length(axis);
            if (sine > 1e-6f) {
                float angle = ages::dmath::atan2(sine, slope);
                if (t.align_max_angle_rad > 0.0f) angle = fmin2(angle, t.align_max_angle_rad);
                rotation = ages::dmath::quat_mul(axis_angle(ages::dmath::scale(axis, 1.0f / sine), angle), rotation);
            }
        }

        ages_transform out = {};
        out.rot = rotation;
        out.scale = {in.scale, in.scale, in.scale};
        out.pos = hit.position;
        const float z = flerp(t.z_offset_min, t.z_offset_max, rng.next_float()) * in.scale;
        if (z != 0.0f) {
            const ages_vec3 v = ages::dmath::scale(up, z);
            const ages_vec3 u = {rotation.x, rotation.y, rotation.z};  // AGES-AXIS-OK: quaternion vector part
            const ages_vec3 c = ages::dmath::scale(ages::dmath::cross(u, v), 2.0f);
            const ages_vec3 r = ages::dmath::add(
                ages::dmath::add(v, ages::dmath::scale(c, rotation.w)), ages::dmath::cross(u, c));
            out.pos = ages::dmath::add(out.pos, r);
        }
        out_transforms[n] = out;
        out_source[n] = i;
        ++n;
    }
    *out_count = n;
}

}  // namespace foliage
}  // namespace wind
}  // namespace ages
