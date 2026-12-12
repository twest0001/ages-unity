// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Foliage/Private/ProceduralFoliageTile.cpp, ProceduralFoliageInstance.cpp,
//           ProceduralFoliageBroadphase.cpp, ProceduralFoliageSpawner.cpp, ProceduralFoliageComponent.cpp,
//           InstancedFoliage.cpp (UFoliageType ageing and scale)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/core/array.hpp"
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_terrain_epic.h"

namespace {

using ages::Array;
using ages::Host;
using ages::dmath::sqrt;

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kSmall = 1.0e-8f;
constexpr float kMaxZScore = 1.64f;
constexpr uint32_t kMaxInstances = 262144u;
constexpr int32_t kGrid = 128; // over [-2, 2] tile sizes, UE's broadphase box

float log_positive(float x)
{
    union { float f; uint32_t u; } bits = {x};
    int32_t exponent = int32_t(bits.u >> 23) - 127;
    bits.u = (bits.u & 0x007FFFFFu) | 0x3F800000u;
    float m = bits.f;
    if (m > 1.41421356f) {
        m *= 0.5f;
        ++exponent;
    }
    const float t = (m - 1.0f) / (m + 1.0f), t2 = t * t;
    return t * (2.0f + t2 * (0.666666667f + t2 * (0.4f + t2 * (0.285714286f + t2 * 0.222222222f))))
         + float(exponent) * 0.693147181f;
}

float at_least(float v, float lo) { return v > lo ? v : lo; }
float fraction(ages_terrain_epic_random* r) { return ages_terrain_epic_random_fraction(r); }
float range(ages_terrain_epic_random* r, float lo, float hi) { return lo + (hi - lo) * fraction(r); }

struct Inst {
    float x, y, age, scale, yaw, pitch;
    uint32_t type;
    int32_t next;   // in its grid cell
    uint8_t alive, blocker, _pad[2];
};

struct Tile {
    const ages_terrain_foliage_type_desc* types;
    uint32_t type_count;
    float size;
    float max_radius; // of any type at full scale
    float area_100m2 = 0.0f;
    ages_terrain_epic_random stream;
    Array<Inst> instances; // creation order
    int32_t head[kGrid * kGrid];
    bool failed;

    Tile(Host host, const ages_terrain_foliage_type_desc* t, uint32_t count, float tile_size, int32_t seed)
        : types(t), type_count(count), size(tile_size), max_radius(0.0f), instances(host, AGES_MEM_TEMP), failed(false)
    {
        ages_terrain_epic_random_init(&stream, seed);
        for (uint32_t i = 0; i < count; ++i) {
            float scale = at_least(t[i].procedural_scale_max, t[i].procedural_scale_min);
            for (float curve : t[i].scale_curve) // a curve may leave 0..1
                scale = at_least(scale, t[i].procedural_scale_min
                                            + (t[i].procedural_scale_max - t[i].procedural_scale_min) * curve);
            max_radius = at_least(max_radius, at_least(t[i].collision_radius, t[i].shade_radius) * scale);
        }
        for (int32_t& h : head) h = -1;
    }

    int32_t cell(float v) const
    {
        const float c = (v / size + 2.0f) * 0.25f * float(kGrid);
        return c > 0.0f ? (c < float(kGrid - 1) ? int32_t(c) : kGrid - 1) : 0;
    }

    float scale_for_age(uint32_t type, float age) const
    {
        const ages_terrain_foliage_type_desc& t = types[type];
        float time = t.max_age == 0.0f ? 1.0f : age / t.max_age;
        time = time > 0.0f ? (time < 1.0f ? time : 1.0f) : 0.0f;
        const float at = time * float(AGES_TERRAIN_CURVE_SAMPLES - 1u);
        uint32_t i = uint32_t(at);
        if (i > AGES_TERRAIN_CURVE_SAMPLES - 2u) i = AGES_TERRAIN_CURVE_SAMPLES - 2u;
        const float curve = t.scale_curve[i] + (t.scale_curve[i + 1u] - t.scale_curve[i]) * (at - float(i));
        return t.procedural_scale_min + (t.procedural_scale_max - t.procedural_scale_min) * curve;
    }

    float next_age(uint32_t type, float age, int32_t steps) const
    {
        for (int32_t i = 0; i < steps && age + 1.0f <= types[type].max_age; ++i) age += 1.0f;
        return age;
    }

    float radius_of(const Inst& i) const { return at_least(types[i.type].collision_radius, types[i.type].shade_radius) * i.scale; }

    // The less fit of two: priority, then age, then scale. Blockers always win.
    uint32_t less_fit(uint32_t a, uint32_t b) const
    {
        const Inst &x = instances[a], &y = instances[b];
        if (x.blocker) return b;
        if (y.blocker) return a;
        const float px = types[x.type].overlap_priority, py = types[y.type].overlap_priority;
        if (px != py) return px < py ? a : b;
        if (x.age != y.age) return x.age < y.age ? a : b;
        return x.scale < y.scale ? a : b;
    }

    // Kills the new instance if anything dominates it, else everything it dominates.
    bool handle_overlaps(uint32_t index)
    {
        const Inst self = instances[index];
        const ages_terrain_foliage_type_desc& t = types[self.type];
        const float reach = radius_of(self) + max_radius;
        const int32_t x0 = cell(self.x - reach), x1 = cell(self.x + reach);
        const int32_t y0 = cell(self.y - reach), y1 = cell(self.y + reach);
        for (int pass = 0; pass < 2; ++pass) {
            for (int32_t cy = y0; cy <= y1; ++cy) {
                for (int32_t cx = x0; cx <= x1; ++cx) {
                    for (int32_t j = head[cy * kGrid + cx]; j >= 0; j = instances[uint32_t(j)].next) {
                        const Inst& o = instances[uint32_t(j)];
                        if (uint32_t(j) == index || !o.alive) continue;
                        const ages_terrain_foliage_type_desc& u = types[o.type];
                        const float dx = self.x - o.x, dy = self.y - o.y, d = dx * dx + dy * dy;
                        const float c = t.collision_radius * self.scale + u.collision_radius * o.scale;
                        const float s = t.shade_radius * self.scale + u.shade_radius * o.scale;
                        const bool collision = d <= c * c, shade = d <= s * s;
                        if (!collision && !shade) continue;
                        const uint32_t dominated = less_fit(index, uint32_t(j));
                        if (!collision && (types[instances[dominated].type].flags & AGES_TERRAIN_FOLIAGE_CAN_GROW_IN_SHADE))
                            continue;
                        if (pass == 0) {
                            if (dominated == index) {
                                instances[index].alive = 0;
                                return false;
                            }
                        } else {
                            instances[dominated].alive = 0;
                        }
                    }
                }
            }
        }
        return true;
    }

    // Returns the index of the surviving instance, or -1.
    int32_t new_seed(float x, float y, float scale, uint32_t type, float age, bool blocker)
    {
        Inst i{};
        i.x = x;
        i.y = y;
        i.age = age;
        i.scale = scale;
        i.type = type;
        i.alive = 1;
        i.blocker = blocker ? 1 : 0;
        ages_terrain_epic_random local = stream;
        ages_terrain_epic_random_uint(&stream);
        i.yaw = range(&local, 0.0f, (types[type].flags & AGES_TERRAIN_FOLIAGE_RANDOM_YAW) ? kTwoPi : 0.0f);
        i.pitch = range(&local, 0.0f, types[type].random_pitch_angle);
        const float r = radius_of(i);
        const float edge = 2.0f * size;
        if (!(x + r >= -edge && x - r <= edge && y + r >= -edge && y - r <= edge)) return -1;
        const int32_t at = cell(y) * kGrid + cell(x);
        i.next = head[at];
        if (instances.size() >= kMaxInstances || !instances.push(i)) {
            failed = true;
            return -1;
        }
        const uint32_t index = instances.size() - 1u;
        head[at] = int32_t(index);
        return handle_overlaps(index) ? int32_t(index) : -1;
    }

    // Drop dead instances, keeping creation order.
    void compact()
    {
        uint32_t n = 0;
        for (uint32_t i = 0; i < instances.size(); ++i)
            if (instances[i].alive) instances[n++] = instances[i];
        instances.resize(n);
        for (int32_t& h : head) h = -1;
        for (uint32_t i = 0; i < n; ++i) {
            const int32_t at = cell(instances[i].y) * kGrid + cell(instances[i].x);
            instances[i].next = head[at];
            head[at] = int32_t(i);
        }
    }

    bool spawns_in_shade(uint32_t type) const
    {
        const uint32_t both = AGES_TERRAIN_FOLIAGE_SPAWNS_IN_SHADE | AGES_TERRAIN_FOLIAGE_CAN_GROW_IN_SHADE;
        return (types[type].flags & both) == both;
    }

    void add_random_seeds(bool shade, uint32_t casters, const ages_terrain_foliage_sim_desc& sim, int32_t tile_seed)
    {
        int32_t left[AGES_TERRAIN_MAX_FOLIAGE_TYPES] = {};
        ages_terrain_epic_random per_type[AGES_TERRAIN_MAX_FOLIAGE_TYPES];
        uint32_t to_seed = 0;
        for (uint32_t i = 0; i < type_count; ++i) {
            ages_terrain_epic_random_init(&per_type[i], int32_t(uint32_t(types[i].distribution_seed)
                                                                + uint32_t(sim.random_seed) + uint32_t(tile_seed)));
            if (spawns_in_shade(i) != shade) continue;
            const float n = types[i].initial_seed_density * area_100m2 + 0.5f;
            left[i] = n > 0.0f ? (n < float(kMaxInstances) ? int32_t(n) : int32_t(kMaxInstances)) : 0;
            if (left[i] > 0) ++to_seed;
        }
        for (uint32_t i = type_count - 1u; to_seed > 0 && !failed;) {
            i = (i + 1u) % type_count;
            if (left[i] == 0) continue;
            const ages_terrain_foliage_type_desc& t = types[i];
            const float age = t.max_initial_age * fraction(&stream);
            const float scale = scale_for_age(i, age);
            float x, y, needed = 0.0f;
            if (shade && casters > 0u) {
                const Inst& spawner = instances[uint32_t(fraction(&per_type[i]) * float(casters))];
                x = spawner.x;
                y = spawner.y;
                needed = types[spawner.type].collision_radius * spawner.scale
                       * (scale + scale_for_age(spawner.type, spawner.age));
            } else {
                x = range(&per_type[i], 0.0f, size);
                y = range(&per_type[i], 0.0f, size);
                for (uint32_t u = 0; u < type_count; ++u)
                    if (spawns_in_shade(u) == shade && types[u].distribution_seed == t.distribution_seed)
                        needed = at_least(needed, scale_for_age(u, types[u].max_age) * types[u].shade_radius);
            }
            const float angle = range(&stream, 0.0f, kTwoPi);
            const float distance = range(&stream, 0.0f, t.max_initial_seed_offset) + needed;
            float s, c;
            ages::dmath::sincos(angle, &s, &c);
            new_seed(x + distance * c, y + distance * s, scale, i, age, false);
            if (--left[i] == 0) --to_seed;
        }
    }

    void age_seeds(bool shade, int32_t step)
    {
        const uint32_t existing = instances.size();
        for (uint32_t i = 0; i < existing && !failed; ++i) {
            const Inst old = instances[i];
            if (!old.alive || step > types[old.type].num_steps || spawns_in_shade(old.type) != shade) continue;
            const float age = next_age(old.type, old.age, 1);
            instances[i].alive = 0;
            new_seed(old.x, old.y, scale_for_age(old.type, age), old.type, age, false);
        }
    }

    void spread_seeds(bool shade, int32_t step, uint32_t existing)
    {
        for (uint32_t i = 0; i < existing && !failed; ++i) {
            const Inst parent = instances[i];
            if (!parent.alive || step > types[parent.type].num_steps || spawns_in_shade(parent.type) != shade) continue;
            const ages_terrain_foliage_type_desc& t = types[parent.type];
            for (int32_t k = 0; k < t.seeds_per_step && !failed; ++k) {
                const float age = t.max_initial_age * fraction(&stream);
                const float scale = scale_for_age(parent.type, age);
                const int32_t steps_left = int32_t(t.max_age - float(step));
                const float radius = at_least(t.collision_radius, t.shade_radius);
                const float clear = scale_for_age(parent.type, next_age(parent.type, parent.age, steps_left)) * radius
                                  + scale_for_age(parent.type, next_age(parent.type, age, steps_left)) * radius;
                const float r1 = at_least(fraction(&stream), kSmall), r2 = at_least(fraction(&stream), kSmall);
                float z = sqrt(-2.0f * log_positive(r1)) * ages::dmath::cos(r2 * kTwoPi);
                z = z < -kMaxZScore ? -kMaxZScore : (z > kMaxZScore ? kMaxZScore : z);
                const float angle = at_least(fraction(&stream), kSmall) * kTwoPi;
                const float distance = clear + t.average_spread_distance + z * t.spread_variance / kMaxZScore;
                float s, c;
                ages::dmath::sincos(angle, &s, &c);
                if (distance * distance + kSmall > clear * clear)
                    new_seed(parent.x + distance * c, parent.y + distance * s, scale, parent.type, age, false);
            }
        }
    }

    void run(bool shade, const ages_terrain_foliage_sim_desc& sim, int32_t tile_seed)
    {
        int32_t steps = 0;
        for (uint32_t i = 0; i < type_count; ++i)
            if (spawns_in_shade(i) == shade && types[i].num_steps + 1 > steps) steps = types[i].num_steps + 1;
        if (sim.max_steps > 0u && uint32_t(steps) > sim.max_steps) steps = int32_t(sim.max_steps);
        compact();
        const uint32_t casters = instances.size();
        for (int32_t step = 0; step < steps && !failed; ++step) {
            if (step == 0) {
                add_random_seeds(shade, casters, sim, tile_seed);
            } else {
                age_seeds(shade, step);
                spread_seeds(shade, step, instances.size());
                compact();
            }
        }
    }
};

ages_result emit(const Tile& tile, uint32_t tile_index, ages_terrain_foliage_seed* out, uint32_t capacity,
                 uint32_t* out_count)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < tile.instances.size(); ++i) {
        const Inst& s = tile.instances[i];
        if (!s.alive || s.blocker) continue;
        if (out && n < capacity)
            out[n] = ages_terrain_foliage_seed{s.x, s.y, s.type, s.age, s.scale, s.yaw, s.pitch, tile_index};
        ++n;
    }
    *out_count = n;
    return out && n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

} // namespace

ages_result ages_terrain_epic_foliage_tile(const ages_host_api* api, const ages_terrain_foliage_type_desc* types,
                                           uint32_t type_count, const ages_terrain_foliage_sim_desc* sim,
                                           float min_distance_unit, uint32_t tile_index, int32_t tile_seed,
                                           ages_terrain_foliage_seed** out_seeds, uint32_t* out_count)
{
    *out_seeds = nullptr;
    *out_count = 0;
    const Host host(api);
    Tile* tile = host.create<Tile>(host, types, type_count, sim->tile_size, tile_seed);
    if (!tile) return AGES_ERR_OUT_OF_MEMORY;
    // min_distance_unit is one centimetre in host units.
    const float side_m = sim->tile_size / (min_distance_unit * 100.0f);
    tile->area_100m2 = side_m * side_m / 100.0f;
    tile->run(false, *sim, tile_seed);
    tile->run(true, *sim, tile_seed);
    ages_result r = tile->failed ? AGES_ERR_OUT_OF_MEMORY : AGES_OK;
    uint32_t n = 0;
    if (r == AGES_OK) emit(*tile, tile_index, nullptr, 0, &n);
    if (r == AGES_OK && n) {
        *out_seeds = host.alloc<ages_terrain_foliage_seed>(n, AGES_MEM_TEMP);
        if (*out_seeds) r = emit(*tile, tile_index, *out_seeds, n, out_count);
        else r = AGES_ERR_OUT_OF_MEMORY;
    }
    host.destroy(tile);
    return r;
}

void ages_terrain_epic_foliage_tile_seeds(int32_t random_seed, uint32_t count, int32_t* out)
{
    ages_terrain_epic_random r;
    ages_terrain_epic_random_init(&r, random_seed);
    for (uint32_t i = 0; i < count; ++i) {
        const float v = fraction(&r) * float(AGES_TERRAIN_EPIC_RAND_MAX); // float product, as UE
        out[i] = v < 2147483647.0f ? int32_t(v) : AGES_TERRAIN_EPIC_RAND_MAX;
    }
}

uint32_t ages_terrain_epic_foliage_tile_at(int32_t x, int32_t y, uint32_t unique_tiles)
{
    if (unique_tiles == 0u) return 0u;
    ages_terrain_epic_random r;
    ages_terrain_epic_random_init(&r, x);
    const float fx = fraction(&r);
    ages_terrain_epic_random_init(&r, y);
    const float fy = fraction(&r);
    const double v = double(float(AGES_TERRAIN_EPIC_RAND_MAX) * fx) / (double(fy) + 0.01);
    // Out of int range, UE's x86 conversion gives the most negative value: tile 0.
    return v < 2147483647.0 ? uint32_t(int32_t(v)) % unique_tiles : 0u;
}

ages_result ages_terrain_epic_foliage_compose(const ages_host_api* api, const ages_terrain_foliage_type_desc* types,
                                              uint32_t type_count, const ages_terrain_foliage_sim_desc* sim,
                                              const ages_terrain_foliage_seed* const parts[4], const uint32_t counts[4],
                                              int first_column, int first_row,
                                              ages_terrain_foliage_seed* out, uint32_t capacity, uint32_t* out_count)
{
    *out_count = 0;
    const Host host(api);
    Tile* tile = host.create<Tile>(host, types, type_count, sim->tile_size, 0);
    if (!tile) return AGES_ERR_OUT_OF_MEMORY;
    const float size = sim->tile_size, overlap = sim->tile_overlap;
    const float base_x = first_column ? -overlap : overlap, base_y = first_row ? -overlap : overlap;
    const float base_max = size + overlap;
    // Region of each part in its own coordinates: base, right, forward, both.
    const float lo[4][2] = {{base_x, base_y}, {0.0f, base_y}, {base_x, -overlap}, {-overlap, -overlap}};
    const float hi[4][2] = {{base_max, base_max}, {overlap, base_max}, {base_max, overlap}, {overlap, overlap}};
    const float offset[4][2] = {{0.0f, 0.0f}, {size, 0.0f}, {0.0f, size}, {size, size}};
    Array<uint32_t> order(host, AGES_MEM_TEMP);
    for (uint32_t p = 0; p < 4u && !tile->failed; ++p) {
        if (!parts[p]) continue;
        order.clear();
        for (uint32_t i = 0; i < counts[p]; ++i) {
            const ages_terrain_foliage_seed& s = parts[p][i];
            if (s.type >= type_count) continue;
            const float r = at_least(types[s.type].collision_radius, types[s.type].shade_radius) * s.scale;
            if (s.right + r < lo[p][0] || s.right - r > hi[p][0] + overlap || s.forward + r < lo[p][1]
                || s.forward - r > hi[p][1] + overlap)
                continue;
            // Insert in (right, forward) order.
            uint32_t at = 0, end = order.size();
            while (at < end) {
                const uint32_t mid = (at + end) / 2u;
                const ages_terrain_foliage_seed& m = parts[p][order[mid]];
                if (m.right < s.right || (m.right == s.right && m.forward <= s.forward)) at = mid + 1u;
                else end = mid;
            }
            if (!order.insert(at, i)) tile->failed = true;
        }
        for (uint32_t k = 0; k < order.size() && !tile->failed; ++k) {
            const ages_terrain_foliage_seed& s = parts[p][order[k]];
            const float r = at_least(types[s.type].collision_radius, types[s.type].shade_radius) * s.scale;
            const bool outside = s.right + r <= lo[p][0] || s.right - r > hi[p][0] || s.forward + r <= lo[p][1]
                              || s.forward - r > hi[p][1];
            tile->new_seed(s.right + offset[p][0], s.forward + offset[p][1], s.scale, s.type, s.age, outside);
        }
    }
    const ages_result r = tile->failed ? AGES_ERR_OUT_OF_MEMORY : emit(*tile, 0u, out, capacity, out_count);
    host.destroy(tile);
    return r;
}

int ages_terrain_epic_foliage_passes(const ages_terrain_foliage_type_desc* t, float slope, float height,
                                     float layer_weight, float exclusion_weight)
{
    if (!(slope >= t->slope_min && slope <= t->slope_max)) return 0;
    if (!(height >= t->height_min && height <= t->height_max)) return 0;
    if (t->layer != AGES_TERRAIN_NO_LAYER && !(layer_weight >= t->min_layer_weight)) return 0;
    if (t->exclusion_layer != AGES_TERRAIN_NO_LAYER && exclusion_weight >= t->min_exclusion_layer_weight) return 0;
    return 1;
}
