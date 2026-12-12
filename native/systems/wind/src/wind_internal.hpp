// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Library state of the "wind" system, shared by the plugin, the world code and
// the state code. Track A internal.
#ifndef AGES_WIND_INTERNAL_HPP
#define AGES_WIND_INTERNAL_HPP

#include <string.h>

#include "ages/core/handle_pool.hpp"
#include "ages/epic/ages_wind_sim.hpp"
#include "wind_math.hpp"

namespace ages {
namespace wind {

inline bool finite(float x) { return fabsf_(x) <= 3.402823466e38f; }  // false for NaN
inline bool finite3(ages_vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }

// Every 32-bit float in [data, data + bytes) is finite.
inline bool all_finite(const void* data, size_t bytes)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i + sizeof(float) <= bytes; i += sizeof(float)) {
        float f;
        memcpy(&f, p + i, sizeof(f));
        if (!finite(f)) return false;
    }
    return true;
}

struct Asset {
    uint64_t id;
    AssetHeader header;
    AssetBone* bones;   // header.bone_count, owned
    uint32_t users;     // species using it
};

struct Source {
    ages_wind_source_desc desc;
};

struct Force {
    ages_wind_force_desc desc;
    uint32_t event_count;
    uint32_t _pad0;
    ages_wind_event_desc events[AGES_WIND_MAX_EVENTS_PER_FORCE];
    double event_start_s[AGES_WIND_MAX_EVENTS_PER_FORCE];
    ages_vec3 event_origin[AGES_WIND_MAX_EVENTS_PER_FORCE];
};

struct Capsule {
    ages_wind_capsule_desc desc;
};

struct Volume {
    ages_wind_volume_desc desc;
    ages_vec3* velocities;  // owned; null until volume_set sends data
    uint32_t count;
    float max_speed_mps;
};

// An instance simulated on its own.
struct Promoted {
    uint64_t instance;
    sim::BoneState* state;  // bone_count, owned
    float inactive_s;       // time since anything last reached the instance
    float fade_alpha;       // > 0 while fading back to the shared track
    uint32_t is_new;
    uint32_t bone_offset;
};

struct Species {
    uint64_t asset_id;
    uint32_t bone_count;
    uint32_t max_active;
    uint32_t group_count;
    uint32_t instance_count;
    ages_wind_group groups[AGES_WIND_MAX_GROUPS];
    float bounds_radius_m;
    sim::BoneParams* params;     // bone_count, owned
    sim::BoneState* cardinal;    // AGES_WIND_OCTANTS * bone_count, owned
    Promoted* promoted;          // max_active, owned
    uint32_t promoted_count;
    uint32_t cardinal_offset;
    uint32_t cardinal_live;      // the shared tracks hold the last frame's state
    uint32_t cardinal_new;       // they started this frame
};

struct Instance {
    uint64_t species;
    ages_transform transform;
    int32_t promoted;  // index into Species::promoted, or -1
    uint32_t octant;
};

struct World;

// What a velocity-volume lookup needs to go from instance space to the world.
struct VolumeUser {
    const World* world;
    ages_transform instance;
    float host_per_metre;  // includes the instance scale
};

// One track of the open frame.
struct FrameTrack {
    sim::TrackEnv env;
    const sim::BoneParams* params;
    sim::BoneState* state;
    const sim::BoneState* fade_to;
    float fade_alpha;
    uint32_t bone_count;
    uint32_t bone_offset;
    uint32_t first_force, force_count;
    uint32_t first_capsule, capsule_count;
    uint32_t use_volumes;
    VolumeUser volume;
};

struct World {
    explicit World(Host h, uint32_t max_instances_, uint32_t max_species_)
        : host(h), max_instances(max_instances_), max_species(max_species_)
    {
        sources.init(h, AGES_WIND_MAX_SOURCES);
        forces.init(h, AGES_WIND_MAX_FORCES);
        capsules.init(h, AGES_WIND_MAX_CAPSULES);
        volumes.init(h, AGES_WIND_MAX_VOLUMES);
        species.init(h, max_species_);
        instances.init(h, max_instances_, false);
        source_data.init(h);
        force_data.init(h);
        capsule_data.init(h);
        volume_data.init(h);
        species_data.init(h);
        instance_data.init(h);
        frame.init(h);
        table.init(h);
        local_forces.init(h);
        local_capsules.init(h);
    }

    Host host;
    uint32_t max_instances, max_species;
    ages_wind_tuning tuning = {};
    ages_wind_params wind = {};
    float speed_mps = 0.0f;   // slewed towards wind.speed_mps
    float amplitude = 0.0f;   // slewed towards wind.amplitude
    double time_s = 0.0;
    sim::ShedBank bank = {};

    HandlePool sources, forces, capsules, volumes, species, instances;
    Array<Source> source_data;
    Array<Force> force_data;
    Array<Capsule> capsule_data;
    Array<Volume> volume_data;
    Array<Species> species_data;
    Array<Instance> instance_data;

    // The last frame. `frame_open` is true between update_begin and update_end.
    Array<FrameTrack> frame;
    Array<ages_wind_track> table;
    Array<sim::LocalForce> local_forces;
    Array<sim::LocalCapsule> local_capsules;
    ages_wind_update_info info = {};
    bool frame_open = false;
};

}  // namespace wind
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : host(h)
    {
        worlds.init(h, AGES_WIND_MAX_WORLDS);
        world_data.init(h);
        assets.init(h);
    }
    ages::Host host;
    ages::HandlePool worlds;
    ages::Array<ages::wind::World*> world_data;
    ages::Array<ages::wind::Asset> assets;
};

namespace ages {
namespace wind {

// wind_world.cpp: fills the world entries of the table and frees worlds.
void fill_world_api(ages_wind_api* api);
void destroy_all_worlds(ages_plugin_ctx* ctx);
Asset* find_asset(ages_plugin_ctx* ctx, uint64_t asset_id);

// wind_state.cpp: the plugin's state_save and state_load.
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace wind
}  // namespace ages

#endif
