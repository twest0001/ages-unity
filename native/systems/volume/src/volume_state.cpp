// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track C: the state blob (DESIGN section 7). VOLW lists the worlds; then each
// world has VOLP (pools, track A), VOLI (instances) and VOLV (views).
#include "volume_context.hpp"

namespace ages {
namespace volume {
namespace {

constexpr uint32_t kWorldsTag = AGES_FOURCC('V', 'O', 'L', 'W');
constexpr uint32_t kPoolsTag = AGES_FOURCC('V', 'O', 'L', 'P');
constexpr uint32_t kInstancesTag = AGES_FOURCC('V', 'O', 'L', 'I');
constexpr uint32_t kViewsTag = AGES_FOURCC('V', 'O', 'L', 'V');

bool chunk(BlobReader& r, uint32_t tag)
{
    ages_state_chunk h;
    return r.next_chunk(&h) && h.tag == tag && h.version == 1u;
}

ages_result load_world(Context& c, World& w, BlobReader& r)
{
    if (!chunk(r, kPoolsTag)) return AGES_ERR_CORRUPT_DATA;
    ages_result res = pools_load(c, w, r);
    if (res != AGES_OK) return res;

    if (!chunk(r, kInstancesTag) || w.instance_ids.load(r) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < w.instance_ids.size(); ++i) {
        const uint32_t index = w.instance_ids.index_at(i);
        Instance inst = {};
        if (index >= AGES_VOLUME_MAX_INSTANCES || r.get(&inst.desc) != AGES_OK || !instance_sanitize(inst.desc))
            return AGES_ERR_CORRUPT_DATA;
        // A missing asset keeps the instance, hidden, until it is registered.
        if (binding_acquire(c, w, inst.desc.asset_id, &inst.binding) != AGES_OK) inst.binding = kNone;
        if (index >= w.instances.size() && !w.instances.resize(index + 1u)) return AGES_ERR_OUT_OF_MEMORY;
        w.instances[index] = inst;
    }

    if (!chunk(r, kViewsTag) || w.view_ids.load(r) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < w.view_ids.size(); ++i) {
        const uint32_t index = w.view_ids.index_at(i);
        View v = {};
        if (index >= AGES_VOLUME_MAX_VIEWS || r.get(&v) != AGES_OK || !is_finite(v.prev_cr_to_clip, 16) ||
            !is_finite(v.prev_camera, 3) || !is_finite(v.prev_jitter, 2))
            return AGES_ERR_CORRUPT_DATA;
        if (index >= w.views.size() && !w.views.resize(index + 1u)) return AGES_ERR_OUT_OF_MEMORY;
        w.views[index] = v;
    }
    return pools_rebuild_pages(c, w);
}

ages_result load_all(Context& c, BlobReader& r)
{
    if (!chunk(r, kWorldsTag) || c.world_ids.load(r) != AGES_OK || c.world_ids.size() > AGES_VOLUME_MAX_WORLDS)
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < c.world_ids.size(); ++i) {
        const uint32_t index = c.world_ids.index_at(i);
        if (index >= AGES_VOLUME_MAX_WORLDS) return AGES_ERR_CORRUPT_DATA;
        if (index >= c.worlds.size() && !c.worlds.resize(index + 1u)) return AGES_ERR_OUT_OF_MEMORY;
        World* w = world_new(c);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        c.worlds[index] = w;
        if (r.get(&w->desc) != AGES_OK || r.get(&w->quality) != AGES_OK || r.get(&w->frame) != AGES_OK ||
            r.get(&w->next_request_id) != AGES_OK || r.get(&w->bytes_requested_total) != AGES_OK ||
            w->desc.page_buffer_entries > (1u << 26) || w->desc.max_instances > AGES_VOLUME_MAX_INSTANCES ||
            w->desc.max_pools > AGES_VOLUME_MAX_POOLS)
            return AGES_ERR_CORRUPT_DATA;
        quality_clamp(w->quality);
        w->cache_layout_dirty = 1;
    }
    for (uint32_t i = 0; i < c.world_ids.size(); ++i) {
        const ages_result res = load_world(c, *c.worlds[c.world_ids.index_at(i)], r);
        if (res != AGES_OK) return res;
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    BlobWriter w(c.host, "volume", AGES_VOLUME_STATE_SCHEMA);
    w.begin_chunk(kWorldsTag, 1, AGES_CHUNK_REQUIRED);
    c.world_ids.save(w);
    for (uint32_t i = 0; i < c.world_ids.size(); ++i) {
        const World& world = *c.worlds[c.world_ids.index_at(i)];
        w.put(world.desc);
        w.put(world.quality);
        w.put(world.frame);
        w.put(world.next_request_id);
        w.put(world.bytes_requested_total);
    }
    w.end_chunk();
    for (uint32_t i = 0; i < c.world_ids.size(); ++i) {
        const World& world = *c.worlds[c.world_ids.index_at(i)];
        pools_save(world, w);
        w.begin_chunk(kInstancesTag, 1, AGES_CHUNK_REQUIRED);
        world.instance_ids.save(w);
        for (uint32_t k = 0; k < world.instance_ids.size(); ++k)
            w.put(world.instances[world.instance_ids.index_at(k)].desc);
        w.end_chunk();
        w.begin_chunk(kViewsTag, 1, AGES_CHUNK_REQUIRED);
        world.view_ids.save(w);
        for (uint32_t k = 0; k < world.view_ids.size(); ++k) w.put(world.views[world.view_ids.index_at(k)]);
        w.end_chunk();
    }
    return w.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    if (c.world_ids.size() != 0) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "volume");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_VOLUME_STATE_SCHEMA) return AGES_ERR_VERSION;
    res = load_all(c, r);
    if (res != AGES_OK) worlds_clear(c);  // left valid and empty
    return res;
}

}  // namespace volume
}  // namespace ages
