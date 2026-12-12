// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// State blob: WNDW (worlds), then per world WNDS (sources, forces, capsules,
// volume descriptors), WNDP (species and shared tracks), WNDI (instances) and
// WNDT (promoted tracks). Skeleton assets are not saved: the host registers
// them again before state_load. Velocity grids are not saved: a volume is
// silent until the host sends data again. The blob is untrusted.
#include "wind_internal.hpp"

#include <stddef.h>

#include "ages/core/blob.hpp"

namespace ages {
namespace wind {
namespace {

constexpr uint32_t kChunkWorlds = AGES_FOURCC('W', 'N', 'D', 'W');
constexpr uint32_t kChunkField = AGES_FOURCC('W', 'N', 'D', 'S');
constexpr uint32_t kChunkSpecies = AGES_FOURCC('W', 'N', 'D', 'P');
constexpr uint32_t kChunkInstances = AGES_FOURCC('W', 'N', 'D', 'I');
constexpr uint32_t kChunkTracks = AGES_FOURCC('W', 'N', 'D', 'T');
constexpr uint32_t kChunkVersion = 1u;

static_assert(sizeof(sim::BoneState) == 88, "no padding in saved bone state");
static_assert(sizeof(sim::ShedBank) == 264, "no padding in the saved bank");
static_assert(sizeof(ages_transform) == 48, "rot, pos, pad, scale, pad");

ages_result corrupt() { return AGES_ERR_CORRUPT_DATA; }

#define GET(x)                                        \
    do {                                              \
        if (r.get(&(x)) != AGES_OK) return corrupt(); \
    } while (0)

void save_world(BlobWriter& out, World& w)
{
    out.begin_chunk(kChunkField, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.sources.save(out);
    for (uint32_t i = 0; i < w.sources.size(); ++i) out.put(w.source_data[w.sources.index_at(i)].desc);
    w.forces.save(out);
    for (uint32_t i = 0; i < w.forces.size(); ++i) {
        const Force& f = w.force_data[w.forces.index_at(i)];
        out.put(f.desc);
        out.put(f.event_count);
        for (uint32_t e = 0; e < f.event_count; ++e) {
            out.put(f.events[e]);
            out.put(f.event_start_s[e]);
            out.put(f.event_origin[e]);
        }
    }
    w.capsules.save(out);
    for (uint32_t i = 0; i < w.capsules.size(); ++i) out.put(w.capsule_data[w.capsules.index_at(i)].desc);
    w.volumes.save(out);
    for (uint32_t i = 0; i < w.volumes.size(); ++i) out.put(w.volume_data[w.volumes.index_at(i)].desc);
    out.end_chunk();

    out.begin_chunk(kChunkSpecies, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.species.save(out);
    for (uint32_t i = 0; i < w.species.size(); ++i) {
        const Species& s = w.species_data[w.species.index_at(i)];
        out.put(s.asset_id);
        out.put(s.bone_count);
        out.put(s.max_active);
        out.put(s.group_count);
        out.put(s.instance_count);
        out.put(s.cardinal_offset);
        out.put(s.cardinal_live);
        out.put(s.cardinal_new);
        for (uint32_t g = 0; g < s.group_count; ++g) out.put(s.groups[g]);
        out.write(s.cardinal, uint64_t(AGES_WIND_OCTANTS) * s.bone_count * sizeof(sim::BoneState));
    }
    out.end_chunk();

    out.begin_chunk(kChunkInstances, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.instances.save(out);
    for (uint32_t i = 0; i < w.instances.slot_count(); ++i) {
        if (w.instances.id_of_index(i) == AGES_NULL_ID) continue;
        const Instance& in = w.instance_data[i];
        out.put(in.species);
        out.put(in.transform);
        out.put(in.octant);
    }
    out.end_chunk();

    out.begin_chunk(kChunkTracks, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < w.species.size(); ++i) {
        const Species& s = w.species_data[w.species.index_at(i)];
        out.put(s.promoted_count);
        for (uint32_t t = 0; t < s.promoted_count; ++t) {
            const Promoted& p = s.promoted[t];
            out.put(p.instance);
            out.put(p.inactive_s);
            out.put(p.fade_alpha);
            out.put(p.is_new);
            out.put(p.bone_offset);
            out.write(p.state, uint64_t(s.bone_count) * sizeof(sim::BoneState));
        }
    }
    out.end_chunk();
}

ages_result open_chunk(BlobReader& r, uint32_t tag)
{
    ages_state_chunk chunk;
    if (!r.next_chunk(&chunk) || chunk.tag != tag) return corrupt();
    return chunk.version == kChunkVersion ? AGES_OK : AGES_ERR_VERSION;
}

// Reads one POD record whose floats must all be finite.
template <class T>
ages_result get_floats(BlobReader& r, T* value, size_t float_offset)
{
    if (r.get(value) != AGES_OK) return corrupt();
    return all_finite(reinterpret_cast<const uint8_t*>(value) + float_offset, sizeof(T) - float_offset) ? AGES_OK
                                                                                                        : corrupt();
}

// A record behind every slot of a loaded pool. On failure the pool is emptied,
// so that destroying the world does not look for records that are not there.
template <class T>
bool size_records(HandlePool& pool, Array<T>& data)
{
    if (data.resize(pool.slot_count())) return true;
    pool.clear();
    return false;
}

ages_result load_field(BlobReader& r, World& w)
{
    ages_result result = open_chunk(r, kChunkField);
    if (result != AGES_OK) return result;
    if ((result = w.sources.load(r)) != AGES_OK) return result;
    if (!size_records(w.sources, w.source_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.sources.size(); ++i) {
        ages_wind_source_desc& d = w.source_data[w.sources.index_at(i)].desc;
        GET(d);
        if (d.size != sizeof(d) || d.type > AGES_WIND_SOURCE_POINT || !finite3(d.position) || !finite3(d.direction) ||
            !finite(d.strength) || !finite(d.speed_mps) || !finite(d.radius))
            return corrupt();
    }
    if ((result = w.forces.load(r)) != AGES_OK) return result;
    if (!size_records(w.forces, w.force_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.forces.size(); ++i) {
        Force& f = w.force_data[w.forces.index_at(i)];
        GET(f.desc);
        GET(f.event_count);
        if (f.desc.size != sizeof(f.desc) || f.desc.basis > AGES_WIND_FORCE_CONE || !finite3(f.desc.origin) ||
            !finite3(f.desc.direction) || !finite(f.desc.pressure_pa) || !finite(f.desc.radius) ||
            f.event_count > AGES_WIND_MAX_EVENTS_PER_FORCE)
            return corrupt();
        for (uint32_t e = 0; e < f.event_count; ++e) {
            GET(f.events[e]);
            GET(f.event_start_s[e]);
            GET(f.event_origin[e]);
            if (f.events[e].type > AGES_WIND_EVENT_BURST || !finite(f.events[e].pressure_pa) ||
                !finite3(f.event_origin[e]) || !(f.event_start_s[e] >= 0.0 && f.event_start_s[e] <= w.time_s))
                return corrupt();
        }
    }
    if ((result = w.capsules.load(r)) != AGES_OK) return result;
    if (!size_records(w.capsules, w.capsule_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.capsules.size(); ++i) {
        ages_wind_capsule_desc& d = w.capsule_data[w.capsules.index_at(i)].desc;
        GET(d);
        if (d.size != sizeof(d) || !finite3(d.a) || !finite3(d.b) || !finite(d.radius) || !finite(d.strength))
            return corrupt();
    }
    if ((result = w.volumes.load(r)) != AGES_OK) return result;
    if (!size_records(w.volumes, w.volume_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.volumes.size(); ++i) {
        ages_wind_volume_desc& d = w.volume_data[w.volumes.index_at(i)].desc;
        GET(d);
        if (d.size != sizeof(d) || !d.dim_x || !d.dim_y || !d.dim_z || d.dim_x > AGES_WIND_MAX_VOLUME_DIM ||
            d.dim_y > AGES_WIND_MAX_VOLUME_DIM || d.dim_z > AGES_WIND_MAX_VOLUME_DIM || !finite(d.velocity_to_mps))
            return corrupt();
    }
    return AGES_OK;
}

ages_result load_states(BlobReader& r, sim::BoneState* states, uint64_t count)
{
    if (r.read(states, count * sizeof(sim::BoneState)) != AGES_OK) return corrupt();
    return all_finite(states, size_t(count * sizeof(sim::BoneState))) ? AGES_OK : corrupt();
}

ages_result load_species(ages_plugin_ctx* ctx, BlobReader& r, World& w)
{
    ages_result result = open_chunk(r, kChunkSpecies);
    if (result != AGES_OK) return result;
    if ((result = w.species.load(r)) != AGES_OK) return result;
    if (!size_records(w.species, w.species_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.species.size(); ++i) {
        Species s = {};
        GET(s.asset_id);
        GET(s.bone_count);
        GET(s.max_active);
        GET(s.group_count);
        GET(s.instance_count);
        GET(s.cardinal_offset);
        GET(s.cardinal_live);
        GET(s.cardinal_new);
        Asset* asset = find_asset(ctx, s.asset_id);
        if (!asset) return AGES_ERR_NOT_FOUND;  // the host did not register it again
        if (s.bone_count != asset->header.bone_count || !s.max_active ||
            s.max_active > AGES_WIND_MAX_TRACKS_PER_SPECIES ||
            (s.group_count != 0u && s.group_count != asset->header.group_count))
            return corrupt();
        for (uint32_t g = 0; g < s.group_count; ++g)
            if ((result = get_floats(r, &s.groups[g], sizeof(uint32_t))) != AGES_OK) return result;
        s.bounds_radius_m = asset->header.bounds_radius_m;
        s.params = w.host.alloc<sim::BoneParams>(s.bone_count, AGES_MEM_STATE);
        s.cardinal = w.host.alloc<sim::BoneState>(uint64_t(AGES_WIND_OCTANTS) * s.bone_count, AGES_MEM_STATE);
        s.promoted = w.host.alloc<Promoted>(s.max_active, AGES_MEM_STATE);
        if (!s.params || !s.cardinal || !s.promoted) {
            w.host.free(s.promoted);
            w.host.free(s.cardinal);
            w.host.free(s.params);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        // Stored before the rest is read, so destroying the world frees it.
        Species& stored = w.species_data[w.species.index_at(i)];
        stored = s;
        ++asset->users;
        sim::resolve_skeleton(asset->header, asset->bones, w.tuning, s.group_count ? s.groups : nullptr, w.host.space(),
                              s.params);
        result = load_states(r, stored.cardinal, uint64_t(AGES_WIND_OCTANTS) * s.bone_count);
        if (result != AGES_OK) return result;
    }
    return AGES_OK;
}

ages_result load_instances(BlobReader& r, World& w)
{
    ages_result result = open_chunk(r, kChunkInstances);
    if (result != AGES_OK) return result;
    if ((result = w.instances.load(r)) != AGES_OK) return result;
    if (!size_records(w.instances, w.instance_data)) return AGES_ERR_OUT_OF_MEMORY;
    // instance_count is checked against what the instances say.
    uint32_t counted[AGES_WIND_MAX_SPECIES] = {};
    for (uint32_t i = 0; i < w.instances.slot_count(); ++i) {
        if (w.instances.id_of_index(i) == AGES_NULL_ID) continue;
        Instance& in = w.instance_data[i];
        in.promoted = -1;
        GET(in.species);
        GET(in.transform);
        GET(in.octant);
        if (!w.species.valid(in.species) || HandlePool::index(in.species) >= AGES_WIND_MAX_SPECIES ||
            in.octant >= AGES_WIND_OCTANTS || !all_finite(&in.transform, sizeof(in.transform)))
            return corrupt();
        ++counted[HandlePool::index(in.species)];
    }
    for (uint32_t i = 0; i < w.species.size(); ++i) {
        const uint32_t index = w.species.index_at(i);
        if (index >= AGES_WIND_MAX_SPECIES || w.species_data[index].instance_count != counted[index]) return corrupt();
    }
    return AGES_OK;
}

ages_result load_tracks(BlobReader& r, World& w)
{
    ages_result result = open_chunk(r, kChunkTracks);
    if (result != AGES_OK) return result;
    for (uint32_t i = 0; i < w.species.size(); ++i) {
        const uint64_t species_id = w.species.id_at(i);
        Species& s = w.species_data[w.species.index_at(i)];
        uint32_t count = 0;
        GET(count);
        if (count > s.max_active) return corrupt();
        for (uint32_t t = 0; t < count; ++t) {
            Promoted p = {};
            GET(p.instance);
            GET(p.inactive_s);
            GET(p.fade_alpha);
            GET(p.is_new);
            GET(p.bone_offset);
            if (!w.instances.valid(p.instance) || !finite(p.inactive_s) || !finite(p.fade_alpha)) return corrupt();
            Instance& in = w.instance_data[HandlePool::index(p.instance)];
            if (in.species != species_id || in.promoted >= 0) return corrupt();
            p.state = w.host.alloc<sim::BoneState>(s.bone_count, AGES_MEM_STATE);
            if (!p.state) return AGES_ERR_OUT_OF_MEMORY;
            s.promoted[s.promoted_count] = p;
            in.promoted = static_cast<int32_t>(s.promoted_count++);
            if ((result = load_states(r, p.state, s.bone_count)) != AGES_OK) return result;
        }
    }
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_result result = open_chunk(r, kChunkWorlds);
    if (result != AGES_OK) return result;
    if ((result = ctx->worlds.load(r)) != AGES_OK) return result;
    if (!size_records(ctx->worlds, ctx->world_data)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->world_data.size(); ++i) ctx->world_data[i] = nullptr;

    // The world headers are all in the first chunk.
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        uint32_t max_instances = 0, max_species = 0;
        GET(max_instances);
        GET(max_species);
        if (!max_instances || max_instances > AGES_WIND_MAX_INSTANCES || !max_species ||
            max_species > AGES_WIND_MAX_SPECIES)
            return corrupt();
        World* w = ctx->host.create<World>(ctx->host, max_instances, max_species);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        ctx->world_data[ctx->worlds.index_at(i)] = w;
        GET(w->tuning);
        GET(w->wind);
        GET(w->speed_mps);
        GET(w->amplitude);
        GET(w->time_s);
        GET(w->bank);
        if (w->tuning.size != sizeof(w->tuning) || w->wind.size != sizeof(w->wind) || !finite(w->speed_mps) ||
            !finite(w->amplitude) || !(w->time_s >= 0.0 && w->time_s < 1e12) ||
            !all_finite(&w->tuning.trunk, offsetof(ages_wind_tuning, noise_seed) - offsetof(ages_wind_tuning, trunk)) ||
            !all_finite(&w->wind.direction, sizeof(w->wind) - offsetof(ages_wind_params, direction)) ||
            !all_finite(&w->bank, sizeof(w->bank)))
            return corrupt();
    }
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        World& w = *ctx->world_data[ctx->worlds.index_at(i)];
        if ((result = load_field(r, w)) != AGES_OK) return result;
        if ((result = load_species(ctx, r, w)) != AGES_OK) return result;
        if ((result = load_instances(r, w)) != AGES_OK) return result;
        if ((result = load_tracks(r, w)) != AGES_OK) return result;
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter writer(ctx->host, "wind", AGES_WIND_STATE_SCHEMA);
    writer.begin_chunk(kChunkWorlds, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->worlds.save(writer);
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) {
        const World& w = *ctx->world_data[ctx->worlds.index_at(i)];
        if (w.frame_open) return AGES_ERR_STATE;
        writer.put(w.max_instances);
        writer.put(w.max_species);
        writer.put(w.tuning);
        writer.put(w.wind);
        writer.put(w.speed_mps);
        writer.put(w.amplitude);
        writer.put(w.time_s);
        writer.put(w.bank);
    }
    writer.end_chunk();
    for (uint32_t i = 0; i < ctx->worlds.size(); ++i) save_world(writer, *ctx->world_data[ctx->worlds.index_at(i)]);
    return writer.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->worlds.size()) return AGES_ERR_STATE;
    BlobReader reader;
    ages_result result = reader.open(blob, blob_size, "wind");
    if (result != AGES_OK) return result;
    if (reader.schema() != AGES_WIND_STATE_SCHEMA) return AGES_ERR_VERSION;
    result = load_all(ctx, reader);
    if (result != AGES_OK) {
        destroy_all_worlds(ctx);
        ctx->worlds.clear();
    }
    return result;
}

}  // namespace wind
}  // namespace ages
