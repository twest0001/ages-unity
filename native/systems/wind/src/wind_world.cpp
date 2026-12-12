// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Worlds: the wind sources, force volumes, species and instances of the host,
// which instances get their own track, and the frame the range jobs run.
#include "wind_internal.hpp"

#include <stddef.h>

namespace ages {
namespace wind {
namespace {

using namespace ages::dmath;

constexpr uint32_t kNoOffset = UINT32_MAX;
constexpr float kMaxDt = 0.1f;

bool transform_ok(const ages_transform& t)
{
    return finite3(t.pos) && finite3(t.scale) && finite(t.rot.x) && finite(t.rot.y) && finite(t.rot.z) &&
           finite(t.rot.w);
}

float largest_scale(const ages_transform& t)
{
    const float s = fmax2(fabsf_(t.scale.x), fmax2(fabsf_(t.scale.y), fabsf_(t.scale.z)));
    return s > 1e-6f ? s : 1.0f;
}

template <class D>
ages_result check_desc(const D* desc)
{
    if (!desc || desc->size < sizeof(D)) return AGES_ERR_INVALID_ARG;
    return desc->version == AGES_WIND_STRUCT_VERSION ? AGES_OK : AGES_ERR_VERSION;
}

// A new id from `pool` with a zeroed record behind it, or 0.
template <class T>
uint64_t add_record(HandlePool& pool, Array<T>& data)
{
    const uint64_t id = pool.alloc();
    if (id == AGES_NULL_ID) return AGES_NULL_ID;
    const uint32_t index = HandlePool::index(id);
    if (index >= data.size() && !data.resize(index + 1)) {
        pool.free(id);
        return AGES_NULL_ID;
    }
    memset(static_cast<void*>(&data[index]), 0, sizeof(T));
    return id;
}

World* get_world(ages_plugin_ctx* ctx, ages_wind_world world)
{
    return ctx->worlds.valid(world.id) ? ctx->world_data[HandlePool::index(world.id)] : nullptr;
}

#define AGES_WIND_WORLD(w)                    \
    if (!ctx) return AGES_ERR_INVALID_ARG;    \
    World* w = get_world(ctx, world);         \
    if (!w) return AGES_ERR_INVALID_HANDLE

Species* get_species(World& w, uint64_t id)
{
    return w.species.valid(id) ? &w.species_data[HandlePool::index(id)] : nullptr;
}

// ---- tracks ------------------------------------------------------------------

void release_promoted(World& w, Species& s, uint32_t slot)
{
    w.host.free(s.promoted[slot].state);
    w.instance_data[HandlePool::index(s.promoted[slot].instance)].promoted = -1;
    const uint32_t last = --s.promoted_count;
    if (slot != last) {
        s.promoted[slot] = s.promoted[last];
        w.instance_data[HandlePool::index(s.promoted[slot].instance)].promoted = static_cast<int32_t>(slot);
    }
}

void free_species(ages_plugin_ctx* ctx, World& w, Species& s)
{
    while (s.promoted_count) release_promoted(w, s, s.promoted_count - 1);
    w.host.free(s.promoted);
    w.host.free(s.cardinal);
    w.host.free(s.params);
    Asset* asset = s.params ? find_asset(ctx, s.asset_id) : nullptr;  // a half-loaded record holds no use
    if (asset) --asset->users;
}

bool resolve_species(ages_plugin_ctx* ctx, World& w, Species& s)
{
    const Asset* asset = find_asset(ctx, s.asset_id);
    if (!asset) return false;
    sim::resolve_skeleton(asset->header, asset->bones, w.tuning, s.group_count ? s.groups : nullptr, w.host.space(),
                          s.params);
    return true;
}

bool groups_ok(const ages_wind_group* groups, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!all_finite(reinterpret_cast<const uint8_t*>(&groups[i]) + sizeof(uint32_t),
                        sizeof(ages_wind_group) - sizeof(uint32_t)))
            return false;
    return true;
}

// The shared track whose yaw about space.up is nearest the instance's.
uint32_t octant_of(const ages_space& space, ages_quat rotation)
{
    const ages_vec3 forward = quat_rotate(rotation, space.forward);
    const ages_vec3 side = quat_rotate(quat_axis_angle(space.up, kPi * 0.5f), space.forward);
    const float yaw = atan2(dot(forward, side), dot(forward, space.forward));
    const int32_t k = static_cast<int32_t>(ffloor(yaw * (static_cast<float>(AGES_WIND_OCTANTS) / kTwoPi) + 0.5f));
    return static_cast<uint32_t>(k + static_cast<int32_t>(AGES_WIND_OCTANTS)) % AGES_WIND_OCTANTS;
}

// ---- the wind field -------------------------------------------------------------

ages_vec3 global_wind(const World& w)
{
    return scale(normalize(w.wind.direction, w.host.space().forward), w.speed_mps);
}

ages_vec3 source_wind(const World& w, ages_vec3 position, bool directional_only, float* min_gust, float* max_gust)
{
    sim::SourceSum sum = {};
    for (uint32_t i = 0; i < w.sources.size(); ++i)
        sim::add_source(w.source_data[w.sources.index_at(i)].desc, position, directional_only, &sum);
    ages_vec3 direction;
    float speed, low, high;
    sim::resolve_sources(sum, w.host.space().forward, &direction, &speed, &low, &high);
    if (min_gust) *min_gust = low;
    if (max_gust) *max_gust = high;
    return scale(direction, speed);
}

bool volume_active(const Volume& v) { return v.desc.enabled != 0u && v.velocities; }

// Position in the volume's [0, 1] box.
bool volume_uvw(const Volume& v, ages_vec3 position, float margin, ages_vec3* uvw)
{
    const ages_transform& t = v.desc.uvw_to_world;
    const ages_vec3 d = quat_rotate(quat_conjugate(t.rot), sub(position, t.pos));
    const float p[3] = {d.x, d.y, d.z};
    const float e[3] = {t.scale.x, t.scale.y, t.scale.z};
    float out[3];
    for (int i = 0; i < 3; ++i) {
        if (!(fabsf_(e[i]) > 1e-6f)) return false;
        out[i] = p[i] / e[i];
        const float m = margin / fabsf_(e[i]);
        if (!(out[i] >= -m && out[i] <= 1.0f + m)) return false;
    }
    *uvw = v3(out[0], out[1], out[2]);
    return true;
}

ages_vec3 volume_wind(const World& w, ages_vec3 position)
{
    ages_vec3 total = v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < w.volumes.size(); ++i) {
        const Volume& v = w.volume_data[w.volumes.index_at(i)];
        ages_vec3 uvw;
        if (!volume_active(v) || !volume_uvw(v, position, 0.0f, &uvw)) continue;
        const float u[3] = {uvw.x, uvw.y, uvw.z};
        const uint32_t dim[3] = {v.desc.dim_x, v.desc.dim_y, v.desc.dim_z};
        uint32_t low[3], high[3];
        float f[3];
        for (int a = 0; a < 3; ++a) {  // samples sit at cell centres
            const float c = fclamp(u[a] * static_cast<float>(dim[a]) - 0.5f, 0.0f, static_cast<float>(dim[a] - 1u));
            low[a] = static_cast<uint32_t>(c);
            high[a] = low[a] + 1u < dim[a] ? low[a] + 1u : low[a];
            f[a] = c - static_cast<float>(low[a]);
        }
        auto at = [&](uint32_t x, uint32_t y, uint32_t z) { return v.velocities[x + dim[0] * (y + dim[1] * z)]; };
        auto row = [&](uint32_t y, uint32_t z) {
            return ages::dmath::lerp(at(low[0], y, z), at(high[0], y, z), f[0]);
        };
        const ages_vec3 near_ = ages::dmath::lerp(row(low[1], low[2]), row(high[1], low[2]), f[1]);
        const ages_vec3 far_ = ages::dmath::lerp(row(low[1], high[2]), row(high[1], high[2]), f[1]);
        total = add(total, scale(ages::dmath::lerp(near_, far_, f[2]), v.desc.velocity_to_mps));
    }
    return total;
}

ages_vec3 track_volume_velocity(const void* user, ages_vec3 position_m)
{
    const VolumeUser& u = *static_cast<const VolumeUser*>(user);
    const ages_vec3 world = add(u.instance.pos, quat_rotate(u.instance.rot, scale(position_m, u.host_per_metre)));
    return quat_rotate(quat_conjugate(u.instance.rot), volume_wind(*u.world, world));
}

// ---- forces and capsules ----------------------------------------------------

bool force_live(const Force& f)
{
    if ((f.desc.flags & AGES_WIND_FORCE_ENABLED) == 0u) return false;
    return f.event_count != 0u || ((f.desc.flags & AGES_WIND_FORCE_EVENT_ONLY) == 0u && f.desc.pressure_pa != 0.0f);
}

// Whether a sphere (host units) can be touched by the force.
bool force_reaches(const Force& f, ages_vec3 centre, float radius)
{
    if (!force_live(f)) return false;
    if (f.desc.basis == AGES_WIND_FORCE_DIRECTIONAL) return true;
    const float reach = f.desc.radius * (1.0f + saturate(f.desc.lobe_amount)) + f.desc.half_height + radius;
    return distance_sq(centre, f.desc.origin) <= reach * reach;
}

bool capsule_reaches(const Capsule& c, ages_vec3 centre, float radius)
{
    if (c.desc.enabled == 0u) return false;
    const ages_vec3 axis = sub(c.desc.b, c.desc.a);
    const float length_squared = length_sq(axis);
    const float t = length_squared > 1e-12f ? saturate(dot(sub(centre, c.desc.a), axis) / length_squared) : 0.0f;
    const float reach = c.desc.radius + radius;
    return distance_sq(centre, add(c.desc.a, scale(axis, t))) <= reach * reach;
}

float instance_radius(const World& w, const Species& s, const ages_transform& t)
{
    return s.bounds_radius_m / w.host.space().meters_per_unit * largest_scale(t);
}

bool instance_reached(const World& w, const Species& s, const ages_transform& t)
{
    const float radius = instance_radius(w, s, t);
    for (uint32_t i = 0; i < w.forces.size(); ++i)
        if (force_reaches(w.force_data[w.forces.index_at(i)], t.pos, radius)) return true;
    for (uint32_t i = 0; i < w.capsules.size(); ++i)
        if (capsule_reaches(w.capsule_data[w.capsules.index_at(i)], t.pos, radius)) return true;
    for (uint32_t i = 0; i < w.sources.size(); ++i) {
        const ages_wind_source_desc& d = w.source_data[w.sources.index_at(i)].desc;
        if (d.type != AGES_WIND_SOURCE_POINT || d.enabled == 0u || !(d.strength > 0.0f)) continue;
        const float reach = d.radius + radius;
        if (distance_sq(t.pos, d.position) <= reach * reach) return true;
    }
    for (uint32_t i = 0; i < w.volumes.size(); ++i) {
        const Volume& v = w.volume_data[w.volumes.index_at(i)];
        ages_vec3 uvw;
        if (volume_active(v) && v.max_speed_mps > w.tuning.volume_speed_threshold_mps &&
            volume_uvw(v, t.pos, radius, &uvw))
            return true;
    }
    return false;
}

// The force's pressure now at `position` (host units): steady part, slow
// variance and the events that have arrived.
float force_pressure(const World& w, const Force& f, ages_vec3 position)
{
    float pressure = (f.desc.flags & AGES_WIND_FORCE_EVENT_ONLY) != 0u ? 0.0f : f.desc.pressure_pa;
    if (f.desc.strength_variance > 0.0f) {
        const float cycles = frac(static_cast<float>(w.time_s) * f.desc.strength_variance_hz);
        pressure *= 1.0f + saturate(f.desc.strength_variance) * sin(cycles * kTwoPi);
    }
    const float speed = fclamp(f.desc.propagation_speed_mps, 10.0f, 1000.0f);
    for (uint32_t i = 0; i < f.event_count; ++i) {
        const float travel =
            distance(position, f.event_origin[i]) * w.host.space().meters_per_unit / speed;
        const float age = static_cast<float>(w.time_s - f.event_start_s[i]) - travel;
        pressure += sim::event_pressure_pa(f.events[i], age);
    }
    return pressure;
}

// The force in an instance's space, in metres.
sim::LocalForce local_force(const World& w, const Force& f, const ages_transform& t, ages_vec3 evaluate_at)
{
    const float k = w.host.space().meters_per_unit / largest_scale(t);
    const ages_quat inverse = quat_conjugate(t.rot);
    sim::LocalForce out = {};
    out.basis = f.desc.basis;
    out.origin_m = scale(quat_rotate(inverse, sub(f.desc.origin, t.pos)), k);
    out.axis = quat_rotate(inverse, f.desc.direction);
    out.pressure_pa = force_pressure(w, f, evaluate_at);
    out.radius_m = f.desc.radius * k;
    out.falloff_power = f.desc.falloff_power;
    out.lobe_amount = f.desc.lobe_amount;
    out.half_height_m = f.desc.half_height * k;
    out.swirl_core_radius_m = f.desc.swirl_core_radius * k;
    out.cone_half_angle_rad = f.desc.cone_half_angle_rad;
    out.turbulence_scale = f.desc.turbulence_scale;
    out.turbulence_rate = f.desc.turbulence_rate;
    return out;
}

void expire_events(World& w)
{
    for (uint32_t i = 0; i < w.forces.size(); ++i) {
        Force& f = w.force_data[w.forces.index_at(i)];
        const float speed = fclamp(f.desc.propagation_speed_mps, 10.0f, 1000.0f);
        const float reach_m = (2.0f * f.desc.radius + f.desc.half_height) * w.host.space().meters_per_unit;
        const float travel = f.desc.basis == AGES_WIND_FORCE_DIRECTIONAL ? 60.0f : reach_m / speed + 1.0f;
        uint32_t kept = 0;
        for (uint32_t e = 0; e < f.event_count; ++e) {
            const ages_wind_event_desc& d = f.events[e];
            const float life = d.type == AGES_WIND_EVENT_BURST ? d.attack_s + d.hold_s + d.decay_s : d.duration_s;
            if (static_cast<float>(w.time_s - f.event_start_s[e]) > life + travel) continue;
            f.events[kept] = f.events[e];
            f.event_start_s[kept] = f.event_start_s[e];
            f.event_origin[kept] = f.event_origin[e];
            ++kept;
        }
        f.event_count = kept;
    }
}

// ---- promotion --------------------------------------------------------------

bool promote(World& w, Species& s, uint64_t instance_id)
{
    sim::BoneState* state = w.host.alloc<sim::BoneState>(s.bone_count, AGES_MEM_STATE);
    if (!state) return false;
    Instance& in = w.instance_data[HandlePool::index(instance_id)];
    // Start from the shared track so nothing jumps.
    if (s.cardinal_live)
        memcpy(state, s.cardinal + size_t(in.octant) * s.bone_count, size_t(s.bone_count) * sizeof(sim::BoneState));
    else
        sim::reset_state(state, s.bone_count);
    Promoted& p = s.promoted[s.promoted_count];
    p = Promoted{};
    p.instance = instance_id;
    p.state = state;
    p.is_new = 1u;
    in.promoted = static_cast<int32_t>(s.promoted_count++);
    return true;
}

void update_tracks(World& w, float dt, uint32_t* dropped)
{
    // Age the tracks that exist, so freed slots are available below.
    for (uint32_t i = 0; i < w.species.size(); ++i) {
        Species& s = w.species_data[w.species.index_at(i)];
        for (uint32_t t = s.promoted_count; t > 0; --t) {
            Promoted& p = s.promoted[t - 1];
            const Instance& in = w.instance_data[HandlePool::index(p.instance)];
            if (!sim::age_track(instance_reached(w, s, in.transform), dt, w.tuning.demote_grace_s,
                                w.tuning.demote_fade_s, &p.inactive_s, &p.fade_alpha))
                release_promoted(w, s, t - 1);
        }
    }
    if (!w.sources.size() && !w.forces.size() && !w.capsules.size() && !w.volumes.size()) return;
    for (uint32_t i = 0; i < w.instances.slot_count(); ++i) {
        const uint64_t id = w.instances.id_of_index(i);
        if (id == AGES_NULL_ID || w.instance_data[i].promoted >= 0) continue;
        Species& s = w.species_data[HandlePool::index(w.instance_data[i].species)];
        if (!instance_reached(w, s, w.instance_data[i].transform)) continue;
        if (s.promoted_count >= s.max_active) {
            // Reclaim the track that has been unreached the longest.
            int32_t oldest = -1;
            float age = 0.0f;
            for (uint32_t t = 0; t < s.promoted_count; ++t) {
                if (s.promoted[t].inactive_s > age) {
                    age = s.promoted[t].inactive_s;
                    oldest = static_cast<int32_t>(t);
                }
            }
            if (oldest < 0) {
                ++*dropped;
                continue;
            }
            release_promoted(w, s, static_cast<uint32_t>(oldest));
        }
        if (!promote(w, s, id)) ++*dropped;
    }
}

// ---- the frame --------------------------------------------------------------

sim::TrackEnv base_env(const World& w, float dt, ages_vec3 wind_local, float phase_seed)
{
    const ages_space& space = w.host.space();
    sim::TrackEnv env = {};
    env.time_s = static_cast<float>(w.time_s);
    env.dt = dt;
    env.right = space.right;
    env.up = space.up;
    env.forward = space.forward;
    env.wind_mps = wind_local;
    env.amplitude = w.amplitude;
    env.turbulence_scale = w.wind.turbulence_scale;
    env.flutter_ramp_start_mps = w.wind.flutter_ramp_start_mps;
    env.flutter_ramp_end_mps = w.wind.flutter_ramp_end_mps;
    env.flutter_frequency_scale_start = w.wind.flutter_frequency_scale_start;
    env.flutter_frequency_scale_end = w.wind.flutter_frequency_scale_end;
    env.flutter_amplitude_scale_start = w.wind.flutter_amplitude_scale_start;
    env.flutter_amplitude_scale_end = w.wind.flutter_amplitude_scale_end;
    env.phase_seed = phase_seed;
    env.noise_seed = w.tuning.noise_seed;
    env.meters_per_unit = space.meters_per_unit;
    return env;
}

// The same seed for a species' shared track and the instances of that octant,
// so a track fading back matches.
float phase_seed(uint32_t species_index, uint32_t octant)
{
    return frac(static_cast<float>(species_index) * 12.9898f + static_cast<float>(octant) * 78.233f);
}

bool push_track(World& w, const FrameTrack& track, const ages_wind_track& row)
{
    return w.frame.push(track) && w.table.push(row);
}

bool build_frame(World& w, float dt, ages_wind_update_info* info)
{
    w.frame.clear();
    w.table.clear();
    w.local_forces.clear();
    w.local_capsules.clear();
    const ages_vec3 global = global_wind(w);
    const ages_vec3 directional = add(global, source_wind(w, v3(0.0f, 0.0f, 0.0f), true, nullptr, nullptr));
    uint32_t offset = 0;

    // Shared tracks first.
    for (uint32_t i = 0; i < w.species.size(); ++i) {
        const uint32_t index = w.species.index_at(i);
        Species& s = w.species_data[index];
        if (!s.instance_count) {
            s.cardinal_live = 0u;
            s.cardinal_offset = kNoOffset;
            continue;
        }
        if (!s.cardinal_live) {
            sim::reset_state(s.cardinal, AGES_WIND_OCTANTS * s.bone_count);
            s.cardinal_new = 1u;
        }
        s.cardinal_offset = offset;
        for (uint32_t k = 0; k < AGES_WIND_OCTANTS; ++k) {
            const ages_quat yaw = quat_axis_angle(w.host.space().up,
                                                  static_cast<float>(k) * (kTwoPi / AGES_WIND_OCTANTS));
            FrameTrack t = {};
            t.env = base_env(w, dt, quat_rotate(quat_conjugate(yaw), directional), phase_seed(index, k));
            t.params = s.params;
            t.state = s.cardinal + size_t(k) * s.bone_count;
            t.bone_count = s.bone_count;
            t.bone_offset = offset;
            ages_wind_track row = {};
            row.species.id = w.species.id_at(i);
            row.bone_offset = offset;
            row.bone_count = s.bone_count;
            row.flags = AGES_WIND_TRACK_CARDINAL | (s.cardinal_new ? AGES_WIND_TRACK_NEW : 0u);
            row.octant = k;
            if (!push_track(w, t, row)) return false;
            offset += s.bone_count;
        }
        s.cardinal_live = 1u;
    }
    info->cardinal_count = w.frame.size();

    // Then the instances on their own tracks.
    bool volumes_active = false;
    for (uint32_t i = 0; i < w.volumes.size(); ++i)
        volumes_active = volumes_active || volume_active(w.volume_data[w.volumes.index_at(i)]);

    for (uint32_t i = 0; i < w.species.size(); ++i) {
        const uint32_t index = w.species.index_at(i);
        Species& s = w.species_data[index];
        for (uint32_t n = 0; n < s.promoted_count; ++n) {
            Promoted& p = s.promoted[n];
            const Instance& in = w.instance_data[HandlePool::index(p.instance)];
            const ages_transform& x = in.transform;
            const ages_vec3 wind = add(global, source_wind(w, x.pos, false, nullptr, nullptr));
            const float k = w.host.space().meters_per_unit / largest_scale(x);

            FrameTrack t = {};
            t.env = base_env(w, dt, quat_rotate(quat_conjugate(x.rot), wind), phase_seed(index, in.octant));
            t.params = s.params;
            t.state = p.state;
            t.fade_to = s.cardinal + size_t(in.octant) * s.bone_count;
            t.fade_alpha = p.fade_alpha;
            t.bone_count = s.bone_count;
            t.bone_offset = offset;
            const float radius = instance_radius(w, s, x);
            t.first_force = w.local_forces.size();
            for (uint32_t f = 0; f < w.forces.size(); ++f) {
                const Force& force = w.force_data[w.forces.index_at(f)];
                if (force_reaches(force, x.pos, radius) && !w.local_forces.push(local_force(w, force, x, x.pos)))
                    return false;
            }
            t.force_count = w.local_forces.size() - t.first_force;
            t.first_capsule = w.local_capsules.size();
            for (uint32_t c = 0; c < w.capsules.size(); ++c) {
                const Capsule& capsule = w.capsule_data[w.capsules.index_at(c)];
                if (!capsule_reaches(capsule, x.pos, radius)) continue;
                const ages_quat inverse = quat_conjugate(x.rot);
                sim::LocalCapsule local = {};
                local.a_m = scale(quat_rotate(inverse, sub(capsule.desc.a, x.pos)), k);
                local.b_m = scale(quat_rotate(inverse, sub(capsule.desc.b, x.pos)), k);
                local.radius_m = capsule.desc.radius * k;
                local.strength = capsule.desc.strength;
                local.penetration_falloff = capsule.desc.penetration_falloff;
                if (!w.local_capsules.push(local)) return false;
            }
            t.capsule_count = w.local_capsules.size() - t.first_capsule;
            t.use_volumes = volumes_active ? 1u : 0u;
            t.volume.world = &w;
            t.volume.instance = x;
            t.volume.host_per_metre = 1.0f / k;

            p.bone_offset = offset;
            ages_wind_track row = {};
            row.species.id = w.species.id_at(i);
            row.instance.id = p.instance;
            row.bone_offset = offset;
            row.bone_count = s.bone_count;
            row.flags = (p.is_new ? AGES_WIND_TRACK_NEW : 0u) | (p.fade_alpha > 0.0f ? AGES_WIND_TRACK_FADING : 0u);
            row.octant = in.octant;
            if (!push_track(w, t, row)) return false;
            offset += s.bone_count;
            ++info->promoted_count;
            if (p.fade_alpha > 0.0f) ++info->fading_count;
        }
    }

    // The arrays no longer move, so the pointers into them can be set.
    for (uint32_t i = 0; i < w.frame.size(); ++i) {
        FrameTrack& t = w.frame[i];
        t.env.forces = w.local_forces.data() + t.first_force;
        t.env.force_count = t.force_count;
        t.env.capsules = w.local_capsules.data() + t.first_capsule;
        t.env.capsule_count = t.capsule_count;
        if (t.use_volumes) {
            t.env.volume_velocity = track_volume_velocity;
            t.env.volume_user = &t.volume;
        }
    }
    info->track_count = w.frame.size();
    info->bone_count = offset;
    return true;
}

// ---- worlds ------------------------------------------------------------------

void destroy_world(ages_plugin_ctx* ctx, World* w)
{
    for (uint32_t i = 0; i < w->species.size(); ++i) free_species(ctx, *w, w->species_data[w->species.index_at(i)]);
    for (uint32_t i = 0; i < w->volumes.size(); ++i) w->host.free(w->volume_data[w->volumes.index_at(i)].velocities);
    const Host host = w->host;
    host.destroy(w);
}

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_wind_world_desc* desc, ages_wind_world* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result r = check_desc(desc);
    if (r != AGES_OK) return r;
    if (desc->tuning) {
        const ages_result t = check_desc(desc->tuning);
        if (t != AGES_OK) return t;
    }
    if (ctx->worlds.size() >= AGES_WIND_MAX_WORLDS) return AGES_WIND_ERR_LIMIT;
    const uint32_t max_instances = desc->max_instances && desc->max_instances < AGES_WIND_MAX_INSTANCES
                                       ? desc->max_instances
                                       : AGES_WIND_MAX_INSTANCES;
    const uint32_t max_species =
        desc->max_species && desc->max_species < AGES_WIND_MAX_SPECIES ? desc->max_species : AGES_WIND_MAX_SPECIES;
    World* w = ctx->host.create<World>(ctx->host, max_instances, max_species);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = add_record(ctx->worlds, ctx->world_data);
    if (id == AGES_NULL_ID) {
        ctx->host.destroy(w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (desc->tuning)
        w->tuning = *desc->tuning;
    else
        sim::default_tuning(&w->tuning);
    sim::default_wind(ctx->host.space(), &w->wind);
    w->speed_mps = w->wind.speed_mps;
    w->amplitude = w->wind.amplitude;
    ctx->world_data[HandlePool::index(id)] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_wind_world world)
{
    AGES_WIND_WORLD(w);
    destroy_world(ctx, w);
    ctx->world_data[HandlePool::index(world.id)] = nullptr;
    ctx->worlds.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL set_tuning(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_tuning* tuning)
{
    AGES_WIND_WORLD(w);
    const ages_result r = check_desc(tuning);
    if (r != AGES_OK) return r;
    if (!all_finite(&tuning->trunk,
                    offsetof(ages_wind_tuning, noise_seed) - offsetof(ages_wind_tuning, trunk)))
        return AGES_ERR_INVALID_ARG;
    w->tuning = *tuning;
    w->tuning.size = sizeof(ages_wind_tuning);
    for (uint32_t i = 0; i < w->species.size(); ++i)
        resolve_species(ctx, *w, w->species_data[w->species.index_at(i)]);
    return AGES_OK;
}

ages_result AGES_CALL get_tuning(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_tuning* out)
{
    AGES_WIND_WORLD(w);
    const ages_result r = check_desc(out);
    if (r != AGES_OK) return r;
    *out = w->tuning;
    return AGES_OK;
}

ages_result AGES_CALL set_wind(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_params* wind)
{
    AGES_WIND_WORLD(w);
    const ages_result r = check_desc(wind);
    if (r != AGES_OK) return r;
    if (!all_finite(&wind->direction, sizeof(ages_wind_params) - offsetof(ages_wind_params, direction)) ||
        !(length_sq(wind->direction) > 1e-12f) || wind->speed_mps < 0.0f)
        return AGES_ERR_INVALID_ARG;
    w->wind = *wind;
    w->wind.size = sizeof(ages_wind_params);
    w->wind.direction = normalize(wind->direction);
    return AGES_OK;
}

ages_result AGES_CALL get_wind(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_params* out)
{
    AGES_WIND_WORLD(w);
    const ages_result r = check_desc(out);
    if (r != AGES_OK) return r;
    *out = w->wind;
    return AGES_OK;
}

// ---- sources, forces, capsules ----------------------------------------------

ages_result prepare(const ages_wind_source_desc* desc)
{
    const ages_result r = check_desc(desc);
    if (r != AGES_OK) return r;
    if (desc->type > AGES_WIND_SOURCE_POINT ||
        !all_finite(&desc->position, offsetof(ages_wind_source_desc, _pad0) - offsetof(ages_wind_source_desc, position)))
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

ages_result prepare(const ages_wind_force_desc* desc)
{
    const ages_result r = check_desc(desc);
    if (r != AGES_OK) return r;
    if (desc->basis > AGES_WIND_FORCE_CONE ||
        !all_finite(&desc->origin,
                    offsetof(ages_wind_force_desc, history_samples) - offsetof(ages_wind_force_desc, origin)) ||
        desc->radius < 0.0f || desc->half_height < 0.0f)
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

ages_result prepare(const ages_wind_capsule_desc* desc)
{
    const ages_result r = check_desc(desc);
    if (r != AGES_OK) return r;
    if (!all_finite(&desc->a, offsetof(ages_wind_capsule_desc, enabled) - offsetof(ages_wind_capsule_desc, a)) ||
        desc->radius < 0.0f)
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

ages_result AGES_CALL source_create(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_source_desc* desc,
                                    ages_wind_source* out)
{
    AGES_WIND_WORLD(w);
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    if (w->sources.size() >= AGES_WIND_MAX_SOURCES) return AGES_WIND_ERR_LIMIT;
    const uint64_t id = add_record(w->sources, w->source_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    w->source_data[HandlePool::index(id)].desc = *desc;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL source_update(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_source source,
                                    const ages_wind_source_desc* desc)
{
    AGES_WIND_WORLD(w);
    if (!w->sources.valid(source.id)) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    w->source_data[HandlePool::index(source.id)].desc = *desc;
    return AGES_OK;
}

ages_result AGES_CALL source_destroy(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_source source)
{
    AGES_WIND_WORLD(w);
    return w->sources.free(source.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

void store_force(World& w, uint64_t id, const ages_wind_force_desc& desc)
{
    Force& f = w.force_data[HandlePool::index(id)];
    f.desc = desc;
    f.desc.size = sizeof(ages_wind_force_desc);
    f.desc.direction = normalize(desc.direction, w.host.space().forward);
}

ages_result AGES_CALL force_create(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_force_desc* desc,
                                   ages_wind_force* out)
{
    AGES_WIND_WORLD(w);
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    if (w->forces.size() >= AGES_WIND_MAX_FORCES) return AGES_WIND_ERR_LIMIT;
    const uint64_t id = add_record(w->forces, w->force_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    store_force(*w, id, *desc);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL force_update(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_force force,
                                   const ages_wind_force_desc* desc)
{
    AGES_WIND_WORLD(w);
    if (!w->forces.valid(force.id)) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    store_force(*w, force.id, *desc);
    return AGES_OK;
}

ages_result AGES_CALL force_destroy(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_force force)
{
    AGES_WIND_WORLD(w);
    return w->forces.free(force.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL force_emit_event(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_force force,
                                       const ages_wind_event_desc* event)
{
    AGES_WIND_WORLD(w);
    if (!w->forces.valid(force.id)) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = check_desc(event);
    if (r != AGES_OK) return r;
    if (event->type > AGES_WIND_EVENT_BURST ||
        !all_finite(&event->pressure_pa,
                    offsetof(ages_wind_event_desc, _pad0) - offsetof(ages_wind_event_desc, pressure_pa)))
        return AGES_ERR_INVALID_ARG;
    Force& f = w->force_data[HandlePool::index(force.id)];
    if (f.event_count == AGES_WIND_MAX_EVENTS_PER_FORCE) {  // drop the oldest
        for (uint32_t i = 1; i < f.event_count; ++i) {
            f.events[i - 1] = f.events[i];
            f.event_start_s[i - 1] = f.event_start_s[i];
            f.event_origin[i - 1] = f.event_origin[i];
        }
        --f.event_count;
    }
    f.events[f.event_count] = *event;
    f.event_start_s[f.event_count] = w->time_s;
    f.event_origin[f.event_count] = f.desc.origin;
    ++f.event_count;
    return AGES_OK;
}

ages_result AGES_CALL capsule_create(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_capsule_desc* desc,
                                     ages_wind_capsule* out)
{
    AGES_WIND_WORLD(w);
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    if (w->capsules.size() >= AGES_WIND_MAX_CAPSULES) return AGES_WIND_ERR_LIMIT;
    const uint64_t id = add_record(w->capsules, w->capsule_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    w->capsule_data[HandlePool::index(id)].desc = *desc;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL capsule_update(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_capsule capsule,
                                     const ages_wind_capsule_desc* desc)
{
    AGES_WIND_WORLD(w);
    if (!w->capsules.valid(capsule.id)) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    w->capsule_data[HandlePool::index(capsule.id)].desc = *desc;
    return AGES_OK;
}

ages_result AGES_CALL capsule_destroy(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_capsule capsule)
{
    AGES_WIND_WORLD(w);
    return w->capsules.free(capsule.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

// ---- velocity volumes --------------------------------------------------------

ages_result prepare(const ages_wind_volume_desc* desc)
{
    const ages_result r = check_desc(desc);
    if (r != AGES_OK) return r;
    if (!desc->dim_x || !desc->dim_y || !desc->dim_z || desc->dim_x > AGES_WIND_MAX_VOLUME_DIM ||
        desc->dim_y > AGES_WIND_MAX_VOLUME_DIM || desc->dim_z > AGES_WIND_MAX_VOLUME_DIM ||
        !transform_ok(desc->uvw_to_world) || !finite(desc->velocity_to_mps))
        return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

void store_volume_desc(Volume& v, const ages_wind_volume_desc& desc)
{
    v.desc = desc;
    v.desc.size = sizeof(ages_wind_volume_desc);
    v.desc.uvw_to_world.rot = quat_normalize(desc.uvw_to_world.rot);
}

ages_result AGES_CALL volume_create(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_volume_desc* desc,
                                    ages_wind_volume* out)
{
    AGES_WIND_WORLD(w);
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    if (w->volumes.size() >= AGES_WIND_MAX_VOLUMES) return AGES_WIND_ERR_LIMIT;
    const uint64_t id = add_record(w->volumes, w->volume_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    store_volume_desc(w->volume_data[HandlePool::index(id)], *desc);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL volume_set(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_volume volume,
                                 const ages_wind_volume_desc* desc, const ages_vec3* velocities, uint64_t count)
{
    AGES_WIND_WORLD(w);
    if (w->frame_open) return AGES_ERR_STATE;
    if (!w->volumes.valid(volume.id)) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = prepare(desc);
    if (r != AGES_OK) return r;
    if (!velocities || count != uint64_t(desc->dim_x) * desc->dim_y * desc->dim_z) return AGES_ERR_INVALID_ARG;
    Volume& v = w->volume_data[HandlePool::index(volume.id)];
    if (v.count != count) {
        ages_vec3* grid = w->host.alloc<ages_vec3>(count, AGES_MEM_STATE);
        if (!grid) return AGES_ERR_OUT_OF_MEMORY;
        w->host.free(v.velocities);
        v.velocities = grid;
        v.count = static_cast<uint32_t>(count);
    }
    store_volume_desc(v, *desc);
    float peak_sq = 0.0f;
    for (uint32_t i = 0; i < v.count; ++i) {
        v.velocities[i] = finite3(velocities[i]) ? velocities[i] : v3(0.0f, 0.0f, 0.0f);
        peak_sq = fmax2(peak_sq, length_sq(v.velocities[i]));
    }
    v.max_speed_mps = sqrt(peak_sq) * fabsf_(desc->velocity_to_mps);
    return AGES_OK;
}

ages_result AGES_CALL volume_destroy(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_volume volume)
{
    AGES_WIND_WORLD(w);
    if (w->frame_open) return AGES_ERR_STATE;
    if (!w->volumes.valid(volume.id)) return AGES_ERR_INVALID_HANDLE;
    Volume& v = w->volume_data[HandlePool::index(volume.id)];
    w->host.free(v.velocities);
    v.velocities = nullptr;
    v.count = 0;
    w->volumes.free(volume.id);
    return AGES_OK;
}

// ---- species and instances ----------------------------------------------------
// Creating and destroying them is refused between update_begin and update_end:
// the open frame points into their arrays.

ages_result AGES_CALL species_create(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_species_desc* desc,
                                     ages_wind_species* out)
{
    AGES_WIND_WORLD(w);
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (w->frame_open) return AGES_ERR_STATE;
    const ages_result r = check_desc(desc);
    if (r != AGES_OK) return r;
    Asset* asset = find_asset(ctx, desc->asset_id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    if (desc->group_count != 0u && (desc->group_count != asset->header.group_count || !desc->groups ||
                                    !groups_ok(desc->groups, desc->group_count)))
        return AGES_ERR_INVALID_ARG;
    if (w->species.size() >= w->max_species) return AGES_WIND_ERR_LIMIT;

    Species s = {};
    s.asset_id = desc->asset_id;
    s.bone_count = asset->header.bone_count;
    s.bounds_radius_m = asset->header.bounds_radius_m;
    s.max_active = desc->max_active_tracks ? desc->max_active_tracks : AGES_WIND_DEFAULT_ACTIVE_TRACKS;
    if (s.max_active > AGES_WIND_MAX_TRACKS_PER_SPECIES) s.max_active = AGES_WIND_MAX_TRACKS_PER_SPECIES;
    s.group_count = desc->group_count;
    if (s.group_count) memcpy(s.groups, desc->groups, s.group_count * sizeof(ages_wind_group));
    s.cardinal_offset = kNoOffset;
    s.params = w->host.alloc<sim::BoneParams>(s.bone_count, AGES_MEM_STATE);
    s.cardinal = w->host.alloc<sim::BoneState>(uint64_t(AGES_WIND_OCTANTS) * s.bone_count, AGES_MEM_STATE);
    s.promoted = w->host.alloc<Promoted>(s.max_active, AGES_MEM_STATE);
    const uint64_t id = s.params && s.cardinal && s.promoted ? add_record(w->species, w->species_data) : AGES_NULL_ID;
    if (id == AGES_NULL_ID) {
        w->host.free(s.promoted);
        w->host.free(s.cardinal);
        w->host.free(s.params);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    sim::reset_state(s.cardinal, AGES_WIND_OCTANTS * s.bone_count);
    sim::resolve_skeleton(asset->header, asset->bones, w->tuning, s.group_count ? s.groups : nullptr, w->host.space(),
                          s.params);
    w->species_data[HandlePool::index(id)] = s;
    ++asset->users;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL species_set_groups(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_species species,
                                         const ages_wind_group* groups, uint32_t group_count)
{
    AGES_WIND_WORLD(w);
    Species* s = get_species(*w, species.id);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    const Asset* asset = find_asset(ctx, s->asset_id);
    if (!asset) return AGES_ERR_INTERNAL;
    if (group_count != 0u && (group_count != asset->header.group_count || !groups || !groups_ok(groups, group_count)))
        return AGES_ERR_INVALID_ARG;
    s->group_count = group_count;
    if (group_count) memcpy(s->groups, groups, group_count * sizeof(ages_wind_group));
    resolve_species(ctx, *w, *s);
    return AGES_OK;
}

ages_result AGES_CALL species_destroy(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_species species)
{
    AGES_WIND_WORLD(w);
    if (w->frame_open) return AGES_ERR_STATE;
    Species* s = get_species(*w, species.id);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    free_species(ctx, *w, *s);
    for (uint32_t i = 0; i < w->instances.slot_count(); ++i) {
        const uint64_t id = w->instances.id_of_index(i);
        if (id != AGES_NULL_ID && w->instance_data[i].species == species.id) w->instances.free(id);
    }
    w->species.free(species.id);
    return AGES_OK;
}

void place_instance(const World& w, Instance& in, const ages_transform& t)
{
    in.transform = t;
    in.transform.rot = quat_normalize(t.rot);
    in.transform._pad0 = 0.0f;  // saved state must not carry host garbage
    in.transform._pad1 = 0.0f;
    in.octant = octant_of(w.host.space(), in.transform.rot);
}

ages_result AGES_CALL instances_create(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_species species,
                                       const ages_transform* transforms, uint32_t count, ages_wind_instance* out)
{
    AGES_WIND_WORLD(w);
    if (w->frame_open) return AGES_ERR_STATE;
    Species* s = get_species(*w, species.id);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (count && (!transforms || !out)) return AGES_ERR_INVALID_ARG;
    if (count > w->max_instances - w->instances.size()) return AGES_WIND_ERR_LIMIT;
    for (uint32_t i = 0; i < count; ++i)
        if (!transform_ok(transforms[i])) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t id = add_record(w->instances, w->instance_data);
        if (id == AGES_NULL_ID) {
            while (i > 0) w->instances.free(out[--i].id);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        Instance& in = w->instance_data[HandlePool::index(id)];
        in.species = species.id;
        in.promoted = -1;
        place_instance(*w, in, transforms[i]);
        out[i].id = id;
    }
    s->instance_count += count;
    return AGES_OK;
}

ages_result AGES_CALL instances_update(ages_plugin_ctx* ctx, ages_wind_world world,
                                       const ages_wind_instance* instances, const ages_transform* transforms,
                                       uint32_t count)
{
    AGES_WIND_WORLD(w);
    if (count && (!instances || !transforms)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_result r = AGES_OK;
        if (!w->instances.valid(instances[i].id))
            r = AGES_ERR_INVALID_HANDLE;
        else if (!transform_ok(transforms[i]))
            r = AGES_ERR_INVALID_ARG;
        else
            place_instance(*w, w->instance_data[HandlePool::index(instances[i].id)], transforms[i]);
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL instances_destroy(ages_plugin_ctx* ctx, ages_wind_world world,
                                        const ages_wind_instance* instances, uint32_t count)
{
    AGES_WIND_WORLD(w);
    if (w->frame_open) return AGES_ERR_STATE;
    if (count && !instances) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (!w->instances.valid(instances[i].id)) {
            if (first == AGES_OK) first = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        const Instance& in = w->instance_data[HandlePool::index(instances[i].id)];
        Species& s = w->species_data[HandlePool::index(in.species)];
        if (in.promoted >= 0) release_promoted(*w, s, static_cast<uint32_t>(in.promoted));
        --s.instance_count;
        w->instances.free(instances[i].id);
    }
    return first;
}

// ---- frame ---------------------------------------------------------------------

float approach(float value, float target, float step)
{
    return value < target ? fmin2(value + step, target) : fmax2(value - step, target);
}

ages_result AGES_CALL update_begin(ages_plugin_ctx* ctx, ages_wind_world world, float dt, ages_wind_update_info* out)
{
    AGES_WIND_WORLD(w);
    const ages_result r = check_desc(out);
    if (r != AGES_OK) return r;
    if (w->frame_open) return AGES_ERR_STATE;
    dt = dt > 0.0f ? fmin2(dt, kMaxDt) : 0.0f;  // also rejects NaN

    w->time_s += static_cast<double>(dt);
    w->speed_mps = approach(w->speed_mps, w->wind.speed_mps, w->tuning.speed_rate_mps2 * dt);
    w->amplitude = approach(w->amplitude, w->wind.amplitude, w->tuning.amplitude_rate_per_s * dt);
    sim::shed_bank_advance(&w->bank, w->wind.min_flutter_hz, w->wind.max_flutter_hz, dt);
    expire_events(*w);

    ages_wind_update_info info = {};
    info.size = sizeof(info);
    info.version = AGES_WIND_STRUCT_VERSION;
    info.time_s = w->time_s;
    update_tracks(*w, dt, &info.dropped_promotions);
    if (!build_frame(*w, dt, &info)) {
        w->frame.clear();
        w->table.clear();
        return AGES_ERR_OUT_OF_MEMORY;
    }
    w->info = info;
    w->frame_open = true;
    *out = info;
    return AGES_OK;
}

ages_result AGES_CALL simulate(ages_plugin_ctx* ctx, ages_wind_world world, uint32_t first, uint32_t count,
                               const ages_view* bones)
{
    AGES_WIND_WORLD(w);
    if (!w->frame_open) return AGES_ERR_STATE;
    if (first > w->frame.size() || count > w->frame.size() - first) return AGES_ERR_INVALID_ARG;
    if (!count) return AGES_OK;
    if (!bones || !bones->data || bones->stride != sizeof(ages_wind_bone_xform) ||
        (reinterpret_cast<uintptr_t>(bones->data) & 3u) != 0u)
        return AGES_ERR_INVALID_ARG;
    if (bones->count < w->info.bone_count) return AGES_ERR_BUFFER_TOO_SMALL;
    ages_wind_bone_xform* out = static_cast<ages_wind_bone_xform*>(bones->data);
    for (uint32_t i = first; i < first + count; ++i) {
        const FrameTrack& t = w->frame[i];
        sim::step_track(t.params, t.bone_count, t.env, w->bank, t.state, t.fade_to, t.fade_alpha,
                        w->tuning.demote_fade_stagger, out + t.bone_offset);
    }
    return AGES_OK;
}

ages_result AGES_CALL update_end(ages_plugin_ctx* ctx, ages_wind_world world)
{
    AGES_WIND_WORLD(w);
    if (!w->frame_open) return AGES_ERR_STATE;
    w->frame_open = false;
    for (uint32_t i = 0; i < w->species.size(); ++i) {
        Species& s = w->species_data[w->species.index_at(i)];
        s.cardinal_new = 0u;
        for (uint32_t n = 0; n < s.promoted_count; ++n) s.promoted[n].is_new = 0u;
    }
    return AGES_OK;
}

ages_result AGES_CALL tracks(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_track* out, uint32_t capacity,
                             uint32_t* out_count)
{
    AGES_WIND_WORLD(w);
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = w->table.size();
    if (capacity < w->table.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    if (w->table.size()) memcpy(out, w->table.data(), size_t(w->table.size()) * sizeof(ages_wind_track));
    return AGES_OK;
}

ages_result AGES_CALL instance_bone_offsets(ages_plugin_ctx* ctx, ages_wind_world world,
                                            const ages_wind_instance* instances, uint32_t* out_offsets, uint32_t count)
{
    AGES_WIND_WORLD(w);
    if (count && (!instances || !out_offsets)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        out_offsets[i] = kNoOffset;
        if (!w->instances.valid(instances[i].id)) continue;
        const Instance& in = w->instance_data[HandlePool::index(instances[i].id)];
        const Species& s = w->species_data[HandlePool::index(in.species)];
        if (in.promoted >= 0)
            out_offsets[i] = s.promoted[in.promoted].bone_offset;
        else if (s.cardinal_live && s.cardinal_offset != kNoOffset)
            out_offsets[i] = s.cardinal_offset + in.octant * s.bone_count;
    }
    return AGES_OK;
}

ages_result AGES_CALL sample(ages_plugin_ctx* ctx, ages_wind_world world, const ages_vec3* positions,
                             ages_wind_sample* out, uint32_t count)
{
    AGES_WIND_WORLD(w);
    if (count && (!positions || !out)) return AGES_ERR_INVALID_ARG;
    ages_transform identity = {};
    identity.rot = quat_identity();
    identity.scale = v3(1.0f, 1.0f, 1.0f);
    for (uint32_t i = 0; i < count; ++i) {
        const ages_vec3 p = positions[i];
        ages_wind_sample s = {};
        s.amplitude = w->amplitude;
        ages_vec3 v = add(global_wind(*w), source_wind(*w, p, false, &s.min_gust, &s.max_gust));
        const ages_vec3 p_m = scale(p, w->host.space().meters_per_unit);
        for (uint32_t f = 0; f < w->forces.size(); ++f) {
            const Force& force = w->force_data[w->forces.index_at(f)];
            if (force_reaches(force, p, 0.0f))
                v = add(v, sim::force_velocity(local_force(*w, force, identity, p), p_m));
        }
        s.velocity_mps = add(v, volume_wind(*w, p));
        out[i] = s;
    }
    return AGES_OK;
}

}  // namespace

void destroy_all_worlds(ages_plugin_ctx* ctx)
{
    for (uint32_t i = ctx->worlds.size(); i > 0; --i) {
        const uint64_t id = ctx->worlds.id_at(i - 1);
        World* w = ctx->world_data[HandlePool::index(id)];
        if (w) destroy_world(ctx, w);
        ctx->world_data[HandlePool::index(id)] = nullptr;
        ctx->worlds.free(id);
    }
}

void fill_world_api(ages_wind_api* api)
{
    api->world_create = world_create;
    api->world_destroy = world_destroy;
    api->set_tuning = set_tuning;
    api->get_tuning = get_tuning;
    api->set_wind = set_wind;
    api->get_wind = get_wind;
    api->source_create = source_create;
    api->source_update = source_update;
    api->source_destroy = source_destroy;
    api->force_create = force_create;
    api->force_update = force_update;
    api->force_destroy = force_destroy;
    api->force_emit_event = force_emit_event;
    api->capsule_create = capsule_create;
    api->capsule_update = capsule_update;
    api->capsule_destroy = capsule_destroy;
    api->volume_create = volume_create;
    api->volume_set = volume_set;
    api->volume_destroy = volume_destroy;
    api->species_create = species_create;
    api->species_set_groups = species_set_groups;
    api->species_destroy = species_destroy;
    api->instances_create = instances_create;
    api->instances_update = instances_update;
    api->instances_destroy = instances_destroy;
    api->update_begin = update_begin;
    api->simulate = simulate;
    api->update_end = update_end;
    api->tracks = tracks;
    api->instance_bone_offsets = instance_bone_offsets;
    api->sample = sample;
}

}  // namespace wind
}  // namespace ages
