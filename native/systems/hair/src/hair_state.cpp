// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// State blob: HRPL (instance handle pool), HRIN (instances), HRSM (guide state
// of the initialised ones, same order). Assets are not saved: the host registers
// them again and instances stay dormant until their ids return.
#include "src/hair_internal.hpp"

namespace ages {
namespace hair {

namespace {

constexpr uint32_t kChunkPool = AGES_FOURCC('H', 'R', 'P', 'L');
constexpr uint32_t kChunkInstances = AGES_FOURCC('H', 'R', 'I', 'N');
constexpr uint32_t kChunkState = AGES_FOURCC('H', 'R', 'S', 'M');
constexpr uint32_t kChunkVersion = 1u;

static_assert(sizeof(RootDelta) == 28 && sizeof(ages_vec3) == 12, "state records have no padding");

#define GET(x)                                              \
    do {                                                    \
        if (r.get(&(x)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)

bool finite_floats(const void* data, uint64_t bytes)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint64_t i = 0u; i + sizeof(float) <= bytes; i += sizeof(float)) {
        float f;
        memcpy(&f, p + i, sizeof(f));
        if (!__builtin_isfinite(f)) return false;
    }
    return true;
}

template <class T>
bool finite_array(const Array<T>& a)
{
    return finite_floats(a.data(), (uint64_t)a.size() * sizeof(T));
}

void save_instance(BlobWriter& w, const Instance& in)
{
    w.put(in.groom_id);
    w.put(in.binding_id);
    w.put(in.groom_hash);
    w.put(in.params);
    w.put(in.guide_count);
    w.put(in.nodes);
    w.put(in.curve_count);
    w.put(in.point_count);
    w.put(in.unique_vertices);
    w.put((uint32_t)in.initialised);
    w.put((uint32_t)in.has_last_transform);
    w.put(in.accumulator);
    w.put(in.last_transform.rot);
    w.put(in.last_transform.pos);
    w.put(in.last_transform.scale);
    w.put(in.last_linear);
    w.put(in.last_angular);
}

ages_result load_instance(BlobReader& r, Instance* in)
{
    GET(in->groom_id);
    GET(in->binding_id);
    GET(in->groom_hash);
    GET(in->params);
    GET(in->guide_count);
    GET(in->nodes);
    GET(in->curve_count);
    GET(in->point_count);
    GET(in->unique_vertices);
    uint32_t initialised = 0u, has_last = 0u;
    GET(initialised);
    GET(has_last);
    GET(in->accumulator);
    in->last_transform = ages_transform{};
    GET(in->last_transform.rot);
    GET(in->last_transform.pos);
    GET(in->last_transform.scale);
    GET(in->last_linear);
    GET(in->last_angular);

    ages_hair_params accepted;
    if (accept_params(in->params, &accepted) != AGES_OK || memcmp(&accepted, &in->params, sizeof(accepted)) != 0) {
        return AGES_ERR_CORRUPT_DATA;
    }
    if (!in->groom_id || in->guide_count == 0u || in->guide_count > AGES_HAIR_MAX_GUIDES || in->nodes < 5u ||
        in->nodes > kMaxNodes || in->curve_count > AGES_HAIR_MAX_CURVES || initialised > 1u || has_last > 1u) {
        return AGES_ERR_CORRUPT_DATA;
    }
    if (!(in->accumulator >= 0.0 && in->accumulator < 1.0) ||
        !finite_floats(&in->last_transform, sizeof(in->last_transform)) ||
        !finite_floats(&in->last_linear, sizeof(in->last_linear)) ||
        !finite_floats(&in->last_angular, sizeof(in->last_angular)) ||
        (has_last && !(in->last_transform.scale.x > 0.0f))) {
        return AGES_ERR_CORRUPT_DATA;
    }
    in->points = in->nodes - 1u;
    in->initialised = initialised != 0u;
    in->has_last_transform = has_last != 0u;
    return AGES_OK;
}

template <class T>
void save_array(BlobWriter& w, const Array<T>& a, uint32_t count)
{
    w.write(a.data(), (uint64_t)count * sizeof(T));
}

void save_arrays(BlobWriter& w, const Instance& in)
{
    const uint32_t count = in.guide_count * in.nodes;
    save_array(w, in.position, count);
    save_array(w, in.previous, count);
    save_array(w, in.velocity, count);
    save_array(w, in.offset_prev, count);
    save_array(w, in.offset_cur, count);
    save_array(w, in.root_prev, in.guide_count);
}

ages_result load_arrays(BlobReader& r, Instance& in)
{
    const uint32_t count = in.guide_count * in.nodes; // both bounded by load_instance
    Array<ages_vec3>* arrays[] = {&in.position, &in.previous, &in.velocity, &in.offset_prev, &in.offset_cur};
    for (uint32_t i = 0u; i < 5u; ++i) {
        const ages_result res = r.read_array(arrays[i], count);
        if (res != AGES_OK) return res;
        if (!finite_array(*arrays[i])) return AGES_ERR_CORRUPT_DATA;
    }
    const ages_result res = r.read_array(&in.root_prev, in.guide_count);
    if (res != AGES_OK) return res;
    return finite_array(in.root_prev) ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    uint32_t seen = 0u;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        const uint32_t bit = chunk.tag == kChunkPool ? 1u : chunk.tag == kChunkInstances ? 2u
                             : chunk.tag == kChunkState ? 4u : 0u;
        if (!bit) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        // The three chunks appear once each, in this order.
        if (chunk.version != kChunkVersion || seen != bit - 1u) return AGES_ERR_CORRUPT_DATA;
        seen |= bit;

        if (bit == 1u) {
            const ages_result res = ctx->handles.load(r);
            if (res != AGES_OK) return res;
            if (ctx->handles.slot_count() > AGES_HAIR_MAX_INSTANCES) return AGES_ERR_CORRUPT_DATA;
            if (!ctx->instances.resize(ctx->handles.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        } else {
            for (uint32_t i = 0u; i < ctx->handles.size(); ++i) {
                const uint32_t index = ctx->handles.index_at(i);
                if (bit == 2u) {
                    Instance* in = ctx->host.create<Instance>(ctx->host);
                    if (!in) return AGES_ERR_OUT_OF_MEMORY;
                    ctx->instances[index] = in; // owned from here on
                    in->id = ctx->handles.id_at(i);
                    const ages_result res = load_instance(r, in);
                    if (res != AGES_OK) return res;
                } else if (ctx->instances[index]->initialised) {
                    const ages_result res = load_arrays(r, *ctx->instances[index]);
                    if (res != AGES_OK) return res;
                }
            }
        }
        if (r.remaining() != 0u) return AGES_ERR_CORRUPT_DATA;
    }
    return seen == 7u ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

} // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (ctx->frame_open) return AGES_ERR_STATE;
    BlobWriter w(ctx->host, "hair", AGES_HAIR_STATE_SCHEMA);

    w.begin_chunk(kChunkPool, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->handles.save(w);
    w.end_chunk();

    w.begin_chunk(kChunkInstances, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0u; i < ctx->handles.size(); ++i) save_instance(w, *ctx->instances[ctx->handles.index_at(i)]);
    w.end_chunk();

    w.begin_chunk(kChunkState, kChunkVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0u; i < ctx->handles.size(); ++i) {
        const Instance& in = *ctx->instances[ctx->handles.index_at(i)];
        if (in.initialised) save_arrays(w, in);
    }
    w.end_chunk();
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->handles.size() || ctx->frame_open) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "hair");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_HAIR_STATE_SCHEMA) return AGES_ERR_VERSION;
    destroy_instances(ctx);
    res = load_all(ctx, r);
    if (res != AGES_OK) destroy_instances(ctx); // leave the context valid and empty
    return res;
}

} // namespace hair
} // namespace ages
