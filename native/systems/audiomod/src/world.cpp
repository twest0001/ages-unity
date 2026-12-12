// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// World objects, their MAIN calls, value read-back and the AMWD state chunk.
#include "src/world.hpp"

#include "epic/mod/modulation.hpp"
#include "epic/mod/parameters.hpp"

namespace ages {
namespace am {
namespace {

constexpr uint32_t kWorldsChunkVersion = 1;

/* The world and its bank, for calls that need both. */
struct Bound {
    World* world;
    const Bank* bank;
};

ages_result bind(const ages_plugin_ctx* ctx, ages_am_world id, Bound* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    out->world = world_find(ctx, id);
    if (!out->world) return AGES_ERR_INVALID_HANDLE;
    out->bank = bank_find(ctx, out->world->bank_id);
    return out->bank ? AGES_OK : AGES_ERR_INTERNAL;
}

World* world_new(const ages_plugin_ctx* ctx, uint32_t bank_id, uint32_t seed)
{
    World* world = ctx->host.create<World>();
    if (!world) return nullptr;
    world->bank_id = bank_id;
    world->seed = seed;
    world->buses.init(ctx->host);
    world->generators.init(ctx->host);
    world->patches.init(ctx->host);
    world->mixes.init(ctx->host);
    world->zones.init(ctx->host);
    listener_zones_init(world->listener);
    ambience_init(world->ambience, ctx->host, seed);
    return world;
}

template <class T>
const T* find_by_id(const Array<T>& items, uint32_t id)
{
    for (const T& item : items)
        if (item.id == id) return &item;
    return nullptr;
}

}  // namespace

World* world_find(const ages_plugin_ctx* ctx, ages_am_world world)
{
    const Worlds& worlds = *ctx->worlds;
    return worlds.pool.valid(world.id) ? worlds.items[HandlePool::index(world.id)] : nullptr;
}

bool world_prepare(const ages_plugin_ctx* ctx, const Bank& bank, const World& world, WorldArrays& out)
{
    Array<BusState>& buses = out.buses;
    Array<GeneratorRecord>& generators = out.generators;
    Array<PatchState>& patches = out.patches;
    buses.init(ctx->host);
    generators.init(ctx->host);
    patches.init(ctx->host);
    if (!buses.resize(bank.buses.size()) || !generators.resize(bank.generators.size()) ||
        !patches.resize(bank.patches.size()))
        return false;

    for (uint32_t i = 0; i < buses.size(); ++i) {
        const ages_am_bus& src = bank.buses[i];
        const uint32_t old = world_bus_index(world, src.id);
        if (old != kNone) {
            buses[i] = world.buses[old];
        } else {
            const float value = clampf(src.default_value, 0.0f, 1.0f);
            buses[i] = BusState{src.id, __builtin_nanf(""), 1.0f, value};
        }
    }
    for (uint32_t i = 0; i < generators.size(); ++i) {
        const ages_am_generator& src = bank.generators[i];
        GeneratorRecord& record = generators[i];
        const GeneratorRecord* old = find_by_id(world.generators, src.id);
        if (old) {
            record = *old;
        } else {
            record.id = src.id;
            record._pad0 = 0;
            record.analyzer = 0;
            generator_init(record.state, src);
            /* The world's seed decorrelates worlds that share a bank. */
            record.state.rng.seed((uint64_t(world.seed ^ src.seed) << 32) | src.id);
        }
    }
    for (uint32_t i = 0; i < patches.size(); ++i) {
        const ages_am_patch& src = bank.patches[i];
        const PatchState* old = find_by_id(world.patches, src.id);
        patches[i] = old ? *old : PatchState{src.id, bank.parameters[src.parameter].default_value, 0.0f, 0u};
    }
    return true;
}

void world_commit(World& world, WorldArrays& arrays)
{
    world.buses.swap(arrays.buses);
    world.generators.swap(arrays.generators);
    world.patches.swap(arrays.patches);
    for (MixState& mix : world.mixes)
        for (uint32_t i = 0; i < mix.stage_count; ++i)
            mix.stages[i].bus_index = world_bus_index(world, mix.stages[i].bus_id);
}

bool world_sync(const ages_plugin_ctx* ctx, const Bank& bank, World& world)
{
    WorldArrays arrays;
    if (!world_prepare(ctx, bank, world, arrays)) return false;
    world_commit(world, arrays);
    return true;
}

void worlds_clear(ages_plugin_ctx* ctx)
{
    Worlds& worlds = *ctx->worlds;
    for (World*& world : worlds.items) {
        ctx->host.destroy(world);
        world = nullptr;
    }
    worlds.pool.clear();
}

ages_result mixing_init(ages_plugin_ctx* ctx)
{
    ctx->banks = ctx->host.create<Banks>();
    ctx->worlds = ctx->host.create<Worlds>();
    if (!ctx->banks || !ctx->worlds) return AGES_ERR_OUT_OF_MEMORY;
    ctx->worlds->pool.init(ctx->host, AGES_AM_MAX_WORLDS);
    return AGES_OK;
}

void mixing_shutdown(ages_plugin_ctx* ctx)
{
    if (ctx->worlds) {
        worlds_clear(ctx);
        ctx->host.destroy(ctx->worlds);
        ctx->worlds = nullptr;
    }
    if (ctx->banks) {
        for (Bank* bank : ctx->banks->items)
            if (bank) bank_destroy(ctx, bank);
        ctx->host.destroy(ctx->banks);
        ctx->banks = nullptr;
    }
}

ages_result mixing_save(ages_plugin_ctx* ctx, BlobWriter& writer)
{
    const Worlds& worlds = *ctx->worlds;
    writer.begin_chunk(kChunkWorlds, kWorldsChunkVersion, AGES_CHUNK_REQUIRED);
    if (!worlds.pool.save(writer)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < worlds.pool.size(); ++i) {
        const World& world = *worlds.items[worlds.pool.index_at(i)];
        const uint32_t head[6] = {world.bank_id,         world.seed,         world.buses.size(),
                                  world.generators.size(), world.patches.size(), world.mixes.size()};
        writer.write(head, sizeof head);
        writer.write(world.buses.data(), uint64_t(world.buses.size()) * sizeof(BusState));
        writer.write(world.generators.data(), uint64_t(world.generators.size()) * sizeof(GeneratorRecord));
        writer.write(world.patches.data(), uint64_t(world.patches.size()) * sizeof(PatchState));
        for (const MixState& mix : world.mixes)
            writer.write(&mix, kMixHeaderBytes + uint64_t(mix.stage_count) * sizeof(StageState));
        writer.put(world.listener);
        writer.put(world.zones.size());
        for (const ZoneRecord& record : world.zones)
            writer.write(&record, sizeof(ages_am_zone) + uint64_t(record.zone.plane_count) * sizeof(ages_am_plane));
        const AmbienceState& a = world.ambience;
        writer.put(a.rng);
        writer.put(a.next_voice);
        const uint32_t counts[3] = {a.layers.size(), a.voices.size(), a.commands.size()};
        writer.write(counts, sizeof counts);
        writer.write(a.layers.data(), uint64_t(a.layers.size()) * sizeof(LayerState));
        writer.write(a.voices.data(), uint64_t(a.voices.size()) * sizeof(VoiceState));
        writer.write(a.commands.data(), uint64_t(a.commands.size()) * sizeof(ages_am_command));
    }
    writer.end_chunk();
    return writer.ok() ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

namespace {

ages_result load_world(ages_plugin_ctx* ctx, BlobReader& reader, uint32_t slot)
{
    uint32_t head[6];
    ages_result r = reader.read(head, sizeof head);
    if (r < 0) return r;
    if (head[2] > AGES_AM_MAX_BUSES || head[3] > AGES_AM_MAX_GENERATORS || head[4] > AGES_AM_MAX_PATCHES ||
        head[5] > kMaxMixInstances)
        return AGES_ERR_CORRUPT_DATA;
    const Bank* bank = bank_find(ctx, head[0]);
    if (!bank) return AGES_ERR_NOT_FOUND;
    World* world = world_new(ctx, head[0], head[1]);
    if (!world) return AGES_ERR_OUT_OF_MEMORY;
    ctx->worlds->items[slot] = world; /* from here worlds_clear owns it */

    if ((r = reader.read_array(&world->buses, head[2])) < 0) return r;
    if ((r = reader.read_array(&world->generators, head[3])) < 0) return r;
    if ((r = reader.read_array(&world->patches, head[4])) < 0) return r;
    if (!world->mixes.resize(head[5])) return AGES_ERR_OUT_OF_MEMORY;
    for (MixState& mix : world->mixes) {
        if ((r = reader.read(&mix, kMixHeaderBytes)) < 0) return r;
        if (mix.stage_count > AGES_AM_MAX_STAGES_PER_MIX || (mix.status != kMixEnabled && mix.status != kMixStopping))
            return AGES_ERR_CORRUPT_DATA;
        if ((r = reader.read(mix.stages, uint64_t(mix.stage_count) * sizeof(StageState))) < 0) return r;
    }
    uint32_t zone_count = 0;
    if ((r = reader.get(&world->listener)) < 0 || (r = reader.get(&zone_count)) < 0) return r;
    if (zone_count > AGES_AM_MAX_ZONES) return AGES_ERR_CORRUPT_DATA;
    if (!world->zones.resize(zone_count)) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t previous = 0;
    for (ZoneRecord& record : world->zones) {
        if ((r = reader.read(&record.zone, sizeof record.zone)) < 0) return r;
        if (record.zone.plane_count > AGES_AM_MAX_ZONE_PLANES || record.zone.id <= previous ||
            record.zone.shape < AGES_AM_SHAPE_SPHERE || record.zone.shape > AGES_AM_SHAPE_PLANES)
            return AGES_ERR_CORRUPT_DATA;
        previous = record.zone.id;
        record.zone.planes = nullptr;
        if ((r = reader.read(record.planes, uint64_t(record.zone.plane_count) * sizeof(ages_am_plane))) < 0) return r;
    }
    AmbienceState& a = world->ambience;
    uint32_t counts[3];
    if ((r = reader.get(&a.rng)) < 0 || (r = reader.get(&a.next_voice)) < 0 ||
        (r = reader.read(counts, sizeof counts)) < 0)
        return r;
    if (counts[0] > kMaxAmbienceLayers || counts[1] > AGES_AM_MAX_VOICES || counts[2] > kMaxAmbienceCommands)
        return AGES_ERR_CORRUPT_DATA;
    if ((r = reader.read_array(&a.layers, counts[0])) < 0) return r;
    if ((r = reader.read_array(&a.voices, counts[1])) < 0) return r;
    if ((r = reader.read_array(&a.commands, counts[2])) < 0) return r;
    /* world_sync rebuilds every index from ids, so no stored index is trusted. */
    return world_sync(ctx, *bank, *world) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

}  // namespace

ages_result mixing_load_chunk(ages_plugin_ctx* ctx, BlobReader& reader, const ages_state_chunk& chunk)
{
    if (chunk.version != kWorldsChunkVersion) return AGES_ERR_VERSION;
    Worlds& worlds = *ctx->worlds;
    ages_result r = worlds.pool.load(reader);
    if (r >= 0 && worlds.pool.size() > AGES_AM_MAX_WORLDS) r = AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; r >= 0 && i < worlds.pool.size(); ++i) {
        const uint32_t slot = worlds.pool.index_at(i);
        r = slot < AGES_AM_MAX_WORLDS ? load_world(ctx, reader, slot) : AGES_ERR_CORRUPT_DATA;
    }
    if (r < 0) worlds_clear(ctx);
    return r;
}

namespace api {

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_am_world_desc* desc, ages_am_world* out_world)
{
    if (!ctx || !desc || !out_world || desc->size < sizeof *desc || desc->version != 1) return AGES_ERR_INVALID_ARG;
    out_world->id = AGES_NULL_ID;
    const Bank* bank = bank_find(ctx, desc->bank_id);
    if (!bank) return AGES_ERR_NOT_FOUND;
    World* world = world_new(ctx, desc->bank_id, desc->seed);
    if (!world || !world_sync(ctx, *bank, *world)) {
        ctx->host.destroy(world);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint64_t id = ctx->worlds->pool.alloc();
    if (id == AGES_NULL_ID) {
        ctx->host.destroy(world);
        return AGES_ERR_BUFFER_TOO_SMALL;
    }
    ctx->worlds->items[HandlePool::index(id)] = world;
    out_world->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_am_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* found = world_find(ctx, world);
    if (!found) return AGES_ERR_INVALID_HANDLE;
    ctx->host.destroy(found);
    ctx->worlds->items[HandlePool::index(world.id)] = nullptr;
    ctx->worlds->pool.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL world_update(ages_plugin_ctx* ctx, ages_am_world world, double dt)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    if (!(dt >= 0.0) || !__builtin_isfinite(dt)) return AGES_ERR_INVALID_ARG;
    world_evaluate(ctx, *b.bank, *b.world, dt);
    return AGES_OK;
}

ages_result AGES_CALL mix_activate(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    const ages_am_mix* mix = find_by_id(b.bank->mixes, mix_id);
    return mix ? world_activate_mix(*b.bank, *b.world, *mix) : AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL mix_deactivate(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    bool found = false;
    for (MixState& mix : b.world->mixes)
        if (mix_id == AGES_AM_ALL || (mix.mix_id == mix_id && !(mix.flags & kMixIsBusOverride))) {
            mix.status = kMixStopping;
            found = true;
        }
    return found || mix_id == AGES_AM_ALL ? AGES_OK : AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL mix_set_stages(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id,
                                     const ages_am_stage* stages, uint32_t count, float fade_time)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    if ((count && !stages) || count > AGES_AM_MAX_STAGES_PER_MIX || !__builtin_isfinite(fade_time))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (stages[i].bus >= b.bank->buses.size() || !__builtin_isfinite(stages[i].value) ||
            !(stages[i].attack_time >= 0.0f) || !(stages[i].release_time >= 0.0f))
            return AGES_ERR_INVALID_ARG;
    MixState* mix = world_find_mix(*b.world, mix_id, false);
    if (!mix) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_am_stage& src = stages[i];
        const ages_am_bus& bus = b.bank->buses[src.bus];
        StageState* stage = nullptr;
        for (uint32_t k = 0; k < mix->stage_count; ++k)
            if (mix->stages[k].bus_id == bus.id) stage = &mix->stages[k];
        if (!stage) {
            if (mix->stage_count >= AGES_AM_MAX_STAGES_PER_MIX) return AGES_ERR_BUFFER_TOO_SMALL;
            stage = &mix->stages[mix->stage_count++];
            stage->bus_id = bus.id;
            stage->bus_index = src.bus;
            stage->value.init(b.bank->parameters[bus.parameter].default_value, src.value, src.attack_time,
                              src.release_time);
        }
        stage->value.target = src.value;
        stage->value.attack_time = src.attack_time;
        stage->value.release_time = src.release_time;
        stage->value.set_active_fade(kFadeOverride, fade_time >= 0.0f ? fade_time : src.attack_time);
    }
    return AGES_OK;
}

ages_result AGES_CALL bus_set_value(ages_plugin_ctx* ctx, ages_am_world world, uint32_t bus_id, float value,
                                    float fade_time)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    if (!__builtin_isfinite(value) || !__builtin_isfinite(fade_time)) return AGES_ERR_INVALID_ARG;
    const uint32_t index = world_bus_index(*b.world, bus_id);
    if (index == kNone) return AGES_ERR_NOT_FOUND;
    const float fade = fade_time >= 0.0f ? fade_time : 0.1f;
    MixState* mix = world_find_mix(*b.world, bus_id, true);
    if (mix) {
        mix->status = kMixEnabled;
        mix->stages[0].value.target = value;
        mix->stages[0].value.set_active_fade(kFadeOverride, fade);
        return AGES_OK;
    }
    if (b.world->mixes.size() >= kMaxMixInstances) return AGES_ERR_BUFFER_TOO_SMALL;
    if (!b.world->mixes.resize(b.world->mixes.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
    mix = &b.world->mixes.back();
    mix->mix_id = bus_id;
    mix->status = kMixEnabled;
    mix->flags = kMixIsBusOverride;
    mix->stage_count = 1;
    mix->time_left = 0.0;
    mix->duration = -1.0;
    mix->stages[0].bus_id = bus_id;
    mix->stages[0].bus_index = index;
    const ages_am_bus& bus = b.bank->buses[index];
    mix->stages[0].value.init(b.bank->parameters[bus.parameter].default_value, value, fade, 0.1f);
    return AGES_OK;
}

ages_result AGES_CALL bus_clear_value(ages_plugin_ctx* ctx, ages_am_world world, uint32_t bus_id, float fade_time)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    if (!__builtin_isfinite(fade_time)) return AGES_ERR_INVALID_ARG;
    MixState* mix = world_find_mix(*b.world, bus_id, true);
    if (!mix) return AGES_ERR_NOT_FOUND;
    if (fade_time >= 0.0f) mix->stages[0].value.release_time = fade_time;
    mix->status = kMixStopping;
    return AGES_OK;
}

ages_result AGES_CALL generator_retrigger(ages_plugin_ctx* ctx, ages_am_world world, uint32_t generator_id)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    for (uint32_t i = 0; i < b.bank->generators.size(); ++i)
        if (b.bank->generators[i].id == generator_id) {
            generator_start(b.world->generators[i].state, b.bank->generators[i]);
            return AGES_OK;
        }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL follower_bind(ages_plugin_ctx* ctx, ages_am_world world, uint32_t generator_id,
                                    ages_am_analyzer analyzer)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    for (uint32_t i = 0; i < b.bank->generators.size(); ++i)
        if (b.bank->generators[i].id == generator_id) {
            if (b.bank->generators[i].kind != AGES_AM_GEN_FOLLOWER) return AGES_ERR_INVALID_ARG;
            b.world->generators[i].analyzer = analyzer.id;
            return AGES_OK;
        }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL values_read(ages_plugin_ctx* ctx, ages_am_world world, const ages_am_value_ref* refs,
                                  uint32_t count, ages_am_value* out_values)
{
    Bound b;
    const ages_result r = bind(ctx, world, &b);
    if (r < 0) return r;
    if (count && (!refs || !out_values)) return AGES_ERR_INVALID_ARG;
    const Bank& bank = *b.bank;
    for (uint32_t n = 0; n < count; ++n) {
        const uint32_t id = refs[n].id;
        ages_am_value out = {0.0f, 0.0f, 0u, 0u};
        if (refs[n].kind == AGES_AM_VALUE_BUS) {
            const uint32_t i = world_bus_index(*b.world, id);
            if (i != kNone) {
                const ages_am_bus& bus = bank.buses[i];
                out.normalized = b.world->buses[i].value;
                out.unit = param_to_unit(bank.parameters[bus.parameter], out.normalized);
                out.flags = AGES_AM_VALUE_FLAG_VALID;
                if (bus.flags & AGES_AM_BUS_FLAG_BYPASS) out.flags |= AGES_AM_VALUE_FLAG_BYPASS;
            }
        } else if (refs[n].kind == AGES_AM_VALUE_PATCH) {
            for (uint32_t i = 0; i < bank.patches.size(); ++i)
                if (bank.patches[i].id == id) {
                    out.normalized = b.world->patches[i].value;
                    out.unit = param_to_unit(bank.parameters[bank.patches[i].parameter], out.normalized);
                    out.flags = AGES_AM_VALUE_FLAG_VALID;
                    if (bank.patches[i].flags & AGES_AM_PATCH_FLAG_BYPASS) out.flags |= AGES_AM_VALUE_FLAG_BYPASS;
                }
        } else if (refs[n].kind == AGES_AM_VALUE_GENERATOR) {
            for (uint32_t i = 0; i < bank.generators.size(); ++i)
                if (bank.generators[i].id == id) {
                    out.normalized = out.unit = b.world->generators[i].state.value;
                    out.flags = AGES_AM_VALUE_FLAG_VALID;
                    if (bank.generators[i].flags & AGES_AM_GEN_FLAG_BYPASS) out.flags |= AGES_AM_VALUE_FLAG_BYPASS;
                }
        }
        out_values[n] = out;
    }
    return AGES_OK;
}

}  // namespace api
}  // namespace am
}  // namespace ages
