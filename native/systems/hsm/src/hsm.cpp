// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "hsm" library: ABI glue, asset validation, instance storage and the state
// blob. The execution rules live in epic/ (see docs/SOURCES.md).

#include <stdint.h>
#include <string.h>

#include "ages/ages_hsm.h"
#include "ages/core/core.hpp"

#include "epic/execution.hpp"

namespace {

using ages::Array;
using ages::BlobReader;
using ages::BlobWriter;
using ages::HandlePool;
using ages::Host;
using ages::hsm::Exec;
using ages::hsm::TreeView;

constexpr uint32_t kChunkInstances = AGES_FOURCC('H', 'S', 'I', 'N');
constexpr uint32_t kChunkVersion = 1;

struct Asset {
    uint64_t id;
    uint32_t hash;  // CRC-32 of the blob, to detect a changed asset
    Array<uint8_t> bytes;
    ages_hsm_asset_header header;
    TreeView tree;
    const ages_hsm_param_def* params;
    Asset(Host h, uint64_t i) : id(i), hash(0), bytes(h, AGES_MEM_ASSET), header(), tree(), params(nullptr) {}
};

struct Instance {
    const Asset* asset;
    uint64_t user;
    uint32_t* params;  // asset->header.param_count words; null when 0
    Exec exec;
};

// Blob layout -> tree pointers. `data` must be 4-byte aligned and size-checked.
void bind_asset(Asset& a)
{
    const uint8_t* p = a.bytes.data() + sizeof(ages_hsm_asset_header);
    a.tree.states = reinterpret_cast<const ages_hsm_state_def*>(p);
    p += size_t(a.header.state_count) * sizeof(ages_hsm_state_def);
    a.tree.transitions = reinterpret_cast<const ages_hsm_transition_def*>(p);
    p += size_t(a.header.transition_count) * sizeof(ages_hsm_transition_def);
    a.tree.tasks = reinterpret_cast<const ages_hsm_task_def*>(p);
    p += size_t(a.header.task_count) * sizeof(ages_hsm_task_def);
    a.tree.conditions = reinterpret_cast<const ages_hsm_condition_def*>(p);
    p += size_t(a.header.condition_count) * sizeof(ages_hsm_condition_def);
    a.params = reinterpret_cast<const ages_hsm_param_def*>(p);
}

bool in_range(uint32_t begin, uint32_t count, uint32_t total) { return begin <= total && count <= total - begin; }

ages_result check_header(const void* data, uint64_t size, ages_hsm_asset_header* h)
{
    if (size < sizeof(*h)) return AGES_ERR_CORRUPT_DATA;
    memcpy(h, data, sizeof(*h));
    if (h->magic != AGES_HSM_ASSET_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h->version != AGES_HSM_ASSET_VERSION) return AGES_ERR_VERSION;
    if (h->header_size != sizeof(*h) || h->flags != 0) return AGES_ERR_CORRUPT_DATA;
    if (h->state_count == 0 || h->state_count > AGES_HSM_MAX_STATES || h->transition_count > AGES_HSM_MAX_TRANSITIONS
        || h->task_count > AGES_HSM_MAX_TASKS || h->condition_count > AGES_HSM_MAX_CONDITIONS
        || h->param_count > AGES_HSM_MAX_PARAMS)
        return AGES_ERR_CORRUPT_DATA;
    const uint64_t total = sizeof(*h) + uint64_t(h->state_count) * sizeof(ages_hsm_state_def)
        + uint64_t(h->transition_count) * sizeof(ages_hsm_transition_def)
        + uint64_t(h->task_count) * sizeof(ages_hsm_task_def)
        + uint64_t(h->condition_count) * sizeof(ages_hsm_condition_def)
        + uint64_t(h->param_count) * sizeof(ages_hsm_param_def);
    if (h->total_size != total || size != total) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

// Everything the execution code relies on (see epic/execution.hpp, TreeView).
ages_result validate_asset(Host host, const Asset& a)
{
    const ages_hsm_asset_header& h = a.header;
    for (uint32_t i = 0; i < h.param_count; ++i)
        if (a.params[i].type != AGES_HSM_TYPE_F32 && a.params[i].type != AGES_HSM_TYPE_I32) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h.condition_count; ++i) {
        const ages_hsm_condition_def& c = a.tree.conditions[i];
        if (c.param >= h.param_count || c.op < AGES_HSM_OP_LT || c.op > AGES_HSM_OP_GT
            || (c.type != AGES_HSM_TYPE_F32 && c.type != AGES_HSM_TYPE_I32))
            return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h.task_count; ++i) {
        const ages_hsm_task_def& t = a.tree.tasks[i];
        if (t.flags != 0 || !in_range(t.param_offset, t.param_count, h.param_count)) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h.transition_count; ++i) {
        const ages_hsm_transition_def& t = a.tree.transitions[i];
        if (t.trigger < AGES_HSM_TRIGGER_EVENT || t.trigger > AGES_HSM_TRIGGER_TIMEOUT
            || (t.target >= h.state_count && t.target != AGES_HSM_TARGET_SUCCEEDED && t.target != AGES_HSM_TARGET_FAILED)
            || !in_range(t.cond_begin, t.cond_count, h.condition_count) || !(t.seconds >= 0.0f)
            || !__builtin_isfinite(t.seconds) || (t.trigger == AGES_HSM_TRIGGER_EVENT && t.event_id == 0))
            return AGES_ERR_CORRUPT_DATA;
    }

    Array<uint8_t> depth(host, AGES_MEM_TEMP), path_tasks(host, AGES_MEM_TEMP), task_used(host, AGES_MEM_TEMP);
    if (!depth.resize(h.state_count) || !path_tasks.resize(h.state_count) || !task_used.resize(h.task_count))
        return AGES_ERR_OUT_OF_MEMORY;
    uint64_t children = 0;
    for (uint32_t i = 0; i < h.state_count; ++i) {
        const ages_hsm_state_def& s = a.tree.states[i];
        if ((s.flags & ~(AGES_HSM_STATE_RANDOM_CHILDREN | AGES_HSM_STATE_COMPLETE_ALL)) != 0
            || !in_range(s.child_begin, s.child_count, h.state_count)
            || !in_range(s.transition_begin, s.transition_count, h.transition_count)
            || !in_range(s.task_begin, s.task_count, h.task_count)
            || !in_range(s.enter_cond_begin, s.enter_cond_count, h.condition_count)
            || s.task_count > AGES_HSM_MAX_ACTIVE_TASKS)
            return AGES_ERR_CORRUPT_DATA;
        if ((s.flags & AGES_HSM_STATE_RANDOM_CHILDREN) && s.child_count > AGES_HSM_MAX_RANDOM_CHILDREN)
            return AGES_ERR_CORRUPT_DATA;
        children += s.child_count;

        uint32_t level = 0, tasks = s.task_count;
        if (i == 0) {
            if (s.parent != AGES_HSM_NONE) return AGES_ERR_CORRUPT_DATA;
        } else {
            if (s.parent >= i) return AGES_ERR_CORRUPT_DATA;
            const ages_hsm_state_def& p = a.tree.states[s.parent];
            if (i < p.child_begin || i - p.child_begin >= p.child_count) return AGES_ERR_CORRUPT_DATA;
            level = depth[s.parent] + 1u;
            tasks += path_tasks[s.parent];
        }
        if (level >= AGES_HSM_MAX_DEPTH || tasks > AGES_HSM_MAX_ACTIVE_TASKS) return AGES_ERR_CORRUPT_DATA;
        depth[i] = static_cast<uint8_t>(level);
        path_tasks[i] = static_cast<uint8_t>(tasks);

        // A task belongs to at most one state, so its index identifies it.
        for (uint32_t k = 0; k < s.task_count; ++k) {
            if (task_used[s.task_begin + k]) return AGES_ERR_CORRUPT_DATA;
            task_used[s.task_begin + k] = 1;
        }
    }
    // Every non-root is in its parent's range, so an exact total means the
    // ranges hold nothing else.
    return children == h.state_count - 1u ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

struct ages_plugin_ctx {
    Host host;
    HandlePool pool;
    Array<Instance> instances;  // by pool index
    Array<Asset*> assets;       // sorted by id

    explicit ages_plugin_ctx(Host h) : host(h), pool(h, AGES_HSM_MAX_INSTANCES), instances(h), assets(h) {}

    uint32_t asset_lower_bound(uint64_t id) const
    {
        uint32_t lo = 0, hi = assets.size();
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (assets[mid]->id < id) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    Asset* find_asset(uint64_t id) const
    {
        const uint32_t i = asset_lower_bound(id);
        return i < assets.size() && assets[i]->id == id ? assets[i] : nullptr;
    }

    Instance* instance(uint64_t id) { return pool.valid(id) ? &instances[HandlePool::index(id)] : nullptr; }

    void clear_instances()
    {
        for (uint32_t i = 0; i < instances.size(); ++i)
            host.free(instances[i].params);
        instances.clear();
        pool.clear();
    }
};

namespace {

void default_params(const Asset& a, uint32_t* out)
{
    for (uint32_t i = 0; i < a.header.param_count; ++i)
        out[i] = a.params[i].default_bits;
}

bool same_param_types(const Asset& a, const Asset& b)
{
    if (a.header.param_count != b.header.param_count) return false;
    for (uint32_t i = 0; i < a.header.param_count; ++i)
        if (a.params[i].type != b.params[i].type) return false;
    return true;
}

// Back to "not entered yet"; the PRNG sequence and the activation numbering
// continue, so results still in flight for the old tasks stay stale.
void restart_exec(Exec& x)
{
    const uint32_t activations = x.activations;
    uint32_t rng[4];
    memcpy(rng, x.rng, sizeof(rng));
    memset(&x, 0, sizeof(x));
    memcpy(x.rng, rng, sizeof(rng));
    x.activations = activations;
    x.status = AGES_HSM_STATUS_RUNNING;
}

// ---- table functions ---------------------------------------------------------

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob)
{
    if (!ctx || !blob.data || blob.stride != 1) return AGES_ERR_INVALID_ARG;
    ages_hsm_asset_header header;
    ages_result r = check_header(blob.data, blob.count, &header);
    if (r != AGES_OK) return r;

    Asset* a = ctx->host.create<Asset>(ctx->host, asset_id);
    if (!a) return AGES_ERR_OUT_OF_MEMORY;
    a->header = header;
    if (!a->bytes.append(static_cast<const uint8_t*>(blob.data), static_cast<uint32_t>(blob.count))) {
        ctx->host.destroy(a);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    a->hash = ages::crc32(a->bytes.data(), a->bytes.size());
    bind_asset(*a);
    r = validate_asset(ctx->host, *a);
    if (r != AGES_OK) {
        ctx->host.destroy(a);
        return r;
    }

    const uint32_t at = ctx->asset_lower_bound(asset_id);
    Asset* old = at < ctx->assets.size() && ctx->assets[at]->id == asset_id ? ctx->assets[at] : nullptr;
    if (!old) {
        if (!ctx->assets.insert(at, a)) {
            ctx->host.destroy(a);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        return AGES_OK;
    }
    if (old->bytes.size() == a->bytes.size() && memcmp(old->bytes.data(), a->bytes.data(), a->bytes.size()) == 0) {
        ctx->host.destroy(a);
        return AGES_OK;
    }

    // Replace: allocate any new parameter blocks first so this can't half-fail.
    const bool keep = same_param_types(*old, *a);
    Array<uint32_t*> fresh(ctx->host, AGES_MEM_TEMP);
    bool ok = true;
    uint32_t restarted = 0;
    for (uint32_t i = 0; ok && i < ctx->pool.size(); ++i) {
        const Instance& in = ctx->instances[ctx->pool.index_at(i)];
        if (in.asset != old) continue;
        ++restarted;
        if (keep || a->header.param_count == 0) continue;
        uint32_t* block = ctx->host.alloc<uint32_t>(a->header.param_count, AGES_MEM_STATE);
        ok = block && fresh.push(block);
        if (!ok) ctx->host.free(block);
    }
    if (!ok) {
        for (uint32_t i = 0; i < fresh.size(); ++i)
            ctx->host.free(fresh[i]);
        ctx->host.destroy(a);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    uint32_t next = 0;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        Instance& in = ctx->instances[ctx->pool.index_at(i)];
        if (in.asset != old) continue;
        in.asset = a;
        restart_exec(in.exec);
        if (!keep) {
            ctx->host.free(in.params);
            in.params = a->header.param_count ? fresh[next++] : nullptr;
            default_params(*a, in.params);
        }
    }
    if (restarted)
        ctx->host.logf(AGES_LOG_WARN, "hsm", "asset %llu changed: %u instances restart",
                       static_cast<unsigned long long>(asset_id), restarted);
    ctx->assets[at] = a;
    ctx->host.destroy(old);
    return AGES_OK;
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = ctx->asset_lower_bound(asset_id);
    if (at >= ctx->assets.size() || ctx->assets[at]->id != asset_id) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i)
        if (ctx->instances[ctx->pool.index_at(i)].asset == ctx->assets[at]) return AGES_ERR_STATE;
    ctx->host.destroy(ctx->assets[at]);
    ctx->assets.remove_at(at);
    return AGES_OK;
}

ages_result AGES_CALL instance_create(ages_plugin_ctx* ctx, uint64_t asset_id, uint64_t user, ages_hsm_instance* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const Asset* a = ctx->find_asset(asset_id);
    if (!a) return AGES_ERR_NOT_FOUND;
    uint32_t* params = nullptr;
    if (a->header.param_count) {
        params = ctx->host.alloc<uint32_t>(a->header.param_count, AGES_MEM_STATE);
        if (!params) return AGES_ERR_OUT_OF_MEMORY;
        default_params(*a, params);
    }
    const uint64_t id = ctx->pool.alloc();
    const uint32_t index = HandlePool::index(id);
    if (id == AGES_NULL_ID || (index >= ctx->instances.size() && !ctx->instances.resize(index + 1))) {
        if (id != AGES_NULL_ID) ctx->pool.free(id);
        ctx->host.free(params);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Instance& in = ctx->instances[index];
    memset(static_cast<void*>(&in), 0, sizeof(in));
    in.asset = a;
    in.user = user;
    in.params = params;
    const ages::Rng rng(id);
    memcpy(in.exec.rng, rng.s, sizeof(in.exec.rng));
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL instance_destroy(ages_plugin_ctx* ctx, ages_hsm_instance inst)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Instance* in = ctx->instance(inst.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    ctx->host.free(in->params);
    memset(static_cast<void*>(in), 0, sizeof(*in));
    ctx->pool.free(inst.id);
    return AGES_OK;
}

void keep_first(ages_result& first, ages_result r)
{
    if (first == AGES_OK) first = r;
}

ages_result AGES_CALL params_write(ages_plugin_ctx* ctx, const ages_hsm_param_write* writes, uint32_t count)
{
    if (!ctx || (count && !writes)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Instance* in = ctx->instance(writes[i].inst.id);
        if (!in) keep_first(first, AGES_ERR_INVALID_HANDLE);
        else if (writes[i].index >= in->asset->header.param_count) keep_first(first, AGES_ERR_INVALID_ARG);
        else in->params[writes[i].index] = writes[i].bits;
    }
    return first;
}

ages_result AGES_CALL params_read(ages_plugin_ctx* ctx, ages_hsm_instance inst, uint32_t first, uint32_t count,
                                  uint32_t* out)
{
    if (!ctx || (count && !out)) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(inst.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    if (!in_range(first, count, in->asset->header.param_count)) return AGES_ERR_INVALID_ARG;
    if (count) memcpy(out, in->params + first, size_t(count) * 4);
    return AGES_OK;
}

ages_result AGES_CALL events_post(ages_plugin_ctx* ctx, const ages_hsm_event_in* events, uint32_t count)
{
    if (!ctx || (count && !events)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Instance* in = ctx->instance(events[i].inst.id);
        if (!in) {
            keep_first(first, AGES_ERR_INVALID_HANDLE);
        } else if (events[i].event_id == 0) {
            keep_first(first, AGES_ERR_INVALID_ARG);
        } else if (in->exec.event_count >= AGES_HSM_MAX_EVENTS) {
            keep_first(first, AGES_ERR_BUFFER_TOO_SMALL);
        } else {
            ages::hsm::QueuedEvent& e = in->exec.events[in->exec.event_count++];
            e.id = events[i].event_id;
            e._pad0 = 0;
            e.payload = events[i].payload;
        }
    }
    return first;
}

ages_result AGES_CALL task_results(ages_plugin_ctx* ctx, const ages_hsm_task_result* results, uint32_t count)
{
    if (!ctx || (count && !results)) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Instance* in = ctx->instance(results[i].inst.id);
        if (!in) keep_first(first, AGES_ERR_INVALID_HANDLE);
        else if (results[i].status < AGES_HSM_TASK_RUNNING || results[i].status > AGES_HSM_TASK_FAILED)
            keep_first(first, AGES_ERR_INVALID_ARG);
        else
            ages::hsm::report_task(in->asset->tree, in->exec, results[i].task_index, results[i].activation,
                                   static_cast<uint8_t>(results[i].status));
    }
    return first;
}

ages_result AGES_CALL instance_count(ages_plugin_ctx* ctx, uint32_t* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    *out = ctx->pool.size();
    return AGES_OK;
}

struct Rand {
    uint32_t* state;
    uint32_t operator()(uint32_t bound)
    {
        ages::Rng r;
        memcpy(r.s, state, sizeof(r.s));
        const uint32_t v = r.next_below(bound);
        memcpy(state, r.s, sizeof(r.s));
        return v;
    }
};

// RANGE: writes only the instances in [begin, end) and the caller's view.
ages_result AGES_CALL tick_range(ages_plugin_ctx* ctx, float dt, uint32_t begin, uint32_t end,
                                 const ages_view* commands_in, uint32_t* out_count)
{
    if (!ctx || !commands_in || !out_count || !(dt >= 0.0f) || !__builtin_isfinite(dt)) return AGES_ERR_INVALID_ARG;
    const ages_view commands = *commands_in;
    *out_count = 0;
    if (begin > end || end > ctx->pool.size()) return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    if (!commands.data || commands.stride < sizeof(ages_hsm_cmd)
        || commands.count < uint64_t(end - begin) * AGES_HSM_MAX_CMDS_PER_TICK)
        return AGES_ERR_INVALID_ARG;
    ages::hsm::CommandSink sink = { static_cast<uint8_t*>(commands.data), commands.stride, 0, { 0 } };
    for (uint32_t i = begin; i < end; ++i) {
        Instance& in = ctx->instances[ctx->pool.index_at(i)];
        sink.inst.id = ctx->pool.id_at(i);
        Rand rand = { in.exec.rng };
        ages::hsm::Context<Rand> context(in.asset->tree, in.exec, in.params, sink, rand);
        context.tick(dt);
    }
    *out_count = sink.count;
    return AGES_OK;
}

ages_result AGES_CALL instance_info(ages_plugin_ctx* ctx, ages_hsm_instance inst, ages_hsm_instance_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const Instance* in = ctx->instance(inst.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const Exec& x = in->exec;
    out->asset_id = in->asset->id;
    out->user = in->user;
    out->last_event_payload = x.last_event_payload;
    out->last_event_id = x.last_event_id;
    out->status = x.status;
    out->time_in_state = x.path_len ? x.time[x.path_len - 1] : 0.0f;
    out->path_len = x.path_len;
    for (uint32_t i = 0; i < AGES_HSM_MAX_DEPTH; ++i)
        out->path[i] = i < x.path_len ? x.path[i] : AGES_HSM_NONE;
    return AGES_OK;
}

const ages_hsm_api kApi = {
    sizeof(ages_hsm_api), AGES_HSM_API_MINOR,
    asset_register, asset_unregister, instance_create, instance_destroy, params_write, params_read, events_post,
    task_results, instance_count, tick_range, instance_info,
};

// ---- state -------------------------------------------------------------------

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter b(ctx->host, "hsm", AGES_HSM_STATE_SCHEMA);
    b.begin_chunk(kChunkInstances, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->pool.save(b);
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        const Instance& in = ctx->instances[ctx->pool.index_at(i)];
        b.put(in.asset->id);
        b.put(in.user);
        b.put(in.asset->hash);
        b.put(in.asset->header.param_count);
        b.put(in.exec);
        if (in.asset->header.param_count) b.write(in.params, uint64_t(in.asset->header.param_count) * 4);
    }
    b.end_chunk();
    return b.finish(out);
}

// The saved runtime state is untrusted: only accept what execution could have
// produced for this tree.
bool valid_exec(const Asset& a, const Exec& x)
{
    if (x.status < AGES_HSM_STATUS_RUNNING || x.status > AGES_HSM_STATUS_FAILED) return false;
    if (x.path_len > AGES_HSM_MAX_DEPTH || x.event_count > AGES_HSM_MAX_EVENTS) return false;
    if (x.status != AGES_HSM_STATUS_RUNNING && x.path_len != 0) return false;
    for (uint32_t i = 0; i < x.path_len; ++i) {
        const uint32_t s = x.path[i];
        if (s >= a.header.state_count) return false;
        if (a.tree.states[s].parent != (i == 0 ? AGES_HSM_NONE : x.path[i - 1])) return false;
        if (x.completion[i] > ages::hsm::COMPLETION_FAILED || !(x.time[i] >= 0.0f)) return false;
    }
    for (uint32_t i = 0; i < AGES_HSM_MAX_ACTIVE_TASKS; ++i)
        if (x.task_status[i] > ages::hsm::COMPLETION_FAILED) return false;
    return true;
}

ages_result load_instances(ages_plugin_ctx* ctx, BlobReader& b)
{
    ages_result r = ctx->pool.load(b);
    if (r != AGES_OK) return r;
    if (ctx->pool.slot_count() > AGES_HSM_MAX_INSTANCES) return AGES_ERR_CORRUPT_DATA;
    if (!ctx->instances.resize(ctx->pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t changed = 0;
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) {
        Instance& in = ctx->instances[ctx->pool.index_at(i)];
        uint64_t asset_id, user;
        uint32_t hash, param_count;
        Exec x;
        if ((r = b.get(&asset_id)) != AGES_OK || (r = b.get(&user)) != AGES_OK || (r = b.get(&hash)) != AGES_OK
            || (r = b.get(&param_count)) != AGES_OK || (r = b.get(&x)) != AGES_OK)
            return r;
        if (param_count > AGES_HSM_MAX_PARAMS || uint64_t(param_count) * 4 > b.remaining())
            return AGES_ERR_CORRUPT_DATA;
        const Asset* a = ctx->find_asset(asset_id);
        if (!a) {
            ctx->host.logf(AGES_LOG_ERROR, "hsm", "state needs asset %llu, which is not registered",
                           static_cast<unsigned long long>(asset_id));
            return AGES_ERR_NOT_FOUND;
        }
        in.asset = a;
        in.user = user;
        if (a->header.param_count) {
            in.params = ctx->host.alloc<uint32_t>(a->header.param_count, AGES_MEM_STATE);
            if (!in.params) return AGES_ERR_OUT_OF_MEMORY;
            default_params(*a, in.params);
        }
        uint32_t saved[AGES_HSM_MAX_PARAMS];
        if (param_count && (r = b.read(saved, uint64_t(param_count) * 4)) != AGES_OK) return r;
        if (param_count == a->header.param_count && param_count) memcpy(in.params, saved, size_t(param_count) * 4);
        else if (a->hash == hash && param_count != a->header.param_count) return AGES_ERR_CORRUPT_DATA;
        if ((x.rng[0] | x.rng[1] | x.rng[2] | x.rng[3]) == 0) return AGES_ERR_CORRUPT_DATA;
        in.exec = x;
        if (a->hash != hash) {
            restart_exec(in.exec);
            ++changed;
        } else if (!valid_exec(*a, x)) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    if (changed)
        ctx->host.logf(AGES_LOG_WARN, "hsm", "%u saved instances restart: their asset changed", changed);
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx* ctx, BlobReader& b)
{
    bool loaded = false;
    ages_state_chunk chunk;
    while (b.next_chunk(&chunk)) {
        if (chunk.tag == kChunkInstances) {
            if (chunk.version != kChunkVersion || loaded) return AGES_ERR_CORRUPT_DATA;
            const ages_result r = load_instances(ctx, b);
            if (r != AGES_OK) return r;
            loaded = true;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return loaded ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->pool.size() != 0) return AGES_ERR_STATE;
    BlobReader b;
    ages_result r = b.open(blob, blob_size, "hsm");
    if (r != AGES_OK) return r;
    if (b.schema() != AGES_HSM_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_instances();
    r = load_chunks(ctx, b);
    if (r != AGES_OK) ctx->clear_instances();  // leave the context valid and empty
    return r;
}

// ---- plugin ------------------------------------------------------------------

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    ctx->clear_instances();
    for (uint32_t i = 0; i < ctx->assets.size(); ++i)
        ctx->host.destroy(ctx->assets[i]);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        { "max_depth", AGES_HSM_MAX_DEPTH },
        { "max_active_tasks", AGES_HSM_MAX_ACTIVE_TASKS },
        { "max_transitions_per_tick", AGES_HSM_MAX_TRANSITIONS_PER_TICK },
        { "max_cmds_per_tick", AGES_HSM_MAX_CMDS_PER_TICK },
        { "max_events", AGES_HSM_MAX_EVENTS },
        { "max_params", AGES_HSM_MAX_PARAMS },
        { "max_states", AGES_HSM_MAX_STATES },
        { "max_instances", AGES_HSM_MAX_INSTANCES },
    };
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "hsm", AGES_BUILD_ID, AGES_HSM_API_MAJOR, AGES_HSM_API_MINOR,
    AGES_HSM_STATE_SCHEMA, AGES_HSM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(hsm) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
