// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob, schema 1: one required chunk, EPHI, holding the handle pool and
// then every instance with its curve, channels and modifiers. The blob is
// untrusted: every block goes back through its validator.
#include "ephem_internal.hpp"

namespace ages {
namespace ephem {
namespace {

constexpr uint32_t kChunk = AGES_FOURCC('E', 'P', 'H', 'I');
constexpr uint32_t kChunkVersion = 1;

static_assert(sizeof(Modifier) == 32 + 8 * AGES_EPHEM_MAX_OVERRIDES + 8 + 16, "Modifier has no padding");
static_assert(sizeof(ephem_epic_time_blend) == 12, "blend state has no padding");

void save_instance(BlobWriter& w, const Instance& s)
{
    w.put(s.desc);
    w.put(s.observer);
    w.put(s.date);
    w.put(s.clock);
    w.put(s.dst);
    w.put(s.moon);
    w.put(s.time_used);
    w.put(s.blend);
    w.put(s.curve_interp);
    w.put(s.curve.size());
    w.write(s.curve.data(), uint64_t(s.curve.size()) * sizeof(ages_ephem_key));
    w.put(s.channels.size());
    for (uint32_t i = 0; i < s.channels.size(); ++i) {
        const Channel& c = s.channels[i];
        w.put(c.id);
        w.put(c.kind);
        w.put(c.interp);
        w.put(c.amplitude);
        w.put(c.frequency);
        w.put(c.phase_shift);
        w.put(c.vertical_shift);
        w.put(c.key_count);
        w.write(c.keys, uint64_t(c.key_count) * sizeof(ages_ephem_key));
    }
    w.put(s.modifiers.size());
    for (uint32_t i = 0; i < s.modifiers.size(); ++i) w.put(s.modifiers[i]);
}

#define GET(x)                                                 \
    do {                                                       \
        if (r.get(&(x)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)
#define CHECK(x)                            \
    do {                                    \
        if (!(x)) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

// Restores through the public setters so a loaded instance obeys the same rules.
ages_result load_instance(ages_plugin_ctx* ctx, BlobReader& r, ages_ephem handle)
{
    Instance* s = ctx->get(handle);
    CHECK(s != nullptr);
    ages_ephem_desc desc;
    ages_ephem_observer observer;
    ages_ephem_date date;
    ages_ephem_clock clock;
    ages_ephem_dst dst;
    ages_ephem_moon moon;
    GET(desc);
    GET(observer);
    GET(date);
    GET(clock);
    GET(dst);
    GET(moon);
    CHECK(accept_desc(&desc, &s->desc) == AGES_OK);
    CHECK(accept_observer(&observer, &s->observer) == AGES_OK);
    CHECK(accept_date(&date, &s->date) == AGES_OK);
    CHECK(accept_clock(&clock, &s->clock) == AGES_OK);
    CHECK(accept_dst(&dst, &s->dst) == AGES_OK);
    CHECK(accept_moon(&moon, &s->moon) == AGES_OK);
    GET(s->time_used);
    GET(s->blend);
    CHECK(finite(s->time_used) && s->time_used >= 0.0 && s->time_used <= s->clock.day_length_hours * 1.000001);  // a float result may round up
    CHECK(finite(s->blend.last_delta) && s->blend.last_direction >= -1 && s->blend.last_direction <= 1 &&
          s->blend.offset >= -1 && s->blend.offset <= 1);

    int32_t interp;
    uint32_t count;
    GET(interp);
    GET(count);
    CHECK(count <= AGES_EPHEM_MAX_KEYS);
    Array<ages_ephem_key> keys;
    keys.init(ctx->host, AGES_MEM_TEMP);
    ages_result res = r.read_array(&keys, count);
    if (res != AGES_OK) return res;
    CHECK(set_time_curve(ctx, handle, keys.data(), count, interp) == AGES_OK);

    uint32_t channels;
    GET(channels);
    CHECK(channels <= AGES_EPHEM_MAX_CHANNELS);
    for (uint32_t i = 0; i < channels; ++i) {
        ages_ephem_channel_desc c = {};
        c.size = sizeof(c);
        c.version = 1;
        GET(c.id);
        GET(c.kind);
        GET(c.interp);
        GET(c.amplitude);
        GET(c.frequency);
        GET(c.phase_shift);
        GET(c.vertical_shift);
        GET(count);
        CHECK(count <= AGES_EPHEM_MAX_KEYS);
        res = r.read_array(&keys, count);
        if (res != AGES_OK) return res;
        c.keys.data = keys.data();
        c.keys.count = count;
        c.keys.stride = sizeof(ages_ephem_key);
        CHECK(channel_set(ctx, handle, &c) == AGES_OK);
    }

    uint32_t modifiers;
    GET(modifiers);
    CHECK(modifiers <= AGES_EPHEM_MAX_MODIFIERS);
    for (uint32_t i = 0; i < modifiers; ++i) {
        Modifier m;
        GET(m);
        CHECK(m.id != 0 && m.mode >= 0 && m.mode <= AGES_EPHEM_MODIFIER_TIME &&
              m.override_count <= AGES_EPHEM_MAX_OVERRIDES && m.enabled <= 1);
        CHECK(finite(m.blend_distance) && finite(m.blend_time_s) && finite(m.static_time_hours) &&
              finite(m.signed_distance) && finite(m.ramp.weight) && finite(m.ramp.start_weight) &&
              finite(m.ramp.target_weight) && finite(m.ramp.elapsed_s));
        for (uint32_t o = 0; o < m.override_count; ++o) CHECK(finite(m.overrides[o].value));
        CHECK(i == 0 || s->modifiers[i - 1].priority >= m.priority);
        if (!s->modifiers.push(m)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    bool seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != kChunk) {
            CHECK(!(chunk.flags & AGES_CHUNK_REQUIRED));
            continue;
        }
        CHECK(!seen && chunk.version == kChunkVersion);
        seen = true;
        const ages_result res = ctx->pool.load(r);
        if (res != AGES_OK) return res;
        CHECK(ctx->pool.slot_count() <= AGES_EPHEM_MAX_INSTANCES);
        if (!ctx->instances.resize(ctx->pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        // Allocate every instance first, so a failure leaves nothing half built.
        for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
            Instance* inst = ctx->host.create<Instance>(ctx->host);
            if (!inst) return AGES_ERR_OUT_OF_MEMORY;
            ctx->instances[ctx->pool.index_at(i)] = inst;
        }
        for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
            const ages_ephem handle = { ctx->pool.id_at(i) };
            const ages_result one = load_instance(ctx, r, handle);
            if (one != AGES_OK) return one;
        }
        CHECK(r.remaining() == 0);
    }
    CHECK(seen);
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "ephem", AGES_EPHEM_STATE_SCHEMA);
    w.begin_chunk(kChunk, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->pool.save(w);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) save_instance(w, *ctx->instances[ctx->pool.index_at(i)]);
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->pool.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "ephem");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_EPHEM_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    res = load_all(ctx, r);
    if (res != AGES_OK) ctx->clear_state();  // leave the context valid and empty
    return res;
}

}  // namespace ephem
}  // namespace ages
