// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Targeting requests: handles, rounds, results and their part of the state
// blob. What each task does is in epic/src/target_tasks.cpp.
#include <string.h>

#include "src/target_internal.hpp"
#include "ages/epic/ages_gplay_defs.h"

namespace ages {
namespace gplay {
namespace target {
namespace {

constexpr uint32_t kMaxRequests = 1u << 16;

void release_request(Host host, Request& r)
{
    host.free(r.hits);
    if (r.asset) --r.asset->users;
    r = Request{};
}

bool setup_request(Host host, Request& r, Asset& asset)
{
    r = Request{};
    r.hits = host.alloc<ages_gplay_target_hit>(AGES_GPLAY_MAX_TARGETS, AGES_MEM_STATE);
    if (!r.hits) return false;
    r.asset = &asset;
    ++asset.users;
    return true;
}

// The world's targeting data and one of its requests, or the error.
ages_result lookup(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_target_request request, Request** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = find_world(*ctx, world);
    if (!w || !w->target || !w->target->pool.valid(request.id)) return AGES_ERR_INVALID_HANDLE;
    *out = &w->target->requests[HandlePool::index(request.id)];
    return AGES_OK;
}

void clear_requests(Host host, TargetWorld& t)
{
    for (uint32_t i = 0; i < t.requests.size(); ++i) release_request(host, t.requests[i]);
    t.requests.clear();
    t.pool.clear();
}

}  // namespace

ages_result create(ages_plugin_ctx& ctx, World& world)
{
    world.target = ctx.host.create<TargetWorld>(ctx.host);
    return world.target ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void destroy(ages_plugin_ctx& ctx, World& world)
{
    if (!world.target) return;
    clear_requests(ctx.host, *world.target);
    ctx.host.destroy(world.target);
    world.target = nullptr;
}

bool save(const World& world, BlobWriter& w)
{
    const TargetWorld& t = *world.target;
    if (!t.pool.save(w)) return false;
    for (uint32_t i = 0; i < t.pool.size(); ++i) {
        const Request& r = t.requests[t.pool.index_at(i)];
        w.put(r.asset->id);
        w.put(r.asset->hash);
        w.put(r.user);
        w.put(r.instigator);
        w.put(r.source);
        w.put(r.source_transform);
        w.put(r.aim);
        w.put(r.source_location);
        w.put(r.flags);
        w.put(r.status);
        w.put(r.task_index);
        w.put(r.overflowed);
        w.put(r.ignored_count);
        w.write(r.ignored, sizeof(r.ignored));
        w.put(r.target_count);
        if (r.target_count) w.write(r.hits, uint64_t(r.target_count) * sizeof(ages_gplay_target_hit));
    }
    return w.ok();
}

ages_result load(ages_plugin_ctx& ctx, World& world, BlobReader& in)
{
    TargetWorld& t = *world.target;
    clear_requests(ctx.host, t);
    ages_result e = t.pool.load(in);
    if (e != AGES_OK) return e;
    if (t.pool.slot_count() > kMaxRequests) return AGES_ERR_CORRUPT_DATA;
    if (!t.requests.resize(t.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t changed = 0;
    for (uint32_t i = 0; i < t.pool.size(); ++i) {
        uint64_t preset_id;
        uint32_t hash;
        if ((e = in.get(&preset_id)) != AGES_OK || (e = in.get(&hash)) != AGES_OK) return e;
        Asset* asset = find_asset(ctx, preset_id, AGES_GPLAY_TARGET_MAGIC);
        if (!asset) {
            ctx.host.logf(AGES_LOG_ERROR, "gplay", "state needs preset %llu, which is not registered",
                          static_cast<unsigned long long>(preset_id));
            return AGES_ERR_STATE;
        }
        Request& r = t.requests[t.pool.index_at(i)];
        if (!setup_request(ctx.host, r, *asset)) return AGES_ERR_OUT_OF_MEMORY;
        if ((e = in.get(&r.user)) != AGES_OK || (e = in.get(&r.instigator)) != AGES_OK
            || (e = in.get(&r.source)) != AGES_OK || (e = in.get(&r.source_transform)) != AGES_OK
            || (e = in.get(&r.aim)) != AGES_OK || (e = in.get(&r.source_location)) != AGES_OK
            || (e = in.get(&r.flags)) != AGES_OK || (e = in.get(&r.status)) != AGES_OK
            || (e = in.get(&r.task_index)) != AGES_OK || (e = in.get(&r.overflowed)) != AGES_OK
            || (e = in.get(&r.ignored_count)) != AGES_OK || (e = in.read(r.ignored, sizeof(r.ignored))) != AGES_OK
            || (e = in.get(&r.target_count)) != AGES_OK)
            return e;
        if (r.status > AGES_GPLAY_STATUS_COMPLETE || r.ignored_count > AGES_GPLAY_MAX_IGNORED
            || r.target_count > AGES_GPLAY_MAX_TARGETS)
            return AGES_ERR_CORRUPT_DATA;
        if (r.target_count
            && (e = in.read(r.hits, uint64_t(r.target_count) * sizeof(ages_gplay_target_hit))) != AGES_OK)
            return e;
        if (asset->hash != hash) {  // the preset changed: start again
            r.status = AGES_GPLAY_STATUS_PENDING;
            r.task_index = 0;
            r.target_count = 0;
            r.overflowed = 0;
            ++changed;
        } else {
            if (r.task_index > task_count(*asset)) return AGES_ERR_CORRUPT_DATA;
            // The job in flight was the host's: ask again.
            if (r.status == AGES_GPLAY_STATUS_WAITING_HOST) r.status = AGES_GPLAY_STATUS_PENDING;
        }
    }
    if (changed) ctx.host.logf(AGES_LOG_WARN, "gplay", "%u targeting requests restarted: their preset changed", changed);
    return AGES_OK;
}

ages_result AGES_CALL start(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_gplay_target_desc* desc,
                            ages_gplay_target_request* out_request)
{
    if (!ctx || !desc || !out_request) return AGES_ERR_INVALID_ARG;
    out_request->id = 0;
    if (desc->size < sizeof(*desc) || desc->version != AGES_GPLAY_TARGET_DESC_VERSION
        || desc->ignored_count > AGES_GPLAY_MAX_IGNORED || (desc->ignored_count && !desc->ignored))
        return AGES_ERR_INVALID_ARG;
    World* w = find_world(*ctx, world);
    if (!w || !w->target) return AGES_ERR_INVALID_HANDLE;
    Asset* asset = find_asset(*ctx, desc->preset_id, AGES_GPLAY_TARGET_MAGIC);
    if (!asset) return AGES_ERR_NOT_FOUND;
    TargetWorld& t = *w->target;
    if (t.pool.size() >= kMaxRequests) return AGES_ERR_STATE;
    const uint64_t id = t.pool.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if ((index >= t.requests.size() && !t.requests.resize(index + 1u))
        || !setup_request(ctx->host, t.requests[index], *asset)) {
        t.pool.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Request& r = t.requests[index];
    r.user = desc->user;
    r.instigator = desc->instigator;
    r.source = desc->source;
    r.source_transform = desc->source_transform;
    r.source_transform._pad0 = 0.0f;  // these bytes go into the state blob
    r.source_transform._pad1 = 0.0f;
    r.aim = desc->aim;
    r.source_location = desc->source_location;
    r.flags = desc->flags;
    r.status = AGES_GPLAY_STATUS_PENDING;
    r.ignored_count = desc->ignored_count;
    if (desc->ignored_count) memcpy(r.ignored, desc->ignored, size_t(desc->ignored_count) * sizeof(uint64_t));
    out_request->id = id;
    return AGES_OK;
}

ages_result AGES_CALL release(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_target_request request)
{
    Request* r = nullptr;
    const ages_result e = lookup(ctx, world, request, &r);
    if (e != AGES_OK) return e;
    release_request(ctx->host, *r);
    find_world(*ctx, world)->target->pool.free(request.id);
    return AGES_OK;
}

ages_result AGES_CALL count(ages_plugin_ctx* ctx, ages_gplay_world world, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    const World* w = find_world(*ctx, world);
    if (!w || !w->target) return AGES_ERR_INVALID_HANDLE;
    *out_count = w->target->pool.size();
    return AGES_OK;
}

ages_result AGES_CALL step_range(ages_plugin_ctx* ctx, ages_gplay_world world, uint32_t begin, uint32_t end,
                                 const ages_view* jobs, uint32_t* out_count)
{
    if (!ctx || !jobs || !out_count || begin > end) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    World* w = find_world(*ctx, world);
    if (!w || !w->target) return AGES_ERR_INVALID_HANDLE;
    TargetWorld& t = *w->target;
    if (end > t.pool.size() || (begin < end
        && (!jobs->data || jobs->stride < sizeof(ages_gplay_target_job) || jobs->count < end - begin)))
        return AGES_ERR_INVALID_ARG;
    uint32_t written = 0;
    for (uint32_t i = begin; i < end; ++i) {
        Request& r = t.requests[t.pool.index_at(i)];
        while (r.status == AGES_GPLAY_STATUS_PENDING) {
            if (r.task_index >= task_count(*r.asset)) {
                r.status = AGES_GPLAY_STATUS_COMPLETE;
                break;
            }
            ages_gplay_target_job job = {};
            if (run_task(*ctx, r, &job)) {
                job.request.id = t.pool.id_at(i);
                memcpy(static_cast<uint8_t*>(jobs->data) + uint64_t(written) * jobs->stride, &job, sizeof(job));
                ++written;
                r.status = AGES_GPLAY_STATUS_WAITING_HOST;
            } else {
                ++r.task_index;
            }
        }
    }
    *out_count = written;
    return AGES_OK;
}

ages_result AGES_CALL resolve(ages_plugin_ctx* ctx, ages_gplay_world world, const ages_gplay_target_reply* replies,
                              uint32_t reply_count)
{
    if (!ctx || (reply_count && !replies)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < reply_count; ++i) {
        Request* r = nullptr;
        ages_result e = lookup(ctx, world, replies[i].request, &r);
        // An answer to a task the request has moved past is dropped.
        if (e == AGES_OK && r->status == AGES_GPLAY_STATUS_WAITING_HOST && replies[i].task_index == r->task_index) {
            e = apply_reply(*ctx, *r, replies[i]);
            if (e == AGES_OK) {
                ++r->task_index;
                r->status = r->task_index >= task_count(*r->asset) ? AGES_GPLAY_STATUS_COMPLETE
                                                                  : AGES_GPLAY_STATUS_PENDING;
            }
        }
        if (first == AGES_OK) first = e;
    }
    return first;
}

ages_result AGES_CALL info(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_target_request request,
                           ages_gplay_target_info* out_info)
{
    if (!out_info || out_info->size < sizeof(*out_info) || out_info->version != AGES_GPLAY_TARGET_INFO_VERSION)
        return AGES_ERR_INVALID_ARG;
    Request* r = nullptr;
    const ages_result e = lookup(ctx, world, request, &r);
    if (e != AGES_OK) return e;
    out_info->preset_id = r->asset->id;
    out_info->user = r->user;
    out_info->status = r->status;
    out_info->task_index = r->task_index;
    out_info->target_count = r->target_count;
    out_info->flags = r->flags;
    return AGES_OK;
}

ages_result AGES_CALL results(ages_plugin_ctx* ctx, ages_gplay_world world, ages_gplay_target_request request,
                              ages_gplay_target_hit* out_hits, uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (capacity && !out_hits)) return AGES_ERR_INVALID_ARG;
    Request* r = nullptr;
    const ages_result e = lookup(ctx, world, request, &r);
    if (e != AGES_OK) return e;
    *out_count = r->target_count;
    if (r->target_count > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    if (r->target_count) memcpy(out_hits, r->hits, size_t(r->target_count) * sizeof(*out_hits));
    return AGES_OK;
}

}  // namespace target
}  // namespace gplay
}  // namespace ages
